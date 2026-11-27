/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file IBackend.h
 * @brief FileSystem backend, stream and scheme-handler interfaces
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "../Core/EntropyObject.h"
#include "../Core/RefObject.h"
#include "../TypeSystem/Annotations.h"
#include "Types.h"
#include "Watch.h"

namespace EntropyEngine::Core::FileSystem {

/// Fulfilled once, from any thread, by complete(), fail() or finishCancelled(); later calls return false.
template <typename T>
using Completion = std::shared_ptr<Concurrency::OperationState<T, FileErrorInfo>>;

struct Capabilities {
    bool read = false;
    bool write = false;
    bool atomicWrite = false;
    bool streams = false;
    bool list = false;
    bool metadata = false;
    bool setMetadata = false;
    bool remove = false;
    bool rename = false;
    bool createFolder = false;
    bool copy = false;
    bool watch = false;
};

/// Reads from position 0 onward. The service keeps at most one call outstanding; destroying it closes the file.
class ENTROPY_CLASS() IReadStream {
public:
    ENTROPY_FUNCTION()
    IReadStream() = default;

    virtual ~IReadStream() = default;

    /// Fills buffer until it is full or the file ends (0 bytes: the end); the position advances only on Complete.
    /// The caller keeps buffer valid until done finishes.
    ENTROPY_FUNCTION(lifetime, "done", "buffer")
    virtual void read(std::span<uint8_t> buffer, Completion<uint64_t> done) = 0;
};

/// Writes go to a sibling temp. The service keeps at most one call outstanding; destroying it unfinished removes
/// the temp.
class ENTROPY_CLASS() IWriteStream {
public:
    ENTROPY_FUNCTION()
    IWriteStream() = default;

    virtual ~IWriteStream() = default;

    /// Appends data; after a failed write, write and finish fail with that error.
    ENTROPY_FUNCTION()
    virtual void write(std::vector<uint8_t> data, Completion<uint64_t> done) = 0;

    /// Flushes and replaces the destination; on failure or cancel the temp is removed and the destination kept.
    ENTROPY_FUNCTION()
    virtual void finish(Completion<ChangeStamp> done) = 0;

    /// Removes the temp; the destination is untouched.
    ENTROPY_FUNCTION()
    virtual void abort(Completion<Done> done) = 0;
};

/// Backend half of a watch. stop() is idempotent and ends sink calls (one already running may finish); the
/// destructor stops. Never called from inside the sink.
class ENTROPY_CLASS() IWatch {
public:
    ENTROPY_FUNCTION()
    IWatch() = default;

    virtual ~IWatch() = default;

    ENTROPY_FUNCTION()
    virtual void stop() = 0;
};

using FileOperationStateBytes ENTROPY_CLASS() = Concurrency::OperationState<std::vector<uint8_t>, FileErrorInfo>;
using FileOperationStateCount ENTROPY_CLASS() = Concurrency::OperationState<uint64_t, FileErrorInfo>;
using FileOperationStateChangeStamp ENTROPY_CLASS() = Concurrency::OperationState<ChangeStamp, FileErrorInfo>;
using FileOperationStateIReadStream ENTROPY_CLASS() =
    Concurrency::OperationState<std::shared_ptr<IReadStream>, FileErrorInfo>;
using FileOperationStateIWriteStream ENTROPY_CLASS() =
    Concurrency::OperationState<std::shared_ptr<IWriteStream>, FileErrorInfo>;
using FileOperationStateMetadata ENTROPY_CLASS() = Concurrency::OperationState<Metadata, FileErrorInfo>;
using FileOperationStateDone ENTROPY_CLASS() = Concurrency::OperationState<Done, FileErrorInfo>;
using FileOperationStateDirectoryEntries ENTROPY_CLASS() =
    Concurrency::OperationState<std::vector<DirectoryEntry>, FileErrorInfo>;
using FileOperationStateIWatch ENTROPY_CLASS() = Concurrency::OperationState<std::shared_ptr<IWatch>, FileErrorInfo>;

/// Callback views of the backend completion types; addCallback delivers these operation handles.
using FileOperationIReadStream ENTROPY_CLASS() = FileOperation<std::shared_ptr<IReadStream>>;
using FileOperationIWriteStream ENTROPY_CLASS() = FileOperation<std::shared_ptr<IWriteStream>>;
using FileOperationDirectoryEntries ENTROPY_CLASS() = FileOperation<std::vector<DirectoryEntry>>;
using FileOperationIWatch ENTROPY_CLASS() = FileOperation<std::shared_ptr<IWatch>>;

/// Paths are relative to the watched folder, '/'-separated, "" for the folder itself; Rescan reports lost events.
/// Called from any thread, possibly concurrently; never throws.
using WatchSink = std::function<void(WatchEvent event)>;

/// Paths arrive backend-relative. Calls may run concurrently on any thread and must not wait on other
/// filesystem operations; the base implementations fail with FileError::Unsupported.
class ENTROPY_CLASS() IBackend : public EntropyObject {
public:
    ENTROPY_FUNCTION()
    IBackend() = default;

