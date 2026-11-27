/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file FileSystemConformance.cpp
 * @brief Backend conformance test bodies, instantiated per backend in other units
 */

#include "FileSystemConformance.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <stdexcept>
#include <thread>

namespace EntropyEngine::Core::Testing {

namespace {

constexpr auto STREAM_WAIT_TIMEOUT = std::chrono::seconds(10);

template <typename T>
std::shared_ptr<Concurrency::OperationState<T, FileSystem::FileErrorInfo>> makeDirectState() {
    return std::make_shared<Concurrency::OperationState<T, FileSystem::FileErrorInfo>>(Concurrency::OperationHooks{});
}

template <typename T>
void expectFailsAtOnce(const FileSystem::FileOperation<T>& operation, FileSystem::FileError code) {
    EXPECT_EQ(operation.status(), Concurrency::OperationStatus::Failed);
    EXPECT_EQ(operation.error().code, code) << operation.error().message;
}

bool openReadStream(FileSystem::FileSystemService& fileSystem, const std::string& path,
                    FileSystem::ReadStream& stream) {
    auto operation = fileSystem.openRead(path);

    if (!operation.wait(STREAM_WAIT_TIMEOUT)) {
        ADD_FAILURE() << "openRead did not finish in time: " << path;
        return false;
    }

    if (operation.status() != Concurrency::OperationStatus::Complete) {
        ADD_FAILURE() << "openRead failed: " << operation.error().message;
        return false;
    }

    stream = operation.value();
    return true;
}

bool openWriteStream(FileSystem::FileSystemService& fileSystem, const std::string& path,
                     FileSystem::WriteStream& stream) {
    auto operation = fileSystem.openWrite(path);

    if (!operation.wait(STREAM_WAIT_TIMEOUT)) {
        ADD_FAILURE() << "openWrite did not finish in time: " << path;
        return false;
    }

    if (operation.status() != Concurrency::OperationStatus::Complete) {
        ADD_FAILURE() << "openWrite failed: " << operation.error().message;
        return false;
    }

    stream = operation.value();
    return true;
}

/// One read into buffer; nullopt after recording a failure.
std::optional<size_t> readChunk(const FileSystem::ReadStream& stream, std::span<uint8_t> buffer) {
    auto operation = stream.read(buffer);

    if (!operation.wait(STREAM_WAIT_TIMEOUT)) {
        ADD_FAILURE() << "stream read did not finish in time";
        return std::nullopt;
    }

    if (operation.status() != Concurrency::OperationStatus::Complete) {
        ADD_FAILURE() << "stream read failed: " << operation.error().message;
        return std::nullopt;
    }

    return operation.value();
}

FileSystem::FileOperation<FileSystem::ChangeStamp> replaceDirect(FileSystem::IBackend& backend, std::string relative,
                                                                 std::vector<uint8_t> data,
                                                                 std::optional<FileSystem::ChangeStamp> ifUnchanged) {
    auto state = makeDirectState<FileSystem::ChangeStamp>();
    backend.replaceFile(std::move(relative), std::move(data), FileSystem::WriteOptions{}, ifUnchanged, state);
    return FileSystem::FileOperation<FileSystem::ChangeStamp>(state);
}

std::vector<ExpectedEntry> baseEntriesPlus(const std::vector<ExpectedEntry>& extra) {
    std::vector<ExpectedEntry> entries = {
        {"empty.bin", FileSystem::FileType::File},
        {"hello.txt", FileSystem::FileType::File},
        {"many", FileSystem::FileType::Directory},
        {"nested", FileSystem::FileType::Directory},
        {"unicode", FileSystem::FileType::Directory}
    };

    entries.insert(entries.end(), extra.begin(), extra.end());
    std::sort(entries.begin(), entries.end(), [](const ExpectedEntry& left, const ExpectedEntry& right) {
        return left.name < right.name;
    });
    return entries;
}

}  // namespace

TEST_P(BackendConformance, ReadsWholeFile) {
    if (lacksRead()) {
        return;
    }

    expectContent(pathOf("hello.txt"), "Hello, conformance!");
}

TEST_P(BackendConformance, ReadsRanges) {
    if (lacksRead()) {
        return;
    }

    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "confo", readRange(7, 5)));
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "conformance!", readRange(7, std::nullopt)));
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "", readRange(100, std::nullopt)));
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "nce!", readRange(15, 100)));
}

TEST_P(BackendConformance, ReadsEmptyFile) {
    if (lacksRead()) {
        return;
    }

    expectContent(pathOf("empty.bin"), "");
}

TEST_P(BackendConformance, ReadMissingFileIsFileNotFound) {
    if (lacksRead()) {
        return;
    }

    expectFailure(fileSystem().readFile(pathOf("missing.txt")), FileSystem::FileError::FileNotFound);
}

TEST_P(BackendConformance, ReadFolderIsInvalidPath) {
    if (lacksRead()) {
        return;
    }

    expectFailure(fileSystem().readFile(pathOf("nested")), FileSystem::FileError::InvalidPath);
}

TEST_P(BackendConformance, ReadsNonAsciiName) {
    if (lacksRead()) {
        return;
    }

    expectContent(pathOf("unicode/" + unicodeSeedName()), "unicode");
}

TEST_P(BackendConformance, MetadataOfFile) {
    if (lacksMetadata()) {
        return;
    }

    auto first = fileSystem().getMetadata(pathOf("hello.txt"));
    auto second = fileSystem().getMetadata(pathOf("hello.txt"));
    ASSERT_TRUE(first.wait(WAIT_TIMEOUT));
    ASSERT_TRUE(second.wait(WAIT_TIMEOUT));
    ASSERT_EQ(first.status(), Concurrency::OperationStatus::Complete) << first.error().message;
    ASSERT_EQ(second.status(), Concurrency::OperationStatus::Complete) << second.error().message;

    EXPECT_EQ(first.value().type, FileSystem::FileType::File);
    EXPECT_EQ(first.value().size, 19u);
    EXPECT_TRUE(first.value().stamp == second.value().stamp);
}

TEST_P(BackendConformance, MetadataOfFolder) {
    if (lacksMetadata()) {
        return;
    }

    auto operation = fileSystem().getMetadata(pathOf("nested"));
    ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
    ASSERT_EQ(operation.status(), Concurrency::OperationStatus::Complete) << operation.error().message;
    EXPECT_EQ(operation.value().type, FileSystem::FileType::Directory);
}

TEST_P(BackendConformance, MetadataOfMissingIsFileNotFound) {
    if (lacksMetadata()) {
        return;
    }

    expectFailure(fileSystem().getMetadata(pathOf("missing.txt")), FileSystem::FileError::FileNotFound);
}

