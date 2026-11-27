/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <format>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "FileSystem/FileSystemService.h"
#include "FileSystem/IBackend.h"
#include "FileSystem/MemoryBackend.h"
#include "FileSystemTestHelpers.h"

using namespace EntropyEngine::Core;
using namespace EntropyEngine::Core::Concurrency;
using namespace EntropyEngine::Core::FileSystem;
using namespace EntropyEngine::Core::Testing;

namespace {

constexpr auto WAIT_TIMEOUT = std::chrono::seconds(10);

struct PendingRead {
    std::string path;
    Completion<std::vector<uint8_t>> done;
};

class GatedBackend : public IBackend {
public:
    const char* className() const noexcept override {
        return "GatedBackend";
    }

    std::string_view type() const noexcept override {
        return "gated";
    }

    Capabilities capabilities() const noexcept override {
        Capabilities capabilities;
        capabilities.read = true;
        capabilities.write = true;
        return capabilities;
    }

    void readFile(std::string path, ReadOptions, Completion<std::vector<uint8_t>> done) override {
        if (path == "throw") {
            throw std::runtime_error("gated backend failure");
        }

        {
            std::lock_guard<std::mutex> lock(_mutex);
            _arrivals.push_back(path);
            _pending.push_back(PendingRead{std::move(path), std::move(done)});
        }

        _condition.notify_all();
    }

    bool waitForPending(size_t count, std::chrono::milliseconds timeout) {
        std::unique_lock<std::mutex> lock(_mutex);
        return _condition.wait_for(lock, timeout, [this, count]() {
            return _pending.size() >= count;
        });
    }

    bool waitForArrivals(size_t count, std::chrono::milliseconds timeout) {
        std::unique_lock<std::mutex> lock(_mutex);
        return _condition.wait_for(lock, timeout, [this, count]() {
            return _arrivals.size() >= count;
        });
    }

    size_t pendingCount() {
        std::lock_guard<std::mutex> lock(_mutex);
        return _pending.size();
    }

    std::vector<std::string> arrivals() {
        std::lock_guard<std::mutex> lock(_mutex);
        return _arrivals;
    }

    PendingRead takeOldest() {
        std::lock_guard<std::mutex> lock(_mutex);
        PendingRead oldest;

        if (_pending.empty()) {
            return oldest;
        }

        oldest = std::move(_pending.front());
        _pending.pop_front();
        return oldest;
    }

private:
    std::mutex _mutex;
    std::condition_variable _condition;
    std::deque<PendingRead> _pending;
    std::vector<std::string> _arrivals;
};

class GatedHandler : public IBackendHandler {
public:
    explicit GatedHandler(RefObject<GatedBackend> backend) : _backend(std::move(backend)) {}

    BackendResolution resolve(std::string_view path) override {
        return BackendResolution{_backend, std::string(path), {}};
    }

private:
    RefObject<GatedBackend> _backend;
};

struct PendingListing {
    std::string path;
    Completion<std::vector<DirectoryEntry>> done;
};

class ListGatedBackend : public IBackend {
public:
    const char* className() const noexcept override {
        return "ListGatedBackend";
    }

    std::string_view type() const noexcept override {
        return "listgated";
    }

    Capabilities capabilities() const noexcept override {
        Capabilities capabilities;
        capabilities.list = true;
        return capabilities;
    }

    void enumerate(std::string path, bool, Completion<std::vector<DirectoryEntry>> done) override {
        {
            std::lock_guard<std::mutex> lock(_mutex);
            _pending.push_back(PendingListing{std::move(path), std::move(done)});
        }

        _condition.notify_all();
    }

    bool waitForPending(size_t count, std::chrono::milliseconds timeout) {
        std::unique_lock<std::mutex> lock(_mutex);
        return _condition.wait_for(lock, timeout, [this, count]() {
            return _pending.size() >= count;
        });
    }

    PendingListing takeOldest() {
        std::lock_guard<std::mutex> lock(_mutex);
        PendingListing oldest;

        if (_pending.empty()) {
            return oldest;
        }

        oldest = std::move(_pending.front());
        _pending.pop_front();
        return oldest;
    }

private:
    std::mutex _mutex;
    std::condition_variable _condition;
    std::deque<PendingListing> _pending;
};

class ListGatedHandler : public IBackendHandler {
public:
    explicit ListGatedHandler(RefObject<ListGatedBackend> backend) : _backend(std::move(backend)) {}

    BackendResolution resolve(std::string_view path) override {
        return BackendResolution{_backend, std::string(path), {}};
    }

private:
    RefObject<ListGatedBackend> _backend;
};

struct PendingStreamRead {
    std::span<uint8_t> buffer;
    Completion<uint64_t> done;
};

/// Parks stream reads until the test completes them; shared so streams can outlive the backend.
class StreamGate {
public:
    void park(std::span<uint8_t> buffer, Completion<uint64_t> done) {
        {
            std::lock_guard<std::mutex> lock(_mutex);
            _pending.push_back(PendingStreamRead{buffer, std::move(done)});
        }

        _condition.notify_all();
    }

    bool waitForPending(size_t count, std::chrono::milliseconds timeout) {
        std::unique_lock<std::mutex> lock(_mutex);
        return _condition.wait_for(lock, timeout, [this, count]() {
            return _pending.size() >= count;
        });
    }

    PendingStreamRead takeOldest() {
        std::lock_guard<std::mutex> lock(_mutex);
        PendingStreamRead oldest;

        if (_pending.empty()) {
            return oldest;
        }

        oldest = std::move(_pending.front());
        _pending.pop_front();
        return oldest;
    }

    /// Completes every parked read with 0 bytes so no waiter is left blocked.
    void releaseAll() {
        while (true) {
            PendingStreamRead held = takeOldest();

            if (!held.done) {
                break;
            }

            held.done->complete(0);
        }
    }

    void markDestroyed() noexcept {
        _destroyed.store(true);
    }

    bool destroyed() const noexcept {
        return _destroyed.load();
    }

private:
    std::mutex _mutex;
    std::condition_variable _condition;
    std::deque<PendingStreamRead> _pending;
    std::atomic<bool> _destroyed{false};
};

class GatedReadStream : public IReadStream {
public:
    explicit GatedReadStream(std::shared_ptr<StreamGate> gate) : _gate(std::move(gate)) {}

    ~GatedReadStream() override {
        _gate->markDestroyed();
    }

    void read(std::span<uint8_t> buffer, Completion<uint64_t> done) override {
        _gate->park(buffer, std::move(done));
    }

private:
    std::shared_ptr<StreamGate> _gate;
};

class GatedStreamBackend : public IBackend {
public:
    GatedStreamBackend() : _gate(std::make_shared<StreamGate>()) {}

    const char* className() const noexcept override {
        return "GatedStreamBackend";
    }

    std::string_view type() const noexcept override {
        return "gatedstream";
    }

    Capabilities capabilities() const noexcept override {
        Capabilities capabilities;
        capabilities.read = true;
        capabilities.streams = true;
        return capabilities;
    }

    void openRead(std::string, Completion<std::shared_ptr<IReadStream>> done) override {
        done->complete(std::make_shared<GatedReadStream>(_gate));
    }

    const std::shared_ptr<StreamGate>& gate() const noexcept {
        return _gate;
    }

private:
    std::shared_ptr<StreamGate> _gate;
};

class GatedStreamHandler : public IBackendHandler {
public:
    explicit GatedStreamHandler(RefObject<GatedStreamBackend> backend) : _backend(std::move(backend)) {}

    BackendResolution resolve(std::string_view path) override {
        return BackendResolution{_backend, std::string(path), {}};
    }

private:
    RefObject<GatedStreamBackend> _backend;
};

/// Completes parked reads on scope exit; declare it after the streams it covers so it runs before they drop.
class ParkedReadGuard {
public:
    explicit ParkedReadGuard(std::shared_ptr<StreamGate> gate) : _gate(std::move(gate)) {}

    ~ParkedReadGuard() {
        _gate->releaseAll();
    }

    ParkedReadGuard(const ParkedReadGuard&) = delete;
    ParkedReadGuard& operator=(const ParkedReadGuard&) = delete;

private:
    std::shared_ptr<StreamGate> _gate;
};

class ThrowingHandler : public IBackendHandler {
public:
    BackendResolution resolve(std::string_view) override {
        throw std::runtime_error("handler failure");
    }
};

/// Records stop() calls in a counter the test shares.
class NoteStopWatch : public IWatch {
public:
    explicit NoteStopWatch(std::shared_ptr<std::atomic<int>> stopCount) : _stopCount(std::move(stopCount)) {}

    void stop() override {
        _stopCount->fetch_add(1);
    }

private:
    std::shared_ptr<std::atomic<int>> _stopCount;
};

/// Keeps the sink watch() was given so the test can feed events straight to the service.
class SinkCaptureBackend : public IBackend {
public:
    SinkCaptureBackend() : _stopCount(std::make_shared<std::atomic<int>>(0)) {}

    const char* className() const noexcept override {
        return "SinkCaptureBackend";
    }

    std::string_view type() const noexcept override {
        return "sinkcapture";
    }

    Capabilities capabilities() const noexcept override {
        Capabilities capabilities;
        capabilities.watch = true;
        return capabilities;
    }

