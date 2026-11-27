/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file FileSystemConformance.h
 * @brief Backend conformance suite run through FileSystemService against any backend fixture
 */

#pragma once

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <ostream>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "FileSystemTestHelpers.h"

namespace EntropyEngine::Core::Testing {

struct ConformanceSeedEntry {
    std::string path;
    FileSystem::FileType type = FileSystem::FileType::File;
    std::vector<uint8_t> data;
};

inline std::vector<uint8_t> bytesOf(std::string_view text) {
    return std::vector<uint8_t>(text.begin(), text.end());
}

/// UTF-8 bytes C3 BC 6E C3 AF 63 C3 B8 64 C3 A9 2D E6 96 87 E4 BB B6 2E 74 78 74.
inline std::string unicodeSeedName() {
    return std::string("\xC3\xBC" "n" "\xC3\xAF" "c" "\xC3\xB8" "d" "\xC3\xA9" "-" "\xE6\x96\x87\xE4\xBB\xB6" ".txt");
}

/// UTF-8 bytes C3 B1 2D E6 96 B0 2E 62 69 6E.
inline std::string unicodeWriteName() {
    return std::string("\xC3\xB1" "-" "\xE6\x96\xB0" ".bin");
}

inline ConformanceSeedEntry seedFolder(std::string path) {
    ConformanceSeedEntry entry;
    entry.path = std::move(path);
    entry.type = FileSystem::FileType::Directory;
    return entry;
}

inline ConformanceSeedEntry seedFile(std::string path, std::string_view content) {
    ConformanceSeedEntry entry;
    entry.path = std::move(path);
    entry.type = FileSystem::FileType::File;
    entry.data = bytesOf(content);
    return entry;
}

/// Folders come before their contents so a fixture can create entries in order.
inline std::vector<ConformanceSeedEntry> conformanceSeed() {
    std::vector<ConformanceSeedEntry> seed;

    seed.push_back(seedFile("hello.txt", "Hello, conformance!"));
    seed.push_back(seedFile("empty.bin", ""));
    seed.push_back(seedFolder("nested"));
    seed.push_back(seedFolder("nested/deeper"));
    seed.push_back(seedFile("nested/deeper/leaf.txt", "leaf"));
    seed.push_back(seedFolder("unicode"));
    seed.push_back(seedFile("unicode/" + unicodeSeedName(), "unicode"));
    seed.push_back(seedFolder("many"));

    for (int index = 0; index < 600; ++index) {
        seed.push_back(seedFile(std::format("many/entry-{:03}.txt", index), std::to_string(index)));
    }

    return seed;
}

struct BackendFixture {
    std::string name;
    /// Materializes the seed and returns the base path with no trailing '/'.
    std::function<std::string(FileSystem::FileSystemService&, const std::vector<ConformanceSeedEntry>&)> create;
    /// Optional: removes what create made; called after the environment is torn down.
    std::function<void(const std::string& base)> destroy;
    /// Set when every change reaches the watch sink once, in order, before the changing operation completes.
    bool exactWatchEvents = false;
};

inline void PrintTo(const BackendFixture& fixture, std::ostream* stream) {
    *stream << fixture.name;
}

struct BackendFixtureName {
    std::string operator()(const ::testing::TestParamInfo<BackendFixture>& info) const {
        return info.param.name;
    }
};

struct ExpectedEntry {
    std::string name;
    FileSystem::FileType type = FileSystem::FileType::File;
};

template <typename T>
void expectUnsupportedAtOnce(const FileSystem::FileOperation<T>& operation) {
    EXPECT_EQ(operation.status(), Concurrency::OperationStatus::Failed);
    EXPECT_EQ(operation.error().code, FileSystem::FileError::Unsupported);
}

class BackendConformance : public ::testing::TestWithParam<BackendFixture> {
protected:
    static constexpr auto WAIT_TIMEOUT = std::chrono::seconds(10);
    static constexpr auto QUIET_PERIOD = std::chrono::milliseconds(300);

    void SetUp() override {
        _environment = std::make_unique<FileSystemTestEnvironment>();

        try {
            _base = GetParam().create(fileSystem(), conformanceSeed());
        } catch (const std::exception& exception) {
            FAIL() << "Fixture create threw: " << exception.what();
        }

        FileSystem::BackendRequest request = fileSystem().requestBackend(_base);
        ASSERT_TRUE(static_cast<bool>(request.backend)) << request.error.message;
        _capabilities = request.backend->capabilities();

        auto sanity = fileSystem().getMetadata(pathOf("hello.txt"));
        ASSERT_TRUE(sanity.wait(WAIT_TIMEOUT));
        ASSERT_EQ(sanity.status(), Concurrency::OperationStatus::Complete) << sanity.error().message;
    }

