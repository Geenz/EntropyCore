/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

/**
 * @file Renderer.h
 * @brief Renders template sets and lowering partials through inja
 *
 * Rendering returns owned text and does not write output files. Template errors
 * carry the path of the failing template or rendering entry point.
 */

#pragma once

#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "Description.h"
#include "OutputFile.h"

namespace inja
{
class FunctionStorage;
struct LexerConfig;
struct Template;
}  // namespace inja

namespace Volary::Core::Bind
{

class Report;

/**
 * @brief Stateless renderer for template sets and lowering partials
 *
 * Each call creates its own inja environment, resolves includes relative to the
 * supplied template directory and normalizes rendered line endings.
 */
class Renderer
{
public:
    /** @brief Expected template failure, distinguished from exceptions thrown by downstream module code. */
    class Error : public std::runtime_error
    {
    public:
        using std::runtime_error::runtime_error;
    };

    /**
     * @brief Validates a template set and renders its top-level templates
     *
     * Every recursive *.inja file is syntax checked; only top-level files become
     * outputs. Rendering trims blocks, strips leading block whitespace and normalizes CRLF to LF.
     *
     * @param setDirectory Root directory used to resolve templates and includes
     * @param data Template view copied into the rendering engine for this call
     * @param name Output basename prepended to each top-level template stem
     * @return Owned file contents named <name>.<stem>, in template path order
     * @throws std::runtime_error If a template fails or no top-level template exists
     * @note Filesystem traversal exceptions propagate; this method does not write files.
     */
    [[nodiscard]] std::vector<OutputFile> renderSet(const std::filesystem::path& setDirectory, const Json& data,
                                                    const std::string& name) const;

private:
    friend class Binder;

    std::set<std::filesystem::path>* _dependencies = nullptr;

    /** @brief Receives warnings templates report in the current run. */
    Report* _report = nullptr;

    /** @brief Records one source read in the current run. */
    void noteDependency(const std::filesystem::path& path) const;

    /**
     * @brief Applies the whitespace settings shared by every template environment
     */
    static void configureEnvironment(inja::LexerConfig& configuration);

    /**
     * @brief Registers the callbacks every template in a set may call
     */
    void configureFunctions(inja::FunctionStorage& functions, const std::filesystem::path& setDirectory) const;

    /**
     * @brief Collects every recursive inja template relative to its set directory, in path order
     */
    [[nodiscard]] static std::vector<std::filesystem::path> templateFiles(const std::filesystem::path& setDirectory);

    /**
     * @brief Normalizes rendered CRLF line endings to LF
     */
    [[nodiscard]] static std::string withLineFeeds(std::string_view text);

    /**
     * @brief Parses and renders a template, associating failures with its entry path
     */
    [[nodiscard]] std::string renderTemplate(std::map<std::string, inja::Template>& templates,
                                                    const std::filesystem::path& templatePath,
                                                    const nlohmann::json& data,
                                                    const inja::FunctionStorage& functions) const;
};

}  // namespace Volary::Core::Bind
