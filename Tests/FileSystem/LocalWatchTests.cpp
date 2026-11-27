/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file LocalWatchTests.cpp
 * @brief Folder watching on the local filesystem through FileSystemService, with changes made from outside
 */

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "FileSystem/FileSystemService.h"
#include "FileSystem/IBackend.h"
#include "FileSystem/Watch.h"
#include "FileSystemTestHelpers.h"
#include "ThreadCpuHelpers.h"

using namespace EntropyEngine::Core;
using namespace EntropyEngine::Core::Concurrency;
using namespace EntropyEngine::Core::FileSystem;
using namespace EntropyEngine::Core::Testing;

namespace {

constexpr auto WATCH_WAIT_TIMEOUT = std::chrono::seconds(10);
constexpr auto QUIET_PERIOD = std::chrono::milliseconds(300);

template <typename Predicate>
bool waitUntil(Predicate predicate, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;

    while (!predicate()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    return true;
}

#if defined(_WIN32) || defined(__linux__)
// Other threads join and leave the process on their own (profiler, pool), so the tests follow thread ids, not counts.
bool containsThread(const std::vector<uint64_t>& threadIds, uint64_t threadId) {
    return std::find(threadIds.begin(), threadIds.end(), threadId) != threadIds.end();
}

std::vector<uint64_t> threadsStartedSince(const std::vector<uint64_t>& before) {
    std::vector<uint64_t> started;

    for (uint64_t threadId : TestSupport::processThreadIds()) {
        if (!containsThread(before, threadId)) {
            started.push_back(threadId);
        }
    }

    return started;
}

bool anyThreadGone(const std::vector<uint64_t>& threadIds) {
    const std::vector<uint64_t> alive = TestSupport::processThreadIds();

    for (uint64_t threadId : threadIds) {
        if (!containsThread(alive, threadId)) {
            return true;
        }
    }

    return false;
}
#endif

class LocalWatchTest : public ::testing::Test {
protected:
    void SetUp() override {
        _environment = std::make_unique<FileSystemTestEnvironment>();

        BackendRequest request = fileSystem().requestBackend(_folder.utf8());
        ASSERT_TRUE(static_cast<bool>(request.backend)) << request.error.message;

        if (!request.backend->capabilities().watch) {
            GTEST_SKIP() << "the local backend has no folder watching on this platform";
        }
    }

    FileSystemService& fileSystem() const {
        return _environment->fileSystem();
    }

    std::string pathOf(const std::string& relative) const {
        return _folder.utf8() + "/" + relative;
    }

    void writeExternal(const std::string& path, const std::string& text, bool append) {
        std::ios_base::openmode mode = std::ios::binary | std::ios::trunc;

        if (append) {
            mode = std::ios::binary | std::ios::app;
        }

        std::ofstream stream(pathFromUtf8(path), mode);
        ASSERT_TRUE(stream.is_open()) << path;
        stream << text;
        stream.flush();
    }

    void makeFolderExternal(const std::string& path) {
        std::error_code errorCode;
        std::filesystem::create_directories(pathFromUtf8(path), errorCode);
        ASSERT_FALSE(errorCode) << errorCode.message();
    }

    void startWatch(const std::string& path, std::shared_ptr<WatchRecorder> recorder, Watch& watch) {
        FileOperation<Watch> operation = fileSystem().watchDirectory(path, recordingCallback(std::move(recorder)));
        ASSERT_TRUE(operation.wait(WATCH_WAIT_TIMEOUT));
        ASSERT_EQ(operation.status(), OperationStatus::Complete) << operation.error().message;
        watch = operation.value();
    }

    /// Waits for a recorded event at or after index mark that matches.
    bool waitForEventSince(const WatchRecorder& recorder, size_t mark,
                           const std::function<bool(const WatchEvent&)>& matches) {
        const auto deadline = std::chrono::steady_clock::now() + WATCH_WAIT_TIMEOUT;

        while (true) {
            const std::vector<WatchEvent> recorded = recorder.events();

            for (size_t index = mark; index < recorded.size(); ++index) {
                if (matches(recorded[index])) {
                    return true;
                }
            }

            if (std::chrono::steady_clock::now() >= deadline) {
                return false;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }

    static bool namesPath(const WatchRecorder& recorder, const std::string& path) {
        for (const WatchEvent& event : recorder.events()) {
            if (event.path == path || event.oldPath == path) {
                return true;
            }
        }

        return false;
    }

    ScopedTempFolder _folder;
    std::unique_ptr<FileSystemTestEnvironment> _environment;
};

TEST_F(LocalWatchTest, SeesCreateModifyRenameAndDelete) {
    auto recorder = std::make_shared<WatchRecorder>();
    Watch watch;
    ASSERT_NO_FATAL_FAILURE(startWatch(_folder.utf8(), recorder, watch));

    const std::string firstPath = pathOf("x.txt");
    const std::string secondPath = pathOf("y.txt");

    size_t mark = recorder->count();
    ASSERT_NO_FATAL_FAILURE(writeExternal(firstPath, "one", false));
    EXPECT_TRUE(waitForEventSince(*recorder, mark, isEvent(WatchEventKind::Created, firstPath)));

    // Trailing events of the create land before the mark, so only a real modification can satisfy the next wait.
    std::this_thread::sleep_for(QUIET_PERIOD);
    mark = recorder->count();
    ASSERT_NO_FATAL_FAILURE(writeExternal(firstPath, "two", true));
    EXPECT_TRUE(waitForEventSince(*recorder, mark, isEvent(WatchEventKind::Modified, firstPath)));

    std::this_thread::sleep_for(QUIET_PERIOD);
    mark = recorder->count();
    std::error_code errorCode;
    std::filesystem::rename(pathFromUtf8(firstPath), pathFromUtf8(secondPath), errorCode);
    ASSERT_FALSE(errorCode) << errorCode.message();

    auto isRenameOrCreate = [&firstPath, &secondPath](const WatchEvent& event) {
        if (event.path != secondPath) {
            return false;
        }

        if (event.kind == WatchEventKind::Created) {
            return true;
        }

        return event.kind == WatchEventKind::Renamed && event.oldPath == firstPath;
    };
    EXPECT_TRUE(waitForEventSince(*recorder, mark, isRenameOrCreate));

    std::this_thread::sleep_for(QUIET_PERIOD);
    mark = recorder->count();
    std::filesystem::remove(pathFromUtf8(secondPath), errorCode);
    ASSERT_FALSE(errorCode) << errorCode.message();
    EXPECT_TRUE(waitForEventSince(*recorder, mark, isEvent(WatchEventKind::Deleted, secondPath)));
}

TEST_F(LocalWatchTest, SeesChangesInASubfolder) {
    ASSERT_NO_FATAL_FAILURE(makeFolderExternal(pathOf("sub")));

    auto recorder = std::make_shared<WatchRecorder>();
    Watch watch;
    ASSERT_NO_FATAL_FAILURE(startWatch(_folder.utf8(), recorder, watch));

    const std::string innerPath = _folder.utf8() + "/sub/inner.txt";
    ASSERT_NO_FATAL_FAILURE(writeExternal(innerPath, "inner", false));
    EXPECT_TRUE(waitForEventSince(*recorder, 0, isEvent(WatchEventKind::Created, innerPath)));
}

TEST_F(LocalWatchTest, StopEndsDelivery) {
    auto recorder = std::make_shared<WatchRecorder>();
    Watch watch;
    ASSERT_NO_FATAL_FAILURE(startWatch(_folder.utf8(), recorder, watch));

    const std::string seenPath = pathOf("a.txt");
    ASSERT_NO_FATAL_FAILURE(writeExternal(seenPath, "a", false));
    ASSERT_TRUE(waitForEventSince(*recorder, 0, isEvent(WatchEventKind::Created, seenPath)));

    watch.stop();

    const std::string unseenPath = pathOf("b.txt");
    ASSERT_NO_FATAL_FAILURE(writeExternal(unseenPath, "b", false));

    std::this_thread::sleep_for(QUIET_PERIOD);
    EXPECT_FALSE(namesPath(*recorder, unseenPath));
}

TEST_F(LocalWatchTest, WatchStopReleasesTheWatcherThread) {
#if defined(_WIN32) || defined(__linux__)
    const std::vector<uint64_t> baseline = TestSupport::processThreadIds();

    auto recorder = std::make_shared<WatchRecorder>();
    Watch watch;
    ASSERT_NO_FATAL_FAILURE(startWatch(_folder.utf8(), recorder, watch));

    std::vector<uint64_t> started = threadsStartedSince(baseline);
    ASSERT_FALSE(started.empty());

    watch.stop();

    bool released = waitUntil(
        [&]() {
            return anyThreadGone(started);
        },
        WATCH_WAIT_TIMEOUT);
    EXPECT_TRUE(released);
#else
    GTEST_SKIP() << "no process thread count on this platform";
#endif
}

TEST_F(LocalWatchTest, ServiceStopReleasesTheWatcherThread) {
#if defined(_WIN32) || defined(__linux__)
    const std::vector<uint64_t> baseline = TestSupport::processThreadIds();

    auto recorder = std::make_shared<WatchRecorder>();
    Watch watch;
    ASSERT_NO_FATAL_FAILURE(startWatch(_folder.utf8(), recorder, watch));

    std::vector<uint64_t> started = threadsStartedSince(baseline);
    ASSERT_FALSE(started.empty());

    fileSystem().stop();
    fileSystem().start();

    bool released = waitUntil(
        [&]() {
            return anyThreadGone(started);
        },
        WATCH_WAIT_TIMEOUT);
    EXPECT_TRUE(released);
#else
    GTEST_SKIP() << "no process thread count on this platform";
#endif
}

TEST_F(LocalWatchTest, WatchesOfOneBackendShareOneWatcherThread) {
#if defined(_WIN32) || defined(__linux__)
    ASSERT_NO_FATAL_FAILURE(makeFolderExternal(pathOf("a")));
    ASSERT_NO_FATAL_FAILURE(makeFolderExternal(pathOf("b")));

    const std::vector<uint64_t> baseline = TestSupport::processThreadIds();

    auto recorder = std::make_shared<WatchRecorder>();
    Watch watchA;
    Watch watchB;
    ASSERT_NO_FATAL_FAILURE(startWatch(pathOf("a"), recorder, watchA));
    ASSERT_FALSE(threadsStartedSince(baseline).empty());

    // A second watcher thread would exist by the time the second watch completes.
    const std::vector<uint64_t> afterFirst = TestSupport::processThreadIds();
    ASSERT_NO_FATAL_FAILURE(startWatch(pathOf("b"), recorder, watchB));
    EXPECT_TRUE(threadsStartedSince(afterFirst).empty());
#else
    GTEST_SKIP() << "no process thread count on this platform";
#endif
}

}  // namespace
