/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

#include "LocalBackend.h"

#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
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

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#if defined(__linux__)
#include <linux/fs.h>
#include <linux/openat2.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#elif defined(__APPLE__)
#include <copyfile.h>
#include <sys/clonefile.h>
#include <sys/param.h>
#else
#error "LocalBackendPosix.cpp supports Linux and Apple platforms"
#endif

#include "../Logging/Logger.h"

namespace EntropyEngine::Core::FileSystem {

namespace {

using OperationBase = Concurrency::OperationStateBase<FileErrorInfo>;

constexpr uint64_t STAMP_VOLUME_MULTIPLIER = 0x9E3779B97F4A7C15ull;
constexpr int64_t NANOSECONDS_PER_SECOND = 1000000000;
constexpr int TEMP_NAME_ATTEMPTS = 8;

#if defined(__linux__)
constexpr int FOLDER_HANDLE_FLAGS = O_PATH | O_DIRECTORY;
constexpr int RESOLVE_ATTEMPTS = 8;
#else
constexpr int FOLDER_HANDLE_FLAGS = O_RDONLY | O_DIRECTORY;
#endif

class ScopedDescriptor {
public:
    ScopedDescriptor() = default;

    explicit ScopedDescriptor(int descriptor) noexcept : _descriptor(descriptor) {}

    ~ScopedDescriptor() {
        reset();
    }

    ScopedDescriptor(const ScopedDescriptor&) = delete;
    ScopedDescriptor& operator=(const ScopedDescriptor&) = delete;

    int get() const noexcept {
        return _descriptor;
    }

    bool valid() const noexcept {
        return _descriptor >= 0;
    }

    int release() noexcept {
        const int descriptor = _descriptor;
        _descriptor = -1;
        return descriptor;
    }

    void reset(int descriptor = -1) noexcept {
        if (_descriptor >= 0) {
            ::close(_descriptor);
        }

        _descriptor = descriptor;
    }

private:
    int _descriptor = -1;
};

class ScopedDirectoryStream {
public:
    explicit ScopedDirectoryStream(DIR* stream) noexcept : _stream(stream) {}

    ~ScopedDirectoryStream() {
        if (_stream != nullptr) {
            ::closedir(_stream);
        }
    }

    ScopedDirectoryStream(const ScopedDirectoryStream&) = delete;
    ScopedDirectoryStream& operator=(const ScopedDirectoryStream&) = delete;

    DIR* get() const noexcept {
        return _stream;
    }

private:
    DIR* _stream = nullptr;
};

/// A copy's temporary file, unlinked on destruction unless keep() was called.
class ScopedTempFile {
public:
    ScopedTempFile() = default;

    ~ScopedTempFile() {
        if (_armed) {
            ::unlinkat(_directory, _name.c_str(), 0);
        }
    }

    ScopedTempFile(const ScopedTempFile&) = delete;
    ScopedTempFile& operator=(const ScopedTempFile&) = delete;

    void track(int directory, std::string name) {
        _directory = directory;
        _name = std::move(name);
        _armed = true;
    }

    void keep() noexcept {
        _armed = false;
    }

    /// Unlinks the temp now when it is still armed.
    void discard() noexcept {
        if (_armed) {
            ::unlinkat(_directory, _name.c_str(), 0);
            _armed = false;
        }
    }

    const std::string& name() const noexcept {
        return _name;
    }

private:
    int _directory = AT_FDCWD;
    std::string _name;
    bool _armed = false;
};

/// The backend's root as the native calls see it; descriptor is -1 when unrooted.
struct RootContext {
    int descriptor = -1;
    std::string_view finalPath;

    bool rooted() const noexcept {
        return descriptor >= 0;
    }
};

/// Unrooted: the working directory and the whole path. Rooted: the opened parent folder and the final segment.
struct ResolvedPath {
    ScopedDescriptor parent;
    int directory = AT_FDCWD;
    std::string leaf;
    int errorNumber = 0;
};

struct NativeStat {
    mode_t mode = 0;
    uint64_t size = 0;
    int64_t modifiedSeconds = 0;
    int64_t modifiedNanoseconds = 0;
    int64_t accessedSeconds = 0;
    int64_t accessedNanoseconds = 0;
    uint64_t inode = 0;
    uint64_t device = 0;
};

struct Outcome {
    FileErrorInfo error;
    bool cancelled = false;
};

FileError mapErrno(int errorNumber) {
    switch (errorNumber) {
        case ENOSPC:
        case EDQUOT:
            return FileError::DiskFull;
        case EACCES:
        case EPERM:
        case EROFS:
            return FileError::AccessDenied;
        case ENOENT:
            return FileError::FileNotFound;
        case EINVAL:
        case ENAMETOOLONG:
        case EISDIR:
        case ENOTDIR:
        case ELOOP:
            return FileError::InvalidPath;
        case ENETUNREACH:
        case ENETDOWN:
        case ETIMEDOUT:
            return FileError::NetworkError;
        case EEXIST:
            return FileError::Conflict;
        default:
            return FileError::IOError;
    }
}

FileErrorInfo makeError(FileError code, std::string_view operation, const std::string& path, std::string_view reason) {
    FileErrorInfo error;
    error.code = code;
    error.message = std::format("LocalBackend: {} '{}': {}", operation, path, reason);
    error.path = path;
    return error;
}

FileErrorInfo makeSystemError(FileError code, int errorNumber, std::string_view operation, const std::string& path) {
    const std::error_code systemError(errorNumber, std::generic_category());
    FileErrorInfo error = makeError(code, operation, path, systemError.message());
    error.systemError = systemError;
    return error;
}

FileErrorInfo makeErrnoError(int errorNumber, std::string_view operation, const std::string& path) {
    return makeSystemError(mapErrno(errorNumber), errorNumber, operation, path);
}

FileErrorInfo makeEscapeError(std::string_view operation, const std::string& path) {
    return makeError(FileError::InvalidPath, operation, path, "escapes the backend root");
}

FileErrorInfo makeLinkError(std::string_view operation, const std::string& path) {
    return makeError(FileError::InvalidPath, operation, path, "is a link; links are refused under a rooted backend");
}

/// Maps an open or resolve failure: ENOENT becomes missingCode; rooted ELOOP and EXDEV are refusals.
FileErrorInfo makeOpenError(const RootContext& root, int errorNumber, FileError missingCode, std::string_view operation,
                            const std::string& path) {
    if (errorNumber == ENOENT) {
        return makeSystemError(missingCode, errorNumber, operation, path);
    }

    if (root.rooted() && errorNumber == ELOOP) {
        return makeLinkError(operation, path);
    }

    if (root.rooted() && errorNumber == EXDEV) {
        return makeEscapeError(operation, path);
    }

    return makeErrnoError(errorNumber, operation, path);
}

Outcome failed(FileErrorInfo error) {
    Outcome outcome;
    outcome.error = std::move(error);
    return outcome;
}

Outcome cancelled(std::string_view operation, const std::string& path) {
    Outcome outcome;
    outcome.cancelled = true;
    outcome.error.message = std::format("LocalBackend: {} '{}' cancelled", operation, path);
    outcome.error.path = path;
    return outcome;
}

bool succeeded(const Outcome& outcome) noexcept {
    return !outcome.cancelled && outcome.error.code == FileError::None;
}

template <typename T>
void finishWith(const Completion<T>& done, Outcome outcome, T value) {
    if (outcome.cancelled) {
        done->finishCancelled(std::move(outcome.error));
        return;
    }

    if (outcome.error.code != FileError::None) {
        done->fail(std::move(outcome.error));
        return;
    }

    done->complete(std::move(value));
}

TimePoint toTimePoint(int64_t seconds, int64_t nanoseconds) {
    const std::chrono::nanoseconds sinceEpoch = std::chrono::seconds(seconds) + std::chrono::nanoseconds(nanoseconds);
    return TimePoint(std::chrono::duration_cast<TimePoint::duration>(sinceEpoch));
}

struct timespec toTimespec(TimePoint point) {
    const int64_t total = std::chrono::duration_cast<std::chrono::nanoseconds>(point.time_since_epoch()).count();
    int64_t seconds = total / NANOSECONDS_PER_SECOND;
    int64_t remainder = total % NANOSECONDS_PER_SECOND;

    if (remainder < 0) {
        remainder += NANOSECONDS_PER_SECOND;
        seconds -= 1;
    }

