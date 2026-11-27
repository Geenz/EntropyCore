/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file FileSystemTestHelpers.h
 * @brief Registry, WorkService and FileSystemService environment for FileSystem tests
 */

#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include "Concurrency/WorkService.h"
#include "Core/EntropyServiceRegistry.h"
#include "Core/RefObject.h"
#include "FileSystem/FileSystemService.h"

namespace EntropyEngine::Core::Testing {

/// One WorkService at a time per process (TestWorkServiceSingleton.h): never hold two environments at once.
class FileSystemTestEnvironment {
public:
    explicit FileSystemTestEnvironment(FileSystem::FileSystemService::Config config = {}, uint32_t workerThreads = 2) {
        Concurrency::WorkService::Config workConfig;
        workConfig.threadCount = workerThreads;
        _workService = makeRef<Concurrency::WorkService>(workConfig);
        _fileSystem = makeRef<FileSystem::FileSystemService>(config);
        _fileSystem->setRegistry(&_registry);
        _registry.registerService<Concurrency::WorkService>(_workService);
        _registry.registerService<FileSystem::FileSystemService>(_fileSystem);
        _registry.loadAll();
        _registry.startAll();
    }

    ~FileSystemTestEnvironment() {
        _registry.stopAll();
        _registry.unloadAll();
    }

    FileSystemTestEnvironment(const FileSystemTestEnvironment&) = delete;
    FileSystemTestEnvironment& operator=(const FileSystemTestEnvironment&) = delete;

    FileSystem::FileSystemService& fileSystem() const noexcept {
        return *_fileSystem;
    }

    Concurrency::WorkService& workService() const noexcept {
        return *_workService;
    }

    /// Stops the worker threads; call only while no FileSystem contract executes (WorkService.cpp:358-363).
    void pauseWorkers() {
        _workService->stop();
    }

    void resumeWorkers() {
        _workService->start();
    }

    size_t pumpMainThread() {
        return _workService->executeMainThreadWork().contractsExecuted;
    }

private:
    EntropyServiceRegistry _registry;
    RefObject<Concurrency::WorkService> _workService;
    RefObject<FileSystem::FileSystemService> _fileSystem;
};

/// The filesystem path for UTF-8 text.
inline std::filesystem::path pathFromUtf8(std::string_view text) {
    std::u8string wide(text.begin(), text.end());
    return std::filesystem::path(wide);
}

/// RAII folder removed with its contents on destruction.
class ScopedTempFolder {
public:
    ScopedTempFolder() : ScopedTempFolder(std::filesystem::temp_directory_path()) {}

    /// A uniquely named folder under base.
    explicit ScopedTempFolder(const std::filesystem::path& base) {
        const auto ticks = std::chrono::high_resolution_clock::now().time_since_epoch().count();
        std::random_device randomDevice;
        std::mt19937_64 generator(randomDevice());
        const uint64_t randomValue = generator();

        _path = base / std::format("EntropyFileSystem_Test_{:x}_{:x}", ticks, randomValue);

        std::error_code errorCode;
        std::filesystem::create_directories(_path, errorCode);
    }

    ~ScopedTempFolder() {
        std::error_code errorCode;
        std::filesystem::recursive_directory_iterator iterator(_path, errorCode);
        const std::filesystem::recursive_directory_iterator end;

        while (!errorCode && iterator != end) {
            std::filesystem::permissions(iterator->path(), std::filesystem::perms::owner_write,
                                         std::filesystem::perm_options::add, errorCode);
            errorCode.clear();
            iterator.increment(errorCode);
        }

        errorCode.clear();
        std::filesystem::remove_all(_path, errorCode);
    }

    ScopedTempFolder(const ScopedTempFolder&) = delete;
    ScopedTempFolder& operator=(const ScopedTempFolder&) = delete;

    const std::filesystem::path& path() const noexcept {
        return _path;
    }

    /// The folder's own name, for paths relative to its base.
    std::string name() const {
        return utf8Of(_path.filename());
    }

    /// path() in UTF-8 with '/' separators, the form FileSystemService paths take.
    std::string utf8() const {
        return utf8Of(_path);
    }

private:
    static std::string utf8Of(const std::filesystem::path& source) {
        const std::u8string text = source.generic_u8string();
        return std::string(text.begin(), text.end());
    }

    std::filesystem::path _path;
};

/// Thread-safe log of watch events; record() holds each call for 1 ms so overlapping callbacks show up.
class WatchRecorder {
public:
    void record(const FileSystem::WatchEvent& event) {
        const size_t running = _active.fetch_add(1) + 1;
        size_t seenMax = _maxConcurrent.load();

        while (running > seenMax) {
            if (_maxConcurrent.compare_exchange_weak(seenMax, running)) {
                break;
            }
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(1));

        {
            std::lock_guard<std::mutex> lock(_mutex);
            _events.push_back(event);
            _threads.push_back(std::this_thread::get_id());
        }

        _active.fetch_sub(1);
    }

    std::vector<FileSystem::WatchEvent> events() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _events;
    }

    std::vector<std::thread::id> threads() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _threads;
    }

    size_t count() const {
        std::lock_guard<std::mutex> lock(_mutex);
        return _events.size();
    }

    size_t maxConcurrent() const {
        return _maxConcurrent.load();
    }

private:
    mutable std::mutex _mutex;
    std::vector<FileSystem::WatchEvent> _events;
    std::vector<std::thread::id> _threads;
    std::atomic<size_t> _active{0};
    std::atomic<size_t> _maxConcurrent{0};
};

inline FileSystem::WatchCallback recordingCallback(std::shared_ptr<WatchRecorder> recorder) {
    return [recorder](const FileSystem::WatchEvent& event) {
        recorder->record(event);
    };
}

/// Polls until a recorded event matches or timeout passes; pumpMainThread runs main-thread deliveries each pass.
inline bool waitForWatchEvent(FileSystemTestEnvironment& environment, const WatchRecorder& recorder,
                              const std::function<bool(const FileSystem::WatchEvent&)>& matches,
                              std::chrono::milliseconds timeout, bool pumpMainThread) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;

    while (true) {
        if (pumpMainThread) {
            environment.pumpMainThread();
        }

        const std::vector<FileSystem::WatchEvent> recorded = recorder.events();

        if (std::any_of(recorded.begin(), recorded.end(), matches)) {
            return true;
        }

        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

inline std::function<bool(const FileSystem::WatchEvent&)> isEvent(FileSystem::WatchEventKind kind, std::string path,
                                                                  std::optional<std::string> oldPath = std::nullopt) {
    return [kind, path = std::move(path), oldPath = std::move(oldPath)](const FileSystem::WatchEvent& event) {
        if (event.kind != kind || event.path != path) {
            return false;
        }

        if (oldPath.has_value() && event.oldPath != *oldPath) {
            return false;
        }

        return true;
    };
}

}  // namespace EntropyEngine::Core::Testing
