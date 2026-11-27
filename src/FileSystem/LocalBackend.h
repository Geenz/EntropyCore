/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file LocalBackend.h
 * @brief Local disk backend and its scheme handler
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "../Core/RefObject.h"
#include "../TypeSystem/Annotations.h"
#include "IBackend.h"
#include "Types.h"

namespace EntropyEngine::Core::FileSystem {

/// LocalWatch.cpp: the efsw watcher one backend's watches share.
class LocalWatchHost;

/// Unrooted (empty root): paths are OS paths, absolute or relative to the working directory. Rooted: paths are
/// relative to root and cannot leave it; a root that fails to open is held in creationError() and fails every call.
class ENTROPY_CLASS() LocalBackend : public IBackend {
public:
    struct Config {
        std::string root;
    };

    LocalBackend();
    ENTROPY_FUNCTION()
    explicit LocalBackend(const Config& config);
    ~LocalBackend() override;

    LocalBackend(const LocalBackend&) = delete;
    LocalBackend& operator=(const LocalBackend&) = delete;

    const char* className() const noexcept override {
        return "LocalBackend";
    }

    std::string_view type() const noexcept override {
        return "local";
    }

    Capabilities capabilities() const noexcept override;

    /// Lexical only: separators unified, '.' and '..' folded, ASCII case folded on Windows.
    std::string normalizeKey(std::string_view path) const override;

    ENTROPY_FUNCTION()
    bool rooted() const noexcept;
    ENTROPY_FUNCTION(lifetime, "return", "this")
    const FileErrorInfo& creationError() const noexcept;

    void readFile(std::string path, ReadOptions options, Completion<std::vector<uint8_t>> done) override;
    void writeFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                   Completion<uint64_t> done) override;
    void replaceFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                     std::optional<ChangeStamp> ifUnchanged, Completion<ChangeStamp> done) override;
    void openRead(std::string path, Completion<std::shared_ptr<IReadStream>> done) override;
    void openWrite(std::string path, WriteOptions options, Completion<std::shared_ptr<IWriteStream>> done) override;
    void getMetadata(std::string path, Completion<Metadata> done) override;
    /// Rooted Linux metadata changes on unreadable entries use O_PATH: permissions require Linux 6.6 and
    /// matching build headers, timestamps require Linux 5.8. Missing primitives fail Unsupported.
    void setMetadata(std::string path, MetadataUpdate update, Completion<Done> done) override;
    void enumerate(std::string path, bool withDetails, Completion<std::vector<DirectoryEntry>> done) override;
    void remove(std::string path, Completion<Done> done) override;
    /// On POSIX this requires filesystem support for atomic exclusive rename; an unsupported filesystem rejects
    /// the operation. A case-only rename fails Unsupported on Linux filesystems that cannot change the spelling
    /// without replacement. Files and folders created by competing writers are never overwritten.
    void rename(std::string from, std::string to, Completion<Done> done) override;
    void createFolder(std::string path, Completion<Done> done) override;
    /// On POSIX this requires filesystem support for atomic exclusive rename to commit the copied file. An
    /// unsupported filesystem rejects the operation, preserving destinations created by competing writers.
    void copy(std::string from, std::string to, Completion<Done> done) override;
    void watch(std::string path, WatchSink sink, Completion<std::shared_ptr<IWatch>> done) override;

private:
    static constexpr size_t IO_CHUNK_BYTES = size_t{1} << 20;

    /// Rooted form of path: '/'-joined segments, "" for the root; nullopt when it holds NUL (or ':' on Windows)
    /// or climbs above the root with '..'. Empty and '.' segments are dropped.
    static std::optional<std::string> rootedRelative(std::string_view path);

    /// Rewrites path into the form the native calls take; code None when admitted, otherwise why it is refused.
    FileErrorInfo admitPath(std::string& path) const;

    // Platform half (LocalBackendWin32.cpp or LocalBackendPosix.cpp): native calls get admitted paths and a
    // non-null done, finish done exactly once, and never call it while holding a lock.
    void openRoot();
    void closeRoot() noexcept;
    void nativeReadFile(std::string path, ReadOptions options, Completion<std::vector<uint8_t>> done);
    void nativeWriteFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                         Completion<uint64_t> done);
    void nativeReplaceFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                           std::optional<ChangeStamp> ifUnchanged, Completion<ChangeStamp> done);
    void nativeOpenRead(std::string path, Completion<std::shared_ptr<IReadStream>> done);
    void nativeOpenWrite(std::string path, WriteOptions options, Completion<std::shared_ptr<IWriteStream>> done);
    void nativeGetMetadata(std::string path, Completion<Metadata> done);
    void nativeSetMetadata(std::string path, MetadataUpdate update, Completion<Done> done);
    void nativeEnumerate(std::string path, bool withDetails, Completion<std::vector<DirectoryEntry>> done);
    void nativeRemove(std::string path, Completion<Done> done);
    void nativeRename(std::string from, std::string to, Completion<Done> done);
    void nativeCreateFolder(std::string path, Completion<Done> done);
    void nativeCopy(std::string from, std::string to, Completion<Done> done);

    // LocalWatch.cpp, compiled out under ENTROPY_NO_EFSW: watches folder (an OS path) and everything below it
    // through this backend's efsw watcher, created on first use and released with its last watch.
    void watchFolder(std::string folder, WatchSink sink, Completion<std::shared_ptr<IWatch>> done);

    Config _config;
    FileErrorInfo _creationError;
    std::mutex _watchHostMutex;
    std::weak_ptr<LocalWatchHost> _watchHost;

    // Set by openRoot(): Windows keeps the root's GetFinalPathNameByHandleW path; POSIX keeps the root
    // descriptor (-1 when unrooted) and the root's resolved path.
#if defined(_WIN32)
    std::wstring _rootFinalPath;
#else
    int _rootDescriptor = -1;
    std::string _rootFinalPath;
#endif
};

/// Serves one LocalBackend for every path of its scheme; the default constructor makes an unrooted backend.
class ENTROPY_CLASS() LocalBackendHandler : public IBackendHandler {
public:
    LocalBackendHandler();
    ENTROPY_FUNCTION()
    explicit LocalBackendHandler(RefObject<LocalBackend> backend);
    ~LocalBackendHandler() override;

    const char* className() const noexcept override {
        return "LocalBackendHandler";
    }

    /// No backend and the backend's creationError() when its root failed to open.
    BackendResolution resolve(std::string_view path) override;

private:
    RefObject<LocalBackend> _backend;
};

}  // namespace EntropyEngine::Core::FileSystem
