/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

#include "LocalBackend.h"

#include <chrono>
#include <climits>
#include <cstdint>
#include <cstring>
#include <format>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "../Logging/Logger.h"

#include <windows.h>

namespace EntropyEngine::Core::FileSystem {

namespace {

using CancelSource = Concurrency::OperationStateBase<FileErrorInfo>;

constexpr int64_t FILETIME_UNIX_EPOCH_TICKS = 116444736000000000LL;
constexpr uint64_t STAMP_VOLUME_MIX = 0x9E3779B97F4A7C15ull;
constexpr DWORD SHARE_ALL = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
constexpr int TEMP_NAME_ATTEMPTS = 8;
constexpr std::wstring_view LONG_PREFIX = L"\\\\?\\";
constexpr std::wstring_view UNC_LONG_PREFIX = L"\\\\?\\UNC\\";

class ScopedHandle {
public:
    ScopedHandle() = default;

    ~ScopedHandle() {
        reset();
    }

    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    HANDLE get() const noexcept {
        return _handle;
    }

    bool valid() const noexcept {
        return _handle != INVALID_HANDLE_VALUE && _handle != nullptr;
    }

    void reset(HANDLE handle = INVALID_HANDLE_VALUE) noexcept {
        if (valid()) {
            CloseHandle(_handle);
        }

        _handle = handle;
    }

private:
    HANDLE _handle = INVALID_HANDLE_VALUE;
};

class ScopedFind {
public:
    explicit ScopedFind(HANDLE handle) noexcept : _handle(handle) {}

    ~ScopedFind() {
        if (_handle != INVALID_HANDLE_VALUE) {
            FindClose(_handle);
        }
    }

    ScopedFind(const ScopedFind&) = delete;
    ScopedFind& operator=(const ScopedFind&) = delete;

    HANDLE get() const noexcept {
        return _handle;
    }

private:
    HANDLE _handle = INVALID_HANDLE_VALUE;
};

struct FileIdentity {
    uint64_t volume = 0;
    uint64_t idLow = 0;
    uint64_t idHigh = 0;

    friend bool operator==(const FileIdentity&, const FileIdentity&) = default;
};

FileErrorInfo makeFailure(FileError code, std::string_view operationName, const std::string& path,
                          std::string_view reason, std::optional<std::error_code> systemError = std::nullopt) {
    FileErrorInfo error;
    error.code = code;
    error.message = std::format("LocalBackend: {} '{}': {}", operationName, path, reason);
    error.systemError = systemError;
    error.path = path;
    return error;
}

FileError mapWin32Error(DWORD code) {
    switch (code) {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
            return FileError::FileNotFound;
        case ERROR_INVALID_NAME:
        case ERROR_BAD_PATHNAME:
        case ERROR_FILENAME_EXCED_RANGE:
        case ERROR_DIRECTORY:
            return FileError::InvalidPath;
        case ERROR_ACCESS_DENIED:
        case ERROR_WRITE_PROTECT:
            return FileError::AccessDenied;
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:
        case ERROR_FILE_EXISTS:
        case ERROR_ALREADY_EXISTS:
            return FileError::Conflict;
        case ERROR_HANDLE_DISK_FULL:
        case ERROR_DISK_FULL:
            return FileError::DiskFull;
        case ERROR_BAD_NETPATH:
        case ERROR_UNEXP_NET_ERR:
        case ERROR_NETNAME_DELETED:
        case ERROR_BAD_NET_NAME:
        case ERROR_SEM_TIMEOUT:
            return FileError::NetworkError;
        default:
            return FileError::IOError;
    }
}

FileErrorInfo systemFailure(FileError code, DWORD win32Code, std::string_view operationName, const std::string& path) {
    const std::error_code systemError(static_cast<int>(win32Code), std::system_category());
    return makeFailure(code, operationName, path, systemError.message(), systemError);
}

/// Creating calls report a missing component as InvalidPath (missing parent), never FileNotFound.
FileErrorInfo openFailure(DWORD code, std::string_view operationName, const std::string& path, bool creating) {
    FileError mapped = mapWin32Error(code);

    if (creating && mapped == FileError::FileNotFound) {
        const std::error_code systemError(static_cast<int>(code), std::system_category());
        return makeFailure(FileError::InvalidPath, operationName, path, "the parent folder does not exist",
                           systemError);
    }

    return systemFailure(mapped, code, operationName, path);
}

FileErrorInfo cancelledResult(std::string_view operationName, const std::string& path) {
    FileErrorInfo error;
    error.code = FileError::None;
    error.message = std::format("LocalBackend: {} '{}' cancelled", operationName, path);
    error.path = path;
    return error;
}

bool isMissingError(DWORD code) {
    return code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND;
}

bool isWideLetter(wchar_t character) {
    return (character >= L'a' && character <= L'z') || (character >= L'A' && character <= L'Z');
}

bool toWide(std::string_view text, std::wstring& wide) {
    wide.clear();

    if (text.empty()) {
        return true;
    }

    if (text.size() > static_cast<size_t>(INT_MAX)) {
        return false;
    }

    const int textLength = static_cast<int>(text.size());
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), textLength, nullptr, 0);

    if (length <= 0) {
        return false;
    }

    wide.resize(static_cast<size_t>(length));
    const int written =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), textLength, wide.data(), length);

    if (written != length) {
        wide.clear();
        return false;
    }

    return true;
}

std::string toUtf8(std::wstring_view wide) {
    if (wide.empty() || wide.size() > static_cast<size_t>(INT_MAX)) {
        return std::string();
    }

    const int wideLength = static_cast<int>(wide.size());
    const int length = WideCharToMultiByte(CP_UTF8, 0, wide.data(), wideLength, nullptr, 0, nullptr, nullptr);

    if (length <= 0) {
        return std::string();
    }

    std::string text(static_cast<size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), wideLength, text.data(), length, nullptr, nullptr);
    return text;
}

void toBackslashes(std::wstring& text) {
    for (wchar_t& character : text) {
        if (character == L'/') {
            character = L'\\';
        }
    }
}

std::wstring joinNative(std::wstring_view base, std::wstring_view leaf) {
    std::wstring joined(base);

    if (!joined.empty() && joined.back() != L'\\') {
        joined.push_back(L'\\');
    }

    joined.append(leaf);
    return joined;
}

std::wstring parentNativeOf(const std::wstring& native) {
    const size_t separator = native.rfind(L'\\');

    if (separator == std::wstring::npos) {
        return native;
    }

    return native.substr(0, separator);
}

std::string parentRelativeOf(const std::string& relative) {
    const size_t separator = relative.rfind('/');

    if (separator == std::string::npos) {
        return std::string();
    }

    return relative.substr(0, separator);
}

/// Appends rest's segments to root, dropping empty and '.' segments; '..' never climbs above root.
std::wstring foldBelow(std::wstring root, std::wstring_view rest) {
    std::vector<std::wstring_view> segments;
    size_t start = 0;

    while (start <= rest.size()) {
        size_t end = rest.find(L'\\', start);

        if (end == std::wstring_view::npos) {
            end = rest.size();
        }

        const std::wstring_view segment = rest.substr(start, end - start);
        start = end + 1;

        if (segment.empty() || segment == L".") {
            continue;
        }

        if (segment == L"..") {
            if (!segments.empty()) {
                segments.pop_back();
            }

            continue;
        }

        segments.push_back(segment);
    }

    std::wstring folded = std::move(root);

    for (const std::wstring_view segment : segments) {
        folded = joinNative(folded, segment);
    }

    return folded;
}

/// The \\?\ form of an absolute drive or UNC path with '\\' separators; false when it is neither.
bool longFormOf(std::wstring_view absolute, std::wstring& native) {
    if (absolute.size() >= 3 && isWideLetter(absolute[0]) && absolute[1] == L':' && absolute[2] == L'\\') {
        std::wstring root(LONG_PREFIX);
        root.append(absolute.substr(0, 3));
        native = foldBelow(std::move(root), absolute.substr(3));
        return true;
    }

    if (!absolute.starts_with(L"\\\\")) {
        return false;
    }

    const std::wstring_view rest = absolute.substr(2);
    const size_t serverEnd = rest.find(L'\\');

    if (serverEnd == std::wstring_view::npos || serverEnd == 0) {
        return false;
    }

    size_t shareEnd = rest.find(L'\\', serverEnd + 1);

    if (shareEnd == std::wstring_view::npos) {
        shareEnd = rest.size();
    }

    const std::wstring_view share = rest.substr(serverEnd + 1, shareEnd - serverEnd - 1);

    if (share.empty()) {
        return false;
    }

    std::wstring root(UNC_LONG_PREFIX);
    root.append(rest.substr(0, serverEnd));
    root.push_back(L'\\');
    root.append(share);

    std::wstring_view remainder;

    if (shareEnd < rest.size()) {
        remainder = rest.substr(shareEnd + 1);
    }

    native = foldBelow(std::move(root), remainder);
    return true;
}

