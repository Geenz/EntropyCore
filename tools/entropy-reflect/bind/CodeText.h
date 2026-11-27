/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

/**
 * @file CodeText.h
 * @brief Shared lexical operations for generated source and rule tokens
 */

#pragma once

#include <string>
#include <string_view>

namespace Volary::Core::Bind
{

/**
 * @brief Shared lexical operations on generated source text and rule substitutions
 *
 * These operations inspect text only; they do not infer described C++ type facts.
 */
class CodeText
{
public:
    /**
     * @brief Checks the ASCII character shape of a C identifier
     * @param text Candidate identifier
     * @return true for a nonempty letter/underscore-led word containing only letters, digits and underscores
     * @note Keywords and reserved identifier rules are not checked.
     */
    [[nodiscard]] static bool isCIdentifier(std::string_view text);

    /**
     * @brief Replaces every occurrence of a nonempty token in owned text
     * @param text Text updated in place
     * @param token Nonempty text to replace
     * @param replacement Text inserted for each occurrence
     */
    static void replaceAll(std::string& text, const std::string& token, const std::string& replacement);

    /** @brief Checks whether a character is an ASCII uppercase letter. */
    [[nodiscard]] static bool isUpperCase(char character);
    /** @brief Checks whether a character is an ASCII lowercase letter. */
    [[nodiscard]] static bool isLowerCase(char character);
    /** @brief Checks whether a character is an ASCII decimal digit. */
    [[nodiscard]] static bool isDigit(char character);
};

}  // namespace Volary::Core::Bind
