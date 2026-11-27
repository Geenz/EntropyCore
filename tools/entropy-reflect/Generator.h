/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file Generator.h
 * @brief Describes C++ declarations and generates outputs through shared library stages
 *
 * Generator can parse headers, load a saved description, generate owned outputs,
 * and publish them independently. run() composes those stages for host utilities.
 */

#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Binder.h"
#include "IReflectionExtension.h"

namespace Volary::Core::Reflect
{

/**
 * @brief Generates reflection data and optional language bindings for one project
 *
 * Parses the configured headers, builds the description, and passes it to the binder before writing outputs.
 * Parse, description, binding and rendering failures leave existing files untouched. Output paths are checked
 * for duplicates before writing begins. Changed files are staged before publication, with the previous files
 * retained until every replacement succeeds. Unchanged files keep their timestamps.
 * The producer's declared output set is authoritative: existing generated files are replaced
 * automatically, including when the private .<name>.outputs.json inventory is missing or damaged.
 * That inventory records products for freshness checks and retirement, never permission to regenerate.
 * A successful bundle retires omitted generated files in the same transaction; unrelated files and
 * the other stage's parser/render products are preserved. Existing output symlinks
 * retain their identity while targets inside the output directory are replaced;
 * a destination resolving outside that directory is rejected before publication.
 * File/directory layout transitions share the replacement transaction. A directory
 * becomes a file only when all its leaves are recorded generated outputs.
 *
 * @note A failed publication restores the previous files. If the filesystem also refuses a restoration, the
 * backup directory is retained and its location is logged. Publication does not provide a concurrent reader
 * with an atomic snapshot of multiple files.
 *
 * @code
 * Generator::Config config;
 * config.responseFile = "flags.rsp";
 * config.headerList = "headers.txt";
 * config.outputDir = "entropy_reflect/Debug";
 * config.name = "entropy_core";
 * config.resourceDir = ENTROPY_REFLECT_RESOURCE_DIR;
 * config.moduleDir = ENTROPY_REFLECT_MODULE_DIR;
 * config.targets = {"C"};
 * config.prefix = "Entropy";
 * Generator generator(std::move(config));
 * if (!generator.run()) {
 *     return 1;
 * }
 * @endcode
 */
class Generator
{
public:
    /**
     * @brief Inputs and outputs of one run
     *
     * Direct inputs and extension factories support library consumers. Relative
     * paths resolve against the process working directory.
     */
    struct Config
    {
        std::filesystem::path responseFile;  ///< Optional compiler arguments, one per line; CMake SHELL: groups expand
        std::filesystem::path headerList;    ///< Absolute header paths, one per line
        std::filesystem::path outputDir;     ///< Receives the outputs and <name>.description.json
        std::string name;                    ///< Output base name, [a-z][a-z0-9_]*
        std::filesystem::path resourceDir;   ///< Clang resource directory (must contain include/)
        std::filesystem::path sourceRoot;    ///< Headers and locations under it are written relative to it
        std::vector<std::string> select;     ///< Annotation names whose declarations the description roots on
        std::vector<std::string> describe;   ///< Qualified names the description also roots on

        std::vector<std::filesystem::path> templateSets;  ///< Project sets the binder renders; each set.jsonc's
                                                          ///< view names a module
        std::filesystem::path profile;                    ///< Optional project profile the binder merges over the sets
        std::filesystem::path manifest;                   ///< Unit manifest listing the seams and outputs
        std::string prefix;                ///< C name prefix, [A-Z][A-Za-z0-9]*, for built-in binding modules
        std::string library;               ///< Library the bindings load; may be empty
        std::vector<std::string> targets;  ///< Modules whose default sets the binder renders, by name
        std::filesystem::path moduleDir;   ///< Holds <module name>/templates, each module's default set

        std::filesystem::path
            descriptionFile;  ///< Optional saved description; bypasses parsing and leaves it unchanged
        std::vector<std::filesystem::path>
            headers;                         ///< Direct library inputs, used instead of headerList when nonempty
        std::vector<std::string> arguments;  ///< Direct compiler arguments; used instead of responseFile when nonempty
        std::vector<Volary::Core::Bind::GeneratorFactory> modules;  ///< Downstream module factories, instantiated for each generation
        std::vector<std::shared_ptr<const IReflectionExtension>>
            extensions;  ///< Compiler fact extensions for this parse
    };

    /** @brief An owning description and its parse dependencies, independent of Clang's lifetime. */
    struct DescriptionResult
    {
        bool succeeded = false;  ///< True only after parsing and description validation succeed
        Volary::Core::Bind::Json description;  ///< Compiler facts and persisted downstream extensions
        std::vector<std::filesystem::path> dependencies;  ///< Files read by the parse
        std::vector<Volary::Core::Bind::Diagnostic> diagnostics;        ///< Parse or saved-description diagnostics
    };