FileErrorInfo unrootedNativePath(std::string_view operationName, const std::string& path, std::wstring& native) {
    if (path.find('\0') != std::string::npos) {
        return makeFailure(FileError::InvalidPath, operationName, path, "the path holds a NUL character");
    }

    std::wstring wide;

    if (!toWide(path, wide)) {
        return makeFailure(FileError::InvalidPath, operationName, path, "the path is not valid UTF-8");
    }

    if (wide.starts_with(LONG_PREFIX)) {
        native = std::move(wide);
        return FileErrorInfo{};
    }

    toBackslashes(wide);

    if (wide.size() >= 3 && wide[0] == L'\\' && isWideLetter(wide[1]) && wide[2] == L':') {
        wide.erase(0, 1);
    }

    if (longFormOf(wide, native)) {
        return FileErrorInfo{};
    }

    // Relative, root-relative and drive-relative paths resolve against the working directory.
    std::wstring full;
    DWORD length = GetFullPathNameW(wide.c_str(), 0, nullptr, nullptr);

    for (int attempt = 0; attempt < 3; ++attempt) {
        if (length == 0) {
            const DWORD fullPathError = GetLastError();
            return systemFailure(FileError::InvalidPath, fullPathError, operationName, path);
        }

        full.resize(length);
        const DWORD written = GetFullPathNameW(wide.c_str(), length, full.data(), nullptr);

        if (written != 0 && written < length) {
            full.resize(written);
            break;
        }

        length = written;
        full.clear();
    }

    if (full.empty() || !longFormOf(full, native)) {
        return makeFailure(FileError::InvalidPath, operationName, path, "the path names no drive or share");
    }

    return FileErrorInfo{};
}

FileErrorInfo rootedNativePath(const std::wstring& rootFinalPath, std::string_view operationName,
                               const std::string& relative, std::wstring& native) {
    std::wstring wide;

    if (!toWide(relative, wide)) {
        return makeFailure(FileError::InvalidPath, operationName, relative, "the path is not valid UTF-8");
    }

    toBackslashes(wide);

    if (wide.empty()) {
        native = rootFinalPath;
        return FileErrorInfo{};
    }

    native = joinNative(rootFinalPath, wide);
    return FileErrorInfo{};
}

/// An empty rootFinalPath means an unrooted backend.
FileErrorInfo nativePathOf(const std::wstring& rootFinalPath, std::string_view operationName,
                           const std::string& path, std::wstring& native) {
    if (rootFinalPath.empty()) {
        return unrootedNativePath(operationName, path, native);
    }

    return rootedNativePath(rootFinalPath, operationName, path, native);
}

/// Length of the volume root at the start of a \\?\ path, separator included: "\\?\X:\" or "\\?\UNC\s\share\".
size_t volumePrefixLength(std::wstring_view native) {
    size_t position = 0;
    int separatorsToSkip = 0;

    if (native.starts_with(UNC_LONG_PREFIX)) {
        position = UNC_LONG_PREFIX.size();
        separatorsToSkip = 2;
    } else if (native.starts_with(LONG_PREFIX)) {
        position = LONG_PREFIX.size();
        separatorsToSkip = 1;
    }

    for (int skipped = 0; skipped < separatorsToSkip; ++skipped) {
        const size_t separator = native.find(L'\\', position);

        if (separator == std::wstring_view::npos) {
            return native.size();
        }

        position = separator + 1;
    }

    return position;
}

DWORD openHandle(const std::wstring& native, DWORD access, DWORD disposition, DWORD flags, ScopedHandle& handle) {
    const HANDLE opened = CreateFileW(native.c_str(), access, SHARE_ALL, nullptr, disposition, flags, nullptr);
    DWORD openError = ERROR_SUCCESS;

    if (opened == INVALID_HANDLE_VALUE) {
        openError = GetLastError();
    }

    handle.reset(opened);
    return openError;
}

