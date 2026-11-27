/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

/**
 * @file CppTypeSpeller.h
 * @brief Spells described C++ types and derives binding names and declarations
 *
 * Descriptive spelling may preserve inaccessible source names. Exact spelling
 * checks access through the description index.
 */

#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Description.h"

namespace Volary::Core::Bind
{

/**
 * @brief Spells described C++ types using optional borrowed declaration facts
 *
 * The index, when supplied, must outlive the speller. Each operation owns its
 * recursion scratch. Exact spelling and access checks require an indexed speller.
 */
class CppTypeSpeller
{
public:
    /** @brief Borrowed written occurrence of a specialization, independent of a binding selection. */
    struct WrittenType
    {
        std::string alias;             ///< Accessible spelling at this occurrence
        const Json* record = nullptr;  ///< Semantic record type with its written template arguments
        const Json* sugar = nullptr;   ///< Alias declaration or type providing the spelling
    };

    /** @brief Creates an index-free descriptive and compatibility speller. */
    CppTypeSpeller() = default;

    /** @brief Borrows the declaration facts used by descriptive and exact spelling. */
    explicit CppTypeSpeller(const Description& index);

    /**
     * @brief Spells a described type for descriptive text or compatibility comparison
     * @param node Type node to spell
     * @param resolveProjectAliases Whether aliases are followed for compatibility spelling
     * @param compatAliases Qualified aliases or namespace::* patterns preserved during alias resolution
     * @return Owned C++ type text, or nullopt for an unsupported or incomplete type node
     * @note Descriptive spelling does not enforce generated-code access. Use spellExact
     *       when the resulting type must be legal outside its declaring classes.
     */
    [[nodiscard]] std::optional<std::string> spell(const Json& node, bool resolveProjectAliases = false,
                                                   const std::vector<std::string>& compatAliases = {}) const;

    /**
     * @brief Checks whether ordinary spelling names only externally reachable declarations
     * @param node Type node to inspect
     * @return true when named aliases, using declarations, records and enums are reachable
     */
    [[nodiscard]] bool isNameable(const Json& node) const;

    /**
     * @brief Spells a type with its reference and cv qualifiers for generated C++
     * @param node Type node to spell
     * @return Legal type spelling, or nullopt for unsupported, incomplete or unreachable types
     */
    [[nodiscard]] std::optional<std::string> spellExact(const Json& node) const;

    /**
     * @brief Places a declarator into an exact C++ type declaration
     * @param node Type node to spell
     * @param declarator Name or compound declarator to insert at the correct type position
     * @return Complete declaration, or nullopt when its type cannot be spelled
     */
    [[nodiscard]] std::optional<std::string> spellDeclaration(const Json& node, const std::string& declarator) const;

    /**
     * @brief Extracts the last component of a qualified name
     * @param qualified Name whose template-argument nesting is respected
     * @return Text following the last :: outside template arguments, or the complete input
     */
    [[nodiscard]] static std::string lastComponent(std::string_view qualified);

    /** @brief Spells a record occurrence without its top-level const or volatile qualifiers. */
    [[nodiscard]] std::optional<std::string> spelledRecordOf(const Json& record) const;

    /**
     * @brief Restores written template arguments while preserving the compiler's semantic type
     * @param node Owned type occurrence to update
     * @param pattern Compiler-recorded pattern at this occurrence, or null when unavailable
     * @param owner Written specialization containing the occurrence
     * @param written Accessible written specializations indexed by source identity
     */
    void resugarType(Json& node, const Json* pattern, const WrittenType& owner,
                     const std::map<std::string, WrittenType>& written) const;

    /** @brief Copies a member with its written specialization name and resugared signature types. */
    [[nodiscard]] Json resugaredMember(const Json& member, const Json* pattern, const WrittenType& owner,
                                       const std::map<std::string, WrittenType>& written) const;

private:
    /** @brief Borrows a matching structural child of the original template pattern. */
    static const Json* patternChild(const Json* pattern, const std::string& kind, const char* key);
    /** @brief Borrows a written type template argument by its compiler parameter index. */
    static const Json* writtenArgumentOf(const Json& written, long long position);
    /** @brief Adds source qualifiers without replacing a differently adjusted semantic type. */
    static Json withQualifiersOf(const Json& node, Json replacement);
    /** @brief Restores written argument occurrences, preserving nested pack structure. */
    void resugarArguments(Json& node, const Json* pattern, const WrittenType& owner,
                           const std::map<std::string, WrittenType>& written) const;
    struct SpellingPolicy;  ///< One operation or nested walk; never retained by the speller.

    static std::string joinParts(const std::vector<std::string>& parts);
    /** @brief C++ calling-convention specifier, empty for cdecl, or nullopt when no supported spelling exists. */
    static std::optional<std::string> callingConventionOf(const Json& node);
    /** @brief Local pointer/reference qualifiers, each preceded by a space. */
    static std::string pointerQualifiersOf(const Json& node);
    static int compareMagnitude(std::string_view digits, std::string_view limit);
    static std::optional<std::string> literalOf(bool isNegative, const std::string& digits);
    static std::optional<std::string> literalSuffixOf(const std::string& name);
    static std::string castOf(const std::string& type, const std::string& operand);
    std::optional<std::string> spellValueType(const Json& type, const SpellingPolicy* policy) const;
    std::optional<std::string> spellNull(const Json& argument, const SpellingPolicy* policy) const;
    std::optional<std::string> spellIntegral(const Json& argument, const std::string& text,
                                             const SpellingPolicy* policy) const;
    std::optional<std::string> spellDeducedDeclaration(const Json& argument, const std::string& spelled,
                                                       const SpellingPolicy* policy) const;
    std::optional<std::string> spellValue(const Json& argument, bool resolveProjectAliases,
                                          const SpellingPolicy* policy) const;
    std::optional<std::string> spellArgument(const Json& argument, bool resolveProjectAliases,
                                             const std::vector<std::string>& compatAliases,
                                             const SpellingPolicy* policy) const;
    std::optional<std::string> spellArguments(const Json& node, bool resolveProjectAliases,
                                              const std::vector<std::string>& compatAliases,
                                              const SpellingPolicy* policy) const;
    std::optional<std::string> nestedNameOf(const std::string& qualified, const Json* scopes,
                                            const SpellingPolicy* policy) const;
    const Json* scopesOfNode(const Json& node, const SpellingPolicy* policy) const;
    std::optional<std::string> spellFunction(const Json& node, const std::vector<std::string>& compatAliases) const;
    static bool preservesAlias(std::string_view qualified, const std::vector<std::string>& compatAliases);
    std::optional<std::string> spellCore(const Json& node, bool resolveProjectAliases,
                                         const std::vector<std::string>& compatAliases,
                                         const SpellingPolicy* policy) const;
    static std::string joinDeclarator(const std::string& specifier, const std::string& declarator);
    static std::string separatedDeclaration(const std::string& full, const std::string& bare,
                                            const std::string& declarator);
    std::optional<std::string> spellDeclarator(const Json& node, std::string declarator, bool prefixed,
                                               const SpellingPolicy* policy) const;
    static const Json* declarationConstantOf(const Json& argument);
    bool isReachable(const Json* entry) const;
    bool isNameableArgument(const Json& argument, bool checksTypes) const;
    bool isWrittenRecord(const Json& node) const;
    std::optional<std::string> declarationUnder(const Json& node, const std::string& declarator,
                                                const SpellingPolicy& policy) const;

    const Description* _index = nullptr;  ///< Borrowed description facts, when exact operations are needed.
};

}  // namespace Volary::Core::Bind