    struct timespec spec {};
    spec.tv_sec = static_cast<time_t>(seconds);
    spec.tv_nsec = static_cast<long>(remainder);
    return spec;
}

Metadata metadataFrom(const NativeStat& status) {
    Metadata metadata;
    metadata.type = FileType::File;
    metadata.size = status.size;

    if (S_ISDIR(status.mode)) {
        metadata.type = FileType::Directory;
        metadata.size = 0;
    }

    metadata.modified = toTimePoint(status.modifiedSeconds, status.modifiedNanoseconds);
    metadata.accessed = toTimePoint(status.accessedSeconds, status.accessedNanoseconds);
    metadata.readOnly = (status.mode & (S_IWUSR | S_IWGRP | S_IWOTH)) == 0;
    metadata.stamp.fileId = status.inode ^ (status.device * STAMP_VOLUME_MULTIPLIER);
    metadata.stamp.modifiedNs = status.modifiedSeconds * NANOSECONDS_PER_SECOND + status.modifiedNanoseconds;
    metadata.stamp.size = metadata.size;
    return metadata;
}

#if defined(__linux__)

int statAt(int directory, const char* name, int flags, NativeStat& status) {
    struct statx buffer {};
    const unsigned int mask = STATX_TYPE | STATX_MODE | STATX_SIZE | STATX_INO | STATX_MTIME | STATX_ATIME;

    if (::statx(directory, name, AT_STATX_SYNC_AS_STAT | flags, mask, &buffer) != 0) {
        return errno;
    }

    status.mode = static_cast<mode_t>(buffer.stx_mode);
    status.size = buffer.stx_size;
    status.modifiedSeconds = buffer.stx_mtime.tv_sec;
    status.modifiedNanoseconds = buffer.stx_mtime.tv_nsec;
    status.accessedSeconds = buffer.stx_atime.tv_sec;
    status.accessedNanoseconds = buffer.stx_atime.tv_nsec;
    status.inode = buffer.stx_ino;
    status.device = static_cast<uint64_t>(makedev(buffer.stx_dev_major, buffer.stx_dev_minor));
    return 0;
}

int statDescriptor(int descriptor, NativeStat& status) {
    return statAt(descriptor, "", AT_EMPTY_PATH, status);
}

/// openat2 confined beneath directory with no symlinks anywhere; -1 with errno on failure.
int openBeneath(int directory, const char* name, int flags) {
    struct open_how how {};
    how.flags = static_cast<uint64_t>(static_cast<unsigned int>(flags | O_CLOEXEC));
    how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS;

    for (int attempt = 0; attempt < RESOLVE_ATTEMPTS; ++attempt) {
        const long descriptor = ::syscall(__NR_openat2, directory, name, &how, sizeof(how));

        if (descriptor >= 0) {
            return static_cast<int>(descriptor);
        }

        if (errno != EAGAIN && errno != EINTR) {
            return -1;
        }
    }

    return -1;
}

#else

void copyStat(const struct stat& buffer, NativeStat& status) {
    status.mode = buffer.st_mode;
    status.size = static_cast<uint64_t>(buffer.st_size);
    status.modifiedSeconds = buffer.st_mtimespec.tv_sec;
    status.modifiedNanoseconds = buffer.st_mtimespec.tv_nsec;
    status.accessedSeconds = buffer.st_atimespec.tv_sec;
    status.accessedNanoseconds = buffer.st_atimespec.tv_nsec;
    status.inode = static_cast<uint64_t>(buffer.st_ino);
    status.device = static_cast<uint64_t>(static_cast<uint32_t>(buffer.st_dev));
}

int statAt(int directory, const char* name, int flags, NativeStat& status) {
    struct stat buffer {};

    if (::fstatat(directory, name, &buffer, flags) != 0) {
        return errno;
    }

    copyStat(buffer, status);
    return 0;
}

int statDescriptor(int descriptor, NativeStat& status) {
    struct stat buffer {};

    if (::fstat(descriptor, &buffer) != 0) {
        return errno;
    }

    copyStat(buffer, status);
    return 0;
}

/// The descriptor's resolved path (F_GETPATH); 0 or the errno.
int descriptorPath(int descriptor, std::string& path) {
    char buffer[MAXPATHLEN] = {};

    if (::fcntl(descriptor, F_GETPATH, buffer) == -1) {
        return errno;
    }

    path = buffer;
    return 0;
}

/// 0 when the descriptor is the root or beneath it, EXDEV when outside, otherwise the F_GETPATH errno.
int checkInsideRoot(int descriptor, std::string_view rootFinalPath) {
    std::string resolved;
    const int errorNumber = descriptorPath(descriptor, resolved);

    if (errorNumber != 0) {
        return errorNumber;
    }

    if (resolved == rootFinalPath) {
        return 0;
    }

    if (!resolved.starts_with(rootFinalPath)) {
        return EXDEV;
    }

    if (rootFinalPath.ends_with('/') || resolved[rootFinalPath.size()] == '/') {
        return 0;
    }

    return EXDEV;
}

#endif

/// openat with O_CLOEXEC, retried on EINTR; -1 with errno on failure.
int openAt(int directory, const char* name, int flags, mode_t mode) {
    while (true) {
        const int descriptor = ::openat(directory, name, flags | O_CLOEXEC, mode);

        if (descriptor >= 0 || errno != EINTR) {
            return descriptor;
        }
    }
}

/// Opens the resolved leaf; rooted opens never follow a link.
int openLeaf(const RootContext& root, const ResolvedPath& location, int flags) {
    if (!root.rooted()) {
        return openAt(location.directory, location.leaf.c_str(), flags, 0);
    }

#if defined(__linux__)
    return openBeneath(location.directory, location.leaf.c_str(), flags);
#else
    return openAt(location.directory, location.leaf.c_str(), flags | O_NOFOLLOW, 0);
#endif
}

/// Opens one existing folder segment below current during a folder walk.
int openFolderSegment(const RootContext& root, int current, const char* segment) {
#if defined(__linux__)
    if (root.rooted()) {
        return openBeneath(current, segment, FOLDER_HANDLE_FLAGS);
    }

    return openAt(current, segment, FOLDER_HANDLE_FLAGS, 0);
#else
    int flags = FOLDER_HANDLE_FLAGS;

    if (root.rooted()) {
        flags |= O_NOFOLLOW;
    }

    return openAt(current, segment, flags, 0);
#endif
}

FileErrorInfo resolveParent(const RootContext& root, const std::string& path, FileError missingCode,
                            std::string_view operation, ResolvedPath& resolved) {
    if (!root.rooted()) {
        resolved.directory = AT_FDCWD;
        resolved.leaf = path;
        return FileErrorInfo{};
    }

    std::string parentRelative;
    resolved.leaf = ".";
    const size_t separator = path.rfind('/');

    if (separator != std::string::npos) {
        parentRelative = path.substr(0, separator);
        resolved.leaf = path.substr(separator + 1);
    } else if (!path.empty()) {
        resolved.leaf = path;
    }

    const char* parentName = ".";

    if (!parentRelative.empty()) {
        parentName = parentRelative.c_str();
    }

#if defined(__linux__)
    const int descriptor = openBeneath(root.descriptor, parentName, FOLDER_HANDLE_FLAGS);
#else
    const int descriptor = openAt(root.descriptor, parentName, FOLDER_HANDLE_FLAGS, 0);
#endif

    if (descriptor < 0) {
        resolved.errorNumber = errno;
        return makeOpenError(root, resolved.errorNumber, missingCode, operation, path);
    }

    resolved.parent.reset(descriptor);
    resolved.directory = descriptor;

#if defined(__APPLE__)
    const int containment = checkInsideRoot(descriptor, root.finalPath);

    if (containment != 0) {
        resolved.errorNumber = containment;
        return makeOpenError(root, containment, missingCode, operation, path);
    }
#endif

    return FileErrorInfo{};
}

std::string parentOf(const std::string& path) {
    const size_t separator = path.rfind('/');

    if (separator == std::string::npos) {
        return std::string();
    }

    if (separator == 0) {
        return std::string("/");
    }

    return path.substr(0, separator);
}

std::string finalComponent(const std::string& leaf) {
    const size_t separator = leaf.rfind('/');

    if (separator == std::string::npos) {
        return leaf;
    }

    return leaf.substr(separator + 1);
}

std::string siblingOf(const std::string& leaf, const std::string& name) {
    const size_t separator = leaf.rfind('/');

    if (separator == std::string::npos) {
        return name;
    }

    return leaf.substr(0, separator + 1) + name;
}

/// Clears O_NONBLOCK, which opens use so a FIFO cannot block before its type is checked; 0 or the errno.
int clearNonBlocking(int descriptor) {
    const int flags = ::fcntl(descriptor, F_GETFL);

    if (flags == -1) {
        return errno;
    }

    if ((flags & O_NONBLOCK) == 0) {
        return 0;
    }

    if (::fcntl(descriptor, F_SETFL, flags & ~O_NONBLOCK) == -1) {
        return errno;
    }

    return 0;
}

FileErrorInfo requireRegularFile(int descriptor, std::string_view operation, const std::string& path,
                                 NativeStat& status) {
    int errorNumber = statDescriptor(descriptor, status);

    if (errorNumber != 0) {
        return makeErrnoError(errorNumber, operation, path);
    }

    if (S_ISDIR(status.mode)) {
        return makeError(FileError::InvalidPath, operation, path, "is a folder, not a file");
    }

    if (!S_ISREG(status.mode)) {
        return makeError(FileError::InvalidPath, operation, path, "is not a regular file");
    }

    errorNumber = clearNonBlocking(descriptor);

    if (errorNumber != 0) {
        return makeErrnoError(errorNumber, operation, path);
    }

    return FileErrorInfo{};
}

/// Conflict when the resolved leaf exists (links included), None when it is absent.
FileErrorInfo requireAbsent(const RootContext& root, const ResolvedPath& location, std::string_view operation,
                            const std::string& path) {
    NativeStat status;
    const int errorNumber = statAt(location.directory, location.leaf.c_str(), AT_SYMLINK_NOFOLLOW, status);

    if (errorNumber == 0) {
        return makeError(FileError::Conflict, operation, path, "already exists");
    }

    if (errorNumber == ENOENT) {
        return FileErrorInfo{};
    }

    return makeOpenError(root, errorNumber, FileError::InvalidPath, operation, path);
}

/// The destination must still be absent at the commit itself. Never fall back to replacing renameat: another
/// process can create the destination after requireAbsent, outside the service's writer table.
int renameWithoutReplacing(int fromDirectory, const char* from, int toDirectory, const char* to) {
#if defined(__linux__)
    const int result = ::renameat2(fromDirectory, from, toDirectory, to, RENAME_NOREPLACE);
#else
    const int result = ::renameatx_np(fromDirectory, from, toDirectory, to, RENAME_EXCL);
#endif

    return result == 0 ? 0 : errno;
}

FileErrorInfo renameCommitError(int errorNumber, bool sourceIsDirectory, std::string_view operation,
                                const std::string& path) {
    // Some filesystems reject the exclusive flag with EINVAL. For directories that errno can also mean an
    // invalid move into a descendant, so retain InvalidPath rather than hiding a bad caller path.
    if (errorNumber == ENOSYS || errorNumber == EOPNOTSUPP || (errorNumber == EINVAL && !sourceIsDirectory)) {
        return makeSystemError(FileError::Unsupported, errorNumber, operation, path);
    }

    return makeErrnoError(errorNumber, operation, path);
}

/// A same-inode destination can be a hard link or a differently-cased lookup of the source. Only the exact
/// directory entry proves a no-op: reporting success for a case-only lookup would leave the old spelling intact.
bool hasExactDestinationName(const ResolvedPath& destination) {
    const std::string parent = parentOf(destination.leaf);
    const std::string name = finalComponent(destination.leaf);
    ScopedDescriptor directory(openAt(destination.directory, parent.empty() ? "." : parent.c_str(),
                                       O_RDONLY | O_DIRECTORY, 0));

    if (!directory.valid()) {
        return false;
    }

    DIR* stream = ::fdopendir(directory.get());

    if (stream == nullptr) {
        return false;
    }

    directory.release();
    ScopedDirectoryStream entries(stream);

    while (const struct dirent* entry = ::readdir(entries.get())) {
        if (name == entry->d_name) {
            return true;
        }
    }

    return false;
}

FileErrorInfo writeAll(int descriptor, const uint8_t* bytes, size_t count, size_t chunkBytes,
                       std::string_view operation, const std::string& path) {
    size_t written = 0;

    while (written < count) {
        size_t chunk = count - written;

        if (chunk > chunkBytes) {
            chunk = chunkBytes;
        }

        const ssize_t result = ::write(descriptor, bytes + written, chunk);

        if (result < 0) {
            const int errorNumber = errno;

            if (errorNumber == EINTR) {
                continue;
            }

            return makeErrnoError(errorNumber, operation, path);
        }

        if (result == 0) {
            return makeError(FileError::IOError, operation, path, "the write made no progress");
        }

        written += static_cast<size_t>(result);
    }

    return FileErrorInfo{};
}

FileErrorInfo flushFile(int descriptor, std::string_view operation, const std::string& path) {
#if defined(__APPLE__)
    if (::fcntl(descriptor, F_FULLFSYNC) != -1) {
        return FileErrorInfo{};
    }
#endif

    while (::fsync(descriptor) != 0) {
        const int errorNumber = errno;

        if (errorNumber != EINTR) {
            return makeErrnoError(errorNumber, operation, path);
        }
    }

    return FileErrorInfo{};
}

/// Creates every missing folder of path; shared by createFolder and writeFile's createParents.
FileErrorInfo createFolders(const RootContext& root, const std::string& path, std::string_view operation,
                            const std::string& reportPath) {
    if (!root.rooted()) {
        // Prefix strings, not descriptors: opening ancestors would need read permission on macOS.
        std::string prefix;

        if (path.starts_with('/')) {
            prefix = "/";
        }

        size_t position = 0;

        while (position < path.size()) {
            size_t end = path.find('/', position);

            if (end == std::string::npos) {
                end = path.size();
            }

            const std::string segment = path.substr(position, end - position);
            position = end + 1;

            if (segment.empty() || segment == ".") {
                continue;
            }

            if (!prefix.empty() && !prefix.ends_with('/')) {
                prefix += '/';
            }

            prefix += segment;

            if (::mkdirat(AT_FDCWD, prefix.c_str(), 0777) == 0) {
                continue;
            }

            int errorNumber = errno;

            if (errorNumber == EEXIST) {
                NativeStat status;
                errorNumber = statAt(AT_FDCWD, prefix.c_str(), 0, status);

                if (errorNumber == 0 && S_ISDIR(status.mode)) {
                    continue;
                }

                if (errorNumber == 0) {
                    errorNumber = ENOTDIR;
                }
            }

            return makeOpenError(root, errorNumber, FileError::InvalidPath, operation, reportPath);
        }

        return FileErrorInfo{};
    }

    ScopedDescriptor owned;
    int current = root.descriptor;
    size_t start = 0;

    while (start < path.size()) {
        size_t end = path.find('/', start);

        if (end == std::string::npos) {
            end = path.size();
        }

        const std::string segment = path.substr(start, end - start);
        start = end + 1;

        if (segment.empty() || segment == ".") {
            continue;
        }

        int mkdirError = 0;

        if (::mkdirat(current, segment.c_str(), 0777) != 0) {
            const int errorNumber = errno;

            if (errorNumber != EEXIST) {
                mkdirError = errorNumber;
            }
        }

        const int next = openFolderSegment(root, current, segment.c_str());

        if (next < 0) {
            int errorNumber = errno;

            if (mkdirError != 0) {
                errorNumber = mkdirError;
            }

            return makeOpenError(root, errorNumber, FileError::InvalidPath, operation, reportPath);
        }

        owned.reset(next);
        current = next;

#if defined(__APPLE__)
        if (root.rooted()) {
            const int containment = checkInsideRoot(next, root.finalPath);

            if (containment != 0) {
                return makeOpenError(root, containment, FileError::InvalidPath, operation, reportPath);
            }
        }
#endif
    }

    return FileErrorInfo{};
}

/// Creates <destination leaf>.tmp<random> exclusively next to the destination and arms temp to remove it.
FileErrorInfo createTemp(const ResolvedPath& destination, mode_t mode, ScopedTempFile& temp, ScopedDescriptor& file,
                         std::string_view operation, const std::string& reportPath) {
    std::random_device randomSource;
    const std::string baseName = finalComponent(destination.leaf);

    for (int attempt = 0; attempt < TEMP_NAME_ATTEMPTS; ++attempt) {
        std::string name = siblingOf(destination.leaf, std::format("{}.tmp{}", baseName, randomSource()));
        const int descriptor = openAt(destination.directory, name.c_str(), O_WRONLY | O_CREAT | O_EXCL, mode);

        if (descriptor >= 0) {
            file.reset(descriptor);
            temp.track(destination.directory, std::move(name));
            return FileErrorInfo{};
        }

        const int errorNumber = errno;

        if (errorNumber == ENOENT) {
            return makeSystemError(FileError::InvalidPath, errorNumber, operation, reportPath);
        }

        if (errorNumber != EEXIST) {
            return makeErrnoError(errorNumber, operation, reportPath);
        }
    }

    return makeError(FileError::Conflict, operation, reportPath, "no free temporary name next to the destination");
}

#if defined(__linux__)

Outcome copyThroughBuffer(int sourceDescriptor, int targetDescriptor, size_t chunkBytes,
                          const OperationBase& operation, const std::string& path) {
    constexpr std::string_view OPERATION = "copy";
    std::vector<uint8_t> buffer(chunkBytes);

    while (true) {
        if (operation.cancelRequested()) {
            return cancelled(OPERATION, path);
        }

        const ssize_t got = ::read(sourceDescriptor, buffer.data(), buffer.size());

        if (got < 0) {
            const int errorNumber = errno;

            if (errorNumber == EINTR) {
                continue;
            }

            return failed(makeErrnoError(errorNumber, OPERATION, path));
        }

        if (got == 0) {
            return Outcome{};
        }

        FileErrorInfo error =
            writeAll(targetDescriptor, buffer.data(), static_cast<size_t>(got), chunkBytes, OPERATION, path);

        if (error.code != FileError::None) {
            return failed(std::move(error));
        }
    }
}

/// copy_file_range from the current offsets, then a buffered copy when the kernel cannot copy these files.
Outcome copyBytes(int sourceDescriptor, int targetDescriptor, size_t chunkBytes, const OperationBase& operation,
                  const std::string& path) {
    constexpr std::string_view OPERATION = "copy";

    while (true) {
        if (operation.cancelRequested()) {
            return cancelled(OPERATION, path);
        }

        const ssize_t copied = ::copy_file_range(sourceDescriptor, nullptr, targetDescriptor, nullptr, chunkBytes, 0);

        if (copied > 0) {
            continue;
        }

        if (copied == 0) {
            return Outcome{};
        }

        const int errorNumber = errno;

        if (errorNumber == EINTR) {
            continue;
        }

        if (errorNumber == EXDEV || errorNumber == ENOSYS || errorNumber == EOPNOTSUPP || errorNumber == EINVAL) {
            break;
        }

        return failed(makeErrnoError(errorNumber, OPERATION, path));
    }

    return copyThroughBuffer(sourceDescriptor, targetDescriptor, chunkBytes, operation, path);
}

Outcome fillTemp(int sourceDescriptor, mode_t mode, const ResolvedPath& destination, size_t chunkBytes,
                 const OperationBase& operation, const std::string& from, const std::string& to,
                 ScopedTempFile& temp) {
    constexpr std::string_view OPERATION = "copy";
    ScopedDescriptor tempFile;
    FileErrorInfo error = createTemp(destination, mode, temp, tempFile, OPERATION, to);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    if (::ioctl(tempFile.get(), FICLONE, sourceDescriptor) != 0) {
        const std::error_code reason(errno, std::generic_category());
        ENTROPY_LOG_DEBUG(std::format("LocalBackend: FICLONE unavailable for '{}' ({}), copying the bytes", from,
                                      reason.message()));

        Outcome copied = copyBytes(sourceDescriptor, tempFile.get(), chunkBytes, operation, from);

        if (!succeeded(copied)) {
            return copied;
        }
    }

    error = flushFile(tempFile.get(), OPERATION, to);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    return Outcome{};
}

#else

Outcome fillTemp(int sourceDescriptor, mode_t mode, const ResolvedPath& destination, size_t chunkBytes,
                 const OperationBase& operation, const std::string& from, const std::string& to,
                 ScopedTempFile& temp) {
    constexpr std::string_view OPERATION = "copy";
    std::random_device randomSource;
    const std::string baseName = finalComponent(destination.leaf);

    for (int attempt = 0; attempt < TEMP_NAME_ATTEMPTS; ++attempt) {
        std::string name = siblingOf(destination.leaf, std::format("{}.tmp{}", baseName, randomSource()));
        const int cloned = ::fclonefileat(sourceDescriptor, destination.directory, name.c_str(), 0);

        if (cloned == 0) {
            temp.track(destination.directory, std::move(name));
            const int descriptor = openAt(destination.directory, temp.name().c_str(), O_RDONLY | O_NOFOLLOW, 0);

            if (descriptor < 0) {
                const int errorNumber = errno;
                return failed(makeErrnoError(errorNumber, OPERATION, to));
            }

            ScopedDescriptor tempFile(descriptor);
            FileErrorInfo error = flushFile(tempFile.get(), OPERATION, to);

            if (error.code != FileError::None) {
                return failed(std::move(error));
            }

            return Outcome{};
        }

        const int errorNumber = errno;

        if (errorNumber == ENOTSUP || errorNumber == EXDEV) {
            const std::error_code reason(errorNumber, std::generic_category());
            ENTROPY_LOG_DEBUG(std::format("LocalBackend: clonefile unavailable for '{}' ({}), copying the bytes",
                                          from, reason.message()));
            break;
        }

        if (errorNumber == ENOENT) {
            return failed(makeSystemError(FileError::InvalidPath, errorNumber, OPERATION, to));
        }

        if (errorNumber != EEXIST) {
            return failed(makeErrnoError(errorNumber, OPERATION, to));
        }
    }

    if (operation.cancelRequested()) {
        return cancelled(OPERATION, from);
    }

    ScopedDescriptor tempFile;
    FileErrorInfo error = createTemp(destination, mode, temp, tempFile, OPERATION, to);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    if (::fcopyfile(sourceDescriptor, tempFile.get(), nullptr, COPYFILE_DATA) != 0) {
        const int copyErrorNumber = errno;
        return failed(makeErrnoError(copyErrorNumber, OPERATION, from));
    }

    error = flushFile(tempFile.get(), OPERATION, to);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    return Outcome{};
}

#endif

Outcome readFileAt(const RootContext& root, const std::string& path, const ReadOptions& options, size_t chunkBytes,
                   const OperationBase& operation, std::vector<uint8_t>& result) {
    constexpr std::string_view OPERATION = "read";
    ResolvedPath location;
    FileErrorInfo error = resolveParent(root, path, FileError::FileNotFound, OPERATION, location);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    const int descriptor = openLeaf(root, location, O_RDONLY | O_NONBLOCK);

    if (descriptor < 0) {
        const int errorNumber = errno;
        return failed(makeOpenError(root, errorNumber, FileError::FileNotFound, OPERATION, path));
    }

    ScopedDescriptor file(descriptor);
    NativeStat status;
    error = requireRegularFile(file.get(), OPERATION, path, status);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    if (options.offset >= status.size) {
        return Outcome{};
    }

    uint64_t count = status.size - options.offset;

    if (options.length && *options.length < count) {
        count = *options.length;
    }

    result.resize(static_cast<size_t>(count));
    size_t filled = 0;

    while (filled < result.size()) {
        if (operation.cancelRequested()) {
            return cancelled(OPERATION, path);
        }

        size_t chunk = result.size() - filled;

        if (chunk > chunkBytes) {
            chunk = chunkBytes;
        }

        const off_t position = static_cast<off_t>(options.offset + filled);
        const ssize_t got = ::pread(file.get(), result.data() + filled, chunk, position);

        if (got < 0) {
            const int errorNumber = errno;

            if (errorNumber == EINTR) {
                continue;
            }

            return failed(makeErrnoError(errorNumber, OPERATION, path));
        }

        if (got == 0) {
            break;
        }

        filled += static_cast<size_t>(got);
    }

    result.resize(filled);
    return Outcome{};
}

/// Opens or creates path for writing without truncating it; errorNumber is the failing errno.
FileErrorInfo openForWrite(const RootContext& root, const std::string& path, ScopedDescriptor& file,
                           int& errorNumber) {
    constexpr std::string_view OPERATION = "write";
    ResolvedPath location;
    FileErrorInfo error = resolveParent(root, path, FileError::InvalidPath, OPERATION, location);
    errorNumber = location.errorNumber;

    if (error.code != FileError::None) {
        return error;
    }

    int flags = O_WRONLY | O_CREAT | O_NONBLOCK;

    if (root.rooted()) {
        flags |= O_NOFOLLOW;
    }

    const int descriptor = openAt(location.directory, location.leaf.c_str(), flags, 0666);

    if (descriptor < 0) {
        errorNumber = errno;

        if (errorNumber == ENXIO) {
            return makeError(FileError::InvalidPath, OPERATION, path, "is not a regular file");
        }

        return makeOpenError(root, errorNumber, FileError::InvalidPath, OPERATION, path);
    }

    file.reset(descriptor);
    return FileErrorInfo{};
}

Outcome writeFileAt(const RootContext& root, const std::string& path, const std::vector<uint8_t>& data,
                    const WriteOptions& options, size_t chunkBytes) {
    constexpr std::string_view OPERATION = "write";
    ScopedDescriptor file;
    int errorNumber = 0;
    FileErrorInfo error = openForWrite(root, path, file, errorNumber);

    if (errorNumber == ENOENT && options.createParents) {
        error = createFolders(root, parentOf(path), OPERATION, path);

        if (error.code == FileError::None) {
            error = openForWrite(root, path, file, errorNumber);
        }
    }

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    NativeStat status;
    error = requireRegularFile(file.get(), OPERATION, path, status);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    error = writeAll(file.get(), data.data(), data.size(), chunkBytes, OPERATION, path);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    while (::ftruncate(file.get(), static_cast<off_t>(data.size())) != 0) {
        errorNumber = errno;

        if (errorNumber != EINTR) {
            return failed(makeErrnoError(errorNumber, OPERATION, path));
        }
    }

    return Outcome{};
}

Outcome getMetadataAt(const RootContext& root, const std::string& path, Metadata& result) {
    constexpr std::string_view OPERATION = "get metadata";
    ResolvedPath location;
    FileErrorInfo error = resolveParent(root, path, FileError::FileNotFound, OPERATION, location);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    int flags = 0;

    if (root.rooted()) {
        flags = AT_SYMLINK_NOFOLLOW;
    }

    NativeStat status;
    const int errorNumber = statAt(location.directory, location.leaf.c_str(), flags, status);

    if (errorNumber != 0) {
        return failed(makeOpenError(root, errorNumber, FileError::FileNotFound, OPERATION, path));
    }

    if (root.rooted() && S_ISLNK(status.mode)) {
        return failed(makeLinkError(OPERATION, path));
    }

    result = metadataFrom(status);
    return Outcome{};
}

Outcome setMetadataAt(const RootContext& root, const std::string& path, const MetadataUpdate& update) {
    constexpr std::string_view OPERATION = "set metadata";
    ResolvedPath location;
    FileErrorInfo error = resolveParent(root, path, FileError::FileNotFound, OPERATION, location);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    // Rooted changes act on a descriptor opened without following links, so a leaf swapped for a link after the
    // type check cannot redirect them. Unrooted paths follow links by design.
    ScopedDescriptor file;
    NativeStat status;
    int errorNumber = 0;
    bool pathOnly = false;

    if (root.rooted()) {
        int descriptor = openLeaf(root, location, O_RDONLY | O_NONBLOCK);

#if defined(__linux__)
        if (descriptor < 0 && (errno == EACCES || errno == EPERM)) {
            // Owners can change metadata without read permission. Keep the same no-link open and descriptor
            // checks, but use the empty-path metadata primitives for this O_PATH descriptor.
            descriptor = openLeaf(root, location, O_PATH);
            pathOnly = descriptor >= 0;
        }
#endif

        if (descriptor < 0) {
            errorNumber = errno;

            if (errorNumber == ENXIO) {
                return failed(makeError(FileError::InvalidPath, OPERATION, path, "is not a regular file or folder"));
            }

            return failed(makeOpenError(root, errorNumber, FileError::FileNotFound, OPERATION, path));
        }

        file.reset(descriptor);
        errorNumber = statDescriptor(file.get(), status);
    } else {
        errorNumber = statAt(location.directory, location.leaf.c_str(), 0, status);
    }

    if (errorNumber != 0) {
        return failed(makeOpenError(root, errorNumber, FileError::FileNotFound, OPERATION, path));
    }

    if (root.rooted() && !S_ISREG(status.mode) && !S_ISDIR(status.mode)) {
        return failed(makeError(FileError::InvalidPath, OPERATION, path, "is not a regular file or folder"));
    }

    // Apply permissions first: an unsupported O_PATH chmod must not leave timestamps changed.
    if (update.readOnly) {
        mode_t mode = static_cast<mode_t>(status.mode & 07777);

        if (*update.readOnly) {
            mode = static_cast<mode_t>(mode & ~static_cast<mode_t>(S_IWUSR | S_IWGRP | S_IWOTH));
        } else {
            mode = static_cast<mode_t>(mode | S_IWUSR);
        }

        int result = 0;

#if defined(__linux__)
        if (pathOnly) {
#if defined(__NR_fchmodat2)
            result = static_cast<int>(::syscall(__NR_fchmodat2, file.get(), "", mode, AT_EMPTY_PATH));
#else
            errno = ENOSYS;
            result = -1;
#endif
        } else
#endif
        if (root.rooted()) {
            result = ::fchmod(file.get(), mode);
        } else {
            result = ::fchmodat(location.directory, location.leaf.c_str(), mode, 0);
        }

        if (result != 0) {
            errorNumber = errno;

            if (pathOnly && (errorNumber == ENOSYS || errorNumber == EINVAL || errorNumber == EOPNOTSUPP)) {
                return failed(makeSystemError(FileError::Unsupported, errorNumber, OPERATION, path));
            }

            return failed(makeErrnoError(errorNumber, OPERATION, path));
        }
    }

    if (update.modified || update.accessed) {
        struct timespec times[2] = {};
        times[0].tv_nsec = UTIME_OMIT;
        times[1].tv_nsec = UTIME_OMIT;

        if (update.accessed) {
            times[0] = toTimespec(*update.accessed);
        }

        if (update.modified) {
            times[1] = toTimespec(*update.modified);
        }

        int result = 0;

#if defined(__linux__)
        if (pathOnly) {
            result = ::utimensat(file.get(), "", times, AT_EMPTY_PATH);
        } else
#endif
        if (root.rooted()) {
            result = ::futimens(file.get(), times);
        } else {
            result = ::utimensat(location.directory, location.leaf.c_str(), times, 0);
        }

        if (result != 0) {
            errorNumber = errno;

            if (pathOnly && (errorNumber == ENOSYS || errorNumber == EINVAL || errorNumber == EOPNOTSUPP)) {
                return failed(makeSystemError(FileError::Unsupported, errorNumber, OPERATION, path));
            }

            return failed(makeErrnoError(errorNumber, OPERATION, path));
        }
    }

    return Outcome{};
}

Outcome enumerateAt(const RootContext& root, const std::string& path, bool withDetails,
                    const OperationBase& operation, std::vector<DirectoryEntry>& result) {
    constexpr std::string_view OPERATION = "list";
    ResolvedPath location;
    FileErrorInfo error = resolveParent(root, path, FileError::FileNotFound, OPERATION, location);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    const int descriptor = openLeaf(root, location, O_RDONLY | O_DIRECTORY);

    if (descriptor < 0) {
        const int errorNumber = errno;
        return failed(makeOpenError(root, errorNumber, FileError::FileNotFound, OPERATION, path));
    }

    ScopedDescriptor folderFile(descriptor);
    DIR* stream = ::fdopendir(folderFile.get());

    if (stream == nullptr) {
        const int errorNumber = errno;
        return failed(makeErrnoError(errorNumber, OPERATION, path));
    }

    folderFile.release();
    ScopedDirectoryStream folder(stream);
    int entryFlags = 0;

    if (root.rooted()) {
        entryFlags = AT_SYMLINK_NOFOLLOW;
    }

    while (true) {
        if (operation.cancelRequested()) {
            return cancelled(OPERATION, path);
        }

        errno = 0;
        const struct dirent* entry = ::readdir(folder.get());

        if (entry == nullptr) {
            const int errorNumber = errno;

            if (errorNumber != 0) {
                return failed(makeErrnoError(errorNumber, OPERATION, path));
            }

            break;
        }

        const std::string_view name(entry->d_name);

        if (name == "." || name == "..") {
            continue;
        }

        DirectoryEntry listed;
        listed.name = std::string(name);
        listed.type = FileType::File;
        bool needsStat = withDetails;

        if (entry->d_type == DT_DIR) {
            listed.type = FileType::Directory;
        } else if (entry->d_type == DT_LNK || entry->d_type == DT_UNKNOWN) {
            needsStat = true;
        }

        if (needsStat) {
            NativeStat status;
            int errorNumber = statAt(dirfd(folder.get()), entry->d_name, entryFlags, status);

            if ((errorNumber == ENOENT || errorNumber == ELOOP) && entryFlags == 0) {
                errorNumber = statAt(dirfd(folder.get()), entry->d_name, AT_SYMLINK_NOFOLLOW, status);
            }

            if (errorNumber == ENOENT) {
                continue;
            }

            if (errorNumber != 0 && withDetails) {
                return failed(makeErrnoError(errorNumber, OPERATION, path));
            }

            if (errorNumber == 0) {
                listed.type = FileType::File;

                if (S_ISDIR(status.mode)) {
                    listed.type = FileType::Directory;
                }

                if (withDetails) {
                    listed.details = metadataFrom(status);
                }
            }
        }

        result.push_back(std::move(listed));
    }

    return Outcome{};
}

Outcome removeAt(const RootContext& root, const std::string& path) {
    constexpr std::string_view OPERATION = "remove";
    ResolvedPath location;
    FileErrorInfo error = resolveParent(root, path, FileError::FileNotFound, OPERATION, location);

    if (location.errorNumber == ENOENT) {
        return Outcome{};
    }

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    NativeStat status;
    int errorNumber = statAt(location.directory, location.leaf.c_str(), AT_SYMLINK_NOFOLLOW, status);

    if (errorNumber == ENOENT) {
        return Outcome{};
    }

    if (errorNumber != 0) {
        return failed(makeOpenError(root, errorNumber, FileError::FileNotFound, OPERATION, path));
    }

    if (S_ISDIR(status.mode)) {
        return failed(makeError(FileError::InvalidPath, OPERATION, path, "is a folder, not a file"));
    }

    if (root.rooted() && S_ISLNK(status.mode)) {
        return failed(makeLinkError(OPERATION, path));
    }

    if (::unlinkat(location.directory, location.leaf.c_str(), 0) != 0) {
        errorNumber = errno;

        if (errorNumber == ENOENT) {
            return Outcome{};
        }

        return failed(makeErrnoError(errorNumber, OPERATION, path));
    }

    return Outcome{};
}

Outcome renameAt(const RootContext& root, const std::string& from, const std::string& to) {
    constexpr std::string_view OPERATION = "rename";
    ResolvedPath source;
    FileErrorInfo error = resolveParent(root, from, FileError::FileNotFound, OPERATION, source);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    NativeStat sourceStatus;
    int errorNumber = statAt(source.directory, source.leaf.c_str(), AT_SYMLINK_NOFOLLOW, sourceStatus);

    if (errorNumber != 0) {
        return failed(makeOpenError(root, errorNumber, FileError::FileNotFound, OPERATION, from));
    }

    if (root.rooted() && S_ISLNK(sourceStatus.mode)) {
        return failed(makeLinkError(OPERATION, from));
    }

    if (from == to) {
        return Outcome{};
    }

    ResolvedPath destination;
    error = resolveParent(root, to, FileError::InvalidPath, OPERATION, destination);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    NativeStat destinationStatus;
    errorNumber = statAt(destination.directory, destination.leaf.c_str(), AT_SYMLINK_NOFOLLOW, destinationStatus);

    if (errorNumber == 0) {
        const bool sameFile =
            destinationStatus.device == sourceStatus.device && destinationStatus.inode == sourceStatus.inode;

        if (!sameFile) {
            return failed(makeError(FileError::Conflict, OPERATION, to, "already exists"));
        }
    } else if (errorNumber != ENOENT) {
        return failed(makeOpenError(root, errorNumber, FileError::InvalidPath, OPERATION, to));
    }

    errorNumber = renameWithoutReplacing(source.directory, source.leaf.c_str(), destination.directory,
                                         destination.leaf.c_str());

    if (errorNumber != 0) {
        // Renaming two hard links to the same file is a no-op. Apple also handles a case-only rename inside
        // its exclusive primitive; do not use a replacing fallback for either case.
        if (errorNumber == EEXIST) {
            NativeStat currentSource;
            NativeStat currentDestination;

            if (statAt(source.directory, source.leaf.c_str(), AT_SYMLINK_NOFOLLOW, currentSource) == 0 &&
                statAt(destination.directory, destination.leaf.c_str(), AT_SYMLINK_NOFOLLOW, currentDestination) == 0 &&
                currentSource.device == currentDestination.device && currentSource.inode == currentDestination.inode) {
                if (hasExactDestinationName(destination)) {
                    return Outcome{};
                }

                return failed(makeError(FileError::Unsupported, OPERATION, to,
                                        "the filesystem cannot perform this case-only rename without replacement"));
            }
        }

        if (errorNumber == ENOENT) {
            return failed(makeSystemError(FileError::InvalidPath, errorNumber, OPERATION, to));
        }

        return failed(renameCommitError(errorNumber, S_ISDIR(sourceStatus.mode), OPERATION, to));
    }

    return Outcome{};
}

Outcome copyAt(const RootContext& root, const std::string& from, const std::string& to, size_t chunkBytes,
               const OperationBase& operation) {
    constexpr std::string_view OPERATION = "copy";
    ResolvedPath source;
    FileErrorInfo error = resolveParent(root, from, FileError::FileNotFound, OPERATION, source);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    const int descriptor = openLeaf(root, source, O_RDONLY | O_NONBLOCK);

    if (descriptor < 0) {
        const int errorNumber = errno;
        return failed(makeOpenError(root, errorNumber, FileError::FileNotFound, OPERATION, from));
    }

    ScopedDescriptor sourceFile(descriptor);
    NativeStat sourceStatus;
    error = requireRegularFile(sourceFile.get(), OPERATION, from, sourceStatus);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    ResolvedPath destination;
    error = resolveParent(root, to, FileError::InvalidPath, OPERATION, destination);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    error = requireAbsent(root, destination, OPERATION, to);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    if (operation.cancelRequested()) {
        return cancelled(OPERATION, from);
    }

    const mode_t mode = static_cast<mode_t>(sourceStatus.mode & 0777);
    ScopedTempFile temp;
    Outcome filled = fillTemp(sourceFile.get(), mode, destination, chunkBytes, operation, from, to, temp);

    if (!succeeded(filled)) {
        return filled;
    }

    if (operation.cancelRequested()) {
        return cancelled(OPERATION, from);
    }

    error = requireAbsent(root, destination, OPERATION, to);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    const int renameError = renameWithoutReplacing(destination.directory, temp.name().c_str(), destination.directory,
                                                   destination.leaf.c_str());

    if (renameError != 0) {
        if (renameError == ENOENT) {
            return failed(makeSystemError(FileError::InvalidPath, renameError, OPERATION, to));
        }

        return failed(renameCommitError(renameError, false, OPERATION, to));
    }

    temp.keep();
    return Outcome{};
}

/// Stats the destination, following links only on an unrooted backend (as getMetadata does); a folder or a rooted
/// link is refused, absence is not an error.
FileErrorInfo inspectDestination(const RootContext& root, const ResolvedPath& destination, std::string_view operation,
                                 const std::string& path, NativeStat& status, bool& exists) {
    exists = false;
    int statFlags = 0;

    if (root.rooted()) {
        statFlags = AT_SYMLINK_NOFOLLOW;
    }

    const int errorNumber = statAt(destination.directory, destination.leaf.c_str(), statFlags, status);

    if (errorNumber == ENOENT) {
        return FileErrorInfo{};
    }

    if (errorNumber != 0) {
        return makeOpenError(root, errorNumber, FileError::InvalidPath, operation, path);
    }

    exists = true;

    if (S_ISDIR(status.mode)) {
        return makeError(FileError::InvalidPath, operation, path, "is a folder, not a file");
    }

    if (root.rooted() && S_ISLNK(status.mode)) {
        return makeLinkError(operation, path);
    }

    return FileErrorInfo{};
}

/// Resolves path's parent and creates an empty sibling temp in it, creating missing folders with createParents.
FileErrorInfo prepareTemp(const RootContext& root, const std::string& path, const WriteOptions& options,
                          std::string_view operation, ResolvedPath& destination, ScopedTempFile& temp,
                          ScopedDescriptor& file) {
    FileErrorInfo error = resolveParent(root, path, FileError::InvalidPath, operation, destination);

    if (error.code != FileError::None && destination.errorNumber == ENOENT && options.createParents) {
        error = createFolders(root, parentOf(path), operation, path);

        if (error.code == FileError::None) {
            destination.errorNumber = 0;
            error = resolveParent(root, path, FileError::InvalidPath, operation, destination);
        }
    }

    if (error.code != FileError::None) {
        return error;
    }

    NativeStat status;
    bool exists = false;
    error = inspectDestination(root, destination, operation, path, status, exists);

    if (error.code != FileError::None) {
        return error;
    }

    error = createTemp(destination, 0666, temp, file, operation, path);
    const bool missingParent = error.systemError && error.systemError->value() == ENOENT;

    if (!root.rooted() && error.code == FileError::InvalidPath && missingParent && options.createParents) {
        error = createFolders(root, parentOf(path), operation, path);

        if (error.code == FileError::None) {
            error = createTemp(destination, 0666, temp, file, operation, path);
        }
    }

    return error;
}

/// Flushes the temp and renames it over the destination, carrying the destination's mode to it.
Outcome replaceDestination(const RootContext& root, const ResolvedPath& destination, ScopedTempFile& temp, int file,
                           const std::optional<ChangeStamp>& ifUnchanged, const OperationBase& operation,
                           std::string_view operationName, const std::string& path, ChangeStamp& stamp) {
    FileErrorInfo error = flushFile(file, operationName, path);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

#if defined(__APPLE__)
    if (root.rooted()) {
        const int containment = checkInsideRoot(destination.directory, root.finalPath);

        if (containment != 0) {
            return failed(makeOpenError(root, containment, FileError::InvalidPath, operationName, path));
        }
    }
#endif

    NativeStat status;
    bool exists = false;
    error = inspectDestination(root, destination, operationName, path, status, exists);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    if (exists && (status.mode & (S_IWUSR | S_IWGRP | S_IWOTH)) == 0) {
        return failed(makeError(FileError::AccessDenied, operationName, path, "is read-only"));
    }

    if (ifUnchanged && !exists) {
        return failed(makeError(FileError::Conflict, operationName, path, "the file no longer exists"));
    }

    if (ifUnchanged && metadataFrom(status).stamp != *ifUnchanged) {
        return failed(makeError(FileError::Conflict, operationName, path, "the file changed since it was read"));
    }

    if (exists && S_ISREG(status.mode)) {
        if (::fchmod(file, static_cast<mode_t>(status.mode & 07777)) != 0) {
            const int errorNumber = errno;
            return failed(makeErrnoError(errorNumber, operationName, path));
        }
    }

    if (operation.cancelRequested()) {
        return cancelled(operationName, path);
    }

    const int renamed =
        ::renameat(destination.directory, temp.name().c_str(), destination.directory, destination.leaf.c_str());

    if (renamed != 0) {
        const int errorNumber = errno;

        if (errorNumber == ENOENT) {
            return failed(makeSystemError(FileError::InvalidPath, errorNumber, operationName, path));
        }

        return failed(makeErrnoError(errorNumber, operationName, path));
    }

    temp.keep();
    NativeStat committed;
    const int errorNumber = statDescriptor(file, committed);

    if (errorNumber != 0) {
        return failed(makeErrnoError(errorNumber, operationName, path));
    }

    stamp = metadataFrom(committed).stamp;
    return Outcome{};
}

/// replaceDestination, removing the temp whenever nothing was committed.
Outcome commitTemp(const RootContext& root, const ResolvedPath& destination, ScopedTempFile& temp, int file,
                   const std::optional<ChangeStamp>& ifUnchanged, const OperationBase& operation,
                   std::string_view operationName, const std::string& path, ChangeStamp& stamp) {
    Outcome outcome =
        replaceDestination(root, destination, temp, file, ifUnchanged, operation, operationName, path, stamp);

    if (!succeeded(outcome)) {
        temp.discard();
    }

    return outcome;
}

Outcome replaceFileAt(const RootContext& root, const std::string& path, const std::vector<uint8_t>& data,
                      const WriteOptions& options, const std::optional<ChangeStamp>& ifUnchanged, size_t chunkBytes,
                      const OperationBase& operation, ChangeStamp& stamp) {
    constexpr std::string_view OPERATION = "replaceFile";
    ResolvedPath destination;
    ScopedTempFile temp;
    ScopedDescriptor file;
    FileErrorInfo error = prepareTemp(root, path, options, OPERATION, destination, temp, file);

    if (error.code != FileError::None) {
        return failed(std::move(error));
    }

    size_t written = 0;

    while (written < data.size()) {
        if (operation.cancelRequested()) {
            temp.discard();
            return cancelled(OPERATION, path);
        }

        size_t chunk = data.size() - written;

        if (chunk > chunkBytes) {
            chunk = chunkBytes;
        }

        error = writeAll(file.get(), data.data() + written, chunk, chunkBytes, OPERATION, path);

        if (error.code != FileError::None) {
            temp.discard();
            return failed(std::move(error));
        }

        written += chunk;
    }

    return commitTemp(root, destination, temp, file.get(), ifUnchanged, operation, OPERATION, path, stamp);
}

class LocalReadStream final : public IReadStream {
public:
    LocalReadStream(std::string path, size_t chunkBytes) : _path(std::move(path)), _chunkBytes(chunkBytes) {}