bool isFolderPath(const std::wstring& native) {
    const DWORD attributes = GetFileAttributesW(native.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

DWORD finalPathOf(HANDLE handle, std::wstring& finalPath) {
    std::wstring buffer(MAX_PATH, L'\0');

    for (int attempt = 0; attempt < 3; ++attempt) {
        const DWORD length = GetFinalPathNameByHandleW(handle, buffer.data(), static_cast<DWORD>(buffer.size()),
                                                       FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);

        if (length == 0) {
            return GetLastError();
        }

        if (length < buffer.size()) {
            buffer.resize(length);
            finalPath = std::move(buffer);
            return ERROR_SUCCESS;
        }

        buffer.resize(length);
    }

    return ERROR_INSUFFICIENT_BUFFER;
}

bool equalsIgnoringCase(std::wstring_view left, std::wstring_view right) {
    if (left.size() != right.size() || left.size() > static_cast<size_t>(INT_MAX)) {
        return false;
    }

    const int length = static_cast<int>(left.size());
    return CompareStringOrdinal(left.data(), length, right.data(), length, TRUE) == CSTR_EQUAL;
}

bool isWithinRoot(std::wstring_view finalPath, std::wstring_view rootFinalPath) {
    if (rootFinalPath.empty() || finalPath.size() < rootFinalPath.size()) {
        return false;
    }

    if (!equalsIgnoringCase(finalPath.substr(0, rootFinalPath.size()), rootFinalPath)) {
        return false;
    }

    if (finalPath.size() == rootFinalPath.size() || rootFinalPath.back() == L'\\') {
        return true;
    }

    return finalPath[rootFinalPath.size()] == L'\\';
}

/// Refuses a reparse point and anything whose final path lies outside the root.
FileErrorInfo checkContained(HANDLE handle, const std::wstring& rootFinalPath, std::string_view operationName,
                             const std::string& path) {
    FILE_ATTRIBUTE_TAG_INFO tagInfo{};

    if (!GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &tagInfo,
                                      static_cast<DWORD>(sizeof(tagInfo)))) {
        const DWORD tagError = GetLastError();
        return systemFailure(mapWin32Error(tagError), tagError, operationName, path);
    }

    if ((tagInfo.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        return makeFailure(FileError::InvalidPath, operationName, path,
                           "the path is a link; links are refused under a rooted backend");
    }

    std::wstring finalPath;
    const DWORD finalError = finalPathOf(handle, finalPath);

    if (finalError != ERROR_SUCCESS) {
        return systemFailure(mapWin32Error(finalError), finalError, operationName, path);
    }

    if (!isWithinRoot(finalPath, rootFinalPath)) {
        return makeFailure(FileError::InvalidPath, operationName, path, "the path escapes the backend root");
    }

    return FileErrorInfo{};
}

FileErrorInfo standardInfoOf(HANDLE handle, std::string_view operationName, const std::string& path,
                             FILE_STANDARD_INFO& standard) {
    if (!GetFileInformationByHandleEx(handle, FileStandardInfo, &standard, static_cast<DWORD>(sizeof(standard)))) {
        const DWORD infoError = GetLastError();
        return systemFailure(mapWin32Error(infoError), infoError, operationName, path);
    }

    return FileErrorInfo{};
}

/// Rooted containment (when rooted), then refuses folders and anything that is not a disk file.
FileErrorInfo checkFileHandle(HANDLE handle, const std::wstring& rootFinalPath, std::string_view operationName,
                              const std::string& path, FILE_STANDARD_INFO& standard) {
    if (!rootFinalPath.empty()) {
        FileErrorInfo contained = checkContained(handle, rootFinalPath, operationName, path);

        if (contained.code != FileError::None) {
            return contained;
        }
    }

    FileErrorInfo error = standardInfoOf(handle, operationName, path, standard);

    if (error.code != FileError::None) {
        return error;
    }

    if (standard.Directory) {
        return makeFailure(FileError::InvalidPath, operationName, path, "the path is a folder, not a file");
    }

    if (GetFileType(handle) != FILE_TYPE_DISK) {
        return makeFailure(FileError::InvalidPath, operationName, path, "the path is not a regular file");
    }

    return FileErrorInfo{};
}

DWORD identityOf(HANDLE handle, FileIdentity& identity) {
    FILE_ID_INFO idInfo{};

    if (GetFileInformationByHandleEx(handle, FileIdInfo, &idInfo, static_cast<DWORD>(sizeof(idInfo)))) {
        identity.volume = idInfo.VolumeSerialNumber;
        std::memcpy(&identity.idLow, idInfo.FileId.Identifier, sizeof(uint64_t));
        std::memcpy(&identity.idHigh, idInfo.FileId.Identifier + sizeof(uint64_t), sizeof(uint64_t));
        return ERROR_SUCCESS;
    }

    BY_HANDLE_FILE_INFORMATION legacy{};

    if (!GetFileInformationByHandle(handle, &legacy)) {
        return GetLastError();
    }

    identity.volume = legacy.dwVolumeSerialNumber;
    identity.idLow = (static_cast<uint64_t>(legacy.nFileIndexHigh) << 32) | legacy.nFileIndexLow;
    identity.idHigh = 0;
    return ERROR_SUCCESS;
}

int64_t ticksOf(const FILETIME& time) {
    ULARGE_INTEGER combined{};
    combined.LowPart = time.dwLowDateTime;
    combined.HighPart = time.dwHighDateTime;
    return static_cast<int64_t>(combined.QuadPart);
}

int64_t unixNsFromTicks(int64_t ticks) {
    return (ticks - FILETIME_UNIX_EPOCH_TICKS) * 100;
}

std::optional<TimePoint> timePointFromTicks(int64_t ticks) {
    if (ticks <= 0) {
        return std::nullopt;
    }

    const std::chrono::nanoseconds sinceEpoch(unixNsFromTicks(ticks));
    return TimePoint(std::chrono::duration_cast<TimePoint::duration>(sinceEpoch));
}

int64_t ticksFromTimePoint(TimePoint time) {
    const int64_t sinceEpochNs = std::chrono::duration_cast<std::chrono::nanoseconds>(time.time_since_epoch()).count();
    return sinceEpochNs / 100 + FILETIME_UNIX_EPOCH_TICKS;
}

FileErrorInfo metadataOf(HANDLE handle, std::string_view operationName, const std::string& path, Metadata& metadata) {
    FILE_STANDARD_INFO standard{};
    FileErrorInfo error = standardInfoOf(handle, operationName, path, standard);

    if (error.code != FileError::None) {
        return error;
    }

    FILE_BASIC_INFO basic{};

    if (!GetFileInformationByHandleEx(handle, FileBasicInfo, &basic, static_cast<DWORD>(sizeof(basic)))) {
        const DWORD basicError = GetLastError();
        return systemFailure(mapWin32Error(basicError), basicError, operationName, path);
    }

    FileIdentity identity;
    const DWORD identityError = identityOf(handle, identity);

    if (identityError != ERROR_SUCCESS) {
        return systemFailure(mapWin32Error(identityError), identityError, operationName, path);
    }

    metadata.type = FileType::File;
    metadata.size = 0;

    if (standard.Directory) {
        metadata.type = FileType::Directory;
    } else {
        metadata.size = static_cast<uint64_t>(standard.EndOfFile.QuadPart);
    }

    metadata.modified = timePointFromTicks(basic.LastWriteTime.QuadPart);
    metadata.accessed = timePointFromTicks(basic.LastAccessTime.QuadPart);
    metadata.readOnly = (basic.FileAttributes & FILE_ATTRIBUTE_READONLY) != 0;
    metadata.stamp.fileId = identity.idLow ^ identity.idHigh ^ (identity.volume * STAMP_VOLUME_MIX);
    metadata.stamp.modifiedNs = unixNsFromTicks(basic.LastWriteTime.QuadPart);
    metadata.stamp.size = metadata.size;
    return FileErrorInfo{};
}

Metadata detailsOf(const WIN32_FIND_DATAW& findData, FileType type) {
    Metadata metadata;
    metadata.type = type;
    metadata.size = 0;

    if (type == FileType::File) {
        metadata.size = (static_cast<uint64_t>(findData.nFileSizeHigh) << 32) | findData.nFileSizeLow;
    }

    const int64_t writeTicks = ticksOf(findData.ftLastWriteTime);
    metadata.modified = timePointFromTicks(writeTicks);
    metadata.accessed = timePointFromTicks(ticksOf(findData.ftLastAccessTime));
    metadata.readOnly = (findData.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0;
    metadata.stamp.fileId = 0;
    metadata.stamp.modifiedNs = unixNsFromTicks(writeTicks);
    metadata.stamp.size = metadata.size;
    return metadata;
}

/// Opens the folder holding a rooted relative path and checks it; FileNotFound when that folder is missing.
FileErrorInfo checkRootedParent(const std::wstring& rootFinalPath, std::string_view operationName,
                                const std::string& relative) {
    std::wstring parentNative;
    FileErrorInfo error = rootedNativePath(rootFinalPath, operationName, parentRelativeOf(relative), parentNative);

    if (error.code != FileError::None) {
        return error;
    }

    ScopedHandle parent;
    const DWORD openError = openHandle(parentNative, FILE_READ_ATTRIBUTES, OPEN_EXISTING,
                                       FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, parent);

    if (openError != ERROR_SUCCESS) {
        return systemFailure(mapWin32Error(openError), openError, operationName, relative);
    }

    error = checkContained(parent.get(), rootFinalPath, operationName, relative);

    if (error.code != FileError::None) {
        return error;
    }

    FILE_STANDARD_INFO standard{};
    error = standardInfoOf(parent.get(), operationName, relative, standard);

    if (error.code != FileError::None) {
        return error;
    }

    if (!standard.Directory) {
        return makeFailure(FileError::InvalidPath, operationName, relative, "the parent is a file, not a folder");
    }

    return FileErrorInfo{};
}

/// Makes native an existing folder; rooted backends also run the containment check on it.
FileErrorInfo ensureFolder(const std::wstring& native, const std::wstring& rootFinalPath,
                           std::string_view operationName, const std::string& path) {
    DWORD attributes = GetFileAttributesW(native.c_str());

    if (attributes == INVALID_FILE_ATTRIBUTES) {
        const DWORD attributeError = GetLastError();

        if (!isMissingError(attributeError)) {
            return systemFailure(mapWin32Error(attributeError), attributeError, operationName, path);
        }

        if (!CreateDirectoryW(native.c_str(), nullptr)) {
            const DWORD createError = GetLastError();

            if (createError != ERROR_ALREADY_EXISTS) {
                return openFailure(createError, operationName, path, true);
            }
        }

        attributes = GetFileAttributesW(native.c_str());

        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const DWORD recheckError = GetLastError();
            return systemFailure(mapWin32Error(recheckError), recheckError, operationName, path);
        }
    }

    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return makeFailure(FileError::InvalidPath, operationName, path, "a file is in the way of a folder");
    }

    if (rootFinalPath.empty()) {
        return FileErrorInfo{};
    }

    ScopedHandle folder;
    const DWORD openError = openHandle(native, FILE_READ_ATTRIBUTES, OPEN_EXISTING,
                                       FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, folder);

    if (openError != ERROR_SUCCESS) {
        return systemFailure(mapWin32Error(openError), openError, operationName, path);
    }

    return checkContained(folder.get(), rootFinalPath, operationName, path);
}

/// Walks rest's '\\'-separated components below base, creating each missing folder in turn.
FileErrorInfo createFolderChain(std::wstring base, std::wstring_view rest, const std::wstring& rootFinalPath,
                                std::string_view operationName, const std::string& path) {
    std::wstring current = std::move(base);
    size_t start = 0;

    while (start <= rest.size()) {
        size_t end = rest.find(L'\\', start);

        if (end == std::wstring_view::npos) {
            end = rest.size();
        }

        const std::wstring_view component = rest.substr(start, end - start);
        start = end + 1;

        if (component.empty()) {
            continue;
        }

        current = joinNative(current, component);
        FileErrorInfo error = ensureFolder(current, rootFinalPath, operationName, path);

        if (error.code != FileError::None) {
            return error;
        }
    }

    return FileErrorInfo{};
}

FileErrorInfo rootedFolderChain(const std::wstring& rootFinalPath, std::string_view operationName,
                                const std::string& path, const std::string& folderRelative) {
    std::wstring rest;

    if (!toWide(folderRelative, rest)) {
        return makeFailure(FileError::InvalidPath, operationName, path, "the path is not valid UTF-8");
    }

    toBackslashes(rest);
    return createFolderChain(rootFinalPath, rest, rootFinalPath, operationName, path);
}

FileErrorInfo unrootedFolderChain(const std::wstring& folderNative, std::string_view operationName,
                                  const std::string& path) {
    const size_t prefixLength = volumePrefixLength(folderNative);
    return createFolderChain(folderNative.substr(0, prefixLength), std::wstring_view(folderNative).substr(prefixLength),
                             std::wstring(), operationName, path);
}

/// Non-replacing rename of an open handle (FileRenameInfo, ReplaceIfExists FALSE).
DWORD renameByHandle(HANDLE handle, const std::wstring& destination) {
    const size_t nameBytes = destination.size() * sizeof(wchar_t);
    const size_t totalBytes = sizeof(FILE_RENAME_INFO) + nameBytes;

    if (totalBytes > static_cast<size_t>(MAXDWORD)) {
        return ERROR_FILENAME_EXCED_RANGE;
    }

    std::vector<uint64_t> buffer((totalBytes + sizeof(uint64_t) - 1) / sizeof(uint64_t), 0);
    auto* renameInfo = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
    renameInfo->ReplaceIfExists = FALSE;
    renameInfo->RootDirectory = nullptr;
    renameInfo->FileNameLength = static_cast<DWORD>(nameBytes);
    std::memcpy(renameInfo->FileName, destination.data(), nameBytes);

    if (!SetFileInformationByHandle(handle, FileRenameInfo, renameInfo, static_cast<DWORD>(totalBytes))) {
        return GetLastError();
    }

    return ERROR_SUCCESS;
}

void discardTempByName(const std::wstring& tempNative) {
    SetFileAttributesW(tempNative.c_str(), FILE_ATTRIBUTE_NORMAL);
    DeleteFileW(tempNative.c_str());
}

/// Deletes the copy's temp through its own handle, falling back to deleting it by name.
void discardTemp(ScopedHandle& temp, const std::wstring& tempNative) {
    FILE_BASIC_INFO writable{};
    writable.FileAttributes = FILE_ATTRIBUTE_NORMAL;
    SetFileInformationByHandle(temp.get(), FileBasicInfo, &writable, static_cast<DWORD>(sizeof(writable)));

    FILE_DISPOSITION_INFO disposition{TRUE};
    const BOOL marked = SetFileInformationByHandle(temp.get(), FileDispositionInfo, &disposition,
                                                   static_cast<DWORD>(sizeof(disposition)));
    temp.reset();

    if (!marked) {
        discardTempByName(tempNative);
    }
}

bool isExistsResult(HRESULT result) {
    return result == HRESULT_FROM_WIN32(ERROR_FILE_EXISTS) || result == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
}

FileErrorInfo copyFailure(HRESULT result, std::string_view operationName, const std::string& path) {
    if (HRESULT_FACILITY(result) == FACILITY_WIN32) {
        return openFailure(static_cast<DWORD>(HRESULT_CODE(result)), operationName, path, true);
    }

    const std::error_code systemError(static_cast<int>(result), std::system_category());
    return makeFailure(FileError::IOError, operationName, path, systemError.message(), systemError);
}

/// context is the copy's Completion state, used only while CopyFile2 runs.
COPYFILE2_MESSAGE_ACTION CALLBACK copyProgress(const COPYFILE2_MESSAGE* message, PVOID context) {
    (void)message;
    const auto* cancelSource = static_cast<const CancelSource*>(context);

    if (cancelSource != nullptr && cancelSource->cancelRequested()) {
        return COPYFILE2_PROGRESS_CANCEL;
    }

    return COPYFILE2_PROGRESS_CONTINUE;
}

FileErrorInfo openRootFolder(const std::string& root, std::wstring& rootFinalPath) {
    constexpr std::string_view OPERATION = "openRoot";
    std::wstring native;
    FileErrorInfo error = unrootedNativePath(OPERATION, root, native);

    if (error.code != FileError::None) {
        return error;
    }

    ScopedHandle handle;
    const DWORD openError = openHandle(native, FILE_READ_ATTRIBUTES, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, handle);

    if (openError != ERROR_SUCCESS) {
        return systemFailure(mapWin32Error(openError), openError, OPERATION, root);
    }

    FILE_STANDARD_INFO standard{};
    error = standardInfoOf(handle.get(), OPERATION, root, standard);

    if (error.code != FileError::None) {
        return error;
    }

    if (!standard.Directory) {
        return makeFailure(FileError::InvalidPath, OPERATION, root, "the root is not a folder");
    }

    const DWORD finalError = finalPathOf(handle.get(), rootFinalPath);

    if (finalError != ERROR_SUCCESS) {
        return systemFailure(mapWin32Error(finalError), finalError, OPERATION, root);
    }

    return FileErrorInfo{};
}

constexpr DWORD REPLACE_TEMP_ACCESS = GENERIC_WRITE | DELETE | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES;

/// Replacing rename of an open handle: POSIX semantics, or a classic replace where the volume lacks them.
DWORD replaceByHandle(HANDLE handle, const std::wstring& destination, const std::string& path) {
    const size_t nameBytes = destination.size() * sizeof(wchar_t);
    const size_t totalBytes = sizeof(FILE_RENAME_INFO) + nameBytes;

    if (totalBytes > static_cast<size_t>(MAXDWORD)) {
        return ERROR_FILENAME_EXCED_RANGE;
    }

    std::vector<uint64_t> buffer((totalBytes + sizeof(uint64_t) - 1) / sizeof(uint64_t), 0);
    auto* renameInfo = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
    renameInfo->Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
    renameInfo->RootDirectory = nullptr;
    renameInfo->FileNameLength = static_cast<DWORD>(nameBytes);
    std::memcpy(renameInfo->FileName, destination.data(), nameBytes);

    if (SetFileInformationByHandle(handle, FileRenameInfoEx, renameInfo, static_cast<DWORD>(totalBytes))) {
        return ERROR_SUCCESS;
    }

    const DWORD renameError = GetLastError();

    if (renameError != ERROR_INVALID_PARAMETER && renameError != ERROR_NOT_SUPPORTED) {
        return renameError;
    }

    ENTROPY_LOG_DEBUG(std::format("LocalBackend: POSIX rename unsupported for '{}', using a classic replace", path));
    renameInfo->Flags = 0;
    renameInfo->ReplaceIfExists = TRUE;

    if (!SetFileInformationByHandle(handle, FileRenameInfo, renameInfo, static_cast<DWORD>(totalBytes))) {
        return GetLastError();
    }

    return ERROR_SUCCESS;
}

/// Writes every byte at the handle's file pointer in chunks of at most chunkBytes.
FileErrorInfo writeAll(HANDLE handle, const uint8_t* bytes, size_t size, size_t chunkBytes,
                       std::string_view operationName, const std::string& path) {
    size_t total = 0;

    while (total < size) {
        size_t chunk = size - total;

        if (chunk > chunkBytes) {
            chunk = chunkBytes;
        }

        DWORD written = 0;

        if (!WriteFile(handle, bytes + total, static_cast<DWORD>(chunk), &written, nullptr)) {
            const DWORD writeError = GetLastError();
            return systemFailure(mapWin32Error(writeError), writeError, operationName, path);
        }

        if (written == 0) {
            return makeFailure(FileError::IOError, operationName, path, "the write made no progress");
        }

        total += written;
    }

    return FileErrorInfo{};
}

/// Creates an empty sibling temp for native (rootFinalPath empty when unrooted); a folder at native is refused.
FileErrorInfo prepareTemp(const std::wstring& native, const std::wstring& rootFinalPath,
                          std::string_view operationName, const std::string& path, bool createParents,
                          ScopedHandle& temp, std::wstring& tempNative) {
    const bool rootedBackend = !rootFinalPath.empty();

    if (rootedBackend) {
        FileErrorInfo error = checkRootedParent(rootFinalPath, operationName, path);

        if (error.code == FileError::FileNotFound && createParents) {
            error = rootedFolderChain(rootFinalPath, operationName, path, parentRelativeOf(path));
        } else if (error.code == FileError::FileNotFound) {
            error = makeFailure(FileError::InvalidPath, operationName, path, "the parent folder does not exist",
                                error.systemError);
        }

        if (error.code != FileError::None) {
            return error;
        }
    }

    if (isFolderPath(native)) {
        return makeFailure(FileError::InvalidPath, operationName, path, "the path is a folder, not a file");
    }

    DWORD flags = FILE_ATTRIBUTE_NORMAL;

    if (rootedBackend) {
        flags |= FILE_FLAG_OPEN_REPARSE_POINT;
    }

    std::random_device randomDevice;
    bool createdParents = false;
    DWORD createError = ERROR_FILE_EXISTS;

    for (int attempt = 0; attempt < TEMP_NAME_ATTEMPTS; ++attempt) {
        tempNative = native + L".tmp" + std::to_wstring(randomDevice());
        createError = openHandle(tempNative, REPLACE_TEMP_ACCESS, CREATE_NEW, flags, temp);

        if (isMissingError(createError) && createParents && !rootedBackend && !createdParents) {
            FileErrorInfo error = unrootedFolderChain(parentNativeOf(native), operationName, path);

            if (error.code != FileError::None) {
                return error;
            }

            createdParents = true;
            createError = openHandle(tempNative, REPLACE_TEMP_ACCESS, CREATE_NEW, flags, temp);
        }

        if (createError != ERROR_FILE_EXISTS && createError != ERROR_ALREADY_EXISTS) {
            break;
        }
    }

    if (createError == ERROR_FILE_EXISTS || createError == ERROR_ALREADY_EXISTS) {
        return makeFailure(FileError::Conflict, operationName, path, "no free temporary name next to the destination");
    }

    if (createError != ERROR_SUCCESS) {
        return openFailure(createError, operationName, path, true);
    }

    if (rootedBackend) {
        FileErrorInfo error = checkContained(temp.get(), rootFinalPath, operationName, path);

        if (error.code != FileError::None) {
            discardTemp(temp, tempNative);
            return error;
        }
    }

    return FileErrorInfo{};
}

/// Refuses a folder or (rooted) a link at native, and a destination that no longer matches ifUnchanged. An unrooted
/// backend follows links, so the stamp compares with the one getMetadata read.
FileErrorInfo inspectDestination(const std::wstring& native, const std::wstring& rootFinalPath,
                                 std::string_view operationName, const std::string& path,
                                 std::optional<ChangeStamp> ifUnchanged) {
    DWORD flags = FILE_FLAG_BACKUP_SEMANTICS;

    if (!rootFinalPath.empty()) {
        flags |= FILE_FLAG_OPEN_REPARSE_POINT;
    }

    ScopedHandle destination;
    const DWORD openError = openHandle(native, FILE_READ_ATTRIBUTES, OPEN_EXISTING, flags, destination);

    if (isMissingError(openError)) {
        if (ifUnchanged) {
            return makeFailure(FileError::Conflict, operationName, path, "the file no longer exists");
        }

        return FileErrorInfo{};
    }

    if (openError != ERROR_SUCCESS) {
        return openFailure(openError, operationName, path, false);
    }

    if (!rootFinalPath.empty()) {
        FileErrorInfo contained = checkContained(destination.get(), rootFinalPath, operationName, path);

        if (contained.code != FileError::None) {
            return contained;
        }
    }

    FILE_STANDARD_INFO standard{};
    FileErrorInfo error = standardInfoOf(destination.get(), operationName, path, standard);

    if (error.code != FileError::None) {
        return error;
    }

    if (standard.Directory) {
        return makeFailure(FileError::InvalidPath, operationName, path, "the path is a folder, not a file");
    }

    if (!ifUnchanged) {
        return FileErrorInfo{};
    }

    Metadata metadata;
    error = metadataOf(destination.get(), operationName, path, metadata);

    if (error.code != FileError::None) {
        return error;
    }

    if (metadata.stamp != *ifUnchanged) {
        return makeFailure(FileError::Conflict, operationName, path, "the file changed since it was read");
    }

    return FileErrorInfo{};
}

/// Metadata read through a fresh handle on native, opened as getMetadata opens it.
FileErrorInfo reopenedMetadataOf(const std::wstring& native, const std::wstring& rootFinalPath,
                                 std::string_view operationName, const std::string& path, Metadata& metadata) {
    DWORD flags = FILE_FLAG_BACKUP_SEMANTICS;

    if (!rootFinalPath.empty()) {
        flags |= FILE_FLAG_OPEN_REPARSE_POINT;
    }

    ScopedHandle handle;
    const DWORD openError = openHandle(native, FILE_READ_ATTRIBUTES, OPEN_EXISTING, flags, handle);

    if (openError != ERROR_SUCCESS) {
        return openFailure(openError, operationName, path, false);
    }

    if (!rootFinalPath.empty()) {
        FileErrorInfo contained = checkContained(handle.get(), rootFinalPath, operationName, path);

        if (contained.code != FileError::None) {
            return contained;
        }
    }

    return metadataOf(handle.get(), operationName, path, metadata);
}

/// Flushes temp and replaces native with it, finishing done; every failure before the replace removes the temp.
void commitTemp(ScopedHandle& temp, const std::wstring& tempNative, const std::wstring& native,
                const std::wstring& rootFinalPath, std::string_view operationName, const std::string& path,
                std::optional<ChangeStamp> ifUnchanged, Completion<ChangeStamp> done) {
    if (!FlushFileBuffers(temp.get())) {
        const DWORD flushError = GetLastError();
        discardTemp(temp, tempNative);
        done->fail(systemFailure(mapWin32Error(flushError), flushError, operationName, path));
        return;
    }

    if (!rootFinalPath.empty()) {
        FileErrorInfo parentError = checkRootedParent(rootFinalPath, operationName, path);

        if (parentError.code == FileError::FileNotFound) {
            parentError = makeFailure(FileError::InvalidPath, operationName, path, "the parent folder does not exist",
                                      parentError.systemError);
        }

        if (parentError.code != FileError::None) {
            discardTemp(temp, tempNative);
            done->fail(std::move(parentError));
            return;
        }
    }

    FileErrorInfo error = inspectDestination(native, rootFinalPath, operationName, path, ifUnchanged);

    if (error.code != FileError::None) {
        discardTemp(temp, tempNative);
        done->fail(std::move(error));
        return;
    }

    if (done->cancelRequested()) {
        discardTemp(temp, tempNative);
        done->finishCancelled(cancelledResult(operationName, path));
        return;
    }

    const DWORD replaceError = replaceByHandle(temp.get(), native, path);

    if (replaceError != ERROR_SUCCESS) {
        discardTemp(temp, tempNative);
        done->fail(openFailure(replaceError, operationName, path, true));
        return;
    }

    // The reopened stamp is preferred; the temp handle's stamp is the fallback.
    Metadata renamed;
    FileErrorInfo renamedError = metadataOf(temp.get(), operationName, path, renamed);
    temp.reset();

    Metadata reopened;
    error = reopenedMetadataOf(native, rootFinalPath, operationName, path, reopened);

    if (error.code == FileError::None) {
        done->complete(reopened.stamp);
        return;
    }

    if (renamedError.code != FileError::None) {
        done->fail(std::move(renamedError));
        return;
    }

    done->complete(renamed.stamp);
}

/// Positional reads; the service keeps one call outstanding, so nothing guards the position.
class LocalReadStream final : public IReadStream {
public:
    LocalReadStream(std::string path, size_t chunkBytes) : _path(std::move(path)), _chunkBytes(chunkBytes) {}

    /// Opens native as readFile does; rootFinalPath is empty for an unrooted backend.
    FileErrorInfo open(const std::wstring& native, const std::wstring& rootFinalPath) {
        constexpr std::string_view OPERATION = "openRead";
        DWORD flags = FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_SEQUENTIAL_SCAN;

        if (!rootFinalPath.empty()) {
            flags |= FILE_FLAG_OPEN_REPARSE_POINT;
        }

        const DWORD openError = openHandle(native, GENERIC_READ, OPEN_EXISTING, flags, _handle);

        if (openError != ERROR_SUCCESS) {
            return openFailure(openError, OPERATION, _path, false);
        }

        FILE_STANDARD_INFO standard{};
        return checkFileHandle(_handle.get(), rootFinalPath, OPERATION, _path, standard);
    }

    void read(std::span<uint8_t> buffer, Completion<uint64_t> done) override {
        constexpr std::string_view OPERATION = "streamRead";

        if (!done) {
            return;
        }

        size_t filled = 0;

        while (filled < buffer.size()) {
            if (done->cancelRequested()) {
                done->finishCancelled(cancelledResult(OPERATION, _path));
                return;
            }

            size_t chunk = buffer.size() - filled;

            if (chunk > _chunkBytes) {
                chunk = _chunkBytes;
            }

            const uint64_t position = _position + filled;
            OVERLAPPED overlapped{};
            overlapped.Offset = static_cast<DWORD>(position & 0xFFFFFFFFull);
            overlapped.OffsetHigh = static_cast<DWORD>(position >> 32);
            DWORD readBytes = 0;

            if (!ReadFile(_handle.get(), buffer.data() + filled, static_cast<DWORD>(chunk), &readBytes, &overlapped)) {
                const DWORD readError = GetLastError();

                if (readError == ERROR_HANDLE_EOF) {
                    break;
                }

                done->fail(systemFailure(mapWin32Error(readError), readError, OPERATION, _path));
                return;
            }

            if (readBytes == 0) {
                break;
            }

            filled += readBytes;
        }

        // Advanced before complete(), because the next read may start the moment this one finishes; rolled back
        // when someone else finished the operation first.
        const uint64_t previousPosition = _position;
        _position += filled;

        if (!done->complete(filled)) {
            _position = previousPosition;
        }
    }

private:
    ScopedHandle _handle;
    uint64_t _position = 0;
    std::string _path;
    size_t _chunkBytes = 0;
};

/// Writes into a sibling temp that finish() swaps over the destination; one call is outstanding at a time.
class LocalWriteStream final : public IWriteStream {
public:
    LocalWriteStream(std::wstring native, std::wstring rootFinalPath, std::string path, size_t chunkBytes)
        : _native(std::move(native)),
          _rootFinalPath(std::move(rootFinalPath)),
          _path(std::move(path)),
          _chunkBytes(chunkBytes) {}

    ~LocalWriteStream() override {
        if (_temp.valid()) {
            discardTemp(_temp, _tempNative);
        }
    }

    FileErrorInfo prepare(bool createParents) {
        return prepareTemp(_native, _rootFinalPath, "openWrite", _path, createParents, _temp, _tempNative);
    }

    void write(std::vector<uint8_t> data, Completion<uint64_t> done) override {
        constexpr std::string_view OPERATION = "streamWrite";

        if (!done) {
            return;
        }

        if (_closed) {
            done->fail(makeFailure(FileError::IOError, OPERATION, _path, "the write stream is closed"));
            return;
        }

        if (_failure) {
            done->fail(*_failure);
            return;
        }

        FileErrorInfo error = writeAll(_temp.get(), data.data(), data.size(), _chunkBytes, OPERATION, _path);

        if (error.code != FileError::None) {
            _failure = error;
            done->fail(std::move(error));
            return;
        }

        done->complete(static_cast<uint64_t>(data.size()));
    }

    void finish(Completion<ChangeStamp> done) override {
        constexpr std::string_view OPERATION = "streamFinish";

        if (!done) {
            return;
        }

        if (_closed) {
            done->fail(makeFailure(FileError::IOError, OPERATION, _path, "the write stream is closed"));
            return;
        }

        _closed = true;

        if (_failure) {
            if (_temp.valid()) {
                discardTemp(_temp, _tempNative);
            }

            done->fail(*_failure);
            return;
        }

        commitTemp(_temp, _tempNative, _native, _rootFinalPath, OPERATION, _path, std::nullopt, std::move(done));
    }

    void abort(Completion<Done> done) override {
        _closed = true;

        if (_temp.valid()) {
            discardTemp(_temp, _tempNative);
        }

        if (done) {
            done->complete(Done{});
        }
    }

private:
    ScopedHandle _temp;
    std::wstring _tempNative;
    std::wstring _native;
    std::wstring _rootFinalPath;
    std::string _path;
    size_t _chunkBytes = 0;
    std::optional<FileErrorInfo> _failure;
    bool _closed = false;
};

}  // namespace

