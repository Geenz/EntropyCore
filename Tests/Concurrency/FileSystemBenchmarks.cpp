/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file FileSystemBenchmarks.cpp
 * @brief Disabled-by-default timings of FileSystemService and raw OS calls
 *
 * Warm cache: the files are written just before the runs.
 */

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "FileSystem/FileSystemService.h"
#include "FileSystemTestHelpers.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace FileSystem = EntropyEngine::Core::FileSystem;

using EntropyEngine::Core::Concurrency::OperationStatus;
using EntropyEngine::Core::Testing::FileSystemTestEnvironment;
using EntropyEngine::Core::Testing::ScopedTempFolder;

namespace {

using Clock = std::chrono::steady_clock;

constexpr auto OPERATION_TIMEOUT = std::chrono::seconds(10);
constexpr int RUNS = 5;
constexpr size_t SMALL_FILE_COUNT = 20000;
constexpr uint64_t SMALL_FILE_SIZE = 4096;
constexpr size_t METADATA_FILE_COUNT = 20000;
constexpr size_t LISTING_ENTRY_COUNT = 10000;
constexpr uint64_t STREAM_FILE_SIZE = 256ull * 1024 * 1024;
constexpr size_t STREAM_CHUNK_SIZE = 64 * 1024;
constexpr size_t CREATE_CHUNK_SIZE = 1024 * 1024;

struct DataSet {
    std::vector<std::filesystem::path> nativePaths;
    std::vector<std::string> v2Paths;
};

DataSet createFiles(const ScopedTempFolder& folder, size_t count, uint64_t fileSize) {
    DataSet dataSet;
    dataSet.nativePaths.reserve(count);
    dataSet.v2Paths.reserve(count);

    const size_t chunkSize = static_cast<size_t>(std::min<uint64_t>(fileSize, CREATE_CHUNK_SIZE));
    const std::vector<char> chunk(chunkSize, 'e');
    const std::string folderUtf8 = folder.utf8();

    for (size_t index = 0; index < count; ++index) {
        const std::string name = std::format("file_{:05}.bin", index);
        const std::filesystem::path nativePath = folder.path() / name;

        std::ofstream output(nativePath, std::ios::binary);
        uint64_t remaining = fileSize;

        while (remaining > 0) {
            const size_t piece = static_cast<size_t>(std::min<uint64_t>(remaining, chunk.size()));
            output.write(chunk.data(), static_cast<std::streamsize>(piece));
            remaining -= piece;
        }

        EXPECT_TRUE(output.good()) << nativePath.string();

        dataSet.nativePaths.push_back(nativePath);
        dataSet.v2Paths.push_back(folderUtf8 + "/" + name);
    }

    return dataSet;
}

struct RunTally {
    size_t failures = 0;
    uint64_t units = 0;
    std::string firstError;

