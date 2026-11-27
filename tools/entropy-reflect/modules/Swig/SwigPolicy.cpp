/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#include "SwigPolicy.h"

#include "SwigResources.h"

#include <algorithm>
#include <utility>

namespace Volary::Core::Bind {

bool swigIsPresent(const Json& entry, std::string_view key) {
    const auto value = entry.find(key);
    return value != entry.end() && !value->is_null();
}

std::string_view swigTextFact(const Json& entry, std::string_view key) {
    const auto value = entry.find(key);

    if (value == entry.end() || !value->is_string()) {
        return {};
    }

    return value->get_ref<const std::string&>();
}

const SwigPolicy& SwigPolicy::get() {
    static const SwigPolicy sPolicy;
    return sPolicy;
}

SwigPolicy::SwigPolicy() : _source(Json::parse(SwigResources::TYPES)) {
    for (const Json& entry : _source.at("crossings")) {
        SwigCrossingPolicy crossing;
        crossing.id = entry.at("id").get<std::string>();
        crossing.form = entry.at("form").get<std::string>();
        crossing.family = entry.at("family").get<std::string>();
        crossing.site = entry.at("site").get<std::string>();
        crossing.storage = {
            entry.at("c").get<std::string>(),
            entry.at("csharp").get<std::string>(),
            entry.at("python").get<std::string>()
        };
        _crossings.push_back(std::move(crossing));
    }

    _csharpParameterRule = readRenameRule(_source.at("csharpRenamedParameters"));
    _pythonParameterRule = readRenameRule(_source.at("pythonRenamedParameters"));

    for (const Json& name : _source.at("hostReservedMembers")) {
        _hostReservedMembers.insert(name.get<std::string>());
    }
}

const std::vector<SwigCrossingPolicy>& SwigPolicy::crossings() const noexcept {
    return _crossings;
}

SwigRenameRule SwigPolicy::readRenameRule(const Json& entry) {
    SwigRenameRule rule;

    for (const Json& name : entry.at("names")) {
        rule.names.insert(name.get<std::string>());
    }

    rule.prefix = entry.at("prefix").get<std::string>();
    rule.suffix = entry.at("suffix").get<std::string>();
    return rule;
}

bool SwigPolicy::listed(const Json& names, std::string_view name) {
    return std::find(names.begin(), names.end(), std::string(name)) != names.end();
}

bool SwigPolicy::hasAlias(std::string_view qualified) const {
    return _source.at("aliases").contains(std::string(qualified));
}

std::optional<SwigAliasPolicy> SwigPolicy::registeredAlias(const TypeView& type) const {
    if (!type) {
        return std::nullopt;
    }

    const Json& aliases = _source.at("aliases");

    for (const Json* occurrence = &type.json(); occurrence != nullptr;
         occurrence = Description::objectSugarStep(*occurrence)) {
        if (occurrence->at("kind") != "alias") {
            continue;
        }

        const auto found = aliases.find(std::string(swigTextFact(*occurrence, "qualified")));

        if (found != aliases.end()) {
            return SwigAliasPolicy{found->at("canonical").get<std::string>(), found->at("kind").get<std::string>()};
        }
    }

    return std::nullopt;
}

std::optional<std::string> SwigPolicy::callbackSpelling(std::string_view canonical) const {
    const Json& callbacks = _source.at("callbacks");
    const auto found = callbacks.find(std::string(canonical));

    if (found == callbacks.end()) {
        return std::nullopt;
    }

    return found->get<std::string>();
}

std::optional<std::string> SwigPolicy::callback(const TypeView& type) const {
    const TypeView semantic = type.semantic();

    if (semantic.kind() != "record") {
        return std::nullopt;
    }

    return callbackSpelling(swigTextFact(semantic.json(), "unqualified_canonical"));
}

std::optional<std::string> SwigPolicy::cCallback(const TypeView& type) const {
    const TypeView semantic = type.semantic();

    if (semantic.kind() != "record") {
        return std::nullopt;
    }

    const Json& callbacks = _source.at("c_callbacks");
    const auto found = callbacks.find(std::string(swigTextFact(semantic.json(), "unqualified_canonical")));

    if (found == callbacks.end()) {
        return std::nullopt;
    }

    return found->get<std::string>();
}

bool SwigPolicy::isCOnlyCallback(const TypeView& type) const {
    const auto spelling = cCallback(type);

    if (!spelling) {
        return false;
    }

    return !_source.at("managed_callbacks").contains(*spelling);
}

bool SwigPolicy::isHostCallback(const TypeView& type) const {
    return callback(type).has_value();
}

std::string_view SwigPolicy::sharedPointerFamily() const {
    return _source.at("sharedPointer").get_ref<const std::string&>();
}

std::optional<std::string_view> SwigPolicy::containerForm(std::string_view qualified) const {
    const Json& containers = _source.at("containers");
    const auto found = containers.find(std::string(qualified));

    if (found == containers.end()) {
        return std::nullopt;
    }

    return found->get_ref<const std::string&>();
}

std::optional<std::string> SwigPolicy::containerFamily(std::string_view form) const {
    for (const auto& [qualified, value] : _source.at("containers").items()) {
        if (value.get_ref<const std::string&>() == form) {
            return qualified;
        }
    }

    return std::nullopt;
}

bool SwigPolicy::isContainer(std::string_view qualified) const {
    return containerForm(qualified).has_value();
}

bool SwigPolicy::isByteEnum(std::string_view qualified) const {
    return listed(_source.at("byteEnums"), qualified);
}

bool SwigPolicy::isBulkScalar(std::string_view name) const {
    return listed(_source.at("bulkScalars"), name);
}

bool SwigPolicy::isReservedParameter(std::string_view name) const {
    return listed(_source.at("reservedParameters"), name);
}

const std::set<std::string, std::less<>>& SwigPolicy::hostReservedMembers() const noexcept {
    return _hostReservedMembers;
}

bool SwigPolicy::isPythonModuleName(std::string_view name) const {
    return listed(_source.at("pythonModuleNames"), name);
}

bool SwigPolicy::isPythonMemberName(std::string_view name) const {
    return listed(_source.at("pythonMemberNames"), name);
}

const SwigRenameRule& SwigPolicy::csharpParameterRule() const noexcept {
    return _csharpParameterRule;
}

const SwigRenameRule& SwigPolicy::pythonParameterRule() const noexcept {
    return _pythonParameterRule;
}

std::string_view SwigPolicy::arrayCopyFunction() const {
    return _source.at("arrayCopyFunction").get_ref<const std::string&>();
}

std::string_view SwigPolicy::arrayAssignFunction() const {
    return _source.at("arrayAssignFunction").get_ref<const std::string&>();
}

}  // namespace Volary::Core::Bind
