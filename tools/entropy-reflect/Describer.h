/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file Describer.h
 * @brief Describes the selected declarations of a parsed translation unit as Clang sees them
 *
 * The Describer writes the description (published as description.schema.json): readable ids,
 * type nodes as written with their alias steps and canonical types, records with Sema-completed facts and layout,
 * functions, enums, variables, aliases, templates, constants, annotations, attributes, docs and locations. It
 * attaches no meaning to any type; selection is driven entirely by its configuration.
 */

#pragma once

#include "IReflectionExtension.h"

#include <clang/AST/Type.h>
#include <clang/Basic/AttrKinds.h>
#include <clang/Basic/AttributeCommonInfo.h>
#include <clang/Basic/ExceptionSpecificationType.h>
#include <clang/Basic/Specifiers.h>
#include <llvm/ADT/ArrayRef.h>
#include <llvm/ADT/StringRef.h>

#include <cstddef>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace llvm
{
class APFloat;
class APSInt;
}  // namespace llvm

namespace clang
{
class AnnotateAttr;
class APValue;
class ASTContext;
class ASTRecordLayout;
class BuiltinTemplateDecl;
class CXXConstructorDecl;
class CXXMethodDecl;
class CXXRecordDecl;
enum class CXXSpecialMemberKind;
class Decl;
class DeclContext;
class Expr;
class EnumDecl;
class FieldDecl;
class FunctionDecl;
class FunctionProtoType;
class FunctionTemplateDecl;
class HeaderSearch;
class LookupResult;
class NamedDecl;
class OverloadCandidateSet;
class ParmVarDecl;
class NestedNameSpecifier;
class QualType;
class RequiresExpr;
class Sema;
class Stmt;
class SourceLocation;
class SourceRange;
class StringLiteral;
class TagDecl;
class TemplateArgument;
class TemplateParameterList;
class TemplateName;
class ValueDecl;
class VarDecl;
struct PrintingPolicy;
namespace comments
{
class ParagraphComment;
}  // namespace comments
}  // namespace clang

namespace Volary::Core::Reflect
{

/**
 * @brief How much of a declaration the description carries
 */
enum class DescribedLevel
{
    Name = 0,       ///< Identity only
    Reference = 1,  ///< Identity, template, bases, facts, layout, signature and annotations; no members or values
    Full = 2        ///< Everything, members included
};

/**
 * @brief Outcome of describing one translation unit
 */
enum class DescribeStatus
{
    NotRun = 0,    ///< The describer never ran
    Failed = 1,    ///< An error diagnostic was recorded; the description must not be written
    Described = 2  ///< The description is complete
};

/**
 * @brief Status and description handed back from the Clang action
 */
struct DescribeResult
{
    DescribeStatus status = DescribeStatus::NotRun;   ///< How describing ended
    nlohmann::ordered_json description;               ///< The description; its diagnostics are set whenever it ran
    std::vector<std::filesystem::path> dependencies;  ///< Files read by the parse, excluding its synthetic input
};

/**
 * @brief Builds the description of one parsed translation unit
 *
 * Roots are the declarations carrying an annotation named in Config::select plus the declarations whose qualified
 * name is listed in Config::describe. Declarations reached from a full entry are described in full when they are
 * declared in a listed header and at reference level otherwise; bases are always followed. Every id the description
 * uses is checked against the entries and their members; missing references produce error diagnostics.
 * Pointer/reference edges request identity only, except that a reference exposes its referee's specialization
 * arguments as a value use does; independently requested members monotonically raise demand.
 *
 * The describer borrows the compiler state for one translation unit. Its returned JSON owns its data and remains
 * usable after that compiler state is destroyed. Binding policies and language-specific eligibility are applied
 * later by the binder.
 *
 * The Generator owns frontend retries. Use Generator::describe() for extraction: an optional
 * completion error discards this compiler instance before another independent fact is queried.
 */
class Describer
{
public:
    /**
     * @brief What to describe and how to write locations
     */
    struct Config
    {
        std::vector<std::string> select;             ///< Annotation names whose declarations are roots
        std::vector<std::string> describe;           ///< Qualified names of further roots
        std::vector<std::filesystem::path> headers;  ///< Listed headers, as parsed
        std::filesystem::path sourceRoot;            ///< Locations under it are written relative to it
        std::vector<std::shared_ptr<const IReflectionExtension>> extensions;  ///< Scoped downstream fact readers
    };

    /**
     * @brief Creates a describer for one translation unit
     *
     * @param context Non-null AST context of the translation unit; must outlive the describer
     * @param sema Sema that built the AST; borrowed for record completion and exception specifications
     * @param headerSearch Borrowed header search used to spell files outside the source root; may be null
     * @param config Selection and source paths; moved into the describer
     * @note Non-null compiler pointers must remain valid for the describer's lifetime. A null Sema is diagnosed
     * as an error by describe().
     */
    Describer(clang::ASTContext* context, clang::Sema* sema, const clang::HeaderSearch* headerSearch, Config config);

    ~Describer();

    // Delete copy operations - holds AST pointers of one translation unit
    Describer(const Describer&) = delete;
    Describer& operator=(const Describer&) = delete;
    Describer(Describer&&) = delete;
    Describer& operator=(Describer&&) = delete;

    /**
     * @brief Finds the roots, describes everything they reach and assembles the description
     *
     * @return An owning result with status Described on success, or Failed with error diagnostics
     * @note Completes required compiler facts through Sema without writing files. Results with status Failed
     * must not be passed to binding or output generation.
     */
    [[nodiscard]] DescribeResult describe();

private:
    friend class ReflectConsumer;
    friend class ReflectAction;
    friend class Generator;