    void TearDown() override {
        _environment.reset();

        if (GetParam().destroy && !_base.empty()) {
            GetParam().destroy(_base);
        }
    }

    FileSystem::FileSystemService& fileSystem() const {
        return _environment->fileSystem();
    }

    std::string pathOf(std::string_view relative) const {
        return _base + '/' + std::string(relative);
    }

    template <typename T>
    void expectComplete(const FileSystem::FileOperation<T>& operation) {
        ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
        EXPECT_EQ(operation.status(), Concurrency::OperationStatus::Complete) << operation.error().message;
    }

    template <typename T>
    void expectFailure(const FileSystem::FileOperation<T>& operation, FileSystem::FileError code) {
        ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
        EXPECT_EQ(operation.status(), Concurrency::OperationStatus::Failed);
        EXPECT_EQ(operation.error().code, code) << operation.error().message;
    }

    void expectContent(const std::string& path, std::string_view expected, FileSystem::ReadOptions options = {}) {
        auto operation = fileSystem().readFile(path, options);
        ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
        ASSERT_EQ(operation.status(), Concurrency::OperationStatus::Complete) << operation.error().message;
        EXPECT_EQ(operation.value(), bytesOf(expected)) << path;
    }

    static FileSystem::ReadOptions readRange(uint64_t offset, std::optional<size_t> length) {
        FileSystem::ReadOptions options;
        options.offset = offset;
        options.length = length;
        return options;
    }

    void listFolder(const std::string& path, FileSystem::ListOptions options, FileSystem::ListPage& page) {
        auto operation = fileSystem().list(path, options);
        ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
        ASSERT_EQ(operation.status(), Concurrency::OperationStatus::Complete) << operation.error().message;
        page = operation.value();
    }

    void expectEntries(const std::string& path, const std::vector<ExpectedEntry>& expected) {
        FileSystem::ListOptions options;
        options.sortByName = true;

        FileSystem::ListPage page;
        ASSERT_NO_FATAL_FAILURE(listFolder(path, options, page));
        ASSERT_EQ(page.entries.size(), expected.size()) << path;

        for (size_t index = 0; index < expected.size(); ++index) {
            EXPECT_EQ(page.entries[index].name, expected[index].name) << path;
            EXPECT_EQ(page.entries[index].type, expected[index].type) << path << "/" << expected[index].name;
        }
    }

    static std::vector<std::string> namesOf(const std::vector<FileSystem::DirectoryEntry>& entries) {
        std::vector<std::string> names;
        names.reserve(entries.size());

        for (const auto& entry : entries) {
            names.push_back(entry.name);
        }

        return names;
    }

    /// The text after the first "://" when present, else path; what a backend receives for a path of this fixture.
    static std::string backendRelative(const std::string& path) {
        const size_t separator = path.find("://");

        if (separator == std::string::npos) {
            return path;
        }

        return path.substr(separator + 3);
    }

    // Each lacks* helper returns true after verifying the operation fails at once when the capability is false.
    bool lacksRead() {
        if (_capabilities.read) {
            return false;
        }

        expectUnsupportedAtOnce(fileSystem().readFile(pathOf("hello.txt")));
        return true;
    }

    bool lacksWrite() {
        if (_capabilities.write) {
            return false;
        }

        expectUnsupportedAtOnce(fileSystem().writeFile(pathOf("unsupported.bin"), bytesOf("data")));
        return true;
    }

    bool lacksList() {
        if (_capabilities.list) {
            return false;
        }

        expectUnsupportedAtOnce(fileSystem().list(_base));
        return true;
    }

    bool lacksMetadata() {
        if (_capabilities.metadata) {
            return false;
        }

        expectUnsupportedAtOnce(fileSystem().getMetadata(pathOf("hello.txt")));
        return true;
    }

    bool lacksSetMetadata() {
        if (_capabilities.setMetadata) {
            return false;
        }

        expectUnsupportedAtOnce(fileSystem().setMetadata(pathOf("hello.txt"), FileSystem::MetadataUpdate{}));
        return true;
    }

    bool lacksRemove() {
        if (_capabilities.remove) {
            return false;
        }

        expectUnsupportedAtOnce(fileSystem().removeFile(pathOf("hello.txt")));
        return true;
    }

    bool lacksRename() {
        if (_capabilities.rename) {
            return false;
        }

        expectUnsupportedAtOnce(fileSystem().rename(pathOf("hello.txt"), pathOf("unsupported.txt")));
        return true;
    }

    bool lacksCreateFolder() {
        if (_capabilities.createFolder) {
            return false;
        }

        expectUnsupportedAtOnce(fileSystem().createFolder(pathOf("unsupported")));
        return true;
    }

    bool lacksCopy() {
        if (_capabilities.copy) {
            return false;
        }

        expectUnsupportedAtOnce(fileSystem().copyFile(pathOf("hello.txt"), pathOf("unsupported.txt")));
        return true;
    }