    /**
     * @brief Stores the configuration for a generation run
     *
     * @param config Compiler inputs, selection, binding targets and output paths; moved into the generator
     * @note Construction does not parse headers or write files. Call run() to generate the outputs.
     */
    explicit Generator(Config config);

    /**
     * @brief Resolves the running host utility's path, including invocation through PATH
     * @param argumentZero The executable name supplied by the process entry point
     * @return Absolute executable path used to locate installed resources
     */
    [[nodiscard]] static std::filesystem::path executablePath(const char* argumentZero);

    /**
     * @brief Runs the shared command-line frontend with downstream module and compiler extensions
     * @param argc Number of command-line arguments
     * @param argv UTF-8 command-line arguments, including the executable name
     * @param defaults Host-owned factories and resource defaults; explicit arguments override run settings
     * @return Zero on success, nonzero after a reported argument or generation failure
     */
    [[nodiscard]] static int runCommandLine(int argc, char** argv, Config defaults);

    /**
     * @brief Parses configured headers or loads a saved description without publishing files
     * @return Owned facts and diagnostics; inspect succeeded before generating from them
     * @note Output name and directory are optional. Saved-description and parsing inputs are mutually exclusive.
     */
    [[nodiscard]] DescriptionResult describe() const;

    /**
     * @brief Generates configured outputs from already described declarations
     * @param description Owned by the caller and borrowed only for this call
     * @return Outputs and diagnostics; no files are written
     * @note Validates generated identity; retained parsing inputs and the publication directory are not consumed.
     */
    [[nodiscard]] Volary::Core::Bind::Binder::Result generate(const Volary::Core::Bind::Json& description) const;

    /**
     * @brief Publishes generated files through the shared staging and rollback path
     * @param outputs Files relative to the configured output directory
     * @return True after all changes publish; unchanged files retain their timestamps
     */
    [[nodiscard]] bool publish(const std::vector<Volary::Core::Bind::OutputFile>& outputs) const;

    /**
     * @brief Generates the description, optional bindings and dependency file
     *
     * @return true after every changed output is published; false after a reported parse, generation or write failure
     * @note Diagnostics are logged as each stage completes; see the class documentation for publication recovery.
     */
    [[nodiscard]] bool run();

private:
    /** @brief Parses host defaults and explicit command-line options before shared stage validation. */
    static std::optional<Config> parseArguments(int argc, char** argv, Config config);

    /** @brief Checks the shared output basename grammar, [a-z][a-z0-9_]*. */
    static bool isValidName(std::string_view name);

    /** @brief Checks the shared C identifier prefix grammar, [A-Z][A-Za-z0-9]*. */
    static bool isValidPrefix(std::string_view prefix);

    /** @brief Validates the effective parse mode without requiring publication or generation settings. */
    static bool validateInputs(const Config& config, Volary::Core::Bind::Report& report);

    /** @brief Validates identity used by generated files and language identifiers. */
    static bool validateOutputIdentity(const Config& config, Volary::Core::Bind::Report& report);

    /** @brief Validates publication settings and binding options used by a complete run. */
    static bool validateRun(const Config& config, Volary::Core::Bind::Report& report);

    /**
     * @brief Encodes a native filesystem path as UTF-8 for LLVM and generated text
     * @param path Native path; conversion does not depend on the Windows code page
     * @return UTF-8 path with portable separators
     */
    static std::string pathText(const std::filesystem::path& path);

    /** @brief Logs returned diagnostics for the command-line generation path. */
    static void reportDiagnostics(const std::vector<Volary::Core::Bind::Diagnostic>& diagnostics);

    /**
     * @brief Whole file as bytes; nullopt when it cannot be read.
     */
    static std::optional<std::string> readTextFile(const std::filesystem::path& path);

    /**
     * @brief Non-empty lines of a file with a trailing '\r' trimmed; nullopt when it cannot be read.
     */
    static std::optional<std::vector<std::string>> readLines(const std::filesystem::path& path);

    /**
     * @brief Source of the synthetic translation unit: one #include per header, in list order.
     */
    static std::string buildTranslationUnit(const std::vector<std::filesystem::path>& headers);

    /**
     * @brief Creates a staged file exclusively; false for colliding names or incomplete writes.
     */
    static bool writeTextFile(const std::filesystem::path& path, const std::string& text);

    /**
     * @brief Escapes an absolute, forward-slash path for CMake's Make-style dependency file reader.
     */
    static std::string dependencyPath(const std::filesystem::path& path);

    Config _config;  ///< Paths and name for the run
};

}  // namespace Volary::Core::Reflect