    void watch(std::string, WatchSink sink, Completion<std::shared_ptr<IWatch>> done) override {
        {
            std::lock_guard<std::mutex> lock(_mutex);
            _sink = std::move(sink);
        }

        done->complete(std::make_shared<NoteStopWatch>(_stopCount));
    }

    WatchSink sink() {
        std::lock_guard<std::mutex> lock(_mutex);
        return _sink;
    }

    int stopCount() const {
        return _stopCount->load();
    }

private:
    std::mutex _mutex;
    WatchSink _sink;
    std::shared_ptr<std::atomic<int>> _stopCount;
};

class SinkCaptureHandler : public IBackendHandler {
public:
    explicit SinkCaptureHandler(RefObject<SinkCaptureBackend> backend) : _backend(std::move(backend)) {}

    BackendResolution resolve(std::string_view path) override {
        return BackendResolution{_backend, std::string(path), {}};
    }

private:
    RefObject<SinkCaptureBackend> _backend;
};

/// Claims the watch capability without overriding watch().
class ClaimsWatchBackend : public IBackend {
public:
    const char* className() const noexcept override {
        return "ClaimsWatchBackend";
    }

    std::string_view type() const noexcept override {
        return "claimswatch";
    }

    Capabilities capabilities() const noexcept override {
        Capabilities capabilities;
        capabilities.watch = true;
        return capabilities;
    }
};

class ClaimsWatchHandler : public IBackendHandler {
public:
    explicit ClaimsWatchHandler(RefObject<ClaimsWatchBackend> backend) : _backend(std::move(backend)) {}

    BackendResolution resolve(std::string_view path) override {
        return BackendResolution{_backend, std::string(path), {}};
    }

private:
    RefObject<ClaimsWatchBackend> _backend;
};

constexpr auto QUIET_PERIOD = std::chrono::milliseconds(300);

template <typename Predicate>
bool waitUntil(Predicate predicate, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;

    while (!predicate()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    return true;
}

std::vector<uint8_t> makeBytes(size_t count) {
    return std::vector<uint8_t>(count, 0x5A);
}

class FileSystemServiceTest : public ::testing::Test {
protected:
    std::unique_ptr<FileSystemTestEnvironment> makeEnvironment(size_t maxInFlight) {
        FileSystemService::Config config;
        config.maxInFlight = maxInFlight;
        return std::make_unique<FileSystemTestEnvironment>(config);
    }

    RefObject<GatedBackend> registerGated(FileSystemService& fileSystem) {
        RefObject<GatedBackend> backend = makeRef<GatedBackend>();
        BackendRequest request = fileSystem.registerHandler("gated", makeRef<GatedHandler>(backend));
        EXPECT_EQ(request.error.code, FileError::None);
        return backend;
    }

    RefObject<ListGatedBackend> registerListGated(FileSystemService& fileSystem) {
        RefObject<ListGatedBackend> backend = makeRef<ListGatedBackend>();
        BackendRequest request = fileSystem.registerHandler("listgated", makeRef<ListGatedHandler>(backend));
        EXPECT_EQ(request.error.code, FileError::None);
        return backend;
    }

    RefObject<GatedStreamBackend> registerStreamGated(FileSystemService& fileSystem) {
        RefObject<GatedStreamBackend> backend = makeRef<GatedStreamBackend>();
        BackendRequest request = fileSystem.registerHandler("gatedstream", makeRef<GatedStreamHandler>(backend));
        EXPECT_EQ(request.error.code, FileError::None);
        return backend;
    }

    RefObject<SinkCaptureBackend> registerSinkCapture(FileSystemService& fileSystem) {
        RefObject<SinkCaptureBackend> backend = makeRef<SinkCaptureBackend>();
        BackendRequest request = fileSystem.registerHandler("sinkcapture", makeRef<SinkCaptureHandler>(backend));
        EXPECT_EQ(request.error.code, FileError::None);
        return backend;
    }

    RefObject<ClaimsWatchBackend> registerClaimsWatch(FileSystemService& fileSystem) {
        RefObject<ClaimsWatchBackend> backend = makeRef<ClaimsWatchBackend>();
        BackendRequest request = fileSystem.registerHandler("claimswatch", makeRef<ClaimsWatchHandler>(backend));
        EXPECT_EQ(request.error.code, FileError::None);
        return backend;
    }

    void completeAllPending(GatedBackend& backend) {
        while (backend.pendingCount() > 0) {
            PendingRead held = backend.takeOldest();
            held.done->complete(makeBytes(1));
        }
    }

    template <typename T>
    void expectDone(const FileOperation<T>& operation) {
        ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
        ASSERT_EQ(operation.status(), OperationStatus::Complete) << operation.error().message;
    }

    /// Polls for QUIET_PERIOD, pumping main-thread deliveries when asked, so late events can show up.
    void holdQuiet(FileSystemTestEnvironment& environment, bool pumpMainThread) {
        const auto deadline = std::chrono::steady_clock::now() + QUIET_PERIOD;

        while (std::chrono::steady_clock::now() < deadline) {
            if (pumpMainThread) {
                environment.pumpMainThread();
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }
};

TEST_F(FileSystemServiceTest, MaxInFlightCapsRunningOperationsInFifoOrder) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<GatedBackend> backend = registerGated(fileSystem);

    std::vector<FileOperation<std::vector<uint8_t>>> operations;

    for (size_t index = 0; index < 12; ++index) {
        operations.push_back(fileSystem.readFile(std::format("gated://{}", index)));
    }

    ASSERT_TRUE(backend->waitForPending(4, WAIT_TIMEOUT));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_EQ(backend->pendingCount(), 4u);

    std::vector<std::string> firstArrivals = backend->arrivals();
    ASSERT_EQ(firstArrivals.size(), 4u);

    std::set<std::string> firstSet(firstArrivals.begin(), firstArrivals.end());
    const std::set<std::string> expectedFirst = {"0", "1", "2", "3"};
    EXPECT_EQ(firstSet, expectedFirst);

    for (size_t next = 4; next < 12; ++next) {
        PendingRead held = backend->takeOldest();
        ASSERT_TRUE(held.done != nullptr);
        EXPECT_TRUE(held.done->complete(makeBytes(1)));
        ASSERT_TRUE(backend->waitForArrivals(next + 1, WAIT_TIMEOUT));

        std::vector<std::string> arrivals = backend->arrivals();
        ASSERT_GT(arrivals.size(), next);
        EXPECT_EQ(arrivals[next], std::to_string(next));
        EXPECT_LE(backend->pendingCount(), 4u);
    }

    completeAllPending(*backend);

    for (auto& operation : operations) {
        ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
        EXPECT_EQ(operation.status(), OperationStatus::Complete);
    }
}

TEST_F(FileSystemServiceTest, TenThousandQueuedOperationsComplete) {
    auto environment = makeEnvironment(1);
    FileSystemService& fileSystem = environment->fileSystem();

    FileOperation<uint64_t> write = fileSystem.writeFile("memory://data.bin", makeBytes(16));
    ASSERT_TRUE(write.wait(WAIT_TIMEOUT));
    ASSERT_EQ(write.status(), OperationStatus::Complete);

    std::vector<FileOperation<Metadata>> operations;
    operations.reserve(10000);

    for (size_t index = 0; index < 10000; ++index) {
        operations.push_back(fileSystem.getMetadata("memory://data.bin"));
    }

    size_t completed = 0;

    for (auto& operation : operations) {
        ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));

        if (operation.status() == OperationStatus::Complete) {
            ++completed;
        }
    }

    EXPECT_EQ(completed, operations.size());
}

TEST_F(FileSystemServiceTest, MaxInFlightZeroIsClampedToOne) {
    auto environment = makeEnvironment(0);
    FileSystemService& fileSystem = environment->fileSystem();

    FileOperation<uint64_t> write = fileSystem.writeFile("memory://clamp.bin", makeBytes(8));
    ASSERT_TRUE(write.wait(WAIT_TIMEOUT));
    ASSERT_EQ(write.status(), OperationStatus::Complete);

    std::vector<FileOperation<std::vector<uint8_t>>> operations;

    for (size_t index = 0; index < 100; ++index) {
        operations.push_back(fileSystem.readFile("memory://clamp.bin"));
    }

    for (auto& operation : operations) {
        ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
        EXPECT_EQ(operation.status(), OperationStatus::Complete);
    }
}

TEST_F(FileSystemServiceTest, UnpumpedMainThreadCallbacksDoNotStallDispatch) {
    auto environment = makeEnvironment(2);
    FileSystemService& fileSystem = environment->fileSystem();

    FileOperation<uint64_t> write = fileSystem.writeFile("memory://main.bin", makeBytes(8));
    ASSERT_TRUE(write.wait(WAIT_TIMEOUT));
    ASSERT_EQ(write.status(), OperationStatus::Complete);

    auto callbackCount = std::make_shared<std::atomic<int>>(0);
    std::vector<FileOperation<Metadata>> withCallbacks;

    for (size_t index = 0; index < 16; ++index) {
        withCallbacks.push_back(fileSystem.getMetadata("memory://main.bin"));
        bool registered = withCallbacks.back().onComplete(
            [callbackCount](const FileOperation<Metadata>&) {
                callbackCount->fetch_add(1);
            },
            ExecutionType::MainThread);
        ASSERT_TRUE(registered);
    }

    for (auto& operation : withCallbacks) {
        ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
        EXPECT_EQ(operation.status(), OperationStatus::Complete);
    }

    std::vector<FileOperation<Metadata>> withoutCallbacks;

    for (size_t index = 0; index < 16; ++index) {
        withoutCallbacks.push_back(fileSystem.getMetadata("memory://main.bin"));
    }

    for (auto& operation : withoutCallbacks) {
        ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
        EXPECT_EQ(operation.status(), OperationStatus::Complete);
    }

    EXPECT_EQ(callbackCount->load(), 0);

    bool allDelivered = waitUntil(
        [&]() {
            environment->pumpMainThread();
            return callbackCount->load() >= 16;
        },
        WAIT_TIMEOUT);
    EXPECT_TRUE(allDelivered);
    EXPECT_EQ(callbackCount->load(), 16);
}

TEST_F(FileSystemServiceTest, StopAndStartWithOperationsInEveryState) {
    auto environment = makeEnvironment(2);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<GatedBackend> backend = registerGated(fileSystem);

    auto callbackCount = std::make_shared<std::atomic<int>>(0);
    FileOperation<uint64_t> memoryWrite = fileSystem.writeFile("memory://held.bin", makeBytes(4));
    bool registered = memoryWrite.onComplete(
        [callbackCount](const FileOperation<uint64_t>&) {
            callbackCount->fetch_add(1);
        },
        ExecutionType::MainThread);
    ASSERT_TRUE(registered);
    ASSERT_TRUE(memoryWrite.wait(WAIT_TIMEOUT));
    ASSERT_EQ(memoryWrite.status(), OperationStatus::Complete);

    FileOperation<std::vector<uint8_t>> readA = fileSystem.readFile("gated://a");
    FileOperation<std::vector<uint8_t>> readB = fileSystem.readFile("gated://b");
    ASSERT_TRUE(backend->waitForPending(2, WAIT_TIMEOUT));

    FileOperation<std::vector<uint8_t>> readC = fileSystem.readFile("gated://c");
    FileOperation<std::vector<uint8_t>> readD = fileSystem.readFile("gated://d");
    FileOperation<std::vector<uint8_t>> readE = fileSystem.readFile("gated://e");
    readE.cancel();
    EXPECT_EQ(readE.status(), OperationStatus::Cancelled);

    fileSystem.stop();

    EXPECT_EQ(readA.status(), OperationStatus::Cancelled);
    EXPECT_EQ(readB.status(), OperationStatus::Cancelled);
    EXPECT_EQ(readC.status(), OperationStatus::Cancelled);
    EXPECT_EQ(readD.status(), OperationStatus::Cancelled);
    EXPECT_EQ(readE.status(), OperationStatus::Cancelled);
    EXPECT_EQ(memoryWrite.status(), OperationStatus::Complete);

    for (size_t index = 0; index < 2; ++index) {
        PendingRead held = backend->takeOldest();
        ASSERT_TRUE(held.done != nullptr);
        EXPECT_TRUE(held.done->cancelRequested());
        EXPECT_FALSE(held.done->complete(makeBytes(1)));
    }

    FileOperation<std::vector<uint8_t>> readWhileStopped = fileSystem.readFile("memory://held.bin");
    EXPECT_EQ(readWhileStopped.status(), OperationStatus::Cancelled);

    fileSystem.start();

    FileOperation<uint64_t> writeAfter = fileSystem.writeFile("memory://after.bin", makeBytes(4));
    ASSERT_TRUE(writeAfter.wait(WAIT_TIMEOUT));
    EXPECT_EQ(writeAfter.status(), OperationStatus::Complete);

    FileOperation<std::vector<uint8_t>> readAfter = fileSystem.readFile("memory://after.bin");
    ASSERT_TRUE(readAfter.wait(WAIT_TIMEOUT));
    EXPECT_EQ(readAfter.status(), OperationStatus::Complete);

    FileOperation<std::vector<uint8_t>> gatedAfter = fileSystem.readFile("gated://f");
    ASSERT_TRUE(backend->waitForPending(1, WAIT_TIMEOUT));

    PendingRead heldAfter = backend->takeOldest();
    ASSERT_TRUE(heldAfter.done != nullptr);
    EXPECT_EQ(heldAfter.path, "f");
    EXPECT_TRUE(heldAfter.done->complete(makeBytes(1)));
    ASSERT_TRUE(gatedAfter.wait(WAIT_TIMEOUT));
    EXPECT_EQ(gatedAfter.status(), OperationStatus::Complete);

    bool delivered = waitUntil(
        [&]() {
            environment->pumpMainThread();
            return callbackCount->load() >= 1;
        },
        WAIT_TIMEOUT);
    EXPECT_TRUE(delivered);
    EXPECT_EQ(callbackCount->load(), 1);
}

TEST_F(FileSystemServiceTest, UnknownSchemeFailsAtOnce) {
    auto environment = makeEnvironment(4);

    FileOperation<std::vector<uint8_t>> operation = environment->fileSystem().readFile("nope://x");

    ASSERT_EQ(operation.status(), OperationStatus::Failed);
    EXPECT_EQ(operation.error().code, FileError::InvalidPath);
    EXPECT_NE(operation.error().message.find("nope"), std::string::npos);
}

TEST_F(FileSystemServiceTest, SchemeLessAndFilePathsResolveToTheFileHandler) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();