void LocalBackend::openRoot() {
    FileErrorInfo error = openRootFolder(_config.root, _rootFinalPath);

    if (error.code != FileError::None) {
        _rootFinalPath.clear();
        _creationError = std::move(error);
        ENTROPY_LOG_ERROR(_creationError.message);
        return;
    }

    ENTROPY_LOG_INFO(std::format("LocalBackend: rooted at '{}'", toUtf8(_rootFinalPath)));
}

void LocalBackend::closeRoot() noexcept {
    // The Windows half holds no root handle; _rootFinalPath is all it keeps.
}

void LocalBackend::nativeReadFile(std::string path, ReadOptions options, Completion<std::vector<uint8_t>> done) {
    constexpr std::string_view OPERATION = "readFile";
    std::wstring native;
    FileErrorInfo error = nativePathOf(_rootFinalPath, OPERATION, path, native);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    DWORD flags = FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_SEQUENTIAL_SCAN;

    if (rooted()) {
        flags |= FILE_FLAG_OPEN_REPARSE_POINT;
    }

    ScopedHandle handle;
    const DWORD openError = openHandle(native, GENERIC_READ, OPEN_EXISTING, flags, handle);

    if (openError != ERROR_SUCCESS) {
        done->fail(openFailure(openError, OPERATION, path, false));
        return;
    }

    FILE_STANDARD_INFO standard{};
    error = checkFileHandle(handle.get(), _rootFinalPath, OPERATION, path, standard);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    const uint64_t size = static_cast<uint64_t>(standard.EndOfFile.QuadPart);
    std::vector<uint8_t> data;

    if (options.offset >= size) {
        done->complete(std::move(data));
        return;
    }

    uint64_t wanted = size - options.offset;

    if (options.length && static_cast<uint64_t>(*options.length) < wanted) {
        wanted = static_cast<uint64_t>(*options.length);
    }

    data.resize(static_cast<size_t>(wanted));
    size_t total = 0;

    while (total < data.size()) {
        if (done->cancelRequested()) {
            done->finishCancelled(cancelledResult(OPERATION, path));
            return;
        }

        size_t chunk = data.size() - total;

        if (chunk > IO_CHUNK_BYTES) {
            chunk = IO_CHUNK_BYTES;
        }

        const uint64_t position = options.offset + total;
        OVERLAPPED overlapped{};
        overlapped.Offset = static_cast<DWORD>(position & 0xFFFFFFFFull);
        overlapped.OffsetHigh = static_cast<DWORD>(position >> 32);
        DWORD readBytes = 0;

        if (!ReadFile(handle.get(), data.data() + total, static_cast<DWORD>(chunk), &readBytes, &overlapped)) {
            const DWORD readError = GetLastError();

            if (readError == ERROR_HANDLE_EOF) {
                break;
            }

            done->fail(systemFailure(mapWin32Error(readError), readError, OPERATION, path));
            return;
        }

        if (readBytes == 0) {
            break;
        }

        total += readBytes;
    }

    data.resize(total);
    done->complete(std::move(data));
}