TEST_P(BackendConformance, StampChangesWhenContentChanges) {
    if (lacksMetadata()) {
        return;
    }

    if (lacksWrite()) {
        return;
    }

    auto before = fileSystem().getMetadata(pathOf("hello.txt"));
    ASSERT_TRUE(before.wait(WAIT_TIMEOUT));
    ASSERT_EQ(before.status(), Concurrency::OperationStatus::Complete) << before.error().message;

    auto write = fileSystem().writeFile(pathOf("hello.txt"), bytesOf("new"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(write));

    auto after = fileSystem().getMetadata(pathOf("hello.txt"));
    ASSERT_TRUE(after.wait(WAIT_TIMEOUT));
    ASSERT_EQ(after.status(), Concurrency::OperationStatus::Complete) << after.error().message;

    EXPECT_EQ(after.value().size, 3u);
    EXPECT_FALSE(before.value().stamp == after.value().stamp);
}

TEST_P(BackendConformance, ListsFolderEntries) {
    if (lacksList()) {
        return;
    }

    const std::vector<ExpectedEntry> baseEntries = {
        {"empty.bin", FileSystem::FileType::File},
        {"hello.txt", FileSystem::FileType::File},
        {"many", FileSystem::FileType::Directory},
        {"nested", FileSystem::FileType::Directory},
        {"unicode", FileSystem::FileType::Directory}
    };

    const std::vector<ExpectedEntry> nestedEntries = {
        {"deeper", FileSystem::FileType::Directory}
    };

    const std::vector<ExpectedEntry> deeperEntries = {
        {"leaf.txt", FileSystem::FileType::File}
    };

    ASSERT_NO_FATAL_FAILURE(expectEntries(_base, baseEntries));
    ASSERT_NO_FATAL_FAILURE(expectEntries(pathOf("nested"), nestedEntries));
    ASSERT_NO_FATAL_FAILURE(expectEntries(pathOf("nested/deeper"), deeperEntries));
}

TEST_P(BackendConformance, ListPagesAndJumps) {
    if (lacksList()) {
        return;
    }

    FileSystem::ListOptions options;
    options.pageSize = 256;
    options.sortByName = true;

    FileSystem::ListPage firstPage;
    ASSERT_NO_FATAL_FAILURE(listFolder(pathOf("many"), options, firstPage));
    ASSERT_EQ(firstPage.pageCount, 3u);
    ASSERT_EQ(firstPage.pageNumber, 0u);
    ASSERT_EQ(firstPage.entries.size(), 256u);
    EXPECT_EQ(firstPage.entries.front().name, "entry-000.txt");

    std::vector<size_t> pageSizes;
    std::vector<std::string> firstNames;
    std::set<std::string> uniqueNames;
    pageSizes.push_back(firstPage.entries.size());
    firstNames.push_back(firstPage.entries.front().name);

    for (const auto& entry : firstPage.entries) {
        uniqueNames.insert(entry.name);
    }

    FileSystem::PageToken cursor = firstPage.next;
    int guard = 0;

    while (cursor.valid() && guard < 10) {
        auto operation = fileSystem().listPage(cursor);
        ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
        ASSERT_EQ(operation.status(), Concurrency::OperationStatus::Complete) << operation.error().message;

        const FileSystem::ListPage& page = operation.value();
        ASSERT_FALSE(page.entries.empty());
        pageSizes.push_back(page.entries.size());
        firstNames.push_back(page.entries.front().name);

        for (const auto& entry : page.entries) {
            uniqueNames.insert(entry.name);
        }

        cursor = page.next;
        ++guard;
    }

    EXPECT_EQ(pageSizes, (std::vector<size_t>{256, 256, 88}));
    ASSERT_EQ(firstNames.size(), 3u);
    EXPECT_EQ(firstNames[0], "entry-000.txt");
    EXPECT_EQ(firstNames[1], "entry-256.txt");
    EXPECT_EQ(firstNames[2], "entry-512.txt");
    EXPECT_EQ(uniqueNames.size(), 600u);

    auto lastJump = fileSystem().listPage(firstPage.token.atPage(2));
    ASSERT_TRUE(lastJump.wait(WAIT_TIMEOUT));
    ASSERT_EQ(lastJump.status(), Concurrency::OperationStatus::Complete) << lastJump.error().message;
    EXPECT_EQ(lastJump.value().entries.size(), 88u);
    EXPECT_EQ(lastJump.value().pageNumber, 2u);
    EXPECT_FALSE(lastJump.value().next.valid());

    auto backFromLast = fileSystem().listPage(lastJump.value().token.atPage(1));
    ASSERT_TRUE(backFromLast.wait(WAIT_TIMEOUT));
    ASSERT_EQ(backFromLast.status(), Concurrency::OperationStatus::Complete) << backFromLast.error().message;
    EXPECT_EQ(backFromLast.value().entries.size(), 256u);
    EXPECT_EQ(backFromLast.value().pageNumber, 1u);

    auto firstJump = fileSystem().listPage(firstPage.token.atPage(0));
    ASSERT_TRUE(firstJump.wait(WAIT_TIMEOUT));
    ASSERT_EQ(firstJump.status(), Concurrency::OperationStatus::Complete) << firstJump.error().message;
    EXPECT_EQ(namesOf(firstJump.value().entries), namesOf(firstPage.entries));

    auto outOfRange = fileSystem().listPage(firstPage.token.atPage(3));
    EXPECT_EQ(outOfRange.status(), Concurrency::OperationStatus::Failed);
    EXPECT_EQ(outOfRange.error().code, FileSystem::FileError::InvalidPath);
}

TEST_P(BackendConformance, ListPageSizeZeroIsTreatedAsOne) {
    if (lacksList()) {
        return;
    }

    FileSystem::ListOptions options;
    options.pageSize = 0;
    options.sortByName = true;

    FileSystem::ListPage page;
    ASSERT_NO_FATAL_FAILURE(listFolder(pathOf("many"), options, page));
    EXPECT_EQ(page.pageCount, 600u);
    EXPECT_EQ(page.entries.size(), 1u);
}

TEST_P(BackendConformance, ListWithDetails) {
    if (lacksList()) {
        return;
    }

    FileSystem::ListOptions options;
    options.withDetails = true;
    options.sortByName = true;

    FileSystem::ListPage page;
    ASSERT_NO_FATAL_FAILURE(listFolder(_base, options, page));
    ASSERT_EQ(page.entries.size(), 5u);

    for (const auto& entry : page.entries) {
        ASSERT_TRUE(entry.details.has_value()) << entry.name;
        EXPECT_EQ(entry.details->type, entry.type) << entry.name;

        if (entry.name == "hello.txt") {
            EXPECT_EQ(entry.type, FileSystem::FileType::File);
            EXPECT_EQ(entry.details->size, 19u);
        }

        if (entry.name == "many" || entry.name == "nested" || entry.name == "unicode") {
            EXPECT_EQ(entry.type, FileSystem::FileType::Directory) << entry.name;
            EXPECT_EQ(entry.details->type, FileSystem::FileType::Directory) << entry.name;
        }
    }
}

TEST_P(BackendConformance, ListErrors) {
    if (lacksList()) {
        return;
    }

    expectFailure(fileSystem().list(pathOf("missing")), FileSystem::FileError::FileNotFound);
    expectFailure(fileSystem().list(pathOf("hello.txt")), FileSystem::FileError::InvalidPath);
}

TEST_P(BackendConformance, WritesAndOverwrites) {
    if (lacksWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    auto create = fileSystem().writeFile(pathOf("written.bin"), bytesOf("0123456789A"));
    ASSERT_TRUE(create.wait(WAIT_TIMEOUT));
    ASSERT_EQ(create.status(), Concurrency::OperationStatus::Complete) << create.error().message;
    EXPECT_EQ(create.value(), 11u);
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("written.bin"), "0123456789A"));

    auto overwrite = fileSystem().writeFile(pathOf("written.bin"), bytesOf("xyz"));
    ASSERT_TRUE(overwrite.wait(WAIT_TIMEOUT));
    ASSERT_EQ(overwrite.status(), Concurrency::OperationStatus::Complete) << overwrite.error().message;
    EXPECT_EQ(overwrite.value(), 3u);
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("written.bin"), "xyz"));
}

TEST_P(BackendConformance, WriteCreatesParentsOnlyWhenAsked) {
    if (lacksWrite()) {
        return;
    }

    expectFailure(fileSystem().writeFile(pathOf("made/sub/x.bin"), bytesOf("data")),
                  FileSystem::FileError::InvalidPath);

    FileSystem::WriteOptions options;
    options.createParents = true;
    auto created = fileSystem().writeFile(pathOf("made/sub/x.bin"), bytesOf("data"), options);
    ASSERT_NO_FATAL_FAILURE(expectComplete(created));

    if (lacksMetadata()) {
        return;
    }

    auto folder = fileSystem().getMetadata(pathOf("made/sub"));
    ASSERT_TRUE(folder.wait(WAIT_TIMEOUT));
    ASSERT_EQ(folder.status(), Concurrency::OperationStatus::Complete) << folder.error().message;
    EXPECT_EQ(folder.value().type, FileSystem::FileType::Directory);
}

