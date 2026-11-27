/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

#include "LocalBackend.h"

#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace EntropyEngine::Core::FileSystem {

namespace {

FileErrorInfo makeError(FileError code, std::string message, const std::string& path) {
    FileErrorInfo error;
    error.code = code;
    error.message = std::move(message);
    error.path = path;
    return error;
}

bool isSeparator(char character) {
    if (character == '/') {
        return true;
    }

#if defined(_WIN32)
    if (character == '\\') {
        return true;
    }
#endif

    return false;
}

bool isAsciiLetter(char character) {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
}

std::string joinSegments(std::string prefix, const std::vector<std::string_view>& segments) {
    std::string joined = std::move(prefix);
    bool first = true;

    for (const std::string_view segment : segments) {
        if (!first) {
            joined.push_back('/');
        }

        joined.append(segment);
        first = false;
    }

    return joined;
}

/// Length of the root prefix an unrooted key keeps: "//" (UNC), "X:/" or "X:" (drive), or "/".
size_t keyPrefixLength(std::string_view text) {
    if (text.starts_with("//")) {
        return 2;
    }

    if (text.size() >= 2 && isAsciiLetter(text[0]) && text[1] == ':') {
        if (text.size() >= 3 && text[2] == '/') {
            return 3;
        }

        return 2;
    }

    if (text.starts_with('/')) {
        return 1;
    }

    return 0;
}

}  // namespace

LocalBackend::LocalBackend() : LocalBackend(Config{}) {}

LocalBackend::LocalBackend(const Config& config) : _config(config) {
    if (!_config.root.empty()) {
        openRoot();
    }
}

LocalBackend::~LocalBackend() {
    closeRoot();
}

Capabilities LocalBackend::capabilities() const noexcept {
    Capabilities result;
    result.read = true;
    result.write = true;
    result.atomicWrite = true;
    result.streams = true;
    result.list = true;
    result.metadata = true;
    result.setMetadata = true;
    result.remove = true;
    result.rename = true;
    result.createFolder = true;
    result.copy = true;
#if !defined(ENTROPY_NO_EFSW)
    result.watch = true;
#endif
    return result;
}

bool LocalBackend::rooted() const noexcept {
    return !_config.root.empty();
}

const FileErrorInfo& LocalBackend::creationError() const noexcept {
    return _creationError;
}

std::optional<std::string> LocalBackend::rootedRelative(std::string_view path) {
    for (const char character : path) {
        if (character == '\0') {
            return std::nullopt;
        }

#if defined(_WIN32)
        if (character == ':') {
            return std::nullopt;
        }
#endif
    }

    std::vector<std::string_view> segments;
    size_t start = 0;

    while (start <= path.size()) {
        size_t end = start;

        while (end < path.size() && !isSeparator(path[end])) {
            ++end;
        }

        const std::string_view segment = path.substr(start, end - start);
        start = end + 1;

        if (segment.empty() || segment == ".") {
            continue;
        }

        if (segment == "..") {
            if (segments.empty()) {
                return std::nullopt;
            }

            segments.pop_back();
            continue;
        }

        segments.push_back(segment);
    }

    return joinSegments(std::string(), segments);
}

