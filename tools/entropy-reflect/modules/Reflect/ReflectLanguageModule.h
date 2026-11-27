/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 */

/**
 * @file ReflectLanguageModule.h
 * @brief The Reflect module: the reflect view of the bound records and the base of the compatibility file
 */

#pragma once

#include <string>
#include <memory>
#include <string_view>
#include <vector>

#include "IGeneratorModule.h"

namespace Volary::Core::Bind
{

class ReflectView;

/**
 * @brief Root language module for reflection views and compatibility baselines
 *
 * Reflection completes before language and data generators. It publishes the
 * immutable Description and owns its table projection independently of C lowering.
 */
class ReflectLanguageModule : public IGeneratorModule
{
public:
    /** @brief Owns the run-local reflection projection. */
    ReflectLanguageModule();
    ~ReflectLanguageModule() override;

    /** @brief Publishes the completed source facts used by language and schema generators. */
    [[nodiscard]] CompletedProduct completedProduct() const noexcept override;

    /** @brief Renders the built-in reflection template set. */
    [[nodiscard]] bool usesTemplates() const noexcept override
    {
        return true;
    }

    /**
     * @brief Identifies the reflection generation module
     * @return Static module name "Reflect".
     */
    [[nodiscard]] std::string_view name() const noexcept override;

    /**
     * @brief Builds the reflection template view from completed source facts
     * @param run Run with valid index and report pointers.
     * @return Owned reflection view of the selected records and marked fields.
     * @note Unspellable fields are reported and omitted; check the report before use.
     */
    [[nodiscard]] Json buildView(ModuleRun& run) override;

    /**
     * @brief Produces the reflection-owned portion of the compatibility baseline
     * @param run Run with valid report and publication state.
     * @param compat Empty module contribution populated with reflection facts.
     * @note Unspellable entries are reported and omitted; check the report before saving.
     */
    void contributeCompat(const ModuleRun& run, Json& compat) const override;

    /**
     * @brief Exports the selected source declarations before language-specific augmentation
     * @param run Run context containing this phase's publication state.
     * @param exports Export object receiving source identities and generated symbol names.
     */
    void contributeExports(const ModuleRun& run, Json& exports) const override;

private:
    /** @brief Finalizes neutral membership, annotation provenance and public identity in the existing document. */
    void complete(const Description& input, const Annotations& annotations, Report& report);

    Json _facts;  ///< Sole backing store for completed reflection and its JSON interface
    Annotations::Facts _annotationFacts;  ///< Neutral metadata forwarded through completed products
    std::vector<std::string> _compatAliases;  ///< Built-in reflection policy plus explicit project aliases
    std::unique_ptr<Description> _description;  ///< Index over the immutable completed store
    std::unique_ptr<ReflectView> _view;           ///< Reflection-owned table and compatibility projection
};

}  // namespace Volary::Core::Bind