    LocalReadStream(const LocalReadStream&) = delete;
    LocalReadStream& operator=(const LocalReadStream&) = delete;

    /// Opens the stream's regular file at position 0; rooted opens never follow a link.
    FileErrorInfo open(const RootContext& root) {
        constexpr std::string_view OPERATION = "openRead";
        ResolvedPath location;
        FileErrorInfo error = resolveParent(root, _path, FileError::FileNotFound, OPERATION, location);

        if (error.code != FileError::None) {
            return error;
        }

        const int descriptor = openLeaf(root, location, O_RDONLY | O_NONBLOCK);

        if (descriptor < 0) {
            const int errorNumber = errno;
            return makeOpenError(root, errorNumber, FileError::FileNotFound, OPERATION, _path);
        }

        _file.reset(descriptor);
        NativeStat status;
        return requireRegularFile(_file.get(), OPERATION, _path, status);
    }

    void read(std::span<uint8_t> buffer, Completion<uint64_t> done) override {
        constexpr std::string_view OPERATION = "streamRead";

        if (!done) {
            return;
        }

        Outcome outcome;
        size_t filled = 0;

        while (filled < buffer.size()) {
            if (done->cancelRequested()) {
                outcome = cancelled(OPERATION, _path);
                break;
            }

            size_t chunk = buffer.size() - filled;

            if (chunk > _chunkBytes) {
                chunk = _chunkBytes;
            }

            const off_t position = static_cast<off_t>(_position + filled);
            const ssize_t got = ::pread(_file.get(), buffer.data() + filled, chunk, position);

            if (got < 0) {
                const int errorNumber = errno;

                if (errorNumber == EINTR) {
                    continue;
                }

                outcome = failed(makeErrnoError(errorNumber, OPERATION, _path));
                break;
            }

            if (got == 0) {
                break;
            }

            filled += static_cast<size_t>(got);
        }

        // Advanced before completing: the next read may run on another worker as soon as this one completes.
        if (succeeded(outcome)) {
            _position += filled;
        }

        finishWith(done, std::move(outcome), static_cast<uint64_t>(filled));
    }

private:
    ScopedDescriptor _file;
    uint64_t _position = 0;
    std::string _path;
    size_t _chunkBytes = 0;
};

class LocalWriteStream final : public IWriteStream {
public:
    LocalWriteStream(const RootContext& root, std::string path, size_t chunkBytes)
        : _rootDescriptor(root.descriptor), _rootFinalPath(root.finalPath), _path(std::move(path)),
          _chunkBytes(chunkBytes) {}

