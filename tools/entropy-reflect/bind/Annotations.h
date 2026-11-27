/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/**
 * @file Annotations.h
 * @brief Validates and interprets downstream annotations without changing compiler facts
 */

#pragma once

#include "Description.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace Volary::Core::Bind
{

class Report;

/**
 * @brief Owns annotation definitions and effective values for one generation run
 *
 * Source markers and saved programmatic additions share argument, target and conflict
 * validation. Unregistered raw source annotations and opaque extension facts remain
 * available without interpretation. A host may preserve additions owned by absent
 * providers for replay. The description remains immutable; effective values retain every origin.
 */
class Annotations
{
public:
    /**
     * @brief Neutral annotation inputs carried by each completed product
     *
     * This projection contains declaration metadata, source occurrences and persisted
     * additions. It contains no provider interpretation or compiler type graph.
     */
    class Facts
    {
    public:
        /** @brief Creates an empty annotation product. */
        Facts();

        /** @brief Projects source annotation operands without accepting caller-supplied completion results. */
        explicit Facts(const Description& description);

        /** @brief Copies an existing completed annotation envelope for a downstream product. */
        explicit Facts(const Json& serialized);

        /** @brief Finds supported source metadata by declaration identity. */
        [[nodiscard]] const Json* findDeclaration(std::string_view identity) const;

        /** @brief Visits each declaration's supported annotation metadata once. */
        void visitDeclarations(const std::function<void(const Json&)>& visitor) const;

        /** @brief Borrows the equivalent supported JSON envelope. */
        [[nodiscard]] const Json& json() const noexcept
        {
            return _json;
        }

    private:
        friend class Annotations;
        friend struct LoweredView;

        /** @brief Requires the root's completed occurrence boundaries before downstream interpretation. */
        [[nodiscard]] bool validateCompleted(Report& report) const;

        Json _json;
        Json _definitionOccurrences = Json::array();  ///< Source definition vehicles, never markers or declaration annotations
        bool _completed = false;  ///< Set by the completed-product constructor, never inferred from input JSON keys.
    };

    /** @brief Compiler constant categories accepted by one annotation operand. */
    enum class ArgumentKind
    {
        String,
        Boolean,
        Integer,
        UnsignedInteger,
        FloatingPoint,
        Declaration
    };

    /** @brief One downstream-owned meaning, optionally bound to a source marker or typed tag. */
    struct Definition
    {
        std::string name;                     ///< Unique semantic identity used by programmatic additions
        std::string marker;                   ///< Raw clang::annotate name; empty accepts only programmatic additions
        std::string tag;                      ///< Declaration id or registration name; empty binds the whole nonempty marker
        std::vector<std::string> targets;     ///< Permitted described declaration kinds
        std::vector<ArgumentKind> arguments;  ///< Exact operands after the tag, in order
        std::function<Json(const Json&, const Json&, Report&)> interpret;  ///< Declaration and typed values to result
        bool composite = false;  ///< Whole-marker interpreter validates its remaining operands after registered tags
        std::string role;         ///< Optional consumer role associated with the resolved tag id, such as C.Purpose.Getter
        bool optionalTag = false; ///< An absent source tag leaves this meaning available for programmatic additions
        std::string owner;        ///< Generator owning interpretation; project syntax never assigns reserved roles
    };

    /** @brief Projects neutral inputs from a description and borrows its report. */
    Annotations(const Description& description, Report& report);

    /** @brief Interprets only this module's definitions against its immediate parent's neutral facts. */
    Annotations(const Facts& facts, Report& report);

    /** @brief Borrows source facts while an owning provider registers its annotation definitions. */
    [[nodiscard]] const Facts& facts() const noexcept
    {
        return _facts;
    }

    /** @brief Attaches interpretation to matching completed syntax; standalone callers may declare syntax before completion. */
    bool addDefinition(Definition definition);

    /**
     * @brief Persists declarative annotation syntax independently of the host's linked generators
     * @param description Compiler document to extend before generation
     * @param definition Source syntax; the interpreter and reserved consumer roles are not persisted
     * @param owner Generator owning this meaning
     * @param report Receives invalid syntax or conflicting declarations
     * @return true after persisting matching syntax; false without changing the document
     * @note An explicit whole-marker grammar owns its operands; conventional typed syntax only supplies a fallback.
     */
    static bool addDefinition(Json& description, Definition definition, std::string owner, Report& report);

    /** @brief Tests whether a raw annotation name is the reserved vehicle that carries annotation syntax declarations. */
    [[nodiscard]] static bool isDefinitionVehicle(std::string_view name);

    /** @brief Returns the complete diagnostic for invalid declarative definition syntax, or nothing when it is well formed. */
    [[nodiscard]] static std::optional<std::string> malformedDefinition(const Json& value, bool completed = false);

    /** @brief Checks a vehicle's source operands (one string holding a JSON definition); returns the complete diagnostic. */
    [[nodiscard]] static std::optional<std::string> malformedSourceDefinition(const Json& arguments);

    /**
     * @brief Validates registered source and persisted annotations and computes effective values
     * @param requireRegistered Diagnoses unknown persisted meanings when true; otherwise preserves them uninterpreted.
     */
    bool resolve(bool requireRegistered = true);

    /** @brief Returns an interpreted value, or nullptr when the annotation was not applied. */
    [[nodiscard]] const Json* find(std::string_view declaration, std::string_view name) const;

    /** @brief Returns the source/programmatic origins of an effective value, or nullptr when absent. */
    [[nodiscard]] const Json* provenance(std::string_view declaration, std::string_view name) const;

    /** @brief Borrows every effective annotation value and origin in its supported JSON envelope. */
    [[nodiscard]] const Json& json() const noexcept
    {
        return _values;
    }

    /**
     * @brief Persists a programmatic annotation in the same description artifact
     * @param description Owning document to extend before constructing a borrowed Description
     * @param declaration Target declaration or member identity
     * @param name Registered semantic annotation name
     * @param arguments Array of typed compiler-value objects, without source constant wrappers
     * @param provider Nonempty identity of the extension supplying the annotation
     * @param report Receives malformed additions; module-specific validation occurs during resolve()
     * @param owner Optional generator owning the meaning; independent of the supplying provider
     * @return true after adding an owned invocation; false without changing the document
     */
    static bool add(Json& description, std::string declaration, std::string name, Json arguments,
                    std::string provider, Report& report, std::string owner = {});

    /** @brief Borrows the completed C operand projection of a source occurrence after resolve(). */
    [[nodiscard]] Json bindingMarker(const Json& annotation) const;

    /** @brief Returns the explicitly registered consumer role of a declaration, independent of provider execution. */
    [[nodiscard]] std::string roleOf(std::string_view declaration) const;

private:
    friend class Binder;
    friend class ReflectLanguageModule;
    friend class Selector;

    /** @brief Serializes completed project syntax and source occurrence boundaries. */
    [[nodiscard]] Facts completedFacts() const;

    /** @brief Reuses this module's registered identities without executing another provider. */
    void copyDefinitions(const Annotations& registered);

    /** @brief One registered invocation and its half-open source argument range. */
    struct Invocation
    {
        const Definition* definition;  ///< Registry-owned meaning
        size_t begin;                  ///< Marker's first argument, including a typed tag when present
        size_t arguments;              ///< First operand after the optional tag
        size_t end;                    ///< One past the last available declared operand
    };

    /** @brief Partitions registered source invocations by their declared arity for interpretation and filtering. */
    [[nodiscard]] std::vector<Invocation> invocationsOf(const Json& annotation) const;

    /** @brief Loads declaration/API syntax and the fixed producer vocabulary before consumer registration. */
    void readDefinitions();

    /** @brief Reads the declarative subset of Definition; source tags supply their own declaration identity. */
    bool readDefinition(const Json& value, const Json& location, std::string tag = {}, bool completed = false);

    /** @brief Serializes one definition with its written or completed tag identity, without interpretation. */
    [[nodiscard]] static Json definitionJson(const Definition& definition, const std::string& tag);

    /** @brief Completes source ranges once and preserves an unknown tail without guessing its operand extent. */
    [[nodiscard]] Json completeMarker(const Json& annotation, const Json& declaration) const;

    /** @brief Tests a compiler constant against one registered operand kind. */
    static bool accepts(const Json& value, ArgumentKind kind);

    /** @brief Checks compiler numeric spelling without converting or narrowing its precision. */
    static bool acceptsNumber(std::string_view value, ArgumentKind kind);

    /** @brief Interprets one validated invocation and merges equal values, diagnosing conflicting values. */
    void apply(const Definition& definition, const Json& declaration, const Json& arguments,
               const Json& origin, const Json& location);

    /** @brief Finds the effective-value envelope without inserting a missing key. */
    const Json* entry(std::string_view declaration, std::string_view name) const;

    /** @brief Resolves a declaration operand's name from its identity, including scoped and unscoped enumerators. */
    [[nodiscard]] std::string declarationName(const Json& operand) const;

    std::unique_ptr<Facts> _ownedFacts;
    const Facts& _facts;
    Report& _report;
    std::vector<Definition> _definitions;
    std::map<std::string, std::string> _tagIdentities;  ///< Definition names to resolved declaration ids
    std::set<std::string> _conventionalDefinitions;  ///< Derived syntax displaced by an explicit whole-marker grammar
    std::string _provider; ///< Provider registering or interpreting this module's definitions
    bool _neutral = true; ///< Only the reflection stage reports unowned unknown meanings
    Json _completedFacts; ///< Producer-owned syntax and completed source occurrences forwarded to consumers
    Json _values = Json::object();
};

}  // namespace Volary::Core::Bind