    BackendRequest relative = fileSystem.requestBackend("saves/db.bin");
    ASSERT_NE(relative.backend.get(), nullptr) << relative.error.message;
    EXPECT_EQ(relative.error.code, FileError::None);
    EXPECT_EQ(relative.backend->type(), "local");

    const std::vector<std::string> others = {"C:/x/y.bin", "/abs/path", "file:///abs"};

    for (const std::string& path : others) {
        BackendRequest request = fileSystem.requestBackend(path);
        EXPECT_EQ(request.error.code, FileError::None) << path;
        EXPECT_EQ(request.backend.get(), relative.backend.get()) << path;
    }
}

TEST_F(FileSystemServiceTest, SchemeLessPathBeforeLoadNamesTheFileHandler) {
    RefObject<FileSystemService> service = makeRef<FileSystemService>();

    FileOperation<std::vector<uint8_t>> operation = service->readFile("saves/db.bin");

    ASSERT_EQ(operation.status(), OperationStatus::Failed);
    EXPECT_EQ(operation.error().code, FileError::InvalidPath);
    EXPECT_NE(operation.error().message.find("file"), std::string::npos);
}

TEST_F(FileSystemServiceTest, RegisterHandlerRefusesTakenOrInvalidSchemes) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();

    BackendRequest taken = fileSystem.registerHandler("memory", makeRef<GatedHandler>(makeRef<GatedBackend>()));
    EXPECT_EQ(taken.error.code, FileError::Conflict);
    EXPECT_EQ(taken.backend.get(), nullptr);

    BackendRequest takenMixedCase =
        fileSystem.registerHandler("Memory", makeRef<GatedHandler>(makeRef<GatedBackend>()));
    EXPECT_EQ(takenMixedCase.error.code, FileError::Conflict);
    EXPECT_EQ(takenMixedCase.backend.get(), nullptr);

    BackendRequest empty = fileSystem.registerHandler("", makeRef<GatedHandler>(makeRef<GatedBackend>()));
    EXPECT_EQ(empty.error.code, FileError::InvalidPath);
    EXPECT_EQ(empty.backend.get(), nullptr);

    BackendRequest slash = fileSystem.registerHandler("a/b", makeRef<GatedHandler>(makeRef<GatedBackend>()));
    EXPECT_EQ(slash.error.code, FileError::InvalidPath);
    EXPECT_EQ(slash.backend.get(), nullptr);

    BackendRequest first = fileSystem.registerHandler("gated", makeRef<GatedHandler>(makeRef<GatedBackend>()));
    EXPECT_EQ(first.error.code, FileError::None);

    BackendRequest second = fileSystem.registerHandler("gated", makeRef<GatedHandler>(makeRef<GatedBackend>()));
    EXPECT_EQ(second.error.code, FileError::Conflict);
    EXPECT_EQ(second.backend.get(), nullptr);
}

TEST_F(FileSystemServiceTest, RequestBackendReturnsBackendOrError) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();

    BackendRequest missing = fileSystem.requestBackend("nope://x");
    EXPECT_EQ(missing.backend.get(), nullptr);
    EXPECT_EQ(missing.error.code, FileError::InvalidPath);

    BackendRequest found = fileSystem.requestBackend("memory://x");
    EXPECT_NE(found.backend.get(), nullptr);
    EXPECT_EQ(found.error.code, FileError::None);
}

TEST_F(FileSystemServiceTest, CapabilityPreCheckFailsAtOnce) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<GatedBackend> backend = registerGated(fileSystem);

    FileOperation<Metadata> operation = fileSystem.getMetadata("gated://x");

    ASSERT_EQ(operation.status(), OperationStatus::Failed);
    EXPECT_EQ(operation.error().code, FileError::Unsupported);
    EXPECT_NE(operation.error().message.find("gated"), std::string::npos);
}