    LocalWriteStream(const LocalWriteStream&) = delete;
    LocalWriteStream& operator=(const LocalWriteStream&) = delete;

    /// Prepares the empty temp next to the destination; nothing is written yet.
    FileErrorInfo open(const WriteOptions& options) {
        return prepareTemp(rootContext(), _path, options, "openWrite", _destination, _temp, _file);
    }

    void write(std::vector<uint8_t> data, Completion<uint64_t> done) override {
        constexpr std::string_view OPERATION = "streamWrite";

        if (!done) {
            return;
        }

        if (_closed) {
            done->fail(makeError(FileError::IOError, OPERATION, _path, "the stream is closed"));
            return;
        }

        if (_failure) {
            done->fail(*_failure);
            return;
        }

        FileErrorInfo error = writeAll(_file.get(), data.data(), data.size(), _chunkBytes, OPERATION, _path);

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
            done->fail(makeError(FileError::IOError, OPERATION, _path, "the stream is closed"));
            return;
        }

        _closed = true;

        if (_failure) {
            _temp.discard();
            _file.reset();
            done->fail(*_failure);
            return;
        }

        ChangeStamp stamp;
        Outcome outcome =
            commitTemp(rootContext(), _destination, _temp, _file.get(), std::nullopt, *done, OPERATION, _path, stamp);
        _file.reset();
        finishWith(done, std::move(outcome), stamp);
    }

