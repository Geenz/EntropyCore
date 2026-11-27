/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file LocalConformanceTests.cpp
 * @brief Runs the backend conformance suite against the local backend, unrooted and rooted
 */

#include <atomic>
#include <filesystem>
#include <format>
#include <stdexcept>
#include <string>

#include "FileSystem/LocalBackend.h"
#include "FileSystemConformance.h"

namespace EntropyEngine::Core::Testing {

namespace {

constexpr auto LOCAL_WAIT_TIMEOUT = std::chrono::seconds(10);
constexpr std::string_view ROOTED_SCHEME = "localroot";

template <typename T>
void requireComplete(const FileSystem::FileOperation<T>& operation, const std::string& entryPath) {
    if (!operation.wait(LOCAL_WAIT_TIMEOUT)) {
        throw std::runtime_error(std::format("Local fixture: '{}' did not finish in time", entryPath));
    }

    if (operation.status() != Concurrency::OperationStatus::Complete) {
        throw std::runtime_error(std::format("Local fixture: '{}' failed: {}", entryPath, operation.error().message));
    }
}

/// Removed at process exit as a backstop for any case folder destroy missed.
const ScopedTempFolder& sessionRoot() {
    static ScopedTempFolder root;
    return root;
}

std::atomic<int> caseCounter{0};

std::string nextCaseName() {
    return std::format("case-{}", caseCounter.fetch_add(1));
}

void materializeSeed(FileSystem::FileSystemService& fileSystem, const std::string& base,
                     const std::vector<ConformanceSeedEntry>& seed) {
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
}

}  // namespace

BackendFixture localFixture() {
    BackendFixture fixture;
    fixture.name = "Local";
    fixture.create = [](FileSystem::FileSystemService& fileSystem, const std::vector<ConformanceSeedEntry>& seed) {
        const std::string base = sessionRoot().utf8() + "/" + nextCaseName();
        materializeSeed(fileSystem, base, seed);
        return base;
    };
    fixture.destroy = [](const std::string& base) {
        std::error_code errorCode;
        std::filesystem::remove_all(pathFromUtf8(base), errorCode);
    };
    return fixture;
}

BackendFixture rootedLocalFixture() {
    BackendFixture fixture;
    fixture.name = "LocalRooted";
    fixture.create = [](FileSystem::FileSystemService& fileSystem, const std::vector<ConformanceSeedEntry>& seed) {
        auto backend = makeRef<FileSystem::LocalBackend>(FileSystem::LocalBackend::Config{sessionRoot().utf8()});
        FileSystem::BackendRequest registration =
            fileSystem.registerHandler(std::string(ROOTED_SCHEME), makeRef<FileSystem::LocalBackendHandler>(backend));

        if (registration.error.code != FileSystem::FileError::None) {
            throw std::runtime_error(
                std::format("Local fixture: registering '{}' failed: {}", ROOTED_SCHEME, registration.error.message));
        }

        const std::string caseName = nextCaseName();
        const std::string base = std::format("{}://{}", ROOTED_SCHEME, caseName);
        materializeSeed(fileSystem, base, seed);
        return base;
    };
    fixture.destroy = [](const std::string& base) {
        const std::string prefix = std::format("{}://", ROOTED_SCHEME);
        const std::string caseName = base.substr(prefix.size());

        std::error_code errorCode;
        std::filesystem::remove_all(sessionRoot().path() / pathFromUtf8(caseName), errorCode);
    };
    return fixture;
}

INSTANTIATE_TEST_SUITE_P(Local, BackendConformance, ::testing::Values(localFixture(), rootedLocalFixture()),
                         BackendFixtureName{});

}  // namespace EntropyEngine::Core::Testing