TEST_F(FileSystemServiceTest, BaseDefaultFailsUnsupported) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<GatedBackend> backend = registerGated(fileSystem);

    FileOperation<uint64_t> operation = fileSystem.writeFile("gated://x", makeBytes(4));

    ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
    ASSERT_EQ(operation.status(), OperationStatus::Failed);
    EXPECT_EQ(operation.error().code, FileError::Unsupported);
    EXPECT_NE(operation.error().message.find("writeFile"), std::string::npos);
}

TEST_F(FileSystemServiceTest, BackendExceptionFailsOperation) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<GatedBackend> backend = registerGated(fileSystem);

    FileOperation<std::vector<uint8_t>> operation = fileSystem.readFile("gated://throw");

    ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
    ASSERT_EQ(operation.status(), OperationStatus::Failed);
    EXPECT_EQ(operation.error().code, FileError::Unknown);
    EXPECT_NE(operation.error().message.find("gated backend failure"), std::string::npos);
}

TEST_F(FileSystemServiceTest, CancelQueuedOperationIsSkipped) {
    auto environment = makeEnvironment(1);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<GatedBackend> backend = registerGated(fileSystem);

    FileOperation<std::vector<uint8_t>> readA = fileSystem.readFile("gated://a");
    ASSERT_TRUE(backend->waitForPending(1, WAIT_TIMEOUT));

    FileOperation<std::vector<uint8_t>> readB = fileSystem.readFile("gated://b");
    FileOperation<std::vector<uint8_t>> readC = fileSystem.readFile("gated://c");
    readB.cancel();
    EXPECT_EQ(readB.status(), OperationStatus::Cancelled);

    PendingRead heldA = backend->takeOldest();
    ASSERT_TRUE(heldA.done != nullptr);
    EXPECT_TRUE(heldA.done->complete(makeBytes(1)));
    ASSERT_TRUE(readA.wait(WAIT_TIMEOUT));
    EXPECT_EQ(readA.status(), OperationStatus::Complete);

    ASSERT_TRUE(backend->waitForArrivals(2, WAIT_TIMEOUT));
    ASSERT_TRUE(backend->waitForPending(1, WAIT_TIMEOUT));

    PendingRead heldC = backend->takeOldest();
    ASSERT_TRUE(heldC.done != nullptr);
    EXPECT_TRUE(heldC.done->complete(makeBytes(1)));
    ASSERT_TRUE(readC.wait(WAIT_TIMEOUT));
    EXPECT_EQ(readC.status(), OperationStatus::Complete);

    const std::vector<std::string> expectedArrivals = {"a", "c"};
    EXPECT_EQ(backend->arrivals(), expectedArrivals);
    EXPECT_EQ(readB.status(), OperationStatus::Cancelled);
}

TEST_F(FileSystemServiceTest, CancelRunningOperationOnlyRequests) {
    auto environment = makeEnvironment(2);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<GatedBackend> backend = registerGated(fileSystem);

    FileOperation<std::vector<uint8_t>> readA = fileSystem.readFile("gated://a");
    ASSERT_TRUE(backend->waitForPending(1, WAIT_TIMEOUT));

    readA.cancel();
    EXPECT_EQ(readA.status(), OperationStatus::Running);

    PendingRead held = backend->takeOldest();
    ASSERT_TRUE(held.done != nullptr);
    EXPECT_TRUE(held.done->cancelRequested());
    EXPECT_TRUE(held.done->finishCancelled(FileErrorInfo{}));

    ASSERT_TRUE(readA.wait(WAIT_TIMEOUT));
    EXPECT_EQ(readA.status(), OperationStatus::Cancelled);
}

TEST_F(FileSystemServiceTest, HandlerThatThrowsFailsUnknown) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();

    BackendRequest registered = fileSystem.registerHandler("throwing", makeRef<ThrowingHandler>());
    EXPECT_EQ(registered.error.code, FileError::None);

    FileOperation<std::vector<uint8_t>> operation = fileSystem.readFile("throwing://x");

    ASSERT_EQ(operation.status(), OperationStatus::Failed);
    EXPECT_EQ(operation.error().code, FileError::Unknown);
    EXPECT_NE(operation.error().message.find("handler failure"), std::string::npos);
}

TEST_F(FileSystemServiceTest, RenameAndCopyAcrossBackendsFailUnsupportedAtOnce) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<GatedBackend> backend = registerGated(fileSystem);

    FileOperation<Done> renamed = fileSystem.rename("gated://a", "memory://b");
    ASSERT_EQ(renamed.status(), OperationStatus::Failed);
    EXPECT_EQ(renamed.error().code, FileError::Unsupported);

    FileOperation<Done> copied = fileSystem.copyFile("gated://a", "memory://b");
    ASSERT_EQ(copied.status(), OperationStatus::Failed);
    EXPECT_EQ(copied.error().code, FileError::Unsupported);
}

TEST_F(FileSystemServiceTest, MemoryPathEscapingTheRootFailsInvalidPath) {
    auto environment = makeEnvironment(4);

    FileOperation<std::vector<uint8_t>> operation = environment->fileSystem().readFile("memory://../x");

    ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
    ASSERT_EQ(operation.status(), OperationStatus::Failed);
    EXPECT_EQ(operation.error().code, FileError::InvalidPath);
}

TEST_F(FileSystemServiceTest, OperationsBeforeLoadAreCancelledAtOnce) {
    RefObject<FileSystemService> service = makeRef<FileSystemService>();

    BackendRequest registered = service->registerHandler("memory", makeRef<MemoryBackendHandler>());
    EXPECT_EQ(registered.error.code, FileError::None);

    FileOperation<std::vector<uint8_t>> operation = service->readFile("memory://x");

    ASSERT_EQ(operation.status(), OperationStatus::Cancelled);
    EXPECT_EQ(operation.error().code, FileError::None);
    EXPECT_NE(operation.error().message.find("not running"), std::string::npos);
}

TEST_F(FileSystemServiceTest, OperationsAfterUnloadAreCancelledAtOnce) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();

    fileSystem.stop();
    fileSystem.unload();

    BackendRequest registered = fileSystem.registerHandler("memory", makeRef<MemoryBackendHandler>());
    EXPECT_EQ(registered.error.code, FileError::None);

    FileOperation<std::vector<uint8_t>> operation = fileSystem.readFile("memory://x");

    ASSERT_EQ(operation.status(), OperationStatus::Cancelled);
    EXPECT_EQ(operation.error().code, FileError::None);
    EXPECT_NE(operation.error().message.find("not running"), std::string::npos);
}

TEST_F(FileSystemServiceTest, FullContractGroupDelaysUntilStaleContractsDrain) {
    auto environment = makeEnvironment(1);
    FileSystemService& fileSystem = environment->fileSystem();

    // Only EXPECT between pause and resume so a failure can never leave the workers stopped.
    environment->pauseWorkers();

    std::vector<FileOperation<Metadata>> cancelled;

    for (size_t index = 0; index < 3; ++index) {
        cancelled.push_back(fileSystem.getMetadata("memory://stale.bin"));
        cancelled.back().cancel();
        EXPECT_EQ(cancelled.back().status(), OperationStatus::Cancelled);
    }

    FileOperation<uint64_t> delayed = fileSystem.writeFile("memory://delayed.bin", makeBytes(4));
    EXPECT_EQ(delayed.status(), OperationStatus::Pending);

    environment->resumeWorkers();

    ASSERT_TRUE(delayed.wait(WAIT_TIMEOUT));
    EXPECT_EQ(delayed.status(), OperationStatus::Complete);
}

TEST_F(FileSystemServiceTest, PinnedCallbackLaneIsValidated) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();
    const uint32_t laneCount = static_cast<uint32_t>(environment->workService().getThreadCount());
    ASSERT_GT(laneCount, 0u);

    FileOperation<uint64_t> write = fileSystem.writeFile("memory://pinned.bin", makeBytes(4));
    ASSERT_TRUE(write.wait(WAIT_TIMEOUT));
    ASSERT_EQ(write.status(), OperationStatus::Complete);

    auto ranOnThread = std::make_shared<std::atomic<int64_t>>(-1);
    auto callback = [ranOnThread](const FileOperation<uint64_t>&) {
        ranOnThread->store(static_cast<int64_t>(WorkService::getThreadId()));
    };

    EXPECT_FALSE(write.onComplete(callback, ExecutionType::PinnedThread, laneCount));
    EXPECT_EQ(ranOnThread->load(), -1);

    const uint32_t lastLane = laneCount - 1;
    EXPECT_TRUE(write.onComplete(callback, ExecutionType::PinnedThread, lastLane));

    bool ran = waitUntil(
        [&]() {
            return ranOnThread->load() >= 0;
        },
        WAIT_TIMEOUT);
    ASSERT_TRUE(ran);
    EXPECT_EQ(ranOnThread->load(), static_cast<int64_t>(lastLane));
}

TEST_F(FileSystemServiceTest, CancelReachesTheBackendDuringList) {
    auto environment = makeEnvironment(2);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<ListGatedBackend> backend = registerListGated(fileSystem);

    FileOperation<ListPage> listing = fileSystem.list("listgated://folder");
    ASSERT_TRUE(backend->waitForPending(1, WAIT_TIMEOUT));

    listing.cancel();
    EXPECT_EQ(listing.status(), OperationStatus::Running);

    PendingListing held = backend->takeOldest();
    ASSERT_TRUE(held.done != nullptr);
    EXPECT_TRUE(held.done->cancelRequested());
    EXPECT_TRUE(held.done->finishCancelled(FileErrorInfo{}));

    ASSERT_TRUE(listing.wait(WAIT_TIMEOUT));
    EXPECT_EQ(listing.status(), OperationStatus::Cancelled);
}

