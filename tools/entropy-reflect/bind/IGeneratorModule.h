/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 */

/**
 * @file IGeneratorModule.h
 * @brief Generator extension interface and borrowed context for one generation run
 *
 * Modules are owned by one binding run and built in parent-before-child order.
 * The shared context borrows run-local state and completed module instances.
 */

#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "Description.h"
#include "Annotations.h"
#include "OutputFile.h"
#include "Report.h"

namespace Volary::Core::Bind
{

class IGeneratorModule;
class Description;
class Report;
class Annotations;
class Renderer;
class ReflectLanguageModule;

/**
 * @brief Checked, immutable product borrowed from a completed generator
 *
 * Typed and JSON interfaces describe the same producer-owned facts. Both objects
 * must remain stable until the run ends. Type identity uses a linked-host token,
 * without RTTI; independently loaded dynamic plugins are not an ABI contract.
 */
class CompletedProduct
{
public:
    /** @brief Creates an absent product. */
    CompletedProduct() = default;

    /** @brief Borrows stable typed facts and their supported JSON representation. */
    template<class T>
    [[nodiscard]] static CompletedProduct borrow(const T& value, const Json& json,
                                                  const Annotations::Facts* annotations = nullptr) noexcept
    {
        CompletedProduct product;
        product._value = &value;
        product._type = &sType<std::remove_cv_t<T>>;
        product._json = &json;
        product._annotations = annotations;
        return product;
    }

    /** @brief Returns the immutable product when its published type matches T, ignoring top-level cv. */
    template<class T>
    [[nodiscard]] const T* get() const noexcept
    {
        return _type == &sType<std::remove_cv_t<T>> ? static_cast<const T*>(_value) : nullptr;
    }

    /** @brief Borrows the producer's equivalent JSON, or nullptr for an absent product. */
    [[nodiscard]] const Json* json() const noexcept
    {
        return _json;
    }

    /** @brief Borrows neutral annotation inputs published by this producer, when supported. */
    [[nodiscard]] const Annotations::Facts* annotations() const noexcept
    {
        return _annotations;
    }

private:
    template<class T>
    inline static unsigned char sType = 0;

    const void* _value = nullptr;
    const void* _type = nullptr;
    const Json* _json = nullptr;
    const Annotations::Facts* _annotations = nullptr;
};

/** @brief Creates a fresh generator instance owned by one binder run. */
using GeneratorFactory = std::function<std::unique_ptr<IGeneratorModule>()>;

/**
 * @brief Shared state borrowed by language modules during one binding run
 *
 * report and renderer remain owned by the binder run. Only the root reflection
 * module receives input facts; dependent generators consume their completed parent.
 * Checked product access exposes only the declared parent, independent of sibling
 * execution order. Borrowed products remain valid until the run ends.
 */
struct ModuleRun
{
    Report* report = nullptr;
    const Renderer* renderer = nullptr;
    const Annotations* annotations = nullptr;  ///< This module's meanings interpreted from its immediate parent's neutral inputs
    std::string name;
    std::string prefix;
    std::string library;
    std::filesystem::path profile;
    std::filesystem::path manifest;
    std::vector<std::string> compatAliases;                           ///< Aliases owned by this module's sets
    std::filesystem::path setDirectory;                                ///< The running module's default set

    /** @brief Reports whether this module successfully built, rendered and emitted its outputs. */
    [[nodiscard]] bool published() const noexcept
    {
        return _published;
    }

    /** @brief Reports whether this run requested this module's template artifacts. */
    [[nodiscard]] bool emitsTemplates() const noexcept
    {
        return _emitsTemplates;
    }

    /** @brief Borrows the exact typed parent product; absent or incompatible products report an error. */
    template<class T>
    [[nodiscard]] const T* completed(std::string_view producer) const;

    /** @brief Borrows the same parent product through supported JSON; errors are recorded in report. */
    [[nodiscard]] const Json* completedJson(std::string_view producer) const;

private:
    friend class Binder;
    friend class ReflectLanguageModule;
    const Description* _input = nullptr;  ///< Raw input is private to reflection completion
    std::string _parent;  ///< The sole declared input product
    std::map<std::string, CompletedProduct, std::less<>> _products;  ///< Successful producer-owned facts
    bool _published = false;
    bool _emitsTemplates = false;

    /** @brief Finds a visible published product and diagnoses missing or failed producers. */
    [[nodiscard]] CompletedProduct productOf(std::string_view producer) const;
};

/**
 * @brief Builds one target language view and contributes its report metadata
 *
 * The binder prepares and builds required modules once, with parents completed
 * before children. Module state remains available through final report collection.
 */
class IGeneratorModule
{
public:
    /** @brief Modules are run-owned; their stable address and borrowed state must not be copied or moved. */
    IGeneratorModule() = default;
    IGeneratorModule(const IGeneratorModule&) = delete;
    IGeneratorModule& operator=(const IGeneratorModule&) = delete;
    IGeneratorModule(IGeneratorModule&&) = delete;
    IGeneratorModule& operator=(IGeneratorModule&&) = delete;
    virtual ~IGeneratorModule() = default;

