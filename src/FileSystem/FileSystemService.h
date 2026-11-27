/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file FileSystemService.h
 * @brief Asynchronous file operations on plain paths, run as WorkService contracts
 */

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "../Concurrency/WorkContractGroup.h"
#include "../Concurrency/WorkService.h"
#include "../Core/EntropyService.h"
#include "../Core/RefObject.h"
#include "../TypeSystem/Annotations.h"
#include "../TypeSystem/TypeID.h"
#include "IBackend.h"
#include "Streams.h"
#include "Types.h"
#include "Watch.h"

namespace EntropyEngine::Core::FileSystem {

struct WatchChannel;
struct WatchState;

/// Operations take plain paths: "scheme://rest" goes to that scheme's handler, any other path to the "file"
/// handler. load() registers the built-in handlers; registerHandler and requestBackend are advanced calls.
class ENTROPY_CLASS() FileSystemService : public EntropyService {
public:
    struct Config {
        size_t maxInFlight = 64;
    };

    FileSystemService();

    ENTROPY_FUNCTION()
    explicit FileSystemService(const Config& config);
    ~FileSystemService() override;

    const char* id() const override {
        return "com.entropy.core.filesystem";
    }

    const char* name() const override {
        return "FileSystemService";
    }

    TypeSystem::TypeID typeId() const override {
        return TypeSystem::createTypeId<FileSystemService>();
    }

    std::vector<TypeSystem::TypeID> dependsOnTypes() const override;

    std::vector<std::string> dependsOn() const override {
        return {"com.entropy.core.work"};
    }

    ENTROPY_FUNCTION()
    void load() override;

    ENTROPY_FUNCTION()
    void start() override;

    /// Belongs to the lifecycle owner and must run outside the service's executing contracts; calling it from
    /// that work is unsupported.
    ENTROPY_FUNCTION()
    void stop() override;

    /// Belongs to the lifecycle owner and must run outside the service's executing contracts; calling it from
    /// that work is unsupported.
    ENTROPY_FUNCTION()
    void unload() override;

    /**
     * @brief Sets the registry used to resolve dependencies during load().
     * @param registry Registry that must outlive this configured service
     * @note This is a C++ lifecycle configuration method. It is not exposed in generated bindings:
     *       the counted service can outlive its wrappers, so they cannot retain the borrowed registry
     *       until the service's native lifetime ends.
     */
    void setRegistry(EntropyServiceRegistry* registry) {
        _registry = registry;
    }

    ENTROPY_FUNCTION()
    FileOperation<std::vector<uint8_t>> readFile(std::string path, ReadOptions options = {});

    /// Plain overwrite; fails Conflict at once while another operation writes the same path.
    ENTROPY_FUNCTION()
    FileOperation<uint64_t> writeFile(std::string path, std::vector<uint8_t> data, WriteOptions options = {});

    /// Each item replaced all-or-nothing, errors per item in BatchResult::perFile. Conflict at once when any item's
    /// path is being written; InvalidPath at once when two items name the same file.
    ENTROPY_FUNCTION()
    FileOperation<BatchResult> writeBatch(std::vector<BatchItem> items, WriteOptions options = {});

    /// Reads path and its stamp, runs edit, then replaces path unless the stamp changed (Conflict). An edit that
    /// returns false finishes Cancelled with nothing written.
    ENTROPY_FUNCTION()
    FileOperation<ChangeStamp> editFile(std::string path, EditFunction edit);

    ENTROPY_FUNCTION()
    FileOperation<ReadStream> openRead(std::string path);

    /// The stream holds path's writer key until finish() or abort() runs or its last copy drops.
    ENTROPY_FUNCTION()
    FileOperation<WriteStream> openWrite(std::string path, WriteOptions options = {});

    /// One enumerate pass cut into pages; the returned page's token.atPage(n) jumps to page n.
    ENTROPY_FUNCTION()
    FileOperation<ListPage> list(std::string path, ListOptions options = {});

    /// Completes at once without touching a backend; an invalid token fails with InvalidPath.
    ENTROPY_FUNCTION()
    FileOperation<ListPage> listPage(PageToken token);

    ENTROPY_FUNCTION()
    FileOperation<Metadata> getMetadata(std::string path);

    ENTROPY_FUNCTION()
    FileOperation<Done> setMetadata(std::string path, MetadataUpdate update);

    /// Removes a file; a missing path completes.
    ENTROPY_FUNCTION()
    FileOperation<Done> removeFile(std::string path);

    /// Conflict when to exists; both paths must resolve to the same backend.
    ENTROPY_FUNCTION()
    FileOperation<Done> rename(std::string from, std::string to);

    /// Creates missing parents; an existing folder completes.
    ENTROPY_FUNCTION()
    FileOperation<Done> createFolder(std::string path);