TEST_F(FileSystemServiceTest, StopReachesTheBackendDuringList) {
    auto environment = makeEnvironment(2);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<ListGatedBackend> backend = registerListGated(fileSystem);

    FileOperation<ListPage> listing = fileSystem.list("listgated://folder");
    ASSERT_TRUE(backend->waitForPending(1, WAIT_TIMEOUT));

    fileSystem.stop();

    EXPECT_EQ(listing.status(), OperationStatus::Cancelled);

    PendingListing held = backend->takeOldest();
    ASSERT_TRUE(held.done != nullptr);
    EXPECT_TRUE(held.done->cancelRequested());
    EXPECT_TRUE(held.done->finishCancelled(FileErrorInfo{}));
    EXPECT_EQ(listing.status(), OperationStatus::Cancelled);
}

TEST_F(FileSystemServiceTest, OperationsDispatchWhileDeliveriesWaitForTheirQuota) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();

    FileOperation<uint64_t> write = fileSystem.writeFile("memory://quota.bin", makeBytes(8));
    ASSERT_TRUE(write.wait(WAIT_TIMEOUT));
    ASSERT_EQ(write.status(), OperationStatus::Complete);

    constexpr size_t OPERATION_COUNT = 10000;
    auto callbackCount = std::make_shared<std::atomic<size_t>>(0);
    std::vector<FileOperation<Metadata>> operations;
    operations.reserve(OPERATION_COUNT);

    for (size_t index = 0; index < OPERATION_COUNT; ++index) {
        operations.push_back(fileSystem.getMetadata("memory://quota.bin"));
        bool registered = operations.back().onComplete(
            [callbackCount](const FileOperation<Metadata>&) {
                callbackCount->fetch_add(1);
            },
            ExecutionType::MainThread);
        ASSERT_TRUE(registered);
    }

    size_t completed = 0;

    for (auto& operation : operations) {
        ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));

        if (operation.status() == OperationStatus::Complete) {
            ++completed;
        }
    }

    EXPECT_EQ(completed, OPERATION_COUNT);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);

    while (callbackCount->load() < OPERATION_COUNT && std::chrono::steady_clock::now() < deadline) {
        if (environment->pumpMainThread() == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    EXPECT_EQ(callbackCount->load(), OPERATION_COUNT);
}

TEST_F(FileSystemServiceTest, SecondStreamReadWhileOutstandingIsConflict) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<GatedStreamBackend> backend = registerStreamGated(fileSystem);
    std::shared_ptr<StreamGate> gate = backend->gate();

    FileOperation<ReadStream> opened = fileSystem.openRead("gatedstream://file");
    ASSERT_TRUE(opened.wait(WAIT_TIMEOUT));
    ASSERT_EQ(opened.status(), OperationStatus::Complete) << opened.error().message;

    ReadStream stream = opened.value();
    ParkedReadGuard guard(gate);

    std::vector<uint8_t> firstBuffer(8);
    std::vector<uint8_t> secondBuffer(8);

    FileOperation<uint64_t> firstRead = stream.read(firstBuffer);
    ASSERT_TRUE(gate->waitForPending(1, WAIT_TIMEOUT));

    FileOperation<uint64_t> secondRead = stream.read(secondBuffer);
    ASSERT_EQ(secondRead.status(), OperationStatus::Failed);
    EXPECT_EQ(secondRead.error().code, FileError::Conflict);

    PendingStreamRead held = gate->takeOldest();
    ASSERT_TRUE(held.done != nullptr);
    EXPECT_TRUE(held.done->complete(3));

    ASSERT_TRUE(firstRead.wait(WAIT_TIMEOUT));
    EXPECT_EQ(firstRead.status(), OperationStatus::Complete);
    EXPECT_EQ(firstRead.value(), 3u);
}

TEST_F(FileSystemServiceTest, LosingCancelOnAStreamReadWaitsForTheChunk) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<GatedStreamBackend> backend = registerStreamGated(fileSystem);
    std::shared_ptr<StreamGate> gate = backend->gate();

    FileOperation<ReadStream> opened = fileSystem.openRead("gatedstream://file");
    ASSERT_TRUE(opened.wait(WAIT_TIMEOUT));
    ASSERT_EQ(opened.status(), OperationStatus::Complete) << opened.error().message;

    ReadStream stream = opened.value();
    ParkedReadGuard guard(gate);

    std::vector<uint8_t> buffer(8);
    FileOperation<uint64_t> read = stream.read(buffer);
    ASSERT_TRUE(gate->waitForPending(1, WAIT_TIMEOUT));

    PendingStreamRead held = gate->takeOldest();
    ASSERT_TRUE(held.done != nullptr);

    auto cancelReturned = std::make_shared<std::atomic<bool>>(false);
    std::thread canceller([read, cancelReturned]() {
        read.cancel();
        cancelReturned->store(true);
    });

    const bool cancelSeen = waitUntil(
        [&]() {
            return held.done->cancelRequested();
        },
        WAIT_TIMEOUT);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const bool returnedEarly = cancelReturned->load();

    held.buffer[0] = 1;
    held.buffer[1] = 2;
    held.buffer[2] = 3;
    EXPECT_TRUE(held.done->complete(3));
    canceller.join();

    EXPECT_TRUE(cancelSeen);
    EXPECT_FALSE(returnedEarly);
    EXPECT_TRUE(cancelReturned->load());
    ASSERT_TRUE(read.wait(WAIT_TIMEOUT));
    EXPECT_EQ(read.status(), OperationStatus::Complete);
    EXPECT_EQ(read.value(), 3u);
}

TEST_F(FileSystemServiceTest, DroppingAReadStreamWaitsForItsOutstandingRead) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<GatedStreamBackend> backend = registerStreamGated(fileSystem);
    std::shared_ptr<StreamGate> gate = backend->gate();

    std::optional<FileOperation<ReadStream>> opened = fileSystem.openRead("gatedstream://file");
    ASSERT_TRUE(opened->wait(WAIT_TIMEOUT));
    ASSERT_EQ(opened->status(), OperationStatus::Complete) << opened->error().message;

    std::optional<ReadStream> stream = opened->value();
    ParkedReadGuard guard(gate);

    std::vector<uint8_t> buffer(8);
    FileOperation<uint64_t> read = stream->read(buffer);
    ASSERT_TRUE(gate->waitForPending(1, WAIT_TIMEOUT));

    std::thread dropper([&stream, &opened]() {
        stream.reset();
        opened.reset();
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const bool destroyedEarly = gate->destroyed();

    PendingStreamRead held = gate->takeOldest();

    if (held.done != nullptr) {
        EXPECT_TRUE(held.done->complete(1));
    }

    dropper.join();
    held = PendingStreamRead{};

    const bool destroyed = waitUntil(
        [&]() {
            return gate->destroyed();
        },
        WAIT_TIMEOUT);

    EXPECT_FALSE(destroyedEarly);
    EXPECT_TRUE(destroyed);
    ASSERT_TRUE(read.wait(WAIT_TIMEOUT));
    EXPECT_EQ(read.status(), OperationStatus::Complete);
}

TEST_F(FileSystemServiceTest, EmptyHandlesAndEmptyBuffersFailIOError) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();

    ReadStream emptyRead;
    WriteStream emptyWrite;
    std::vector<uint8_t> buffer(4);

    FileOperation<uint64_t> readOnEmpty = emptyRead.read(buffer);
    ASSERT_EQ(readOnEmpty.status(), OperationStatus::Failed);
    EXPECT_EQ(readOnEmpty.error().code, FileError::IOError);

    FileOperation<uint64_t> writeOnEmpty = emptyWrite.write(makeBytes(4));
    ASSERT_EQ(writeOnEmpty.status(), OperationStatus::Failed);
    EXPECT_EQ(writeOnEmpty.error().code, FileError::IOError);

    FileOperation<ChangeStamp> finishOnEmpty = emptyWrite.finish();
    ASSERT_EQ(finishOnEmpty.status(), OperationStatus::Failed);
    EXPECT_EQ(finishOnEmpty.error().code, FileError::IOError);

    FileOperation<Done> abortOnEmpty = emptyWrite.abort();
    ASSERT_EQ(abortOnEmpty.status(), OperationStatus::Failed);
    EXPECT_EQ(abortOnEmpty.error().code, FileError::IOError);

    FileOperation<uint64_t> write = fileSystem.writeFile("memory://empty-buffer.bin", makeBytes(8));
    ASSERT_TRUE(write.wait(WAIT_TIMEOUT));
    ASSERT_EQ(write.status(), OperationStatus::Complete);

    FileOperation<ReadStream> opened = fileSystem.openRead("memory://empty-buffer.bin");
    ASSERT_TRUE(opened.wait(WAIT_TIMEOUT));
    ASSERT_EQ(opened.status(), OperationStatus::Complete) << opened.error().message;

    ReadStream stream = opened.value();
    FileOperation<uint64_t> readEmptyBuffer = stream.read(std::span<uint8_t>{});
    ASSERT_EQ(readEmptyBuffer.status(), OperationStatus::Failed);
    EXPECT_EQ(readEmptyBuffer.error().code, FileError::IOError);
}