    /** @brief Failed optional requests retained across fresh frontend attempts; never owns AST pointers. */
    struct CompletionState
    {
        std::map<std::string, nlohmann::ordered_json> unavailable; ///< Request identity to an owning failure diagnostic
        std::unordered_set<std::string> reportedDiagnostics; ///< Compiler diagnostics already forwarded across attempts
        bool retry = false;
    };

    /** @brief Unwinds only reflector frames after an optional Sema operation has returned. */
    struct RetryCompletion {};

    /** @brief Identifies an optional request without publishing identities or requesting compiler work. */
    std::string completionKey(std::string_view operation, const clang::Decl* declaration,
                              std::string_view operands = {});

    /** @brief Copies failed nested compiler entities into the attempt ledger after all Sema calls return. */
    void rememberFailedCompletions();

    /** @brief Captures closure creation during parsing and substitution, before type references can obscure its origin. */
    void captureLambda(const clang::CXXRecordDecl* record);

    class CompletionDiagnostics;
    class CompilerCompletion;
    class TypeDeclarations;

    /**
     * @brief Joins first and second by "::", or returns second alone when first is empty.
     */
    static std::string joinScope(const std::string& first, const std::string& second);

    /**
     * @brief Makes path relative to root when it lies under it, so written locations carry no machine paths.
     */
    static std::optional<std::string> relativeUnderRoot(const std::string& path, const std::filesystem::path& root);

    /**
     * @brief Normalizes CRLF to LF so descriptions do not depend on how headers were checked out.
     */
    static std::string withLineFeeds(std::string_view text);

    /**
     * @brief Collapses every whitespace run to one space and trims both ends.
     */
    static std::string collapsedWhitespace(std::string_view text);

    /**
     * @brief Name of a described level as the description writes it.
     */
    static std::string levelName(DescribedLevel level);

    /**
     * @brief Clang's attribute class name for kind.
     */
    static std::string attributeKindName(clang::attr::Kind kind);

    /**
     * @brief Name of the syntax an attribute was written in.
     */
    static std::string syntaxName(clang::AttributeCommonInfo::Syntax syntax);

    /**
     * @brief "public", "protected" or "private"; null for a declaration outside a class.
     */
    static nlohmann::ordered_json accessValue(clang::AccessSpecifier access);

    /**
     * @brief Name of an exception specification kind.
     */
    static std::string exceptionSpecName(clang::ExceptionSpecificationType kind);

    /**
     * @brief Name of a template specialization kind.
     */
    static std::string specializationKindName(clang::TemplateSpecializationKind kind);

    /**
     * @brief Name of a storage class.
     */
    static std::string storageName(clang::StorageClass storage);

    /**
     * @brief Name of a reference qualifier.
     */
    static std::string refQualifierName(clang::RefQualifierKind qualifier);

    /**
     * @brief The declaration's name, or null when it has none.
     */
    static nlohmann::ordered_json nameOrNull(const clang::NamedDecl* declaration);

    /**
     * @brief The name a function is declared with: the class name for a constructor, "~" and it for a destructor.
     */
    static std::string functionNameOf(const clang::FunctionDecl* function);

    /**
     * @brief "function", "method", "constructor", "destructor" or "conversion".
     */
    static std::string functionKindName(const clang::FunctionDecl* function);

    /**
     * @brief The declaration an entry is keyed on: the template for a templated pattern, the canonical declaration
     * otherwise.
     */
    const clang::Decl* entryKeyOf(const clang::Decl* declaration);

    /**
     * @brief True for the declarations an entry can be keyed on.
     */
    static bool isEntryKind(const clang::Decl* declaration);

    /**
     * @brief True for members described inside their record rather than as entries of their own.
     */
    static bool isRecordMember(const clang::Decl* declaration);

    /**
     * @brief Strips implicit nodes, parentheses, functional casts and copy or move constructions from an expression.
     */
    static const clang::Expr* strippedExpression(const clang::Expr* expression);

    /**
     * @brief {kind: int|uint|bool, value} for an evaluated integer.
     */
    static nlohmann::ordered_json integralValue(const llvm::APSInt& integer, bool isBool);

    /**
     * @brief {kind: float, value} with the shortest round-trip spelling for float and double.
     */
    static nlohmann::ordered_json floatValue(const llvm::APFloat& floating);

    /**
     * @brief Lossless literal code units from first on, with encoding and strict Unicode text when available.
     */
    nlohmann::ordered_json stringValue(const clang::StringLiteral* literal, unsigned first = 0);

    /**
     * @brief The string literal stripped is constructed from when its later arguments are all defaulted and it contains
     * no embedded NUL; nullptr otherwise, so construction semantics are left to the evaluator.
     */
    static const clang::StringLiteral* constructedStringLiteral(const clang::Expr* stripped);

    /**
     * @brief {kind: null}.
     */
    static nlohmann::ordered_json nullValue();

    /**
     * @brief {kind: aggregate, values} over the already converted values.
     */
    static nlohmann::ordered_json aggregateValue(nlohmann::ordered_json values);

    /**
     * @brief {kind: union, member, value} over the active member id and its converted value.
     */
    static nlohmann::ordered_json unionValue(std::string member, nlohmann::ordered_json activeValue);

    /**
     * @brief Text of a doc paragraph with its whitespace collapsed.
     */
    static std::string paragraphText(const clang::comments::ParagraphComment* paragraph);