TEST_P(BackendConformance, WriteOntoFolderIsInvalidPath) {
    if (lacksWrite()) {
        return;
    }

    expectFailure(fileSystem().writeFile(pathOf("nested"), bytesOf("data")), FileSystem::FileError::InvalidPath);
}

TEST_P(BackendConformance, SecondWriterGetsConflict) {
    if (lacksWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    // Only EXPECT between pause and resume so a failure can never leave the workers stopped.
    _environment->pauseWorkers();

    auto first = fileSystem().writeFile(pathOf("conflict.bin"), bytesOf("first"));
    auto second = fileSystem().writeFile(_base + "/./conflict.bin", bytesOf("second"));
    EXPECT_EQ(second.status(), Concurrency::OperationStatus::Failed);
    EXPECT_EQ(second.error().code, FileSystem::FileError::Conflict);

    auto unrelated = fileSystem().readFile(pathOf("hello.txt"));
    EXPECT_NE(unrelated.status(), Concurrency::OperationStatus::Failed);

    _environment->resumeWorkers();

    ASSERT_TRUE(first.wait(WAIT_TIMEOUT));
    ASSERT_TRUE(unrelated.wait(WAIT_TIMEOUT));
    EXPECT_EQ(first.status(), Concurrency::OperationStatus::Complete) << first.error().message;
    EXPECT_EQ(unrelated.status(), Concurrency::OperationStatus::Complete) << unrelated.error().message;

    auto third = fileSystem().writeFile(pathOf("conflict.bin"), bytesOf("third"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(third));
}

TEST_P(BackendConformance, FinishedWriterReleasesItsKeyBeforeWaitReturns) {
    if (lacksWrite()) {
        return;
    }

    for (size_t round = 0; round < 50; ++round) {
        auto operation = fileSystem().writeFile(pathOf("rounds.bin"), bytesOf(std::to_string(round)));
        ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
        ASSERT_EQ(operation.status(), Concurrency::OperationStatus::Complete)
            << "round " << round << ": " << operation.error().message;
    }
}

TEST_P(BackendConformance, RemovesFiles) {
    if (lacksRemove()) {
        return;
    }

    auto removed = fileSystem().removeFile(pathOf("hello.txt"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(removed));

    auto missing = fileSystem().removeFile(pathOf("never-existed.txt"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(missing));

    expectFailure(fileSystem().removeFile(pathOf("nested")), FileSystem::FileError::InvalidPath);

    if (lacksMetadata()) {
        return;
    }

    expectFailure(fileSystem().getMetadata(pathOf("hello.txt")), FileSystem::FileError::FileNotFound);
}

TEST_P(BackendConformance, RenamesFilesAndFolders) {
    if (lacksRename()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    if (lacksList()) {
        return;
    }

    expectFailure(fileSystem().rename(pathOf("hello.txt"), pathOf("empty.bin")), FileSystem::FileError::Conflict);
    expectFailure(fileSystem().rename(pathOf("missing.txt"), pathOf("elsewhere.txt")),
                  FileSystem::FileError::FileNotFound);

    auto file = fileSystem().rename(pathOf("hello.txt"), pathOf("renamed.txt"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(file));
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("renamed.txt"), "Hello, conformance!"));
    expectFailure(fileSystem().readFile(pathOf("hello.txt")), FileSystem::FileError::FileNotFound);

    auto folder = fileSystem().rename(pathOf("nested"), pathOf("moved"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(folder));

    const std::vector<ExpectedEntry> movedEntries = {
        {"leaf.txt", FileSystem::FileType::File}
    };

    ASSERT_NO_FATAL_FAILURE(expectEntries(pathOf("moved/deeper"), movedEntries));
    expectFailure(fileSystem().list(pathOf("nested")), FileSystem::FileError::FileNotFound);
}

TEST_P(BackendConformance, CreatesFolders) {
    if (lacksCreateFolder()) {
        return;
    }

    auto created = fileSystem().createFolder(pathOf("a/b/c"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(created));

    auto repeated = fileSystem().createFolder(pathOf("a/b/c"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(repeated));

    expectFailure(fileSystem().createFolder(pathOf("hello.txt")), FileSystem::FileError::InvalidPath);
    expectFailure(fileSystem().createFolder(pathOf("hello.txt/sub")), FileSystem::FileError::InvalidPath);

    if (lacksMetadata()) {
        return;
    }

    auto parent = fileSystem().getMetadata(pathOf("a/b"));
    ASSERT_TRUE(parent.wait(WAIT_TIMEOUT));
    ASSERT_EQ(parent.status(), Concurrency::OperationStatus::Complete) << parent.error().message;
    EXPECT_EQ(parent.value().type, FileSystem::FileType::Directory);

    auto leaf = fileSystem().getMetadata(pathOf("a/b/c"));
    ASSERT_TRUE(leaf.wait(WAIT_TIMEOUT));
    ASSERT_EQ(leaf.status(), Concurrency::OperationStatus::Complete) << leaf.error().message;
    EXPECT_EQ(leaf.value().type, FileSystem::FileType::Directory);
}

TEST_P(BackendConformance, CopiesFiles) {
    if (lacksCopy()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    auto copied = fileSystem().copyFile(pathOf("hello.txt"), pathOf("copy.txt"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(copied));
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("copy.txt"), "Hello, conformance!"));
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "Hello, conformance!"));

    expectFailure(fileSystem().copyFile(pathOf("hello.txt"), pathOf("copy.txt")), FileSystem::FileError::Conflict);
    expectFailure(fileSystem().copyFile(pathOf("missing.txt"), pathOf("other.txt")),
                  FileSystem::FileError::FileNotFound);
    expectFailure(fileSystem().copyFile(pathOf("nested"), pathOf("nested-copy")), FileSystem::FileError::InvalidPath);
}

TEST_P(BackendConformance, RenameWithMissingSourceOrParentFails) {
    if (lacksRename()) {
        return;
    }

    expectFailure(fileSystem().rename(pathOf("hello.txt"), pathOf("no-parent/renamed.txt")),
                  FileSystem::FileError::InvalidPath);
    expectFailure(fileSystem().rename(pathOf("missing.txt"), _base + "/./missing.txt"),
                  FileSystem::FileError::FileNotFound);
}

TEST_P(BackendConformance, CopyToMissingParentIsInvalidPath) {
    if (lacksCopy()) {
        return;
    }

    expectFailure(fileSystem().copyFile(pathOf("hello.txt"), pathOf("no-parent/copy.txt")),
                  FileSystem::FileError::InvalidPath);
}

TEST_P(BackendConformance, SetsMetadata) {
    if (lacksSetMetadata()) {
        return;
    }

    if (lacksMetadata()) {
        return;
    }

    if (lacksWrite()) {
        return;
    }

    const FileSystem::TimePoint expectedModified = std::chrono::time_point_cast<FileSystem::TimePoint::duration>(
        std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now() - std::chrono::hours(1)));

    FileSystem::MetadataUpdate timeUpdate;
    timeUpdate.modified = expectedModified;
    auto timeResult = fileSystem().setMetadata(pathOf("hello.txt"), timeUpdate);
    ASSERT_NO_FATAL_FAILURE(expectComplete(timeResult));

    auto readBack = fileSystem().getMetadata(pathOf("hello.txt"));
    ASSERT_TRUE(readBack.wait(WAIT_TIMEOUT));
    ASSERT_EQ(readBack.status(), Concurrency::OperationStatus::Complete) << readBack.error().message;
    ASSERT_TRUE(readBack.value().modified.has_value());
    EXPECT_LE(std::chrono::abs(*readBack.value().modified - expectedModified), std::chrono::seconds(2));

    FileSystem::MetadataUpdate lockUpdate;
    lockUpdate.readOnly = true;
    auto lockResult = fileSystem().setMetadata(pathOf("hello.txt"), lockUpdate);
    ASSERT_NO_FATAL_FAILURE(expectComplete(lockResult));
    expectFailure(fileSystem().writeFile(pathOf("hello.txt"), bytesOf("blocked")),
                  FileSystem::FileError::AccessDenied);

    FileSystem::MetadataUpdate unlockUpdate;
    unlockUpdate.readOnly = false;
    auto unlockResult = fileSystem().setMetadata(pathOf("hello.txt"), unlockUpdate);
    ASSERT_NO_FATAL_FAILURE(expectComplete(unlockResult));

    auto allowed = fileSystem().writeFile(pathOf("hello.txt"), bytesOf("allowed"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(allowed));

    expectFailure(fileSystem().setMetadata(pathOf("missing.txt"), timeUpdate), FileSystem::FileError::FileNotFound);
}

TEST_P(BackendConformance, WritesAndListsNonAsciiNames) {
    if (lacksWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    if (lacksList()) {
        return;
    }

    const std::string writtenPath = pathOf("unicode/" + unicodeWriteName());
    auto written = fileSystem().writeFile(writtenPath, bytesOf("written"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(written));
    ASSERT_NO_FATAL_FAILURE(expectContent(writtenPath, "written"));

    FileSystem::ListOptions options;
    options.sortByName = true;

    FileSystem::ListPage page;
    ASSERT_NO_FATAL_FAILURE(listFolder(pathOf("unicode"), options, page));

    const std::vector<std::string> names = namesOf(page.entries);
    ASSERT_EQ(names.size(), 2u);

    const std::set<std::string> nameSet(names.begin(), names.end());
    EXPECT_TRUE(nameSet.contains(unicodeSeedName()));
    EXPECT_TRUE(nameSet.contains(unicodeWriteName()));
}

TEST_P(BackendConformance, StreamReadsWholeFileThenEnd) {
    if (lacksStreams()) {
        return;
    }

    FileSystem::ReadStream stream;
    ASSERT_TRUE(openReadStream(fileSystem(), pathOf("hello.txt"), stream));

    std::vector<uint8_t> buffer(64);
    const std::optional<size_t> first = readChunk(stream, buffer);
    ASSERT_TRUE(first.has_value());
    ASSERT_EQ(*first, 19u);
    EXPECT_EQ(std::vector<uint8_t>(buffer.begin(), buffer.begin() + 19), bytesOf("Hello, conformance!"));

    const std::optional<size_t> second = readChunk(stream, buffer);
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(*second, 0u);

    const std::optional<size_t> third = readChunk(stream, buffer);
    ASSERT_TRUE(third.has_value());
    EXPECT_EQ(*third, 0u);
}

TEST_P(BackendConformance, StreamReadsInChunksWithAReusedBuffer) {
    if (lacksStreams()) {
        return;
    }

    if (lacksWrite()) {
        return;
    }

    std::vector<uint8_t> expected(1000);

    for (size_t index = 0; index < expected.size(); ++index) {
        expected[index] = static_cast<uint8_t>(index % 251);
    }

    auto written = fileSystem().writeFile(pathOf("chunked.bin"), expected);
    ASSERT_NO_FATAL_FAILURE(expectComplete(written));

    FileSystem::ReadStream stream;
    ASSERT_TRUE(openReadStream(fileSystem(), pathOf("chunked.bin"), stream));

    std::vector<uint8_t> buffer(64);
    std::vector<uint8_t> accumulated;
    bool reachedEnd = false;

    for (int guard = 0; guard < 100; ++guard) {
        const std::optional<size_t> count = readChunk(stream, buffer);
        ASSERT_TRUE(count.has_value());

        if (*count == 0) {
            reachedEnd = true;
            break;
        }

        accumulated.insert(accumulated.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(*count));
    }

    EXPECT_TRUE(reachedEnd);
    EXPECT_EQ(accumulated, expected);
}

TEST_P(BackendConformance, StreamOpenErrors) {
    if (lacksStreams()) {
        return;
    }

    expectFailure(fileSystem().openRead(pathOf("missing.txt")), FileSystem::FileError::FileNotFound);
    expectFailure(fileSystem().openRead(pathOf("nested")), FileSystem::FileError::InvalidPath);
}

TEST_P(BackendConformance, SecondStreamReadWhileOutstandingIsConflict) {
    if (lacksStreams()) {
        return;
    }

    FileSystem::ReadStream stream;
    ASSERT_TRUE(openReadStream(fileSystem(), pathOf("hello.txt"), stream));

    std::vector<uint8_t> firstBuffer(64);
    std::vector<uint8_t> secondBuffer(64);

    // Only EXPECT between pause and resume so a failure can never leave the workers stopped.
    _environment->pauseWorkers();

    auto first = stream.read(firstBuffer);
    EXPECT_EQ(first.status(), Concurrency::OperationStatus::Pending);

    auto second = stream.read(secondBuffer);
    EXPECT_EQ(second.status(), Concurrency::OperationStatus::Failed);
    EXPECT_EQ(second.error().code, FileSystem::FileError::Conflict);

    _environment->resumeWorkers();

    ASSERT_NO_FATAL_FAILURE(expectComplete(first));
    EXPECT_EQ(first.value(), 19u);
}

TEST_P(BackendConformance, WriteStreamFinishCommitsAllOrNothing) {
    if (lacksStreams()) {
        return;
    }

    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    if (lacksMetadata()) {
        return;
    }

    FileSystem::WriteStream created;
    ASSERT_TRUE(openWriteStream(fileSystem(), pathOf("streamed.bin"), created));
    ASSERT_NO_FATAL_FAILURE(expectComplete(created.write(bytesOf("abc"))));
    ASSERT_NO_FATAL_FAILURE(expectComplete(created.write(bytesOf("def"))));
    expectFailure(fileSystem().readFile(pathOf("streamed.bin")), FileSystem::FileError::FileNotFound);

    auto createdFinish = created.finish();
    ASSERT_NO_FATAL_FAILURE(expectComplete(createdFinish));
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("streamed.bin"), "abcdef"));

    auto createdMetadata = fileSystem().getMetadata(pathOf("streamed.bin"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(createdMetadata));
    EXPECT_TRUE(createdMetadata.value().stamp == createdFinish.value());

    FileSystem::WriteStream replaced;
    ASSERT_TRUE(openWriteStream(fileSystem(), pathOf("hello.txt"), replaced));
    ASSERT_NO_FATAL_FAILURE(expectComplete(replaced.write(bytesOf("new"))));
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "Hello, conformance!"));

    ASSERT_NO_FATAL_FAILURE(expectComplete(replaced.finish()));
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "new"));
}

TEST_P(BackendConformance, WriteStreamAbortKeepsTheOldFile) {
    if (lacksStreams()) {
        return;
    }

    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    if (lacksList()) {
        return;
    }

    FileSystem::WriteStream stream;
    ASSERT_TRUE(openWriteStream(fileSystem(), pathOf("hello.txt"), stream));
    ASSERT_NO_FATAL_FAILURE(expectComplete(stream.write(bytesOf("discarded"))));
    ASSERT_NO_FATAL_FAILURE(expectComplete(stream.abort()));

    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "Hello, conformance!"));
    ASSERT_NO_FATAL_FAILURE(expectEntries(_base, baseEntriesPlus({})));
}

