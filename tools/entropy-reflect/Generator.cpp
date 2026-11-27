/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file Generator.cpp
 * @brief Coordinates parsing, description, binding and output writing for a generation run
 */

#include "Generator.h"

#include <clang/Tooling/Tooling.h>
#include <llvm/ADT/ScopeExit.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/CommandLine.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/SHA256.h>
#include <llvm/Support/StringSaver.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <exception>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Binder.h"
#include "Describer.h"
#include "Logging/Logger.h"
#include "ReflectAction.h"

namespace Volary::Core::Reflect
{

std::string Generator::pathText(const std::filesystem::path& path)
{
    const auto text = path.generic_u8string();
    return {text.begin(), text.end()};
}

// Whole file as bytes; nullopt when it cannot be read.
std::optional<std::string> Generator::readTextFile(const std::filesystem::path& path)
{
    const auto buffer = llvm::MemoryBuffer::getFile(pathText(path));
    if (!buffer)
    {
        return std::nullopt;
    }

    return (*buffer)->getBuffer().str();
}

// Non-empty lines of a file with a trailing '\r' trimmed; nullopt when it cannot be read.
std::optional<std::vector<std::string>> Generator::readLines(const std::filesystem::path& path)
{
    const std::optional<std::string> text = readTextFile(path);

    if (!text)
    {
        return std::nullopt;
    }

    std::vector<std::string> lines;
    size_t start = 0;

    while (start <= text->size())
    {
        size_t end = text->find('\n', start);

        if (end == std::string::npos)
        {
            end = text->size();
        }

        std::string line = text->substr(start, end - start);

        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }

        if (!line.empty())
        {
            lines.push_back(std::move(line));
        }

        start = end + 1;
    }

    return lines;
}

// Source of the synthetic translation unit: one #include per header, in list order.
std::string Generator::buildTranslationUnit(const std::vector<std::filesystem::path>& headers)
{
    std::string unit;

    for (const std::filesystem::path& header : headers)
    {
        unit += std::format("#include \"{}\"\n", pathText(header));
    }

    return unit;
}

// Creates a staged file exclusively; the filesystem decides whether names collide.
bool Generator::writeTextFile(const std::filesystem::path& path, const std::string& text)
{
    int descriptor = -1;
    if (llvm::sys::fs::openFileForWrite(pathText(path), descriptor, llvm::sys::fs::CD_CreateNew))
    {
        return false;
    }

    llvm::raw_fd_ostream stream(descriptor, true);
    stream << text;
    stream.close();
    const bool succeeded = !stream.has_error();
    stream.clear_error();
    return succeeded;
}

// Escapes an absolute, forward-slash path for CMake's Make-style dependency file reader.
std::string Generator::dependencyPath(const std::filesystem::path& path)
{
    std::string escaped;
    for (const char character : pathText(std::filesystem::absolute(path).lexically_normal()))
    {
        if (character == '$')
        {
            escaped += '$';
        }
        else if (character == ' ' || character == '\t' || character == '#' || character == '\\')
        {
            escaped += '\\';
        }
        escaped += character;
    }
    return escaped;
}

Generator::Generator(Config config) : _config(std::move(config)) {}

