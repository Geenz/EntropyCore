/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

#include "FileSystemService.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <exception>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>

#include "../Concurrency/WorkService.h"
#include "../Core/EntropyServiceRegistry.h"
#include "../Logging/Logger.h"
#include "LocalBackend.h"
#include "MemoryBackend.h"

namespace EntropyEngine::Core::FileSystem {

namespace {

bool isAsciiLetter(char character) noexcept {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
}

bool isAsciiDigit(char character) noexcept {
    return character >= '0' && character <= '9';
}

bool isSchemeName(std::string_view text) noexcept {
    if (text.size() < 2) {
        return false;
    }

    if (!isAsciiLetter(text.front())) {
        return false;
    }

    for (char character : text.substr(1)) {
        const bool allowed = isAsciiLetter(character) || isAsciiDigit(character) || character == '+' ||
                             character == '-' || character == '.';

        if (!allowed) {
            return false;
        }
    }

    return true;
}

std::string lowerAscii(std::string_view text) {
    std::string lowered(text);

    for (char& character : lowered) {
        if (character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }

    return lowered;
}

FileErrorInfo makeError(FileError code, std::string message, std::string path) {
    FileErrorInfo error;
    error.code = code;
    error.message = std::move(message);
    error.path = std::move(path);
    return error;
}

FileErrorInfo unsupportedError(const IBackend& backend, std::string_view operationName, const std::string& path) {
    return makeError(FileError::Unsupported,
                     std::format("FileSystemService: backend '{}' does not support {}", backend.type(), operationName),
                     path);
}

FileErrorInfo stoppedError() {
    return makeError(FileError::None, "FileSystemService stopped", std::string());
}

FileErrorInfo logRefusal(FileErrorInfo error) {
    ENTROPY_LOG_WARNING(error.message);
    return error;
}

void inlinePost(std::function<void()> delivery, Concurrency::ExecutionType, uint32_t) {
    delivery();
}

template <typename Inner>
Completion<Inner> makeInnerState(std::shared_ptr<Concurrency::OperationStateBase<FileErrorInfo>> outer) {
    Concurrency::OperationHooks hooks;
    hooks.post = inlinePost;
    hooks.cancelRequested = [outer]() {
        return outer->cancelRequested();
    };
    return std::make_shared<Concurrency::OperationState<Inner, FileErrorInfo>>(std::move(hooks));
}

template <typename Inner>
void forwardFailure(const FileOperation<Inner>& result,
                    std::shared_ptr<Concurrency::OperationStateBase<FileErrorInfo>> outer) {
    if (result.status() == Concurrency::OperationStatus::Cancelled) {
        outer->finishCancelled(result.error());
        return;
    }

    outer->fail(result.error());
}

template <typename T>
FileOperation<T> finishedWithoutService(Concurrency::OperationStatus status, FileErrorInfo error) {
    auto state = std::make_shared<Concurrency::OperationState<T, FileErrorInfo>>(Concurrency::OperationHooks{});

    if (status == Concurrency::OperationStatus::Cancelled) {
        state->finishCancelled(std::move(error));
    } else {
        state->fail(std::move(error));
    }

    return FileOperation<T>(std::move(state));
}

void abortInline(const std::shared_ptr<IWriteStream>& stream) {
    if (!stream) {
        return;
    }

    try {
        stream->abort(
            std::make_shared<Concurrency::OperationState<Done, FileErrorInfo>>(Concurrency::OperationHooks{}));
    } catch (const std::exception& exception) {
        ENTROPY_LOG_ERROR(std::format("FileSystemService: aborting a write stream threw: {}", exception.what()));
    } catch (...) {
        ENTROPY_LOG_ERROR("FileSystemService: aborting a write stream threw a non-standard exception");
    }
}

std::string joinWatchPath(const std::string& base, const std::string& relative) {
    if (relative.empty()) {
        return base;
    }

    if (base.empty() || base.back() == '/' || base.back() == '\\') {
        return base + relative;
    }

    return base + '/' + relative;
}

struct BatchRun {
    std::vector<FileErrorInfo> perFile;
    std::atomic<size_t> remaining{0};
    std::atomic<bool> cancelled{false};
    size_t total = 0;
};

struct ResolvedBatchItem {
    RefObject<IBackend> backend;
    std::string relative;
    std::string path;
    std::vector<uint8_t> data;
};

void editReplaceStep(Completion<ChangeStamp> done, RefObject<IBackend> backend, std::string relative,
                     std::string fullPath, std::vector<uint8_t> content, ChangeStamp stamp) {
    Completion<ChangeStamp> replaceState = makeInnerState<ChangeStamp>(done);
    FileOperation<ChangeStamp> replaced(replaceState);

    const bool attached = replaced.onComplete([done, fullPath](const FileOperation<ChangeStamp>& result) {
        try {
            if (result.status() != Concurrency::OperationStatus::Complete) {
                forwardFailure(result, done);
                return;
            }

            done->complete(result.value());
        } catch (const std::exception& exception) {
            done->fail(makeError(
                FileError::Unknown,
                std::format("FileSystemService: editFile '{}' could not finish: {}", fullPath, exception.what()),
                fullPath));
        } catch (...) {
            done->fail(makeError(FileError::Unknown,
                                 std::format("FileSystemService: editFile '{}' could not finish", fullPath), fullPath));
        }
    });

    if (!attached) {
        done->fail(makeError(
            FileError::Unknown,
            std::format("FileSystemService: editFile '{}' could not attach its continuation", fullPath), fullPath));
        return;
    }

    backend->replaceFile(std::move(relative), std::move(content), WriteOptions{}, stamp, replaceState);
}

void editReadStep(Completion<ChangeStamp> done, RefObject<IBackend> backend, std::string relative,
                  std::string fullPath, EditFunction edit, ChangeStamp stamp) {
    Completion<std::vector<uint8_t>> readState = makeInnerState<std::vector<uint8_t>>(done);
    FileOperation<std::vector<uint8_t>> reading(readState);

    const bool attached = reading.onComplete(
        [done, backend, relative, fullPath, edit, stamp](const FileOperation<std::vector<uint8_t>>& result) {
            try {
                if (result.status() != Concurrency::OperationStatus::Complete) {
                    forwardFailure(result, done);
                    return;
                }

                std::vector<uint8_t> content = result.value();
                bool keep = false;

                try {
                    keep = edit(content);
                } catch (const std::exception& exception) {
                    done->fail(makeError(FileError::Unknown,
                                         std::format("FileSystemService: editFile '{}' edit function threw: {}",
                                                     fullPath, exception.what()),
                                         fullPath));
                    return;
                } catch (...) {
                    done->fail(makeError(
                        FileError::Unknown,
                        std::format("FileSystemService: editFile '{}' edit function threw a non-standard exception",
                                    fullPath),
                        fullPath));
                    return;
                }

                if (!keep) {
                    done->finishCancelled(makeError(
                        FileError::None,
                        std::format("FileSystemService: editFile '{}' cancelled, the edit function returned false",
                                    fullPath),
                        fullPath));
                    return;
                }

                if (done->cancelRequested()) {
                    done->finishCancelled(makeError(FileError::None,
                                                    std::format("FileSystemService: editFile '{}' cancelled", fullPath),
                                                    fullPath));
                    return;
                }

                editReplaceStep(done, backend, relative, fullPath, std::move(content), stamp);
            } catch (const std::exception& exception) {
                done->fail(makeError(
                    FileError::Unknown,
                    std::format("FileSystemService: editFile '{}' could not replace the file: {}", fullPath,
                                exception.what()),
                    fullPath));
            } catch (...) {
                done->fail(makeError(FileError::Unknown,
                                     std::format("FileSystemService: editFile '{}' could not replace the file",
                                                 fullPath),
                                     fullPath));
            }
        });

    if (!attached) {
        done->fail(makeError(
            FileError::Unknown,
            std::format("FileSystemService: editFile '{}' could not attach its continuation", fullPath), fullPath));
        return;
    }

    backend->readFile(std::move(relative), ReadOptions{}, readState);
}

}  // namespace

enum class WriteStreamPhase {
    Opening,
    Open,
    Closing,
    Closed
};

struct ReadStreamState {
    WeakRef<FileSystemService> service;
    RefObject<IBackend> backend;
    std::shared_ptr<IReadStream> stream;
    std::string path;
    std::mutex mutex;
    std::shared_ptr<Concurrency::OperationStateBase<FileErrorInfo>> outstanding;

    ~ReadStreamState();
};

struct WriteStreamState {
    WeakRef<FileSystemService> service;
    RefObject<IBackend> backend;
    std::shared_ptr<IWriteStream> stream;
    std::string path;
    uint64_t streamId = 0;
    std::vector<FileSystemService::WriterKey> writerKeys;
    std::atomic<WriteStreamPhase> phase{WriteStreamPhase::Opening};
    std::atomic<bool> keysReleased{false};
    std::atomic<bool> outstandingReleased{true};
    std::mutex mutex;
    std::shared_ptr<Concurrency::OperationStateBase<FileErrorInfo>> outstanding;

    ~WriteStreamState();
};

struct WatchChannel {
    WeakRef<FileSystemService> service;
    std::string path;
    Concurrency::ExecutionType where = Concurrency::ExecutionType::AnyThread;
    uint32_t pinnedLane = 0;
    std::mutex mutex;
    std::shared_ptr<const WatchCallback> callback;
    std::deque<WatchEvent> buffer;
    bool missed = false;
    bool deliveryQueued = false;
    std::atomic<bool> stopped{false};
};

struct WatchState {
    WeakRef<FileSystemService> service;
    std::shared_ptr<IWatch> backendWatch;
    std::shared_ptr<WatchChannel> channel;
    uint64_t watchId = 0;
    std::atomic<bool> stopped{false};

