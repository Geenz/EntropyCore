/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

/**
 * @file Binder.h
 * @brief Coordinates declaration selection, language views and template rendering
 *
 * A run builds each required language module once and renders all of its selected
 * template sets. Outputs and diagnostic reports are returned as owned values.
 */

#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "IGeneratorModule.h"
#include "Report.h"

namespace Volary::Core::Bind
{

class IGeneratorModule;
struct ModuleRun;

/**
 * @brief Reusable binding coordinator with an owned run configuration
 *
 * Each run creates its own selection, reports, renderer and language modules.
 * The supplied description is borrowed only while run() executes.
 */
class Binder
{
public:
    /**
     * @brief Owned names, paths and target selections used by a binder run
     */
    struct Config
    {
        std::string name;                                 ///< Output base name
        std::string prefix;                               ///< C name prefix
        std::string library;                              ///< Library the bindings load; may be empty
        std::vector<std::filesystem::path> templateSets;  ///< Project sets; each set.jsonc's view names a module
        std::filesystem::path profile;                    ///< Optional project profile
        std::filesystem::path manifest;                   ///< Unit manifest listing the seams and outputs
        std::vector<std::string> targets;                 ///< Modules whose default sets render, from --generate
        std::filesystem::path moduleDir;                  ///< Holds <module name>/templates, each module's default set
        std::vector<GeneratorFactory> modules;            ///< Downstream factories, added to the built-in modules
    };

    /**
     * @brief Owned outputs and diagnostics of a completed binder run
     *
     * Reported validation errors leave succeeded false and files empty. Diagnostics
     * remain available on failure; warnings alone do not fail a run.
     */
    struct Result
    {
        bool succeeded = false;
        std::vector<OutputFile> files;
        std::vector<Diagnostic> diagnostics;
    };

    /**
     * @brief Stores the configuration for subsequent binding runs
     * @param config Run settings copied or moved into this binder
     */
    explicit Binder(Config config);

    /**
     * @brief Selects declarations, builds required language views and renders their template sets
     *
     * The returned files contain each set's outputs followed by the exports, compatibility
     * and bound-view reports. This method collects file contents without writing them.
     *
     * @param description Reflected description borrowed for the duration of the call
     * @return Run status and diagnostics; files is empty on reported errors
     * @note Expected template and filesystem rendering failures become located diagnostics.
     *       Unexpected module exceptions and allocation failures propagate to the caller.
     */
    [[nodiscard]] Result run(const Json& description) const;

private:
    static constexpr size_t NO_INDEX = std::numeric_limits<size_t>::max();

    /** @brief Keeps each module's template admission and callback context together. */
    struct ModuleState;

    /** @brief Releases dependent modules before the completed products they borrow. */
    struct ModuleLifetime;

    /**
     * @brief Serializes the run identity, completed producer facts and renderer views
     * @param views Optional template projections keyed by module name
     * @param products Equivalent JSON from each successfully completed producer
     */
    [[nodiscard]] std::string boundText(const Json& views, const Json& products) const;

    /**
     * @brief Serializes identity-keyed contributions from completed modules as the exports report
     */
    [[nodiscard]] std::string exportsText(const std::vector<std::unique_ptr<IGeneratorModule>>& modules,
                                          const std::vector<ModuleState>& states) const;

    /**
     * @brief Loads and admits one template set into its selected module's state
     * @param requireParent Defaults require an exact parent; project sets may omit it.
     * @param requiredOwner Inferred parent defaults must select this module; NO_INDEX allows any registered view.
     * @param emitTemplates Whether to render this set in addition to retaining its shared policy.
     */
    static void admitSet(const std::filesystem::path& directory, bool requireParent, size_t requiredOwner,
                         const std::vector<std::unique_ptr<IGeneratorModule>>& modules,
                         std::vector<ModuleState>& states, Report& report, bool emitTemplates = true);

    /**
     * @brief Finds a registered module by name, returning NO_INDEX when absent
     */
    [[nodiscard]] static size_t moduleIndexOf(const std::vector<std::unique_ptr<IGeneratorModule>>& modules,
                                              std::string_view name);

    /**
     * @brief Joins module names in registration order for diagnostics
     */
    [[nodiscard]] static std::string registeredNamesOf(const std::vector<std::unique_ptr<IGeneratorModule>>& modules);

    /** @brief Creates the run-owned built-in modules, then the configured modules. */
    [[nodiscard]] std::vector<std::unique_ptr<IGeneratorModule>> createGeneratorModules() const;

    /** @brief Validates names and dependencies, then orders modules with their parents first. */
    static void orderModules(std::vector<std::unique_ptr<IGeneratorModule>>& modules, Report& report);

    Config _config;
};

}  // namespace Volary::Core::Bind
