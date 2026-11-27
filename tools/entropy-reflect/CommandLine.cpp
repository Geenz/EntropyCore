/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file CommandLine.cpp
 * @brief Validates command-line arguments and runs the configured reflection generator
 */

#include <exception>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "Generator.h"
#include "Logging/ConsoleSink.h"
#include "Logging/Logger.h"

using namespace EntropyEngine::Core::Logging;
using namespace Volary::Core::Reflect;

namespace Volary::Core::Reflect
{

// Private JSON enumeration preserves names CMake glob lists cannot represent.
// Content hashing and freshness remain in the existing runner.
static Volary::Core::Bind::Json directoryEntries(const std::filesystem::path& directory)
{
    auto root = std::filesystem::absolute(directory);
#ifdef _WIN32
    root.make_preferred();
    const auto text = root.native();
    if (!text.starts_with(L"\\\\?\\"))
    {
        root = std::filesystem::path(L"\\\\?\\" + text);
        if (text.starts_with(L"\\\\"))
        {
            root = std::filesystem::path(L"\\\\?\\UNC\\" + text.substr(2));
        }
    }
#endif
    auto entries = Volary::Core::Bind::Json::array();
    std::set<std::filesystem::path> ancestors;
    const auto visit = [&](const auto& self, const std::filesystem::path& path,
                           const std::filesystem::path& relative) -> void
    {
        const auto canonical = std::filesystem::canonical(path);
        if (!ancestors.insert(canonical).second)
        {
            return;
        }
        for (const auto& entry : std::filesystem::directory_iterator(path))
        {
            const auto name = relative / entry.path().filename();
            const auto encoded = name.generic_u8string();
            entries.push_back(std::string(encoded.begin(), encoded.end()));
            if (entry.is_directory())
            {
                self(self, entry.path(), name);
            }
        }
        ancestors.erase(canonical);
    };
    visit(visit, root, {});
    return entries;
}

// Command line synopsis logged with every usage error.
static constexpr std::string_view USAGE =
    "usage: entropy-reflect (--header-list <file> [--response-file <file>] | --description <file>) --output-dir <dir> "
    "--name <name> "
    "[--describe-only] [--resource-dir <dir>] [--module-dir <dir>] [--source-root <dir>] [--select <annotation>]... "
    "[--describe <qualified name>]... [--generate <Name>]... [--template-set <dir>]... [--prefix <Prefix>] "
    "[--library <name>] [--profile <file>] [--manifest <file>] "
    "(--prefix goes with --generate and --template-set)";

// One line per option, printed after the synopsis by --help.
static constexpr std::string_view OPTIONS =
    "options:\n"
    "  --header-list <file>       headers to describe\n"
    "  --response-file <file>     compiler arguments for parsing the headers\n"
    "  --description <file>       read a saved description instead of parsing headers\n"
    "  --output-dir <dir>         directory the generated files are written to\n"
    "  --name <name>              module name\n"
    "  --describe-only            write the description and generate nothing\n"
    "  --resource-dir <dir>       compiler resource directory\n"
    "  --module-dir <dir>         directory of generator modules\n"
    "  --source-root <dir>        root the header paths are relative to\n"
    "  --select <annotation>      describe only declarations carrying the annotation (repeatable)\n"
    "  --describe <name>          describe the qualified name (repeatable)\n"
    "  --generate <Name>          generation target to run (repeatable)\n"
    "  --template-set <dir>       template directory (repeatable)\n"
    "  --prefix <Prefix>          prefix for generated names (with --generate and --template-set)\n"
    "  --library <name>           library name for the generated module\n"
    "  --profile <file>           profile file\n"
    "  --manifest <file>          manifest file listing the unit's seams and outputs\n"
    "  --help                    print this text and exit";

// Logs a usage error followed by the synopsis.
static void reportUsageError(const std::string& message)
{
    ENTROPY_LOG_ERROR_CAT("EntropyReflect", message);
    ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::string(USAGE));
}

