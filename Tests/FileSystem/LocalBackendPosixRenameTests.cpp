/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

#include <gtest/gtest.h>

#include <cerrno>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <utility>

#include <fcntl.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "FileSystem/LocalBackend.h"
#include "FileSystemTestHelpers.h"

using namespace EntropyEngine::Core;
using namespace EntropyEngine::Core::Concurrency;
using namespace EntropyEngine::Core::FileSystem;
using namespace EntropyEngine::Core::Testing;

namespace {

// These tests call the synchronous backend directly, so the hook only affects the test's thread. Wrapping both
// primitives makes the regression exercise the old replacing commit as well as the new exclusive commit.
thread_local std::function<void(int, const char*)> beforeRename;

void injectDestination(int directory, const char* path) {
    auto hook = std::exchange(beforeRename, {});

    if (hook) {
        hook(directory, path);
    }
}

class CompetingDestination {
public:
    explicit CompetingDestination(bool folder = false) {
        beforeRename = [this, folder](int directory, const char* path) {
            if (folder) {
                if (::mkdirat(directory, path, 0700) != 0) {
                    error = errno;
                    return;
                }
            } else {
                const int file = ::openat(directory, path, O_WRONLY | O_CREAT | O_EXCL, 0600);

                if (file < 0) {
                    error = errno;
                    return;
                }

                constexpr char CONTENT[] = "competing writer";
                const ssize_t written = ::write(file, CONTENT, sizeof(CONTENT) - 1);

                if (written != static_cast<ssize_t>(sizeof(CONTENT) - 1)) {
                    error = written < 0 ? errno : EIO;
                }

                ::close(file);
            }

            injected = error == 0;
        };
    }

    ~CompetingDestination() {
        beforeRename = {};
    }

    bool injected = false;
    int error = 0;
};

// The same seam for setMetadata: chmod covers path-based changes; descriptor stat also covers O_PATH changes.
thread_local std::function<void()> beforeChmod;

void injectLeafSwap() {
    auto hook = std::exchange(beforeChmod, {});

    if (hook) {
        hook();
    }
}

class SwappedLeaf {
public:
    SwappedLeaf(std::filesystem::path leaf, std::filesystem::path saved, std::filesystem::path target) {
        beforeChmod = [this, leaf = std::move(leaf), saved = std::move(saved), target = std::move(target)]() {
            if (::rename(leaf.c_str(), saved.c_str()) != 0 || ::symlink(target.c_str(), leaf.c_str()) != 0) {
                error = errno;
                return;
            }

            injected = true;
        };
    }

    ~SwappedLeaf() {
        beforeChmod = {};
    }