    void abort(Completion<Done> done) override {
        _closed = true;
        _temp.discard();
        _file.reset();

        if (done) {
            done->complete(Done{});
        }
    }

private:
    RootContext rootContext() const noexcept {
        return RootContext{_rootDescriptor, _rootFinalPath};
    }

    // Declared in this order so destruction closes the temp, unlinks an armed temp, then closes the parent.
    ResolvedPath _destination;
    ScopedTempFile _temp;
    ScopedDescriptor _file;

    // The root descriptor is used only by open(); later calls read rooted() and the copied final path.
    int _rootDescriptor = -1;
    std::string _rootFinalPath;
    std::string _path;
    size_t _chunkBytes = 0;
    std::optional<FileErrorInfo> _failure;
    bool _closed = false;
};

}  // namespace

#if defined(__linux__)

void LocalBackend::openRoot() {
    constexpr std::string_view OPERATION = "open root";
    const int descriptor = openAt(AT_FDCWD, _config.root.c_str(), FOLDER_HANDLE_FLAGS, 0);

    if (descriptor < 0) {
        const int errorNumber = errno;
        _creationError = makeErrnoError(errorNumber, OPERATION, _config.root);
        ENTROPY_LOG_ERROR(_creationError.message);
        return;
    }

    ScopedDescriptor rootFile(descriptor);
    const int probe = openBeneath(rootFile.get(), ".", FOLDER_HANDLE_FLAGS);

    if (probe < 0) {
        const int errorNumber = errno;

        if (errorNumber == ENOSYS) {
            _creationError.code = FileError::Unsupported;
            _creationError.message = "LocalBackend: rooted backends need Linux 5.6+ (openat2)";
            _creationError.systemError = std::error_code(errorNumber, std::generic_category());
            _creationError.path = _config.root;
        } else {
            _creationError = makeErrnoError(errorNumber, OPERATION, _config.root);
        }

        ENTROPY_LOG_ERROR(_creationError.message);
        return;
    }

    ::close(probe);
    _rootFinalPath = _config.root;
    char* resolved = ::realpath(_config.root.c_str(), nullptr);

    if (resolved != nullptr) {
        _rootFinalPath = resolved;
        std::free(resolved);
    }

    _rootDescriptor = rootFile.release();
    ENTROPY_LOG_INFO(std::format("LocalBackend: rooted at '{}'", _rootFinalPath));
}