TEST_P(BackendConformance, DroppedWriteStreamAbortsAndReleasesItsKey) {
    if (lacksStreams()) {
        return;
    }

    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    if (lacksList()) {
        return;
    }

    {
        auto open = fileSystem().openWrite(pathOf("hello.txt"));
        ASSERT_NO_FATAL_FAILURE(expectComplete(open));

        FileSystem::WriteStream stream = open.value();
        ASSERT_NO_FATAL_FAILURE(expectComplete(stream.write(bytesOf("dropped"))));
    }

    // The worker that published openWrite may still hold the stream for a moment, so the key frees shortly after.
    auto replacement = fileSystem().writeFile(pathOf("hello.txt"), bytesOf("after the drop"));
    const auto deadline = std::chrono::steady_clock::now() + STREAM_WAIT_TIMEOUT;

    while (replacement.status() == Concurrency::OperationStatus::Failed &&
           replacement.error().code == FileSystem::FileError::Conflict &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        replacement = fileSystem().writeFile(pathOf("hello.txt"), bytesOf("after the drop"));
    }

    ASSERT_NO_FATAL_FAILURE(expectComplete(replacement));
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "after the drop"));
    ASSERT_NO_FATAL_FAILURE(expectEntries(_base, baseEntriesPlus({})));
}