void LocalBackend::nativeWriteFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                                   Completion<uint64_t> done) {
    constexpr std::string_view OPERATION = "writeFile";
    std::wstring native;
    FileErrorInfo error = nativePathOf(_rootFinalPath, OPERATION, path, native);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    if (rooted()) {
        error = checkRootedParent(_rootFinalPath, OPERATION, path);

        if (error.code == FileError::FileNotFound && options.createParents) {
            error = rootedFolderChain(_rootFinalPath, OPERATION, path, parentRelativeOf(path));
        } else if (error.code == FileError::FileNotFound) {
            error = makeFailure(FileError::InvalidPath, OPERATION, path, "the parent folder does not exist",
                                error.systemError);
        }

        if (error.code != FileError::None) {
            done->fail(std::move(error));
            return;
        }
    }

    DWORD flags = FILE_ATTRIBUTE_NORMAL;

    if (rooted()) {
        flags |= FILE_FLAG_OPEN_REPARSE_POINT;
    }

    ScopedHandle handle;
    DWORD openError = openHandle(native, GENERIC_WRITE, OPEN_ALWAYS, flags, handle);

    if (isMissingError(openError) && options.createParents && !rooted()) {
        error = unrootedFolderChain(parentNativeOf(native), OPERATION, path);

        if (error.code != FileError::None) {
            done->fail(std::move(error));
            return;
        }

        openError = openHandle(native, GENERIC_WRITE, OPEN_ALWAYS, flags, handle);
    }

    if (openError == ERROR_ACCESS_DENIED && isFolderPath(native)) {
        done->fail(makeFailure(FileError::InvalidPath, OPERATION, path, "the path is a folder, not a file"));
        return;
    }

    if (openError != ERROR_SUCCESS) {
        done->fail(openFailure(openError, OPERATION, path, true));
        return;
    }

    if (rooted()) {
        error = checkContained(handle.get(), _rootFinalPath, OPERATION, path);

        if (error.code != FileError::None) {
            done->fail(std::move(error));
            return;
        }
    }

    if (GetFileType(handle.get()) != FILE_TYPE_DISK) {
        done->fail(makeFailure(FileError::InvalidPath, OPERATION, path, "the path is not a regular file"));
        return;
    }

    size_t total = 0;

    while (total < data.size()) {
        size_t chunk = data.size() - total;

        if (chunk > IO_CHUNK_BYTES) {
            chunk = IO_CHUNK_BYTES;
        }

        DWORD written = 0;

        if (!WriteFile(handle.get(), data.data() + total, static_cast<DWORD>(chunk), &written, nullptr)) {
            const DWORD writeError = GetLastError();
            done->fail(systemFailure(mapWin32Error(writeError), writeError, OPERATION, path));
            return;
        }

        if (written == 0) {
            done->fail(makeFailure(FileError::IOError, OPERATION, path, "the write made no progress"));
            return;
        }

        total += written;
    }

    if (!SetEndOfFile(handle.get())) {
        const DWORD truncateError = GetLastError();
        done->fail(systemFailure(mapWin32Error(truncateError), truncateError, OPERATION, path));
        return;
    }

    done->complete(static_cast<uint64_t>(data.size()));
}