TEST_F(FileSystemServiceTest, StreamCallsAfterStopAreCancelled) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();

    FileOperation<uint64_t> write = fileSystem.writeFile("memory://after-stop.bin", makeBytes(8));
    ASSERT_TRUE(write.wait(WAIT_TIMEOUT));
    ASSERT_EQ(write.status(), OperationStatus::Complete);

    FileOperation<ReadStream> opened = fileSystem.openRead("memory://after-stop.bin");
    ASSERT_TRUE(opened.wait(WAIT_TIMEOUT));
    ASSERT_EQ(opened.status(), OperationStatus::Complete) << opened.error().message;

    ReadStream stream = opened.value();
    fileSystem.stop();

    std::vector<uint8_t> buffer(8);
    FileOperation<uint64_t> read = stream.read(buffer);
    ASSERT_EQ(read.status(), OperationStatus::Cancelled);
    EXPECT_EQ(read.error().code, FileError::None);
}

TEST_F(FileSystemServiceTest, StopAbortsOpenWriteStreams) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();
    const std::string path = "memory://stopped.bin";

    FileOperation<WriteStream> opened = fileSystem.openWrite(path);
    ASSERT_TRUE(opened.wait(WAIT_TIMEOUT));
    ASSERT_EQ(opened.status(), OperationStatus::Complete) << opened.error().message;

    WriteStream stream = opened.value();
    FileOperation<uint64_t> written = stream.write(makeBytes(4));
    ASSERT_TRUE(written.wait(WAIT_TIMEOUT));
    ASSERT_EQ(written.status(), OperationStatus::Complete) << written.error().message;

    fileSystem.stop();
    fileSystem.start();

    FileOperation<Metadata> metadata = fileSystem.getMetadata(path);
    ASSERT_TRUE(metadata.wait(WAIT_TIMEOUT));
    ASSERT_EQ(metadata.status(), OperationStatus::Failed);
    EXPECT_EQ(metadata.error().code, FileError::FileNotFound);

    FileOperation<uint64_t> rewrite = fileSystem.writeFile(path, makeBytes(2));
    ASSERT_TRUE(rewrite.wait(WAIT_TIMEOUT));
    EXPECT_EQ(rewrite.status(), OperationStatus::Complete);

    FileOperation<ChangeStamp> finished = stream.finish();
    ASSERT_EQ(finished.status(), OperationStatus::Failed);
    EXPECT_EQ(finished.error().code, FileError::IOError);
}

TEST_F(FileSystemServiceTest, CancelledOpenWriteReleasesItsKey) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();
    const std::string path = "memory://keyed.bin";

    // Only EXPECT between pause and resume so a failure can never leave the workers stopped.
    environment->pauseWorkers();

    FileOperation<WriteStream> opening = fileSystem.openWrite(path);
    EXPECT_EQ(opening.status(), OperationStatus::Pending);

    FileOperation<uint64_t> blocked = fileSystem.writeFile(path, makeBytes(4));
    EXPECT_EQ(blocked.status(), OperationStatus::Failed);

    if (blocked.status() == OperationStatus::Failed) {
        EXPECT_EQ(blocked.error().code, FileError::Conflict);
    }

    opening.cancel();
    EXPECT_EQ(opening.status(), OperationStatus::Cancelled);

    FileOperation<uint64_t> allowed = fileSystem.writeFile(path, makeBytes(4));
    EXPECT_NE(allowed.status(), OperationStatus::Failed);

    environment->resumeWorkers();

    ASSERT_TRUE(allowed.wait(WAIT_TIMEOUT));
    EXPECT_EQ(allowed.status(), OperationStatus::Complete);
}

TEST(FileSystemServiceDeathTest, CancellingDroppedQueuedWriteStreamCallsReturns) {
    // Isolate the timeout so a regression fails instead of hanging the whole test executable.
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    ASSERT_EXIT(
        ([]() {
            std::thread([]() {
                std::this_thread::sleep_for(WAIT_TIMEOUT);
                std::_Exit(2);
            }).detach();

            auto exercise = [](auto beginCall) {
                // One worker ensures the opening contract has released its stream copy before the gate runs.
                FileSystemTestEnvironment environment(FileSystemService::Config{1}, 1);
                FileSystemService& fileSystem = environment.fileSystem();
                auto backend = makeRef<GatedBackend>();
                ASSERT_EQ(fileSystem.registerHandler("gated", makeRef<GatedHandler>(backend)).error.code,
                          FileError::None);

                WriteStream stream = fileSystem.openWrite("memory://cancelled-stream.bin").wait().value();
                auto blocker = fileSystem.readFile("gated://held");
                ASSERT_TRUE(backend->waitForPending(1, WAIT_TIMEOUT));
                auto queued = beginCall(stream);
                ASSERT_EQ(queued.status(), OperationStatus::Pending);
                stream = WriteStream{};

                queued.cancel();
                EXPECT_EQ(queued.status(), OperationStatus::Cancelled);
                auto replacement = fileSystem.writeFile("memory://cancelled-stream.bin", makeBytes(3));
                EXPECT_NE(replacement.status(), OperationStatus::Failed);
                backend->takeOldest().done->complete(makeBytes(1));
                ASSERT_TRUE(replacement.wait(WAIT_TIMEOUT));
                EXPECT_EQ(replacement.status(), OperationStatus::Complete);
            };

            exercise([](const WriteStream& stream) { return stream.write(makeBytes(4)); });
            exercise([](const WriteStream& stream) { return stream.finish(); });
            exercise([](const WriteStream& stream) { return stream.abort(); });
            std::_Exit(::testing::Test::HasFailure() ? 1 : 0);
        }()),
        ::testing::ExitedWithCode(0), "");
}

TEST_F(FileSystemServiceTest, CancelledQueuedWriteStreamCallsLeaveLiveStreamUsable) {
    auto environment = makeEnvironment(1);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<GatedBackend> backend = registerGated(fileSystem);

    auto exercise = [&](auto beginCall) {
        WriteStream stream = fileSystem.openWrite("memory://live-stream.bin").wait().value();
        auto blocker = fileSystem.readFile("gated://held");
        ASSERT_TRUE(backend->waitForPending(1, WAIT_TIMEOUT));
        auto queued = beginCall(stream);
        ASSERT_EQ(queued.status(), OperationStatus::Pending);
        queued.cancel();
        EXPECT_EQ(queued.status(), OperationStatus::Cancelled);
        backend->takeOldest().done->complete(makeBytes(1));

        auto written = stream.write(makeBytes(3));
        ASSERT_NO_FATAL_FAILURE(expectDone(written));
        auto finished = stream.finish();
        ASSERT_NO_FATAL_FAILURE(expectDone(finished));
        auto content = fileSystem.readFile("memory://live-stream.bin");
        ASSERT_NO_FATAL_FAILURE(expectDone(content));
        EXPECT_EQ(content.value(), makeBytes(3));
    };

    exercise([](const WriteStream& stream) { return stream.write(makeBytes(4)); });
    exercise([](const WriteStream& stream) { return stream.finish(); });
    exercise([](const WriteStream& stream) { return stream.abort(); });
}

TEST_F(FileSystemServiceTest, WriteBatchAcrossBackends) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<GatedBackend> gated = registerGated(fileSystem);
    ScopedTempFolder folder;

    const std::string memoryPath = "memory://batch-memory.bin";
    const std::string localPath = folder.utf8() + "/batch-local.bin";

    std::vector<BatchItem> items;
    items.push_back(BatchItem{memoryPath, makeBytes(5)});
    items.push_back(BatchItem{localPath, makeBytes(7)});

    FileOperation<BatchResult> batch = fileSystem.writeBatch(std::move(items));
    ASSERT_TRUE(batch.wait(WAIT_TIMEOUT));
    ASSERT_EQ(batch.status(), OperationStatus::Complete) << batch.error().message;

    BatchResult result = batch.value();
    ASSERT_EQ(result.perFile.size(), 2u);
    EXPECT_EQ(result.perFile[0].code, FileError::None) << result.perFile[0].message;
    EXPECT_EQ(result.perFile[1].code, FileError::None) << result.perFile[1].message;

    FileOperation<std::vector<uint8_t>> memoryRead = fileSystem.readFile(memoryPath);
    ASSERT_TRUE(memoryRead.wait(WAIT_TIMEOUT));
    ASSERT_EQ(memoryRead.status(), OperationStatus::Complete) << memoryRead.error().message;
    EXPECT_EQ(memoryRead.value(), makeBytes(5));

    FileOperation<std::vector<uint8_t>> localRead = fileSystem.readFile(localPath);
    ASSERT_TRUE(localRead.wait(WAIT_TIMEOUT));
    ASSERT_EQ(localRead.status(), OperationStatus::Complete) << localRead.error().message;
    EXPECT_EQ(localRead.value(), makeBytes(7));

    const std::string refusedPath = "memory://batch-refused.bin";
    std::vector<BatchItem> refusedItems;
    refusedItems.push_back(BatchItem{refusedPath, makeBytes(3)});
    refusedItems.push_back(BatchItem{"gated://x", makeBytes(3)});

    FileOperation<BatchResult> refused = fileSystem.writeBatch(std::move(refusedItems));
    ASSERT_EQ(refused.status(), OperationStatus::Failed);
    EXPECT_EQ(refused.error().code, FileError::Unsupported);

    FileOperation<Metadata> refusedMetadata = fileSystem.getMetadata(refusedPath);
    ASSERT_TRUE(refusedMetadata.wait(WAIT_TIMEOUT));
    ASSERT_EQ(refusedMetadata.status(), OperationStatus::Failed);
    EXPECT_EQ(refusedMetadata.error().code, FileError::FileNotFound);
}

