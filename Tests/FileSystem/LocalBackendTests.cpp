/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file LocalBackendTests.cpp
 * @brief LocalBackend tests through FileSystemService: paths, containment, files open elsewhere
 */

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include "FileSystem/IBackend.h"
#include "FileSystem/LocalBackend.h"
#include "FileSystemConformance.h"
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
#include <fcntl.h>
#include <unistd.h>
#endif

using namespace EntropyEngine::Core;
using namespace EntropyEngine::Core::Concurrency;
using namespace EntropyEngine::Core::FileSystem;
using namespace EntropyEngine::Core::Testing;

namespace {

constexpr auto LOCAL_WAIT_TIMEOUT = std::chrono::seconds(10);

/// A read-only handle on a file that stays open while the service changes it.
class OpenElsewhere {
public:
    explicit OpenElsewhere(const std::filesystem::path& path) {
#if defined(_WIN32)
        _handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
#else
        _descriptor = ::open(path.c_str(), O_RDONLY);
#endif
    }

    ~OpenElsewhere() {
        close();
    }

    OpenElsewhere(const OpenElsewhere&) = delete;
    OpenElsewhere& operator=(const OpenElsewhere&) = delete;

    bool valid() const {
#if defined(_WIN32)
        return _handle != INVALID_HANDLE_VALUE;
#else
        return _descriptor >= 0;
#endif
    }

    std::string readAll() {
        std::string content;

        if (!valid()) {
            return content;
        }

        char buffer[4096];

#if defined(_WIN32)
        SetFilePointer(_handle, 0, nullptr, FILE_BEGIN);

        while (true) {
            DWORD bytesRead = 0;

            if (!ReadFile(_handle, buffer, static_cast<DWORD>(sizeof(buffer)), &bytesRead, nullptr) ||
                bytesRead == 0) {
                break;
            }

            content.append(buffer, bytesRead);
        }
#else
        off_t offset = 0;

        while (true) {
            const ssize_t bytesRead = ::pread(_descriptor, buffer, sizeof(buffer), offset);

            if (bytesRead <= 0) {
                break;
            }

            content.append(buffer, static_cast<size_t>(bytesRead));
            offset += bytesRead;
        }
#endif

        return content;
    }

    void close() {
#if defined(_WIN32)
        if (_handle != INVALID_HANDLE_VALUE) {
            CloseHandle(_handle);
            _handle = INVALID_HANDLE_VALUE;
        }
#else
        if (_descriptor >= 0) {
            ::close(_descriptor);
            _descriptor = -1;
        }
#endif
    }

private:
#if defined(_WIN32)
    HANDLE _handle = INVALID_HANDLE_VALUE;
#else
    int _descriptor = -1;
#endif
};

/// Removes a tree whose paths pass the Windows 260-character limit.
class LongTreeCleanup {
public:
    explicit LongTreeCleanup(std::filesystem::path top) : _top(std::move(top)) {}

    ~LongTreeCleanup() {
        std::error_code errorCode;
        std::filesystem::path target = std::filesystem::absolute(_top, errorCode);

#if defined(_WIN32)
        target.make_preferred();
        target = std::filesystem::path(L"\\\\?\\" + target.native());
#endif

        std::filesystem::remove_all(target, errorCode);
    }

    LongTreeCleanup(const LongTreeCleanup&) = delete;
    LongTreeCleanup& operator=(const LongTreeCleanup&) = delete;

private:
    std::filesystem::path _top;
};

/// Removes a link without touching its target.
class LinkCleanup {
public:
    explicit LinkCleanup(std::filesystem::path link) : _link(std::move(link)) {}

    ~LinkCleanup() {
        std::error_code errorCode;
        std::filesystem::remove(_link, errorCode);
    }

    LinkCleanup(const LinkCleanup&) = delete;
    LinkCleanup& operator=(const LinkCleanup&) = delete;

private:
    std::filesystem::path _link;
};

class LocalBackendTest : public ::testing::Test {
protected:
    FileSystemService& fileSystem() {
        return _environment.fileSystem();
    }

    std::string pathIn(std::string_view relative) const {
        return _folder.utf8() + '/' + std::string(relative);
    }

    template <typename T>
    void expectComplete(const FileOperation<T>& operation) {
        ASSERT_TRUE(operation.wait(LOCAL_WAIT_TIMEOUT));
        EXPECT_EQ(operation.status(), OperationStatus::Complete) << operation.error().message;
    }