// Parses the command line into a run configuration; nullopt after logging a usage error.
std::optional<Generator::Config> Generator::parseArguments(int argc, char** argv, Config config)
{
    bool describeOnly = false;
    bool hasDescription = false;
    bool hasResponseFile = false;
    bool hasHeaderList = false;
    bool hasPrefix = false;
    std::set<std::string_view> explicitLists;

    for (int index = 1; index < argc; ++index)
    {
        const std::string_view argument = argv[index];
        if (argument == "--describe-only")
        {
            describeOnly = true;
            config.descriptionFile.clear();
            continue;
        }
        const bool isKnown = argument == "--description" || argument == "--module-dir" ||
                             argument == "--response-file" || argument == "--header-list" ||
                             argument == "--output-dir" || argument == "--name" || argument == "--resource-dir" ||
                             argument == "--source-root" || argument == "--select" || argument == "--describe" ||
                             argument == "--generate" || argument == "--template-set" || argument == "--prefix" ||
                             argument == "--library" || argument == "--profile" || argument == "--manifest";

        if (!isKnown)
        {
            reportUsageError(std::format("unknown argument '{}'", argument));
            return std::nullopt;
        }

        if (index + 1 >= argc)
        {
            reportUsageError(std::format("missing value for '{}'", argument));
            return std::nullopt;
        }

        ++index;
        const std::string value = argv[index];

        if (argument == "--description")
        {
            if (!hasDescription)
            {
                config.responseFile.clear();
                config.headerList.clear();
                config.headers.clear();
                config.arguments.clear();
                config.select.clear();
                config.describe.clear();
            }
            config.descriptionFile = std::filesystem::u8path(value);
            hasDescription = true;
        }
        else if (argument == "--module-dir")
        {
            config.moduleDir = std::filesystem::u8path(value);
        }
        else if (argument == "--response-file")
        {
            config.descriptionFile.clear();
            config.arguments.clear();
            config.responseFile = std::filesystem::u8path(value);
            hasResponseFile = true;
        }
        else if (argument == "--header-list")
        {
            config.descriptionFile.clear();
            config.headers.clear();
            config.headerList = std::filesystem::u8path(value);
            hasHeaderList = true;
        }
        else if (argument == "--output-dir")
        {
            config.outputDir = std::filesystem::u8path(value);
        }
        else if (argument == "--name")
        {
            config.name = value;
        }
        else if (argument == "--source-root")
        {
            config.sourceRoot = std::filesystem::u8path(value);
        }
        else if (argument == "--resource-dir")
        {
            config.resourceDir = std::filesystem::u8path(value);
        }
        else if (argument == "--select")
        {
            config.descriptionFile.clear();
            if (explicitLists.insert(argument).second)
            {
                config.select.clear();
            }
            config.select.push_back(value);
        }
        else if (argument == "--describe")
        {
            config.descriptionFile.clear();
            if (explicitLists.insert(argument).second)
            {
                config.describe.clear();
            }
            config.describe.push_back(value);
        }
        else if (argument == "--generate")
        {
            if (explicitLists.insert(argument).second)
            {
                config.targets.clear();
            }
            config.targets.push_back(value);
        }
        else if (argument == "--template-set")
        {
            if (explicitLists.insert(argument).second)
            {
                config.templateSets.clear();
            }
            config.templateSets.emplace_back(std::filesystem::u8path(value));
        }
        else if (argument == "--prefix")
        {
            config.prefix = value;
            hasPrefix = true;
        }
        else if (argument == "--library")
        {
            config.library = value;
        }
        else if (argument == "--profile")
        {
            config.profile = std::filesystem::u8path(value);
        }
        else if (argument == "--manifest")
        {
            config.manifest = std::filesystem::u8path(value);
        }
    }

    if (describeOnly)
    {
        if (explicitLists.contains("--generate") || explicitLists.contains("--template-set"))
        {
            reportUsageError("'--describe-only' cannot be combined with generation requests");
            return std::nullopt;
        }
        config.targets.clear();
        config.templateSets.clear();
        if (!hasPrefix)
        {
            config.prefix.clear();
        }
    }

    if (hasDescription && (hasResponseFile || hasHeaderList || describeOnly ||
                          explicitLists.contains("--select") || explicitLists.contains("--describe")))
    {
        reportUsageError("'--description' cannot be combined with parsing inputs");
        return std::nullopt;
    }

    Volary::Core::Bind::Report validation;
    (void)validateInputs(config, validation);
    (void)validateRun(config, validation);
    if (validation.failed())
    {
        for (const Volary::Core::Bind::Diagnostic& diagnostic : validation.diagnostics())
        {
            reportUsageError(diagnostic.message);
        }
        return std::nullopt;
    }

    return config;
}

int Generator::runCommandLine(int argc, char** argv, Config defaults)
{
    try
    {
        Logger::global().clearSinks();
        Logger::global().addSink(std::make_shared<ConsoleSink>(false, false));

        if (argc == 3 && std::string_view(argv[1]) == "--entropy-internal-directory-entries")
        {
            std::cout << directoryEntries(std::filesystem::u8path(argv[2])).dump() << '\n';
            return 0;
        }

        for (int index = 1; index < argc; ++index) {
            if (std::string_view(argv[index]) == "--help") {
                std::cout << USAGE << "\n\n" << OPTIONS << '\n';
                return 0;
            }
        }

        std::optional<Generator::Config> config = parseArguments(argc, argv, std::move(defaults));

        if (!config)
        {
            return 1;
        }

        Generator generator(std::move(*config));

        if (!generator.run())
        {
            return 1;
        }

        return 0;
    }
    catch (const std::exception& exception)
    {
        ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::format("unexpected exception: {}", exception.what()));
        return 1;
    }
    catch (...)
    {
        ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::string("unexpected unknown exception"));
        return 1;
    }
}

}  // namespace Volary::Core::Reflect
