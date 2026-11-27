/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

/**
 * @file ReflectView.h
 * @brief Projects completed reflection into metadata tables and compatibility reports
 */

#pragma once

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "Description.h"

namespace Volary::Core::Bind
{

class Report;

/**
 * @brief Builds reflection metadata and a compatibility baseline from completed reflection
 *
 * Both outputs describe source types and marked members without physical layout
 * data. The builder borrows descriptions and reports unspellable entries while
 * continuing to construct the remaining metadata.
 */
class ReflectView
{
public:
    /**
     * @brief Creates a reflection view builder borrowing completed reflection
     * @param index Completed reflection used to resolve declaration and field types.
     * @param name Output base name, copied into the builder.
     * @param prefix Generated identifier prefix, copied into the builder.
     * @param compatAliases Alias names whose target identity the compatibility output preserves.
     * @param report Diagnostic sink for types that cannot be spelled.
     * @note Referenced arguments and their backing declarations must outlive this builder.
     */
    ReflectView(const Description& index, std::string name, std::string prefix,
                const std::vector<std::string>& compatAliases, Report& report);

    /**
     * @brief Builds reflection metadata tables for marked records and fields
     * @return Owned view containing the output identity, includes and record field metadata.
     * @note Unspellable fields are reported and omitted; check the report before rendering.
     */
    [[nodiscard]] Json build();

    /**
     * @brief Builds the compatibility baseline without physical layout data
     * @return Owned object describing records, marked fields, virtuals, marked functions
     *         and enums referenced by their types.
     * @note Entries whose required types cannot be spelled are reported and omitted;
     *       check the report before saving the baseline.
     */
    [[nodiscard]] Json compat();

    /** @brief Projects the reflection-owned type identities into the existing export manifest. */
    [[nodiscard]] Json exports() const;

private:
    /** @brief Table presentation of a completed source record; owns only spelling materialization. */
    struct TableRecord
    {
        Json entry;
        const Json* facts = nullptr;
        std::string symbol;
    };

    /**
     * @brief Allocates the complete emitted table symbol family without changing uncollided names.
     * @param view Table projection containing transient source identities.
     * @note Only colliding identifiers receive explicit overrides; source identities remain private.
     */
    static void completeSymbols(Json& view);

    /**
     * @brief name with its first ASCII letter lowercased.
     */
    static std::string lowerFirstLetter(std::string name);

    /**
     * @brief text as a quoted C++ string literal; bytes outside printable ASCII become octal escapes.
     */
    static std::string stringLiteralOf(std::string_view text);

    /**
     * @brief What marker argument argument stands for: a declaration's qualified name, a string, a number's text, true
     * or false; its written text for any other value.
     */
    static std::string argumentStringOf(const Json& argument);

    /**
     * @brief Projects source and persisted neutral marker operands through the same table representation.
     */
    Json annotationObjects(const Json& declaration) const;

    /**
     * @brief Returns completed reflection fields in source order for table projection
     */
    std::vector<const Json*> reflectedFieldsOf(const TableRecord& record) const;

    /**
     * @brief type spelled as written; exactly, through index, when it is nameable, which spells a name nested in a
     * specialization from the specialization's arguments.
     */
    std::optional<std::string> writtenTypeOf(const Json& type);

    /** @brief Describes a type in reports without imposing table accessor spelling requirements. */
    [[nodiscard]] std::string reportedTypeOf(const Json& type);

    /**
     * @brief The type of field of record spelled as written; nullopt, with an error, when it cannot be spelled.
     */
    std::optional<std::string> fieldTypeOf(const Json& record, const Json& field);

    /**
     * @brief The view object of field, whose type is already spelled as written.
     */
    Json fieldObjectOf(const Json& field, const std::string& spelled);

    /**
     * @brief The unmarked aggregates that marked fields reach through record, vector element and field types, in
     * first-reach depth-first order, each with its public fields and no table symbols.
     */
    Json valueTypesOf();

    /**
     * @brief Appends the unmarked aggregates type names, and the ones their fields name, to valueTypes, each once.
     */
    void collectValueTypes(const Json& type, std::set<std::string>& seen, Json& valueTypes);

    /**
     * @brief "builtin", "enum" or "record" for type past its sugar; "other" for any other kind.
     */
    static std::string fieldKindOf(const Json& type);

    /**
     * @brief The evaluated integer of enumerator as text, or its source text when it has none.
     */
    static std::string enumeratorValueOf(const Json& enumerator);

    /**
     * @brief The entry's kind and scope names with inline namespaces kept, without template arguments or signature.
     */
    static std::string declarationPathOf(const Json& entry);

    /**
     * @brief The view object of the enum type names past its sugar (qualified, underlying spelling, enumerators); null
     * when it names no enum.
     */
    Json enumObjectOf(const Json& type);

    /**
     * @brief Adds the enums type names through sugar, pointers, references, arrays, function signatures and record
     * template arguments to enums, each once.
     */
    void collectEnums(const Json& type, std::vector<const Json*>& enums, std::set<std::string>& seen);

    /**
     * @brief Project alias targets retain their type identity without exposing a standard alias's platform-specific
     * builtin.
     */
    std::string compatibilityTypeOf(const Json& type);

    /**
     * @brief Resolved parameter types retain alias targets that the written overload key can hide.
     */
    Json canonicalParametersOf(const Json& function);

    const Description& _index;
    std::vector<TableRecord> _records;
    std::vector<Json> _functions;
    std::vector<std::string> _headers;
    std::string _name;
    std::string _prefix;
    const std::vector<std::string>& _compatAliases;
    Report& _report;
};

}  // namespace Volary::Core::Bind