    /**
     * @brief One top-level declaration of the description.
     */
    struct Entry
    {
        const clang::Decl* declaration = nullptr;          ///< Declaration the entry describes
        std::vector<std::pair<const clang::Decl*, DescribedLevel>> reaches; ///< Justified source/level requests
        std::vector<size_t> dependents;                    ///< Entries reached from this declaration, in request order
        DescribedLevel level = DescribedLevel::Name;       ///< Highest level requested so far
        DescribedLevel builtLevel = DescribedLevel::Name;  ///< Level object was built at
        size_t builtReferences = 0;                        ///< Referenced members object was built with
        size_t builtFactRevision = 0;                      ///< Semantic completion revision object was built at
        size_t factRevision = 0;                           ///< Semantic completion revision of this declaration
        bool built = false;                                ///< True once object holds a built description
        bool namedByDescribe = false;                      ///< True when Config::describe names the declaration
        nlohmann::ordered_json object;                     ///< The built entry
    };

    /**
     * @brief Visits every declaration of @p context and the contexts nested in it, recording roots.
     */
    void findRoots(const clang::DeclContext* context);

    /** @brief Indexes compiler-owned expression/declaration relationships before optional Sema mutations. */
    void indexDeclarationFacts(const clang::Decl* declaration);

    /** @brief Indexes the completed lexical owner before any identity is cached. */
    void ensureDeclarationFacts(const clang::Decl* declaration);

    /**
     * @brief Requests @p declaration at full level when it carries a selected annotation or a described name.
     */
    void considerRoot(const clang::Decl* declaration);

    /**
     * @brief Queues a declaration or raises the detail requested for an existing entry
     *
     * Record members request their owning record at full level. Every reach contributes to the highest requested
     * level; an earlier identity-only reach never prevents later member or layout completion.
     *
     * @param declaration Declaration to describe; may be null
     * @param level Requested detail before member promotion and recursion limits are applied
     * @return true when an entry represents the declaration; false for null or unsupported declarations
     */
    bool request(const clang::Decl* declaration, DescribedLevel level);

    /**
     * @brief Queues a referenced declaration and records member references on their owning entry
     *
     * @param declaration Referenced declaration; may be null
     * @param reached Whether to follow the reference beyond identity, using levelFor()
     * @return true when the reference can be represented; false when no suitable entry or member can be described
     */
    bool requestReference(const clang::Decl* declaration, bool reached = true);

    /**
     * @brief Refreshes specialization lists after discovery; new specializations join the existing request queue.
     */
    void finalizeSpecializations();

    /**
     * @brief Chooses description detail from reachability and header ownership
     *
     * @param declaration Declaration whose defining header is checked; implicit specializations use their template
     * @param reached Whether the declaration is followed beyond identity
     * @return Name when not reached; otherwise Full for a listed header or Reference for another header
     */
    [[nodiscard]] DescribedLevel levelFor(const clang::Decl* declaration, bool reached);

    /**
     * @brief Checks whether an indirect signature reach can describe the record's surface
     * @param record Referenced record, without requiring its layout merely to name it
     * @return true for an available definition, or a selected family exposed by a selected callable,
     *         reached without repeating its family along an automatic path. Pointer fields and template
     *         arguments alone request identity; explicit roots and value reaches independently complete.
     */
    [[nodiscard]] bool canDescribeIndirect(const clang::CXXRecordDecl* record);

    /**
     * @brief Builds the entry of @p declaration at @p level.
     */
    nlohmann::ordered_json buildEntry(const clang::Decl* declaration, DescribedLevel level, bool namedByDescribe);

    /**
     * @brief Builds the identity, selection and source metadata common to declaration entries
     *
     * @param kind Description entry kind
     * @param identity Declaration used to compute the entry ID
     * @param named Declaration supplying the name and enclosing scopes
     * @param level Requested detail
     * @param selected Declaration supplying selection annotations; may differ from a template's identity
     */
    nlohmann::ordered_json entryPrefix(const char* kind, const clang::Decl* identity, const clang::NamedDecl* named,
                                       DescribedLevel level, const clang::Decl* selected);

    /**
     * @brief Builds a record entry using Clang's completed definition and semantic facts
     *
     * @param declared Record declaration to describe
     * @param level Requested detail; only complete Full entries include member objects. Name and Reference entries
     * retain required member IDs in referenced_members.
     * @return Record metadata; complete Full entries include prospective destructor candidates in destructors and,
     * when concrete semantic facts are available, Clang's selected candidate in destructor
     * @note Sema completion precedes fact extraction for eligible concrete records. Dependent records preserve their
     * candidates without selecting a destructor.
     */
    nlohmann::ordered_json buildRecord(const clang::CXXRecordDecl* declared, DescribedLevel level);

    /**
     * @brief Builds a class template entry with base patterns at reference level and members/specializations at full level
     */
    nlohmann::ordered_json buildClassTemplate(const clang::Decl* declaration, DescribedLevel level);

    /**
     * @brief Builds an enum entry with its enumerators
     */
    nlohmann::ordered_json buildEnum(const clang::Decl* declaration, DescribedLevel level);

    /**
     * @brief Builds an entry for a typedef, alias declaration or alias template
     */
    nlohmann::ordered_json buildAlias(const clang::Decl* declaration, DescribedLevel level);

    /**
     * @brief Builds a namespace-scope variable entry, evaluating its value only at full level
     */
    nlohmann::ordered_json buildVariable(const clang::Decl* declaration, DescribedLevel level);

    /**
     * @brief Builds a namespace entry with identity and annotations
     */
    nlohmann::ordered_json buildNamespace(const clang::Decl* declaration);