TEST_F(FileSystemServiceTest, WatchWithAnOutOfRangePinnedLaneFailsAtOnce) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();
    const uint32_t laneCount = static_cast<uint32_t>(environment->workService().getThreadCount());
    ASSERT_GT(laneCount, 0u);

    const std::string folderPath = "memory://pinned-watch";
    FileOperation<Done> created = fileSystem.createFolder(folderPath);
    ASSERT_NO_FATAL_FAILURE(expectDone(created));

    auto recorder = std::make_shared<WatchRecorder>();

    FileOperation<Watch> outOfRange =
        fileSystem.watchDirectory(folderPath, recordingCallback(recorder), ExecutionType::PinnedThread, laneCount);
    ASSERT_EQ(outOfRange.status(), OperationStatus::Failed);
    EXPECT_EQ(outOfRange.error().code, FileError::InvalidPath);

    auto ranOnThread = std::make_shared<std::atomic<int64_t>>(-1);
    auto laneCallback = [recorder, ranOnThread](const WatchEvent& event) {
        ranOnThread->store(static_cast<int64_t>(WorkService::getThreadId()));
        recorder->record(event);
    };

    const uint32_t lastLane = laneCount - 1;
    FileOperation<Watch> inRange =
        fileSystem.watchDirectory(folderPath, laneCallback, ExecutionType::PinnedThread, lastLane);
    ASSERT_NO_FATAL_FAILURE(expectDone(inRange));
    Watch watch = inRange.value();

    const std::string filePath = folderPath + "/x.txt";
    FileOperation<uint64_t> written = fileSystem.writeFile(filePath, makeBytes(4));
    ASSERT_NO_FATAL_FAILURE(expectDone(written));

    EXPECT_TRUE(waitForWatchEvent(*environment, *recorder, isEvent(WatchEventKind::Created, filePath), WAIT_TIMEOUT,
                                  false));
    EXPECT_EQ(ranOnThread->load(), static_cast<int64_t>(lastLane));
}

TEST_F(FileSystemServiceTest, WatchWithoutTheCapabilityFailsUnsupportedAtOnce) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<GatedBackend> backend = registerGated(fileSystem);

    FileOperation<Watch> operation = fileSystem.watchDirectory("gated://x", [](const WatchEvent&) {});

    ASSERT_EQ(operation.status(), OperationStatus::Failed);
    EXPECT_EQ(operation.error().code, FileError::Unsupported);
}

TEST_F(FileSystemServiceTest, BaseDefaultWatchFailsUnsupported) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<ClaimsWatchBackend> backend = registerClaimsWatch(fileSystem);

    FileOperation<Watch> operation = fileSystem.watchDirectory("claimswatch://x", [](const WatchEvent&) {});

    ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
    ASSERT_EQ(operation.status(), OperationStatus::Failed);
    EXPECT_EQ(operation.error().code, FileError::Unsupported);
    EXPECT_NE(operation.error().message.find("watch"), std::string::npos);
}

TEST_F(FileSystemServiceTest, BackendRescanIsDeliveredFirst) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();
    RefObject<SinkCaptureBackend> backend = registerSinkCapture(fileSystem);

    const std::string watchedPath = "sinkcapture://folder";
    auto recorder = std::make_shared<WatchRecorder>();

    FileOperation<Watch> operation =
        fileSystem.watchDirectory(watchedPath, recordingCallback(recorder), ExecutionType::MainThread);
    ASSERT_NO_FATAL_FAILURE(expectDone(operation));
    Watch watch = operation.value();

    WatchSink sink = backend->sink();
    ASSERT_TRUE(static_cast<bool>(sink));

    sink(WatchEvent{WatchEventKind::Created, "a", {}});
    sink(WatchEvent{WatchEventKind::Rescan, {}, {}});
    sink(WatchEvent{WatchEventKind::Created, "b", {}});

    bool delivered = waitUntil(
        [&]() {
            environment->pumpMainThread();
            return recorder->count() >= 2;
        },
        WAIT_TIMEOUT);
    ASSERT_TRUE(delivered);

    holdQuiet(*environment, true);

    const std::vector<WatchEvent> events = recorder->events();
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ(events[0].kind, WatchEventKind::Rescan);
    EXPECT_EQ(events[0].path, watchedPath);
    EXPECT_TRUE(events[0].oldPath.empty());
    EXPECT_EQ(events[1].kind, WatchEventKind::Created);
    EXPECT_EQ(events[1].path, watchedPath + "/b");

    watch.stop();
    EXPECT_EQ(backend->stopCount(), 1);

    sink(WatchEvent{WatchEventKind::Created, "c", {}});
    holdQuiet(*environment, true);
    EXPECT_EQ(recorder->count(), 2u);

    watch.stop();
    EXPECT_EQ(backend->stopCount(), 1);
}

TEST_F(FileSystemServiceTest, ServiceStopEndsWatchesAndStartDoesNotReviveThem) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();

    const std::string folderPath = "memory://service-stop-watch";
    FileOperation<Done> created = fileSystem.createFolder(folderPath);
    ASSERT_NO_FATAL_FAILURE(expectDone(created));

    auto recorder = std::make_shared<WatchRecorder>();
    FileOperation<Watch> operation = fileSystem.watchDirectory(folderPath, recordingCallback(recorder));
    ASSERT_NO_FATAL_FAILURE(expectDone(operation));
    Watch watch = operation.value();

    const std::string firstPath = folderPath + "/a.txt";
    FileOperation<uint64_t> first = fileSystem.writeFile(firstPath, makeBytes(4));
    ASSERT_NO_FATAL_FAILURE(expectDone(first));
    ASSERT_TRUE(
        waitForWatchEvent(*environment, *recorder, isEvent(WatchEventKind::Created, firstPath), WAIT_TIMEOUT, false));

    fileSystem.stop();
    fileSystem.start();

    const std::string secondPath = folderPath + "/b.txt";
    FileOperation<uint64_t> second = fileSystem.writeFile(secondPath, makeBytes(4));
    ASSERT_NO_FATAL_FAILURE(expectDone(second));

    holdQuiet(*environment, false);
    EXPECT_EQ(recorder->count(), 1u);

    auto freshRecorder = std::make_shared<WatchRecorder>();
    FileOperation<Watch> fresh = fileSystem.watchDirectory(folderPath, recordingCallback(freshRecorder));
    ASSERT_NO_FATAL_FAILURE(expectDone(fresh));
    Watch freshWatch = fresh.value();

    const std::string thirdPath = folderPath + "/c.txt";
    FileOperation<uint64_t> third = fileSystem.writeFile(thirdPath, makeBytes(4));
    ASSERT_NO_FATAL_FAILURE(expectDone(third));
    EXPECT_TRUE(waitForWatchEvent(*environment, *freshRecorder, isEvent(WatchEventKind::Created, thirdPath),
                                  WAIT_TIMEOUT, false));
}

TEST_F(FileSystemServiceTest, StopInsideTheCallbackEndsDelivery) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();

    const std::string folderPath = "memory://stop-in-callback";
    FileOperation<Done> created = fileSystem.createFolder(folderPath);
    ASSERT_NO_FATAL_FAILURE(expectDone(created));

    auto recorder = std::make_shared<WatchRecorder>();
    auto holder = std::make_shared<Watch>();

    FileOperation<Watch> operation = fileSystem.watchDirectory(folderPath, [recorder, holder](const WatchEvent& event) {
        recorder->record(event);
        holder->stop();
    });
    ASSERT_NO_FATAL_FAILURE(expectDone(operation));
    *holder = operation.value();

    const std::string firstPath = folderPath + "/1.txt";
    FileOperation<uint64_t> first = fileSystem.writeFile(firstPath, makeBytes(4));
    ASSERT_NO_FATAL_FAILURE(expectDone(first));
    ASSERT_TRUE(
        waitForWatchEvent(*environment, *recorder, isEvent(WatchEventKind::Created, firstPath), WAIT_TIMEOUT, false));

    FileOperation<uint64_t> second = fileSystem.writeFile(folderPath + "/2.txt", makeBytes(4));
    ASSERT_NO_FATAL_FAILURE(expectDone(second));

    FileOperation<uint64_t> third = fileSystem.writeFile(folderPath + "/3.txt", makeBytes(4));
    ASSERT_NO_FATAL_FAILURE(expectDone(third));

    holdQuiet(*environment, false);
    EXPECT_EQ(recorder->count(), 1u);
}