    ~IBackend() override = default;

    const char* className() const noexcept override {
        return "IBackend";
    }

    ENTROPY_FUNCTION()
    virtual std::string_view type() const noexcept = 0;
    ENTROPY_FUNCTION()
    virtual Capabilities capabilities() const noexcept = 0;

    /// Writer-table key for path; the base returns path unchanged.
    ENTROPY_FUNCTION()
    virtual std::string normalizeKey(std::string_view path) const;

    ENTROPY_FUNCTION()
    virtual void readFile(std::string path, ReadOptions options, Completion<std::vector<uint8_t>> done);
    ENTROPY_FUNCTION()
    virtual void writeFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                           Completion<uint64_t> done);

    /// All-or-nothing through a flushed sibling temp; Conflict when ifUnchanged is set and path is missing or has
    /// another stamp. The value is the new file's stamp.
    ENTROPY_FUNCTION()
    virtual void replaceFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                             std::optional<ChangeStamp> ifUnchanged, Completion<ChangeStamp> done);
    ENTROPY_FUNCTION()
    virtual void openRead(std::string path, Completion<std::shared_ptr<IReadStream>> done);
    ENTROPY_FUNCTION()
    virtual void openWrite(std::string path, WriteOptions options, Completion<std::shared_ptr<IWriteStream>> done);
    ENTROPY_FUNCTION()
    virtual void getMetadata(std::string path, Completion<Metadata> done);
    ENTROPY_FUNCTION()
    virtual void setMetadata(std::string path, MetadataUpdate update, Completion<Done> done);

    /// Immediate children of path; DirectoryEntry::details is filled when withDetails is set.
    ENTROPY_FUNCTION()
    virtual void enumerate(std::string path, bool withDetails, Completion<std::vector<DirectoryEntry>> done);
    ENTROPY_FUNCTION()
    virtual void remove(std::string path, Completion<Done> done);
    ENTROPY_FUNCTION()
    virtual void rename(std::string from, std::string to, Completion<Done> done);
    ENTROPY_FUNCTION()
    virtual void createFolder(std::string path, Completion<Done> done);
    ENTROPY_FUNCTION()
    virtual void copy(std::string from, std::string to, Completion<Done> done);

    /// Watches folder path and everything below it until the returned IWatch stops.
    ENTROPY_FUNCTION()
    virtual void watch(std::string path, WatchSink sink, Completion<std::shared_ptr<IWatch>> done);
};

struct BackendResolution {
    RefObject<IBackend> backend;
    std::string path;
    FileErrorInfo error;
};

class ENTROPY_CLASS() IBackendHandler : public EntropyObject {
public:
    ENTROPY_FUNCTION()
    IBackendHandler() = default;

    ~IBackendHandler() override = default;

    const char* className() const noexcept override {
        return "IBackendHandler";
    }

    /// path is the text after "scheme://", or the whole path for scheme-less paths. Called from any thread.
    ENTROPY_FUNCTION()
    virtual BackendResolution resolve(std::string_view path) = 0;
};

struct BackendRequest {
    RefObject<IBackend> backend;
    FileErrorInfo error;
};

}  // namespace EntropyEngine::Core::FileSystem