    /**
     * @brief Describes a non-static data member and its available layout
     *
     * @param field Member declaration
     * @param layout Compiler layout for the owning record; null when no layout is available
     * @return Field metadata with offset_bits left null when no valid offset can be read
     */
    nlohmann::ordered_json fieldObject(const clang::FieldDecl* field, const clang::ASTRecordLayout* layout);
    /** @brief Resolves a field's compiler-selected template pattern without instantiating its initializer. */
    const clang::FieldDecl* fieldPatternOf(const clang::FieldDecl* field) const;

    /**
     * @brief Describes a static data member using the field representation
     */
    nlohmann::ordered_json staticMemberObject(const clang::VarDecl* variable);

    /**
     * @brief Describes a function's signature, constraints, annotations and source metadata
     *
     * @param function Function or member declaration
     * @param level Requested detail; default arguments and template specializations are evaluated and listed at full
     * level
     * @param reached Whether types in the signature are followed beyond identity
     */
    nlohmann::ordered_json functionObject(const clang::FunctionDecl* function, DescribedLevel level, bool reached);

    /**
     * @brief Resolves a selected source call for each accepted argument count
     *
     * @param function Nondependent callable whose exact-target outcomes are requested
     * @param receiver Receiving class for an exposed method; defaults to the declaring class for members
     * @param lookup Completed member lookup for an exposed method; otherwise performs qualified lookup or ADL
     * @return Exact-target overload results for arguments cast to the declared parameter types
     */
    nlohmann::ordered_json callsOf(const clang::FunctionDecl* function,
                                   const clang::CXXRecordDecl* receiver = nullptr,
                                   const clang::LookupResult* lookup = nullptr);

    /**
     * @brief Returns sorted member IDs referenced by constants, overrides or templates for @p record
     */
    nlohmann::ordered_json referencedMembersOf(const clang::CXXRecordDecl* record);

    /**
     * @brief Asks Sema to complete an eligible specialization or instantiated member class once
     *
     * @param record Record to complete; defined, dependent, invalid and partial-specialization records are skipped
     * @note Completion runs after successful parsing. Optional instantiation errors are isolated with Clang's
     * diagnostic trap and recorded as unavailable facts; source-required errors remain fatal during parsing.
     * Callers must check that a valid definition became available rather than assume completion succeeded.
     */
    void instantiate(const clang::CXXRecordDecl* record);

    /**
     * @brief Instantiates a demanded nondependent member-enum definition, including fixed-underlying enums.
     */
    void instantiate(const clang::EnumDecl* enumeration);

    /**
     * @brief Whether a tag's complete definition is supported by the optional compiler outcome
     * @param declaration Record or enum whose definition is about to be published
     * @return false for an incomplete, invalid or previously failed definition; independent written facts remain usable
     */
    [[nodiscard]] bool hasAvailableDefinition(const clang::TagDecl* declaration);

    /**
     * @brief Whether a non-type declaration in the same scope shares this tag's name
     * @param declaration Record or enum about to be published
     * @return true when C++ must spell the type with its tag keyword
     */
    [[nodiscard]] bool hasHiddenName(const clang::TagDecl* declaration);

    /**
     * @brief Requeues snapshots after semantic completion or source-demand changes
     * @param declaration Declaration whose available facts changed
     * @param dependents Whether source reach ancestry also changed for its existing dependents
     */
    void factsChanged(const clang::Decl* declaration, bool dependents = false);

    /**
     * @brief Extracts record traits and special-member overload resolution from Sema
     *
     * @param record Complete, non-dependent record whose implicit members have been declared
     * @return Compiler traits and selected special-member facts, including failed or ambiguous resolutions
     */
    nlohmann::ordered_json factsOf(const clang::CXXRecordDecl* record);

    /**
     * @brief Describes compiler-checked transitive base conversions
     *
     * @return Base identities with separate ambiguity and access results for use outside the record
     */
    nlohmann::ordered_json baseConversionsOf(const clang::CXXRecordDecl* record);
    /** @brief Records compiler lookup results for inherited names, retaining using access and ambiguity. */
    nlohmann::ordered_json memberLookupOf(const clang::CXXRecordDecl* record);

    /**
     * @brief Describes one special member selected by Clang
     *
     * @param method Selected method; may be null when no candidate was selected
     * @return Member facts, or exists=false with null properties when @p method is null
     */
    nlohmann::ordered_json specialMember(const clang::CXXMethodDecl* method);

    /**
     * @brief Checks whether an unsuccessful special-member query contains compiler recovery
     * @param record Canonical record whose candidate set is being queried
     * @param kind Default, copy, move or assignment operation requested by the caller
     * @param constArgument Whether the synthetic copy argument is const-qualified
     * @return true when the compiler cannot prove that every candidate is non-viable
     * @note LookupSpecialMember retains only the winning method and an overload result. Its
     *       no-member result cannot distinguish an unsatisfied constraint from an invalid
     *       constraint, so the existing overload query must retain that additional fact.
     */
    bool specialMemberUnavailable(const clang::CXXRecordDecl* record, clang::CXXSpecialMemberKind kind,
                                   bool constArgument);

    /**
     * @brief Distinguishes a proven non-viable overload set from failed or recovered substitution
     * @param candidates Existing overload candidates after Clang found no viable function
     * @param location Source location used for optional constraint-completion diagnostics
     * @return true when an unsuccessful candidate carries an unavailable substitution result
     */
    bool overloadUnavailable(clang::OverloadCandidateSet& candidates, clang::SourceLocation location);