TEST_P(BackendConformance, WriteStreamHoldsTheWriterKey) {
    if (lacksStreams()) {
        return;
    }

    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksWrite()) {
        return;
    }

    FileSystem::WriteStream stream;
    ASSERT_TRUE(openWriteStream(fileSystem(), pathOf("hello.txt"), stream));

    expectFailsAtOnce(fileSystem().writeFile(pathOf("hello.txt"), bytesOf("blocked")),
                      FileSystem::FileError::Conflict);
    expectFailsAtOnce(fileSystem().openWrite(pathOf("hello.txt")), FileSystem::FileError::Conflict);

    ASSERT_NO_FATAL_FAILURE(expectComplete(stream.finish()));

    auto released = fileSystem().writeFile(pathOf("hello.txt"), bytesOf("released"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(released));
}

TEST_P(BackendConformance, WriteStreamCallsAfterFinishFail) {
    if (lacksStreams()) {
        return;
    }

    if (lacksAtomicWrite()) {
        return;
    }

    FileSystem::WriteStream stream;
    ASSERT_TRUE(openWriteStream(fileSystem(), pathOf("closed.bin"), stream));
    ASSERT_NO_FATAL_FAILURE(expectComplete(stream.finish()));

    expectFailsAtOnce(stream.write(bytesOf("late")), FileSystem::FileError::IOError);
    expectFailsAtOnce(stream.finish(), FileSystem::FileError::IOError);
    expectFailsAtOnce(stream.abort(), FileSystem::FileError::IOError);
}

TEST_P(BackendConformance, FailedCommitKeepsOldBytesAndLeavesNoTemp) {
    if (lacksStreams()) {
        return;
    }

    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksSetMetadata()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    if (lacksList()) {
        return;
    }

    FileSystem::MetadataUpdate lockUpdate;
    lockUpdate.readOnly = true;
    auto lockResult = fileSystem().setMetadata(pathOf("hello.txt"), lockUpdate);
    ASSERT_NO_FATAL_FAILURE(expectComplete(lockResult));

    FileSystem::WriteStream stream;
    const bool opened = openWriteStream(fileSystem(), pathOf("hello.txt"), stream);

    if (opened) {
        expectComplete(stream.write(bytesOf("never committed")));
        expectFailure(stream.finish(), FileSystem::FileError::AccessDenied);
        expectFailsAtOnce(stream.write(bytesOf("more")), FileSystem::FileError::IOError);
    }

    FileSystem::MetadataUpdate unlockUpdate;
    unlockUpdate.readOnly = false;
    auto unlockResult = fileSystem().setMetadata(pathOf("hello.txt"), unlockUpdate);
    ASSERT_NO_FATAL_FAILURE(expectComplete(unlockResult));

    ASSERT_TRUE(opened);
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "Hello, conformance!"));
    ASSERT_NO_FATAL_FAILURE(expectEntries(_base, baseEntriesPlus({})));
}

TEST_P(BackendConformance, ReplaceFileHonorsIfUnchanged) {
    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    if (lacksMetadata()) {
        return;
    }

    if (lacksList()) {
        return;
    }

    FileSystem::BackendRequest request = fileSystem().requestBackend(pathOf("hello.txt"));
    ASSERT_TRUE(static_cast<bool>(request.backend)) << request.error.message;

    const std::string relative = backendRelative(pathOf("hello.txt"));

    auto before = fileSystem().getMetadata(pathOf("hello.txt"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(before));
    const FileSystem::ChangeStamp originalStamp = before.value().stamp;

    auto first = replaceDirect(*request.backend, relative, bytesOf("first replacement"), originalStamp);
    ASSERT_NO_FATAL_FAILURE(expectComplete(first));
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "first replacement"));

    auto after = fileSystem().getMetadata(pathOf("hello.txt"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(after));
    EXPECT_TRUE(after.value().stamp == first.value());

    auto stale = replaceDirect(*request.backend, relative, bytesOf("second replacement"), originalStamp);
    ASSERT_NO_FATAL_FAILURE(expectFailure(stale, FileSystem::FileError::Conflict));
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "first replacement"));

    auto missing = replaceDirect(*request.backend, backendRelative(pathOf("never-existed.bin")),
                                 bytesOf("nothing to replace"), originalStamp);
    ASSERT_NO_FATAL_FAILURE(expectFailure(missing, FileSystem::FileError::Conflict));

    ASSERT_NO_FATAL_FAILURE(expectEntries(_base, baseEntriesPlus({})));
}

TEST_P(BackendConformance, EditFileRewritesContent) {
    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    if (lacksMetadata()) {
        return;
    }

    auto edit = fileSystem().editFile(pathOf("hello.txt"), [](std::vector<uint8_t>& content) {
        content.push_back('!');
        return true;
    });
    ASSERT_NO_FATAL_FAILURE(expectComplete(edit));
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "Hello, conformance!!"));

    auto metadata = fileSystem().getMetadata(pathOf("hello.txt"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(metadata));
    EXPECT_TRUE(metadata.value().stamp == edit.value());
}

TEST_P(BackendConformance, EditFunctionReturningFalseWritesNothing) {
    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    if (lacksMetadata()) {
        return;
    }

    auto before = fileSystem().getMetadata(pathOf("hello.txt"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(before));

    auto edit = fileSystem().editFile(pathOf("hello.txt"), [](std::vector<uint8_t>& content) {
        content.push_back('!');
        return false;
    });
    ASSERT_TRUE(edit.wait(WAIT_TIMEOUT));
    EXPECT_EQ(edit.status(), Concurrency::OperationStatus::Cancelled);
    EXPECT_EQ(edit.error().code, FileSystem::FileError::None);

    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "Hello, conformance!"));

    auto after = fileSystem().getMetadata(pathOf("hello.txt"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(after));
    EXPECT_TRUE(before.value().stamp == after.value().stamp);
}

TEST_P(BackendConformance, EditFunctionThatThrowsFailsUnknown) {
    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    if (lacksMetadata()) {
        return;
    }

    auto edit = fileSystem().editFile(pathOf("hello.txt"), [](std::vector<uint8_t>&) -> bool {
        throw std::runtime_error("edit blew up");
    });
    ASSERT_NO_FATAL_FAILURE(expectFailure(edit, FileSystem::FileError::Unknown));
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "Hello, conformance!"));
}