    /// First call wins and returns true.
    bool stop();
    ~WatchState();
};

ReadStreamState::~ReadStreamState() {
    if (outstanding) {
        outstanding->wait();
    }
}

WriteStreamState::~WriteStreamState() {
    try {
        // A queued cancellation can destroy the last stream copy from its release hook, before the operation's
        // terminal status is published. Once that hook has run, the backend call no longer needs this stream.
        if (outstanding && !outstandingReleased.load(std::memory_order_acquire)) {
            outstanding->wait();
        }

        WriteStreamPhase expected = WriteStreamPhase::Open;

        if (phase.compare_exchange_strong(expected, WriteStreamPhase::Closing, std::memory_order_acq_rel)) {
            ENTROPY_LOG_WARNING(
                std::format("FileSystemService: write stream '{}' dropped before finish(), aborted", path));
            abortInline(stream);
        }

        if (auto locked = service.lock()) {
            locked->closeWriteStream(*this);
        }
    } catch (const std::exception& exception) {
        ENTROPY_LOG_ERROR(
            std::format("FileSystemService: closing write stream '{}' threw: {}", path, exception.what()));
    } catch (...) {
        ENTROPY_LOG_ERROR(std::format("FileSystemService: closing write stream '{}' threw a non-standard exception",
                                      path));
    }
}

bool WatchState::stop() {
    // Destroyed at return, after the last use of this: the callback may hold the last Watch copy of this state.
    std::shared_ptr<const WatchCallback> releasedCallback;
    std::deque<WatchEvent> releasedEvents;

    // Every caller sets the channel flag before returning, so a losing caller still ends delivery.
    if (channel) {
        std::lock_guard<std::mutex> lock(channel->mutex);
        channel->stopped.store(true, std::memory_order_release);
        releasedCallback = std::move(channel->callback);
        releasedEvents.swap(channel->buffer);
        channel->missed = false;
    }

    if (stopped.exchange(true, std::memory_order_acq_rel)) {
        return false;
    }

    std::string path;

    if (channel) {
        path = channel->path;
    }

    if (backendWatch) {
        try {
            backendWatch->stop();
        } catch (const std::exception& exception) {
            ENTROPY_LOG_ERROR(std::format("FileSystemService: stopping the backend watch for '{}' threw: {}", path,
                                          exception.what()));
        } catch (...) {
            ENTROPY_LOG_ERROR(std::format(
                "FileSystemService: stopping the backend watch for '{}' threw a non-standard exception", path));
        }
    }

    if (auto lockedService = service.lock()) {
        lockedService->untrackWatch(watchId);
    }

    ENTROPY_LOG_INFO(std::format("FileSystemService: stopped watching '{}'", path));
    return true;
}

WatchState::~WatchState() {
    try {
        stop();
    } catch (const std::exception& exception) {
        ENTROPY_LOG_ERROR(std::format("FileSystemService: stopping a dropped watch threw: {}", exception.what()));
    } catch (...) {
        ENTROPY_LOG_ERROR("FileSystemService: stopping a dropped watch threw a non-standard exception");
    }
}

FileSystemService::FileSystemService() : FileSystemService(Config{}) {}

FileSystemService::FileSystemService(const Config& config) : _config(config) {}

FileSystemService::~FileSystemService() {
    if (_group && _capacityCallback) {
        _group->removeOnCapacityAvailable(*_capacityCallback);
        _capacityCallback.reset();
    }

    releaseOrphans();

    if (_group) {
        ENTROPY_LOG_WARNING("FileSystemService: destroyed without stop() and unload()");
    }
}

std::vector<TypeSystem::TypeID> FileSystemService::dependsOnTypes() const {
    return {TypeSystem::createTypeId<Concurrency::WorkService>()};
}

void FileSystemService::load() {
    if (_group) {
        return;
    }

    if (!_registry) {
        ENTROPY_LOG_ERROR("FileSystemService: call setRegistry() before load()");
        return;
    }

    _workService = _registry->getWeak<Concurrency::WorkService>();
    RefObject<Concurrency::WorkService> workService = _workService.lock();

    if (!workService) {
        ENTROPY_LOG_ERROR("FileSystemService: load() found no WorkService in the registry");
        return;
    }

    if (_config.maxInFlight == 0) {
        ENTROPY_LOG_WARNING("FileSystemService: maxInFlight 0 is not usable, using 1");
        _config.maxInFlight = 1;
    }

    const size_t laneCount = workService->getThreadCount();
    RefObject<Concurrency::WorkContractGroup> group =
        makeRef<Concurrency::WorkContractGroup>(3 * _config.maxInFlight, "FileSystem", laneCount);
    _pinnedLaneCount.store(laneCount, std::memory_order_release);

    {
        std::lock_guard<std::mutex> lock(_mutex);
        _group = group;
        _stopping = false;
        _inFlight = 0;
        _deliveriesOutstanding = 0;
    }

    BackendRequest fileRegistration = registerHandler("file", makeRef<LocalBackendHandler>());

    if (fileRegistration.error.code != FileError::None) {
        ENTROPY_LOG_WARNING(std::format("FileSystemService: built-in 'file' handler not registered, keeping the "
                                        "existing one: {}",
                                        fileRegistration.error.message));
    }

    BackendRequest registration = registerHandler("memory", makeRef<MemoryBackendHandler>());

    if (registration.error.code != FileError::None) {
        ENTROPY_LOG_WARNING(std::format("FileSystemService: built-in 'memory' handler not registered, keeping the "
                                        "existing one: {}",
                                        registration.error.message));
    }

    ENTROPY_LOG_INFO(std::format("FileSystemService: loaded, maxInFlight {}, contract group capacity {}, {} pinned lanes",
                                 _config.maxInFlight, group->capacity(), laneCount));
}

void FileSystemService::start() {
    if (!_group) {
        ENTROPY_LOG_ERROR("FileSystemService: start() called before a successful load()");
        return;
    }

    RefObject<Concurrency::WorkService> workService = _workService.lock();

    if (!workService) {
        ENTROPY_LOG_ERROR("FileSystemService: start() found the WorkService gone");
        return;
    }

    {
        std::lock_guard<std::mutex> lock(_mutex);
        _stopping = false;
    }

    if (!_groupRegistered) {
        if (_group->isStopping()) {
            _group->resume();
        }

        const auto status = workService->addWorkContractGroup(_group.get());

        if (status != Concurrency::WorkService::GroupOperationStatus::Added) {
            ENTROPY_LOG_ERROR(std::format("FileSystemService: contract group not registered with WorkService (status {})",
                                          static_cast<int>(status)));
            throw std::runtime_error("Failed to register FileSystemService WorkContractGroup with WorkService");
        }

        _groupRegistered = true;
    }

    if (!_capacityCallback) {
        _capacityCallback = _group->addOnCapacityAvailable([this]() {
            pump();
        });
    }

    pump();
    ENTROPY_LOG_INFO("FileSystemService: started, contract group registered with WorkService");
}

void FileSystemService::stop() {
    if (!_group) {
        return;
    }

    std::deque<QueuedEntry> queuedOperations;
    std::deque<QueuedEntry> queuedDeliveries;
    std::vector<std::shared_ptr<Concurrency::OperationStateBase<FileErrorInfo>>> dispatched;
    bool alreadyStopped = false;

    {
        std::lock_guard<std::mutex> lock(_mutex);
        alreadyStopped = _stopping;
        _stopping = true;
        queuedOperations.swap(_queuedOperations);
        queuedDeliveries.swap(_queuedDeliveries);
        dispatched.reserve(_dispatched.size());

        for (const auto& [operationId, operation] : _dispatched) {
            dispatched.push_back(operation);
        }
    }

    if (alreadyStopped) {
        releaseOrphans();
        return;
    }

    size_t queuedCancelled = 0;
    size_t droppedDeliveries = queuedDeliveries.size();

    for (auto& entry : queuedOperations) {
        if (entry.operation->finishCancelled(stoppedError())) {
            ++queuedCancelled;
        }
    }

    queuedOperations.clear();
    queuedDeliveries.clear();

    for (auto& operation : dispatched) {
        operation->requestCancel(stoppedError());
    }

    const size_t dispatchedCancelled = dispatched.size();
    dispatched.clear();

    std::vector<std::shared_ptr<WatchState>> openWatches;

    {
        std::lock_guard<std::mutex> lock(_mutex);
        openWatches.reserve(_openWatches.size());

        for (const auto& [watchId, weakWatch] : _openWatches) {
            if (auto lockedWatch = weakWatch.lock()) {
                openWatches.push_back(std::move(lockedWatch));
            }
        }

        _openWatches.clear();
    }

    size_t watchesStopped = 0;

    for (auto& openWatch : openWatches) {
        if (openWatch->stop()) {
            ++watchesStopped;
        }
    }

    openWatches.clear();

    if (_groupRegistered) {
        if (auto workService = _workService.lock()) {
            workService->removeWorkContractGroup(_group.get());
        } else {
            ENTROPY_LOG_WARNING("FileSystemService: WorkService gone before stop(), contract group not removed");
        }

        _groupRegistered = false;
    }

    std::vector<std::shared_ptr<WriteStreamState>> openWriteStreams;

    {
        std::lock_guard<std::mutex> lock(_writerMutex);
        openWriteStreams.reserve(_openWriteStreams.size());

        for (const auto& [streamId, weakStream] : _openWriteStreams) {
            if (auto lockedStream = weakStream.lock()) {
                openWriteStreams.push_back(std::move(lockedStream));
            }
        }
    }

    size_t writeStreamsAborted = 0;

    for (auto& writeStream : openWriteStreams) {
        std::shared_ptr<Concurrency::OperationStateBase<FileErrorInfo>> outstanding;

        {
            std::lock_guard<std::mutex> lock(writeStream->mutex);
            outstanding = writeStream->outstanding;
        }

        if (outstanding) {
            outstanding->wait();
        }

        WriteStreamPhase expected = WriteStreamPhase::Open;

        if (writeStream->phase.compare_exchange_strong(expected, WriteStreamPhase::Closing,
                                                       std::memory_order_acq_rel)) {
            abortInline(writeStream->stream);
            ++writeStreamsAborted;
        }

        closeWriteStream(*writeStream);
    }

    openWriteStreams.clear();

    std::vector<std::shared_ptr<Concurrency::OperationStateBase<FileErrorInfo>>> remaining;

    {
        std::lock_guard<std::mutex> lock(_mutex);
        remaining.reserve(_dispatched.size());

        for (const auto& [operationId, operation] : _dispatched) {
            remaining.push_back(operation);
        }
    }

    size_t forceCancelled = 0;

    for (auto& operation : remaining) {
        if (operation->finishCancelled(stoppedError())) {
            ++forceCancelled;
        }
    }

    remaining.clear();

    {
        std::lock_guard<std::mutex> lock(_mutex);
        droppedDeliveries += std::exchange(_droppedDeliveries, 0);
    }

    releaseOrphans();
    ENTROPY_LOG_INFO(std::format("FileSystemService: stopped, {} queued operations cancelled, {} dispatched operations "
                                 "cancelled or asked to cancel, {} force-cancelled after the group drained, {} callback "
                                 "deliveries dropped, {} write streams aborted, {} watches stopped",
                                 queuedCancelled, dispatchedCancelled, forceCancelled, droppedDeliveries,
                                 writeStreamsAborted, watchesStopped));
}

void FileSystemService::unload() {
    if (_group) {
        stop();
    }

    if (_group && _capacityCallback) {
        _group->removeOnCapacityAvailable(*_capacityCallback);
        _capacityCallback.reset();
    }

    releaseOrphans();

    std::unordered_map<std::string, RefObject<IBackendHandler>> handlers;

    {
        std::unique_lock<std::shared_mutex> lock(_handlerMutex);
        handlers.swap(_handlers);
    }

    handlers.clear();

    std::unordered_map<uint64_t, std::weak_ptr<WriteStreamState>> openWriteStreams;

    {
        std::lock_guard<std::mutex> lock(_writerMutex);
        openWriteStreams.swap(_openWriteStreams);
    }

    openWriteStreams.clear();

    RefObject<Concurrency::WorkContractGroup> group;
    std::deque<QueuedEntry> queuedOperations;
    std::deque<QueuedEntry> queuedDeliveries;
    std::unordered_map<uint64_t, std::shared_ptr<Concurrency::OperationStateBase<FileErrorInfo>>> dispatched;
    std::unordered_map<uint64_t, std::weak_ptr<WatchState>> openWatches;
    size_t droppedDeliveries = 0;

    {
        std::lock_guard<std::mutex> lock(_mutex);
        group = std::move(_group);
        queuedOperations.swap(_queuedOperations);
        queuedDeliveries.swap(_queuedDeliveries);
        dispatched.swap(_dispatched);
        openWatches.swap(_openWatches);
        _inFlight = 0;
        _deliveriesOutstanding = 0;
        droppedDeliveries = std::exchange(_droppedDeliveries, 0);
    }

    queuedOperations.clear();
    queuedDeliveries.clear();
    dispatched.clear();
    openWatches.clear();
    group.reset();
    _workService.reset();
    _pinnedLaneCount.store(0, std::memory_order_release);
    ENTROPY_LOG_INFO(std::format("FileSystemService: unloaded, {} callback deliveries dropped since stop",
                                 droppedDeliveries));
}

template <typename T>
Completion<T> FileSystemService::makeState(std::function<void()> release, bool cancelWaitsForFinish) {
    Concurrency::OperationHooks hooks;
    hooks.release = std::move(release);
    hooks.cancelWaitsForFinish = cancelWaitsForFinish;
    hooks.post = [weakSelf = WeakRef<FileSystemService>(this)](std::function<void()> delivery,
                                                                 Concurrency::ExecutionType where,
                                                                 uint32_t pinnedLane) {
        if (auto service = weakSelf.lock()) {
            service->enqueueDelivery(std::move(delivery), where, pinnedLane);
        }
    };
    hooks.pinnedLaneCount = _pinnedLaneCount.load(std::memory_order_acquire);
    return std::make_shared<Concurrency::OperationState<T, FileErrorInfo>>(std::move(hooks));
}

template <typename T>
FileOperation<T> FileSystemService::failNow(FileErrorInfo error) {
    Completion<T> state = makeState<T>({});
    state->fail(std::move(error));
    return FileOperation<T>(std::move(state));
}

template <typename T, typename Invoke>
Completion<T> FileSystemService::submitState(std::string_view operationName, const std::string& path,
                                             RefObject<IBackend> backend, std::vector<WriterKey> writerKeys,
                                             Invoke invoke, std::function<void()> onRelease,
                                             bool cancelWaitsForFinish) {
    const std::string operation(operationName);

    if (!writerKeys.empty() && !acquireWriters(writerKeys)) {
        Completion<T> refused = makeState<T>(std::move(onRelease), cancelWaitsForFinish);
        refused->fail(logRefusal(makeError(
            FileError::Conflict,
            std::format("FileSystemService: {} refused, another operation is writing '{}'", operation, path), path)));
        return refused;
    }

    const uint64_t operationId = _nextOperationId.fetch_add(1, std::memory_order_relaxed);
    Completion<T> state = makeState<T>(
        [weakSelf = WeakRef<FileSystemService>(this), operationId, writerKeys = std::move(writerKeys), backend,
         onRelease = std::move(onRelease), operation, path]() {
            if (onRelease) {
                try {
                    onRelease();
                } catch (const std::exception& exception) {
                    ENTROPY_LOG_ERROR(std::format("FileSystemService: {} '{}' release step threw: {}", operation,
                                                  path, exception.what()));
                } catch (...) {
                    ENTROPY_LOG_ERROR(std::format("FileSystemService: {} '{}' release step threw a non-standard "
                                                  "exception",
                                                  operation, path));
                }
            }

            if (auto service = weakSelf.lock()) {
                service->onOperationReleased(operationId, writerKeys);
            }
        },
        cancelWaitsForFinish);

    std::function<void()> body = [state, backend, invoke = std::move(invoke), operation, path]() mutable {
        if (!state->tryClaim()) {
            return;
        }

        try {
            invoke(*backend, state);
        } catch (const std::exception& exception) {
            std::string message = std::format("FileSystemService: {} '{}' threw: {}", operation, path, exception.what());
            ENTROPY_LOG_ERROR(message);
            state->fail(makeError(FileError::Unknown, std::move(message), path));
        } catch (...) {
            std::string message =
                std::format("FileSystemService: {} '{}' threw a non-standard exception", operation, path);
            ENTROPY_LOG_ERROR(message);
            state->fail(makeError(FileError::Unknown, std::move(message), path));
        }
    };

    bool accepted = false;

    {
        std::lock_guard<std::mutex> lock(_mutex);

        if (_group && !_stopping) {
            _queuedOperations.push_back(
                QueuedEntry{operationId, state, std::move(body), Concurrency::ExecutionType::AnyThread, 0});
            accepted = true;
        }
    }

    if (!accepted) {
        FileErrorInfo error = logRefusal(makeError(
            FileError::None,
            std::format("FileSystemService: {} '{}' cancelled, the service is not running", operation, path), path));
        state->finishCancelled(std::move(error));
        return state;
    }

    pump();
    releaseOrphans();
    return state;
}

template <typename T, typename Invoke>
FileOperation<T> FileSystemService::submit(std::string_view operationName, const std::string& path,
                                           RefObject<IBackend> backend, std::vector<WriterKey> writerKeys,
                                           Invoke invoke) {
    return FileOperation<T>(submitState<T>(operationName, path, std::move(backend), std::move(writerKeys),
                                           std::move(invoke), {}, false));
}

FileOperation<std::vector<uint8_t>> FileSystemService::readFile(std::string path, ReadOptions options) {
    BackendResolution resolution = resolve(path);

    if (!resolution.backend) {
        return failNow<std::vector<uint8_t>>(std::move(resolution.error));
    }

    if (!resolution.backend->capabilities().read) {
        return failNow<std::vector<uint8_t>>(logRefusal(unsupportedError(*resolution.backend, "readFile", path)));
    }

    auto invoke = [relative = std::move(resolution.path), options](IBackend& target,
                                                                   Completion<std::vector<uint8_t>> done) mutable {
        target.readFile(std::move(relative), options, std::move(done));
    };
    return submit<std::vector<uint8_t>>("readFile", path, std::move(resolution.backend), {}, std::move(invoke));
}

FileOperation<uint64_t> FileSystemService::writeFile(std::string path, std::vector<uint8_t> data,
                                                     WriteOptions options) {
    BackendResolution resolution = resolve(path);

    if (!resolution.backend) {
        return failNow<uint64_t>(std::move(resolution.error));
    }

    if (!resolution.backend->capabilities().write) {
        return failNow<uint64_t>(logRefusal(unsupportedError(*resolution.backend, "writeFile", path)));
    }

    std::vector<WriterKey> writerKeys;
    writerKeys.push_back(WriterKey{resolution.backend, resolution.backend->normalizeKey(resolution.path)});

    auto invoke = [relative = std::move(resolution.path), data = std::move(data), options](
                      IBackend& target, Completion<uint64_t> done) mutable {
        target.writeFile(std::move(relative), std::move(data), options, std::move(done));
    };
    return submit<uint64_t>("writeFile", path, std::move(resolution.backend), std::move(writerKeys),
                            std::move(invoke));
}

FileOperation<BatchResult> FileSystemService::writeBatch(std::vector<BatchItem> items, WriteOptions options) {
    if (items.empty()) {
        Completion<BatchResult> state = makeState<BatchResult>({});
        state->complete(BatchResult{});
        return FileOperation<BatchResult>(std::move(state));
    }

    std::vector<ResolvedBatchItem> resolved;
    resolved.reserve(items.size());
    std::vector<WriterKey> writerKeys;
    writerKeys.reserve(items.size());
    std::unordered_set<WriterKey, WriterKeyHash> seenKeys;

    for (auto& item : items) {
        BackendResolution resolution = resolve(item.path);

        if (!resolution.backend) {
            return failNow<BatchResult>(std::move(resolution.error));
        }

        if (!resolution.backend->capabilities().atomicWrite) {
            return failNow<BatchResult>(logRefusal(unsupportedError(*resolution.backend, "writeBatch", item.path)));
        }

        WriterKey writerKey{resolution.backend, resolution.backend->normalizeKey(resolution.path)};

        if (!seenKeys.insert(writerKey).second) {
            return failNow<BatchResult>(logRefusal(makeError(
                FileError::InvalidPath, std::format("FileSystemService: writeBatch names '{}' twice", item.path),
                item.path)));
        }

        writerKeys.push_back(std::move(writerKey));
        resolved.push_back(ResolvedBatchItem{std::move(resolution.backend), std::move(resolution.path), item.path,
                                             std::move(item.data)});
    }

    const std::string firstPath = items.front().path;
    RefObject<IBackend> firstBackend = resolved.front().backend;

    auto invoke = [resolved = std::move(resolved), options, firstPath](IBackend&,
                                                                       Completion<BatchResult> done) mutable {
        auto run = std::make_shared<BatchRun>();
        run->perFile.resize(resolved.size());
        run->remaining.store(resolved.size(), std::memory_order_relaxed);
        run->total = resolved.size();

        auto finishOne = [run, done, firstPath]() {
            if (run->remaining.fetch_sub(1, std::memory_order_acq_rel) != 1) {
                return;
            }

            if (run->cancelled.load(std::memory_order_acquire)) {
                done->finishCancelled(makeError(FileError::None, "FileSystemService: writeBatch cancelled", firstPath));
                return;
            }

            done->complete(BatchResult{std::move(run->perFile)});
        };

        for (size_t index = 0; index < resolved.size(); ++index) {
            if (done->cancelRequested()) {
                run->cancelled.store(true, std::memory_order_release);
                finishOne();
                continue;
            }

            ResolvedBatchItem& item = resolved[index];
            Completion<ChangeStamp> inner = makeInnerState<ChangeStamp>(done);
            FileOperation<ChangeStamp> replaced(inner);

            const bool attached = replaced.onComplete(
                [run, index, finishOne, done, itemPath = item.path](const FileOperation<ChangeStamp>& result) {
                    try {
                        if (result.status() == Concurrency::OperationStatus::Cancelled) {
                            run->cancelled.store(true, std::memory_order_release);
                        } else if (result.status() == Concurrency::OperationStatus::Failed) {
                            run->perFile[index] = result.error();
                        }
                    } catch (const std::exception& exception) {
                        done->fail(makeError(FileError::Unknown,
                                             std::format("FileSystemService: writeBatch '{}' could not record its "
                                                         "result: {}",
                                                         itemPath, exception.what()),
                                             itemPath));
                    } catch (...) {
                        done->fail(makeError(
                            FileError::Unknown,
                            std::format("FileSystemService: writeBatch '{}' could not record its result", itemPath),
                            itemPath));
                    }

                    finishOne();
                });

            if (!attached) {
                run->perFile[index] = makeError(
                    FileError::Unknown,
                    std::format("FileSystemService: writeBatch '{}' could not attach its continuation", item.path),
                    item.path);
                finishOne();
                continue;
            }

            try {
                item.backend->replaceFile(std::move(item.relative), std::move(item.data), options, std::nullopt,
                                          inner);
            } catch (const std::exception& exception) {
                inner->fail(makeError(
                    FileError::Unknown,
                    std::format("FileSystemService: writeBatch '{}' threw: {}", item.path, exception.what()),
                    item.path));
            } catch (...) {
                inner->fail(makeError(
                    FileError::Unknown,
                    std::format("FileSystemService: writeBatch '{}' threw a non-standard exception", item.path),
                    item.path));
            }
        }
    };
    return submit<BatchResult>("writeBatch", firstPath, std::move(firstBackend), std::move(writerKeys),
                               std::move(invoke));
}

FileOperation<ChangeStamp> FileSystemService::editFile(std::string path, EditFunction edit) {
    BackendResolution resolution = resolve(path);

    if (!resolution.backend) {
        return failNow<ChangeStamp>(std::move(resolution.error));
    }

    const Capabilities capabilities = resolution.backend->capabilities();

    if (!capabilities.read || !capabilities.metadata || !capabilities.atomicWrite) {
        return failNow<ChangeStamp>(logRefusal(unsupportedError(*resolution.backend, "editFile", path)));
    }

    if (!edit) {
        return failNow<ChangeStamp>(logRefusal(makeError(
            FileError::InvalidPath, std::format("FileSystemService: editFile '{}' was given no edit function", path),
            path)));
    }

    std::vector<WriterKey> writerKeys;
    writerKeys.push_back(WriterKey{resolution.backend, resolution.backend->normalizeKey(resolution.path)});

    auto invoke = [relative = std::move(resolution.path), edit = std::move(edit), backendRef = resolution.backend,
                   fullPath = path](IBackend& target, Completion<ChangeStamp> done) {
        Completion<Metadata> stampState = makeInnerState<Metadata>(done);
        FileOperation<Metadata> stamped(stampState);

        const bool attached = stamped.onComplete(
            [done, backendRef, relative, fullPath, edit](const FileOperation<Metadata>& result) {
                try {
                    if (result.status() != Concurrency::OperationStatus::Complete) {
                        forwardFailure(result, done);
                        return;
                    }

                    editReadStep(done, backendRef, relative, fullPath, edit, result.value().stamp);
                } catch (const std::exception& exception) {
                    done->fail(makeError(FileError::Unknown,
                                         std::format("FileSystemService: editFile '{}' could not read the file: {}",
                                                     fullPath, exception.what()),
                                         fullPath));
                } catch (...) {
                    done->fail(makeError(
                        FileError::Unknown,
                        std::format("FileSystemService: editFile '{}' could not read the file", fullPath), fullPath));
                }
            });

        if (!attached) {
            done->fail(makeError(
                FileError::Unknown,
                std::format("FileSystemService: editFile '{}' could not attach its continuation", fullPath), fullPath));
            return;
        }

        target.getMetadata(relative, stampState);
    };
    return submit<ChangeStamp>("editFile", path, std::move(resolution.backend), std::move(writerKeys),
                               std::move(invoke));
}

FileOperation<ReadStream> FileSystemService::openRead(std::string path) {
    BackendResolution resolution = resolve(path);

    if (!resolution.backend) {
        return failNow<ReadStream>(std::move(resolution.error));
    }

    if (!resolution.backend->capabilities().streams) {
        return failNow<ReadStream>(logRefusal(unsupportedError(*resolution.backend, "openRead", path)));
    }

    auto invoke = [relative = std::move(resolution.path), fullPath = path,
                   weakService = WeakRef<FileSystemService>(this),
                   backendRef = resolution.backend](IBackend& target, Completion<ReadStream> done) mutable {
        Completion<std::shared_ptr<IReadStream>> inner = makeInnerState<std::shared_ptr<IReadStream>>(done);
        FileOperation<std::shared_ptr<IReadStream>> opened(inner);

        const bool attached = opened.onComplete(
            [done, fullPath, weakService, backendRef](const FileOperation<std::shared_ptr<IReadStream>>& result) {
                try {
                    if (result.status() != Concurrency::OperationStatus::Complete) {
                        forwardFailure(result, done);
                        return;
                    }

                    if (!result.value()) {
                        done->fail(makeError(
                            FileError::Unknown,
                            std::format("FileSystemService: openRead '{}' got no stream from the backend", fullPath),
                            fullPath));
                        return;
                    }

                    auto state = std::make_shared<ReadStreamState>();
                    state->service = weakService;
                    state->backend = backendRef;
                    state->stream = result.value();
                    state->path = fullPath;
                    done->complete(ReadStream(std::move(state)));
                } catch (const std::exception& exception) {
                    done->fail(makeError(FileError::Unknown,
                                         std::format("FileSystemService: openRead '{}' could not open its stream: {}",
                                                     fullPath, exception.what()),
                                         fullPath));
                } catch (...) {
                    done->fail(makeError(
                        FileError::Unknown,
                        std::format("FileSystemService: openRead '{}' could not open its stream", fullPath), fullPath));
                }
            });

        if (!attached) {
            done->fail(makeError(
                FileError::Unknown,
                std::format("FileSystemService: openRead '{}' could not attach its continuation", fullPath), fullPath));
            return;
        }

        target.openRead(std::move(relative), inner);
    };
    return submit<ReadStream>("openRead", path, std::move(resolution.backend), {}, std::move(invoke));
}

FileOperation<WriteStream> FileSystemService::openWrite(std::string path, WriteOptions options) {
    BackendResolution resolution = resolve(path);

    if (!resolution.backend) {
        return failNow<WriteStream>(std::move(resolution.error));
    }

    const Capabilities capabilities = resolution.backend->capabilities();

    if (!capabilities.streams || !capabilities.atomicWrite) {
        return failNow<WriteStream>(logRefusal(unsupportedError(*resolution.backend, "openWrite", path)));
    }

    std::vector<WriterKey> writerKeys;
    writerKeys.push_back(WriterKey{resolution.backend, resolution.backend->normalizeKey(resolution.path)});

    if (!acquireWriters(writerKeys)) {
        return failNow<WriteStream>(logRefusal(makeError(
            FileError::Conflict,
            std::format("FileSystemService: openWrite refused, another operation is writing '{}'", path), path)));
    }

    auto state = std::make_shared<WriteStreamState>();
    state->service = WeakRef<FileSystemService>(this);
    state->backend = resolution.backend;
    state->path = path;
    state->streamId = _nextOperationId.fetch_add(1, std::memory_order_relaxed);
    state->writerKeys = std::move(writerKeys);

    std::function<void()> onRelease = [weakState = std::weak_ptr<WriteStreamState>(state)]() {
        std::shared_ptr<WriteStreamState> locked = weakState.lock();

        if (!locked) {
            return;
        }

        WriteStreamPhase expected = WriteStreamPhase::Opening;

        if (!locked->phase.compare_exchange_strong(expected, WriteStreamPhase::Closed, std::memory_order_acq_rel)) {
            return;
        }

        if (auto service = locked->service.lock()) {
            service->closeWriteStream(*locked);
        }
    };

    auto invoke = [relative = std::move(resolution.path), options, fullPath = path,
                   state](IBackend& target, Completion<WriteStream> done) mutable {
        Completion<std::shared_ptr<IWriteStream>> inner = makeInnerState<std::shared_ptr<IWriteStream>>(done);
        FileOperation<std::shared_ptr<IWriteStream>> opened(inner);

        const bool attached = opened.onComplete(
            [done, fullPath,
             state = std::move(state)](const FileOperation<std::shared_ptr<IWriteStream>>& result) mutable {
                try {
                    if (result.status() != Concurrency::OperationStatus::Complete) {
                        forwardFailure(result, done);
                        return;
                    }

                    if (!result.value()) {
                        done->fail(makeError(
                            FileError::Unknown,
                            std::format("FileSystemService: openWrite '{}' got no stream from the backend", fullPath),
                            fullPath));
                        return;
                    }

                    state->stream = result.value();
                    WriteStreamPhase expected = WriteStreamPhase::Opening;

                    if (!state->phase.compare_exchange_strong(expected, WriteStreamPhase::Open,
                                                              std::memory_order_acq_rel)) {
                        abortInline(state->stream);
                        return;
                    }

                    if (auto service = state->service.lock()) {
                        service->trackWriteStream(state);
                    }

                    done->complete(WriteStream(std::move(state)));
                } catch (const std::exception& exception) {
                    done->fail(makeError(FileError::Unknown,
                                         std::format("FileSystemService: openWrite '{}' could not open its stream: {}",
                                                     fullPath, exception.what()),
                                         fullPath));
                } catch (...) {
                    done->fail(makeError(
                        FileError::Unknown,
                        std::format("FileSystemService: openWrite '{}' could not open its stream", fullPath),
                        fullPath));
                }
            });

        if (!attached) {
            done->fail(makeError(
                FileError::Unknown,
                std::format("FileSystemService: openWrite '{}' could not attach its continuation", fullPath),
                fullPath));
            return;
        }

        target.openWrite(std::move(relative), options, inner);
    };
    return FileOperation<WriteStream>(submitState<WriteStream>("openWrite", path, std::move(resolution.backend), {},
                                                               std::move(invoke), std::move(onRelease), false));
}

FileOperation<ListPage> FileSystemService::list(std::string path, ListOptions options) {
    BackendResolution resolution = resolve(path);

    if (!resolution.backend) {
        return failNow<ListPage>(std::move(resolution.error));
    }

    if (!resolution.backend->capabilities().list) {
        return failNow<ListPage>(logRefusal(unsupportedError(*resolution.backend, "list", path)));
    }

    auto invoke = [relative = std::move(resolution.path), options, fullPath = path](IBackend& target,
                                                                                    Completion<ListPage> done) mutable {
        Completion<std::vector<DirectoryEntry>> inner = makeInnerState<std::vector<DirectoryEntry>>(done);
        FileOperation<std::vector<DirectoryEntry>> enumerated(inner);

        const bool attached = enumerated.onComplete(
            [done, options, fullPath](const FileOperation<std::vector<DirectoryEntry>>& result) {
                try {
                    if (result.status() == Concurrency::OperationStatus::Cancelled) {
                        done->finishCancelled(result.error());
                        return;
                    }

                    if (result.status() != Concurrency::OperationStatus::Complete) {
                        done->fail(result.error());
                        return;
                    }

                    auto index = std::make_shared<ListingIndex>();
                    index->entries = result.value();
                    index->pageSize = options.pageSize;

                    if (options.sortByName) {
                        std::stable_sort(index->entries.begin(), index->entries.end(),
                                         [](const DirectoryEntry& left, const DirectoryEntry& right) {
                                             return left.name < right.name;
                                         });
                    }

                    done->complete(makeListPage(PageToken(index, 0)));
                } catch (const std::exception& exception) {
                    done->fail(makeError(
                        FileError::Unknown,
                        std::format("FileSystemService: list '{}' could not build its pages: {}", fullPath,
                                    exception.what()),
                        fullPath));
                } catch (...) {
                    done->fail(makeError(
                        FileError::Unknown,
                        std::format("FileSystemService: list '{}' could not build its pages", fullPath), fullPath));
                }
            });

        if (!attached) {
            done->fail(makeError(FileError::Unknown,
                                 std::format("FileSystemService: list '{}' could not attach its continuation", fullPath),
                                 fullPath));
            return;
        }

        target.enumerate(std::move(relative), options.withDetails, inner);
    };
    return submit<ListPage>("list", path, std::move(resolution.backend), {}, std::move(invoke));
}

FileOperation<ListPage> FileSystemService::listPage(PageToken token) {
    if (!token.valid()) {
        return failNow<ListPage>(logRefusal(makeError(
            FileError::InvalidPath, "FileSystemService: listPage was given an invalid page token", std::string())));
    }

    Completion<ListPage> state = makeState<ListPage>({});
    state->complete(makeListPage(token));
    return FileOperation<ListPage>(std::move(state));
}

FileOperation<Metadata> FileSystemService::getMetadata(std::string path) {
    BackendResolution resolution = resolve(path);

    if (!resolution.backend) {
        return failNow<Metadata>(std::move(resolution.error));
    }

    if (!resolution.backend->capabilities().metadata) {
        return failNow<Metadata>(logRefusal(unsupportedError(*resolution.backend, "getMetadata", path)));
    }

    auto invoke = [relative = std::move(resolution.path)](IBackend& target, Completion<Metadata> done) mutable {
        target.getMetadata(std::move(relative), std::move(done));
    };
    return submit<Metadata>("getMetadata", path, std::move(resolution.backend), {}, std::move(invoke));
}

FileOperation<Done> FileSystemService::setMetadata(std::string path, MetadataUpdate update) {
    BackendResolution resolution = resolve(path);

    if (!resolution.backend) {
        return failNow<Done>(std::move(resolution.error));
    }

    if (!resolution.backend->capabilities().setMetadata) {
        return failNow<Done>(logRefusal(unsupportedError(*resolution.backend, "setMetadata", path)));
    }

    std::vector<WriterKey> writerKeys;
    writerKeys.push_back(WriterKey{resolution.backend, resolution.backend->normalizeKey(resolution.path)});

    auto invoke = [relative = std::move(resolution.path), update = std::move(update)](IBackend& target,
                                                                                      Completion<Done> done) mutable {
        target.setMetadata(std::move(relative), std::move(update), std::move(done));
    };
    return submit<Done>("setMetadata", path, std::move(resolution.backend), std::move(writerKeys), std::move(invoke));
}

FileOperation<Done> FileSystemService::removeFile(std::string path) {
    BackendResolution resolution = resolve(path);

    if (!resolution.backend) {
        return failNow<Done>(std::move(resolution.error));
    }

    if (!resolution.backend->capabilities().remove) {
        return failNow<Done>(logRefusal(unsupportedError(*resolution.backend, "removeFile", path)));
    }

    std::vector<WriterKey> writerKeys;
    writerKeys.push_back(WriterKey{resolution.backend, resolution.backend->normalizeKey(resolution.path)});

    auto invoke = [relative = std::move(resolution.path)](IBackend& target, Completion<Done> done) mutable {
        target.remove(std::move(relative), std::move(done));
    };
    return submit<Done>("removeFile", path, std::move(resolution.backend), std::move(writerKeys), std::move(invoke));
}

FileOperation<Done> FileSystemService::rename(std::string from, std::string to) {
    BackendResolution fromResolution = resolve(from);

    if (!fromResolution.backend) {
        return failNow<Done>(std::move(fromResolution.error));
    }

    BackendResolution toResolution = resolve(to);

    if (!toResolution.backend) {
        return failNow<Done>(std::move(toResolution.error));
    }

    if (fromResolution.backend.get() != toResolution.backend.get()) {
        return failNow<Done>(logRefusal(makeError(
            FileError::Unsupported,
            std::format("FileSystemService: rename across backends is not supported ('{}' to '{}')", from, to), from)));
    }

    if (!fromResolution.backend->capabilities().rename) {
        return failNow<Done>(logRefusal(unsupportedError(*fromResolution.backend, "rename", from)));
    }

    std::vector<WriterKey> writerKeys;
    writerKeys.push_back(WriterKey{fromResolution.backend, fromResolution.backend->normalizeKey(fromResolution.path)});
    WriterKey toKey{fromResolution.backend, fromResolution.backend->normalizeKey(toResolution.path)};
    const bool sameKey = toKey == writerKeys.front();

    if (!sameKey) {
        writerKeys.push_back(std::move(toKey));
    }

    auto invoke = [fromRelative = std::move(fromResolution.path), toRelative = std::move(toResolution.path)](
                      IBackend& target, Completion<Done> done) mutable {
        target.rename(std::move(fromRelative), std::move(toRelative), std::move(done));
    };
    return submit<Done>("rename", from, std::move(fromResolution.backend), std::move(writerKeys), std::move(invoke));
}

FileOperation<Done> FileSystemService::createFolder(std::string path) {
    BackendResolution resolution = resolve(path);

    if (!resolution.backend) {
        return failNow<Done>(std::move(resolution.error));
    }

    if (!resolution.backend->capabilities().createFolder) {
        return failNow<Done>(logRefusal(unsupportedError(*resolution.backend, "createFolder", path)));
    }

    auto invoke = [relative = std::move(resolution.path)](IBackend& target, Completion<Done> done) mutable {
        target.createFolder(std::move(relative), std::move(done));
    };
    return submit<Done>("createFolder", path, std::move(resolution.backend), {}, std::move(invoke));
}

FileOperation<Done> FileSystemService::copyFile(std::string from, std::string to) {
    BackendResolution fromResolution = resolve(from);

    if (!fromResolution.backend) {
        return failNow<Done>(std::move(fromResolution.error));
    }

    BackendResolution toResolution = resolve(to);

    if (!toResolution.backend) {
        return failNow<Done>(std::move(toResolution.error));
    }

    if (fromResolution.backend.get() != toResolution.backend.get()) {
        return failNow<Done>(logRefusal(makeError(
            FileError::Unsupported,
            std::format("FileSystemService: copyFile across backends is not supported ('{}' to '{}')", from, to),
            from)));
    }

    if (!fromResolution.backend->capabilities().copy) {
        return failNow<Done>(logRefusal(unsupportedError(*fromResolution.backend, "copyFile", from)));
    }

    std::vector<WriterKey> writerKeys;
    writerKeys.push_back(WriterKey{fromResolution.backend, fromResolution.backend->normalizeKey(toResolution.path)});

    auto invoke = [fromRelative = std::move(fromResolution.path), toRelative = std::move(toResolution.path)](
                      IBackend& target, Completion<Done> done) mutable {
        target.copy(std::move(fromRelative), std::move(toRelative), std::move(done));
    };
    return submit<Done>("copyFile", from, std::move(fromResolution.backend), std::move(writerKeys),
                        std::move(invoke));
}

FileOperation<Watch> FileSystemService::watchDirectory(std::string path, WatchCallback callback,
                                                     Concurrency::ExecutionType where, uint32_t pinnedLane) {
    BackendResolution resolution = resolve(path);

    if (!resolution.backend) {
        return failNow<Watch>(std::move(resolution.error));
    }

    const Capabilities capabilities = resolution.backend->capabilities();

    if (!capabilities.watch) {
        return failNow<Watch>(logRefusal(unsupportedError(*resolution.backend, "watchDirectory", path)));
    }

    if (!callback) {
        return failNow<Watch>(logRefusal(makeError(
            FileError::InvalidPath, std::format("FileSystemService: watchDirectory '{}' was given no callback", path),
            path)));
    }

    const size_t laneCount = _pinnedLaneCount.load(std::memory_order_acquire);

    if (where == Concurrency::ExecutionType::PinnedThread && pinnedLane >= laneCount) {
        return failNow<Watch>(logRefusal(makeError(
            FileError::InvalidPath,
            std::format("FileSystemService: watchDirectory '{}' pinned lane {} is out of range (lane count {})", path,
                        pinnedLane, laneCount),
            path)));
    }

    auto channel = std::make_shared<WatchChannel>();
    channel->service = WeakRef<FileSystemService>(this);
    channel->path = path;
    channel->where = where;
    channel->pinnedLane = pinnedLane;
    channel->callback = std::make_shared<const WatchCallback>(std::move(callback));

    // Events buffer without posting until the operation completes.
    channel->deliveryQueued = true;
    const uint64_t watchId = _nextOperationId.fetch_add(1, std::memory_order_relaxed);

    WatchSink sink = [channel](WatchEvent event) {
        try {
            if (channel->stopped.load(std::memory_order_acquire)) {
                return;
            }

            const bool backendRescan = event.kind == WatchEventKind::Rescan;

            if (!backendRescan) {
                event.path = joinWatchPath(channel->path, event.path);

                if (!event.oldPath.empty()) {
                    event.oldPath = joinWatchPath(channel->path, event.oldPath);
                }
            }

            bool post = false;
            bool overflowed = false;
            std::deque<WatchEvent> dropped;

            {
                std::lock_guard<std::mutex> lock(channel->mutex);

                if (channel->stopped.load(std::memory_order_relaxed)) {
                    return;
                }

                if (backendRescan || channel->buffer.size() >= Watch::BUFFER_CAPACITY) {
                    overflowed = !channel->missed;
                    channel->missed = true;
                    dropped.swap(channel->buffer);
                } else {
                    channel->buffer.push_back(std::move(event));
                }

                if (!channel->deliveryQueued) {
                    channel->deliveryQueued = true;
                    post = true;
                }
            }

            dropped.clear();

            if (overflowed) {
                if (backendRescan) {
                    ENTROPY_LOG_WARNING(std::format(
                        "FileSystemService: backend reported missed events for watch '{}', Rescan queued",
                        channel->path));
                } else {
                    ENTROPY_LOG_WARNING(std::format(
                        "FileSystemService: watch '{}' dropped events past its buffer of {}, Rescan queued",
                        channel->path, Watch::BUFFER_CAPACITY));
                }
            }

            if (post) {
                if (auto service = channel->service.lock()) {
                    service->postWatchDelivery(channel);
                } else {
                    std::lock_guard<std::mutex> lock(channel->mutex);
                    channel->deliveryQueued = false;
                }
            }
        } catch (const std::exception& exception) {
            ENTROPY_LOG_ERROR(std::format("FileSystemService: watch '{}' could not take an event: {}", channel->path,
                                          exception.what()));
        } catch (...) {
            ENTROPY_LOG_ERROR(std::format(
                "FileSystemService: watch '{}' could not take an event, a non-standard exception", channel->path));
        }
    };

    auto invoke = [relative = std::move(resolution.path), fullPath = path, checkFolder = capabilities.metadata,
                   channel, sink = std::move(sink), watchId, weakService = WeakRef<FileSystemService>(this),
                   backendRef = resolution.backend](IBackend& target, Completion<Watch> done) {
        auto watchStep = [relative, fullPath, channel, sink, watchId, weakService,
                          backendRef](Completion<Watch> stepDone) {
            Completion<std::shared_ptr<IWatch>> inner = makeInnerState<std::shared_ptr<IWatch>>(stepDone);
            FileOperation<std::shared_ptr<IWatch>> started(inner);

            const bool attached = started.onComplete([stepDone, fullPath, channel, watchId, weakService](
                                                         const FileOperation<std::shared_ptr<IWatch>>& result) {
                try {
                    if (result.status() != Concurrency::OperationStatus::Complete) {
                        forwardFailure(result, stepDone);
                        return;
                    }

                    if (!result.value()) {
                        stepDone->fail(makeError(
                            FileError::Unknown,
                            std::format("FileSystemService: watchDirectory '{}' got no watch from the backend",
                                        fullPath),
                            fullPath));
                        return;
                    }

                    auto state = std::make_shared<WatchState>();
                    state->service = weakService;
                    state->backendWatch = result.value();
                    state->channel = channel;
                    state->watchId = watchId;

                    if (stepDone->cancelRequested()) {
                        state->stop();
                        stepDone->finishCancelled(makeError(
                            FileError::None, std::format("FileSystemService: watchDirectory '{}' cancelled", fullPath),
                            fullPath));
                        return;
                    }

                    RefObject<FileSystemService> service = weakService.lock();

                    if (!service || !service->trackWatch(state)) {
                        state->stop();
                        stepDone->finishCancelled(makeError(
                            FileError::None,
                            std::format("FileSystemService: watchDirectory '{}' cancelled, the service is not running",
                                        fullPath),
                            fullPath));
                        return;
                    }

                    if (!stepDone->complete(Watch(state))) {
                        state->stop();
                        return;
                    }

                    ENTROPY_LOG_INFO(std::format("FileSystemService: watching '{}'", fullPath));

                    bool postHeld = false;

                    {
                        std::lock_guard<std::mutex> lock(channel->mutex);

                        if (!channel->stopped.load(std::memory_order_relaxed) &&
                            (!channel->buffer.empty() || channel->missed)) {
                            postHeld = true;
                        } else {
                            channel->deliveryQueued = false;
                        }
                    }

                    if (postHeld) {
                        service->postWatchDelivery(channel);
                    }
                } catch (const std::exception& exception) {
                    stepDone->fail(makeError(
                        FileError::Unknown,
                        std::format("FileSystemService: watchDirectory '{}' could not start its watch: {}", fullPath,
                                    exception.what()),
                        fullPath));
                } catch (...) {
                    stepDone->fail(makeError(
                        FileError::Unknown,
                        std::format("FileSystemService: watchDirectory '{}' could not start its watch", fullPath),
                        fullPath));
                }
            });

            if (!attached) {
                stepDone->fail(makeError(
                    FileError::Unknown,
                    std::format("FileSystemService: watchDirectory '{}' could not attach its continuation", fullPath),
                    fullPath));
                return;
            }

            backendRef->watch(relative, sink, inner);
        };

        if (!checkFolder) {
            watchStep(done);
            return;
        }

        Completion<Metadata> stampState = makeInnerState<Metadata>(done);
        FileOperation<Metadata> checked(stampState);

        const bool attached = checked.onComplete([done, fullPath, watchStep](const FileOperation<Metadata>& result) {
            try {
                if (result.status() != Concurrency::OperationStatus::Complete) {
                    forwardFailure(result, done);
                    return;
                }

                if (result.value().type != FileType::Directory) {
                    done->fail(makeError(
                        FileError::InvalidPath,
                        std::format("FileSystemService: watchDirectory '{}' is a file, not a folder", fullPath),
                        fullPath));
                    return;
                }

                watchStep(done);
            } catch (const std::exception& exception) {
                done->fail(makeError(
                    FileError::Unknown,
                    std::format("FileSystemService: watchDirectory '{}' could not check the folder: {}", fullPath,
                                exception.what()),
                    fullPath));
            } catch (...) {
                done->fail(makeError(
                    FileError::Unknown,
                    std::format("FileSystemService: watchDirectory '{}' could not check the folder", fullPath),
                    fullPath));
            }
        });

        if (!attached) {
            done->fail(makeError(
                FileError::Unknown,
                std::format("FileSystemService: watchDirectory '{}' could not attach its continuation", fullPath),
                fullPath));
            return;
        }

        target.getMetadata(relative, stampState);
    };
    return submit<Watch>("watchDirectory", path, std::move(resolution.backend), {}, std::move(invoke));
}

BackendRequest FileSystemService::registerHandler(std::string scheme, RefObject<IBackendHandler> handler) {
    BackendRequest request;

    if (!handler) {
        request.error = logRefusal(makeError(
            FileError::InvalidPath, std::format("FileSystemService: no handler given for scheme '{}'", scheme), scheme));
        return request;
    }

    if (!isSchemeName(scheme)) {
        request.error = logRefusal(makeError(
            FileError::InvalidPath, std::format("FileSystemService: '{}' is not a valid scheme name", scheme), scheme));
        return request;
    }

    const std::string key = lowerAscii(scheme);
    bool inserted = false;

    {
        std::unique_lock<std::shared_mutex> lock(_handlerMutex);
        inserted = _handlers.try_emplace(key, std::move(handler)).second;
    }

    if (!inserted) {
        request.error = logRefusal(makeError(
            FileError::Conflict, std::format("FileSystemService: scheme '{}' already has a handler", key), scheme));
        return request;
    }

    ENTROPY_LOG_INFO(std::format("FileSystemService: registered handler for scheme '{}'", key));
    return request;
}

BackendRequest FileSystemService::requestBackend(std::string path) {
    BackendResolution resolution = resolve(path);
    BackendRequest request;
    request.backend = std::move(resolution.backend);
    request.error = std::move(resolution.error);
    return request;
}

BackendResolution FileSystemService::resolve(std::string_view path) const {
    std::string scheme = "file";
    std::string_view remainder = path;
    bool hasScheme = false;
    const size_t separator = path.find("://");

    if (separator != std::string_view::npos && isSchemeName(path.substr(0, separator))) {
        scheme = lowerAscii(path.substr(0, separator));
        remainder = path.substr(separator + 3);
        hasScheme = true;
    }

    RefObject<IBackendHandler> handler;

    {
        std::shared_lock<std::shared_mutex> lock(_handlerMutex);
        auto found = _handlers.find(scheme);

        if (found != _handlers.end()) {
            handler = found->second;
        }
    }

    BackendResolution resolution;

    if (!handler) {
        std::string message = std::format(
            "FileSystemService: no 'file' handler is registered for '{}'; the 'file' handler serves paths without a "
            "scheme",
            path);

        if (hasScheme) {
            message = std::format("FileSystemService: no handler is registered for scheme '{}' (path '{}')", scheme,
                                  path);
        }

        resolution.error = logRefusal(makeError(FileError::InvalidPath, std::move(message), std::string(path)));
        return resolution;
    }

    try {
        resolution = handler->resolve(remainder);
    } catch (const std::exception& exception) {
        resolution = BackendResolution{};
        resolution.error = makeError(
            FileError::Unknown,
            std::format("FileSystemService: handler for scheme '{}' threw resolving '{}': {}", scheme, path,
                        exception.what()),
            std::string(path));
    } catch (...) {
        resolution = BackendResolution{};
        resolution.error = makeError(
            FileError::Unknown,
            std::format("FileSystemService: handler for scheme '{}' threw resolving '{}'", scheme, path),
            std::string(path));
    }

    if (!resolution.backend && resolution.error.code == FileError::None) {
        resolution.error.code = FileError::InvalidPath;

        if (resolution.error.message.empty()) {
            resolution.error.message =
                std::format("FileSystemService: handler for scheme '{}' gave no backend for '{}'", scheme, path);
        }
    }

    if (resolution.error.path.empty()) {
        resolution.error.path = std::string(path);
    }

    if (!resolution.backend) {
        ENTROPY_LOG_WARNING(std::format("FileSystemService: '{}' did not resolve: {}", path, resolution.error.message));
    }

    return resolution;
}

bool FileSystemService::acquireWriters(const std::vector<WriterKey>& writerKeys) {
    std::lock_guard<std::mutex> lock(_writerMutex);

    for (const auto& writerKey : writerKeys) {
        if (_writers.contains(writerKey)) {
            return false;
        }
    }

    for (const auto& writerKey : writerKeys) {
        _writers.insert(writerKey);
    }

    return true;
}

void FileSystemService::releaseWriters(const std::vector<WriterKey>& writerKeys) {
    std::lock_guard<std::mutex> lock(_writerMutex);

    for (const auto& writerKey : writerKeys) {
        _writers.erase(writerKey);
    }
}

void FileSystemService::onOperationReleased(uint64_t operationId, const std::vector<WriterKey>& writerKeys) {
    if (!writerKeys.empty()) {
        releaseWriters(writerKeys);
    }

    std::shared_ptr<Concurrency::OperationStateBase<FileErrorInfo>> released;

    {
        std::lock_guard<std::mutex> lock(_mutex);
        auto found = _dispatched.find(operationId);

        if (found != _dispatched.end()) {
            released = std::move(found->second);
            _dispatched.erase(found);

            if (_inFlight > 0) {
                --_inFlight;
            }
        }
    }

    released.reset();
    pump();
}

void FileSystemService::enqueueDelivery(std::function<void()> delivery, Concurrency::ExecutionType where,
                                        uint32_t pinnedLane) {
    std::function<void()> body = [weakSelf = WeakRef<FileSystemService>(this), delivery = std::move(delivery)]() {
        delivery();

        if (auto service = weakSelf.lock()) {
            service->onDeliveryFinished();
        }
    };

    bool accepted = false;

    {
        std::lock_guard<std::mutex> lock(_mutex);

        if (_group && !_stopping) {
            _queuedDeliveries.push_back(QueuedEntry{0, nullptr, std::move(body), where, pinnedLane});
            accepted = true;
        } else {
            ++_droppedDeliveries;
        }
    }

    if (accepted) {
        pump();
    }
}

void FileSystemService::onDeliveryFinished() {
    {
        std::lock_guard<std::mutex> lock(_mutex);

        if (_deliveriesOutstanding > 0) {
            --_deliveriesOutstanding;
        }
    }

    pump();
}

void FileSystemService::pump() {
    std::vector<QueuedEntry> discarded;
    std::vector<std::shared_ptr<Concurrency::OperationStateBase<FileErrorInfo>>> lost;

    {
        std::lock_guard<std::mutex> lock(_mutex);

        if (!_group || _stopping) {
            return;
        }

        auto dispatch = [this](QueuedEntry& entry) {
            Concurrency::WorkContractHandle handle =
                _group->createContract(std::move(entry.body), entry.where, entry.pinnedLane);

            if (!handle.valid()) {
                ENTROPY_LOG_ERROR("FileSystemService: work contract could not be created");
                return false;
            }

            const Concurrency::ScheduleResult result = handle.schedule();

            if (result != Concurrency::ScheduleResult::Scheduled) {
                _orphans.push_back(handle);
                ENTROPY_LOG_ERROR(std::format("FileSystemService: work contract not scheduled (result {})",
                                              static_cast<int>(result)));
                return false;
            }

            return true;
        };

        bool groupFull = false;

        while (!_queuedDeliveries.empty() && _deliveriesOutstanding < _config.maxInFlight) {
            if (_group->activeCount() >= _group->capacity()) {
                groupFull = true;
                break;
            }

            QueuedEntry& entry = _queuedDeliveries.front();

            if (dispatch(entry)) {
                ++_deliveriesOutstanding;
            }

            discarded.push_back(std::move(entry));
            _queuedDeliveries.pop_front();
        }

        while (!_queuedOperations.empty()) {
            QueuedEntry& entry = _queuedOperations.front();

            if (entry.operation->claimed() || entry.operation->finished()) {
                discarded.push_back(std::move(entry));
                _queuedOperations.pop_front();
                continue;
            }

            if (groupFull || _inFlight >= _config.maxInFlight) {
                break;
            }

            if (_group->activeCount() >= _group->capacity()) {
                break;
            }

            if (dispatch(entry)) {
                _dispatched.emplace(entry.operationId, entry.operation);
                ++_inFlight;
            } else {
                lost.push_back(entry.operation);
            }

            discarded.push_back(std::move(entry));
            _queuedOperations.pop_front();
        }
    }

    discarded.clear();

    for (auto& operation : lost) {
        operation->fail(makeError(FileError::Unknown, "FileSystemService: work contract could not be scheduled",
                                  std::string()));
    }
}

void FileSystemService::releaseOrphans() {
    std::vector<Concurrency::WorkContractHandle> orphans;

    {
        std::lock_guard<std::mutex> lock(_mutex);
        orphans.swap(_orphans);
    }

    for (auto& handle : orphans) {
        handle.release();
    }
}

void FileSystemService::trackWriteStream(const std::shared_ptr<WriteStreamState>& state) {
    std::lock_guard<std::mutex> lock(_writerMutex);
    _openWriteStreams[state->streamId] = state;
}

void FileSystemService::closeWriteStream(WriteStreamState& state) {
    state.phase.store(WriteStreamPhase::Closed, std::memory_order_release);

    if (!state.keysReleased.exchange(true, std::memory_order_acq_rel)) {
        releaseWriters(state.writerKeys);
    }

    std::lock_guard<std::mutex> lock(_writerMutex);
    _openWriteStreams.erase(state.streamId);
}

bool FileSystemService::trackWatch(const std::shared_ptr<WatchState>& state) {
    std::lock_guard<std::mutex> lock(_mutex);

    if (!_group || _stopping) {
        return false;
    }

    _openWatches[state->watchId] = state;
    return true;
}

void FileSystemService::untrackWatch(uint64_t watchId) {
    std::weak_ptr<WatchState> released;

    {
        std::lock_guard<std::mutex> lock(_mutex);
        auto found = _openWatches.find(watchId);

        if (found != _openWatches.end()) {
            released = std::move(found->second);
            _openWatches.erase(found);
        }
    }
}

void FileSystemService::postWatchDelivery(std::shared_ptr<WatchChannel> channel) {
    const Concurrency::ExecutionType where = channel->where;
    const uint32_t pinnedLane = channel->pinnedLane;

    std::function<void()> drain = [weakSelf = WeakRef<FileSystemService>(this), channel = std::move(channel)]() {
        std::shared_ptr<const WatchCallback> callback;
        std::deque<WatchEvent> events;
        bool rescan = false;

        {
            std::lock_guard<std::mutex> lock(channel->mutex);

            if (channel->stopped.load(std::memory_order_relaxed)) {
                channel->deliveryQueued = false;
                return;
            }

            rescan = std::exchange(channel->missed, false);
            events.swap(channel->buffer);
            callback = channel->callback;
        }

        auto deliver = [&channel, &callback](const WatchEvent& event) {
            if (!callback) {
                return;
            }

            try {
                (*callback)(event);
            } catch (const std::exception& exception) {
                ENTROPY_LOG_ERROR(std::format("FileSystemService: watch callback for '{}' threw: {}", channel->path,
                                              exception.what()));
            } catch (...) {
                ENTROPY_LOG_ERROR(std::format(
                    "FileSystemService: watch callback for '{}' threw a non-standard exception", channel->path));
            }
        };

        if (rescan && !channel->stopped.load(std::memory_order_acquire)) {
            WatchEvent rescanEvent;
            rescanEvent.kind = WatchEventKind::Rescan;
            rescanEvent.path = channel->path;
            deliver(rescanEvent);
        }

        for (const WatchEvent& event : events) {
            if (channel->stopped.load(std::memory_order_acquire)) {
                break;
            }

            deliver(event);
        }

        bool more = false;

        {
            std::lock_guard<std::mutex> lock(channel->mutex);

            if (!channel->stopped.load(std::memory_order_relaxed) && (!channel->buffer.empty() || channel->missed)) {
                more = true;
            } else {
                channel->deliveryQueued = false;
            }
        }

        if (more) {
            if (auto service = weakSelf.lock()) {
                service->postWatchDelivery(channel);
            } else {
                std::lock_guard<std::mutex> lock(channel->mutex);
                channel->deliveryQueued = false;
            }
        }
    };

    enqueueDelivery(std::move(drain), where, pinnedLane);
}

ReadStream::ReadStream(std::shared_ptr<ReadStreamState> state) noexcept : _state(std::move(state)) {}

FileOperation<uint64_t> ReadStream::read(std::span<uint8_t> buffer) const {
    if (!_state) {
        return finishedWithoutService<uint64_t>(
            Concurrency::OperationStatus::Failed,
            logRefusal(makeError(FileError::IOError, "FileSystemService: the read stream is not open", std::string())));
    }

    RefObject<FileSystemService> service = _state->service.lock();

    if (!service) {
        return finishedWithoutService<uint64_t>(
            Concurrency::OperationStatus::Cancelled,
            logRefusal(makeError(
                FileError::None,
                std::format("FileSystemService: streamRead '{}' cancelled, the service is not running", _state->path),
                _state->path)));
    }

    if (buffer.empty()) {
        return service->failNow<uint64_t>(logRefusal(makeError(
            FileError::IOError, std::format("FileSystemService: read buffer for '{}' is empty", _state->path),
            _state->path)));
    }

    std::lock_guard<std::mutex> lock(_state->mutex);

    if (_state->outstanding && !_state->outstanding->finished()) {
        return service->failNow<uint64_t>(logRefusal(makeError(
            FileError::Conflict,
            std::format("FileSystemService: another call on the stream for '{}' is outstanding", _state->path),
            _state->path)));
    }

    auto invoke = [stream = _state->stream, buffer](IBackend&, Completion<uint64_t> done) {
        stream->read(buffer, std::move(done));
    };
    Completion<uint64_t> operation =
        service->submitState<uint64_t>("streamRead", _state->path, _state->backend, {}, std::move(invoke), {}, true);
    _state->outstanding = operation;
    return FileOperation<uint64_t>(std::move(operation));
}

WriteStream::WriteStream(std::shared_ptr<WriteStreamState> state) noexcept : _state(std::move(state)) {}

FileOperation<uint64_t> WriteStream::write(std::vector<uint8_t> data) const {
    if (!_state) {
        return finishedWithoutService<uint64_t>(
            Concurrency::OperationStatus::Failed,
            logRefusal(
                makeError(FileError::IOError, "FileSystemService: the write stream is not open", std::string())));
    }

    RefObject<FileSystemService> service = _state->service.lock();

    if (!service) {
        return finishedWithoutService<uint64_t>(
            Concurrency::OperationStatus::Cancelled,
            logRefusal(makeError(
                FileError::None,
                std::format("FileSystemService: streamWrite '{}' cancelled, the service is not running", _state->path),
                _state->path)));
    }

    std::lock_guard<std::mutex> lock(_state->mutex);

    if (_state->phase.load(std::memory_order_acquire) != WriteStreamPhase::Open) {
        return service->failNow<uint64_t>(logRefusal(makeError(
            FileError::IOError, std::format("FileSystemService: the write stream for '{}' is closed", _state->path),
            _state->path)));
    }

    if (_state->outstanding && !_state->outstanding->finished()) {
        return service->failNow<uint64_t>(logRefusal(makeError(
            FileError::Conflict,
            std::format("FileSystemService: another call on the stream for '{}' is outstanding", _state->path),
            _state->path)));
    }

    auto invoke = [state = _state, data = std::move(data)](IBackend&, Completion<uint64_t> done) mutable {
        state->stream->write(std::move(data), std::move(done));
    };
    std::function<void()> onRelease = [weakState = std::weak_ptr<WriteStreamState>(_state)]() {
        if (auto state = weakState.lock()) {
            state->outstandingReleased.store(true, std::memory_order_release);
        }
    };
    _state->outstandingReleased.store(false, std::memory_order_release);
    Completion<uint64_t> operation = service->submitState<uint64_t>(
        "streamWrite", _state->path, _state->backend, {}, std::move(invoke), std::move(onRelease), false);
    _state->outstanding = operation;
    return FileOperation<uint64_t>(std::move(operation));
}

FileOperation<ChangeStamp> WriteStream::finish() const {
    if (!_state) {
        return finishedWithoutService<ChangeStamp>(
            Concurrency::OperationStatus::Failed,
            logRefusal(
                makeError(FileError::IOError, "FileSystemService: the write stream is not open", std::string())));
    }

    RefObject<FileSystemService> service = _state->service.lock();

    if (!service) {
        return finishedWithoutService<ChangeStamp>(
            Concurrency::OperationStatus::Cancelled,
            logRefusal(makeError(
                FileError::None,
                std::format("FileSystemService: streamFinish '{}' cancelled, the service is not running", _state->path),
                _state->path)));
    }

    std::lock_guard<std::mutex> lock(_state->mutex);

    if (_state->phase.load(std::memory_order_acquire) != WriteStreamPhase::Open) {
        return service->failNow<ChangeStamp>(logRefusal(makeError(
            FileError::IOError, std::format("FileSystemService: the write stream for '{}' is closed", _state->path),
            _state->path)));
    }

    if (_state->outstanding && !_state->outstanding->finished()) {
        return service->failNow<ChangeStamp>(logRefusal(makeError(
            FileError::Conflict,
            std::format("FileSystemService: another call on the stream for '{}' is outstanding", _state->path),
            _state->path)));
    }

    auto invoke = [state = _state](IBackend&, Completion<ChangeStamp> done) {
        WriteStreamPhase expected = WriteStreamPhase::Open;

        if (!state->phase.compare_exchange_strong(expected, WriteStreamPhase::Closing, std::memory_order_acq_rel)) {
            done->fail(makeError(FileError::IOError,
                                 std::format("FileSystemService: the write stream for '{}' is closed", state->path),
                                 state->path));
            return;
        }

        state->stream->finish(std::move(done));
    };
    std::function<void()> onRelease = [weakState = std::weak_ptr<WriteStreamState>(_state)]() {
        std::shared_ptr<WriteStreamState> locked = weakState.lock();

        if (!locked) {
            return;
        }

        locked->outstandingReleased.store(true, std::memory_order_release);

        if (locked->phase.load(std::memory_order_acquire) != WriteStreamPhase::Closing) {
            return;
        }

        if (auto lockedService = locked->service.lock()) {
            lockedService->closeWriteStream(*locked);
        }
    };
    _state->outstandingReleased.store(false, std::memory_order_release);
    Completion<ChangeStamp> operation = service->submitState<ChangeStamp>(
        "streamFinish", _state->path, _state->backend, {}, std::move(invoke), std::move(onRelease), false);
    _state->outstanding = operation;
    return FileOperation<ChangeStamp>(std::move(operation));
}

FileOperation<Done> WriteStream::abort() const {
    if (!_state) {
        return finishedWithoutService<Done>(
            Concurrency::OperationStatus::Failed,
            logRefusal(
                makeError(FileError::IOError, "FileSystemService: the write stream is not open", std::string())));
    }

    RefObject<FileSystemService> service = _state->service.lock();

    if (!service) {
        return finishedWithoutService<Done>(
            Concurrency::OperationStatus::Cancelled,
            logRefusal(makeError(
                FileError::None,
                std::format("FileSystemService: streamAbort '{}' cancelled, the service is not running", _state->path),
                _state->path)));
    }

    std::lock_guard<std::mutex> lock(_state->mutex);

    if (_state->phase.load(std::memory_order_acquire) != WriteStreamPhase::Open) {
        return service->failNow<Done>(logRefusal(makeError(
            FileError::IOError, std::format("FileSystemService: the write stream for '{}' is closed", _state->path),
            _state->path)));
    }

    if (_state->outstanding && !_state->outstanding->finished()) {
        return service->failNow<Done>(logRefusal(makeError(
            FileError::Conflict,
            std::format("FileSystemService: another call on the stream for '{}' is outstanding", _state->path),
            _state->path)));
    }

    auto invoke = [state = _state](IBackend&, Completion<Done> done) {
        WriteStreamPhase expected = WriteStreamPhase::Open;

        if (!state->phase.compare_exchange_strong(expected, WriteStreamPhase::Closing, std::memory_order_acq_rel)) {
            done->fail(makeError(FileError::IOError,
                                 std::format("FileSystemService: the write stream for '{}' is closed", state->path),
                                 state->path));
            return;
        }

        state->stream->abort(std::move(done));
    };
    std::function<void()> onRelease = [weakState = std::weak_ptr<WriteStreamState>(_state)]() {
        std::shared_ptr<WriteStreamState> locked = weakState.lock();

        if (!locked) {
            return;
        }

        locked->outstandingReleased.store(true, std::memory_order_release);

        if (locked->phase.load(std::memory_order_acquire) != WriteStreamPhase::Closing) {
            return;
        }

        if (auto lockedService = locked->service.lock()) {
            lockedService->closeWriteStream(*locked);
        }
    };
    _state->outstandingReleased.store(false, std::memory_order_release);
    Completion<Done> operation = service->submitState<Done>("streamAbort", _state->path, _state->backend, {},
                                                            std::move(invoke), std::move(onRelease), false);
    _state->outstanding = operation;
    return FileOperation<Done>(std::move(operation));
}

Watch::Watch(std::shared_ptr<WatchState> state) noexcept : _state(std::move(state)) {}

void Watch::stop() const {
    if (_state) {
        _state->stop();
    }
}

size_t FileSystemService::WriterKeyHash::operator()(const WriterKey& key) const noexcept {
    const size_t backendHash = std::hash<RefObject<IBackend>>{}(key.backend);
    const size_t pathHash = std::hash<std::string>{}(key.path);
    return pathHash ^ (backendHash + static_cast<size_t>(0x9e3779b97f4a7c15ull) + (pathHash << 6) + (pathHash >> 2));
}

}  // namespace EntropyEngine::Core::FileSystem