TEST_F(FileSystemServiceTest, ThrowingWatchCallbackKeepsTheWatch) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();

    const std::string folderPath = "memory://throwing-watch";
    FileOperation<Done> created = fileSystem.createFolder(folderPath);
    ASSERT_NO_FATAL_FAILURE(expectDone(created));

    auto recorder = std::make_shared<WatchRecorder>();
    auto calls = std::make_shared<std::atomic<int>>(0);

    FileOperation<Watch> operation = fileSystem.watchDirectory(folderPath, [recorder, calls](const WatchEvent& event) {
        if (calls->fetch_add(1) == 0) {
            throw std::runtime_error("watch callback failure");
        }

        recorder->record(event);
    });
    ASSERT_NO_FATAL_FAILURE(expectDone(operation));
    Watch watch = operation.value();

    FileOperation<uint64_t> first = fileSystem.writeFile(folderPath + "/a.txt", makeBytes(4));
    ASSERT_NO_FATAL_FAILURE(expectDone(first));

    bool firstCalled = waitUntil(
        [&]() {
            return calls->load() >= 1;
        },
        WAIT_TIMEOUT);
    ASSERT_TRUE(firstCalled);

    const std::string secondPath = folderPath + "/b.txt";
    FileOperation<uint64_t> second = fileSystem.writeFile(secondPath, makeBytes(4));
    ASSERT_NO_FATAL_FAILURE(expectDone(second));

    EXPECT_TRUE(
        waitForWatchEvent(*environment, *recorder, isEvent(WatchEventKind::Created, secondPath), WAIT_TIMEOUT, false));
}

TEST_F(FileSystemServiceTest, CancelledWatchOperationNeverWatches) {
    auto environment = makeEnvironment(4);
    FileSystemService& fileSystem = environment->fileSystem();

    const std::string folderPath = "memory://cancelled-watch";
    FileOperation<Done> created = fileSystem.createFolder(folderPath);
    ASSERT_NO_FATAL_FAILURE(expectDone(created));

    auto recorder = std::make_shared<WatchRecorder>();

    // Only EXPECT between pause and resume so a failure can never leave the workers stopped.
    environment->pauseWorkers();

    FileOperation<Watch> operation = fileSystem.watchDirectory(folderPath, recordingCallback(recorder));
    EXPECT_EQ(operation.status(), OperationStatus::Pending);
    operation.cancel();
    EXPECT_EQ(operation.status(), OperationStatus::Cancelled);

    environment->resumeWorkers();

    FileOperation<uint64_t> written = fileSystem.writeFile(folderPath + "/x.txt", makeBytes(4));
    ASSERT_NO_FATAL_FAILURE(expectDone(written));

    holdQuiet(*environment, false);
    EXPECT_EQ(recorder->count(), 0u);
}

constexpr size_t MAX_PAGE_SIZE = std::numeric_limits<size_t>::max();

std::shared_ptr<ListingIndex> makeListingIndex(size_t entryCount, size_t pageSize) {
    auto index = std::make_shared<ListingIndex>();
    index->pageSize = pageSize;

    for (size_t position = 0; position < entryCount; ++position) {
        DirectoryEntry entry;
        entry.name = std::format("entry-{}", position);
        index->entries.push_back(std::move(entry));
    }

    return index;
}

std::vector<size_t> walkPageSizes(const std::shared_ptr<ListingIndex>& index) {
    std::vector<size_t> pageSizes;
    ListPage page = makeListPage(PageToken(index, 0));

    while (page.token.valid()) {
        pageSizes.push_back(page.entries.size());
        page = makeListPage(page.next);
    }

    return pageSizes;
}

TEST(ListingPageTest, EmptyListingIsOneEmptyPage) {
    const std::vector<size_t> pageSizes = {0, 1, 256, MAX_PAGE_SIZE};

    for (size_t pageSize : pageSizes) {
        auto index = makeListingIndex(0, pageSize);
        PageToken first(index, 0);
        EXPECT_TRUE(first.valid()) << pageSize;
        EXPECT_EQ(first.pageCount(), 1u) << pageSize;
        EXPECT_FALSE(first.atPage(1).valid()) << pageSize;

        ListPage page = makeListPage(first);
        EXPECT_TRUE(page.entries.empty()) << pageSize;
        EXPECT_EQ(page.pageNumber, 0u) << pageSize;
        EXPECT_EQ(page.pageCount, 1u) << pageSize;
        EXPECT_TRUE(page.token.valid()) << pageSize;
        EXPECT_FALSE(page.next.valid()) << pageSize;
    }
}

TEST(ListingPageTest, ExactMultipleOfPageSizeFillsEveryPage) {
    auto index = makeListingIndex(6, 3);
    EXPECT_EQ(PageToken(index, 0).pageCount(), 2u);
    EXPECT_EQ(walkPageSizes(index), (std::vector<size_t>{3, 3}));

    ListPage last = makeListPage(PageToken(index, 1));
    ASSERT_EQ(last.entries.size(), 3u);
    EXPECT_EQ(last.entries.front().name, "entry-3");
    EXPECT_EQ(last.entries.back().name, "entry-5");
    EXPECT_EQ(last.pageNumber, 1u);
    EXPECT_EQ(last.pageCount, 2u);
    EXPECT_FALSE(last.next.valid());
}

TEST(ListingPageTest, PartialLastPageHoldsTheRemainder) {
    auto index = makeListingIndex(7, 3);
    EXPECT_EQ(PageToken(index, 0).pageCount(), 3u);
    EXPECT_EQ(walkPageSizes(index), (std::vector<size_t>{3, 3, 1}));

    ListPage last = makeListPage(PageToken(index, 2));
    ASSERT_EQ(last.entries.size(), 1u);
    EXPECT_EQ(last.entries.front().name, "entry-6");
    EXPECT_FALSE(last.next.valid());

    ListPage middle = makeListPage(PageToken(index, 1));
    EXPECT_EQ(middle.pageNumber, 1u);
    EXPECT_TRUE(middle.next.valid());
    EXPECT_EQ(middle.next.page(), 2u);

    EXPECT_EQ(walkPageSizes(makeListingIndex(1, 3)), (std::vector<size_t>{1}));
    EXPECT_EQ(walkPageSizes(makeListingIndex(4, 3)), (std::vector<size_t>{3, 1}));
}

TEST(ListingPageTest, MaximumPageSizeKeepsEverythingOnOnePage) {
    const std::vector<size_t> pageSizes = {MAX_PAGE_SIZE, MAX_PAGE_SIZE - 1};

    for (size_t pageSize : pageSizes) {
        for (size_t entryCount = 1; entryCount <= 3; ++entryCount) {
            auto index = makeListingIndex(entryCount, pageSize);
            PageToken first(index, 0);
            EXPECT_TRUE(first.valid()) << pageSize << " " << entryCount;
            EXPECT_EQ(first.pageCount(), 1u) << pageSize << " " << entryCount;

            ListPage page = makeListPage(first);
            EXPECT_EQ(page.entries.size(), entryCount) << pageSize;
            EXPECT_EQ(page.pageNumber, 0u) << pageSize << " " << entryCount;
            EXPECT_EQ(page.pageCount, 1u) << pageSize << " " << entryCount;
            EXPECT_FALSE(page.next.valid()) << pageSize << " " << entryCount;

            EXPECT_FALSE(first.atPage(1).valid()) << pageSize << " " << entryCount;
            EXPECT_FALSE(first.atPage(MAX_PAGE_SIZE).valid()) << pageSize << " " << entryCount;
        }
    }
}

TEST(ListingPageTest, JumpToAHugePageIndexIsInvalid) {
    auto index = makeListingIndex(10, 4);
    PageToken first(index, 0);
    ASSERT_EQ(first.pageCount(), 3u);

    ListPage last = makeListPage(first.atPage(2));
    ASSERT_EQ(last.entries.size(), 2u);
    EXPECT_EQ(last.entries.front().name, "entry-8");
    EXPECT_EQ(last.entries.back().name, "entry-9");
    EXPECT_FALSE(last.next.valid());

    const std::vector<size_t> missingPages = {3, MAX_PAGE_SIZE / 4 + 1, MAX_PAGE_SIZE / 2 + 1, MAX_PAGE_SIZE};

    for (size_t missingPage : missingPages) {
        PageToken missing = first.atPage(missingPage);
        EXPECT_FALSE(missing.valid()) << missingPage;

        ListPage page = makeListPage(missing);
        EXPECT_TRUE(page.entries.empty()) << missingPage;
        EXPECT_EQ(page.pageCount, 0u) << missingPage;
        EXPECT_FALSE(page.token.valid()) << missingPage;
        EXPECT_FALSE(page.next.valid()) << missingPage;
    }
}

TEST(ListingPageTest, JumpToTheLastOfManyPagesLandsOnTheLastEntry) {
    auto index = makeListingIndex(1000, 1);
    PageToken first(index, 0);
    ASSERT_EQ(first.pageCount(), 1000u);

    ListPage last = makeListPage(first.atPage(999));
    ASSERT_EQ(last.entries.size(), 1u);
    EXPECT_EQ(last.entries.front().name, "entry-999");
    EXPECT_EQ(last.pageNumber, 999u);
    EXPECT_FALSE(last.next.valid());
    EXPECT_FALSE(first.atPage(1000).valid());
}

}  // namespace
