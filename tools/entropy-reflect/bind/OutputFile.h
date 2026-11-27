/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/** @file OutputFile.h
 *  @brief Owned generator output shared by neutral and language-specific modules
 */

#pragma once

#include <string>

namespace Volary::Core::Bind
{

/** @brief One rendered file, relative to the output directory. */
struct OutputFile
{
    std::string relativePath;  ///< UTF-8 path relative to the generation output directory
    std::string contents;
    bool fallback = false;    ///< Uses this file only when this module's selected templates did not supply its path
};

}  // namespace Volary::Core::Bind
