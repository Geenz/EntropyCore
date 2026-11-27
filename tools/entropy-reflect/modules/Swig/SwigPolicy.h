/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */
#pragma once

#include "bind/Description.h"

#include <array>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace Volary::Core::Bind {

bool swigIsPresent(const Json& entry, std::string_view key);
std::string_view swigTextFact(const Json& entry, std::string_view key);

struct SwigCrossingPolicy {
    std::string id;
    std::string form;
    std::string family;
    std::string site;
    std::array<std::string, 3> storage;
};

struct SwigAliasPolicy {
    std::string canonical;
    std::string kind;
};

struct SwigRenameRule {
    std::set<std::string, std::less<>> names;
    std::string prefix;
    std::string suffix;
};

class SwigPolicy final {
public:
    [[nodiscard]] static const SwigPolicy& get();

    [[nodiscard]] const std::vector<SwigCrossingPolicy>& crossings() const noexcept;
    [[nodiscard]] bool hasAlias(std::string_view qualified) const;
    [[nodiscard]] std::optional<SwigAliasPolicy> registeredAlias(const TypeView& type) const;
    [[nodiscard]] std::optional<std::string> callback(const TypeView& type) const;
    [[nodiscard]] std::optional<std::string> cCallback(const TypeView& type) const;
    [[nodiscard]] bool isCOnlyCallback(const TypeView& type) const;
    [[nodiscard]] bool isHostCallback(const TypeView& type) const;
    [[nodiscard]] std::string_view sharedPointerFamily() const;
    [[nodiscard]] std::optional<std::string_view> containerForm(std::string_view qualified) const;
    [[nodiscard]] std::optional<std::string> containerFamily(std::string_view form) const;
    [[nodiscard]] bool isContainer(std::string_view qualified) const;
    [[nodiscard]] bool isByteEnum(std::string_view qualified) const;
    [[nodiscard]] bool isBulkScalar(std::string_view name) const;
    [[nodiscard]] bool isReservedParameter(std::string_view name) const;
    [[nodiscard]] const std::set<std::string, std::less<>>& hostReservedMembers() const noexcept;
    [[nodiscard]] bool isPythonModuleName(std::string_view name) const;
    [[nodiscard]] bool isPythonMemberName(std::string_view name) const;
    [[nodiscard]] const SwigRenameRule& csharpParameterRule() const noexcept;
    [[nodiscard]] const SwigRenameRule& pythonParameterRule() const noexcept;
    [[nodiscard]] std::string_view arrayCopyFunction() const;
    [[nodiscard]] std::string_view arrayAssignFunction() const;

private:
    SwigPolicy();

    [[nodiscard]] static SwigRenameRule readRenameRule(const Json& entry);
    [[nodiscard]] static bool listed(const Json& names, std::string_view name);
    [[nodiscard]] std::optional<std::string> callbackSpelling(std::string_view canonical) const;

    Json _source;
    std::vector<SwigCrossingPolicy> _crossings;
    SwigRenameRule _csharpParameterRule;
    SwigRenameRule _pythonParameterRule;
    std::set<std::string, std::less<>> _hostReservedMembers;
};

}  // namespace Volary::Core::Bind