    template <typename T>
    void expectFailure(const FileOperation<T>& operation, FileError code) {
        ASSERT_TRUE(operation.wait(LOCAL_WAIT_TIMEOUT));
        EXPECT_EQ(operation.status(), OperationStatus::Failed);
        EXPECT_EQ(operation.error().code, code) << operation.error().message;
    }

    void writeText(const std::string& path, std::string_view text) {
        FileOperation<uint64_t> operation = fileSystem().writeFile(path, bytesOf(text));
        expectComplete(operation);
    }

    std::string readText(const std::string& path) {
        FileOperation<std::vector<uint8_t>> operation = fileSystem().readFile(path);

        if (!operation.wait(LOCAL_WAIT_TIMEOUT)) {
            ADD_FAILURE() << "readFile timed out: " << path;
            return {};
        }

        if (operation.status() != OperationStatus::Complete) {
            ADD_FAILURE() << "readFile failed: " << path << ": " << operation.error().message;
            return {};
        }

        std::vector<uint8_t> bytes = operation.value();
        return std::string(bytes.begin(), bytes.end());
    }

    std::vector<std::string> folderNames() const {
        std::vector<std::string> names;
        std::error_code errorCode;

        for (const auto& entry : std::filesystem::directory_iterator(_folder.path(), errorCode)) {
            names.push_back(entry.path().filename().string());
        }

        std::sort(names.begin(), names.end());
        return names;
    }

    BackendRequest registerRooted(const std::string& scheme, const std::string& root) {
        RefObject<LocalBackend> backend = makeRef<LocalBackend>(LocalBackend::Config{root});
        return fileSystem().registerHandler(scheme, makeRef<LocalBackendHandler>(backend));
    }