bool Generator::isValidName(std::string_view name)
{
    if (name.empty() || name.front() < 'a' || name.front() > 'z')
    {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [](char character)
    {
        return (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') || character == '_';
    });
}

bool Generator::isValidPrefix(std::string_view prefix)
{
    if (prefix.empty() || prefix.front() < 'A' || prefix.front() > 'Z')
    {
        return false;
    }
    return std::all_of(prefix.begin(), prefix.end(), [](char character)
    {
        return (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') ||
               (character >= '0' && character <= '9');
    });
}

bool Generator::validateInputs(const Config& config, Volary::Core::Bind::Report& report)
{
    if (!config.descriptionFile.empty())
    {
        if (!config.responseFile.empty() || !config.headerList.empty() || !config.arguments.empty() ||
            !config.headers.empty() || !config.select.empty() || !config.describe.empty())
        {
            report.error(Volary::Core::Bind::Json(), "'--description' cannot be combined with parsing inputs");
        }
    }
    else if (config.headerList.empty() && config.headers.empty())
    {
        report.error(Volary::Core::Bind::Json(), "missing required argument '--header-list'");
    }
    return !report.failed();
}

bool Generator::validateOutputIdentity(const Config& config, Volary::Core::Bind::Report& report)
{
    if (config.name.empty())
    {
        report.error(Volary::Core::Bind::Json(), "missing required argument '--name'");
    }
    else if (!isValidName(config.name))
    {
        report.error(Volary::Core::Bind::Json(), std::format("invalid --name '{}': expected [a-z][a-z0-9_]*", config.name));
    }
    if (!config.prefix.empty() && !isValidPrefix(config.prefix))
    {
        report.error(Volary::Core::Bind::Json(), std::format("invalid --prefix '{}': expected [A-Z][A-Za-z0-9]*", config.prefix));
    }
    return !report.failed();
}

bool Generator::validateRun(const Config& config, Volary::Core::Bind::Report& report)
{
    (void)validateOutputIdentity(config, report);
    if (config.outputDir.empty())
    {
        report.error(Volary::Core::Bind::Json(), "missing required argument '--output-dir'");
    }
    if (config.targets.empty() && config.templateSets.empty())
    {
        if (!config.prefix.empty())
        {
            report.error(Volary::Core::Bind::Json(), "'--prefix' needs at least one '--generate' or '--template-set'");
        }
    }
    return !report.failed();
}

std::filesystem::path Generator::executablePath(const char* argumentZero)
{
    static const char address = 0;
    return std::filesystem::u8path(llvm::sys::fs::getMainExecutable(argumentZero, const_cast<char*>(&address)));
}

void Generator::reportDiagnostics(const std::vector<Volary::Core::Bind::Diagnostic>& diagnostics)
{
    for (const Volary::Core::Bind::Diagnostic& diagnostic : diagnostics)
    {
        std::string message = std::format("{}: {}", diagnostic.severity, diagnostic.message);
        if (!diagnostic.file.empty())
        {
            message = std::format("{}:{}: {}", diagnostic.file, diagnostic.line, message);
        }
        if (diagnostic.severity == "error")
        {
            ENTROPY_LOG_ERROR_CAT("EntropyReflect", message);
        }
        else if (diagnostic.severity == "warning")
        {
            ENTROPY_LOG_WARNING_CAT("EntropyReflect", message);
        }
        else
        {
            ENTROPY_LOG_INFO_CAT("EntropyReflect", message);
        }
    }
}

Generator::DescriptionResult Generator::describe() const
{
    DescriptionResult result;
    Volary::Core::Bind::Report validation;
    if (!validateInputs(_config, validation))
    {
        result.diagnostics = validation.diagnostics();
        return result;
    }
    const auto fail = [&](const std::string& message)
    {
        result.diagnostics.push_back({"error", message, {}, 0});
        return result;
    };

    try
    {
        if (!_config.descriptionFile.empty())
        {
            const auto text = readTextFile(_config.descriptionFile);
            if (!text)
            {
                return fail(std::format("cannot read description '{}'", pathText(_config.descriptionFile)));
            }
            result.description = Volary::Core::Bind::Json::parse(*text);
            Volary::Core::Bind::Report report;
            result.succeeded = Volary::Core::Bind::Description::validate(result.description, report);
            result.diagnostics = report.diagnostics();
            return result;
        }

        std::error_code error;
        if (!std::filesystem::is_directory(_config.resourceDir / "include", error))
        {
            return fail(std::format("resource directory '{}' has no include directory; pass --resource-dir",
                                    pathText(_config.resourceDir)));
        }

        std::vector<std::filesystem::path> headers = _config.headers;
        if (headers.empty())
        {
            const auto lines = readLines(_config.headerList);
            if (!lines)
            {
                return fail(std::format("cannot read header list '{}'", pathText(_config.headerList)));
            }
            for (const std::string& line : *lines)
            {
                headers.push_back(std::filesystem::u8path(line));
            }
        }
        for (std::filesystem::path& header : headers)
        {
            header = std::filesystem::absolute(header).lexically_normal();
        }

        std::vector<std::string> suppliedArguments = _config.arguments;
        if (suppliedArguments.empty() && !_config.responseFile.empty())
        {
            const auto lines = readLines(_config.responseFile);
            if (!lines)
            {
                return fail(std::format("cannot read response file '{}'", pathText(_config.responseFile)));
            }
            suppliedArguments = *lines;
        }

        Describer::Config describerConfig;
        describerConfig.select = _config.select;
        describerConfig.describe = _config.describe;
        describerConfig.headers = headers;
        describerConfig.sourceRoot = _config.sourceRoot.empty()
                                         ? std::filesystem::path()
                                         : std::filesystem::absolute(_config.sourceRoot).lexically_normal();
        describerConfig.extensions = _config.extensions;

        std::vector<std::string> arguments = {"-x", "c++", "-resource-dir", pathText(_config.resourceDir),
                                              "-DVOLARY_REFLECT_TOOL_PARSE"};
        for (const std::string& argument : suppliedArguments)
        {
            if (argument.starts_with("SHELL:"))
            {
                llvm::BumpPtrAllocator allocator;
                llvm::StringSaver saver(allocator);
                llvm::SmallVector<const char*, 8> grouped;
                llvm::cl::TokenizeGNUCommandLine(llvm::StringRef(argument).drop_front(6), saver, grouped);
                arguments.insert(arguments.end(), grouped.begin(), grouped.end());
            }
            else
            {
                arguments.push_back(argument);
            }
        }
        const std::string unitPath = pathText(_config.outputDir / (_config.name + ".reflect.cpp"));
        const std::string unit = buildTranslationUnit(headers);
        Describer::CompletionState completion;
        DescribeResult described;
        bool ran = false;
        size_t attempts = 0;
        do
        {
            const size_t failures = completion.unavailable.size();
            completion.retry = false;
            described = {};
            ++attempts;
            ran = clang::tooling::runToolOnCodeWithArgs(
                std::make_unique<ReflectAction>(&described, describerConfig, &completion), unit,
                arguments, unitPath, "entropy-reflect");
            if (completion.retry && completion.unavailable.size() == failures)
            {
                return fail("optional compiler completion failed without identifying a new request; nothing written");
            }
        } while (ran && completion.retry);
        result.description = std::move(described.description);
        result.dependencies = std::move(described.dependencies);

        if (result.description.is_object() && result.description.contains("diagnostics"))
        {
            for (const auto& diagnostic : result.description.at("diagnostics"))
            {
                Volary::Core::Bind::Diagnostic entry{diagnostic.at("severity"), diagnostic.at("message"), {}, 0};
                if (diagnostic.at("location").is_object())
                {
                    entry.file = diagnostic.at("location").at("file");
                    entry.line = diagnostic.at("location").at("line");
                }
                result.diagnostics.push_back(std::move(entry));
            }
        }
        if (!ran)
        {
            return fail("parse failed; nothing written");
        }
        if (described.status != DescribeStatus::Described)
        {
            return fail("description failed; nothing written");
        }
        if (attempts > 1)
        {
            result.diagnostics.push_back({"note", std::format(
                "optional compiler completion used {} frontend attempts; only clean facts were published", attempts), {}, 0});
        }
        result.succeeded = true;
        return result;
    }
    catch (const std::exception& exception)
    {
        return fail(std::format("cannot describe input: {}", exception.what()));
    }
}

Volary::Core::Bind::Binder::Result Generator::generate(const Volary::Core::Bind::Json& description) const
{
    Volary::Core::Bind::Report validation;
    if (!validateOutputIdentity(_config, validation))
    {
        Volary::Core::Bind::Binder::Result result;
        result.diagnostics = validation.diagnostics();
        return result;
    }
    Volary::Core::Bind::Binder::Config config;
    config.name = _config.name;
    config.prefix = _config.prefix;
    config.library = _config.library;
    config.templateSets = _config.templateSets;
    config.profile = _config.profile;
    config.manifest = _config.manifest;
    config.targets = _config.targets;
    config.moduleDir = _config.moduleDir;
    config.modules = _config.modules;

    try
    {
        return Volary::Core::Bind::Binder(std::move(config)).run(description);
    }
    catch (const std::exception& exception)
    {
        Volary::Core::Bind::Binder::Result result;
        result.diagnostics.push_back({"error", exception.what(), {}, 0});
        return result;
    }
}

bool Generator::run()
{
    Volary::Core::Bind::Report validation;
    if (!validateRun(_config, validation))
    {
        reportDiagnostics(validation.diagnostics());
        return false;
    }
    DescriptionResult described = describe();
    reportDiagnostics(described.diagnostics);
    if (!described.succeeded)
    {
        return false;
    }

    const bool requestedGeneration = !_config.targets.empty() || !_config.templateSets.empty();

    if (!requestedGeneration && !_config.descriptionFile.empty())
    {
        return true;
    }

    std::vector<Volary::Core::Bind::OutputFile> outputs;
    if (requestedGeneration)
    {
        Volary::Core::Bind::Binder::Result generated = generate(described.description);
        reportDiagnostics(generated.diagnostics);
        if (!generated.succeeded)
        {
            return false;
        }
        outputs = std::move(generated.files);
    }

    // A render-only run consumes its description and never republishes it or its depfile.
    if (_config.descriptionFile.empty())
    {
        std::string text = described.description.dump(2, ' ', false, Volary::Core::Bind::Json::error_handler_t::replace);
        outputs.push_back({_config.name + ".description.json", text + "\n"});
        std::sort(described.dependencies.begin(), described.dependencies.end());
        std::string dependencies = dependencyPath(_config.outputDir / (_config.name + ".description.json")) + ":";
        Volary::Core::Bind::Json dependencyFiles = Volary::Core::Bind::Json::array();
        for (const auto& dependency : described.dependencies)
        {
            dependencies += " \\\n  " + dependencyPath(dependency);
            dependencyFiles.push_back(pathText(std::filesystem::absolute(dependency).lexically_normal()));
        }
        // Retain make-compatible dependencies and a lossless list for the build's
        // content check; escaped whitespace must not become a second depfile parser.
        dependencies += "\n# entropy-reflect-dependencies " + dependencyFiles.dump();
        outputs.push_back({_config.name + ".d", dependencies + "\n"});
    }
    return publish(outputs);
}

bool Generator::publish(const std::vector<Volary::Core::Bind::OutputFile>& outputs) const
{
    std::error_code error;
    const auto outputDirectory = std::filesystem::absolute(_config.outputDir, error).lexically_normal();
    if (error)
    {
        ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::format("cannot resolve output directory: {}", error.message()));
        return false;
    }
    // std::filesystem preserves link entries, but its Windows calls need the
    // extended absolute spelling for the long paths LLVM already supports.
    const auto filesystemPath = [](const std::filesystem::path& path)
    {
#ifdef _WIN32
        auto native = path;
        native.make_preferred();
        const auto text = native.native();
        if (text.starts_with(L"\\\\?\\"))
        {
            return native;
        }
        if (text.starts_with(L"\\\\"))
        {
            return std::filesystem::path(L"\\\\?\\UNC\\" + text.substr(2));
        }
        return std::filesystem::path(L"\\\\?\\" + text);
#else
        return path;
#endif
    };
    std::unordered_set<std::string> outputPaths;
    const std::string inventoryName = "." + _config.name + ".outputs.json";
    const auto relativePath = [](const std::string& name)
    {
        const auto path = std::filesystem::u8path(name).lexically_normal();
        return !path.empty() && !path.has_root_path() && path != "." &&
            std::find(path.begin(), path.end(), std::filesystem::path("..")) == path.end();
    };
    const auto digest = [](llvm::StringRef text)
    {
        llvm::SHA256 hash;
        hash.update(text);
        return llvm::toHex(hash.final(), true);
    };
    // The parser's fixed description/depfile pair and the renderer have separate
    // lifetimes. A describe-only refresh must not retire the renderer's products.
    const auto parserOutput = [&](const std::string& path)
    {
        return path == _config.name + ".description.json" || path == _config.name + ".d";
    };
    bool ownsGenerated = outputs.empty();
    Volary::Core::Bind::Json inventory = {{"format_version", 1}, {"outputs", Volary::Core::Bind::Json::object()}};

    for (const Volary::Core::Bind::OutputFile& output : outputs)
    {
        const std::filesystem::path relative = std::filesystem::u8path(output.relativePath);
        const auto normalized = relative.lexically_normal();
        if (!relativePath(output.relativePath) || pathText(normalized) == inventoryName)
        {
            ENTROPY_LOG_ERROR_CAT("EntropyReflect",
                                  std::format("invalid relative output '{}'; nothing written", output.relativePath));
            return false;
        }
        if (!outputPaths.insert(pathText(normalized)).second)
        {
            ENTROPY_LOG_ERROR_CAT("EntropyReflect",
                                  std::format("two outputs named {}; nothing written", output.relativePath));
            return false;
        }
        if (!parserOutput(pathText(normalized)))
        {
            ownsGenerated = true;
        }
        inventory["outputs"][pathText(normalized)] = digest(output.contents);
    }

    Volary::Core::Bind::Json previousInventory = Volary::Core::Bind::Json::object();
    Volary::Core::Bind::Json previousPreserved = Volary::Core::Bind::Json::object();
    const auto inventoryPath = outputDirectory / inventoryName;
    if (std::filesystem::exists(filesystemPath(inventoryPath), error))
    {
        const auto previous = readTextFile(inventoryPath);
        const auto parsed = previous ? Volary::Core::Bind::Json::parse(*previous, nullptr, false) : Volary::Core::Bind::Json();
        bool valid = parsed.is_object() && parsed.value("format_version", Volary::Core::Bind::Json()) == 1 &&
            parsed.contains("outputs") && parsed.at("outputs").is_object() &&
            (!parsed.contains("preserved") || parsed.at("preserved").is_object());
        if (valid)
        {
            previousInventory = parsed.at("outputs");
            previousPreserved = parsed.value("preserved", Volary::Core::Bind::Json::object());
            for (const auto* collection : {&previousInventory, &previousPreserved})
            {
                for (const auto& [name, hash] : collection->items())
                {
                    valid = valid && relativePath(name) && name != inventoryName && hash.is_string() &&
                        (collection != &previousPreserved || !previousInventory.contains(name));
                }
            }
        }
        if (!valid)
        {
            // The inventory is derived state. Rebuild the declared outputs even
            // after an older build or interrupted write left no usable inventory.
            // Unknown previous paths cannot be retired without a valid record.
            previousInventory = Volary::Core::Bind::Json::object();
            previousPreserved = Volary::Core::Bind::Json::object();
            ENTROPY_LOG_WARNING_CAT("EntropyReflect", std::format("rebuilding invalid output inventory '{}'", pathText(inventoryPath)));
        }
    }
    if (error)
    {
        ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::format("cannot inspect output inventory: {}", error.message()));
        return false;
    }
    // Parser refreshes preserve renderer ownership, and description replay
    // preserves parser ownership. Both groups use the same publication checks.
    for (const auto& [name, hash] : previousInventory.items())
    {
        if ((!ownsGenerated || parserOutput(name)) && !inventory["outputs"].contains(name))
        {
            inventory["outputs"][name] = hash;
        }
    }
    for (const auto& [name, hash] : previousPreserved.items())
    {
        if ((!ownsGenerated || parserOutput(name)) && !inventory["outputs"].contains(name))
        {
            inventory["preserved"][name] = hash;
        }
    }
    // LLVM's filesystem operations normalize long Windows paths. Use the same
    // handling for staging, replacement and cleanup as for exclusive creation.
    error = llvm::sys::fs::create_directories(pathText(outputDirectory));

    if (error)
    {
        ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::format("cannot write '{}'", pathText(_config.outputDir)));
        return false;
    }

    const auto canonicalDirectory = std::filesystem::canonical(filesystemPath(outputDirectory), error);
    if (error)
    {
        ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::format("cannot resolve output directory: {}", error.message()));
        return false;
    }
    const auto insideOutputDirectory = [&](const std::filesystem::path& path)
    {
        const auto relative = path.lexically_relative(canonicalDirectory);
        return !relative.empty() && !relative.has_root_path() &&
            std::find(relative.begin(), relative.end(), std::filesystem::path("..")) == relative.end();
    };
    // Resolve the existing prefix without creating directories. An obsolete
    // owned file may become a directory only after the transaction retires it.
    const auto resolvedDestination = [&](std::filesystem::path path)
    {
        std::vector<std::filesystem::path> missing;
        for (;;)
        {
            const auto status = std::filesystem::symlink_status(filesystemPath(path), error);
            if (!error && std::filesystem::exists(status))
            {
                break;
            }
            if ((error && error != std::errc::no_such_file_or_directory && error != std::errc::not_a_directory) ||
                path == path.parent_path())
            {
                return std::filesystem::path();
            }
            error.clear();
            missing.push_back(path.filename());
            path = path.parent_path();
        }
        path = std::filesystem::canonical(filesystemPath(path), error);
        for (auto part = missing.rbegin(); part != missing.rend() && !error; ++part)
        {
            path /= *part;
        }
        return path;
    };

    llvm::SmallString<256> stagingName;
    error = llvm::sys::fs::createUniqueDirectory(pathText(outputDirectory / ("." + _config.name + ".pending")),
                                                 stagingName);

    if (error)
    {
        ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::format("cannot stage outputs in '{}': {}",
                                                            pathText(_config.outputDir), error.message()));
        return false;
    }

    const std::filesystem::path stagingDirectory = std::filesystem::u8path(stagingName.c_str());
    bool retainBackups = false;
    const auto cleanup = llvm::scope_exit(
        [&]()
        {
            if (!retainBackups)
            {
                // LLVM's recursive removal uses the Windows shell, whose path
                // limits differ from native file operations. Traverse without
                // following links, then remove children before their parents.
                std::error_code cleanupError;
                std::vector<std::string> paths{pathText(stagingDirectory)};
                for (llvm::sys::fs::recursive_directory_iterator entry(pathText(stagingDirectory), cleanupError, false),
                     end;
                     entry != end && !cleanupError; entry.increment(cleanupError))
                {
                    paths.push_back(entry->path());
                }
                for (auto path = paths.rbegin(); path != paths.rend() && !cleanupError; ++path)
                {
                    const auto nativePath = filesystemPath(std::filesystem::u8path(*path));
                    if (std::filesystem::is_symlink(nativePath, cleanupError))
                    {
                        std::filesystem::remove(nativePath, cleanupError);
                    }
                    else if (!cleanupError)
                    {
                        cleanupError = llvm::sys::fs::remove(*path);
                    }
                }

                if (cleanupError)
                {
                    ENTROPY_LOG_WARNING_CAT("EntropyReflect",
                                            std::format("cannot remove staging directory '{}': {}",
                                                        pathText(stagingDirectory), cleanupError.message()));
                }
            }
        });

    // Publication state belongs to this run; backups are moved back in reverse order after a failed replacement.
    struct PendingOutput
    {
        std::filesystem::path path;
        std::filesystem::path staged;
        std::filesystem::path backup;
        bool hadOriginal = false;
        bool backedUp = false;
        bool published = false;
        bool originalDirectory = false;
        std::filesystem::path retirementParent;
    };

    std::vector<PendingOutput> pending;
    std::string writtenPaths;
    std::set<std::pair<uint64_t, uint64_t>> originalFiles;
    std::set<std::filesystem::path> destinationPaths;

    const auto stageOutput = [&](const Volary::Core::Bind::OutputFile& output)
    {
        const auto relative = std::filesystem::u8path(output.relativePath).lexically_normal();
        std::filesystem::path path = outputDirectory / relative;
        const std::filesystem::path staged = stagingDirectory / "outputs" / relative;
        error = llvm::sys::fs::create_directories(pathText(staged.parent_path()));
        if (error || !writeTextFile(staged, output.contents))
        {
            ENTROPY_LOG_ERROR_CAT(
                "EntropyReflect",
                std::format("cannot stage output '{}'; check for colliding output names", pathText(path)));
            return false;
        }
        // Resolve existing links before replacement. For new files, resolve the
        // parent so two directory aliases cannot publish to one destination.
        const auto linkStatus = std::filesystem::symlink_status(filesystemPath(path), error);

        if (error && error != std::errc::no_such_file_or_directory && error != std::errc::not_a_directory)
        {
            ENTROPY_LOG_ERROR_CAT("EntropyReflect",
                                  std::format("cannot inspect '{}': {}", pathText(path), error.message()));
            return false;
        }

        const bool hadOriginal = std::filesystem::exists(linkStatus);
        error.clear();
        path = resolvedDestination(path);
        if (error || !insideOutputDirectory(path) || !destinationPaths.insert(path).second)
        {
            ENTROPY_LOG_ERROR_CAT("EntropyReflect",
                                  std::format("cannot resolve a distinct output destination inside the output directory for '{}'", output.relativePath));
            return false;
        }
        // Directory aliases can also hide case-equivalent new filenames. Reuse
        // exclusive staging in one directory per actual destination parent so
        // the filesystem, rather than a string case conversion, checks them.
        llvm::sys::fs::file_status parentStatus;
        auto parent = path.parent_path();
        for (;;)
        {
            error = llvm::sys::fs::status(pathText(parent), parentStatus);
            if (!error && llvm::sys::fs::is_directory(parentStatus))
            {
                break;
            }
            if (parent == canonicalDirectory || parent == parent.parent_path())
            {
                break;
            }
            parent = parent.parent_path();
        }
        if (error)
        {
            ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::format("cannot identify output directory '{}'", pathText(path.parent_path())));
            return false;
        }
        const auto parentIdentity = parentStatus.getUniqueID();
        const auto reservation = stagingDirectory / "destinations" /
            std::format("{}-{}", parentIdentity.getDevice(), parentIdentity.getFile()) / path.lexically_relative(parent);
        error = llvm::sys::fs::create_directories(pathText(reservation.parent_path()));
        if (error || !writeTextFile(reservation, {}))
        {
            ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::format("two outputs refer to the same destination '{}'", output.relativePath));
            return false;
        }

        bool originalDirectory = false;
        if (hadOriginal)
        {
            llvm::sys::fs::file_status status;
            error = llvm::sys::fs::status(pathText(path), status);
            originalDirectory = !error && llvm::sys::fs::is_directory(status);
            if (error || (!originalDirectory && !llvm::sys::fs::is_regular_file(status)))
            {
                ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::format("cannot replace non-file '{}'", pathText(path)));
                return false;
            }

            const auto identity = status.getUniqueID();
            if (!originalFiles.emplace(identity.getDevice(), identity.getFile()).second)
            {
                ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::format("two outputs refer to the same file '{}'", pathText(path)));
                return false;
            }

            if (!originalDirectory)
            {
                const std::optional<std::string> previous = readTextFile(path);
                if (!previous)
                {
                    ENTROPY_LOG_ERROR_CAT("EntropyReflect",
                                          std::format("cannot read previous output '{}'", pathText(path)));
                    return false;
                }

                // The current producer declares its complete replacement set.
                // A previous digest is not permission to regenerate that set:
                // missing, older or damaged metadata must repair automatically.
                if (*previous == output.contents)
                {
                    return true;
                }
            }
        }

        const std::string index = std::to_string(pending.size());
        PendingOutput next{path, staged, stagingDirectory / (index + ".old"), hadOriginal};
        next.originalDirectory = originalDirectory;

        pending.push_back(std::move(next));

        if (!writtenPaths.empty())
        {
            writtenPaths += ", ";
        }

        writtenPaths += pathText(path);
        return true;
    };

    for (const Volary::Core::Bind::OutputFile& output : outputs)
    {
        if (!stageOutput(output))
        {
            return false;
        }
    }

    // Retire only files recorded by the preceding successful generation. The
    // same backup transaction restores them if any replacement subsequently fails.
    Volary::Core::Bind::Json retiredInventory = previousInventory;
    retiredInventory.update(previousPreserved);
    for (const auto& [name, hash] : retiredInventory.items())
    {
        if (inventory.at("outputs").contains(name))
        {
            continue;
        }
        auto path = outputDirectory / std::filesystem::u8path(name);
        llvm::sys::fs::file_status status;
        error = llvm::sys::fs::status(pathText(path), status, false);
        if (error == std::errc::no_such_file_or_directory)
        {
            error.clear();
            continue;
        }
        // Retire the directory entry, not a symbolic link's target. A renamed
        // directory alias can still be an active output in this generation.
        if (!error)
        {
            path = std::filesystem::canonical(filesystemPath(path.parent_path()), error) / path.filename();
        }
        if (!error && destinationPaths.contains(path))
        {
            continue;
        }
        if (error || !insideOutputDirectory(path) ||
            (!llvm::sys::fs::is_regular_file(status) && !llvm::sys::fs::is_symlink_file(status)))
        {
            inventory["preserved"][name] = hash;
            ENTROPY_LOG_WARNING_CAT("EntropyReflect", std::format("cannot retire obsolete output '{}' after its destination changed; its generated record is retained", pathText(path)));
            error.clear();
            continue;
        }
        PendingOutput retired{path, {}, stagingDirectory / (std::to_string(pending.size()) + ".old"), true};
        // Preserve internal directory aliases: pruning must stop at the original
        // link rather than deleting its canonical target directory.
        retired.retirementParent = canonicalDirectory / std::filesystem::u8path(name).parent_path();
        pending.push_back(std::move(retired));
    }

    if (!stageOutput({inventoryName, inventory.dump(2) + "\n"}))
    {
        return false;
    }

    std::set<std::filesystem::path> retiredPaths;
    for (const PendingOutput& output : pending)
    {
        if (output.staged.empty())
        {
            retiredPaths.insert(output.path);
        }
    }
    // A directory can become an output file only when every existing leaf is
    // already retiring through this inventory. Preserve unrelated files.
    for (const PendingOutput& output : pending)
    {
        if (!output.originalDirectory)
        {
            continue;
        }
        bool hasOwnedFile = false;
        for (std::filesystem::recursive_directory_iterator entry(filesystemPath(output.path), error), end;
             entry != end && !error; entry.increment(error))
        {
            const auto status = entry->symlink_status(error);
            if (!error && std::filesystem::is_directory(status))
            {
                continue;
            }
            const auto path = !error ? std::filesystem::canonical(entry->path().parent_path(), error) /
                                       entry->path().filename() : std::filesystem::path();
            if (error || !retiredPaths.contains(path))
            {
                ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::format("cannot replace directory '{}' containing an unrelated entry", pathText(output.path)));
                return false;
            }
            hasOwnedFile = true;
        }
        if (error || !hasOwnedFile)
        {
            ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::format("cannot replace directory '{}' without recorded generated outputs", pathText(output.path)));
            return false;
        }
    }

    // Retire old files before creating replacement directory paths. The staged
    // bundle and filesystem reservations have already checked every new name.
    std::stable_partition(pending.begin(), pending.end(), [](const PendingOutput& output)
    {
        return output.staged.empty();
    });
    std::vector<std::filesystem::path> createdDirectories;
    const auto removeCreatedDirectories = [&]()
    {
        for (const auto& directory : createdDirectories)
        {
            std::error_code removeError;
            const auto status = std::filesystem::symlink_status(filesystemPath(directory), removeError);
            if (!removeError && std::filesystem::is_directory(status))
            {
                std::filesystem::remove(filesystemPath(directory), removeError);
            }
        }
    };

    // LLVM's Windows rename follows a final symbolic link. Retirement and its
    // rollback must move that directory entry while ordinary files retain the
    // existing long-path handling.
    const auto renameOutput = [&](const std::filesystem::path& from, const std::filesystem::path& to)
    {
        std::error_code renameError;
        if (std::filesystem::is_symlink(filesystemPath(from), renameError))
        {
            std::filesystem::rename(filesystemPath(from), filesystemPath(to), renameError);
        }
        else if (!renameError)
        {
            renameError = llvm::sys::fs::rename(pathText(from), pathText(to));
        }
        return renameError;
    };

    for (PendingOutput& output : pending)
    {
        if (output.hadOriginal)
        {
            error = renameOutput(output.path, output.backup);

            if (error)
            {
                ENTROPY_LOG_ERROR_CAT("EntropyReflect",
                                      std::format("cannot publish '{}': {}", pathText(output.path), error.message()));
                break;
            }

            output.backedUp = true;
        }

        if (output.staged.empty())
        {
            continue;
        }
        std::vector<std::filesystem::path> missing;
        auto parent = output.path.parent_path();
        while (parent != canonicalDirectory && !std::filesystem::exists(filesystemPath(parent), error))
        {
            if (error && error != std::errc::no_such_file_or_directory)
            {
                break;
            }
            error.clear();
            missing.push_back(parent);
            parent = parent.parent_path();
        }
        if (!error)
        {
            error = llvm::sys::fs::create_directories(pathText(output.path.parent_path()));
        }
        createdDirectories.insert(createdDirectories.end(), missing.begin(), missing.end());
        if (error)
        {
            ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::format("cannot create output directory '{}': {}",
                pathText(output.path.parent_path()), error.message()));
            break;
        }
        error = llvm::sys::fs::rename(pathText(output.staged), pathText(output.path));

        if (error)
        {
            ENTROPY_LOG_ERROR_CAT("EntropyReflect",
                                  std::format("cannot publish '{}': {}", pathText(output.path), error.message()));
            break;
        }

        output.published = true;
    }

    if (error)
    {
        for (auto output = pending.rbegin(); output != pending.rend(); ++output)
        {
            if (output->published)
            {
                error = llvm::sys::fs::remove(pathText(output->path));

                if (error)
                {
                    retainBackups = true;
                    ENTROPY_LOG_ERROR_CAT("EntropyReflect", std::format("cannot remove failed publication '{}': {}",
                                                                        pathText(output->path), error.message()));
                    continue;
                }
            }

            if (output->backedUp)
            {
                removeCreatedDirectories();
                error = renameOutput(output->backup, output->path);

                if (error)
                {
                    retainBackups = true;
                    ENTROPY_LOG_ERROR_CAT(
                        "EntropyReflect",
                        std::format("cannot restore '{}': {}; previous outputs retained in '{}'",
                                    pathText(output->path), error.message(), pathText(stagingDirectory)));
                }
            }
        }

        removeCreatedDirectories();

        return false;
    }

    for (const PendingOutput& output : pending)
    {
        if (!output.staged.empty())
        {
            continue;
        }
        auto directory = output.retirementParent;
        while (directory != canonicalDirectory && insideOutputDirectory(directory))
        {
            std::error_code removeError;
            const auto status = std::filesystem::symlink_status(filesystemPath(directory), removeError);
            if (removeError || !std::filesystem::is_directory(status) ||
                !std::filesystem::remove(filesystemPath(directory), removeError))
            {
                break;
            }
            directory = directory.parent_path();
        }
    }

    ENTROPY_LOG_INFO_CAT("EntropyReflect",
                         pending.empty() ? std::string("outputs unchanged") : std::format("wrote {}", writtenPaths));
    return true;
}

}  // namespace Volary::Core::Reflect