    /**
     * @brief Describes a type's structure, meaningful sugar and canonical identity
     *
     * @param type Compiler type; a null type produces JSON null
     * @param reached Whether referenced declarations are followed beyond identity
     * @param location Source location attached to diagnostics about this type
     * @param surface Whether an indirect signature requires an already available record surface
     * @param exposedArguments Whether a record's specialization arguments are followed as for a value use
     * @note Transparent compiler wrappers are removed. Alias and other represented sugar steps retain their
     * underlying type so consumers can traverse the description without reparsing a spelling.
     */
    nlohmann::ordered_json typeNode(clang::QualType type, bool reached, clang::SourceLocation location,
                                  bool surface = false, bool exposedArguments = false);

    /**
     * @brief Adds the record keys to @p node, with @p written arguments first and the defaulted ones after.
     */
    void addRecordKeys(nlohmann::ordered_json& node, const clang::CXXRecordDecl* record,
                       const std::vector<clang::TemplateArgument>* written, bool reached,
                       clang::SourceLocation location, bool surface = false, bool exposedArguments = false);

    /**
     * @brief Describes specialization arguments using converted compiler values and available source spelling
     *
     * @param record Specialization whose complete argument list is described
     * @param written Optional source argument list used to preserve spelling and identify defaulted arguments
     * @param reached Whether declarations referenced by arguments are followed beyond identity
     * @param location Source location attached to argument diagnostics
     */
    nlohmann::ordered_json specializationArguments(const clang::CXXRecordDecl* record,
                                                   const std::vector<clang::TemplateArgument>* written, bool reached,
                                                   clang::SourceLocation location);

    /**
     * @brief Describes one template argument without discarding its converted type or value
     *
     * @param argument Compiler argument after substitution and conversion
     * @param defaulted Whether the argument was supplied by a template default
     * @param deduced Whether Clang's printer would include the type of a value argument
     * @param reached Whether referenced declarations are followed beyond identity
     * @param location Source location attached to argument diagnostics
     * @param written Optional source argument used to preserve its written type or expression
     */
    nlohmann::ordered_json templateArgument(const clang::TemplateArgument& argument, bool defaulted, bool deduced,
                                            bool reached, clang::SourceLocation location,
                                            const clang::TemplateArgument* written = nullptr);

    /** @brief Records a declared, bound-parameter or unresolved dependent template head without completion. */
    nlohmann::ordered_json templateHeadOf(const clang::TemplateName& name, clang::SourceLocation location);

    /**
     * @brief Describes a template's parameters and defaults
     */
    nlohmann::ordered_json templateParameters(const clang::TemplateParameterList* parameters);

    /**
     * @brief Describes the exception specification of @p prototype
     */
    nlohmann::ordered_json noexceptOf(const clang::FunctionProtoType* prototype);

    /**
     * @brief Preserves the explicit specifier's known, dependent or failed state and its written condition.
     */
    nlohmann::ordered_json explicitSpecifierOf(const clang::FunctionDecl* function);

    /**
     * @brief Describes an expression's source text and optional constant value
     *
     * @param expression Expression to describe
     * @param evaluate Whether to attempt constant evaluation
     * @param defaultOwner Field or parameter owning this default, including a pattern fallback; null for other constants
     * @return A text/value object; value remains null when evaluation is disabled or unavailable
     *         and failed default substitution never publishes a pattern identity as a concrete initializer
     */
    nlohmann::ordered_json constantOf(const clang::Expr* expression, bool evaluate = true,
                                       const clang::Decl* defaultOwner = nullptr);

    /**
     * @brief Returns source text for @p expression, falling back to Clang's printer
     */
    std::string expressionText(const clang::Expr* expression);

    /**
     * @brief Converts @p expression to a description value, preserving named declarations and their evaluated values
     * @return A value or JSON null; declaration references optionally carry an evaluated value without losing identity
     */
    nlohmann::ordered_json valueOf(const clang::Expr* expression);

    /**
     * @brief Evaluates @p expression with Clang and returns its description value, or JSON null
     */
    nlohmann::ordered_json evaluatedValue(const clang::Expr* expression);

    /**
     * @brief Converts a compiler-evaluated constant into the description's value representation
     *
     * Structs and arrays become aggregate values; a union records its active member.
     *
     * @param value Evaluated compiler value
     * @param type Type of the constant
     * @param location Source location used for diagnostics
     */
    nlohmann::ordered_json valueOfApValue(const clang::APValue& value, clang::QualType type,
                                          clang::SourceLocation location);

    /**
     * @brief Builds a declaration-reference value for @p declaration
     *
     * @return A decl value containing id and qualified, or JSON null with a diagnostic note when no entry or member
     * can represent the declaration
     */
    nlohmann::ordered_json declarationValue(const clang::ValueDecl* declaration, clang::SourceLocation location,
                                            bool reached = true);

    /**
     * @brief Describes an annotation's name, arguments and source location
     *
     * @note Delayed arguments remain dependent and carry no evaluated value.
     */
    nlohmann::ordered_json annotationObject(llvm::StringRef name, llvm::ArrayRef<clang::Expr*> arguments,
                                            llvm::ArrayRef<clang::Expr*> delayedArguments,
                                            clang::SourceLocation location);

    /**
     * @brief Queues a written definition vehicle for describe-time validation, once per attribute
     */
    void recordDefinitionVehicle(const clang::AnnotateAttr* attribute);

    /**
     * @brief Collects annotate attributes of @p declaration with their evaluated arguments
     */
    nlohmann::ordered_json annotationsOf(const clang::Decl* declaration);

    /**
     * @brief Collects attributes of @p declaration
     */
    nlohmann::ordered_json attributesOf(const clang::Decl* declaration);