    void fail(std::string_view message) {
        if (failures == 0) {
            firstError = std::string(message);
        }

        ++failures;
    }
};

void expectClean(const RunTally& tally, uint64_t expectedUnits, const char* contender) {
    EXPECT_EQ(tally.failures, 0u) << contender << ": " << tally.firstError;
    EXPECT_EQ(tally.units, expectedUnits) << contender;
}

template <typename RunOnce>
std::vector<double> measure(RunOnce runOnce) {
    std::vector<double> milliseconds;
    milliseconds.reserve(RUNS);

    for (int run = 0; run < RUNS; ++run) {
        const Clock::duration elapsed = runOnce();
        milliseconds.push_back(std::chrono::duration<double, std::milli>(elapsed).count());
    }

    return milliseconds;
}

void report(const char* workload, const std::string& shape, const char* contender, size_t threads,
            std::vector<double> milliseconds) {
    std::sort(milliseconds.begin(), milliseconds.end());

    const double median = milliseconds[milliseconds.size() / 2];
    const double fastest = milliseconds.front();
    const double slowest = milliseconds.back();

    std::printf("[FileSystemBenchmark] %-10s %-14s %-3s threads=%zu  median=%.2f ms  min=%.2f ms  max=%.2f ms\n",
                workload, shape.c_str(), contender, threads, median, fastest, slowest);
}

template <typename V2Run, typename RawRun>
void runContenders(const char* workload, const std::string& shape, V2Run runV2, RawRun runRaw) {
    {
        FileSystemTestEnvironment environment(FileSystem::FileSystemService::Config{}, 0);
        std::vector<double> milliseconds = measure([&]() {
            return runV2(environment.fileSystem());
        });

        report(workload, shape, "V2", environment.workService().getThreadCount(), std::move(milliseconds));
    }

    {
        std::vector<double> milliseconds = measure([&]() {
            return runRaw();
        });

        report(workload, shape, "raw", 1, std::move(milliseconds));
    }
}

Clock::duration readSmallV2(FileSystem::FileSystemService& fileSystem, const DataSet& dataSet) {
    RunTally tally;
    std::vector<FileSystem::FileOperation<std::vector<uint8_t>>> operations;
    operations.reserve(dataSet.v2Paths.size());

    const Clock::time_point begin = Clock::now();

    for (const std::string& path : dataSet.v2Paths) {
        operations.push_back(fileSystem.readFile(path));
    }

    for (const auto& operation : operations) {
        if (!operation.wait(OPERATION_TIMEOUT)) {
            tally.fail("timed out");
            continue;
        }

        if (operation.status() == OperationStatus::Complete) {
            tally.units += operation.value().size();
        } else {
            tally.fail(operation.error().message);
        }
    }

    const Clock::duration elapsed = Clock::now() - begin;

    expectClean(tally, dataSet.v2Paths.size() * SMALL_FILE_SIZE, "V2");
    return elapsed;
}

Clock::duration readSmallRaw(const DataSet& dataSet) {
    RunTally tally;
    std::vector<char> buffer(static_cast<size_t>(SMALL_FILE_SIZE));

    const Clock::time_point begin = Clock::now();

    for (const std::filesystem::path& path : dataSet.nativePaths) {
#if defined(_WIN32)
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);

        if (file == INVALID_HANDLE_VALUE) {
            tally.fail(std::format("CreateFileW failed: {}", path.string()));
            continue;
        }

        DWORD bytesRead = 0;
        const BOOL succeeded = ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &bytesRead, nullptr);

        if (succeeded) {
            tally.units += bytesRead;
        } else {
            tally.fail(std::format("ReadFile failed: {}", path.string()));
        }

        CloseHandle(file);
#else
        const int fileDescriptor = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);

        if (fileDescriptor < 0) {
            tally.fail(std::format("open failed: {}", path.string()));
            continue;
        }

        const ssize_t bytesRead = ::pread(fileDescriptor, buffer.data(), buffer.size(), 0);

        if (bytesRead >= 0) {
            tally.units += static_cast<uint64_t>(bytesRead);
        } else {
            tally.fail(std::format("pread failed: {}", path.string()));
        }

        ::close(fileDescriptor);
#endif
    }

    const Clock::duration elapsed = Clock::now() - begin;

    expectClean(tally, dataSet.nativePaths.size() * SMALL_FILE_SIZE, "raw");
    return elapsed;
}

Clock::duration statV2(FileSystem::FileSystemService& fileSystem, const DataSet& dataSet) {
    RunTally tally;
    std::vector<FileSystem::FileOperation<FileSystem::Metadata>> operations;
    operations.reserve(dataSet.v2Paths.size());

    const Clock::time_point begin = Clock::now();

    for (const std::string& path : dataSet.v2Paths) {
        operations.push_back(fileSystem.getMetadata(path));
    }

    for (const auto& operation : operations) {
        if (!operation.wait(OPERATION_TIMEOUT)) {
            tally.fail("timed out");
            continue;
        }

        if (operation.status() != OperationStatus::Complete) {
            tally.fail(operation.error().message);
        } else if (operation.value().type == FileSystem::FileType::File && operation.value().size == SMALL_FILE_SIZE) {
            ++tally.units;
        } else {
            tally.fail("unexpected metadata");
        }
    }

    const Clock::duration elapsed = Clock::now() - begin;

    expectClean(tally, METADATA_FILE_COUNT, "V2");
    return elapsed;
}