void LocalBackend::nativeReplaceFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                                     std::optional<ChangeStamp> ifUnchanged, Completion<ChangeStamp> done) {
    constexpr std::string_view OPERATION = "replaceFile";
    std::wstring native;
    FileErrorInfo error = nativePathOf(_rootFinalPath, OPERATION, path, native);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    ScopedHandle temp;
    std::wstring tempNative;
    error = prepareTemp(native, _rootFinalPath, OPERATION, path, options.createParents, temp, tempNative);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    size_t offset = 0;

    while (offset < data.size()) {
        if (done->cancelRequested()) {
            discardTemp(temp, tempNative);
            done->finishCancelled(cancelledResult(OPERATION, path));
            return;
        }

        size_t chunk = data.size() - offset;

        if (chunk > IO_CHUNK_BYTES) {
            chunk = IO_CHUNK_BYTES;
        }

        error = writeAll(temp.get(), data.data() + offset, chunk, IO_CHUNK_BYTES, OPERATION, path);

        if (error.code != FileError::None) {
            discardTemp(temp, tempNative);
            done->fail(std::move(error));
            return;
        }

        offset += chunk;
    }

    commitTemp(temp, tempNative, native, _rootFinalPath, OPERATION, path, ifUnchanged, std::move(done));
}

void LocalBackend::nativeOpenRead(std::string path, Completion<std::shared_ptr<IReadStream>> done) {
    constexpr std::string_view OPERATION = "openRead";
    std::wstring native;
    FileErrorInfo error = nativePathOf(_rootFinalPath, OPERATION, path, native);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    auto stream = std::make_shared<LocalReadStream>(path, IO_CHUNK_BYTES);
    error = stream->open(native, _rootFinalPath);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    done->complete(std::move(stream));
}

void LocalBackend::nativeOpenWrite(std::string path, WriteOptions options,
                                   Completion<std::shared_ptr<IWriteStream>> done) {
    constexpr std::string_view OPERATION = "openWrite";
    std::wstring native;
    FileErrorInfo error = nativePathOf(_rootFinalPath, OPERATION, path, native);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    auto stream = std::make_shared<LocalWriteStream>(std::move(native), _rootFinalPath, path, IO_CHUNK_BYTES);
    error = stream->prepare(options.createParents);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    done->complete(std::move(stream));
}