    /**
     * @brief Returns the annotation names selecting @p declaration
     */
    nlohmann::ordered_json selectedByOf(const clang::Decl* declaration);

    /**
     * @brief Extracts the brief, detail, parameter and return documentation from a declaration
     *
     * @return Structured documentation, or JSON null when the declaration has no documentation comment
     */
    nlohmann::ordered_json docOf(const clang::Decl* declaration);

    /**
     * @brief Describes the enclosing scopes of @p declaration, outermost first
     */
    nlohmann::ordered_json scopesOf(const clang::Decl* declaration);

    /**
     * @brief Describes a source location using the configured path policy
     *
     * @return A file/line/column object, or JSON null for an invalid location
     */
    nlohmann::ordered_json locationOf(clang::SourceLocation location);

    /**
     * @brief Returns the absolute normalized file of @p location, or an empty string when unavailable
     */
    std::string fileOf(clang::SourceLocation location);

    /**
     * @brief Returns the source text of @p range, or an empty string when unavailable
     */
    std::string sourceText(clang::SourceRange range);

    /**
     * @brief Returns the memoized, unique readable ID for @p declaration
     *
     * Transient structural queries compute an owned value without reading or updating the canonical cache.
     */
    std::string idOf(const clang::Decl* declaration);

    /**
     * @brief Computes the readable ID for @p declaration before resolving collisions
     */
    std::string computeId(const clang::Decl* declaration);

    /**
     * @brief Canonical owner and signature spelling used inside a declaration-family-qualified identity.
     */
    std::string identitySpellingOf(const clang::Decl* declaration);

    /**
     * @brief Interns a structural identity node so its dependents store a compact reference
     * @param key Finite identity node whose children already use semantic references
     * @param location Source provenance used if distinct nodes collide
     * @return Stable digest; a collision records an error and prevents publication
     */
    std::string identityReference(const nlohmann::ordered_json& key, clang::SourceLocation location);

    /**
     * @brief Semantic type key, recursively retaining specialization value types inside compound types.
     */
    std::string typeIdentity(clang::QualType type);

    /**
     * @brief Reads a qualifier's type without interpreting another discriminator as a type
     * @param qualifier Compiler qualifier whose active alternative is inspected
     * @return The type qualifier, or nullptr for another qualifier form
     */
    static const clang::Type* qualifierTypeOf(clang::NestedNameSpecifier qualifier);

    /**
     * @brief Identifies a compiler builtin template independently of its printed spelling
     * @param declaration Compiler builtin-template declaration
     * @return The stable compiler discriminator used by the structural template head
     */
    static std::string builtinTemplateIdentity(const clang::BuiltinTemplateDecl* declaration);

    /** @brief Identifies a template declaration or dependent head without using bound parameter spelling. */
    std::string templateNameIdentity(const clang::TemplateName& name);

    /** @brief Normalizes bound template parameter references while retaining expression order and operations. */
    std::string expressionIdentity(const clang::Expr* expression);

    /** @brief Structural expression identity with declaration-owned closure references. */
    std::string statementIdentity(const clang::Stmt* statement);

    /** @brief Closure declaration shape without its enclosing anchor or implementation body. */
    std::string lambdaStructure(const clang::CXXRecordDecl* record);

    /**
     * @brief Semantic template arguments, including non-type argument types and pack boundaries.
     */
    std::string templateArgumentsIdentity(llvm::ArrayRef<clang::TemplateArgument> arguments);

    /**
     * @brief One template argument's compiler category, canonical type and converted value or declaration.
     */
    std::string templateArgumentIdentity(const clang::TemplateArgument& argument);

    /**
     * @brief Exact structural template value key, retaining active union members and floating-point bits.
     */
    std::string valueIdentity(const clang::APValue& value, clang::QualType type);

    /**
     * @brief Normalizes either Clang structural-value representation to its value and unqualified class type.
     */
    static const clang::APValue* structuralTemplateValue(const clang::TemplateArgument& argument, clang::QualType& type);

    /**
     * @brief Returns the qualified name of @p declaration without template arguments or a function signature
     */
    std::string qualifiedOf(const clang::NamedDecl* declaration);

    /**
     * @brief Returns a declaration context's qualified spelling, or an empty string for the translation unit
     */
    std::string contextQualified(const clang::DeclContext* context);

    /**
     * @brief Full semantic owner path, retaining inline namespaces and constrained specialization identity.
     */
    std::string contextIdentity(const clang::DeclContext* context);

    /**
     * @brief Identifies an unnamed declaration from its pattern, named members or owner-local ordinal
     *
     * @return A semantic owner-local anchor independent of source position and diagnostic include paths
     */
    std::string unnamedName(const clang::Decl* declaration);

    /**
     * @brief Builds the function signature used in readable declaration IDs
     *
     * Includes the name, written parameter types, cv/reference qualifiers, template return type and associated
     * constraints.
     * This is an overload identity, not a complete ABI signature.
     */
    std::string signatureKeyOf(const clang::FunctionDecl* function, bool forIdentity = false);

    /**
     * @brief Finds the template declaration behind a callable, including an inherited constructor candidate
     * @param function Callable whose own template or inherited base template is inspected
     * @return Compiler-owned template declaration, or nullptr for a non-template callable or specialization
     */
    static const clang::FunctionTemplateDecl* describedTemplateOf(const clang::FunctionDecl* function);

    /**
     * @brief Identifies a template parameter list from compiler kinds, types and nested lists
     * @param parameters Compiler-owned template parameters in declaration order
     * @return Parameter identity without defaults or source parameter names
     */
    std::string templateParameterKeyOf(const clang::TemplateParameterList* parameters, bool forIdentity = false);

