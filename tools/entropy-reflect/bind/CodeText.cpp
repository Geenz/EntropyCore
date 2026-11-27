/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

/**
 * @file CodeText.cpp
 * @brief ASCII identifier scanning and literal token replacement
 */

#include "CodeText.h"

#include <cstddef>

namespace Volary::Core::Bind
{

void CodeText::replaceAll(std::string& text, const std::string& token, const std::string& replacement) {
    size_t position = text.find(token);

    while (position != std::string::npos) {
        text.replace(position, token.size(), replacement);
        position = text.find(token, position + replacement.size());
    }
}

bool CodeText::isUpperCase(char character) {
    return character >= 'A' && character <= 'Z';
}

bool CodeText::isLowerCase(char character) {
    return character >= 'a' && character <= 'z';
}

bool CodeText::isDigit(char character) {
    return character >= '0' && character <= '9';
}

bool CodeText::isCIdentifier(std::string_view text) {
    if (text.empty() || CodeText::isDigit(text.front())) {
        return false;
    }

    for (const char character : text) {
        const bool isWordCharacter = CodeText::isUpperCase(character) || CodeText::isLowerCase(character) ||
                                     CodeText::isDigit(character) || character == '_';

        if (!isWordCharacter) {
            return false;
        }
    }

    return true;
}

}  // namespace Volary::Core::Bind