TEST_P(BackendConformance, EditStampConflict) {
    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    if (lacksMetadata()) {
        return;
    }

    if (lacksList()) {
        return;
    }

    FileSystem::BackendRequest request = fileSystem().requestBackend(pathOf("hello.txt"));
    ASSERT_TRUE(static_cast<bool>(request.backend)) << request.error.message;

    const std::string relative = backendRelative(pathOf("hello.txt"));
    auto underneathCompleted = std::make_shared<std::atomic<bool>>(false);

    auto edit = fileSystem().editFile(
        pathOf("hello.txt"),
        [backend = request.backend, relative, underneathCompleted](std::vector<uint8_t>& content) {
            auto underneath = makeDirectState<uint64_t>();
            backend->writeFile(relative, bytesOf("changed underneath, longer"), FileSystem::WriteOptions{}, underneath);

            const bool finished = underneath->wait(STREAM_WAIT_TIMEOUT);
            underneathCompleted->store(finished && underneath->status() == Concurrency::OperationStatus::Complete);
            content.push_back('!');
            return true;
        });
    ASSERT_NO_FATAL_FAILURE(expectFailure(edit, FileSystem::FileError::Conflict));
    EXPECT_TRUE(underneathCompleted->load());

    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "changed underneath, longer"));
    ASSERT_NO_FATAL_FAILURE(expectEntries(_base, baseEntriesPlus({})));
}

TEST_P(BackendConformance, EditMissingFileIsFileNotFound) {
    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    if (lacksMetadata()) {
        return;
    }

    auto edit = fileSystem().editFile(pathOf("missing.txt"), [](std::vector<uint8_t>&) {
        return true;
    });
    expectFailure(edit, FileSystem::FileError::FileNotFound);
}

TEST_P(BackendConformance, EditOfAFolderIsInvalidPath) {
    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    if (lacksMetadata()) {
        return;
    }

    auto edit = fileSystem().editFile(pathOf("nested"), [](std::vector<uint8_t>&) {
        return true;
    });
    expectFailure(edit, FileSystem::FileError::InvalidPath);
}

TEST_P(BackendConformance, EmptyEditFunctionFailsAtOnce) {
    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    if (lacksMetadata()) {
        return;
    }

    expectFailsAtOnce(fileSystem().editFile(pathOf("hello.txt"), FileSystem::EditFunction{}),
                      FileSystem::FileError::InvalidPath);
}

TEST_P(BackendConformance, CancelledStreamReadLeavesTheBufferAndPositionAlone) {
    if (lacksStreams()) {
        return;
    }

    FileSystem::ReadStream stream;
    ASSERT_TRUE(openReadStream(fileSystem(), pathOf("hello.txt"), stream));

    std::vector<uint8_t> cancelledBuffer(64, 0xAB);

    // Only EXPECT between pause and resume so a failure can never leave the workers stopped.
    _environment->pauseWorkers();

    auto cancelled = stream.read(cancelledBuffer);
    EXPECT_EQ(cancelled.status(), Concurrency::OperationStatus::Pending);
    cancelled.cancel();
    EXPECT_EQ(cancelled.status(), Concurrency::OperationStatus::Cancelled);

    _environment->resumeWorkers();

    EXPECT_EQ(cancelledBuffer, std::vector<uint8_t>(64, 0xAB));

    std::vector<uint8_t> buffer(64);
    auto read = stream.read(buffer);
    ASSERT_NO_FATAL_FAILURE(expectComplete(read));
    EXPECT_EQ(read.value(), 19u);
}

TEST_P(BackendConformance, CancelledBatchWritesNothingAndReleasesItsKeys) {
    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    std::vector<FileSystem::BatchItem> items;
    items.push_back(FileSystem::BatchItem{pathOf("cancelled-batch.bin"), bytesOf("never")});

    // Only EXPECT between pause and resume so a failure can never leave the workers stopped.
    _environment->pauseWorkers();

    auto batch = fileSystem().writeBatch(std::move(items));
    EXPECT_EQ(batch.status(), Concurrency::OperationStatus::Pending);
    batch.cancel();
    EXPECT_EQ(batch.status(), Concurrency::OperationStatus::Cancelled);

    _environment->resumeWorkers();

    expectFailure(fileSystem().readFile(pathOf("cancelled-batch.bin")), FileSystem::FileError::FileNotFound);

    auto later = fileSystem().writeFile(pathOf("cancelled-batch.bin"), bytesOf("later"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(later));
}

TEST_P(BackendConformance, BatchWritesEveryItem) {
    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    std::vector<FileSystem::BatchItem> items;
    items.push_back(FileSystem::BatchItem{pathOf("a.bin"), bytesOf("alpha")});
    items.push_back(FileSystem::BatchItem{pathOf("hello.txt"), bytesOf("replaced")});
    items.push_back(FileSystem::BatchItem{pathOf("nested/deeper/b.bin"), bytesOf("beta")});

    auto batch = fileSystem().writeBatch(std::move(items));
    ASSERT_NO_FATAL_FAILURE(expectComplete(batch));
    ASSERT_EQ(batch.value().perFile.size(), 3u);

    for (const auto& result : batch.value().perFile) {
        EXPECT_EQ(result.code, FileSystem::FileError::None) << result.message;
    }

    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("a.bin"), "alpha"));
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("hello.txt"), "replaced"));
    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("nested/deeper/b.bin"), "beta"));
}

TEST_P(BackendConformance, BatchReportsPartialFailure) {
    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    if (lacksList()) {
        return;
    }

    std::vector<FileSystem::BatchItem> items;
    items.push_back(FileSystem::BatchItem{pathOf("ok.bin"), bytesOf("fine")});
    items.push_back(FileSystem::BatchItem{pathOf("no-parent/x.bin"), bytesOf("orphan")});
    items.push_back(FileSystem::BatchItem{pathOf("nested"), bytesOf("folder")});

    auto batch = fileSystem().writeBatch(std::move(items));
    ASSERT_NO_FATAL_FAILURE(expectComplete(batch));
    ASSERT_EQ(batch.value().perFile.size(), 3u);

    EXPECT_EQ(batch.value().perFile[0].code, FileSystem::FileError::None) << batch.value().perFile[0].message;
    EXPECT_EQ(batch.value().perFile[1].code, FileSystem::FileError::InvalidPath);
    EXPECT_EQ(batch.value().perFile[2].code, FileSystem::FileError::InvalidPath);

    ASSERT_NO_FATAL_FAILURE(expectContent(pathOf("ok.bin"), "fine"));

    const std::vector<ExpectedEntry> extraEntries = {
        {"ok.bin", FileSystem::FileType::File}
    };

    ASSERT_NO_FATAL_FAILURE(expectEntries(_base, baseEntriesPlus(extraEntries)));
}

TEST_P(BackendConformance, BatchConflictsWhenAnyKeyIsHeld) {
    if (lacksAtomicWrite()) {
        return;
    }

    if (lacksWrite()) {
        return;
    }

    if (lacksRead()) {
        return;
    }

    std::vector<FileSystem::BatchItem> items;
    items.push_back(FileSystem::BatchItem{pathOf("batch-q.bin"), bytesOf("q")});
    items.push_back(FileSystem::BatchItem{pathOf("batch-p.bin"), bytesOf("p")});

    // Only EXPECT between pause and resume so a failure can never leave the workers stopped.
    _environment->pauseWorkers();

    auto held = fileSystem().writeFile(pathOf("batch-p.bin"), bytesOf("held"));
    EXPECT_EQ(held.status(), Concurrency::OperationStatus::Pending);

    auto batch = fileSystem().writeBatch(std::move(items));
    EXPECT_EQ(batch.status(), Concurrency::OperationStatus::Failed);
    EXPECT_EQ(batch.error().code, FileSystem::FileError::Conflict);

    _environment->resumeWorkers();

    ASSERT_NO_FATAL_FAILURE(expectComplete(held));
    expectFailure(fileSystem().readFile(pathOf("batch-q.bin")), FileSystem::FileError::FileNotFound);
}

TEST_P(BackendConformance, BatchNamingAFileTwiceIsInvalidPath) {
    if (lacksAtomicWrite()) {
        return;
    }

    std::vector<FileSystem::BatchItem> items;
    items.push_back(FileSystem::BatchItem{pathOf("twice.bin"), bytesOf("one")});
    items.push_back(FileSystem::BatchItem{_base + "/./twice.bin", bytesOf("two")});

    expectFailsAtOnce(fileSystem().writeBatch(std::move(items)), FileSystem::FileError::InvalidPath);
}

