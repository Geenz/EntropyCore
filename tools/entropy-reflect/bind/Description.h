/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

/**
 * @file Description.h
 * @brief Borrows reflected declarations and interprets compiler description facts
 */

#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace Volary::Core::Bind
{

using Json = nlohmann::ordered_json;
class Report;
class Annotations;
class Description;
class DeclarationView;

/**
 * @brief Read-only semantic type occurrence over the original compiler JSON
 *
 * Views borrow their Description and JSON nodes. Keep that document alive and
 * unmodified. json() preserves every compiler and downstream extension fact.
 */
class TypeView
{
public:
    /** @brief Creates an absent type occurrence. */
    TypeView() = default;
    /** @brief Borrows a type object; null or nonobject nodes yield an absent view. */
    TypeView(const Description& description, const Json* node);
    /** @brief Tests whether this view contains a described type. */
    [[nodiscard]] explicit operator bool() const noexcept;
    /** @brief Borrows all original type facts, or JSON null for an absent view. */
    [[nodiscard]] const Json& json() const noexcept;
    /** @brief Returns the compiler's discriminant, such as pointer, alias or record. */
    [[nodiscard]] std::string_view kind() const noexcept;
    /** @brief Returns the directly referenced declaration identity, when any. */
    [[nodiscard]] std::string_view id() const noexcept;
    /** @brief Returns the compiler's original source spelling, when present. */
    [[nodiscard]] std::string_view spelling() const noexcept;
    /** @brief Returns effective const qualification through semantic sugar. */
    [[nodiscard]] bool isConst() const;
    /** @brief Follows the compiler's semantic sugar to its innermost object. */
    [[nodiscard]] TypeView semantic() const;
    /** @brief Resolves this occurrence's directly named declaration by identity. */
    [[nodiscard]] DeclarationView declaration() const;
    /** @brief Follows a pointer or block pointer through sugar to its pointee. */
    [[nodiscard]] TypeView pointee() const;
    /** @brief Follows a reference through sugar to its referee. */
    [[nodiscard]] TypeView referee() const;
    /** @brief Follows an array or vector through sugar to its element type. */
    [[nodiscard]] TypeView element() const;
    /** @brief Returns a function type's result through semantic sugar. */
    [[nodiscard]] TypeView returnType() const;
    /** @brief Enumerates semantic, written and argument type children using typeEdges(). */
    [[nodiscard]] std::vector<TypeView> children() const;

private:

    const Description* _description = nullptr;
    const Json* _node = nullptr;
};

/** @brief Borrowed declaration, member or parameter with semantic relationships. */
class DeclarationView
{
public:
    /** @brief Creates an absent declaration. */
    DeclarationView() = default;
    /** @brief Borrows an original declaration or parameter object. */
    DeclarationView(const Description& description, const Json* node);
    /** @brief Tests whether this view contains a declaration. */
    [[nodiscard]] explicit operator bool() const noexcept;
    /** @brief Borrows every original fact including annotations and arbitrary extensions. */
    [[nodiscard]] const Json& json() const noexcept;
    /** @brief Returns the compiler declaration kind; parameters have no kind field. */
    [[nodiscard]] std::string_view kind() const noexcept;
    /** @brief Returns source identity; parameters without identities return an empty view. */
    [[nodiscard]] std::string_view id() const noexcept;
    /** @brief Returns the declared unqualified name. */
    [[nodiscard]] std::string_view name() const noexcept;
    /** @brief Returns the declared fully qualified name. */
    [[nodiscard]] std::string_view qualifiedName() const noexcept;
    /** @brief Returns the declared access, or empty when no access is recorded. */
    [[nodiscard]] std::string_view access() const noexcept;
    /** @brief Returns a field, variable or parameter type. */
    [[nodiscard]] TypeView type() const;
    /** @brief Returns a function declaration's result type. */
    [[nodiscard]] TypeView returnType() const;
    /** @brief Returns the aliased target or enum's underlying type. */
    [[nodiscard]] TypeView underlyingType() const;
    /** @brief Returns fields in declaration order, retaining every access level. */
    [[nodiscard]] std::vector<DeclarationView> fields() const;
    /** @brief Returns methods in declaration order. */
    [[nodiscard]] std::vector<DeclarationView> methods() const;
    /** @brief Returns constructors in declaration order. */
    [[nodiscard]] std::vector<DeclarationView> constructors() const;
    /** @brief Returns destructors in declaration order. */
    [[nodiscard]] std::vector<DeclarationView> destructors() const;
    /** @brief Returns enumerators in declaration order. */
    [[nodiscard]] std::vector<DeclarationView> enumerators() const;
    /** @brief Returns a callable's ordered parameter objects. */
    [[nodiscard]] std::vector<DeclarationView> parameters() const;
    /** @brief Resolves direct bases in declaration order, omitting unresolved declarations. */
    [[nodiscard]] std::vector<DeclarationView> bases() const;
    /** @brief Resolves the containing declaration for members and callable parameters. */
    [[nodiscard]] DeclarationView owner() const;
    /** @brief Resolves the compiler-recorded primary of a class, function or variable specialization. */
    [[nodiscard]] DeclarationView primaryTemplate() const;
    /** @brief Resolves the partial specialization selected by the compiler, when recorded. */
    [[nodiscard]] DeclarationView selectedPartial() const;
    /** @brief Returns the recorded specialization kind, or empty for a primary or non-template. */
    [[nodiscard]] std::string_view specializationKind() const noexcept;
    /** @brief Resolves the primary's admitted specializations without completing incidental instances. */
    [[nodiscard]] std::vector<DeclarationView> specializations() const;
    /** @brief Borrows an effective annotation from the run's existing annotation registry. */
    [[nodiscard]] const Json* annotation(const Annotations& annotations, std::string_view name) const;

private:
    /** @brief Wraps the existing schema array without copying its objects. */
    [[nodiscard]] std::vector<DeclarationView> members(const char* key) const;
    const Description* _description = nullptr;
    const Json* _node = nullptr;
};

/**
 * @brief One borrowed record declaration and its depth in a base walk
 */
struct SelectStep
{
    const Json* entry = nullptr;
    size_t depth = 0;
};

/**
 * @brief Borrows indexed declarations and interprets compiler description facts
 *
 * Only declaration entries carrying a string id are indexed. Entries remain in
 * the original description; this index neither copies nor extends their lifetime.
 */
class Description
{
public:
    /** @brief The one description format version this tool writes and accepts. */
    static constexpr int FORMAT_VERSION = 6;

    /** @brief Borrows a completed annotation value, or nullptr when this declaration has no such annotation. */
    [[nodiscard]] const Json* annotation(std::string_view declaration, std::string_view name) const;

    /** @brief Recognizes a source or programmatic marker without imposing any backend's applicability rules. */
    [[nodiscard]] bool hasMarker(const Json& declaration, std::string_view marker) const;

    /** @brief Tests whether the configured marker selection includes this declaration. */
    [[nodiscard]] bool isMarked(const Json& declaration) const;

    /** @brief Tests whether a field is selected directly or by the built-in field marker inside a built-in class record. */
    [[nodiscard]] bool isSelectedField(const Json& record, const Json& field) const;

    /** @brief Borrows completed source membership and public identity facts for a record. */
    [[nodiscard]] const Json* reflectionRecord(std::string_view identity) const;

    /** @brief Borrows the root's completed reflection facts; null means completion has not run. */
    [[nodiscard]] const Json* reflection() const;

    /** @brief Computes the stable public reflection key without changing source identity. */
    [[nodiscard]] static std::string compactIdOf(std::string_view publicName);

    /**
     * @brief A structural child containing one type or an ordered list of types
     * @note Template arguments have their own discriminated representation and are
     *       interpreted separately from these direct type children.
     */
    struct TypeChild
    {
        const char* key;  ///< Description field containing the child type
        bool sequence;   ///< True when the field contains an array of types
    };

    /**
     * @brief Describes the immediate type children of a compiler type kind
     * @param kind Type kind emitted by the describer
     * @return Static structural fields; empty for leaf or unsupported kinds
     * @note This describes structure only. Naming, selection and lowering retain
     *       their own policies for supported kinds and semantic sugar.
     */
    [[nodiscard]] static std::span<const TypeChild> typeChildren(std::string_view kind);

    /** @brief The role of a type edge, independent of a consumer's support policy. */
    enum class TypeRole
    {
        Semantic,
        Written,
        TypeArgument,
        ValueArgument,
        TemplateArgument
    };

    /** @brief One borrowed immediate type edge or template declaration argument. */
    struct TypeEdge
    {
        const Json* node;      ///< Child type, or template argument when role is TemplateArgument
        TypeRole role;        ///< Structural meaning of the edge
        const Json* argument;  ///< Enclosing argument, including arguments nested in packs; otherwise null
    };

    /**
     * @brief Enumerates immediate type edges, flattening argument packs without following declaration ids
     * @param node Type node whose semantic, written and template argument children are inspected
     * @return Borrowed edges in schema order; absent and malformed children are omitted
     */
    [[nodiscard]] static std::vector<TypeEdge> typeEdges(const Json& node);

    /**
     * @brief Visits a finite described type tree using the shared edge contract
     * @param node Root type, included in the visit
     * @param visit Returns true to descend, false to prune this occurrence; template declaration arguments are leaves
     * @note Does not resolve declaration ids or instantiate types. Consumers choose their own eligibility policy.
     */
    static void visitTypes(const Json& node, const std::function<bool(const TypeEdge&)>& visit);

    /**
     * @brief Sort key of a declaration: listed header position (unlisted files after, by name), line, column, id.
     */
    using DeclarationOrderKey = std::tuple<size_t, size_t, std::string, long long, long long, std::string>;

    /**
     * @brief Builds a deterministic source-order key for a declaration
     * @param entry Declaration whose location and id supply the key
     * @param headers Listed headers in their intended output order
     * @return Listed-header position, then unlisted filename, line, column and id;
     *         declarations without a location sort after declarations with one
     */
    [[nodiscard]] static DeclarationOrderKey orderKeyOf(const Json& entry, const std::vector<std::string>& headers);

    /**
     * @brief Indexes declarations by id without copying the description
     * @param description Description whose declaration entries are indexed
     * @note The description and indexed entries must remain alive and unmodified while
     *       the index or any pointer obtained from it is in use. Duplicate ids are
     *       ambiguous and cannot be looked up; validateIdentities reports them.
     */
    explicit Description(const Json& description);

    /** @brief Returns read-only semantic views of top-level declarations in stored order. */
    [[nodiscard]] std::vector<DeclarationView> declarations() const;

    /** @brief Resolves a declaration or member identity to its semantic view; ambiguity yields an absent view. */
    [[nodiscard]] DeclarationView declaration(std::string_view id) const;

    /** @brief Borrows arbitrary downstream document extensions; absent extensions return JSON null. */
    [[nodiscard]] const Json& extensions() const noexcept;

    /** @brief Validates the saved document envelope, diagnostics and extension references before generation. */
    [[nodiscard]] static bool validate(const Json& description, Report& report);

    /**
     * @brief Visits top-level declarations and their declared members in source representation order
     * @note Follows only schema declaration arrays, never arbitrary documentation or extension keys.
     */
    void visitDeclarations(const std::function<void(const Json&)>& visit) const;

    /** @brief Finds a top-level declaration or declared member by identity; ambiguous identities return nullptr. */
    [[nodiscard]] const Json* findDeclaration(std::string_view id) const;

    /**
     * @brief Reports ambiguous declaration identities before consumers select declarations
     * @param report Receives one diagnostic per repeated declaration id
     * @return true when every indexed declaration has a unique identity
     */
    [[nodiscard]] bool validateIdentities(Report& report) const;

    /**
     * @brief Looks up an indexed declaration
     * @param id Declaration identity from the description
     * @return Borrowed declaration pointer, or nullptr when no entry has that id
     */
    [[nodiscard]] const Json* find(const std::string& id) const;

    /**
     * @brief Retrieves the original indexed description
     * @return Borrowed reference to the description supplied at construction
     */
    [[nodiscard]] const Json& description() const noexcept;

    /**
     * @brief Walks a record and its resolvable bases in breadth-first order
     * @param record Starting declaration, included at depth zero
     * @param publicOnly Whether non-public inheritance edges are skipped
     * @return Borrowed record pointers and depths; virtual bases appear once,
     *         while repeated nonvirtual bases retain their separate paths
     */
    [[nodiscard]] std::vector<SelectStep> baseWalk(const Json& record, bool publicOnly) const;

    /** @brief Resolves the selected partial specialization or primary that supplied a record's members. */
    [[nodiscard]] const Json* templatePatternOf(const Json& record) const;

    /** @brief Resolves the compiler-recorded pattern declaration of an instantiated member. */
    [[nodiscard]] const Json* patternMemberOf(const Json* pattern, const Json& member) const;
    /** @brief Resolves the innermost containing record identity from recorded compiler scopes. */
    [[nodiscard]] static std::string scopeRecordIdOf(const Json& entry);

    /**
     * @brief Follows one alias, using, decltype, deduced or attributed type step
     * @param node Type node to inspect
     * @return Borrowed semantic target, or nullptr if the node has no non-null target
     */
    [[nodiscard]] static const Json* sugarStep(const Json& node);

    /**
     * @brief Follows one semantic sugar step only when its target is an object
     * @param node Type node to inspect
     * @return Borrowed target object, or nullptr for an absent or non-object target
     */
    [[nodiscard]] static const Json* objectSugarStep(const Json& node);

    /**
     * @brief Follows semantic sugar to its last non-null target
     * @param node Starting type node
     * @return Borrowed innermost step, or node when it has no target
     */
    [[nodiscard]] static const Json& innermostSugar(const Json& node);

    /**
     * @brief Follows semantic sugar while its targets remain objects
     * @param node Starting type node
     * @return Borrowed innermost object step, or node when no object target exists
     */
    [[nodiscard]] static const Json& innermostStep(const Json& node);

    /**
     * @brief Determines effective const qualification along semantic sugar
     * @param node Starting type node
     * @return effective_const when present as a boolean, otherwise whether any step is const
     */
    [[nodiscard]] static bool isConstAlongSugar(const Json& node);

    /** @brief Copies target with the union of its local cv/restrict qualifiers and source's local qualifiers. */
    [[nodiscard]] static Json withLocalQualifiers(const Json& target, const Json& source);

    /**
     * @brief Joins a declaration's named non-inline namespace scopes
     * @param entry Declaration whose scopes are inspected
     * @return Namespace path joined with ::, or empty text without such scopes
     */
    [[nodiscard]] static std::string namespacePath(const Json& entry);

    /**
     * @brief Finds the record identity behind a type's semantic sugar
     * @param node Type node to inspect
     * @return Record id, or an empty string if no record is named
     */
    [[nodiscard]] static std::string recordIdOf(const Json& node);

    /**
     * @brief Checks whether a type resolves to the void builtin
     * @param node Type node to inspect
     * @return true when the innermost semantic node is builtin void
     */
    [[nodiscard]] static bool isVoid(const Json& node);

private:
    friend class DeclarationView;
    friend class Annotations;
    friend class ReflectLanguageModule;

    /** @brief Validates a completed annotation subtree against the same schema used for complete descriptions. */
    [[nodiscard]] static std::optional<std::string> malformedAnnotationFacts(const Json& facts);

    /** @brief Selects known structural branches of the published description schema. */
    static bool referenceBranchApplies(const Json& value, const Json& schema);

    /** @brief Projects source annotations through the published schema before completing reflection. */
    static void normalizeSourceAnnotations(Json& description, Report& report);

    /** @brief Walks schema-declared facts, preserving reference locations and optional source annotation projection. */
    static void collectReferences(const Json& value, const Json& schema, const Json& document,
                                  std::map<std::string, Json>& references, Report& report, const Json& builtins,
                                  const Json& location = Json(), Json* normalized = nullptr);

    /**
     * @brief Identifies the semantic child field for a described sugar kind
     * @param kind Description type kind
     * @return Static field name, or nullptr when this kind has no semantic target
     */
    static const char* sugarKeyOf(const std::string& kind);

    const Json* _description;                               ///< The indexed description (not owned)
    std::unordered_map<std::string, const Json*> _entries;  ///< Declaration id to its entry
    std::unordered_map<std::string, const Json*> _declarations;  ///< Top-level and member declaration identities
    std::unordered_map<const Json*, const Json*> _owners;  ///< Member/parameter occurrence to its containing declaration
    std::unordered_map<std::string, const Json*> _reflectionRecords;  ///< Completed public facts by source identity
    std::vector<std::string> _duplicateIds;                ///< Ambiguous identities in discovery order
};

}  // namespace Volary::Core::Bind
