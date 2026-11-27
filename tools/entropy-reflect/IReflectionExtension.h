/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/**
 * @file IReflectionExtension.h
 * @brief Scoped compiler-fact extraction for downstream reflection consumers
 */

#pragma once

#include <nlohmann/json.hpp>
#include <string_view>

namespace clang
{
class Decl;
}

namespace Volary::Core::Reflect
{

/**
 * @brief Adds owned, namespaced facts while the compiler declaration is alive
 *
 * Extensions borrow the declaration and described object only for extract(). They
 * must not retain AST pointers or modify compiler state. A declaration can be
 * revisited as its description is completed; extraction must be deterministic.
 */
class IReflectionExtension
{
public:
    virtual ~IReflectionExtension() = default;

    /** @brief Stable nonempty namespace owned by this extension in the saved description. */
    [[nodiscard]] virtual std::string_view name() const noexcept = 0;

    /**
     * @brief Reads additional compiler facts for one described declaration
     * @param declaration Borrowed compiler declaration; valid only during this call
     * @param described Current compiler description; never changed by the extension
     * @return Owned JSON object; an empty object means no additional facts
     * @note Exceptions become located reflection diagnostics and prevent publication.
     */
    [[nodiscard]] virtual nlohmann::ordered_json extract(const clang::Decl& declaration,
                                                        const nlohmann::ordered_json& described) const = 0;
};

}  // namespace Volary::Core::Reflect