    bool injected = false;
    int error = 0;
};

std::string readText(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

bool supportsEmptyPathChmod() {
#if defined(__NR_fchmodat2)
    ::syscall(__NR_fchmodat2, -1, "", 0, AT_EMPTY_PATH);
    return errno == EBADF;
#else
    return false;
#endif
}

bool supportsEmptyPathTimes() {
    const struct timespec times[2] = {};
    ::utimensat(-1, "", times, AT_EMPTY_PATH);
    return errno == EBADF;
}

class LocalBackendPosixRenameTest : public ::testing::TestWithParam<bool> {
protected:
    void SetUp() override {
        _backend = makeRef<LocalBackend>(LocalBackend::Config{GetParam() ? _folder.utf8() : std::string()});
        ASSERT_EQ(_backend->creationError().code, FileError::None) << _backend->creationError().message;
    }

    std::string backendPath(const std::string& name) const {
        return GetParam() ? name : _folder.utf8() + '/' + name;
    }

    std::shared_ptr<OperationState<Done, FileErrorInfo>> completion() const {
        return std::make_shared<OperationState<Done, FileErrorInfo>>(OperationHooks{});
    }

    ScopedTempFolder _folder;
    RefObject<LocalBackend> _backend;
};

}  // namespace

extern "C" int __real_renameat(int fromDirectory, const char* from, int toDirectory, const char* to);
extern "C" int __real_renameat2(int fromDirectory, const char* from, int toDirectory, const char* to,
                                unsigned int flags);

extern "C" int __wrap_renameat(int fromDirectory, const char* from, int toDirectory, const char* to) {
    injectDestination(toDirectory, to);
    return __real_renameat(fromDirectory, from, toDirectory, to);
}

extern "C" int __wrap_renameat2(int fromDirectory, const char* from, int toDirectory, const char* to,
                                unsigned int flags) {
    injectDestination(toDirectory, to);
    return __real_renameat2(fromDirectory, from, toDirectory, to, flags);
}

extern "C" int __real_fchmodat(int directory, const char* path, mode_t mode, int flags);
extern "C" int __real_fchmod(int file, mode_t mode);
extern "C" int __real_statx(int directory, const char* path, int flags, unsigned int mask, struct statx* status);

extern "C" int __wrap_statx(int directory, const char* path, int flags, unsigned int mask, struct statx* status) {
    const int result = __real_statx(directory, path, flags, mask, status);

    if (result == 0 && path[0] == '\0' && (flags & AT_EMPTY_PATH) != 0) {
        injectLeafSwap();
    }

    return result;
}

extern "C" int __wrap_fchmodat(int directory, const char* path, mode_t mode, int flags) {
    injectLeafSwap();
    return __real_fchmodat(directory, path, mode, flags);
}

extern "C" int __wrap_fchmod(int file, mode_t mode) {
    injectLeafSwap();
    return __real_fchmod(file, mode);
}

TEST_P(LocalBackendPosixRenameTest, RenamePreservesDestinationCreatedAtCommit) {
    const auto source = _folder.path() / "source.txt";
    const auto destination = _folder.path() / "destination.txt";
    std::ofstream(source) << "source content";
    auto done = completion();
    CompetingDestination race;

    _backend->rename(backendPath("source.txt"), backendPath("destination.txt"), done);

    ASSERT_TRUE(race.injected) << race.error;
    ASSERT_EQ(done->status(), OperationStatus::Failed);
    EXPECT_EQ(done->error().code, FileError::Conflict) << done->error().message;
    EXPECT_EQ(readText(source), "source content");
    EXPECT_EQ(readText(destination), "competing writer");
}

TEST_P(LocalBackendPosixRenameTest, CopyPreservesDestinationCreatedAtCommitAndRemovesTemp) {
    const auto source = _folder.path() / "source.txt";
    const auto destination = _folder.path() / "destination.txt";
    std::ofstream(source) << "source content";
    auto done = completion();
    CompetingDestination race;

    _backend->copy(backendPath("source.txt"), backendPath("destination.txt"), done);

    ASSERT_TRUE(race.injected) << race.error;
    ASSERT_EQ(done->status(), OperationStatus::Failed);
    EXPECT_EQ(done->error().code, FileError::Conflict) << done->error().message;
    EXPECT_EQ(readText(source), "source content");
    EXPECT_EQ(readText(destination), "competing writer");
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(_folder.path()),
                            std::filesystem::directory_iterator()), 2);
}

TEST_P(LocalBackendPosixRenameTest, RenamePreservesEmptyDirectoryCreatedAtCommit) {
    const auto source = _folder.path() / "source";
    const auto destination = _folder.path() / "destination";
    std::filesystem::create_directory(source);
    std::ofstream(source / "child.txt") << "source content";
    auto done = completion();
    CompetingDestination race(true);

    _backend->rename(backendPath("source"), backendPath("destination"), done);

    ASSERT_TRUE(race.injected) << race.error;
    ASSERT_EQ(done->status(), OperationStatus::Failed);
    EXPECT_EQ(done->error().code, FileError::Conflict) << done->error().message;
    EXPECT_EQ(readText(source / "child.txt"), "source content");
    EXPECT_TRUE(std::filesystem::is_empty(destination));
}

TEST_P(LocalBackendPosixRenameTest, RenameOntoSameFileKeepsBothHardLinks) {
    const auto source = _folder.path() / "source.txt";
    const auto destination = _folder.path() / "destination.txt";
    std::ofstream(source) << "source content";
    std::filesystem::create_hard_link(source, destination);
    auto done = completion();

    _backend->rename(backendPath("source.txt"), backendPath("destination.txt"), done);

    ASSERT_EQ(done->status(), OperationStatus::Complete) << done->error().message;
    EXPECT_TRUE(std::filesystem::equivalent(source, destination));
    EXPECT_EQ(readText(source), "source content");
}

TEST_P(LocalBackendPosixRenameTest, RenameDirectoryIntoDescendantRemainsInvalidPath) {
    const auto source = _folder.path() / "source";
    const auto destination = source / "child" / "moved";
    std::filesystem::create_directories(source / "child");
    std::ofstream(source / "content.txt") << "source content";
    auto done = completion();

    _backend->rename(backendPath("source"), backendPath("source/child/moved"), done);

    ASSERT_EQ(done->status(), OperationStatus::Failed);
    EXPECT_EQ(done->error().code, FileError::InvalidPath) << done->error().message;
    EXPECT_TRUE(std::filesystem::is_directory(source / "child"));
    EXPECT_FALSE(std::filesystem::exists(destination));
    EXPECT_EQ(readText(source / "content.txt"), "source content");
}