    ScopedTempFolder _folder;
    FileSystemTestEnvironment _environment;
};

TEST_F(LocalBackendTest, SchemeLessAbsolutePathsUseTheFileHandler) {
    const std::string path = pathIn("a.bin");

    writeText(path, "scheme-less");
    EXPECT_EQ(readText(path), "scheme-less");
    EXPECT_EQ(readText("file://" + path), "scheme-less");

#if defined(_WIN32)
    EXPECT_EQ(readText("file:///" + path), "scheme-less");
#endif

    BackendRequest request = fileSystem().requestBackend(path);
    ASSERT_NE(request.backend.get(), nullptr) << request.error.message;
    EXPECT_EQ(request.backend->type(), "local");
}

TEST_F(LocalBackendTest, RelativePathsResolveAgainstTheWorkingDirectory) {
    ScopedTempFolder local(std::filesystem::current_path());
    const std::string relative = local.name() + "/rel.bin";

    writeText(relative, "relative");

    std::error_code errorCode;
    const std::filesystem::path onDisk = std::filesystem::current_path() / pathFromUtf8(local.name()) / "rel.bin";
    EXPECT_TRUE(std::filesystem::exists(onDisk, errorCode));
    EXPECT_EQ(readText(relative), "relative");
}

TEST_F(LocalBackendTest, NonAsciiNamesReachTheDiskAsUtf8) {
    const std::string name = unicodeWriteName();

    writeText(pathIn(name), "unicode");

    std::error_code errorCode;
    EXPECT_TRUE(std::filesystem::exists(_folder.path() / pathFromUtf8(name), errorCode));

    FileOperation<ListPage> listing = fileSystem().list(_folder.utf8());
    expectComplete(listing);

    ListPage page = listing.value();
    ASSERT_EQ(page.entries.size(), 1u);
    EXPECT_EQ(page.entries[0].name, name);
}

TEST_F(LocalBackendTest, PathsLongerThan260CharactersWork) {
    std::string relativeParent;

    for (int index = 0; index < 6; ++index) {
        if (!relativeParent.empty()) {
            relativeParent += '/';
        }

        relativeParent += std::string(60, static_cast<char>('a' + index));
    }

    const std::string parentPath = pathIn(relativeParent);
    const std::string filePath = parentPath + "/long.bin";
    ASSERT_GT(filePath.size(), 300u);

    LongTreeCleanup cleanup(_folder.path() / pathFromUtf8(std::string(60, 'a')));

    FileOperation<Done> created = fileSystem().createFolder(parentPath);
    expectComplete(created);

    writeText(filePath, "long path");
    EXPECT_EQ(readText(filePath), "long path");

    FileOperation<Metadata> metadata = fileSystem().getMetadata(filePath);
    expectComplete(metadata);
    EXPECT_EQ(metadata.value().size, 9u);

    FileOperation<ListPage> listing = fileSystem().list(parentPath);
    expectComplete(listing);

    ListPage page = listing.value();
    ASSERT_EQ(page.entries.size(), 1u);
    EXPECT_EQ(page.entries[0].name, "long.bin");

    FileOperation<Done> removed = fileSystem().removeFile(filePath);
    expectComplete(removed);
}

TEST_F(LocalBackendTest, RootedBackendRefusesEscapes) {
    std::error_code errorCode;
    const std::filesystem::path rootPath = _folder.path() / "root";
    std::filesystem::create_directories(rootPath, errorCode);
    ASSERT_FALSE(errorCode) << errorCode.message();

    BackendRequest registered = registerRooted("rooted", _folder.utf8() + "/root");
    ASSERT_EQ(registered.error.code, FileError::None) << registered.error.message;

    std::vector<std::string> escapes = {"rooted://../outside.bin", "rooted://a/../../outside.bin"};

#if defined(_WIN32)
    escapes.push_back("rooted://C:/x.bin");
    escapes.push_back("rooted://x.bin:stream");
    escapes.push_back("rooted://..\\outside.bin");
#endif

    for (const std::string& escape : escapes) {
        FileOperation<uint64_t> write = fileSystem().writeFile(escape, bytesOf("escape"));
        expectFailure(write, FileError::InvalidPath);
    }

    FileOperation<std::vector<uint8_t>> read = fileSystem().readFile("rooted://../x");
    expectFailure(read, FileError::InvalidPath);

    EXPECT_FALSE(std::filesystem::exists(_folder.path() / "outside.bin", errorCode));

    FileOperation<uint64_t> inside = fileSystem().writeFile("rooted:///inside.bin", bytesOf("inside"));
    expectComplete(inside);
    EXPECT_TRUE(std::filesystem::exists(rootPath / "inside.bin", errorCode));
    EXPECT_EQ(readText("rooted://inside.bin"), "inside");
}

TEST_F(LocalBackendTest, RootedBackendRefusesEscapingLinks) {
    std::error_code errorCode;
    const std::filesystem::path rootPath = _folder.path() / "root";
    const std::filesystem::path outsidePath = _folder.path() / "outside";
    const std::filesystem::path linkPath = rootPath / "link";
    std::filesystem::create_directories(rootPath, errorCode);
    std::filesystem::create_directories(outsidePath, errorCode);

    {
        std::ofstream secret(outsidePath / "secret.txt", std::ios::binary);
        secret << "secret";
    }

    LinkCleanup linkCleanup(linkPath);

#if defined(_WIN32)
    const std::wstring command = L"\"mklink /J \"" + linkPath.wstring() + L"\" \"" + outsidePath.wstring() +
                                 L"\" > nul 2>&1\"";
    _wsystem(command.c_str());
#else
    std::filesystem::create_directory_symlink(outsidePath, linkPath, errorCode);
#endif

    if (!std::filesystem::exists(linkPath / "secret.txt", errorCode)) {
        GTEST_SKIP() << "the platform refused to create a directory link";
    }

    BackendRequest registered = registerRooted("rooted", _folder.utf8() + "/root");
    ASSERT_EQ(registered.error.code, FileError::None) << registered.error.message;

    FileOperation<std::vector<uint8_t>> read = fileSystem().readFile("rooted://link/secret.txt");
    expectFailure(read, FileError::InvalidPath);

    FileOperation<ListPage> listing = fileSystem().list("rooted://link");
    expectFailure(listing, FileError::InvalidPath);

    FileOperation<uint64_t> write = fileSystem().writeFile("rooted://link/new.bin", bytesOf("new"));
    expectFailure(write, FileError::InvalidPath);

    EXPECT_FALSE(std::filesystem::exists(outsidePath / "new.bin", errorCode));
}

TEST_F(LocalBackendTest, RootedBackendWithMissingRootFailsAtOnce) {
    const std::string missingRoot = _folder.utf8() + "/missing";

    RefObject<LocalBackend> backend = makeRef<LocalBackend>(LocalBackend::Config{missingRoot});
    EXPECT_TRUE(backend->rooted());
    EXPECT_EQ(backend->creationError().code, FileError::FileNotFound);

    BackendRequest registered = registerRooted("broken", missingRoot);
    EXPECT_EQ(registered.error.code, FileError::None);

    FileOperation<std::vector<uint8_t>> read = fileSystem().readFile("broken://x");
    ASSERT_EQ(read.status(), OperationStatus::Failed);
    EXPECT_EQ(read.error().code, FileError::FileNotFound);

    BackendRequest request = fileSystem().requestBackend("broken://x");
    EXPECT_EQ(request.backend.get(), nullptr);
    EXPECT_EQ(request.error.code, FileError::FileNotFound);
}

TEST_F(LocalBackendTest, DeleteOfAFileOpenElsewhere) {
    const std::string path = pathIn("open-delete.bin");
    writeText(path, "old bytes");

    OpenElsewhere opened(_folder.path() / "open-delete.bin");
    ASSERT_TRUE(opened.valid());

    FileOperation<Done> removed = fileSystem().removeFile(path);
    expectComplete(removed);

    FileOperation<Metadata> metadata = fileSystem().getMetadata(path);
    expectFailure(metadata, FileError::FileNotFound);

    EXPECT_EQ(opened.readAll(), "old bytes");
    opened.close();
}

TEST_F(LocalBackendTest, OverwriteOfAFileOpenElsewhere) {
    const std::string path = pathIn("open-overwrite.bin");
    writeText(path, "old bytes");

    OpenElsewhere opened(_folder.path() / "open-overwrite.bin");
    ASSERT_TRUE(opened.valid());

    FileOperation<uint64_t> written = fileSystem().writeFile(path, bytesOf("new"));
    expectComplete(written);
    EXPECT_EQ(readText(path), "new");
    EXPECT_EQ(opened.readAll(), "new");
    opened.close();
}

TEST_F(LocalBackendTest, RenameOfAFileOpenElsewhere) {
    const std::string fromPath = pathIn("open-from.bin");
    const std::string toPath = pathIn("open-to.bin");
    writeText(fromPath, "moving");

    OpenElsewhere opened(_folder.path() / "open-from.bin");
    ASSERT_TRUE(opened.valid());

    FileOperation<Done> renamed = fileSystem().rename(fromPath, toPath);
    expectComplete(renamed);

    FileOperation<Metadata> oldMetadata = fileSystem().getMetadata(fromPath);
    expectFailure(oldMetadata, FileError::FileNotFound);
    EXPECT_EQ(readText(toPath), "moving");
    opened.close();
}

TEST_F(LocalBackendTest, CaseOnlyRenameCompletes) {
    writeText(pathIn("Case.txt"), "case");

#if defined(__linux__)
    const bool caseInsensitive = std::filesystem::exists(_folder.path() / "case.txt");
#endif
    FileOperation<Done> renamed = fileSystem().rename(pathIn("Case.txt"), pathIn("case.txt"));
    std::string expectedName = "case.txt";

#if defined(__linux__)
    ASSERT_TRUE(renamed.wait(LOCAL_WAIT_TIMEOUT));

    if (caseInsensitive && renamed.status() == OperationStatus::Failed) {
        EXPECT_EQ(renamed.error().code, FileError::Unsupported) << renamed.error().message;
        expectedName = "Case.txt";
    } else
#endif
    {
        expectComplete(renamed);
    }

    FileOperation<ListPage> listing = fileSystem().list(_folder.utf8());
    expectComplete(listing);

    ListPage page = listing.value();
    ASSERT_EQ(page.entries.size(), 1u);
    EXPECT_EQ(page.entries[0].name, expectedName);
    EXPECT_EQ(readText(pathIn("case.txt")), "case");
}

TEST_F(LocalBackendTest, CancelledCopyLeavesNoTempAndNoDestination) {
    const std::string fromPath = pathIn("copy-source.bin");
    const std::string toPath = pathIn("copy-destination.bin");

    FileOperation<uint64_t> written = fileSystem().writeFile(fromPath, std::vector<uint8_t>(size_t{16} << 20, 0x5A));
    expectComplete(written);

    RefObject<LocalBackend> backend = makeRef<LocalBackend>();
    auto done = std::make_shared<OperationState<Done, FileErrorInfo>>(OperationHooks{});
    ASSERT_TRUE(done->tryClaim());
    done->requestCancel();

    backend->copy(fromPath, toPath, done);

    ASSERT_TRUE(done->wait(LOCAL_WAIT_TIMEOUT));
    EXPECT_EQ(done->status(), OperationStatus::Cancelled);

    std::error_code errorCode;
    EXPECT_FALSE(std::filesystem::exists(_folder.path() / "copy-destination.bin", errorCode));

    size_t entryCount = 0;

    for (const auto& entry : std::filesystem::directory_iterator(_folder.path(), errorCode)) {
        EXPECT_EQ(entry.path().filename().string(), "copy-source.bin");
        ++entryCount;
    }

    EXPECT_EQ(entryCount, 1u);
}

TEST_F(LocalBackendTest, ReplaceOfAFileOpenElsewhere) {
    const std::string path = pathIn("open-replace.bin");
    writeText(path, "old bytes");

    OpenElsewhere opened(_folder.path() / "open-replace.bin");
    ASSERT_TRUE(opened.valid());

    std::vector<BatchItem> items;
    items.push_back(BatchItem{path, bytesOf("new")});

    FileOperation<BatchResult> batch = fileSystem().writeBatch(std::move(items));
    expectComplete(batch);

    BatchResult result = batch.value();
    ASSERT_EQ(result.perFile.size(), 1u);
    EXPECT_EQ(result.perFile[0].code, FileError::None) << result.perFile[0].message;
    EXPECT_EQ(readText(path), "new");
    EXPECT_EQ(opened.readAll(), "old bytes");
    opened.close();
}

TEST_F(LocalBackendTest, TempCleanupAfterFailedReplace) {
    const std::string path = pathIn("locked.bin");
    writeText(path, "old bytes");

    MetadataUpdate lock;
    lock.readOnly = true;

    FileOperation<Done> locked = fileSystem().setMetadata(path, lock);
    expectComplete(locked);

    std::vector<BatchItem> items;
    items.push_back(BatchItem{path, bytesOf("new")});

    FileOperation<BatchResult> batch = fileSystem().writeBatch(std::move(items));
    expectComplete(batch);

    BatchResult result = batch.value();

    MetadataUpdate unlock;
    unlock.readOnly = false;

    FileOperation<Done> unlocked = fileSystem().setMetadata(path, unlock);
    expectComplete(unlocked);

    ASSERT_EQ(result.perFile.size(), 1u);
    EXPECT_EQ(result.perFile[0].code, FileError::AccessDenied) << result.perFile[0].message;

    const std::vector<std::string> expectedNames = {"locked.bin"};
    EXPECT_EQ(folderNames(), expectedNames);
    EXPECT_EQ(readText(path), "old bytes");
}

TEST_F(LocalBackendTest, CancelledReplaceLeavesNoTemp) {
    const std::string path = pathIn("replace-target.bin");
    writeText(path, "old bytes");

    RefObject<LocalBackend> backend = makeRef<LocalBackend>();
    auto done = std::make_shared<OperationState<ChangeStamp, FileErrorInfo>>(OperationHooks{});
    ASSERT_TRUE(done->tryClaim());
    done->requestCancel();

    backend->replaceFile(path, std::vector<uint8_t>(size_t{16} << 20, 0x5A), WriteOptions{}, std::nullopt, done);

    ASSERT_TRUE(done->wait(LOCAL_WAIT_TIMEOUT));
    EXPECT_EQ(done->status(), OperationStatus::Cancelled);

    const std::vector<std::string> expectedNames = {"replace-target.bin"};
    EXPECT_EQ(folderNames(), expectedNames);
    EXPECT_EQ(readText(path), "old bytes");
}

TEST_F(LocalBackendTest, UnfinishedBackendWriteStreamRemovesItsTemp) {
    const std::string path = pathIn("stream-target.bin");
    writeText(path, "old bytes");

    RefObject<LocalBackend> backend = makeRef<LocalBackend>();
    auto opened = std::make_shared<OperationState<std::shared_ptr<IWriteStream>, FileErrorInfo>>(OperationHooks{});
    backend->openWrite(path, WriteOptions{}, opened);

    ASSERT_TRUE(opened->wait(LOCAL_WAIT_TIMEOUT));
    ASSERT_EQ(opened->status(), OperationStatus::Complete) << opened->error().message;

    std::shared_ptr<IWriteStream> stream = opened->value();
    ASSERT_NE(stream, nullptr);

    auto written = std::make_shared<OperationState<uint64_t, FileErrorInfo>>(OperationHooks{});
    stream->write(bytesOf("partial"), written);

    ASSERT_TRUE(written->wait(LOCAL_WAIT_TIMEOUT));
    EXPECT_EQ(written->status(), OperationStatus::Complete) << written->error().message;
    EXPECT_EQ(folderNames().size(), 2u);

    stream.reset();
    opened.reset();

    const auto deadline = std::chrono::steady_clock::now() + LOCAL_WAIT_TIMEOUT;

    while (folderNames().size() > 1u && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    const std::vector<std::string> expectedNames = {"stream-target.bin"};
    EXPECT_EQ(folderNames(), expectedNames);
    EXPECT_EQ(readText(path), "old bytes");
}

TEST_F(LocalBackendTest, EditThroughAFileLinkComparesTheTargetStamp) {
    std::error_code errorCode;
    const std::filesystem::path targetPath = _folder.path() / "link-target.txt";
    const std::filesystem::path linkPath = _folder.path() / "link.txt";

    {
        std::ofstream target(targetPath, std::ios::binary);
        target << "target";
    }

    LinkCleanup linkCleanup(linkPath);
    std::filesystem::create_symlink(targetPath, linkPath, errorCode);

    if (errorCode) {
        GTEST_SKIP() << "the platform refused to create a file link";
    }

    FileOperation<ChangeStamp> edit = fileSystem().editFile(pathIn("link.txt"), [](std::vector<uint8_t>& content) {
        content.push_back('!');
        return true;
    });
    expectComplete(edit);
    EXPECT_EQ(readText(pathIn("link.txt")), "target!");
}

TEST_F(LocalBackendTest, StopAbortsAnOpenWriteStreamAndRemovesItsTemp) {
    const std::string path = pathIn("stopped-target.bin");
    writeText(path, "old bytes");

    FileOperation<WriteStream> opened = fileSystem().openWrite(path);
    expectComplete(opened);
    ASSERT_EQ(opened.status(), OperationStatus::Complete);

    WriteStream stream = opened.value();
    FileOperation<uint64_t> written = stream.write(bytesOf("partial"));
    expectComplete(written);
    EXPECT_EQ(folderNames().size(), 2u);

    fileSystem().stop();
    fileSystem().start();

    const std::vector<std::string> expectedNames = {"stopped-target.bin"};
    EXPECT_EQ(folderNames(), expectedNames);
    EXPECT_EQ(readText(path), "old bytes");
}

TEST_F(LocalBackendTest, RootedWriteStreamRefusesEscapes) {
    std::error_code errorCode;
    const std::filesystem::path rootPath = _folder.path() / "root";
    std::filesystem::create_directories(rootPath, errorCode);
    ASSERT_FALSE(errorCode) << errorCode.message();

    BackendRequest registered = registerRooted("rooted", _folder.utf8() + "/root");
    ASSERT_EQ(registered.error.code, FileError::None) << registered.error.message;

    std::vector<std::string> escapes = {"rooted://../out.bin", "rooted://a/../../out.bin"};

#if defined(_WIN32)
    escapes.push_back("rooted://C:/x.bin");
    escapes.push_back("rooted://x.bin:stream");
    escapes.push_back("rooted://..\\out.bin");
#endif

    for (const std::string& escape : escapes) {
        FileOperation<WriteStream> stream = fileSystem().openWrite(escape);
        expectFailure(stream, FileError::InvalidPath);
    }

    EXPECT_FALSE(std::filesystem::exists(_folder.path() / "out.bin", errorCode));
}

TEST_F(LocalBackendTest, NormalizeKeyIsLexical) {
    RefObject<LocalBackend> backend = makeRef<LocalBackend>();

    EXPECT_EQ(backend->normalizeKey("a/./b/../c"), backend->normalizeKey("a/c"));

#if defined(_WIN32)
    EXPECT_EQ(backend->normalizeKey("C:\\X\\y"), backend->normalizeKey("c:/x/Y"));
    EXPECT_EQ(backend->normalizeKey("/C:/x"), backend->normalizeKey("C:/x"));
#else
    EXPECT_NE(backend->normalizeKey("A"), backend->normalizeKey("a"));
#endif
}

}  // namespace