    /**
     * @brief Identifies the target language generated by this module
     * @return Module-owned target name, such as "Reflect", "C" or "CSharp"
     */
    [[nodiscard]] virtual std::string_view name() const noexcept = 0;

    /**
     * @brief Identifies this module's required parent
     * @return Module-owned parent name, or an empty view for the root module
     */
    [[nodiscard]] virtual std::string_view parentName() const noexcept
    {
        return {};
    }

    /**
     * @brief Publishes this module's stable completed facts in typed and JSON forms
     * @return Borrowed product, or an empty product when this module has no public product
     * @note The binder makes products available only after successful rendering and emission.
     */
    [[nodiscard]] virtual CompletedProduct completedProduct() const noexcept
    {
        return {};
    }

    /** @brief Requests a default template set when the module is selected by name. */
    [[nodiscard]] virtual bool usesTemplates() const noexcept
    {
        return false;
    }

    /** @brief Overrides the module's default resource directory; empty uses the run's module directory. */
    [[nodiscard]] virtual std::filesystem::path templateDirectory() const
    {
        return {};
    }

    /**
     * @brief Lists top-level profile sections understood by this module
     * @return Owned list used by the binder to validate accepted profile keys
     */
    [[nodiscard]] virtual std::vector<std::string> profileKeys() const
    {
        return {};
    }

    /**
     * @brief Prepares this module's private selection or policy before building its view
     * @param run Borrowed run context with declared parent product, report and renderer
     * @note Called once for each required module, after its parent has built. Validation
     *       errors must be recorded in run.report; the binder stops when the report fails.
     */
    virtual void prepareSelection(ModuleRun&)
    {
    }

    /**
     * @brief Attaches this requested module's interpretations to its completed parent's annotation syntax
     * @note Typed tags require matching project-owned syntax. Registration cannot change completed
     *       occurrence boundaries or another owner's meaning. Whole-marker and programmatic meanings
     *       retain their existing boundaries and need no additional tag declaration.
     */
    virtual void registerAnnotations(Annotations&) const
    {
    }

    /**
     * @brief Loads module rules and constructs the view consumed by its templates
     * @param run Borrowed run context after prepareSelection, with completed parent product
     * @return Owned template view; callers must check run.report before using it
     * @note The module may retain intermediate state for descendants and report contributions.
     *       Borrowed run data must not be retained beyond the binding run.
     */
    [[nodiscard]] virtual Json buildView(ModuleRun&)
    {
        return Json::object();
    }

    /**
     * @brief Produces owned files without requiring templates or writing them
     * @param run Borrowed description, diagnostics and completed parents
     * @param view This module's completed optional template view
     * @return Relative output paths and file contents, published by the shared generator
     */
    [[nodiscard]] virtual std::vector<OutputFile> emit(const ModuleRun&, const Json&) const
    {
        return {};
    }

    /**
     * @brief Builds this module's independently owned compatibility contribution
     * @param run Borrowed context after all required views have built
     * @param compat Empty object populated by this module; keys must not overlap another module's contribution
     * @note The binder invokes this on every registered module, including unbuilt modules;
     *       contributions must account for whether the module participated in the run.
     */
    virtual void contributeCompat(const ModuleRun&, Json&) const
    {
    }

    /**
     * @brief Adds this module's export metadata to the shared report
     * @param run Borrowed context after all required views have built
     * @param exports Exports object with types joined by source declaration id and representation kind
     * @note The binder invokes this on every registered module, including unbuilt modules.
     *       Each receives an empty contribution and owns its noncommon keys. Type entries
     *       join by (id, kind); qualified may repeat only when it agrees.
     *       An optional type_defaults object fills missing keys on merged type entries
     *       (for example inactive cs:null); it is not part of the serialized output.
     */
    virtual void contributeExports(const ModuleRun&, Json&) const
    {
    }

    /**
     * @brief Creates the common fields of an exported type entry
     * @param id Source declaration identity, including the alias identity for a callable helper
     * @param kind Export kind, such as record or enum
     * @param qualified Qualified source name
     * @return Owned JSON object that modules may extend with additional keys
     */
    [[nodiscard]] static Json exportedType(const std::string& id, const std::string& kind, const std::string& qualified);
};

inline CompletedProduct ModuleRun::productOf(std::string_view producer) const
{
    const auto found = _products.find(producer);
    if (_parent == producer && found != _products.end())
    {
        const CompletedProduct product = found->second;
        if (product.json() != nullptr)
        {
            return product;
        }
    }
    if (report != nullptr)
    {
        report->error(Json(), "completed product '" + std::string(producer) +
                                 "' is unavailable: require a successful declared parent with a published product");
    }
    return {};
}

template<class T>
const T* ModuleRun::completed(std::string_view producer) const
{
    const CompletedProduct product = productOf(producer);
    const T* result = product.get<T>();
    if (result == nullptr && product.json() != nullptr && report != nullptr)
    {
        report->error(Json(), "completed product '" + std::string(producer) + "' has an incompatible type");
    }
    return result;
}

inline const Json* ModuleRun::completedJson(std::string_view producer) const
{
    return productOf(producer).json();
}

}  // namespace Volary::Core::Bind
