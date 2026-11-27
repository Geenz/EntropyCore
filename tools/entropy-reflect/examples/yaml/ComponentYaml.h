/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/**
 * @file ComponentYaml.h
 * @brief Example downstream generator for a component's scalar preset values
 */

#pragma once

#include <EntropyReflect/IGeneratorModule.h>

namespace Example
{

/**
 * @brief Emits public nonstatic fields with compiler-evaluated scalar initializers
 *
 * The exact qualified class name is supplied by the caller. Private state stays
 * in the description but is excluded from this preset policy. Missing constants,
 * unsupported types and duplicate output names fail generation.
 */
class ComponentYaml final : public Volary::Core::Bind::IGeneratorModule
{
public:
    /** @brief Stores the qualified name of the single component to emit. */
    explicit ComponentYaml(std::string component);

    /** @brief Identifies this downstream module independently of C bindings. */
    [[nodiscard]] std::string_view name() const noexcept override;

    /** @brief Requires completed reflection facts without introducing C binding policy. */
    [[nodiscard]] std::string_view parentName() const noexcept override
    {
        return "Reflect";
    }

    /** @brief Registers field renaming, binding the optional source tag when its declaration is present. */
    void registerAnnotations(Volary::Core::Bind::Annotations& annotations) const override;

    /** @brief Produces component.yaml through the shared output publication contract. */
    [[nodiscard]] std::vector<Volary::Core::Bind::OutputFile> emit(const Volary::Core::Bind::ModuleRun& run, const Volary::Core::Bind::Json& view) const override;

private:
    std::string _component;  ///< Exact source qualified class name
};

}  // namespace Example