Clock::duration statRaw(const DataSet& dataSet) {
    RunTally tally;

    const Clock::time_point begin = Clock::now();

    for (const std::filesystem::path& path : dataSet.nativePaths) {
#if defined(_WIN32)
        WIN32_FILE_ATTRIBUTE_DATA data;
        const BOOL succeeded = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data);

        if (!succeeded) {
            tally.fail(std::format("GetFileAttributesExW failed: {}", path.string()));
            continue;
        }

        const uint64_t size = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
#else
        struct stat info;
        const int result = ::stat(path.c_str(), &info);

        if (result != 0) {
            tally.fail(std::format("stat failed: {}", path.string()));
            continue;
        }

        const uint64_t size = static_cast<uint64_t>(info.st_size);
#endif

        if (size == SMALL_FILE_SIZE) {
            ++tally.units;
        } else {
            tally.fail("unexpected size");
        }
    }

    const Clock::duration elapsed = Clock::now() - begin;

    expectClean(tally, METADATA_FILE_COUNT, "raw");
    return elapsed;
}

Clock::duration listV2(FileSystem::FileSystemService& fileSystem, const std::string& folderUtf8) {
    RunTally tally;

    const Clock::time_point begin = Clock::now();

    FileSystem::FileOperation<FileSystem::ListPage> page = fileSystem.list(folderUtf8);

    while (true) {
        if (!page.wait(OPERATION_TIMEOUT)) {
            tally.fail("timed out");
            break;
        }

        if (page.status() != OperationStatus::Complete) {
            tally.fail(page.error().message);
            break;
        }

        tally.units += page.value().entries.size();

        const FileSystem::PageToken next = page.value().next;

        if (!next.valid()) {
            break;
        }

        page = fileSystem.listPage(next);
    }

    const Clock::duration elapsed = Clock::now() - begin;

    expectClean(tally, LISTING_ENTRY_COUNT, "V2");
    return elapsed;
}

Clock::duration listRaw(const std::filesystem::path& folder) {
    RunTally tally;

    const Clock::time_point begin = Clock::now();

#if defined(_WIN32)
    const std::filesystem::path pattern = folder / "*";
    WIN32_FIND_DATAW findData;
    HANDLE find = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &findData, FindExSearchNameMatch, nullptr,
                                   FIND_FIRST_EX_LARGE_FETCH);

    if (find == INVALID_HANDLE_VALUE) {
        tally.fail(std::format("FindFirstFileExW failed: {}", folder.string()));
    } else {
        do {
            const std::wstring_view name(findData.cFileName);

            if (name != L"." && name != L"..") {
                ++tally.units;
            }
        } while (FindNextFileW(find, &findData));

        FindClose(find);
    }
#else
    DIR* directory = ::opendir(folder.c_str());

    if (directory == nullptr) {
        tally.fail(std::format("opendir failed: {}", folder.string()));
    } else {
        for (dirent* entry = ::readdir(directory); entry != nullptr; entry = ::readdir(directory)) {
            const std::string_view name(entry->d_name);

            if (name != "." && name != "..") {
                ++tally.units;
            }
        }

        ::closedir(directory);
    }
#endif

    const Clock::duration elapsed = Clock::now() - begin;

    expectClean(tally, LISTING_ENTRY_COUNT, "raw");
    return elapsed;
}

Clock::duration streamV2(FileSystem::FileSystemService& fileSystem, const std::string& path) {
    RunTally tally;
    std::vector<uint8_t> buffer(STREAM_CHUNK_SIZE);

    const Clock::time_point begin = Clock::now();
    Clock::time_point end = begin;

    FileSystem::FileOperation<FileSystem::ReadStream> opened = fileSystem.openRead(path);

    if (!opened.wait(OPERATION_TIMEOUT)) {
        tally.fail("timed out");
        end = Clock::now();
    } else if (opened.status() == OperationStatus::Complete) {
        FileSystem::ReadStream stream = opened.value();

        while (true) {
            FileSystem::FileOperation<uint64_t> read = stream.read(buffer);

            if (!read.wait(OPERATION_TIMEOUT)) {
                tally.fail("timed out");
                break;
            }

            if (read.status() != OperationStatus::Complete) {
                tally.fail(read.error().message);
                break;
            }

            const uint64_t bytesRead = read.value();

            if (bytesRead == 0) {
                break;
            }

            tally.units += bytesRead;
        }

        end = Clock::now();
    } else {
        tally.fail(opened.error().message);
        end = Clock::now();
    }

    expectClean(tally, STREAM_FILE_SIZE, "V2");
    return end - begin;
}

