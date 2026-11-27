/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

/**
 * @file RulesDocument.cpp
 * @brief Loads JSONC rules and reports configuration validation failures
 */

#include "RulesDocument.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "CodeText.h"

namespace Volary::Core::Bind
{

RulesDocument::RulesDocument(RulesSource source) : _source(std::move(source)) {}

const Json& RulesDocument::root() const noexcept {
    return _root;
}

const RulesSource& RulesDocument::source() const noexcept {
    return _source;
}

void RulesDocument::error(const std::string& message) const {
    _source.report.errorAt(_source.file, 0, message);
}

// Whole file as bytes; nullopt when it cannot be read.
std::optional<std::string> RulesDocument::readTextFile() const {
    std::ifstream stream(_source.file, std::ios::binary);

    if (!stream) {
        return std::nullopt;
    }

    std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());

    if (stream.bad()) {
        return std::nullopt;
    }

    return text;
}

// 1-based line of the byte a JSON parse error stopped at.
unsigned RulesDocument::lineOfOffset(const std::string& text, size_t offset) {
    size_t end = std::min(offset, text.size());

    if (end > 0) {
        end--;
    }

    unsigned line = 1;

    for (size_t index = 0; index < end; ++index) {
        if (text[index] == '\n') {
            line++;
        }
    }

    return line;
}

// Replaces {prefix} in every string value under node.
void RulesDocument::substitutePrefix(Json& node, const std::string& prefix) {
    if (node.is_string()) {
        std::string text = node.get<std::string>();
        CodeText::replaceAll(text, "{prefix}", prefix);
        node = std::move(text);
        return;
    }

    if (node.is_array() || node.is_object()) {
        for (Json& child : node) {
            substitutePrefix(child, prefix);
        }
    }
}

// Parses the file of source as JSONC with {prefix} replaced; false when it cannot be read or parsed.
bool RulesDocument::load(const std::string& prefix)
{
    const std::optional<std::string> text = readTextFile();

    if (!text) {
        const auto fileText = _source.file.generic_u8string();
        error(std::format("cannot read '{}'", std::string(fileText.begin(), fileText.end())));
        return false;
    }

    // Let the JSON parser own syntax and escaping. Its events retain duplicate keys
    // that a completed object would otherwise silently overwrite.
    struct Scope
    {
        Json::json_pointer path;
        std::set<std::string> keys;
        std::string member;
        size_t next = 0;
        bool object = false;
    };
    std::vector<Scope> scopes;
    bool unique = true;
    const auto callback = [&](int, Json::parse_event_t event, Json& parsed)
    {
        if (event == Json::parse_event_t::object_start || event == Json::parse_event_t::array_start)
        {
            Json::json_pointer path;
            if (!scopes.empty())
            {
                const Scope& parent = scopes.back();
                path = parent.path / (parent.object ? parent.member : std::to_string(parent.next));
            }
            scopes.push_back({std::move(path), {}, {}, 0, event == Json::parse_event_t::object_start});
        }
        else if (event == Json::parse_event_t::key)
        {
            Scope& scope = scopes.back();
            scope.member = parsed.get<std::string>();
            if (!scope.keys.insert(scope.member).second)
            {
                error(std::format("duplicate key '{}' at '{}'", scope.member,
                                  (scope.path / scope.member).to_string()));
                unique = false;
            }
        }
        else
        {
            if (event == Json::parse_event_t::object_end || event == Json::parse_event_t::array_end)
            {
                scopes.pop_back();
            }
            if (!scopes.empty() && !scopes.back().object)
            {
                ++scopes.back().next;
            }
        }
        return true;
    };

    try
    {
        _root = Json::parse(*text, callback, true, true);
    }
    catch (const Json::parse_error& exception)
    {
        _source.report.errorAt(_source.file, lineOfOffset(*text, exception.byte), exception.what());
        return false;
    }

    if (!unique)
    {
        _root = Json();
        return false;
    }

    substitutePrefix(_root, prefix);

    if (!_root.is_object()) {
        error("the top level must be an object");
        return false;
    }

    return true;
}

// Reports every key of object not in allowed; false when it reported any.
bool RulesDocument::checkKeys(const Json& object, const std::vector<std::string>& allowed,
                              const std::string& context) const {
    bool valid = true;

    for (const auto& item : object.items()) {
        if (std::find(allowed.begin(), allowed.end(), item.key()) == allowed.end()) {
            error(std::format("unknown key '{}' in {}", item.key(), context));
            valid = false;
        }
    }

    return valid;
}

// Reports a missing key of object; false when it is missing.
bool RulesDocument::requireKey(const Json& object, const std::string& key, const std::string& context) const {
    if (object.contains(key)) {
        return true;
    }

    error(std::format("{} needs '{}'", context, key));
    return false;
}

// Reads key of object into out when present; optionally rejects an empty string.
bool RulesDocument::readString(const Json& object, const std::string& key, const std::string& context, std::string& out,
                               bool nonempty) const {
    if (!object.contains(key)) {
        return true;
    }

    const Json& value = object.at(key);

    if (!value.is_string()) {
        error(std::format("'{}' in {} must be a string", key, context));
        return false;
    }

    out = value.get<std::string>();

    if (nonempty && out.empty()) {
        error(std::format("'{}' in {} must not be empty", key, context));
        return false;
    }

    return true;
}

// Reads key of object into out when present; false when it holds anything but a boolean.
bool RulesDocument::readBool(const Json& object, const std::string& key, const std::string& context, bool& out) const {
    if (!object.contains(key)) {
        return true;
    }

    const Json& value = object.at(key);

    if (!value.is_boolean()) {
        error(std::format("'{}' in {} must be true or false", key, context));
        return false;
    }

    out = value.get<bool>();
    return true;
}

// Reads key of object into out when present, replacing it; false when it is not an array of strings.
bool RulesDocument::readStringList(const Json& object, const std::string& key, const std::string& context,
                                   std::vector<std::string>& out) const {
    if (!object.contains(key)) {
        return true;
    }

    const Json& value = object.at(key);

    if (!value.is_array()) {
        error(std::format("'{}' in {} must be an array of strings", key, context));
        return false;
    }

    std::vector<std::string> items;

    for (const Json& item : value) {
        if (!item.is_string()) {
            error(std::format("'{}' in {} must be an array of strings", key, context));
            return false;
        }

        items.push_back(item.get<std::string>());
    }

    out = std::move(items);
    return true;
}

// Checks that the top level names format version 1.
bool RulesDocument::checkFormatVersion() const {
    const Json& root = _root;

    if (!requireKey(root, "format_version", "the top level")) {
        return false;
    }

    const Json& version = root.at("format_version");

    if (!version.is_number_integer() || version.get<long long>() != 1) {
        error("format_version must be 1");
        return false;
    }

    return true;
}

std::string RulesDocument::setView(std::vector<std::string>& compatAliases, std::string& parent) const {
    const Json& root = _root;

    if (!checkFormatVersion()) {
        return std::string();
    }

    if (!checkKeys(root, {"format_version", "view", "compat_aliases", "parent"}, "the top level")) {
        return std::string();
    }

    std::string view;
    std::vector<std::string> aliases;
    std::string setParent;

    if (!requireKey(root, "view", "the top level") || !readString(root, "view", "the top level", view) ||
        !readStringList(root, "compat_aliases", "the top level", aliases) ||
        !readString(root, "parent", "the top level", setParent)) {
        return std::string();
    }

    compatAliases.insert(compatAliases.end(), aliases.begin(), aliases.end());
    parent = std::move(setParent);
    return view;
}

}  // namespace Volary::Core::Bind