TEST_P(BackendConformance, EmptyBatchCompletes) {
    if (lacksAtomicWrite()) {
        return;
    }

    auto batch = fileSystem().writeBatch({});
    ASSERT_NO_FATAL_FAILURE(expectComplete(batch));
    EXPECT_TRUE(batch.value().perFile.empty());
}

TEST_P(BackendConformance, UnsupportedCapabilitiesFailAtOnce) {
    lacksRead();
    lacksWrite();
    lacksList();
    lacksMetadata();
    lacksSetMetadata();
    lacksRemove();
    lacksRename();
    lacksCreateFolder();
    lacksCopy();
    lacksStreams();
    lacksAtomicWrite();
    lacksWatch();
}

TEST_P(BackendConformance, WatchSeesCreateModifyAndDelete) {
    if (lacksWatch() || lacksWrite() || lacksRemove() || lacksCreateFolder()) {
        return;
    }

    std::string folder;
    ASSERT_NO_FATAL_FAILURE(makeWatchedFolder(folder));

    auto recorder = std::make_shared<WatchRecorder>();
    FileSystem::Watch watch;
    ASSERT_NO_FATAL_FAILURE(startWatch(folder, recorder, Concurrency::ExecutionType::AnyThread, watch));

    const std::string filePath = pathOf("watched/a.txt");

    size_t mark = recorder->count();
    auto created = fileSystem().writeFile(filePath, bytesOf("one"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(created));
    EXPECT_TRUE(sawChange(*recorder, mark, FileSystem::WatchEventKind::Created, filePath, false));

    // Trailing events of the create land before the mark, so only a real modification can satisfy the next wait.
    stayQuiet(false);
    mark = recorder->count();
    // efsw on Windows drops a same-size Modified inside the same second, so the rewrite changes the size.
    auto modified = fileSystem().writeFile(filePath, bytesOf("twotwo"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(modified));
    EXPECT_TRUE(sawChange(*recorder, mark, FileSystem::WatchEventKind::Modified, filePath, false));

    stayQuiet(false);
    mark = recorder->count();
    auto removed = fileSystem().removeFile(filePath);
    ASSERT_NO_FATAL_FAILURE(expectComplete(removed));
    EXPECT_TRUE(sawChange(*recorder, mark, FileSystem::WatchEventKind::Deleted, filePath, false));
}

TEST_P(BackendConformance, WatchSeesRename) {
    if (lacksWatch() || lacksWrite() || lacksRename() || lacksCreateFolder()) {
        return;
    }

    std::string folder;
    ASSERT_NO_FATAL_FAILURE(makeWatchedFolder(folder));

    const std::string fromPath = pathOf("watched/a.txt");
    const std::string toPath = pathOf("watched/b.txt");

    auto written = fileSystem().writeFile(fromPath, bytesOf("rename me"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(written));

    auto recorder = std::make_shared<WatchRecorder>();
    FileSystem::Watch watch;
    ASSERT_NO_FATAL_FAILURE(startWatch(folder, recorder, Concurrency::ExecutionType::AnyThread, watch));

    auto renamed = fileSystem().rename(fromPath, toPath);
    ASSERT_NO_FATAL_FAILURE(expectComplete(renamed));

    const auto timeout = std::chrono::duration_cast<std::chrono::milliseconds>(WAIT_TIMEOUT);

    if (GetParam().exactWatchEvents) {
        EXPECT_TRUE(waitForWatchEvent(*_environment, *recorder,
                                      isEvent(FileSystem::WatchEventKind::Renamed, toPath, fromPath), timeout, false));
        return;
    }

    auto isRenameOrCreate = [&toPath, &fromPath](const FileSystem::WatchEvent& event) {
        if (event.path != toPath) {
            return false;
        }

        if (event.kind == FileSystem::WatchEventKind::Created) {
            return true;
        }

        return event.kind == FileSystem::WatchEventKind::Renamed && event.oldPath == fromPath;
    };
    EXPECT_TRUE(waitForWatchEvent(*_environment, *recorder, isRenameOrCreate, timeout, false));
}

TEST_P(BackendConformance, WatchSeesChangesInSubfolders) {
    if (lacksWatch() || lacksWrite() || lacksCreateFolder()) {
        return;
    }

    std::string folder;
    ASSERT_NO_FATAL_FAILURE(makeWatchedFolder(folder));

    auto subfolder = fileSystem().createFolder(pathOf("watched/sub"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(subfolder));

    auto recorder = std::make_shared<WatchRecorder>();
    FileSystem::Watch watch;
    ASSERT_NO_FATAL_FAILURE(startWatch(folder, recorder, Concurrency::ExecutionType::AnyThread, watch));

    const std::string filePath = pathOf("watched/sub/c.txt");
    auto written = fileSystem().writeFile(filePath, bytesOf("inner"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(written));
    EXPECT_TRUE(sawChange(*recorder, 0, FileSystem::WatchEventKind::Created, filePath, false));
}

TEST_P(BackendConformance, StoppedWatchDeliversNothing) {
    if (lacksWatch() || lacksWrite() || lacksCreateFolder()) {
        return;
    }

    std::string folder;
    ASSERT_NO_FATAL_FAILURE(makeWatchedFolder(folder));

    auto recorder = std::make_shared<WatchRecorder>();
    FileSystem::Watch watch;
    ASSERT_NO_FATAL_FAILURE(startWatch(folder, recorder, Concurrency::ExecutionType::AnyThread, watch));

    const std::string seenPath = pathOf("watched/x.txt");
    auto first = fileSystem().writeFile(seenPath, bytesOf("x"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(first));
    ASSERT_TRUE(sawChange(*recorder, 0, FileSystem::WatchEventKind::Created, seenPath, false));

    watch.stop();

    const std::string unseenPath = pathOf("watched/y.txt");
    auto second = fileSystem().writeFile(unseenPath, bytesOf("y"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(second));

    stayQuiet(false);
    EXPECT_FALSE(namesPath(*recorder, unseenPath));
}

TEST_P(BackendConformance, DroppingEveryWatchCopyStopsIt) {
    if (lacksWatch() || lacksWrite() || lacksCreateFolder()) {
        return;
    }

    std::string folder;
    ASSERT_NO_FATAL_FAILURE(makeWatchedFolder(folder));

    auto recorder = std::make_shared<WatchRecorder>();
    const std::string seenPath = pathOf("watched/x.txt");

    {
        auto operation = fileSystem().watchDirectory(folder, recordingCallback(recorder));
        ASSERT_NO_FATAL_FAILURE(expectComplete(operation));
        FileSystem::Watch watch = operation.value();

        auto first = fileSystem().writeFile(seenPath, bytesOf("x"));
        ASSERT_NO_FATAL_FAILURE(expectComplete(first));
        ASSERT_TRUE(sawChange(*recorder, 0, FileSystem::WatchEventKind::Created, seenPath, false));
    }

    const std::string unseenPath = pathOf("watched/z.txt");
    auto second = fileSystem().writeFile(unseenPath, bytesOf("z"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(second));

    stayQuiet(false);
    EXPECT_FALSE(namesPath(*recorder, unseenPath));
}

TEST_P(BackendConformance, WatchCallbackRunsOnTheMainThreadWhenPumped) {
    if (lacksWatch() || lacksWrite() || lacksCreateFolder()) {
        return;
    }

    std::string folder;
    ASSERT_NO_FATAL_FAILURE(makeWatchedFolder(folder));

    auto recorder = std::make_shared<WatchRecorder>();
    FileSystem::Watch watch;
    ASSERT_NO_FATAL_FAILURE(startWatch(folder, recorder, Concurrency::ExecutionType::MainThread, watch));

    const std::string filePath = pathOf("watched/m.txt");
    auto written = fileSystem().writeFile(filePath, bytesOf("main"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(written));

    EXPECT_EQ(recorder->count(), 0u);
    ASSERT_TRUE(sawChange(*recorder, 0, FileSystem::WatchEventKind::Created, filePath, true));

    const std::vector<std::thread::id> threads = recorder->threads();
    ASSERT_FALSE(threads.empty());

    for (const std::thread::id& recordedThread : threads) {
        EXPECT_EQ(recordedThread, std::this_thread::get_id());
    }
}

TEST_P(BackendConformance, WatchOfAMissingFolderIsFileNotFound) {
    if (lacksWatch()) {
        return;
    }

    auto operation = fileSystem().watchDirectory(pathOf("no-such-folder"), [](const FileSystem::WatchEvent&) {});
    expectFailure(operation, FileSystem::FileError::FileNotFound);
}

TEST_P(BackendConformance, WatchOfAFileIsInvalidPath) {
    if (lacksWatch()) {
        return;
    }

    auto operation = fileSystem().watchDirectory(pathOf("hello.txt"), [](const FileSystem::WatchEvent&) {});
    expectFailure(operation, FileSystem::FileError::InvalidPath);
}

TEST_P(BackendConformance, EmptyWatchCallbackFailsAtOnce) {
    if (lacksWatch()) {
        return;
    }

    expectFailsAtOnce(fileSystem().watchDirectory(_base, FileSystem::WatchCallback{}),
                      FileSystem::FileError::InvalidPath);
}

TEST_P(BackendConformance, WatchOverflowDeliversRescanFirst) {
    if (lacksWatch() || lacksWrite() || lacksCreateFolder()) {
        return;
    }

    if (!GetParam().exactWatchEvents) {
        GTEST_SKIP() << "needs exact event delivery";
    }

    std::string folder;
    ASSERT_NO_FATAL_FAILURE(makeWatchedFolder(folder));

    auto recorder = std::make_shared<WatchRecorder>();
    FileSystem::Watch watch;
    ASSERT_NO_FATAL_FAILURE(startWatch(folder, recorder, Concurrency::ExecutionType::MainThread, watch));

    // The first BUFFER_CAPACITY + 1 are awaited in turn, so file-0000 is surely in the dropped backlog.
    const size_t orderedCount = FileSystem::Watch::BUFFER_CAPACITY + 1;
    const size_t fileCount = FileSystem::Watch::BUFFER_CAPACITY + 10;

    for (size_t index = 0; index < orderedCount; ++index) {
        auto ordered = fileSystem().writeFile(pathOf(std::format("watched/file-{:04}.bin", index)), bytesOf("x"));
        ASSERT_NO_FATAL_FAILURE(expectComplete(ordered));
    }

    std::vector<FileSystem::FileOperation<uint64_t>> writes;
    writes.reserve(fileCount - orderedCount);

    for (size_t index = orderedCount; index < fileCount; ++index) {
        writes.push_back(fileSystem().writeFile(pathOf(std::format("watched/file-{:04}.bin", index)), bytesOf("x")));
    }

    for (const auto& write : writes) {
        ASSERT_NO_FATAL_FAILURE(expectComplete(write));
    }

    const std::string afterPath = pathOf("watched/after.txt");
    auto after = fileSystem().writeFile(afterPath, bytesOf("after"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(after));

    const auto deadline = std::chrono::steady_clock::now() + WAIT_TIMEOUT;

    while (recorder->count() < 11 && std::chrono::steady_clock::now() < deadline) {
        _environment->pumpMainThread();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    stayQuiet(true);

    const std::vector<FileSystem::WatchEvent> events = recorder->events();
    ASSERT_EQ(events.size(), 11u);

    EXPECT_EQ(events.front().kind, FileSystem::WatchEventKind::Rescan);
    EXPECT_EQ(events.front().path, pathOf("watched"));
    EXPECT_TRUE(events.front().oldPath.empty());

    EXPECT_EQ(events.back().kind, FileSystem::WatchEventKind::Created);
    EXPECT_EQ(events.back().path, afterPath);

    EXPECT_FALSE(namesPath(*recorder, pathOf("watched/file-0000.bin")));
}

TEST_P(BackendConformance, WatchDeliversEventsInOrderOneCallbackAtATime) {
    if (lacksWatch() || lacksWrite() || lacksRename() || lacksRemove() || lacksCreateFolder()) {
        return;
    }

    if (!GetParam().exactWatchEvents) {
        GTEST_SKIP() << "needs exact event delivery";
    }

    std::string folder;
    ASSERT_NO_FATAL_FAILURE(makeWatchedFolder(folder));

    auto recorder = std::make_shared<WatchRecorder>();
    FileSystem::Watch watch;
    ASSERT_NO_FATAL_FAILURE(startWatch(folder, recorder, Concurrency::ExecutionType::AnyThread, watch));

    const std::string pathA = pathOf("watched/a.txt");
    const std::string pathB = pathOf("watched/b.txt");
    const std::string pathD = pathOf("watched/d");
    const std::string pathE = pathOf("watched/d/e.txt");

    std::vector<FileSystem::WatchEvent> expected;
    expected.push_back(FileSystem::WatchEvent{FileSystem::WatchEventKind::Created, pathA, {}});
    expected.push_back(FileSystem::WatchEvent{FileSystem::WatchEventKind::Modified, pathA, {}});
    expected.push_back(FileSystem::WatchEvent{FileSystem::WatchEventKind::Renamed, pathB, pathA});
    expected.push_back(FileSystem::WatchEvent{FileSystem::WatchEventKind::Deleted, pathB, {}});
    expected.push_back(FileSystem::WatchEvent{FileSystem::WatchEventKind::Created, pathD, {}});
    expected.push_back(FileSystem::WatchEvent{FileSystem::WatchEventKind::Created, pathE, {}});

    auto firstWrite = fileSystem().writeFile(pathA, bytesOf("one"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(firstWrite));

    auto secondWrite = fileSystem().writeFile(pathA, bytesOf("two"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(secondWrite));

    auto renamed = fileSystem().rename(pathA, pathB);
    ASSERT_NO_FATAL_FAILURE(expectComplete(renamed));

    auto removed = fileSystem().removeFile(pathB);
    ASSERT_NO_FATAL_FAILURE(expectComplete(removed));

    auto folderCreated = fileSystem().createFolder(pathD);
    ASSERT_NO_FATAL_FAILURE(expectComplete(folderCreated));

    auto innerWrite = fileSystem().writeFile(pathE, bytesOf("inner"));
    ASSERT_NO_FATAL_FAILURE(expectComplete(innerWrite));

    for (size_t index = 0; index < 200; ++index) {
        const std::string manyPath = pathOf(std::format("watched/f-{:03}.txt", index));
        auto manyWrite = fileSystem().writeFile(manyPath, bytesOf("f"));
        ASSERT_NO_FATAL_FAILURE(expectComplete(manyWrite));
        expected.push_back(FileSystem::WatchEvent{FileSystem::WatchEventKind::Created, manyPath, {}});
    }

    const auto deadline = std::chrono::steady_clock::now() + WAIT_TIMEOUT;

    while (recorder->count() < expected.size() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    stayQuiet(false);

    const std::vector<FileSystem::WatchEvent> events = recorder->events();
    ASSERT_EQ(events.size(), expected.size());

    for (size_t index = 0; index < expected.size(); ++index) {
        EXPECT_EQ(events[index].kind, expected[index].kind) << "event " << index;
        EXPECT_EQ(events[index].path, expected[index].path) << "event " << index;
        EXPECT_EQ(events[index].oldPath, expected[index].oldPath) << "event " << index;
    }

    EXPECT_EQ(recorder->maxConcurrent(), 1u);
}

}  // namespace EntropyEngine::Core::Testing