#else

void LocalBackend::openRoot() {
    constexpr std::string_view OPERATION = "open root";
    const int descriptor = openAt(AT_FDCWD, _config.root.c_str(), FOLDER_HANDLE_FLAGS, 0);

    if (descriptor < 0) {
        const int errorNumber = errno;
        _creationError = makeErrnoError(errorNumber, OPERATION, _config.root);
        ENTROPY_LOG_ERROR(_creationError.message);
        return;
    }

    ScopedDescriptor rootFile(descriptor);
    std::string finalPath;
    const int errorNumber = descriptorPath(rootFile.get(), finalPath);

    if (errorNumber != 0) {
        _creationError = makeErrnoError(errorNumber, OPERATION, _config.root);
        ENTROPY_LOG_ERROR(_creationError.message);
        return;
    }

    _rootFinalPath = std::move(finalPath);
    _rootDescriptor = rootFile.release();
    ENTROPY_LOG_INFO(std::format("LocalBackend: rooted at '{}'", _rootFinalPath));
}

#endif

void LocalBackend::closeRoot() noexcept {
    if (_rootDescriptor >= 0) {
        ::close(_rootDescriptor);
        _rootDescriptor = -1;
    }
}

void LocalBackend::nativeReadFile(std::string path, ReadOptions options, Completion<std::vector<uint8_t>> done) {
    const RootContext root{_rootDescriptor, _rootFinalPath};
    std::vector<uint8_t> result;
    Outcome outcome = readFileAt(root, path, options, IO_CHUNK_BYTES, *done, result);
    finishWith(done, std::move(outcome), std::move(result));
}

