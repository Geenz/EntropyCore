/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

/**
 * @file RulesDocument.h
 * @brief Shared JSONC loading and validation for template sets and binding profiles
 *
 * Validation failures append source-associated errors to a borrowed Report.
 * Readers document whether partially valid data replaces their output arguments.
 */

#pragma once

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "Report.h"

namespace Volary::Core::Bind
{

/**
 * @brief Source context shared by rules readers and their diagnostics
 *
 * Paths are owned values; report is borrowed and must outlive this context.
 * Relative partial paths resolve against directory.
 */
struct RulesSource
{
    std::filesystem::path file;
    std::filesystem::path directory;
    std::string origin;  ///< set or profile
    Report& report;
};

/**
 * @brief Owns one ordered JSONC rule document and its diagnostic source context
 *
 * The report in the copied source context is borrowed and must outlive this
 * document. Readers preserve their documented partial-output behavior and append
 * errors in document traversal order. Loading replaces the owned root.
 */
class RulesDocument
{
public:
    /**
     * @brief Creates an unloaded document with owned paths and a borrowed report
     * @param source Source context copied into this document; report must outlive it
     */
    explicit RulesDocument(RulesSource source);

    /**
     * @brief Retrieves the parsed document
     * @return Borrowed root, invalidated by the next load or document destruction
     */
    [[nodiscard]] const Json& root() const noexcept;

    /**
     * @brief Retrieves the document's source and borrowed report
     * @return Borrowed context owned by this document
     */
    [[nodiscard]] const RulesSource& source() const noexcept;

    /**
     * @brief Appends a rules error with no known line number
     * @param message Error text copied into the report
     */
    void error(const std::string& message) const;

    /**
     * @brief Loads an object-valued JSONC rules file and substitutes string values
     * @param prefix Replacement for every {prefix} token in string values
     * @note The owned root contents are not guaranteed on failure.
     * @return true for an object root; false after reporting read, parse, duplicate-key or root-kind errors
     * @note Object keys are not substituted. Format version validation is separate.
     */
    bool load(const std::string& prefix);

    /**
     * @brief Reports object keys outside an allowed set
     * @param object Rules object to inspect
     * @param allowed Accepted key names
     * @param context Rules section name used in diagnostics
     * @return true when no unknown key was found
     */
    bool checkKeys(const Json& object, const std::vector<std::string>& allowed, const std::string& context) const;

    /**
     * @brief Requires a member to be present without validating its value
     * @param object Rules object to inspect
     * @param key Required member name
     * @param context Rules section name used in diagnostics
     * @return true when the member exists, including a null-valued member
     */
    bool requireKey(const Json& object, const std::string& key, const std::string& context) const;

    /**
     * @brief Reads an optional string member
     * @param object Rules object to inspect
     * @param key Member name
     * @param context Rules section name used in diagnostics
     * @param out Unchanged if absent or wrongly typed; receives the string before emptiness validation
     * @param nonempty Whether a present empty string is rejected
     * @return true when absent or valid; false after reporting an invalid value
     */
    bool readString(const Json& object, const std::string& key, const std::string& context, std::string& out,
                    bool nonempty = false) const;

    /**
     * @brief Reads an optional boolean member
     * @param object Rules object to inspect
     * @param key Member name
     * @param context Rules section name used in diagnostics
     * @param out Replaced on success when present; otherwise unchanged
     * @return true when absent or boolean; false after reporting a different value kind
     */
    bool readBool(const Json& object, const std::string& key, const std::string& context, bool& out) const;

    /**
     * @brief Reads an optional array of strings
     * @param object Rules object to inspect
     * @param key Member name
     * @param context Rules section name used in diagnostics
     * @param out Replaced only when the entire present array is valid; otherwise unchanged
     * @return true when absent or an array containing only strings
     */
    bool readStringList(const Json& object, const std::string& key, const std::string& context,
                        std::vector<std::string>& out) const;

    /**
     * @brief Requires the supported rules format version
     * @return true only when format_version is an integer equal to one
     */
    bool checkFormatVersion() const;

    /**
     * @brief Reads the language-module identity and metadata of a template set
     * @param compatAliases Appended with this set's aliases after successful metadata validation
     * @param parent Receives the declared parent, or an empty string when absent
     * @return Requested view, or an empty string on error; an empty declared view is also returned as empty
     * @note Output arguments are unchanged on error. Reads the owned root after load; requires format_version 1 and
     *       rejects keys other than format_version, view, compat_aliases and parent.
     */
    [[nodiscard]] std::string setView(std::vector<std::string>& compatAliases, std::string& parent) const;

private:
    /**
     * @brief Reads the document file as bytes, returning nullopt when it cannot be read
     */
    [[nodiscard]] std::optional<std::string> readTextFile() const;

    /**
     * @brief Converts a JSON parse error byte offset to its one-based source line
     */
    [[nodiscard]] static unsigned lineOfOffset(const std::string& text, size_t offset);

    /**
     * @brief Replaces every prefix token in string values without changing object keys
     */
    static void substitutePrefix(Json& node, const std::string& prefix);

    RulesSource _source;
    Json _root;
};

}  // namespace Volary::Core::Bind
