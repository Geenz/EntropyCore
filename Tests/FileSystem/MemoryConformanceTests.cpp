/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file MemoryConformanceTests.cpp
 * @brief Runs the backend conformance suite against the memory backend
 */

#include <chrono>
#include <format>
#include <future>
#include <memory>
#include <stdexcept>
#include <thread>

#include "FileSystem/MemoryBackend.h"
#include "FileSystemConformance.h"

namespace EntropyEngine::Core::Testing {

namespace {

constexpr auto MEMORY_WAIT_TIMEOUT = std::chrono::seconds(10);

template <typename T>
void requireComplete(const FileSystem::FileOperation<T>& operation, const std::string& entryPath) {
    if (!operation.wait(MEMORY_WAIT_TIMEOUT)) {
        throw std::runtime_error(std::format("Memory fixture: '{}' did not finish in time", entryPath));
    }

    if (operation.status() != Concurrency::OperationStatus::Complete) {
        throw std::runtime_error(std::format("Memory fixture: '{}' failed: {}", entryPath, operation.error().message));
    }
}

}  // namespace

BackendFixture memoryFixture() {
    BackendFixture fixture;
    fixture.name = "Memory";
    fixture.create = [](FileSystem::FileSystemService& fileSystem, const std::vector<ConformanceSeedEntry>& seed) {
        const std::string base = "memory://conformance";
        requireComplete(fileSystem.createFolder(base), base);

        for (const auto& entry : seed) {
            const std::string fullPath = base + "/" + entry.path;

            if (entry.type == FileSystem::FileType::Directory) {
                requireComplete(fileSystem.createFolder(fullPath), entry.path);
                continue;
            }

            FileSystem::WriteOptions options;
            options.createParents = true;
            requireComplete(fileSystem.writeFile(fullPath, entry.data, options), entry.path);
        }

        return base;
    };
    fixture.exactWatchEvents = true;
    return fixture;
}

INSTANTIATE_TEST_SUITE_P(Memory, BackendConformance, ::testing::Values(memoryFixture()), BackendFixtureName{});

TEST(MemoryBackendTest, StopSkipsQueuedWatchEvents) {
    auto backend = makeRef<FileSystem::MemoryBackend>();
    auto opened = std::make_shared<
        Concurrency::OperationState<std::shared_ptr<FileSystem::IWatch>, FileSystem::FileErrorInfo>>(
        Concurrency::OperationHooks{});
    std::promise<void> entered;
    std::promise<void> resume;
    auto firstEntered = entered.get_future();
    auto released = resume.get_future().share();
    int sinkCalls = 0;
    bool callbackReleased = false;

    backend->watch("", [&](FileSystem::WatchEvent) {
        if (++sinkCalls == 1) {
            entered.set_value();
            callbackReleased = released.wait_for(MEMORY_WAIT_TIMEOUT) == std::future_status::ready;
        }
    }, opened);
    ASSERT_EQ(opened->status(), Concurrency::OperationStatus::Complete);
    ASSERT_NE(opened->value(), nullptr);

    auto written = std::make_shared<Concurrency::OperationState<uint64_t, FileSystem::FileErrorInfo>>(
        Concurrency::OperationHooks{});
    std::jthread producer([&] {
        // Creating the parent and its file queues two events in the same notification batch.
        backend->writeFile("folder/file", {1}, FileSystem::WriteOptions{true}, written);
    });
    const bool callbackEntered = firstEntered.wait_for(MEMORY_WAIT_TIMEOUT) == std::future_status::ready;
    opened->value()->stop();  // Stop outside the sink while its first call is still running.
    resume.set_value();
    producer.join();

    ASSERT_TRUE(callbackEntered);
    ASSERT_TRUE(callbackReleased);
    EXPECT_EQ(written->status(), Concurrency::OperationStatus::Complete);
    EXPECT_EQ(sinkCalls, 1);
}

}  // namespace EntropyEngine::Core::Testing