void LocalBackend::nativeWriteFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                                   Completion<uint64_t> done) {
    const RootContext root{_rootDescriptor, _rootFinalPath};
    Outcome outcome = writeFileAt(root, path, data, options, IO_CHUNK_BYTES);
    finishWith(done, std::move(outcome), static_cast<uint64_t>(data.size()));
}

void LocalBackend::nativeReplaceFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                                     std::optional<ChangeStamp> ifUnchanged, Completion<ChangeStamp> done) {
    const RootContext root{_rootDescriptor, _rootFinalPath};
    ChangeStamp stamp;
    Outcome outcome = replaceFileAt(root, path, data, options, ifUnchanged, IO_CHUNK_BYTES, *done, stamp);
    finishWith(done, std::move(outcome), stamp);
}

void LocalBackend::nativeOpenRead(std::string path, Completion<std::shared_ptr<IReadStream>> done) {
    const RootContext root{_rootDescriptor, _rootFinalPath};
    auto stream = std::make_shared<LocalReadStream>(std::move(path), IO_CHUNK_BYTES);
    Outcome outcome;
    outcome.error = stream->open(root);
    std::shared_ptr<IReadStream> result = std::move(stream);
    finishWith(done, std::move(outcome), std::move(result));
}

void LocalBackend::nativeOpenWrite(std::string path, WriteOptions options,
                                   Completion<std::shared_ptr<IWriteStream>> done) {
    const RootContext root{_rootDescriptor, _rootFinalPath};
    auto stream = std::make_shared<LocalWriteStream>(root, std::move(path), IO_CHUNK_BYTES);
    Outcome outcome;
    outcome.error = stream->open(options);
    std::shared_ptr<IWriteStream> result = std::move(stream);
    finishWith(done, std::move(outcome), std::move(result));
}