std::string LocalBackend::normalizeKey(std::string_view path) const {
    if (rooted()) {
        std::optional<std::string> relative = rootedRelative(path);

        if (!relative) {
            return std::string(path);
        }

#if defined(_WIN32)
        for (char& character : *relative) {
            if (character >= 'A' && character <= 'Z') {
                character = static_cast<char>(character - 'A' + 'a');
            }
        }
#endif

        return std::move(*relative);
    }

    std::string text(path);

#if defined(_WIN32)
    for (char& character : text) {
        if (character == '\\') {
            character = '/';
        }
    }

    if (text.size() >= 3 && text[0] == '/' && isAsciiLetter(text[1]) && text[2] == ':') {
        text.erase(0, 1);
    }
#endif

    const size_t prefixLength = keyPrefixLength(text);
    const std::string_view view(text);
    std::vector<std::string_view> segments;
    size_t start = prefixLength;

    while (start <= view.size()) {
        size_t end = view.find('/', start);

        if (end == std::string_view::npos) {
            end = view.size();
        }

        const std::string_view segment = view.substr(start, end - start);
        start = end + 1;

        if (segment.empty() || segment == ".") {
            continue;
        }

        if (segment == "..") {
            if (!segments.empty() && segments.back() != "..") {
                segments.pop_back();
            } else if (prefixLength == 0) {
                segments.push_back(segment);
            }

            continue;
        }

        segments.push_back(segment);
    }

    std::string key = joinSegments(std::string(view.substr(0, prefixLength)), segments);

#if defined(_WIN32)
    for (char& character : key) {
        if (character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
#endif

    return key;
}

FileErrorInfo LocalBackend::admitPath(std::string& path) const {
    if (_creationError.code != FileError::None) {
        return _creationError;
    }

    if (rooted()) {
        std::optional<std::string> relative = rootedRelative(path);

        if (!relative) {
            return makeError(FileError::InvalidPath,
                             std::format("LocalBackend: path '{}' escapes the backend root", path), path);
        }

        path = std::move(*relative);
        return FileErrorInfo{};
    }

    if (path.empty()) {
        return makeError(FileError::InvalidPath, "LocalBackend: empty path", path);
    }

    if (path.find('\0') != std::string::npos) {
        return makeError(FileError::InvalidPath, "LocalBackend: path contains a NUL character", path);
    }

    return FileErrorInfo{};
}

void LocalBackend::readFile(std::string path, ReadOptions options, Completion<std::vector<uint8_t>> done) {
    if (!done) {
        return;
    }

    FileErrorInfo refusal = admitPath(path);

    if (refusal.code != FileError::None) {
        done->fail(std::move(refusal));
        return;
    }

    nativeReadFile(std::move(path), options, std::move(done));
}

void LocalBackend::writeFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                             Completion<uint64_t> done) {
    if (!done) {
        return;
    }

    FileErrorInfo refusal = admitPath(path);

    if (refusal.code != FileError::None) {
        done->fail(std::move(refusal));
        return;
    }

    nativeWriteFile(std::move(path), std::move(data), options, std::move(done));
}

void LocalBackend::replaceFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                               std::optional<ChangeStamp> ifUnchanged, Completion<ChangeStamp> done) {
    if (!done) {
        return;
    }

    FileErrorInfo refusal = admitPath(path);

    if (refusal.code != FileError::None) {
        done->fail(std::move(refusal));
        return;
    }

    nativeReplaceFile(std::move(path), std::move(data), options, ifUnchanged, std::move(done));
}

void LocalBackend::openRead(std::string path, Completion<std::shared_ptr<IReadStream>> done) {
    if (!done) {
        return;
    }

    FileErrorInfo refusal = admitPath(path);

    if (refusal.code != FileError::None) {
        done->fail(std::move(refusal));
        return;
    }

    nativeOpenRead(std::move(path), std::move(done));
}

void LocalBackend::openWrite(std::string path, WriteOptions options, Completion<std::shared_ptr<IWriteStream>> done) {
    if (!done) {
        return;
    }

    FileErrorInfo refusal = admitPath(path);

    if (refusal.code != FileError::None) {
        done->fail(std::move(refusal));
        return;
    }

    nativeOpenWrite(std::move(path), options, std::move(done));
}

void LocalBackend::getMetadata(std::string path, Completion<Metadata> done) {
    if (!done) {
        return;
    }

    FileErrorInfo refusal = admitPath(path);

    if (refusal.code != FileError::None) {
        done->fail(std::move(refusal));
        return;
    }

    nativeGetMetadata(std::move(path), std::move(done));
}

void LocalBackend::setMetadata(std::string path, MetadataUpdate update, Completion<Done> done) {
    if (!done) {
        return;
    }

    FileErrorInfo refusal = admitPath(path);

    if (refusal.code != FileError::None) {
        done->fail(std::move(refusal));
        return;
    }

    nativeSetMetadata(std::move(path), std::move(update), std::move(done));
}

