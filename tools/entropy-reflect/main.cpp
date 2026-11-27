/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file main.cpp
 * @brief Validates command-line arguments and runs the configured reflection generator
 */

#include "Generator.h"

#include <filesystem>
#include <utility>

#ifdef _WIN32
#include <llvm/Support/ConvertUTF.h>

#include <cstddef>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>
#endif

using namespace Volary::Core::Reflect;

#ifdef _WIN32
int wmain(int argc, wchar_t** wideArguments) {
    std::vector<std::string> arguments(static_cast<std::size_t>(argc));

    for (int index = 0; index < argc; ++index) {
        if (!llvm::convertWideToUTF8(std::wstring_view(wideArguments[index]), arguments[index])) {
            std::cerr << "Cannot convert command-line arguments to UTF-8.\n";
            return 1;
        }
    }

    std::vector<char*> argumentPointers;
    argumentPointers.reserve(arguments.size() + 1);

    for (std::string& argument : arguments) {
        argumentPointers.push_back(argument.data());
    }

    argumentPointers.push_back(nullptr);
    char** argv = argumentPointers.data();
#else
int main(int argc, char** argv) {
#endif
    Generator::Config defaults;
    defaults.resourceDir = ENTROPY_REFLECT_RESOURCE_DIR;
    defaults.moduleDir = ENTROPY_REFLECT_MODULE_DIR;
    const auto executable = Generator::executablePath(argv[0]);
    const auto installedModules = executable.parent_path() / ENTROPY_REFLECT_INSTALL_MODULE_DIR;
    const auto installedResources = executable.parent_path() / ENTROPY_REFLECT_INSTALL_RESOURCE_DIR;
    if (std::filesystem::is_directory(installedModules))
    {
        defaults.moduleDir = installedModules.lexically_normal();
    }
    if (std::filesystem::is_directory(installedResources / "include"))
    {
        defaults.resourceDir = installedResources.lexically_normal();
    }
    return Generator::runCommandLine(argc, argv, std::move(defaults));
}