void LocalBackend::nativeGetMetadata(std::string path, Completion<Metadata> done) {
    const RootContext root{_rootDescriptor, _rootFinalPath};
    Metadata result;
    Outcome outcome = getMetadataAt(root, path, result);
    finishWith(done, std::move(outcome), std::move(result));
}

void LocalBackend::nativeSetMetadata(std::string path, MetadataUpdate update, Completion<Done> done) {
    const RootContext root{_rootDescriptor, _rootFinalPath};
    Outcome outcome = setMetadataAt(root, path, update);
    finishWith(done, std::move(outcome), Done{});
}

void LocalBackend::nativeEnumerate(std::string path, bool withDetails, Completion<std::vector<DirectoryEntry>> done) {
    const RootContext root{_rootDescriptor, _rootFinalPath};
    std::vector<DirectoryEntry> result;
    Outcome outcome = enumerateAt(root, path, withDetails, *done, result);
    finishWith(done, std::move(outcome), std::move(result));
}

void LocalBackend::nativeRemove(std::string path, Completion<Done> done) {
    const RootContext root{_rootDescriptor, _rootFinalPath};
    Outcome outcome = removeAt(root, path);
    finishWith(done, std::move(outcome), Done{});
}

void LocalBackend::nativeRename(std::string from, std::string to, Completion<Done> done) {
    const RootContext root{_rootDescriptor, _rootFinalPath};
    Outcome outcome = renameAt(root, from, to);
    finishWith(done, std::move(outcome), Done{});
}

void LocalBackend::nativeCreateFolder(std::string path, Completion<Done> done) {
    const RootContext root{_rootDescriptor, _rootFinalPath};
    Outcome outcome;
    outcome.error = createFolders(root, path, "create folder", path);
    finishWith(done, std::move(outcome), Done{});
}

void LocalBackend::nativeCopy(std::string from, std::string to, Completion<Done> done) {
    const RootContext root{_rootDescriptor, _rootFinalPath};
    Outcome outcome = copyAt(root, from, to, IO_CHUNK_BYTES, *done);
    finishWith(done, std::move(outcome), Done{});
}

}  // namespace EntropyEngine::Core::FileSystem