    bool lacksStreams() {
        if (_capabilities.streams) {
            return false;
        }

        expectUnsupportedAtOnce(fileSystem().openRead(pathOf("hello.txt")));
        expectUnsupportedAtOnce(fileSystem().openWrite(pathOf("unsupported.bin")));
        return true;
    }

    bool lacksAtomicWrite() {
        if (_capabilities.atomicWrite) {
            return false;
        }

        std::vector<FileSystem::BatchItem> items;
        items.push_back(FileSystem::BatchItem{pathOf("unsupported.bin"), bytesOf("data")});

        expectUnsupportedAtOnce(fileSystem().writeBatch(std::move(items)));
        expectUnsupportedAtOnce(fileSystem().openWrite(pathOf("unsupported.bin")));
        expectUnsupportedAtOnce(fileSystem().editFile(pathOf("hello.txt"), [](std::vector<uint8_t>&) {
            return true;
        }));
        return true;
    }

    bool lacksWatch() {
        if (_capabilities.watch) {
            return false;
        }

        expectUnsupportedAtOnce(fileSystem().watchDirectory(_base, [](const FileSystem::WatchEvent&) {}));
        return true;
    }

    void makeWatchedFolder(std::string& folder) {
        auto created = fileSystem().createFolder(pathOf("watched"));
        ASSERT_NO_FATAL_FAILURE(expectComplete(created));
        folder = pathOf("watched");
    }

    void startWatch(const std::string& folder, std::shared_ptr<WatchRecorder> recorder,
                    Concurrency::ExecutionType where, FileSystem::Watch& watch) {
        auto operation = fileSystem().watchDirectory(folder, recordingCallback(std::move(recorder)), where);
        ASSERT_NO_FATAL_FAILURE(expectComplete(operation));
        watch = operation.value();
    }

    bool sawEvent(const WatchRecorder& recorder, FileSystem::WatchEventKind kind, const std::string& path,
                  bool pumpMainThread) {
        return waitForWatchEvent(*_environment, recorder, isEvent(kind, path),
                                 std::chrono::duration_cast<std::chrono::milliseconds>(WAIT_TIMEOUT), pumpMainThread);
    }

    /// Waits for a change to path recorded at or after index mark. Exact backends need that kind; others may report
    /// a create or modify as any of the three, and a delete as a rename away (efsw's shapes).
    bool sawChange(const WatchRecorder& recorder, size_t mark, FileSystem::WatchEventKind kind,
                   const std::string& path, bool pumpMainThread) {
        const bool exact = GetParam().exactWatchEvents;
        const auto deadline = std::chrono::steady_clock::now() + WAIT_TIMEOUT;

        while (true) {
            if (pumpMainThread) {
                _environment->pumpMainThread();
            }

            const std::vector<FileSystem::WatchEvent> recorded = recorder.events();

            for (size_t index = mark; index < recorded.size(); ++index) {
                if (changeMatches(recorded[index], kind, path, exact)) {
                    return true;
                }
            }

            if (std::chrono::steady_clock::now() >= deadline) {
                return false;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    static bool changeMatches(const FileSystem::WatchEvent& event, FileSystem::WatchEventKind kind,
                              const std::string& path, bool exact) {
        if (exact) {
            return event.kind == kind && event.path == path;
        }

        if (kind == FileSystem::WatchEventKind::Deleted) {
            const bool deleted = event.kind == FileSystem::WatchEventKind::Deleted && event.path == path;
            const bool movedAway = event.kind == FileSystem::WatchEventKind::Renamed && event.oldPath == path;
            return deleted || movedAway;
        }

        if (event.path != path) {
            return false;
        }

        return event.kind == FileSystem::WatchEventKind::Created ||
               event.kind == FileSystem::WatchEventKind::Modified ||
               event.kind == FileSystem::WatchEventKind::Renamed;
    }

    /// Polls for QUIET_PERIOD, pumping main-thread deliveries when asked, so late events can show up.
    void stayQuiet(bool pumpMainThread) {
        const auto deadline = std::chrono::steady_clock::now() + QUIET_PERIOD;

        while (std::chrono::steady_clock::now() < deadline) {
            if (pumpMainThread) {
                _environment->pumpMainThread();
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }

    static bool namesPath(const WatchRecorder& recorder, const std::string& path) {
        const std::vector<FileSystem::WatchEvent> recorded = recorder.events();

        return std::any_of(recorded.begin(), recorded.end(), [&path](const FileSystem::WatchEvent& event) {
            return event.path == path || event.oldPath == path;
        });
    }

    std::unique_ptr<FileSystemTestEnvironment> _environment;
    std::string _base;
    FileSystem::Capabilities _capabilities;
};

}  // namespace EntropyEngine::Core::Testing