void LocalBackend::enumerate(std::string path, bool withDetails, Completion<std::vector<DirectoryEntry>> done) {
    if (!done) {
        return;
    }

    FileErrorInfo refusal = admitPath(path);

    if (refusal.code != FileError::None) {
        done->fail(std::move(refusal));
        return;
    }

    nativeEnumerate(std::move(path), withDetails, std::move(done));
}

void LocalBackend::remove(std::string path, Completion<Done> done) {
    if (!done) {
        return;
    }

    FileErrorInfo refusal = admitPath(path);

    if (refusal.code != FileError::None) {
        done->fail(std::move(refusal));
        return;
    }

    nativeRemove(std::move(path), std::move(done));
}

void LocalBackend::rename(std::string from, std::string to, Completion<Done> done) {
    if (!done) {
        return;
    }

    FileErrorInfo refusal = admitPath(from);

    if (refusal.code != FileError::None) {
        done->fail(std::move(refusal));
        return;
    }

    refusal = admitPath(to);

    if (refusal.code != FileError::None) {
        done->fail(std::move(refusal));
        return;
    }

    if (rooted() && from.empty()) {
        done->fail(makeError(FileError::InvalidPath, "LocalBackend: the backend root cannot be renamed", from));
        return;
    }

    const std::string fromKey = normalizeKey(from);

    if (!fromKey.empty() && normalizeKey(to).starts_with(fromKey + "/")) {
        done->fail(
            makeError(FileError::InvalidPath, std::format("LocalBackend: '{}' cannot move inside itself", from), from));
        return;
    }

    nativeRename(std::move(from), std::move(to), std::move(done));
}

void LocalBackend::createFolder(std::string path, Completion<Done> done) {
    if (!done) {
        return;
    }

    FileErrorInfo refusal = admitPath(path);

    if (refusal.code != FileError::None) {
        done->fail(std::move(refusal));
        return;
    }

    nativeCreateFolder(std::move(path), std::move(done));
}

void LocalBackend::copy(std::string from, std::string to, Completion<Done> done) {
    if (!done) {
        return;
    }

    FileErrorInfo refusal = admitPath(from);

    if (refusal.code != FileError::None) {
        done->fail(std::move(refusal));
        return;
    }

    refusal = admitPath(to);

    if (refusal.code != FileError::None) {
        done->fail(std::move(refusal));
        return;
    }

    nativeCopy(std::move(from), std::move(to), std::move(done));
}

void LocalBackend::watch(std::string path, WatchSink sink, Completion<std::shared_ptr<IWatch>> done) {
    if (!done) {
        return;
    }

#if defined(ENTROPY_NO_EFSW)
    IBackend::watch(std::move(path), std::move(sink), std::move(done));
#else
    FileErrorInfo refusal = admitPath(path);

    if (refusal.code != FileError::None) {
        done->fail(std::move(refusal));
        return;
    }

    std::string folder;

    if (rooted()) {
        folder = _config.root;

        if (!path.empty()) {
            if (!folder.empty() && !isSeparator(folder.back())) {
                folder.push_back('/');
            }

            folder.append(path);
        }
    } else {
        folder = std::move(path);

#if defined(_WIN32)
        if (folder.size() >= 3 && folder[0] == '/' && isAsciiLetter(folder[1]) && folder[2] == ':') {
            folder.erase(0, 1);
        }
#endif
    }

    watchFolder(std::move(folder), std::move(sink), std::move(done));
#endif
}

LocalBackendHandler::LocalBackendHandler() : _backend(makeRef<LocalBackend>()) {}

LocalBackendHandler::LocalBackendHandler(RefObject<LocalBackend> backend) : _backend(std::move(backend)) {}

LocalBackendHandler::~LocalBackendHandler() = default;

BackendResolution LocalBackendHandler::resolve(std::string_view path) {
    BackendResolution resolution;

    if (!_backend) {
        resolution.error.code = FileError::InvalidPath;
        resolution.error.message = "local backend handler has no backend";
        resolution.error.path = std::string(path);
        return resolution;
    }

    if (_backend->creationError().code != FileError::None) {
        resolution.error = _backend->creationError();
        return resolution;
    }

    resolution.backend = _backend;
    resolution.path = std::string(path);
    return resolution;
}

}  // namespace EntropyEngine::Core::FileSystem
