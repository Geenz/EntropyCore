/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/** @file TypeQueries.h
 *  @brief Private queries over description type structure.
 */

#pragma once

#include "Description.h"

#include <array>
#include <string_view>

namespace Volary::Core::Bind::TypeQueries {

struct SugarKind {
    std::string_view kind;
    const char* child;
};

inline constexpr std::array sugarKinds = {
    SugarKind{"alias", "target"},
    SugarKind{"using", "target"},
    SugarKind{"sugar", "target"},
    SugarKind{"decltype", "underlying"},
    SugarKind{"deduced", "deduced"},
    SugarKind{"attributed", "equivalent"},
    SugarKind{"typeof", "underlying"},
    SugarKind{"transform", "underlying"}
};

[[nodiscard]] inline const char* sugarKeyOf(std::string_view kind) {
    for (const SugarKind& entry : sugarKinds) {
        if (entry.kind == kind) {
            return entry.child;
        }
    }

    return nullptr;
}

[[nodiscard]] inline bool isHiddenKind(std::string_view kind) {
    return kind != "alias" && kind != "using" && sugarKeyOf(kind) != nullptr;
}

[[nodiscard]] inline bool isReference(const Json& node) {
    const Json& core = Description::innermostSugar(node);
    const auto kind = core.find("kind");
    return kind != core.end() && (*kind == "lvalue_reference" || *kind == "rvalue_reference");
}

}  // namespace Volary::Core::Bind::TypeQueries