TEST_P(LocalBackendPosixRenameTest, CaseOnlyRenameNeverReportsUnchangedSpellingAsSuccess) {
    const auto source = _folder.path() / "Case.txt";
    const auto destination = _folder.path() / "case.txt";
    std::ofstream(source) << "source content";

    if (!std::filesystem::exists(destination)) {
        GTEST_SKIP() << "requires a case-insensitive temporary directory";
    }

    auto done = completion();
    _backend->rename(backendPath("Case.txt"), backendPath("case.txt"), done);
    const std::string name = std::filesystem::directory_iterator(_folder.path())->path().filename().string();

    if (done->status() == OperationStatus::Complete) {
        EXPECT_EQ(name, "case.txt");
    } else {
        EXPECT_EQ(done->status(), OperationStatus::Failed);
        EXPECT_EQ(done->error().code, FileError::Unsupported) << done->error().message;
        EXPECT_EQ(name, "Case.txt");
    }

    EXPECT_EQ(readText(source), "source content");
}

TEST_P(LocalBackendPosixRenameTest, RootedSetMetadataNeverFollowsALeafSwappedForALink) {
    if (!GetParam()) {
        GTEST_SKIP() << "unrooted backends follow links by design";
    }

    ScopedTempFolder outsideFolder;
    const auto leaf = _folder.path() / "leaf.txt";
    const auto saved = _folder.path() / "saved.txt";
    const auto outside = outsideFolder.path() / "outside.txt";
    std::ofstream(leaf) << "inside";
    std::ofstream(outside) << "outside";
    ASSERT_EQ(::chmod(outside.c_str(), 0666), 0) << errno;
    MetadataUpdate update;
    update.readOnly = true;
    auto done = completion();
    SwappedLeaf race(leaf, saved, outside);

    _backend->setMetadata(backendPath("leaf.txt"), update, done);

    ASSERT_TRUE(race.injected) << race.error;
    ASSERT_EQ(done->status(), OperationStatus::Complete) << done->error().message;
    struct stat status {};
    ASSERT_EQ(::stat(outside.c_str(), &status), 0) << errno;
    EXPECT_EQ(status.st_mode & 0777, 0666u);
    ASSERT_EQ(::lstat(saved.c_str(), &status), 0) << errno;
    EXPECT_EQ(status.st_mode & 0222, 0u);
}

TEST_P(LocalBackendPosixRenameTest, SetMetadataDoesNotRequireReadPermission) {
    if (::geteuid() == 0) {
        GTEST_SKIP() << "requires a non-root user so mode 0000 denies the read open";
    }

    for (const bool folder : {false, true}) {
        const auto leaf = _folder.path() / (folder ? "owned-folder" : "owned.txt");

        if (folder) {
            std::filesystem::create_directory(leaf);
        } else {
            std::ofstream(leaf) << "owned";
        }

        for (const int fields : {1, 2, 3}) {
            SCOPED_TRACE(::testing::Message() << "folder=" << folder << " fields=" << fields);
            ASSERT_EQ(::chmod(leaf.c_str(), 0000), 0) << errno;
            struct stat before {};
            ASSERT_EQ(::stat(leaf.c_str(), &before), 0) << errno;
            MetadataUpdate update;

            if ((fields & 1) != 0) {
                update.readOnly = false;
            }

            if ((fields & 2) != 0) {
                update.modified = TimePoint(std::chrono::seconds(1234567890));
                update.accessed = TimePoint(std::chrono::seconds(1234567800));
            }

            auto done = completion();
            _backend->setMetadata(backendPath(leaf.filename().string()), update, done);
            struct stat status {};
            const int inspected = ::stat(leaf.c_str(), &status);
            ASSERT_EQ(::chmod(leaf.c_str(), folder ? 0700 : 0600), 0) << errno;
            ASSERT_EQ(inspected, 0);

            if (GetParam() && (fields & 1) != 0 && !supportsEmptyPathChmod()) {
                EXPECT_EQ(done->status(), OperationStatus::Failed);
                EXPECT_EQ(done->error().code, FileError::Unsupported) << done->error().message;
                EXPECT_EQ(status.st_mode & 0777, 0000u);
                EXPECT_EQ(status.st_mtim.tv_sec, before.st_mtim.tv_sec);
                EXPECT_EQ(status.st_mtim.tv_nsec, before.st_mtim.tv_nsec);
                continue;
            }

            if (GetParam() && (fields & 2) != 0 && !supportsEmptyPathTimes()) {
                EXPECT_EQ(done->status(), OperationStatus::Failed);
                EXPECT_EQ(done->error().code, FileError::Unsupported) << done->error().message;
                continue;
            }

            ASSERT_EQ(done->status(), OperationStatus::Complete) << done->error().message;
            EXPECT_EQ(status.st_mode & 0777, (fields & 1) != 0 ? 0200u : 0000u);

            if ((fields & 2) != 0) {
                EXPECT_EQ(status.st_mtim.tv_sec, 1234567890);
                EXPECT_EQ(status.st_atim.tv_sec, 1234567800);
            }
        }
    }
}