    /**
     * @brief Prints every associated constraint in Clang's declaration order
     * @param function Callable whose leading, parameter and trailing constraints are retained
     * @return Constraint expressions shared by description metadata and readable declaration identity
     */
    std::vector<std::string> constraintExpressionsOf(const clang::FunctionDecl* function, bool forIdentity = false);

    /**
     * @brief Prints @p type with the description's printing policy.
     */
    std::string printType(clang::QualType type);

    /** @brief Preserves UTF-8 presentation text and displays invalid source bytes as hexadecimal escapes. */
    std::string displayText(std::string_view text, clang::SourceLocation location);

    /**
     * @brief Declares the implicit members of @p record through Sema, once.
     */
    void complete(const clang::CXXRecordDecl* record);

    /** @brief Availability of an optional semantic operation, retained after Clang recovery. */
    enum class FactState
    {
        Unrequested,
        Complete,
        Unavailable
    };

    /**
     * @brief Authoritative semantic snapshot of a canonical declaration
     *
     * The original callable type and dependence are captured before optional Sema work. Record
     * completion failure invalidates derived implicit-member facts, rather than letting subsequent
     * readers reinterpret recovery-mutated declarations as known deletion or exception facts.
     */
    struct SemanticFacts
    {
        bool captured = false;
        bool dependent = false;
        const clang::FunctionProtoType* prototype = nullptr;
        FactState completion = FactState::Unrequested;
        FactState exception = FactState::Unrequested;
        FactState defaultArgument = FactState::Unrequested;
        FactState defaultInitializer = FactState::Unrequested;
        const clang::Expr* initializer = nullptr; ///< Compiler-produced default initialization expression
        const clang::Decl* definition = nullptr; ///< Last observed definition, including side-effect completion
        bool invalid = false; ///< Last observed compiler invalidity, independent of our requested demand
        std::vector<const clang::Decl*> exceptionDependencies; ///< Compiler-observed callees and memoized declaration caches
        std::optional<std::string> constraints;
        nlohmann::ordered_json deleted;
        nlohmann::ordered_json constexprValue;
        nlohmann::ordered_json trivial;
        nlohmann::ordered_json noexceptValue;
        nlohmann::ordered_json specialMembers;
        size_t specialMemberRevision = 0; ///< Invalidates cached projections without mutating an in-flight snapshot
    };

    /** @brief Returns the canonical snapshot, capturing callable facts before their first query. */
    SemanticFacts& semanticFacts(const clang::Decl* declaration);

    /** @brief Invalidates exception facts rewritten by a failed optional compiler operation. */
    void invalidateRecoveredFacts();

    /** @brief Reconciles every observed compiler mutation before the next description is published. */
    void refreshCompilerFacts();

    /** @brief Makes a failed exception outcome sticky and invalidates projections which consumed it. */
    void exceptionUnavailable(const clang::FunctionDecl* function);

    /** @brief Records an actual compiler dependency of the current exception query. */
    void exceptionDependency(const clang::Decl* declaration);

    /** @brief Finalizes implicit-member flags together, or invalidates them after failed Sema work. */
    void finalizeMemberFacts(const clang::CXXRecordDecl* record, FactState state);

    /**
     * @brief Resolves optional exception facts without allowing a failed query to invalidate the run
     * @param function Function whose prototype is inspected
     * @return A compiler-owned prototype; the original unresolved prototype when completion fails
     */
    const clang::FunctionProtoType* resolvedPrototype(const clang::FunctionDecl* function);

    /** @brief Completes a requested concrete default through Sema, retaining failed outcomes. */
    void completeDefaultArgument(const clang::FunctionDecl* function, const clang::ParmVarDecl* parameter);

    /**
     * @brief Completes a concrete field default once, independently of constructor lookup order
     * @param field Field whose initializer is requested by reflection or an implicit-member query
     * @return Compiler initialization expression, or null when absent, dependent or unavailable
     */
    const clang::Expr* completeDefaultInitializer(const clang::FieldDecl* field);

    /**
     * @brief Checks the compiler-selected operations used by an implicit exception specification
     * @param function Implicit or defaulted function whose exception specification is requested
     * @return false when a selected dependency has unavailable semantic facts
     */
    bool exceptionDependenciesAvailable(const clang::FunctionDecl* function);

    /** @brief Checks selected calls and nested exception queries before publishing an expression's facts. */
    bool expressionExceptionsAvailable(const clang::Stmt* statement);

    /**
     * @brief Records a diagnostic, once per severity, message and location.
     */
    void diagnose(const std::string& severity, const std::string& message, clang::SourceLocation location);


    /** @brief Runs scoped extension readers and stores owned facts with compiler provenance. */
    void extractFacts(const clang::Decl* declaration, const nlohmann::ordered_json& described);