Clock::duration streamRaw(const std::filesystem::path& path) {
    RunTally tally;
    std::vector<uint8_t> buffer(STREAM_CHUNK_SIZE);

    const Clock::time_point begin = Clock::now();
    Clock::time_point end = begin;

#if defined(_WIN32)
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);

    if (file == INVALID_HANDLE_VALUE) {
        tally.fail(std::format("CreateFileW failed: {}", path.string()));
        end = Clock::now();
    } else {
        while (true) {
            DWORD bytesRead = 0;
            const BOOL succeeded = ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &bytesRead, nullptr);

            if (!succeeded) {
                tally.fail(std::format("ReadFile failed: {}", path.string()));
                break;
            }

            if (bytesRead == 0) {
                break;
            }

            tally.units += bytesRead;
        }

        end = Clock::now();
        CloseHandle(file);
    }
#else
    const int fileDescriptor = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);

    if (fileDescriptor < 0) {
        tally.fail(std::format("open failed: {}", path.string()));
        end = Clock::now();
    } else {
        uint64_t offset = 0;

        while (true) {
            const ssize_t bytesRead = ::pread(fileDescriptor, buffer.data(), buffer.size(), static_cast<off_t>(offset));

            if (bytesRead < 0) {
                tally.fail(std::format("pread failed: {}", path.string()));
                break;
            }

            if (bytesRead == 0) {
                break;
            }

            tally.units += static_cast<uint64_t>(bytesRead);
            offset += static_cast<uint64_t>(bytesRead);
        }

        end = Clock::now();
        ::close(fileDescriptor);
    }
#endif

    expectClean(tally, STREAM_FILE_SIZE, "raw");
    return end - begin;
}

}  // namespace

TEST(FileSystemBenchmark, DISABLED_SmallRead) {
    ScopedTempFolder folder;
    const DataSet dataSet = createFiles(folder, SMALL_FILE_COUNT, SMALL_FILE_SIZE);
    const std::string shape = std::format("{}KiB x {}", SMALL_FILE_SIZE / 1024, SMALL_FILE_COUNT);

    runContenders(
        "small-read", shape,
        [&dataSet](FileSystem::FileSystemService& fileSystem) {
            return readSmallV2(fileSystem, dataSet);
        },
        [&dataSet]() {
            return readSmallRaw(dataSet);
        });
}

TEST(FileSystemBenchmark, DISABLED_Metadata) {
    ScopedTempFolder folder;
    const DataSet dataSet = createFiles(folder, METADATA_FILE_COUNT, SMALL_FILE_SIZE);
    const std::string shape = std::format("{} stats", METADATA_FILE_COUNT);

    runContenders(
        "metadata", shape,
        [&dataSet](FileSystem::FileSystemService& fileSystem) {
            return statV2(fileSystem, dataSet);
        },
        [&dataSet]() {
            return statRaw(dataSet);
        });
}

TEST(FileSystemBenchmark, DISABLED_Listing) {
    ScopedTempFolder folder;
    createFiles(folder, LISTING_ENTRY_COUNT, 0);

    const std::string shape = std::format("{} entries", LISTING_ENTRY_COUNT);
    const std::string folderUtf8 = folder.utf8();

    runContenders(
        "listing", shape,
        [&folderUtf8](FileSystem::FileSystemService& fileSystem) {
            return listV2(fileSystem, folderUtf8);
        },
        [&folder]() {
            return listRaw(folder.path());
        });
}

TEST(FileSystemBenchmark, DISABLED_Streaming) {
    ScopedTempFolder folder;
    const DataSet dataSet = createFiles(folder, 1, STREAM_FILE_SIZE);
    const std::string shape = std::format("{}MiB / {}KiB", STREAM_FILE_SIZE >> 20, STREAM_CHUNK_SIZE / 1024);

    runContenders(
        "streaming", shape,
        [&dataSet](FileSystem::FileSystemService& fileSystem) {
            return streamV2(fileSystem, dataSet.v2Paths[0]);
        },
        [&dataSet]() {
            return streamRaw(dataSet.nativePaths[0]);
        });
}
