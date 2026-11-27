/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

/**
 * @file CppTypeSpeller.cpp
 * @brief Spells C++ types and derives names and declarations for binding views
 */

#include "CppTypeSpeller.h"
#include "TypeQueries.h"

#include <algorithm>
#include <cstddef>
#include <format>
#include <map>
#include <utility>
#include <vector>

#include "CodeText.h"

namespace Volary::Core::Bind
{

CppTypeSpeller::CppTypeSpeller(const Description& index) : _index(&index) {}

/** @brief What the policy spelling consults: the description and whether names must be usable by generated C++ */
struct CppTypeSpeller::SpellingPolicy
{
    const Description* index = nullptr;
    bool requiresAccess = true;  ///< False for descriptive text, whose names need not be usable by generated C++
};

static constexpr std::string_view INT_MINIMUM_MAGNITUDE = "2147483648";
static constexpr std::string_view LONG_LONG_MAXIMUM = "9223372036854775807";
static constexpr std::string_view LONG_LONG_MINIMUM_MAGNITUDE = "9223372036854775808";
static constexpr std::string_view UNSIGNED_LONG_LONG_MAXIMUM = "18446744073709551615";

// parts joined with ", ".
std::string CppTypeSpeller::joinParts(const std::vector<std::string>& parts) {
    std::string joined;

    for (size_t index = 0; index < parts.size(); ++index) {
        if (index > 0) {
            joined += ", ";
        }

        joined += parts[index];
    }

    return joined;
}

// Negative, zero or positive as the unsigned decimal digits is below, equal to or above limit.
int CppTypeSpeller::compareMagnitude(std::string_view digits, std::string_view limit) {
    if (digits.size() < limit.size()) {
        return -1;
    }

    if (digits.size() > limit.size()) {
        return 1;
    }

    return digits.compare(limit);
}

// The magnitude digits, negated when isNegative, as a literal whose type holds it; nullopt beyond the long long
// and unsigned long long ranges.
std::optional<std::string> CppTypeSpeller::literalOf(bool isNegative, const std::string& digits) {
    if (isNegative && compareMagnitude(digits, LONG_LONG_MAXIMUM) <= 0) {
        return "-" + digits;
    }

    if (isNegative && digits == LONG_LONG_MINIMUM_MAGNITUDE) {
        return "(-" + std::string(LONG_LONG_MAXIMUM) + " - 1)";
    }

    if (isNegative) {
        return std::nullopt;
    }

    if (compareMagnitude(digits, LONG_LONG_MAXIMUM) <= 0) {
        return digits;
    }

    if (compareMagnitude(digits, UNSIGNED_LONG_LONG_MAXIMUM) <= 0) {
        return digits + "ull";
    }

    return std::nullopt;
}

// The suffix that gives an integer literal builtin type name; nullopt for a type no literal has.
std::optional<std::string> CppTypeSpeller::literalSuffixOf(const std::string& name) {
    if (name == "int") {
        return std::string();
    }

    if (name == "unsigned int") {
        return std::string("u");
    }

    if (name == "long") {
        return std::string("l");
    }

    if (name == "unsigned long") {
        return std::string("ul");
    }

    if (name == "long long") {
        return std::string("ll");
    }

    if (name == "unsigned long long") {
        return std::string("ull");
    }

    return std::nullopt;
}

// "static_cast<T>(operand)" over type; a type opening with '::' gets a space so the '<' cannot read as a digraph.
std::string CppTypeSpeller::castOf(const std::string& type, const std::string& operand) {
    std::string opening = "static_cast<";

    if (type.starts_with("::")) {
        opening += " ";
    }

    return opening + type + ">(" + operand + ")";
}

// Value type type without its top-level cv, under an index-only copy of policy or ordinarily without one; a
// deduction cannot see through a value, so the spelling has no reach.
std::optional<std::string> CppTypeSpeller::spellValueType(const Json& type, const SpellingPolicy* policy) const {
    Json unqualified = type;
    unqualified["const"] = false;
    unqualified["volatile"] = false;

    if (policy == nullptr) {
        return spellDeclarator(unqualified, std::string(), false, nullptr);
    }

    SpellingPolicy indexOnly;
    indexOnly.index = policy->index;
    indexOnly.requiresAccess = policy->requiresAccess;
    return spellDeclarator(unqualified, std::string(), false, &indexOnly);
}

// The null value of template argument: nullptr, cast to its pointer type when its parameter deduces the type;
// nullopt without the facts that decide it.
std::optional<std::string> CppTypeSpeller::spellNull(const Json& argument, const SpellingPolicy* policy) const {
    const Json* deduced = nullptr;
    const auto deducedMember = argument.find("deduced");
    if (deducedMember != argument.end() && !deducedMember->is_null()) {
        deduced = &*deducedMember;
    }
    const std::string nullLiteral = "nullptr";

    if (deduced == nullptr || !deduced->is_boolean()) {
        return std::nullopt;
    }

    if (!deduced->get<bool>()) {
        return nullLiteral;
    }

    const Json* type = nullptr;
    const auto typeMember = argument.find("type");
    if (typeMember != argument.end() && typeMember->is_object()) {
        type = &*typeMember;
    }

    if (type == nullptr) {
        return std::nullopt;
    }

    std::string coreKind;
    const Json& kindSource = Description::innermostStep(*type);
    const auto kindMember = kindSource.find("kind");
    if (kindMember != kindSource.end() && kindMember->is_string()) {
        coreKind = kindMember->get<std::string>();
    }

    if (coreKind != "pointer" && coreKind != "member_pointer") {
        return nullLiteral;
    }

    const std::optional<std::string> pointer = spellValueType(*type, policy);

    if (!pointer) {
        return std::nullopt;
    }

    return castOf(*pointer, nullLiteral);
}

// Integer text of template argument with exactly the argument's type: bare when its parameter fixes the type,
// else suffixed or cast through its type node; nullopt without the facts that decide it.
std::optional<std::string> CppTypeSpeller::spellIntegral(const Json& argument, const std::string& text,
                                                         const SpellingPolicy* policy) const {
    const Json* type = nullptr;
    const auto typeMember = argument.find("type");
    if (typeMember != argument.end() && typeMember->is_object()) {
        type = &*typeMember;
    }
    const Json* deduced = nullptr;
    const auto deducedMember = argument.find("deduced");
    if (deducedMember != argument.end() && !deducedMember->is_null()) {
        deduced = &*deducedMember;
    }

    if (type == nullptr || deduced == nullptr || !deduced->is_boolean()) {
        return std::nullopt;
    }

    bool isNegative = text.starts_with("-");
    std::string digits = text;

    if (isNegative) {
        digits = text.substr(1);
    }

    if (digits.empty() || !std::all_of(digits.begin(), digits.end(), CodeText::isDigit)) {
        return std::nullopt;
    }

    const Json& core = Description::innermostStep(*type);
    std::string coreKind;
    const auto kindMember = core.find("kind");
    if (kindMember != core.end() && kindMember->is_string()) {
        coreKind = kindMember->get<std::string>();
    }

    if (coreKind == "enum") {
        const std::optional<std::string> enumeration = spellValueType(*type, policy);
        const std::optional<std::string> literal = literalOf(isNegative, digits);

        if (!enumeration || !literal) {
            return std::nullopt;
        }

        return castOf(*enumeration, *literal);
    }

    if (!deduced->get<bool>() && coreKind != "builtin") {
        return std::nullopt;
    }

    if (!deduced->get<bool>()) {
        return literalOf(isNegative, digits);
    }

    std::optional<std::string> suffix;
    std::string name;
    const auto nameMember = type->find("name");
    if (nameMember != type->end() && nameMember->is_string()) {
        name = nameMember->get<std::string>();
    }

    std::string kind2Text;
    const auto kind2Member = type->find("kind");
    if (kind2Member != type->end() && kind2Member->is_string()) {
        kind2Text = kind2Member->get<std::string>();
    }
    if (kind2Text == "builtin") {
        suffix = literalSuffixOf(name);
    }

    if (suffix && isNegative && suffix->starts_with("u")) {
        return std::nullopt;
    }

    if (suffix && isNegative && (name == "int" || name == "long") && digits == INT_MINIMUM_MAGNITUDE) {
        return "(-2147483647" + *suffix + " - 1)";
    }

    if (suffix && isNegative && (name == "long" || name == "long long") && digits == LONG_LONG_MINIMUM_MAGNITUDE) {
        return "(-" + std::string(LONG_LONG_MAXIMUM) + *suffix + " - 1)";
    }

    if (suffix && isNegative) {
        return "-" + digits + *suffix;
    }

    if (suffix) {
        return digits + *suffix;
    }

    // A plain char prints in 0..255, so the text is the same whether char is signed.
    std::string name2Text;
    const auto name2Member = core.find("name");
    if (name2Member != core.end() && name2Member->is_string()) {
        name2Text = name2Member->get<std::string>();
    }
    if (coreKind == "builtin" && name2Text == "char" && isNegative) {
        int magnitude = 0;

        for (const char digit : digits) {
            magnitude = magnitude * 10 + (digit - '0');

            if (magnitude > 128) {
                return std::nullopt;
            }
        }

        digits = std::to_string(256 - magnitude);
        isNegative = false;
    }

    const std::optional<std::string> spelledType = spellValueType(*type, policy);
    const std::optional<std::string> literal = literalOf(isNegative, digits);

    if (!spelledType || !literal) {
        return std::nullopt;
    }

    return castOf(*spelledType, *literal);
}

// The declaration spelled that template argument names, with the type its deduced parameter gives it: a
// declaration bound to a reference reads as a parenthesized name, a function pointer is cast so overloads cannot
// clash.
std::optional<std::string> CppTypeSpeller::spellDeducedDeclaration(const Json& argument, const std::string& spelled,
                                                                   const SpellingPolicy* policy) const {
    const Json* deduced = nullptr;
    const auto deducedMember = argument.find("deduced");
    if (deducedMember != argument.end() && !deducedMember->is_null()) {
        deduced = &*deducedMember;
    }
    const Json* type = nullptr;
    const auto typeMember = argument.find("type");
    if (typeMember != argument.end() && typeMember->is_object()) {
        type = &*typeMember;
    }

    if (deduced == nullptr || !deduced->is_boolean() || !deduced->get<bool>() || type == nullptr) {
        return spelled;
    }

    const Json& core = Description::innermostStep(*type);
    std::string coreKind;
    const auto kindMember = core.find("kind");
    if (kindMember != core.end() && kindMember->is_string()) {
        coreKind = kindMember->get<std::string>();
    }

    if (coreKind == "lvalue_reference" && !(argument.contains("cast") && argument.at("cast") == true)) {
        return "(" + spelled + ")";
    }

    const Json* pointee = nullptr;
    const auto pointeeMember = core.find("pointee");
    if (pointeeMember != core.end() && !pointeeMember->is_null()) {
        pointee = &*pointeeMember;
    }
    std::string kind2Text;
    if (pointee != nullptr) {
        const Json& kind2Source = Description::innermostStep(*pointee);
        const auto kind2Member = kind2Source.find("kind");
        if (kind2Member != kind2Source.end() && kind2Member->is_string()) {
            kind2Text = kind2Member->get<std::string>();
        }
    }
    const bool isFunctionPointer =
        (coreKind == "pointer" || coreKind == "member_pointer") && pointee != nullptr && kind2Text == "function";

    if (!isFunctionPointer && !(argument.contains("cast") && argument.at("cast") == true)) {
        return spelled;
    }

    const std::optional<std::string> pointer = spellValueType(*type, policy);

    if (!pointer) {
        return std::nullopt;
    }

    return castOf(*pointer, spelled);
}

// Value template argument with exactly its own type, casting through types spelled by policy; the compatibility
// spelling keeps bare integers, an enumerator's included, and names no other declaration. nullopt otherwise.
std::optional<std::string> CppTypeSpeller::spellValue(const Json& argument, bool resolveProjectAliases,
                                                      const SpellingPolicy* policy) const {
    const Json* constant = nullptr;
    const auto valueMember = argument.find("value");
    if (valueMember != argument.end() && !valueMember->is_null()) {
        constant = &*valueMember;
    }

    if (constant == nullptr) {
        return std::nullopt;
    }

    const Json* value = nullptr;
    const auto value2Member = constant->find("value");
    if (value2Member != constant->end() && !value2Member->is_null()) {
        value = &*value2Member;
    }

    if (value == nullptr) {
        return std::nullopt;
    }

    std::string kind;
    const auto kindMember = value->find("kind");
    if (kindMember != value->end() && kindMember->is_string()) {
        kind = kindMember->get<std::string>();
    }

    if (kind == "decl" && resolveProjectAliases) {
        const Json* integer = nullptr;
        const auto integerMember = value->find("integer");
        if (integerMember != value->end() && !integerMember->is_null()) {
            integer = &*integerMember;
        }

        if (integer != nullptr && integer->is_string()) {
            return integer->get<std::string>();
        }

        return std::nullopt;
    }

    if (kind == "decl") {
        std::string qualified;
        const auto qualifiedMember = value->find("qualified");
        if (qualifiedMember != value->end() && qualifiedMember->is_string()) {
            qualified = qualifiedMember->get<std::string>();
        }

        // Specialization arguments need complete compiler facts before they can be spelled.
        if (qualified.empty() || value->value("specialization", false))
        {
            return std::nullopt;
        }

        const Json* scopesNode = nullptr;
        const auto scopesMember = argument.find("scopes");
        if (scopesMember != argument.end() && scopesMember->is_array()) {
            scopesNode = &*scopesMember;
        }
        const std::optional<std::string> name = nestedNameOf(qualified, scopesNode, policy);

        if (!name) {
            return std::nullopt;
        }

        std::string spelled = "::" + *name;

        if (argument.contains("address") && argument.at("address") == true) {
            spelled = "&::" + *name;
        }

        return spellDeducedDeclaration(argument, spelled, policy);
    }

    if (kind == "null" && !resolveProjectAliases) {
        return spellNull(argument, policy);
    }

    const Json* payload = nullptr;
    const auto value3Member = value->find("value");
    if (value3Member != value->end() && !value3Member->is_null()) {
        payload = &*value3Member;
    }

    if (payload == nullptr) {
        return std::nullopt;
    }

    if (kind == "bool" && payload->is_boolean()) {
        if (payload->get<bool>()) {
            return std::string("true");
        }

        return std::string("false");
    }

    if ((kind == "int" || kind == "uint") && payload->is_string() && resolveProjectAliases) {
        return payload->get<std::string>();
    }

    if ((kind == "int" || kind == "uint") && payload->is_string()) {
        return spellIntegral(argument, payload->get<std::string>(), policy);
    }

    return std::nullopt;
}

// The text of template argument by its kind: a type through policy, a value, or a template's qualified name;
// nullopt for a pack, which its caller flattens, or an argument it cannot spell.
std::optional<std::string> CppTypeSpeller::spellArgument(const Json& argument, bool resolveProjectAliases,
                                                         const std::vector<std::string>& compatAliases,
                                                         const SpellingPolicy* policy) const {
    std::string kind;
    const auto kindMember = argument.find("kind");
    if (kindMember != argument.end() && kindMember->is_string()) {
        kind = kindMember->get<std::string>();
    }

    if (kind == "type") {
        const Json* type = nullptr;
        const auto typeMember = argument.find("type");
        if (typeMember != argument.end() && !typeMember->is_null()) {
            type = &*typeMember;
        }

        if (type != nullptr && resolveProjectAliases) {
            return spell(*type, resolveProjectAliases, compatAliases);
        }

        if (type != nullptr) {
            return spellDeclarator(*type, std::string(), false, policy);
        }

        return std::nullopt;
    }

    if (kind == "value") {
        return spellValue(argument, resolveProjectAliases, policy);
    }

    if (kind == "template" && !resolveProjectAliases) {
        std::string qualified;
        const auto qualifiedMember = argument.find("qualified");
        if (qualifiedMember != argument.end() && qualifiedMember->is_string()) {
            qualified = qualifiedMember->get<std::string>();
        }

        if (!qualified.empty()) {
            const Json* scopesNode = nullptr;
            const auto scopesMember = argument.find("scopes");
            if (scopesMember != argument.end() && scopesMember->is_array()) {
                scopesNode = &*scopesMember;
            }
            const std::optional<std::string> name = nestedNameOf(qualified, scopesNode, policy);

            if (name) {
                return "::" + *name;
            }
        }
    }

    return std::nullopt;
}

// "<a, b>" over the template arguments, a pack's elements in its place; resolved project types include defaults that
// affect their identity. Under policy, type arguments are spelled through it.
std::optional<std::string> CppTypeSpeller::spellArguments(const Json& node, bool resolveProjectAliases,
                                                          const std::vector<std::string>& compatAliases,
                                                          const SpellingPolicy* policy) const {
    const Json* arguments = nullptr;
    const auto argsMember = node.find("args");
    if (argsMember != node.end() && !argsMember->is_null()) {
        arguments = &*argsMember;
    }

    if (arguments == nullptr || !arguments->is_array()) {
        return std::string();
    }

    std::vector<std::string> parts;

    for (const Json& argument : *arguments) {
        std::string qualifiedText;
        const auto qualifiedMember = node.find("qualified");
        if (qualifiedMember != node.end() && qualifiedMember->is_string()) {
            qualifiedText = qualifiedMember->get<std::string>();
        }
        if ((argument.contains("defaulted") && argument.at("defaulted") == true) &&
            (!resolveProjectAliases || preservesAlias(qualifiedText, compatAliases))) {
            continue;
        }

        const Json* elements = nullptr;

        std::string kindText;
        const auto kindMember = argument.find("kind");
        if (kindMember != argument.end() && kindMember->is_string()) {
            kindText = kindMember->get<std::string>();
        }
        if (!resolveProjectAliases && kindText == "pack") {
            const Json* args2Node = nullptr;
            const auto args2Member = argument.find("args");
            if (args2Member != argument.end() && args2Member->is_array()) {
                args2Node = &*args2Member;
            }
            elements = args2Node;

            if (elements == nullptr) {
                return std::nullopt;
            }
        }

        if (elements != nullptr) {
            for (const Json& element : *elements) {
                std::optional<std::string> text = spellArgument(element, false, compatAliases, policy);

                if (!text) {
                    return std::nullopt;
                }

                parts.push_back(std::move(*text));
            }

            continue;
        }

        std::optional<std::string> text = spellArgument(argument, resolveProjectAliases, compatAliases, policy);

        if (!text) {
            return std::nullopt;
        }

        parts.push_back(std::move(*text));
    }

    if (parts.empty() && resolveProjectAliases) {
        return std::string();
    }

    if (parts.empty()) {
        return std::string("<>");
    }

    const std::string joined = joinParts(parts);

    // A '<' directly followed by '::' reads as a digraph, so the space.
    if (joined.starts_with("::")) {
        return "< " + joined + ">";
    }

    return "<" + joined + ">";
}

// qualified inside scopes; under a policy, a name nested in a class template specialization is that
// specialization spelled from its argument facts, not the printed id. nullopt when it does not spell.
std::optional<std::string> CppTypeSpeller::nestedNameOf(const std::string& qualified, const Json* scopes,
                                                        const SpellingPolicy* policy) const {
    // A name starting with '::' is one Select already rewrote from its owner's spelling.
    if (policy == nullptr || policy->index == nullptr || scopes == nullptr || scopes->empty() ||
        qualified.starts_with("::")) {
        return qualified;
    }

    const Json& innermost = scopes->back();

    std::string kindText;
    const auto kindMember = innermost.find("kind");
    if (kindMember != innermost.end() && kindMember->is_string()) {
        kindText = kindMember->get<std::string>();
    }
    if (kindText != "record") {
        return qualified;
    }

    std::string ownerId;
    const auto idMember = innermost.find("id");
    if (idMember != innermost.end() && idMember->is_string()) {
        ownerId = idMember->get<std::string>();
    }
    const Json* owner = policy->index->find(ownerId);

    if (owner == nullptr)
    {
        return std::nullopt;
    }

    // A specialization described by name only has no argument facts to spell.
    const Json* argsNode = nullptr;
    const auto argsMember = owner->find("args");
    if (argsMember != owner->end() && argsMember->is_array()) {
        argsNode = &*argsMember;
    }
    std::string qualifiedText;
    const auto qualifiedMember = owner->find("qualified");
    if (qualifiedMember != owner->end() && qualifiedMember->is_string()) {
        qualifiedText = qualifiedMember->get<std::string>();
    }
    if (argsNode == nullptr && owner->contains("template") && !owner->at("template").is_null())
    {
        return std::nullopt;
    }

    // The compiler's written scope fixes the entire child suffix, including an enum scope.
    // Rebuild the owning record from its argument facts without interpreting its opaque id.
    std::string writtenScope = qualifiedText;
    if (const auto written = innermost.find("qualified"); written != innermost.end())
    {
        if (!written->is_string())
        {
            // Unnamed scopes remain useful in descriptive tables, but cannot be emitted as C++ names.
            if (policy->requiresAccess)
            {
                return std::nullopt;
            }
            return qualified;
        }
        writtenScope = written->get<std::string>();
    }
    if (writtenScope.empty() || !qualified.starts_with(writtenScope + "::"))
    {
        return std::nullopt;
    }
    const Json* scopesNode = nullptr;
    const auto scopesMember = owner->find("scopes");
    if (scopesMember != owner->end() && scopesMember->is_array()) {
        scopesNode = &*scopesMember;
    }
    const std::optional<std::string> ownerName = nestedNameOf(qualifiedText, scopesNode, policy);
    const std::optional<std::string> arguments = spellArguments(*owner, false, {}, policy);

    if (!ownerName || !arguments) {
        return std::nullopt;
    }

    return *ownerName + *arguments + qualified.substr(writtenScope.size());
}

// The scopes of node: its own, else those of its declaration in the index of policy.
const Json* CppTypeSpeller::scopesOfNode(const Json& node, const SpellingPolicy* policy) const {
    const Json* scopes = nullptr;
    const auto scopesMember = node.find("scopes");
    if (scopesMember != node.end() && scopesMember->is_array()) {
        scopes = &*scopesMember;
    }

    if (scopes != nullptr || policy == nullptr || policy->index == nullptr) {
        return scopes;
    }

    std::string idText;
    const auto idMember = node.find("id");
    if (idMember != node.end() && idMember->is_string()) {
        idText = idMember->get<std::string>();
    }
    const Json* entry = policy->index->find(idText);

    if (entry == nullptr) {
        return nullptr;
    }

    const Json* scopes2Node = nullptr;
    if (entry != nullptr) {
        const auto scopes2Member = entry->find("scopes");
        if (scopes2Member != entry->end() && scopes2Member->is_array()) {
            scopes2Node = &*scopes2Member;
        }
    }
    return scopes2Node;
}

// "R (P1, P2)" with its qualifiers and calling convention, the compatibility spelling of a function type node.
std::optional<std::string> CppTypeSpeller::spellFunction(const Json& node,
                                                         const std::vector<std::string>& compatAliases) const {
    const Json* returnType = nullptr;
    const auto returnMember = node.find("return");
    if (returnMember != node.end() && !returnMember->is_null()) {
        returnType = &*returnMember;
    }
    const Json* parameters = nullptr;
    const auto paramsMember = node.find("params");
    if (paramsMember != node.end() && !paramsMember->is_null()) {
        parameters = &*paramsMember;
    }

    if (returnType == nullptr || parameters == nullptr || !parameters->is_array()) {
        return std::nullopt;
    }

    const std::optional<std::string> returned = spell(*returnType, true, compatAliases);

    if (!returned) {
        return std::nullopt;
    }

    std::vector<std::string> parts;

    for (const Json& parameter : *parameters) {
        std::optional<std::string> text = spell(parameter, true, compatAliases);

        if (!text) {
            return std::nullopt;
        }

        parts.push_back(std::move(*text));
    }

    if (node.contains("variadic") && node.at("variadic") == true) {
        parts.push_back("...");
    }

    std::string text = *returned + " (" + joinParts(parts) + ")";

    if (node.contains("method_const") && node.at("method_const") == true) {
        text += " const";
    }

    if (node.contains("method_volatile") && node.at("method_volatile") == true) {
        text += " volatile";
    }

    std::string qualifier;
    const auto refQualifierMember = node.find("ref_qualifier");
    if (refQualifierMember != node.end() && refQualifierMember->is_string()) {
        qualifier = refQualifierMember->get<std::string>();
    }

    if (qualifier == "lvalue") {
        text += " &";
    } else if (qualifier == "rvalue") {
        text += " &&";
    }

    const Json* specification = nullptr;
    const auto noexceptMember = node.find("noexcept");
    if (noexceptMember != node.end() && !noexceptMember->is_null()) {
        specification = &*noexceptMember;
    }

    if (specification != nullptr && (specification->contains("nothrow") && specification->at("nothrow") == true)) {
        text += " noexcept";
    }

    std::string convention;
    const auto callingConventionMember = node.find("calling_convention");
    if (callingConventionMember != node.end() && callingConventionMember->is_string()) {
        convention = callingConventionMember->get<std::string>();
    }

    if (!convention.empty() && convention != "cdecl") {
        text += " [" + convention + "]";
    }

    return text;
}

// Set-declared names and namespace::* patterns retain their public spelling across target data models.
bool CppTypeSpeller::preservesAlias(std::string_view qualified, const std::vector<std::string>& compatAliases) {
    for (const std::string_view name : compatAliases) {
        if (qualified == name || (name.ends_with("::*") && qualified.starts_with(name.substr(0, name.size() - 1)))) {
            return true;
        }
    }

    return false;
}

std::optional<std::string> CppTypeSpeller::callingConventionOf(const Json& node)
{
    const auto convention = node.find("calling_convention");
    if (convention == node.end() || convention->is_null() || *convention == "cdecl")
    {
        return std::string();
    }
    if (!convention->is_string())
    {
        return std::nullopt;
    }
    const std::string& name = convention->get_ref<const std::string&>();
    if (name == "stdcall" || name == "fastcall" || name == "thiscall" || name == "vectorcall" || name == "regcall")
    {
        return "__" + name + " ";
    }
    return std::nullopt;
}

std::string CppTypeSpeller::pointerQualifiersOf(const Json& node)
{
    std::string qualifiers;
    for (const char* key : {"const", "volatile", "restrict"})
    {
        const auto value = node.find(key);
        if (value != node.end() && *value == true)
        {
            qualifiers += std::string_view(key) == "restrict" ? " __restrict" : " " + std::string(key);
        }
    }
    return qualifiers;
}

// The builtin, alias, using, record or enum name of node, or its compatibility function spelling, with its cv.
std::optional<std::string> CppTypeSpeller::spellCore(const Json& node, bool resolveProjectAliases,
                                                     const std::vector<std::string>& compatAliases,
                                                     const SpellingPolicy* policy) const {
    std::string kind;
    const auto kindMember = node.find("kind");
    if (kindMember != node.end() && kindMember->is_string()) {
        kind = kindMember->get<std::string>();
    }
    std::optional<std::string> core;

    if (kind == "builtin") {
        std::string nameText;
        const auto nameMember = node.find("name");
        if (nameMember != node.end() && nameMember->is_string()) {
            nameText = nameMember->get<std::string>();
        }
        core = nameText;
    } else if (kind == "alias" || kind == "using") {
        std::string qualifiedText;
        const auto qualifiedMember = node.find("qualified");
        if (qualifiedMember != node.end() && qualifiedMember->is_string()) {
            qualifiedText = qualifiedMember->get<std::string>();
        }
        core = nestedNameOf(qualifiedText, scopesOfNode(node, policy), policy);
        const Json* templateArguments = nullptr;
        const auto argsMember = node.find("args");
        if (argsMember != node.end() && !argsMember->is_null()) {
            templateArguments = &*argsMember;
        }

        if (core && templateArguments != nullptr && templateArguments->is_array() && !core->empty()) {
            const std::optional<std::string> arguments =
                spellArguments(node, resolveProjectAliases, compatAliases, policy);

            if (arguments) {
                *core += *arguments;
            } else {
                core = std::nullopt;
            }
        }
    } else if (kind == "record" || kind == "enum") {
        std::string qualified2Text;
        const auto qualified2Member = node.find("qualified");
        if (qualified2Member != node.end() && qualified2Member->is_string()) {
            qualified2Text = qualified2Member->get<std::string>();
        }
        const std::optional<std::string> qualified = nestedNameOf(qualified2Text, scopesOfNode(node, policy), policy);
        const std::optional<std::string> arguments = spellArguments(node, resolveProjectAliases, compatAliases, policy);

        if (qualified && !qualified->empty() && arguments) {
            core = "::" + *qualified + *arguments;

            std::string hiddenIdText;
            const auto hiddenIdMember = node.find("id");
            if (hiddenIdMember != node.end() && hiddenIdMember->is_string()) {
                hiddenIdText = hiddenIdMember->get<std::string>();
            }

            const Json* hiddenEntry = nullptr;
            if (_index != nullptr) {
                hiddenEntry = _index->find(hiddenIdText);
            }

            if (hiddenEntry != nullptr && hiddenEntry->value("name_hidden", false)) {
                std::string tagKeyword = "enum";
                if (kind == "record") {
                    tagKeyword = hiddenEntry->value("tag", "struct");
                }

                *core = tagKeyword + " " + *core;
            }
        }
    } else if (kind == "function") {
        core = spellFunction(node, compatAliases);
    }

    if (!core || core->empty()) {
        return std::nullopt;
    }

    if (node.contains("volatile") && node.at("volatile") == true) {
        *core = "volatile " + *core;
    }

    if (node.contains("const") && node.at("const") == true) {
        *core = "const " + *core;
    }

    if (node.contains("restrict") && node.at("restrict") == true)
    {
        *core += " __restrict";
    }
    return core;
}

// specifier followed by declarator, with a space unless the declarator is empty or opens with '*', '&' or '['.
// A declarator opening with '::' is parenthesized so it cannot continue the specifier's nested name.
std::string CppTypeSpeller::joinDeclarator(const std::string& specifier, const std::string& declarator) {
    if (declarator.empty()) {
        return specifier;
    }

    if (declarator.starts_with("::")) {
        return specifier + " (" + declarator + ")";
    }

    const char first = declarator.front();

    if (first == '*' || first == '&' || first == '[') {
        return specifier + declarator;
    }

    return specifier + " " + declarator;
}

// "T name" when full, the type around declarator, is bare followed by it; otherwise full.
std::string CppTypeSpeller::separatedDeclaration(const std::string& full, const std::string& bare,
                                                 const std::string& declarator) {
    if (declarator.empty() || full != bare + declarator) {
        return full;
    }

    return bare + " " + declarator;
}

// node spelled around declarator, built inside out as Clang's type printer builds it; the ordinary spelling
// without policy. prefixed is true when declarator opens with a pointer, member pointer or reference.
std::optional<std::string> CppTypeSpeller::spellDeclarator(const Json& node, std::string declarator, bool prefixed,
                                                           const SpellingPolicy* policy) const {
    std::string kind;
    const auto kindMember = node.find("kind");
    if (kindMember != node.end() && kindMember->is_string()) {
        kind = kindMember->get<std::string>();
    }
    const bool isSugar = kind == "alias" || kind == "using";
    const bool hiddenType = TypeQueries::isHiddenKind(kind);

    if (hiddenType) {
        const Json* target = Description::sugarStep(node);

        if (target == nullptr) {
            return std::nullopt;
        }

        Json qualified = Description::withLocalQualifiers(*target, node);
        return spellDeclarator(qualified, std::move(declarator), prefixed, policy);
    }

    if (policy != nullptr && policy->requiresAccess && isSugar && !isNameable(node)) {
        const Json* target = nullptr;
        const auto targetMember = node.find("target");
        if (targetMember != node.end() && !targetMember->is_null()) {
            target = &*targetMember;
        }

        if (target == nullptr) {
            return std::nullopt;
        }

        Json qualified = Description::withLocalQualifiers(*target, node);
        return spellDeclarator(qualified, std::move(declarator), prefixed, policy);
    }

    if (policy != nullptr && policy->requiresAccess && (kind == "record" || kind == "enum") && !isWrittenRecord(node)) {
        return std::nullopt;
    }

    if (kind == "builtin" || kind == "alias" || kind == "using" || kind == "record" || kind == "enum") {
        const std::optional<std::string> core = spellCore(node, false, {}, policy);

        if (!core) {
            return std::nullopt;
        }

        return joinDeclarator(*core, declarator);
    }

    // A declarator opening with '::' is grouped so the marker cannot continue its nested name.
    if (declarator.starts_with("::") &&
        (kind == "pointer" || kind == "member_pointer" || kind == "lvalue_reference" || kind == "rvalue_reference")) {
        declarator = "(" + declarator + ")";
    }

    if (kind == "pointer" || kind == "member_pointer") {
        const Json* pointee = nullptr;
        const auto pointeeMember = node.find("pointee");
        if (pointeeMember != node.end() && !pointeeMember->is_null()) {
            pointee = &*pointeeMember;
        }

        if (pointee == nullptr) {
            return std::nullopt;
        }

        std::string marker = "*";

        if (kind == "member_pointer") {
            const Json* owner = nullptr;
            const auto classMember = node.find("class");
            if (classMember != node.end() && !classMember->is_null()) {
                owner = &*classMember;
            }

            if (owner == nullptr) {
                return std::nullopt;
            }

            const std::optional<std::string> ownerText = spellDeclarator(*owner, std::string(), false, policy);

            if (!ownerText) {
                return std::nullopt;
            }

            marker = *ownerText + "::*";
        }

        const std::string qualifiers = pointerQualifiersOf(node);

        std::string separator;

        if (!qualifiers.empty() && !declarator.empty()) {
            const char first = declarator.front();

            if (first != '*' && first != '&' && first != '(' && first != '[') {
                separator = " ";
            }
        }

        return spellDeclarator(*pointee, marker + qualifiers + separator + declarator, true, policy);
    }

    if (kind == "lvalue_reference" || kind == "rvalue_reference") {
        const Json* referee = nullptr;
        const auto refereeMember = node.find("referee");
        if (refereeMember != node.end() && !refereeMember->is_null()) {
            referee = &*refereeMember;
        }

        if (referee == nullptr) {
            return std::nullopt;
        }

        std::string marker = "&&";

        if (kind == "lvalue_reference") {
            marker = "&";
        }

        const std::string qualifiers = pointerQualifiersOf(node);
        return spellDeclarator(*referee, marker + qualifiers + (qualifiers.empty() ? "" : " ") + declarator,
                               true, policy);
    }

    if (kind == "array") {
        if (node.contains("extent_expression"))
        {
            return std::nullopt;
        }
        const Json* element = nullptr;
        const auto elementMember = node.find("element");
        if (elementMember != node.end() && !elementMember->is_null()) {
            element = &*elementMember;
        }

        if (element == nullptr) {
            return std::nullopt;
        }

        std::string extentText;
        const Json* extent = nullptr;
        const auto extentMember = node.find("extent");
        if (extentMember != node.end() && !extentMember->is_null()) {
            extent = &*extentMember;
        }

        if (extent != nullptr) {
            extentText = extent->dump();
        }

        if (prefixed) {
            declarator = "(" + declarator + ")";
        }

        Json qualified = Description::withLocalQualifiers(*element, node);
        return spellDeclarator(qualified, declarator + "[" + extentText + "]", false, policy);
    }

    if (kind == "function") {
        const Json* returnType = nullptr;
        const auto returnMember = node.find("return");
        if (returnMember != node.end() && !returnMember->is_null()) {
            returnType = &*returnMember;
        }
        const Json* parameters = nullptr;
        const auto paramsMember = node.find("params");
        if (paramsMember != node.end() && paramsMember->is_array()) {
            parameters = &*paramsMember;
        }

        if (returnType == nullptr || parameters == nullptr) {
            return std::nullopt;
        }

        std::vector<std::string> parts;

        for (const Json& parameter : *parameters) {
            std::optional<std::string> text = spellDeclarator(parameter, std::string(), false, policy);

            if (!text) {
                return std::nullopt;
            }

            parts.push_back(std::move(*text));
        }

        if (node.contains("variadic") && node.at("variadic") == true) {
            parts.push_back("...");
        }

        std::string suffix = "(" + joinParts(parts) + ")";

        if (node.contains("method_const") && node.at("method_const") == true) {
            suffix += " const";
        }

        if (node.contains("method_volatile") && node.at("method_volatile") == true) {
            suffix += " volatile";
        }

        std::string qualifier;
        const auto refQualifierMember = node.find("ref_qualifier");
        if (refQualifierMember != node.end() && refQualifierMember->is_string()) {
            qualifier = refQualifierMember->get<std::string>();
        }

        if (qualifier == "lvalue") {
            suffix += " &";
        } else if (qualifier == "rvalue") {
            suffix += " &&";
        }

        const Json* specification = nullptr;
        const auto noexceptMember = node.find("noexcept");
        if (noexceptMember != node.end() && !noexceptMember->is_null()) {
            specification = &*noexceptMember;
        }

        if (specification != nullptr && (specification->contains("nothrow") && specification->at("nothrow") == true)) {
            suffix += " noexcept";
        }

        const std::optional<std::string> convention = callingConventionOf(node);
        if (!convention)
        {
            return std::nullopt;
        }
        declarator = *convention + declarator;
        if (prefixed)
        {
            declarator = "(" + declarator + ")";
        }

        return spellDeclarator(*returnType, declarator + suffix, false, policy);
    }

    return std::nullopt;
}

std::optional<std::string> CppTypeSpeller::spell(const Json& node, bool resolveProjectAliases,
                                                 const std::vector<std::string>& compatAliases) const {
    const Description* index = _index;
    if (!resolveProjectAliases) {
        if (index != nullptr) {
            SpellingPolicy policy;
            policy.index = index;
            policy.requiresAccess = false;
            return spellDeclarator(node, std::string(), false, &policy);
        }

        return spellDeclarator(node, std::string(), false, nullptr);
    }

    std::string kind;
    const auto kindMember = node.find("kind");
    if (kindMember != node.end() && kindMember->is_string()) {
        kind = kindMember->get<std::string>();
    }
    std::string qualifiedText;
    const auto qualifiedMember = node.find("qualified");
    if (qualifiedMember != node.end() && qualifiedMember->is_string()) {
        qualifiedText = qualifiedMember->get<std::string>();
    }
    const bool resolvesAlias = (kind == "alias" || kind == "using") && !preservesAlias(qualifiedText, compatAliases);

    if (resolvesAlias || TypeQueries::isHiddenKind(kind)) {
        const Json* target = Description::sugarStep(node);

        if (target == nullptr) {
            return std::nullopt;
        }

        // Qualifying an alias qualifies its target, including a pointer itself rather than the pointer's pointee.
        Json qualified = Description::withLocalQualifiers(*target, node);
        return spell(qualified, resolveProjectAliases, compatAliases);
    }

    if (kind == "pointer" || kind == "member_pointer") {
        const Json* pointee = nullptr;
        const auto pointeeMember = node.find("pointee");
        if (pointeeMember != node.end() && !pointeeMember->is_null()) {
            pointee = &*pointeeMember;
        }

        if (pointee == nullptr) {
            return std::nullopt;
        }

        const std::optional<std::string> pointeeText = spell(*pointee, resolveProjectAliases, compatAliases);

        if (!pointeeText) {
            return std::nullopt;
        }

        std::string text = *pointeeText;

        if (kind == "member_pointer") {
            const Json* owner = nullptr;
            const auto classMember = node.find("class");
            if (classMember != node.end() && !classMember->is_null()) {
                owner = &*classMember;
            }
            const std::optional<std::string> ownerText =
                owner == nullptr ? std::nullopt : spell(*owner, true, compatAliases);

            if (!ownerText) {
                return std::nullopt;
            }

            text += " " + *ownerText + "::";
        }

        text += "*";

        text += pointerQualifiersOf(node);
        return text;
    }

    if (kind == "lvalue_reference" || kind == "rvalue_reference") {
        const Json* referee = nullptr;
        const auto refereeMember = node.find("referee");
        if (refereeMember != node.end() && !refereeMember->is_null()) {
            referee = &*refereeMember;
        }

        if (referee == nullptr) {
            return std::nullopt;
        }

        const std::optional<std::string> refereeText = spell(*referee, resolveProjectAliases, compatAliases);

        if (!refereeText) {
            return std::nullopt;
        }

        if (kind == "lvalue_reference") {
            return *refereeText + "&" + pointerQualifiersOf(node);
        }

        return *refereeText + "&&" + pointerQualifiersOf(node);
    }

    if (kind == "array") {
        if (node.contains("extent_expression"))
        {
            return std::nullopt;
        }
        const Json* element = &node;
        std::string extents;
        bool isConst = false;
        bool isVolatile = false;
        bool isRestrict = false;

        while (element != nullptr) {
            isConst = isConst || (element->contains("const") && element->at("const") == true);
            isVolatile = isVolatile || (element->contains("volatile") && element->at("volatile") == true);
            isRestrict = isRestrict || (element->contains("restrict") && element->at("restrict") == true);
            std::string elementKind;
            const auto kind2Member = element->find("kind");
            if (kind2Member != element->end() && kind2Member->is_string()) {
                elementKind = kind2Member->get<std::string>();
            }
            std::string elementQualified;
            const auto qualified2Member = element->find("qualified");
            if (qualified2Member != element->end() && qualified2Member->is_string()) {
                elementQualified = qualified2Member->get<std::string>();
            }

            if (elementKind == "array") {
                if (element->contains("extent_expression"))
                {
                    return std::nullopt;
                }
                const Json* extent = nullptr;
                const auto extentMember = element->find("extent");
                if (extentMember != element->end() && !extentMember->is_null()) {
                    extent = &*extentMember;
                }
                extents += "[" + (extent == nullptr ? std::string() : extent->dump()) + "]";
                const Json* elementNode = nullptr;
                const auto elementMember = element->find("element");
                if (elementMember != element->end() && !elementMember->is_null()) {
                    elementNode = &*elementMember;
                }
                element = elementNode;
            } else if ((elementKind == "alias" || elementKind == "using") &&
                       !preservesAlias(elementQualified, compatAliases)) {
                const Json* targetNode = nullptr;
                const auto targetMember = element->find("target");
                if (targetMember != element->end() && !targetMember->is_null()) {
                    targetNode = &*targetMember;
                }
                element = targetNode;
            } else {
                break;
            }
        }

        if (element == nullptr) {
            return std::nullopt;
        }

        Json qualified = *element;
        qualified["const"] = isConst;
        qualified["volatile"] = isVolatile;
        qualified["restrict"] = isRestrict;
        const std::optional<std::string> elementText = spell(qualified, true, compatAliases);

        if (!elementText) {
            return std::nullopt;
        }

        return *elementText + extents;
    }

    return spellCore(node, resolveProjectAliases, compatAliases, nullptr);
}

// The {kind: decl} constant value template argument names, or nullptr.
const Json* CppTypeSpeller::declarationConstantOf(const Json& argument) {
    std::string kindText;
    const auto kindMember = argument.find("kind");
    if (kindMember != argument.end() && kindMember->is_string()) {
        kindText = kindMember->get<std::string>();
    }
    if (kindText != "value") {
        return nullptr;
    }

    const Json* constant = nullptr;
    const auto valueMember = argument.find("value");
    if (valueMember != argument.end() && !valueMember->is_null()) {
        constant = &*valueMember;
    }

    if (constant == nullptr) {
        return nullptr;
    }

    const Json* value = nullptr;
    const auto value2Member = constant->find("value");
    if (value2Member != constant->end() && !value2Member->is_null()) {
        value = &*value2Member;
    }

    if (value == nullptr)
    {
        return nullptr;
    }

    std::string kind2Text;
    const auto kind2Member = value->find("kind");
    if (kind2Member != value->end() && kind2Member->is_string()) {
        kind2Text = kind2Member->get<std::string>();
    }
    if (kind2Text != "decl") {
        return nullptr;
    }

    return value;
}

// True when entry is found, public or at namespace scope, and every namespace and record enclosing it is named and
// every record public, each enclosing specialization with nameable template arguments.
bool CppTypeSpeller::isReachable(const Json* entry) const {
    const Description& index = *_index;
    if (entry == nullptr) {
        return false;
    }

    std::string access;
    if (entry != nullptr) {
        const auto accessMember = entry->find("access");
        if (accessMember != entry->end() && accessMember->is_string()) {
            access = accessMember->get<std::string>();
        }
    }

    if (!access.empty() && access != "public") {
        return false;
    }

    const Json* scopes = nullptr;
    if (entry != nullptr) {
        const auto scopesMember = entry->find("scopes");
        if (scopesMember != entry->end() && scopesMember->is_array()) {
            scopes = &*scopesMember;
        }
    }

    if (scopes == nullptr) {
        return true;
    }

    for (const Json& scope : *scopes) {
        std::string kind;
        const auto kindMember = scope.find("kind");
        if (kindMember != scope.end() && kindMember->is_string()) {
            kind = kindMember->get<std::string>();
        }

        if (kind == "function") {
            return false;
        }

        std::string nameText;
        const auto nameMember = scope.find("name");
        if (nameMember != scope.end() && nameMember->is_string()) {
            nameText = nameMember->get<std::string>();
        }
        if ((kind == "namespace" || kind == "record") && nameText.empty()) {
            return false;
        }

        if (kind != "record") {
            continue;
        }

        std::string idText;
        const auto idMember = scope.find("id");
        if (idMember != scope.end() && idMember->is_string()) {
            idText = idMember->get<std::string>();
        }
        const Json* owner = index.find(idText);

        if (owner == nullptr) {
            return false;
        }

        std::string ownerAccess;
        const auto access2Member = owner->find("access");
        if (access2Member != owner->end() && access2Member->is_string()) {
            ownerAccess = access2Member->get<std::string>();
        }

        if (!ownerAccess.empty() && ownerAccess != "public") {
            return false;
        }

        const Json* ownerArguments = nullptr;
        const auto argsMember = owner->find("args");
        if (argsMember != owner->end() && argsMember->is_array()) {
            ownerArguments = &*argsMember;
        }

        // A specialization described by name only has no arguments to check.
        if (ownerArguments == nullptr && owner->contains("template") && !owner->at("template").is_null())
        {
            return false;
        }

        if (ownerArguments == nullptr) {
            continue;
        }

        for (const Json& argument : *ownerArguments) {
            if (!isNameableArgument(argument, true)) {
                return false;
            }
        }
    }

    return true;
}

// True when the ordinary spelling of template argument is legal outside its classes, type arguments only when
// checksTypes; a declaration or template without access and scopes facts is not, nor a value that does not spell.
bool CppTypeSpeller::isNameableArgument(const Json& argument, bool checksTypes) const {
    const Description& index = *_index;
    if (argument.contains("defaulted") && argument.at("defaulted") == true) {
        return true;
    }

    std::string kind;
    const auto kindMember = argument.find("kind");
    if (kindMember != argument.end() && kindMember->is_string()) {
        kind = kindMember->get<std::string>();
    }

    if (kind == "type" && !checksTypes) {
        return true;
    }

    if (kind == "type") {
        const Json* type = nullptr;
        const auto typeMember = argument.find("type");
        if (typeMember != argument.end() && !typeMember->is_null()) {
            type = &*typeMember;
        }

        if (type == nullptr) {
            return false;
        }

        return isNameable(*type);
    }

    if (kind == "pack") {
        const Json* elements = nullptr;
        const auto argsMember = argument.find("args");
        if (argsMember != argument.end() && argsMember->is_array()) {
            elements = &*argsMember;
        }

        if (elements == nullptr) {
            return false;
        }

        for (const Json& element : *elements) {
            if (!isNameableArgument(element, checksTypes)) {
                return false;
            }
        }

        return true;
    }

    if (kind == "template" || declarationConstantOf(argument) != nullptr) {
        const Json* scopesNode = nullptr;
        const auto scopesMember = argument.find("scopes");
        if (scopesMember != argument.end() && scopesMember->is_array()) {
            scopesNode = &*scopesMember;
        }
        if (scopesNode == nullptr || !isReachable(&argument)) {
            return false;
        }
    }

    if (kind == "template") {
        return true;
    }

    if (kind == "value") {
        SpellingPolicy indexOnly;
        indexOnly.index = &index;
        return spellValue(argument, false, &indexOnly).has_value();
    }

    return false;
}

// True when record or enum node keeps its written name under the policy: its declaration is reachable and named,
// and its value and template arguments are nameable.
bool CppTypeSpeller::isWrittenRecord(const Json& node) const {
    const Description& index = *_index;
    std::string idText;
    const auto idMember = node.find("id");
    if (idMember != node.end() && idMember->is_string()) {
        idText = idMember->get<std::string>();
    }
    const Json* entry = index.find(idText);

    std::string nameText;
    if (entry != nullptr) {
        const auto nameMember = entry->find("name");
        if (nameMember != entry->end() && nameMember->is_string()) {
            nameText = nameMember->get<std::string>();
        }
    }
    if (!isReachable(entry) || nameText.empty()) {
        return false;
    }

    const Json* arguments = nullptr;
    const auto argsMember = node.find("args");
    if (argsMember != node.end() && argsMember->is_array()) {
        arguments = &*argsMember;
    }

    if (arguments == nullptr) {
        return true;
    }

    for (const Json& argument : *arguments) {
        if (!isNameableArgument(argument, false)) {
            return false;
        }
    }

    return true;
}

bool CppTypeSpeller::isNameable(const Json& node) const {
    if (_index == nullptr) {
        return false;
    }

    const Description& index = *_index;
    std::string kind;
    const auto kindMember = node.find("kind");
    if (kindMember != node.end() && kindMember->is_string()) {
        kind = kindMember->get<std::string>();
    }

    if (kind == "using") {
        return isReachable(&node);
    }

    if (kind == "alias" || kind == "record" || kind == "enum") {
        std::string idText;
        const auto idMember = node.find("id");
        if (idMember != node.end() && idMember->is_string()) {
            idText = idMember->get<std::string>();
        }
        const Json* entry = index.find(idText);

        if (!isReachable(entry)) {
            return false;
        }

        std::string nameText;
        if (entry != nullptr) {
            const auto nameMember = entry->find("name");
            if (nameMember != entry->end() && nameMember->is_string()) {
                nameText = nameMember->get<std::string>();
            }
        }
        if (kind != "alias" && nameText.empty()) {
            return false;
        }

        const Json* arguments = nullptr;
        const auto argsMember = node.find("args");
        if (argsMember != node.end() && argsMember->is_array()) {
            arguments = &*argsMember;
        }

        if (arguments == nullptr) {
            return true;
        }

        for (const Json& argument : *arguments) {
            if (!isNameableArgument(argument, true)) {
                return false;
            }
        }

        return true;
    }

    const bool hiddenType = TypeQueries::isHiddenKind(kind);

    if (hiddenType) {
        const Json* target = Description::sugarStep(node);
        return target != nullptr && isNameable(*target);
    }

    if (kind == "builtin")
    {
        return spell(node).has_value();
    }
    if (kind != "pointer" && kind != "member_pointer" && kind != "lvalue_reference" &&
        kind != "rvalue_reference" && kind != "array" && kind != "function")
    {
        return false;
    }

    for (const Description::TypeChild& part : Description::typeChildren(kind))
    {
        const auto child = node.find(part.key);
        if (child == node.end())
        {
            return false;
        }
        if (!part.sequence)
        {
            if (!child->is_object() || !isNameable(*child))
            {
                return false;
            }
        }
        else
        {
            if (!child->is_array())
            {
                return false;
            }
            for (const Json& element : *child)
            {
                if (!element.is_object() || !isNameable(element))
                {
                    return false;
                }
            }
        }
    }

    return true;
}

std::optional<std::string> CppTypeSpeller::spellExact(const Json& node) const {
    if (_index == nullptr) {
        return std::nullopt;
    }

    SpellingPolicy policy;
    policy.index = _index;
    return spellDeclarator(node, std::string(), false, &policy);
}

// node declaring declarator under policy: "T name" when the name follows the type, else the name inside.
std::optional<std::string> CppTypeSpeller::declarationUnder(const Json& node, const std::string& declarator,
                                                            const SpellingPolicy& policy) const {
    const std::optional<std::string> full = spellDeclarator(node, declarator, false, &policy);
    const std::optional<std::string> bare = spellDeclarator(node, std::string(), false, &policy);

    if (!full || !bare) {
        return std::nullopt;
    }

    return separatedDeclaration(*full, *bare, declarator);
}

std::optional<std::string> CppTypeSpeller::spellDeclaration(const Json& node, const std::string& declarator) const {
    if (_index == nullptr) {
        return std::nullopt;
    }

    SpellingPolicy policy;
    policy.index = _index;
    return declarationUnder(node, declarator, policy);
}

std::string CppTypeSpeller::lastComponent(std::string_view qualified) {
    size_t depth = 0;
    size_t start = 0;

    for (size_t index = 0; index < qualified.size(); ++index) {
        const char character = qualified[index];

        if (character == '<') {
            ++depth;
        } else if (character == '>') {
            if (depth > 0) {
                --depth;
            }
        } else if (character == ':' && depth == 0 && index + 1 < qualified.size() && qualified[index + 1] == ':') {
            start = index + 2;
            ++index;
        }
    }

    return std::string(qualified.substr(start));
}

// Record or alias node record spelled for generated C++ without its own const or volatile; nullopt when it cannot
// be.
std::optional<std::string> CppTypeSpeller::spelledRecordOf(const Json& record) const
{
    Json unqualified = record;
    unqualified["const"] = false;
    unqualified["volatile"] = false;
    return spellExact(unqualified);
}

// Member key of pattern when pattern is of kind kind; nullptr otherwise.
const Json* CppTypeSpeller::patternChild(const Json* pattern, const std::string& kind, const char* key)
{
    if (pattern == nullptr)
    {
        return nullptr;
    }
    std::string patternKind;
    if (const auto member = pattern->find("kind"); member != pattern->end() && member->is_string())
    {
        patternKind = member->get_ref<const Json::string_t&>();
    }

    if (patternKind != kind && !(kind == "record" && patternKind == "dependent_specialization"))
    {
        return nullptr;
    }

    const auto child = pattern->find(key);
    return child == pattern->end() || child->is_null() ? nullptr : &*child;
}

// The type of template argument position of record node written; nullptr when that argument is no type.
const Json* CppTypeSpeller::writtenArgumentOf(const Json& written, long long position)
{
    const Json* arguments = nullptr;
    if (const auto argumentsMember = written.find("args");
        argumentsMember != written.end() && argumentsMember->is_array())
    {
        arguments = &*argumentsMember;
    }

    if (arguments == nullptr || position < 0 || static_cast<size_t>(position) >= arguments->size())
    {
        return nullptr;
    }

    const Json& argument = arguments->at(static_cast<size_t>(position));

    if ((!argument.contains("kind") || argument.at("kind") != "type"))
    {
        return nullptr;
    }

    const auto type = argument.find("type");
    return type == argument.end() || type->is_null() ? nullptr : &*type;
}

// replacement, which stands for type node node, with the const and volatile of node added.
Json CppTypeSpeller::withQualifiersOf(const Json& node, Json replacement)
{
    std::string identity;
    if (const auto identityMember = node.find("unqualified_identity");
        identityMember != node.end() && identityMember->is_string())
    {
        identity = identityMember->get_ref<const Json::string_t&>();
    }
    std::string replacementIdentity;
    if (const auto replacementIdentityMember = replacement.find("unqualified_identity");
        replacementIdentityMember != replacement.end() && replacementIdentityMember->is_string())
    {
        replacementIdentity = replacementIdentityMember->get_ref<const Json::string_t&>();
    }

    // The compiler may already have collapsed references or adjusted an array parameter. Reintroducing the
    // template argument at such a child would change the type, rather than merely restore its written alias.
    if (!identity.empty() && !replacementIdentity.empty() && identity != replacementIdentity)
    {
        return node;
    }

    // Resugaring changes the written route to the type, never the compiler's semantic identity or qualifiers.
    for (const char* key :
         {"canonical", "unqualified_canonical", "canonical_identity", "unqualified_identity",
          "effective_const", "effective_volatile", "effective_restrict"})
    {
        const Json* fact = nullptr;
        if (const auto factMember = node.find(key); factMember != node.end() && !factMember->is_null())
        {
            fact = &*factMember;
        }

        if (fact != nullptr)
        {
            replacement[key] = *fact;
        }
    }

    if ((node.contains("const") && node.at("const") == true))
    {
        replacement["const"] = true;
    }

    if ((node.contains("volatile") && node.at("volatile") == true))
    {
        replacement["volatile"] = true;
    }

    return replacement;
}

// Resugars the type arguments of record or alias node node, aligned with those of pattern when it has them.
void CppTypeSpeller::resugarArguments(Json& node, const Json* pattern, const WrittenType& owner,
                                      const std::map<std::string, WrittenType>& written) const
{
    const auto arguments = node.find("args");
    std::string kind;
    if (const auto member = node.find("kind"); member != node.end() && member->is_string())
    {
        kind = member->get_ref<const Json::string_t&>();
    }
    const Json* patternArguments = patternChild(pattern, kind, "args");

    if (arguments == node.end() || !arguments->is_array())
    {
        return;
    }

    for (size_t position = 0; position < arguments->size(); ++position)
    {
        Json& argument = arguments->at(position);
        auto type = argument.find("type");
        const Json* patternType = nullptr;
        const Json* patternArgument = nullptr;

        if (patternArguments != nullptr && patternArguments->is_array() && position < patternArguments->size())
        {
            patternArgument = &patternArguments->at(position);
            patternType = nullptr;
            if (const auto member = (patternArguments->at(position)).find("type");
                member != (patternArguments->at(position)).end() && !member->is_null())
            {
                patternType = &*member;
            }
        }

        if ((argument.contains("kind") && (argument.at("kind") == "type" || argument.at("kind") == "value")) &&
            type != argument.end() && type->is_object())
        {
            resugarType(*type, patternType, owner, written);
        }
        if (argument.contains("kind") && argument.at("kind") == "pack")
        {
            resugarArguments(argument, patternArgument, owner, written);
        }
    }
}

// Rewrites node, a type a member of specialization owner uses, with template arguments as the aliases in
// written write them; pattern is the class template's own type at that position, or nullptr.
void CppTypeSpeller::resugarType(Json& node, const Json* pattern, const WrittenType& owner,
                                 const std::map<std::string, WrittenType>& written) const
{
    const Description& index = *_index;
    long long depth = 0;
    long long templatePosition = 0;

    if (pattern != nullptr)
    {
        if (const auto fact = pattern->find("depth"); fact != pattern->end() && fact->is_number_integer())
        {
            depth = fact->get<long long>();
        }
        if (const auto fact = pattern->find("index"); fact != pattern->end() && fact->is_number_integer())
        {
            templatePosition = fact->get<long long>();
        }
    }
    const bool namesParameter = pattern != nullptr &&
                                (pattern->contains("kind") && pattern->at("kind") == "template_parameter") &&
                                depth == 0 && !(pattern->contains("pack") && pattern->at("pack") == true);

    if (namesParameter)
    {
        const Json* argument = writtenArgumentOf(*owner.record, templatePosition);

        if (argument != nullptr)
        {
            node = withQualifiersOf(node, *argument);
            return;
        }
    }
    std::string kind;
    if (const auto kindMember = node.find("kind"); kindMember != node.end() && kindMember->is_string())
    {
        kind = kindMember->get_ref<const Json::string_t&>();
    }

    std::string id;
    if (const auto member = node.find("id"); member != node.end() && member->is_string())
    {
        id = member->get_ref<const Json::string_t&>();
    }
    if (kind == "record")
    {
        const auto found = written.find(id);

        if (found != written.end())
        {
            node = withQualifiersOf(node, *found->second.record);
            return;
        }

        resugarArguments(node, pattern, owner, written);
        return;
    }

    if (kind == "alias")
    {
        const Json* declaration = index.find(id);

        if (declaration != nullptr)
        {
            const auto scope = written.find(Description::scopeRecordIdOf(*declaration));

            if (scope != written.end())
            {
                const std::optional<std::string> spelled = spelledRecordOf(*scope->second.record);

                if (spelled)
                {
                    std::string name;
                    if (const auto member = declaration->find("name");
                        member != declaration->end() && member->is_string())
                    {
                        name = member->get_ref<const Json::string_t&>();
                    }
                    node["qualified"] = std::format("{}::{}", *spelled, name);
                }
            }
        }

        resugarArguments(node, pattern, owner, written);
    }

    for (const Description::TypeChild& part : Description::typeChildren(kind))
    {
        auto child = node.find(part.key);
        const Json* patternPart = patternChild(pattern, kind, part.key);
        if (child == node.end())
        {
            continue;
        }
        if (!part.sequence)
        {
            if (child->is_object())
            {
                resugarType(*child, patternPart, owner, written);
            }
            continue;
        }
        if (!child->is_array())
        {
            continue;
        }
        for (size_t position = 0; position < child->size(); ++position)
        {
            const Json* patternElement = nullptr;
            if (patternPart != nullptr && patternPart->is_array() && position < patternPart->size())
            {
                patternElement = &patternPart->at(position);
            }
            resugarType(child->at(position), patternElement, owner, written);
        }
    }
}

// Member member of specialization owner with resugared types, named through its alias; its signature key is
// that of pattern, the member it instantiates, when there is one.
Json CppTypeSpeller::resugaredMember(const Json& member, const Json* pattern, const WrittenType& owner,
                                     const std::map<std::string, WrittenType>& written) const
{
    Json entry = member;
    const Json* patternParameters = nullptr;
    const Json* patternReturn = nullptr;

    if (pattern != nullptr)
    {
        patternParameters = nullptr;
        if (const auto memberFact = pattern->find("params"); memberFact != pattern->end() && memberFact->is_array())
        {
            patternParameters = &*memberFact;
        }
        patternReturn = nullptr;
        if (const auto memberFact = pattern->find("return"); memberFact != pattern->end() && !memberFact->is_null())
        {
            patternReturn = &*memberFact;
        }
    }

    const auto parameters = entry.find("params");

    if (parameters != entry.end() && parameters->is_array())
    {
        for (size_t position = 0; position < parameters->size(); ++position)
        {
            for (const char* key : {"type", "original_type", "signature_type"})
            {
                auto type = parameters->at(position).find(key);
                const Json* patternType = nullptr;

                if (patternParameters != nullptr && position < patternParameters->size())
                {
                    patternType = nullptr;
                    if (const auto memberFact = (patternParameters->at(position)).find(key);
                        memberFact != (patternParameters->at(position)).end() && !memberFact->is_null())
                    {
                        patternType = &*memberFact;
                    }
                }

                if (type != parameters->at(position).end() && type->is_object())
                {
                    resugarType(*type, patternType, owner, written);
                }
            }
        }
    }

    auto returned = entry.find("return");

    if (returned != entry.end() && returned->is_object())
    {
        resugarType(*returned, patternReturn, owner, written);
    }

    if (auto type = entry.find("type"); type != entry.end() && type->is_object())
    {
        const Json* patternType = nullptr;

        if (pattern != nullptr)
        {
            patternType = nullptr;
            if (const auto memberFact = pattern->find("type"); memberFact != pattern->end() && !memberFact->is_null())
            {
                patternType = &*memberFact;
            }
        }

        resugarType(*type, patternType, owner, written);
    }

    std::string memberName;
    if (const auto describedName = member.find("name"); describedName != member.end() && describedName->is_string())
    {
        memberName = describedName->get_ref<const Json::string_t&>();
    }
    entry["qualified"] = std::format("{}::{}", owner.alias, memberName);

    if (pattern != nullptr)
    {
        const auto signature = pattern->find("signature_key");
        if (signature != pattern->end() && signature->is_string() &&
            !signature->get_ref<const Json::string_t&>().empty())
        {
            entry["signature_key"] = *signature;
        }
    }

    return entry;
}
}  // namespace Volary::Core::Bind