    /// Conflict when to exists; both paths must resolve to the same backend.
    ENTROPY_FUNCTION()
    FileOperation<Done> copyFile(std::string from, std::string to);

    /// Watches path and everything below it; callback gets this watch's events in order, one at a time, on where.
    /// Keep a Watch copy: the watch ends at Watch::stop(), at stop(), or when the last copy drops.
    ENTROPY_FUNCTION()
    FileOperation<Watch> watchDirectory(std::string path, WatchCallback callback,
                                        Concurrency::ExecutionType where = Concurrency::ExecutionType::AnyThread,
                                        uint32_t pinnedLane = 0);

    /// Advanced: serve scheme with handler. Conflict when the scheme already has one.
    ENTROPY_FUNCTION()
    BackendRequest registerHandler(std::string scheme, RefObject<IBackendHandler> handler);

    /// Advanced: the backend serving path, or an empty backend and the error.
    ENTROPY_FUNCTION()
    BackendRequest requestBackend(std::string path);

private:
    friend class ReadStream;
    friend class WriteStream;
    friend struct WriteStreamState;
    friend struct WatchState;

    struct QueuedEntry {
        uint64_t operationId = 0;
        std::shared_ptr<Concurrency::OperationStateBase<FileErrorInfo>> operation;
        std::function<void()> body;
        Concurrency::ExecutionType where = Concurrency::ExecutionType::AnyThread;
        uint32_t pinnedLane = 0;
    };

    struct WriterKey {
        RefObject<IBackend> backend;
        std::string path;

        bool operator==(const WriterKey& other) const noexcept {
            return backend.get() == other.backend.get() && path == other.path;
        }
    };

    struct WriterKeyHash {
        size_t operator()(const WriterKey& key) const noexcept;
    };

    template <typename T>
    Completion<T> makeState(std::function<void()> release, bool cancelWaitsForFinish = false);

    template <typename T>
    FileOperation<T> failNow(FileErrorInfo error);

    /// submit's body returning the state; onRelease runs first in the release hook, before the operation's own
    /// writer keys are released and its status is published.
    template <typename T, typename Invoke>
    Completion<T> submitState(std::string_view operationName, const std::string& path, RefObject<IBackend> backend,
                              std::vector<WriterKey> writerKeys, Invoke invoke, std::function<void()> onRelease,
                              bool cancelWaitsForFinish);

    template <typename T, typename Invoke>
    FileOperation<T> submit(std::string_view operationName, const std::string& path, RefObject<IBackend> backend,
                            std::vector<WriterKey> writerKeys, Invoke invoke);

    BackendResolution resolve(std::string_view path) const;
    bool acquireWriters(const std::vector<WriterKey>& writerKeys);
    void releaseWriters(const std::vector<WriterKey>& writerKeys);
    void onOperationReleased(uint64_t operationId, const std::vector<WriterKey>& writerKeys);
    void enqueueDelivery(std::function<void()> delivery, Concurrency::ExecutionType where, uint32_t pinnedLane);
    void onDeliveryFinished();
    void pump();
    void releaseOrphans();
    void trackWriteStream(const std::shared_ptr<WriteStreamState>& state);
    void closeWriteStream(WriteStreamState& state);

    /// False while stopping or unloaded; the caller then stops the watch itself.
    bool trackWatch(const std::shared_ptr<WatchState>& state);
    void untrackWatch(uint64_t watchId);
    void postWatchDelivery(std::shared_ptr<WatchChannel> channel);

    Config _config;
    EntropyServiceRegistry* _registry = nullptr;
    WeakRef<Concurrency::WorkService> _workService;
    RefObject<Concurrency::WorkContractGroup> _group;
    bool _groupRegistered = false;
    std::optional<Concurrency::WorkContractGroup::CapacityCallback> _capacityCallback;
    std::atomic<size_t> _pinnedLaneCount{0};
    std::atomic<uint64_t> _nextOperationId{1};

    mutable std::mutex _mutex;
    std::deque<QueuedEntry> _queuedOperations;
    std::deque<QueuedEntry> _queuedDeliveries;
    size_t _inFlight = 0;
    size_t _deliveriesOutstanding = 0;
    size_t _droppedDeliveries = 0;
    bool _stopping = false;
    std::unordered_map<uint64_t, std::shared_ptr<Concurrency::OperationStateBase<FileErrorInfo>>> _dispatched;
    std::vector<Concurrency::WorkContractHandle> _orphans;
    std::unordered_map<uint64_t, std::weak_ptr<WatchState>> _openWatches;

    std::mutex _writerMutex;
    std::unordered_set<WriterKey, WriterKeyHash> _writers;
    std::unordered_map<uint64_t, std::weak_ptr<WriteStreamState>> _openWriteStreams;

    mutable std::shared_mutex _handlerMutex;
    std::unordered_map<std::string, RefObject<IBackendHandler>> _handlers;
};

}  // namespace EntropyEngine::Core::FileSystem