    clang::ASTContext* _context;                                      ///< AST of the translation unit (not owned)
    clang::Sema* _sema;                                               ///< Sema of the parse (not owned)
    const clang::HeaderSearch* _headerSearch;                         ///< Header search of the parse (not owned)
    Config _config;                                                   ///< Selection and paths
    std::unique_ptr<clang::PrintingPolicy> _policy;                   ///< Policy every spelling is printed with
    std::unique_ptr<clang::PrintingPolicy> _identityPolicy;           ///< Full-scope policy for semantic keys
    std::unordered_set<std::string> _listedFiles;                     ///< Listed headers, absolute normalized
    std::vector<const clang::AnnotateAttr*> _definitionVehicles;      ///< Definition syntax in listed headers or on described declarations
    std::map<std::string, std::vector<std::string>> _describeByName;  ///< Last name component to described names
    std::unordered_set<std::string> _matchedDescribe;                 ///< Describe names that matched
    std::vector<Entry> _entries;                                      ///< Entries in request order
    std::unordered_map<const clang::Decl*, size_t> _entryIndices;     ///< Entry declaration to index in entries
    std::deque<size_t> _pending;                                      ///< Entries whose level rose since built
    const clang::Decl* _describing = nullptr;                         ///< Entry currently extending the request queue
    std::unordered_map<const clang::Decl*, std::string> _ids;         ///< Memoized ids
    std::unordered_set<const clang::Decl*> _indexedDefinitions;      ///< Completed definitions whose lexical facts were indexed
    std::unordered_map<const clang::Decl*, size_t> _identityBindings; ///< Lexical lambda bindings during structural identity
    std::unordered_map<const clang::Decl*, std::string> _identityOwners; ///< Finite local owner references in closure shapes
    std::unordered_map<std::string, std::string> _identityReferences; ///< Digest to structural node; collisions fail generation
    std::unordered_set<const clang::Decl*> _identityLambdas; ///< Closure shapes currently being formed
    std::unordered_map<const clang::Decl*, std::string> _lambdaStructures; ///< Context-free closure skeletons
    std::unordered_map<const clang::Decl*, std::string> _lambdaOwnerIdentities; ///< Context-free creation owner keys
    std::unordered_map<const clang::Decl*, const clang::Decl*> _lambdaOwners; ///< Lexical declaration ownership, not a parent-map snapshot
    std::unordered_map<const clang::Decl*, clang::SourceLocation> _lambdaInstantiationSites; ///< Compiler substitution sites, used only to resolve semantic owners
    std::unordered_map<const clang::Decl*, std::vector<const clang::CXXRecordDecl*>> _lambdaOccurrences; ///< Closures in each defining declaration
    std::unordered_map<unsigned, const clang::RequiresExpr*> _requirementPatterns; ///< Original expressions matched internally by compiler source location
    std::unordered_map<std::string, const clang::Decl*> _idOwners;    ///< Id to the declaration holding it
    // Optional queries are authoritative once completed, including failed/unresolved outcomes.
    // Clang recovery caches must not silently change those facts when the discovery queue revisits an entry.
    std::unordered_map<const clang::Decl*, SemanticFacts> _semanticFacts; ///< Canonical facts shared by every projection
    CompilerCompletion* _compilerCompletion = nullptr; ///< Observer owned by Sema while this describer exists
    CompletionState* _completionState = nullptr; ///< Retry ledger owned by the enclosing extraction call
    std::vector<std::string> _completionRequests; ///< Enclosing optional requests whose result a failure invalidates
    std::unordered_map<std::string, nlohmann::ordered_json> _completionLocations; ///< Source provenance of this attempt's requests
    std::vector<const clang::Decl*> _failedCompilerDeclarations; ///< Failed nested synthesis, copied into the retry ledger after Sema returns
    std::unordered_set<const clang::Decl*> _failedCompletionRoots; ///< Compiler synthesis contexts which emitted errors in this attempt
    std::unordered_set<std::string> _failedCompletionRequests; ///< Requests which reused a compiler-proven failed synthesis root
    std::unordered_set<std::string> _failedConstraintRoots; ///< Compiler-failed constraint expressions with their concrete arguments
    bool _descriptionStarted = false; ///< Semantic snapshots begin only after parsing has finished
    const clang::FunctionDecl* _exceptionQuery = nullptr; ///< Optional exception fact currently recording its dependencies
    std::unordered_map<const clang::Type*, std::optional<std::vector<clang::TemplateArgument>>>
        _aliasArgumentFacts; ///< Converted arguments of each concrete alias use, including unavailable outcomes
    std::unordered_map<const clang::Decl*, const clang::CXXConstructorDecl*> _inheritedConstructors; ///< Null also records a failed query
    std::unordered_map<const clang::Decl*, nlohmann::ordered_json> _memberLookupFacts; ///< Lookup by canonical receiver
    std::unordered_map<const clang::Decl*, std::optional<bool>> _defaultEffectFacts; ///< Default effects by parameter
    std::unordered_map<const clang::Decl*, std::unordered_map<const clang::Decl*, nlohmann::ordered_json>>
        _callFacts; ///< Overload outcomes by canonical callable and receiver
    std::unordered_set<const clang::Decl*> _instantiated;             ///< Definitions instantiation was tried on
    std::unordered_map<const clang::Decl*, std::vector<const clang::Decl*>>
        _referencedMembers;                                     ///< Entry declaration to members referenced
    std::map<std::string, nlohmann::ordered_json> _builtins;    ///< Referenced and lowering scalar facts, by name
    std::unordered_map<std::string, std::string> _fileDisplay;  ///< Absolute file to written file
    nlohmann::ordered_json _diagnostics;                        ///< Diagnostics in emission order
    nlohmann::ordered_json _extensionFacts = nlohmann::ordered_json::object();  ///< Owned facts by extension and declaration
    std::unordered_set<std::string> _diagnosticKeys;            ///< Diagnostics already recorded
    bool _identityTypes = false;                               ///< Type extraction without discovery or layout demands
    bool _identityLambdaContent = false;                     ///< Structural closure content while forming owner signatures
    bool _callableSurface = false;                            ///< Selected callable requesting a marked type's API surface
    bool _failed = false;                                       ///< True once an error was recorded
};

}  // namespace Volary::Core::Reflect
