/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file FileSystemCApiTests.cpp
 * @brief Runs the C end-to-end check of the generated FileSystem API on a temporary folder
 */

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <vector>

#include "FileSystemTestHelpers.h"
#include "generated/entropy_core.h"

using namespace EntropyEngine::Core::Testing;

/// Defined in FileSystemSwigCApi.c; returns 1 when each step passed.
extern "C" int fileSystemCApiEndToEnd(const char* rootDirectory, char* failure, std::size_t failureSize);

/// The generated API does not expose C++-only lifecycle configuration.
extern "C" void fileSystemCApiSetRegistry(entropy_core_FileSystemService* fileSystem, entropy_core_EntropyServiceRegistry* registry) {
    reinterpret_cast<EntropyEngine::Core::FileSystem::FileSystemService*>(fileSystem)->setRegistry(
        reinterpret_cast<EntropyEngine::Core::EntropyServiceRegistry*>(registry));
}

TEST(FileSystemCApi, EndToEnd) {
    ScopedTempFolder folder;
    const std::string root = folder.utf8();
    std::vector<char> failure(2048, '\0');

    const int passed = fileSystemCApiEndToEnd(root.c_str(), failure.data(), failure.size());

    EXPECT_EQ(passed, 1) << failure.data();
}