void LocalBackend::nativeGetMetadata(std::string path, Completion<Metadata> done) {
    constexpr std::string_view OPERATION = "getMetadata";
    std::wstring native;
    FileErrorInfo error = nativePathOf(_rootFinalPath, OPERATION, path, native);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    DWORD flags = FILE_FLAG_BACKUP_SEMANTICS;

    if (rooted()) {
        flags |= FILE_FLAG_OPEN_REPARSE_POINT;
    }

    ScopedHandle handle;
    const DWORD openError = openHandle(native, FILE_READ_ATTRIBUTES, OPEN_EXISTING, flags, handle);

    if (openError != ERROR_SUCCESS) {
        done->fail(openFailure(openError, OPERATION, path, false));
        return;
    }

    if (rooted()) {
        error = checkContained(handle.get(), _rootFinalPath, OPERATION, path);

        if (error.code != FileError::None) {
            done->fail(std::move(error));
            return;
        }
    }

    Metadata metadata;
    error = metadataOf(handle.get(), OPERATION, path, metadata);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    done->complete(std::move(metadata));
}

void LocalBackend::nativeSetMetadata(std::string path, MetadataUpdate update, Completion<Done> done) {
    constexpr std::string_view OPERATION = "setMetadata";
    std::wstring native;
    FileErrorInfo error = nativePathOf(_rootFinalPath, OPERATION, path, native);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    DWORD flags = FILE_FLAG_BACKUP_SEMANTICS;

    if (rooted()) {
        flags |= FILE_FLAG_OPEN_REPARSE_POINT;
    }

    ScopedHandle handle;
    const DWORD openError =
        openHandle(native, FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES, OPEN_EXISTING, flags, handle);

    if (openError != ERROR_SUCCESS) {
        done->fail(openFailure(openError, OPERATION, path, false));
        return;
    }

    if (rooted()) {
        error = checkContained(handle.get(), _rootFinalPath, OPERATION, path);

        if (error.code != FileError::None) {
            done->fail(std::move(error));
            return;
        }
    }

    FILE_BASIC_INFO current{};

    if (!GetFileInformationByHandleEx(handle.get(), FileBasicInfo, &current, static_cast<DWORD>(sizeof(current)))) {
        const DWORD basicError = GetLastError();
        done->fail(systemFailure(mapWin32Error(basicError), basicError, OPERATION, path));
        return;
    }

    // Zero times and zero attributes leave those fields unchanged.
    FILE_BASIC_INFO change{};

    if (update.modified) {
        change.LastWriteTime.QuadPart = ticksFromTimePoint(*update.modified);

        if (change.LastWriteTime.QuadPart <= 0) {
            done->fail(makeFailure(FileError::InvalidPath, OPERATION, path, "times before 1601 cannot be stored"));
            return;
        }
    }

    if (update.accessed) {
        change.LastAccessTime.QuadPart = ticksFromTimePoint(*update.accessed);

        if (change.LastAccessTime.QuadPart <= 0) {
            done->fail(makeFailure(FileError::InvalidPath, OPERATION, path, "times before 1601 cannot be stored"));
            return;
        }
    }

    if (update.readOnly) {
        DWORD attributes = current.FileAttributes & ~(FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_NORMAL);

        if (*update.readOnly) {
            attributes |= FILE_ATTRIBUTE_READONLY;
        }

        if (attributes == 0) {
            attributes = FILE_ATTRIBUTE_NORMAL;
        }

        change.FileAttributes = attributes;
    }

    if (!SetFileInformationByHandle(handle.get(), FileBasicInfo, &change, static_cast<DWORD>(sizeof(change)))) {
        const DWORD setError = GetLastError();
        done->fail(systemFailure(mapWin32Error(setError), setError, OPERATION, path));
        return;
    }

    done->complete(Done{});
}

void LocalBackend::nativeEnumerate(std::string path, bool withDetails, Completion<std::vector<DirectoryEntry>> done) {
    constexpr std::string_view OPERATION = "enumerate";
    std::wstring native;
    FileErrorInfo error = nativePathOf(_rootFinalPath, OPERATION, path, native);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    if (rooted()) {
        ScopedHandle folder;
        const DWORD openError = openHandle(native, FILE_READ_ATTRIBUTES, OPEN_EXISTING,
                                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, folder);

        if (openError != ERROR_SUCCESS) {
            done->fail(openFailure(openError, OPERATION, path, false));
            return;
        }

        error = checkContained(folder.get(), _rootFinalPath, OPERATION, path);

        if (error.code != FileError::None) {
            done->fail(std::move(error));
            return;
        }

        FILE_STANDARD_INFO standard{};
        error = standardInfoOf(folder.get(), OPERATION, path, standard);

        if (error.code != FileError::None) {
            done->fail(std::move(error));
            return;
        }

        if (!standard.Directory) {
            done->fail(makeFailure(FileError::InvalidPath, OPERATION, path, "the path is a file, not a folder"));
            return;
        }
    }

    const std::wstring pattern = joinNative(native, L"*");
    WIN32_FIND_DATAW findData{};
    const HANDLE findHandle = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &findData, FindExSearchNameMatch,
                                               nullptr, FIND_FIRST_EX_LARGE_FETCH);
    std::vector<DirectoryEntry> entries;

    if (findHandle == INVALID_HANDLE_VALUE) {
        const DWORD findError = GetLastError();
        const DWORD attributes = GetFileAttributesW(native.c_str());

        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const DWORD attributeError = GetLastError();
            done->fail(systemFailure(mapWin32Error(attributeError), attributeError, OPERATION, path));
            return;
        }

        if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            done->fail(makeFailure(FileError::InvalidPath, OPERATION, path, "the path is a file, not a folder"));
            return;
        }

        if (findError == ERROR_FILE_NOT_FOUND) {
            done->complete(std::move(entries));
            return;
        }

        done->fail(systemFailure(mapWin32Error(findError), findError, OPERATION, path));
        return;
    }

    ScopedFind find(findHandle);

    do {
        if (done->cancelRequested()) {
            done->finishCancelled(cancelledResult(OPERATION, path));
            return;
        }

        const std::wstring_view name(findData.cFileName);

        if (name == L"." || name == L"..") {
            continue;
        }

        DirectoryEntry entry;
        entry.name = toUtf8(name);
        entry.type = FileType::File;

        if ((findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            entry.type = FileType::Directory;
        }

        if (withDetails) {
            entry.details = detailsOf(findData, entry.type);
        }

        entries.push_back(std::move(entry));
    } while (FindNextFileW(find.get(), &findData));

    const DWORD nextError = GetLastError();

    if (nextError != ERROR_NO_MORE_FILES) {
        done->fail(systemFailure(mapWin32Error(nextError), nextError, OPERATION, path));
        return;
    }

    done->complete(std::move(entries));
}

void LocalBackend::nativeRemove(std::string path, Completion<Done> done) {
    constexpr std::string_view OPERATION = "remove";
    std::wstring native;
    FileErrorInfo error = nativePathOf(_rootFinalPath, OPERATION, path, native);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    ScopedHandle handle;
    const DWORD openError = openHandle(native, DELETE | FILE_READ_ATTRIBUTES, OPEN_EXISTING,
                                       FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, handle);

    if (isMissingError(openError)) {
        done->complete(Done{});
        return;
    }

    if (openError != ERROR_SUCCESS) {
        done->fail(openFailure(openError, OPERATION, path, false));
        return;
    }

    if (rooted()) {
        error = checkContained(handle.get(), _rootFinalPath, OPERATION, path);

        if (error.code != FileError::None) {
            done->fail(std::move(error));
            return;
        }
    }

    FILE_STANDARD_INFO standard{};
    error = standardInfoOf(handle.get(), OPERATION, path, standard);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    if (standard.Directory) {
        done->fail(makeFailure(FileError::InvalidPath, OPERATION, path, "the path is a folder, not a file"));
        return;
    }

    FILE_DISPOSITION_INFO_EX dispositionEx{};
    dispositionEx.Flags = FILE_DISPOSITION_FLAG_DELETE | FILE_DISPOSITION_FLAG_POSIX_SEMANTICS;

    if (!SetFileInformationByHandle(handle.get(), FileDispositionInfoEx, &dispositionEx,
                                    static_cast<DWORD>(sizeof(dispositionEx)))) {
        DWORD deleteError = GetLastError();

        if (deleteError != ERROR_INVALID_PARAMETER && deleteError != ERROR_NOT_SUPPORTED) {
            done->fail(systemFailure(mapWin32Error(deleteError), deleteError, OPERATION, path));
            return;
        }

        ENTROPY_LOG_DEBUG(std::format("LocalBackend: POSIX delete unsupported for '{}', using a classic delete", path));
        FILE_DISPOSITION_INFO disposition{TRUE};

        if (!SetFileInformationByHandle(handle.get(), FileDispositionInfo, &disposition,
                                        static_cast<DWORD>(sizeof(disposition)))) {
            deleteError = GetLastError();
            done->fail(systemFailure(mapWin32Error(deleteError), deleteError, OPERATION, path));
            return;
        }
    }

    done->complete(Done{});
}