TEST_P(LocalBackendPosixRenameTest, RootedUnreadableMetadataStaysOnOpenedLeaf) {
    if (!GetParam() || ::geteuid() == 0) {
        GTEST_SKIP() << "requires a rooted backend and a non-root user";
    }

    if (!supportsEmptyPathChmod() || !supportsEmptyPathTimes()) {
        GTEST_SKIP() << "requires empty-path metadata primitives for the successful mutation";
    }

    ScopedTempFolder outsideFolder;
    const auto leaf = _folder.path() / "leaf.txt";
    const auto saved = _folder.path() / "saved.txt";
    const auto outside = outsideFolder.path() / "outside.txt";
    std::ofstream(leaf) << "inside";
    std::ofstream(outside) << "outside";
    ASSERT_EQ(::chmod(leaf.c_str(), 0000), 0) << errno;
    ASSERT_EQ(::chmod(outside.c_str(), 0666), 0) << errno;
    MetadataUpdate update;
    update.readOnly = false;
    update.modified = TimePoint(std::chrono::seconds(1234567890));
    auto done = completion();
    SwappedLeaf race(leaf, saved, outside);

    _backend->setMetadata(backendPath("leaf.txt"), update, done);

    ASSERT_TRUE(race.injected) << race.error;
    ASSERT_EQ(done->status(), OperationStatus::Complete) << done->error().message;
    struct stat status {};
    ASSERT_EQ(::stat(outside.c_str(), &status), 0) << errno;
    EXPECT_EQ(status.st_mode & 0777, 0666u);
    EXPECT_NE(status.st_mtim.tv_sec, 1234567890);
    ASSERT_EQ(::lstat(saved.c_str(), &status), 0) << errno;
    EXPECT_EQ(status.st_mode & 0777, 0200u);
    EXPECT_EQ(status.st_mtim.tv_sec, 1234567890);
}

TEST_P(LocalBackendPosixRenameTest, MissingEmptyPathChmodFailsUnsupportedBeforeChangingTimestamps) {
    if (!GetParam() || ::geteuid() == 0) {
        GTEST_SKIP() << "requires a rooted backend and a non-root user";
    }

    const auto leaf = _folder.path() / "owned.txt";
    std::ofstream(leaf) << "owned";
    ASSERT_EQ(::chmod(leaf.c_str(), 0000), 0) << errno;
    struct stat before {};
    ASSERT_EQ(::stat(leaf.c_str(), &before), 0) << errno;

    // Emulate an older kernel in the child only; every syscall except fchmodat2 remains available.
    EXPECT_EXIT(([&] {
#if defined(__NR_fchmodat2)
        struct sock_filter instructions[] = {
            BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_fchmodat2, 0, 1),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)
        };
        struct sock_fprog filter {static_cast<unsigned short>(std::size(instructions)), instructions};

        if (::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0 ||
            ::prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &filter) != 0) {
            ::_exit(2);
        }
#endif
        MetadataUpdate update;
        update.readOnly = false;
        update.modified = TimePoint(std::chrono::seconds(1234567890));
        auto done = completion();
        _backend->setMetadata("owned.txt", update, done);
        ::_exit(done->status() == OperationStatus::Failed && done->error().code == FileError::Unsupported ? 0 : 1);
    }()), ::testing::ExitedWithCode(0), "");

    struct stat after {};
    ASSERT_EQ(::stat(leaf.c_str(), &after), 0) << errno;
    EXPECT_EQ(after.st_mode & 0777, 0000u);
    EXPECT_EQ(after.st_mtim.tv_sec, before.st_mtim.tv_sec);
    EXPECT_EQ(after.st_mtim.tv_nsec, before.st_mtim.tv_nsec);
}

INSTANTIATE_TEST_SUITE_P(RootModes, LocalBackendPosixRenameTest, ::testing::Bool());