void LocalBackend::nativeRename(std::string from, std::string to, Completion<Done> done) {
    constexpr std::string_view OPERATION = "rename";
    std::wstring fromNative;
    FileErrorInfo error = nativePathOf(_rootFinalPath, OPERATION, from, fromNative);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    std::wstring toNative;
    error = nativePathOf(_rootFinalPath, OPERATION, to, toNative);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    ScopedHandle source;
    const DWORD openError = openHandle(fromNative, DELETE | FILE_READ_ATTRIBUTES | SYNCHRONIZE, OPEN_EXISTING,
                                       FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, source);

    if (openError != ERROR_SUCCESS) {
        done->fail(openFailure(openError, OPERATION, from, false));
        return;
    }

    if (rooted()) {
        error = checkContained(source.get(), _rootFinalPath, OPERATION, from);

        if (error.code != FileError::None) {
            done->fail(std::move(error));
            return;
        }
    }

    if (from == to) {
        done->complete(Done{});
        return;
    }

    if (rooted()) {
        error = checkRootedParent(_rootFinalPath, OPERATION, to);

        if (error.code == FileError::FileNotFound) {
            error = makeFailure(FileError::InvalidPath, OPERATION, to, "the destination folder does not exist",
                                error.systemError);
        }

        if (error.code != FileError::None) {
            done->fail(std::move(error));
            return;
        }
    }

    ScopedHandle destination;
    const DWORD destinationError = openHandle(toNative, FILE_READ_ATTRIBUTES, OPEN_EXISTING,
                                              FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, destination);

    if (destinationError == ERROR_PATH_NOT_FOUND) {
        done->fail(openFailure(destinationError, OPERATION, to, true));
        return;
    }

    if (destinationError == ERROR_SUCCESS) {
        FileIdentity sourceIdentity;
        FileIdentity destinationIdentity;
        DWORD identityError = identityOf(source.get(), sourceIdentity);

        if (identityError == ERROR_SUCCESS) {
            identityError = identityOf(destination.get(), destinationIdentity);
        }

        if (identityError != ERROR_SUCCESS) {
            done->fail(systemFailure(mapWin32Error(identityError), identityError, OPERATION, to));
            return;
        }

        if (!(sourceIdentity == destinationIdentity)) {
            done->fail(makeFailure(FileError::Conflict, OPERATION, to, "the destination already exists"));
            return;
        }

        destination.reset();
    }

    const DWORD renameError = renameByHandle(source.get(), toNative);

    if (renameError != ERROR_SUCCESS) {
        done->fail(openFailure(renameError, OPERATION, to, true));
        return;
    }

    done->complete(Done{});
}

void LocalBackend::nativeCreateFolder(std::string path, Completion<Done> done) {
    constexpr std::string_view OPERATION = "createFolder";
    std::wstring native;
    FileErrorInfo error = nativePathOf(_rootFinalPath, OPERATION, path, native);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    // Rooted backends walk from the root so every component passes the containment check before use.
    if (rooted()) {
        error = rootedFolderChain(_rootFinalPath, OPERATION, path, path);

        if (error.code != FileError::None) {
            done->fail(std::move(error));
            return;
        }

        done->complete(Done{});
        return;
    }

    if (CreateDirectoryW(native.c_str(), nullptr)) {
        done->complete(Done{});
        return;
    }

    const DWORD createError = GetLastError();

    if (createError == ERROR_PATH_NOT_FOUND) {
        error = unrootedFolderChain(native, OPERATION, path);

        if (error.code != FileError::None) {
            done->fail(std::move(error));
            return;
        }

        done->complete(Done{});
        return;
    }

    const DWORD attributes = GetFileAttributesW(native.c_str());

    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        done->complete(Done{});
        return;
    }

    if (attributes != INVALID_FILE_ATTRIBUTES) {
        done->fail(makeFailure(FileError::InvalidPath, OPERATION, path, "a file is in the way of the folder"));
        return;
    }

    done->fail(openFailure(createError, OPERATION, path, true));
}

void LocalBackend::nativeCopy(std::string from, std::string to, Completion<Done> done) {
    constexpr std::string_view OPERATION = "copy";
    std::wstring fromNative;
    FileErrorInfo error = nativePathOf(_rootFinalPath, OPERATION, from, fromNative);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    std::wstring toNative;
    error = nativePathOf(_rootFinalPath, OPERATION, to, toNative);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    DWORD sourceFlags = FILE_FLAG_BACKUP_SEMANTICS;

    if (rooted()) {
        sourceFlags |= FILE_FLAG_OPEN_REPARSE_POINT;
    }

    ScopedHandle source;
    const DWORD openError = openHandle(fromNative, FILE_READ_ATTRIBUTES, OPEN_EXISTING, sourceFlags, source);

    if (openError != ERROR_SUCCESS) {
        done->fail(openFailure(openError, OPERATION, from, false));
        return;
    }

    FILE_STANDARD_INFO sourceStandard{};
    error = checkFileHandle(source.get(), _rootFinalPath, OPERATION, from, sourceStandard);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    if (rooted()) {
        error = checkRootedParent(_rootFinalPath, OPERATION, to);

        if (error.code == FileError::FileNotFound) {
            error = makeFailure(FileError::InvalidPath, OPERATION, to, "the destination folder does not exist",
                                error.systemError);
        }

        if (error.code != FileError::None) {
            done->fail(std::move(error));
            return;
        }
    }

    if (GetFileAttributesW(toNative.c_str()) != INVALID_FILE_ATTRIBUTES) {
        done->fail(makeFailure(FileError::Conflict, OPERATION, to, "the destination already exists"));
        return;
    }

    const DWORD destinationError = GetLastError();

    if (destinationError == ERROR_PATH_NOT_FOUND) {
        done->fail(openFailure(destinationError, OPERATION, to, true));
        return;
    }

    COPYFILE2_EXTENDED_PARAMETERS parameters{};
    parameters.dwSize = static_cast<DWORD>(sizeof(parameters));
    parameters.dwCopyFlags = COPY_FILE_FAIL_IF_EXISTS;
    parameters.pfCancel = nullptr;
    parameters.pProgressRoutine = copyProgress;
    parameters.pvCallbackContext = static_cast<CancelSource*>(done.get());

    std::random_device randomDevice;
    std::wstring tempNative;
    HRESULT copyResult = E_FAIL;

    for (int attempt = 0; attempt < TEMP_NAME_ATTEMPTS; ++attempt) {
        tempNative = toNative + L".tmp" + std::to_wstring(randomDevice());
        copyResult = CopyFile2(fromNative.c_str(), tempNative.c_str(), &parameters);

        if (!isExistsResult(copyResult)) {
            break;
        }
    }

    if (FAILED(copyResult)) {
        if (isExistsResult(copyResult)) {
            done->fail(
                makeFailure(FileError::Conflict, OPERATION, to, "no free temporary name next to the destination"));
            return;
        }

        discardTempByName(tempNative);

        if (copyResult == HRESULT_FROM_WIN32(ERROR_REQUEST_ABORTED) && done->cancelRequested()) {
            done->finishCancelled(cancelledResult(OPERATION, to));
            return;
        }

        done->fail(copyFailure(copyResult, OPERATION, to));
        return;
    }

    // CopyFile2 carries READONLY onto the temp; it is cleared to open the temp and restored before the rename.
    constexpr DWORD TEMP_ACCESS = GENERIC_WRITE | DELETE | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES;
    ScopedHandle temp;
    DWORD tempError = openHandle(tempNative, TEMP_ACCESS, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, temp);
    DWORD restoredAttributes = 0;

    if (tempError == ERROR_ACCESS_DENIED) {
        const DWORD attributes = GetFileAttributesW(tempNative.c_str());

        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY) != 0) {
            DWORD writableAttributes = attributes & ~FILE_ATTRIBUTE_READONLY;

            if (writableAttributes == 0) {
                writableAttributes = FILE_ATTRIBUTE_NORMAL;
            }

            if (SetFileAttributesW(tempNative.c_str(), writableAttributes)) {
                restoredAttributes = attributes;
                tempError = openHandle(tempNative, TEMP_ACCESS, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, temp);
            }
        }
    }

    if (tempError != ERROR_SUCCESS) {
        discardTempByName(tempNative);
        done->fail(systemFailure(mapWin32Error(tempError), tempError, OPERATION, to));
        return;
    }

    if (!FlushFileBuffers(temp.get())) {
        const DWORD flushError = GetLastError();
        discardTemp(temp, tempNative);
        done->fail(systemFailure(mapWin32Error(flushError), flushError, OPERATION, to));
        return;
    }

    if (restoredAttributes != 0) {
        FILE_BASIC_INFO restore{};
        restore.FileAttributes = restoredAttributes;

        if (!SetFileInformationByHandle(temp.get(), FileBasicInfo, &restore, static_cast<DWORD>(sizeof(restore)))) {
            const DWORD restoreError = GetLastError();
            discardTemp(temp, tempNative);
            done->fail(systemFailure(mapWin32Error(restoreError), restoreError, OPERATION, to));
            return;
        }
    }

    const DWORD renameError = renameByHandle(temp.get(), toNative);

    if (renameError != ERROR_SUCCESS) {
        discardTemp(temp, tempNative);
        done->fail(openFailure(renameError, OPERATION, to, true));
        return;
    }

    done->complete(Done{});
}

}  // namespace EntropyEngine::Core::FileSystem
