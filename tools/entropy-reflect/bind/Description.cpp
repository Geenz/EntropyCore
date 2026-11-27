/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

/**
 * @file Description.cpp
 * @brief Declaration lookup, ordering and semantic compiler-facts queries
 */

#include "Description.h"
#include "TypeQueries.h"
#include "Annotations.h"
#include "Report.h"
#include "DescriptionSchema.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <format>
#include <limits>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace Volary::Core::Bind
{

namespace
{

/** @brief Shared absent fact without manufacturing or owning another semantic tree. */
const Json& absentFact()
{
    static const Json absent;
    return absent;
}

/** @brief Borrows a well-typed string fact. */
std::string_view stringFact(const Json& node, const char* key)
{
    const auto value = node.find(key);
    return value != node.end() && value->is_string() ? std::string_view(value->get_ref<const std::string&>())
                                                   : std::string_view();
}

/** @brief Borrows one well-typed structural object. */
const Json* objectFact(const Json& node, const char* key)
{
    const auto value = node.find(key);
    return value != node.end() && value->is_object() ? &*value : nullptr;
}

/**
 * @brief Checks a value against the schema keywords the validator enforces.
 * @note Payloads under "doc" remain opaque.
 */
std::optional<std::string> malformedShape(const Json& value, const Json& schema, const Json& document,
                                        const std::string& path)
{
    if (schema.is_boolean())
    {
        return schema.get<bool>() ? std::nullopt : std::optional(path + " is not permitted");
    }
    if (const auto reference = schema.find("$ref"); reference != schema.end())
    {
        const std::string pointer = reference->get<std::string>();
        if (auto error = malformedShape(value, document.at(Json::json_pointer(pointer.substr(1))), document, path))
        {
            return error;
        }
    }
    if (const auto type = schema.find("type"); type != schema.end())
    {
        const auto matches = [&value](const Json& name)
        {
            return (name == "object" && value.is_object()) || (name == "array" && value.is_array()) ||
                   (name == "string" && value.is_string()) || (name == "null" && value.is_null()) ||
                   (name == "boolean" && value.is_boolean()) || (name == "integer" && value.is_number_integer()) ||
                   (name == "number" && value.is_number());
        };
        if (!(type->is_array() ? std::any_of(type->begin(), type->end(), matches) : matches(*type)))
        {
            return path + " has an invalid value shape";
        }
    }
    if (const auto constant = schema.find("const"); constant != schema.end() && value != *constant)
    {
        return path + " has an invalid discriminant";
    }
    if (const auto choices = schema.find("enum"); choices != schema.end() &&
        std::find(choices->begin(), choices->end(), value) == choices->end())
    {
        return path + " has an unsupported value";
    }
    if (value.is_string())
    {
        const auto minimum = schema.find("minLength");
        if (minimum != schema.end() && value.get_ref<const std::string&>().size() < minimum->get<size_t>())
        {
            return path + " has an empty required string";
        }

        if (const auto pattern = schema.find("pattern"); pattern != schema.end() && pattern->is_string()) {
            const std::regex expression(pattern->get_ref<const std::string&>(), std::regex::ECMAScript);

            if (!std::regex_search(value.get_ref<const std::string&>(), expression)) {
                return path + " has a value outside its pattern";
            }
        }
    }

    if (value.is_number()) {
        if (const auto minimum = schema.find("minimum"); minimum != schema.end() && minimum->is_number()) {
            if (value.get<double>() < minimum->get<double>()) {
                return path + " is below its minimum";
            }
        }

        if (const auto maximum = schema.find("maximum"); maximum != schema.end() && maximum->is_number()) {
            if (value.get<double>() > maximum->get<double>()) {
                return path + " is above its maximum";
            }
        }
    }

    for (const char* keyword : {"anyOf", "oneOf"})
    {
        if (const auto alternatives = schema.find(keyword); alternatives != schema.end())
        {
            std::optional<std::string> bestError;
            bool matched = false;
            for (const Json& branch : *alternatives)
            {
                const auto error = malformedShape(value, branch, document, path);
                if (!error)
                {
                    matched = true;
                    break;
                }
                // A matching discriminated branch gets farther into the object than an unrelated
                // kind/type alternative. Preserve that field path instead of reporting only its owner.
                if (!bestError || error->find(" has ") > bestError->find(" has "))
                {
                    bestError = error;
                }
            }
            if (!matched)
            {
                return bestError.value_or(path + " has no supported schema shape");
            }
        }
    }
    if (const auto branches = schema.find("allOf"); branches != schema.end())
    {
        for (const Json& branch : *branches)
        {
            if (auto error = malformedShape(value, branch, document, path))
            {
                return error;
            }
        }
    }
    if (const auto condition = schema.find("if"); condition != schema.end())
    {
        const char* choice = malformedShape(value, *condition, document, path) ? "else" : "then";
        if (const auto branch = schema.find(choice); branch != schema.end())
        {
            if (auto error = malformedShape(value, *branch, document, path))
            {
                return error;
            }
        }
    }
    if (value.is_object())
    {
        const auto properties = schema.find("properties");
        const auto additional = schema.find("additionalProperties");
        const auto names = schema.find("propertyNames");

        // The discriminant goes first so a wrong alternative of a oneOf fails on its kind, not on a stray key.
        if (properties != schema.end() && properties->contains("kind") && value.contains("kind")) {
            if (auto error = malformedShape(value.at("kind"), properties->at("kind"), document, path + ".kind")) {
                return error;
            }
        }

        if (const auto required = schema.find("required"); required != schema.end()) {
            for (const Json& name : *required) {
                if (!value.contains(name.get_ref<const std::string&>())) {
                    return path + " requires '" + name.get<std::string>() + "'";
                }
            }
        }

        for (const auto& [name, child] : value.items()) {
            if (names != schema.end()) {
                if (auto error = malformedShape(Json(name), *names, document, path + "." + name)) {
                    return error;
                }
            }

            if (name == "doc" && properties != schema.end() && properties->contains("doc")) {
                continue;
            }

            if (properties != schema.end() && properties->contains(name)) {
                if (auto error = malformedShape(child, properties->at(name), document, path + "." + name)) {
                    return error;
                }
            } else if (additional != schema.end() && additional->is_object()) {
                if (auto error = malformedShape(child, *additional, document, path + "." + name)) {
                    return error;
                }
            } else if (additional != schema.end() && additional->is_boolean() && !additional->get<bool>()) {
                return path + "." + name + " is not permitted";
            }
        }
    }
    else if (value.is_array())
    {
        if (const auto items = schema.find("items"); items != schema.end())
        {
            for (size_t index = 0; index < value.size(); ++index)
            {
                if (auto error = malformedShape(value[index], *items, document, std::format("{}[{}]", path, index)))
                {
                    return error;
                }
            }
        }
    }
    return std::nullopt;
}

/** @brief A decimal integer as its sign and its digits without leading zeros. */
struct DecimalInteger {
    bool negative = false;
    std::string_view digits;
};

std::optional<DecimalInteger> decimalOf(std::string_view text) {
    DecimalInteger integer;

    if (text.starts_with('-')) {
        integer.negative = true;
        text.remove_prefix(1);
    }

    const bool digitsOnly = std::all_of(text.begin(), text.end(), [](char character) {
        return character >= '0' && character <= '9';
    });

    if (text.empty() || !digitsOnly) {
        return std::nullopt;
    }

    const size_t first = text.find_first_not_of('0');
    integer.digits = text.substr(std::min(first, text.size() - 1));

    if (integer.digits == "0") {
        integer.negative = false;
    }

    return integer;
}

int compareMagnitude(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) {
        return static_cast<int>(left.size() > right.size()) - static_cast<int>(left.size() < right.size());
    }

    return left.compare(right);
}

bool isGreater(const DecimalInteger& left, const DecimalInteger& right) {
    if (left.negative != right.negative) {
        return right.negative;
    }

    const int order = compareMagnitude(left.digits, right.digits);

    if (left.negative) {
        return order < 0;
    }

    return order > 0;
}

/** @brief Tests an integer against a builtin of at most 64 bits; wider builtins always fit. */
bool fitsBuiltin(const DecimalInteger& integer, unsigned long long bits, bool isSigned) {
    if (bits > 64) {
        return true;
    }

    unsigned long long positiveLimit = std::numeric_limits<unsigned long long>::max();

    if (bits < 64) {
        positiveLimit = (1ull << bits) - 1;
    }

    if (isSigned) {
        positiveLimit = positiveLimit >> 1;
    }

    unsigned long long limit = positiveLimit;

    if (integer.negative) {
        if (!isSigned) {
            return false;
        }

        limit = positiveLimit + 1;
    }

    return compareMagnitude(integer.digits, std::to_string(limit)) <= 0;
}

/** @brief Borrows target.builtins facts for the builtin behind a type's semantic sugar, or null. */
const Json* builtinFactsOf(const Json& type, const Json& builtins) {
    const Json& core = Description::innermostStep(type);

    if (stringFact(core, "kind") != "builtin") {
        return nullptr;
    }

    const auto facts = builtins.find(std::string(stringFact(core, "name")));

    if (facts == builtins.end() || !facts->is_object()) {
        return nullptr;
    }

    return &*facts;
}

/** @brief Returns a builtin's width in bits from its target facts, or zero when unknown. */
unsigned long long bitsOf(const Json* facts) {
    if (facts == nullptr) {
        return 0;
    }

    const auto size = facts->find("size");

    if (size == facts->end() || !size->is_number_integer() || size->get<long long>() <= 0) {
        return 0;
    }

    return size->get<unsigned long long>() * 8;
}

void checkScopedName(const Json& declaration, Report& report) {
    const auto name = declaration.find("name");

    if (name == declaration.end() || !name->is_string()) {
        return;
    }

    std::string expected = name->get<std::string>();
    std::string scope;
    const auto scopes = declaration.find("scopes");

    if (scopes != declaration.end() && scopes->is_array() && !scopes->empty()) {
        const auto prefix = scopes->back().find("qualified");

        if (prefix == scopes->back().end() || !prefix->is_string()) {
            return;
        }

        scope = prefix->get<std::string>();
        expected = std::format("{}::{}", scope, expected);
    }

    const std::string_view qualified = stringFact(declaration, "qualified");

    if (qualified != expected) {
        report.error(declaration.value("location", Json()),
                     std::format("'{}' qualified '{}' does not match its scope '{}'", name->get<std::string>(),
                                 qualified, scope));
    }
}

void checkLayout(const Json& record, Report& report) {
    const Json* layout = objectFact(record, "layout");

    if (layout == nullptr) {
        return;
    }

    const auto align = layout->find("align");

    if (align == layout->end() || !align->is_number_integer()) {
        return;
    }

    const long long value = align->get<long long>();

    if (value <= 0 || (value & (value - 1)) != 0) {
        report.error(record.value("location", Json()), std::format("layout align {} is not a power of two", value));
    }
}

void checkField(const Json& field, const Description& index, const Json& builtins, Report& report) {
    const Json location = field.value("location", Json());
    std::string name(stringFact(field, "name"));

    if (name.empty()) {
        name = stringFact(field, "id");
    }

    const auto width = field.find("bit_width");
    const auto offset = field.find("offset_bits");
    const bool bitField = width != field.end() && width->is_number_integer();

    if (!bitField && offset != field.end() && offset->is_number_integer() && offset->get<long long>() % 8 != 0) {
        report.error(location,
                     std::format("field '{}' offset_bits {} is not a multiple of 8", name, offset->get<long long>()));
    }

    const Json* type = objectFact(field, "type");

    if (!bitField || type == nullptr) {
        return;
    }

    const Json* facts = builtinFactsOf(*type, builtins);
    const Json& core = Description::innermostStep(*type);

    if (stringFact(core, "kind") == "enum") {
        const Json* enumeration = index.findDeclaration(stringFact(core, "id"));
        const Json* underlying = nullptr;

        if (enumeration != nullptr) {
            underlying = objectFact(*enumeration, "underlying");
        }

        if (underlying != nullptr) {
            facts = builtinFactsOf(*underlying, builtins);
        }
    }

    const unsigned long long bits = bitsOf(facts);

    if (bits != 0 && width->get<long long>() > static_cast<long long>(bits)) {
        report.error(location, std::format("field '{}' bit_width {} exceeds its type's {} bits", name,
                                           width->get<long long>(), bits));
    }
}

void checkEnum(const Json& enumeration, const Json& builtins, Report& report) {
    const std::string_view qualified = stringFact(enumeration, "qualified");

    if (const Json* range = objectFact(enumeration, "conversion_range"); range != nullptr) {
        const std::string_view minimum = stringFact(*range, "min");
        const std::string_view maximum = stringFact(*range, "max");
        const std::optional<DecimalInteger> low = decimalOf(minimum);
        const std::optional<DecimalInteger> high = decimalOf(maximum);

        if (low && high && isGreater(*low, *high)) {
            report.error(enumeration.value("location", Json()),
                         std::format("enum '{}' conversion_range min {} exceeds max {}", qualified, minimum, maximum));
        }
    }

    const Json* underlying = objectFact(enumeration, "underlying");
    const auto enumerators = enumeration.find("enumerators");

    if (underlying == nullptr || enumerators == enumeration.end() || !enumerators->is_array()) {
        return;
    }

    const Json* facts = builtinFactsOf(*underlying, builtins);
    const unsigned long long bits = bitsOf(facts);

    if (bits == 0 || !facts->contains("signed") || !facts->at("signed").is_boolean()) {
        return;
    }

    const bool isSigned = facts->at("signed").get<bool>();

    for (const Json& enumerator : *enumerators) {
        const Json* constant = objectFact(enumerator, "value");
        const Json* value = nullptr;

        if (constant != nullptr) {
            value = objectFact(*constant, "value");
        }

        if (value == nullptr || (stringFact(*value, "kind") != "int" && stringFact(*value, "kind") != "uint")) {
            continue;
        }

        const std::string_view text = stringFact(*value, "value");
        const std::optional<DecimalInteger> integer = decimalOf(text);

        if (integer && !fitsBuiltin(*integer, bits, isSigned)) {
            report.error(enumerator.value("location", Json()),
                         std::format("enumerator '{}' value {} is outside its enum's underlying type",
                                     stringFact(enumerator, "name"), text));
        }
    }
}

}  // namespace

TypeView::TypeView(const Description& description, const Json* node)
    : _description(&description), _node(node != nullptr && node->is_object() ? node : nullptr)
{
}

TypeView::operator bool() const noexcept
{
    return _node != nullptr;
}

const Json& TypeView::json() const noexcept
{
    return _node != nullptr ? *_node : absentFact();
}

std::string_view TypeView::kind() const noexcept
{
    return stringFact(json(), "kind");
}

std::string_view TypeView::id() const noexcept
{
    return stringFact(json(), "id");
}

std::string_view TypeView::spelling() const noexcept
{
    return stringFact(json(), "spelling");
}

bool TypeView::isConst() const
{
    return _node != nullptr && Description::isConstAlongSugar(*_node);
}

TypeView TypeView::semantic() const
{
    return _node != nullptr ? TypeView(*_description, &Description::innermostStep(*_node)) : TypeView();
}

DeclarationView TypeView::declaration() const
{
    return _description != nullptr && !id().empty() ? _description->declaration(id()) : DeclarationView();
}

TypeView TypeView::pointee() const
{
    const TypeView resolved = semantic();
    return resolved && (resolved.kind() == "pointer" || resolved.kind() == "block_pointer")
               ? TypeView(*_description, objectFact(resolved.json(), "pointee")) : TypeView();
}

TypeView TypeView::referee() const
{
    const TypeView resolved = semantic();
    return resolved && (resolved.kind() == "lvalue_reference" || resolved.kind() == "rvalue_reference")
               ? TypeView(*_description, objectFact(resolved.json(), "referee")) : TypeView();
}

TypeView TypeView::element() const
{
    const TypeView resolved = semantic();
    return resolved && (resolved.kind() == "array" || resolved.kind() == "vector")
               ? TypeView(*_description, objectFact(resolved.json(), "element")) : TypeView();
}

TypeView TypeView::returnType() const
{
    const TypeView resolved = semantic();
    return resolved.kind() == "function" ? TypeView(*_description, objectFact(resolved.json(), "return")) : TypeView();
}

std::vector<TypeView> TypeView::children() const
{
    std::vector<TypeView> result;
    if (_node != nullptr)
    {
        for (const Description::TypeEdge& edge : Description::typeEdges(*_node))
        {
            if (edge.role != Description::TypeRole::TemplateArgument)
            {
                result.emplace_back(*_description, edge.node);
            }
        }
    }
    return result;
}

DeclarationView::DeclarationView(const Description& description, const Json* node)
    : _description(&description), _node(node != nullptr && node->is_object() ? node : nullptr)
{
}

DeclarationView::operator bool() const noexcept
{
    return _node != nullptr;
}

const Json& DeclarationView::json() const noexcept
{
    return _node != nullptr ? *_node : absentFact();
}

std::string_view DeclarationView::kind() const noexcept
{
    return stringFact(json(), "kind");
}

std::string_view DeclarationView::id() const noexcept
{
    return stringFact(json(), "id");
}

std::string_view DeclarationView::name() const noexcept
{
    return stringFact(json(), "name");
}

std::string_view DeclarationView::qualifiedName() const noexcept
{
    return stringFact(json(), "qualified");
}

std::string_view DeclarationView::access() const noexcept
{
    return stringFact(json(), "access");
}

TypeView DeclarationView::type() const
{
    return _description != nullptr ? TypeView(*_description, objectFact(json(), "type")) : TypeView();
}

TypeView DeclarationView::returnType() const
{
    return _description != nullptr ? TypeView(*_description, objectFact(json(), "return")) : TypeView();
}

TypeView DeclarationView::underlyingType() const
{
    return _description != nullptr ? TypeView(*_description, objectFact(json(), kind() == "alias" ? "target" : "underlying"))
                                   : TypeView();
}

std::vector<DeclarationView> DeclarationView::members(const char* key) const
{
    std::vector<DeclarationView> result;
    const auto entries = json().find(key);
    if (entries != json().end() && entries->is_array())
    {
        for (const Json& entry : *entries)
        {
            if (entry.is_object())
            {
                result.emplace_back(*_description, &entry);
            }
        }
    }
    return result;
}

std::vector<DeclarationView> DeclarationView::fields() const
{
    return members("fields");
}

std::vector<DeclarationView> DeclarationView::methods() const
{
    return members("methods");
}

std::vector<DeclarationView> DeclarationView::constructors() const
{
    return members("constructors");
}

std::vector<DeclarationView> DeclarationView::destructors() const
{
    return members("destructors");
}

std::vector<DeclarationView> DeclarationView::enumerators() const
{
    return members("enumerators");
}

std::vector<DeclarationView> DeclarationView::parameters() const
{
    return members("params");
}

std::vector<DeclarationView> DeclarationView::bases() const
{
    std::vector<DeclarationView> result;
    for (const DeclarationView& base : members("bases"))
    {
        DeclarationView declaration = base.type().semantic().declaration();
        if (declaration)
        {
            result.push_back(declaration);
        }
    }
    return result;
}

DeclarationView DeclarationView::owner() const
{
    if (_node == nullptr)
    {
        return {};
    }
    const auto found = _description->_owners.find(_node);
    return found == _description->_owners.end() ? DeclarationView() : DeclarationView(*_description, found->second);
}

const Json* DeclarationView::annotation(const Annotations& annotations, std::string_view name) const
{
    return annotations.find(id(), name);
}

DeclarationView DeclarationView::primaryTemplate() const
{
    const Json* facts = objectFact(json(), "template");
    return facts != nullptr ? _description->declaration(stringFact(*facts, kind() == "record" ? "id" : "primary"))
                            : DeclarationView();
}

DeclarationView DeclarationView::selectedPartial() const
{
    const Json* facts = objectFact(json(), "template");
    return facts != nullptr ? _description->declaration(stringFact(*facts, "partial")) : DeclarationView();
}

std::string_view DeclarationView::specializationKind() const noexcept
{
    if (const std::string_view kind = stringFact(json(), "specialization_kind"); !kind.empty())
    {
        return kind;
    }
    const Json* facts = objectFact(json(), "template");
    return facts != nullptr ? stringFact(*facts, "specialization_kind") : std::string_view();
}

std::vector<DeclarationView> DeclarationView::specializations() const
{
    std::vector<DeclarationView> result;
    const Json* facts = kind() == "class_template" ? _node : objectFact(json(), "template");
    if (facts != nullptr)
    {
        const auto entries = facts->find("specializations");
        if (entries != facts->end() && entries->is_array())
        {
            for (const Json& id : *entries)
            {
                if (id.is_string())
                {
                    DeclarationView declaration = _description->declaration(id.get_ref<const std::string&>());
                    if (declaration)
                    {
                        result.push_back(declaration);
                    }
                }
            }
        }
    }
    return result;
}

std::vector<DeclarationView> Description::declarations() const
{
    std::vector<DeclarationView> result;
    const auto entries = _description->find("declarations");
    if (entries != _description->end() && entries->is_array())
    {
        for (const Json& entry : *entries)
        {
            if (entry.is_object())
            {
                result.emplace_back(*this, &entry);
            }
        }
    }
    return result;
}

DeclarationView Description::declaration(std::string_view id) const
{
    return DeclarationView(*this, findDeclaration(id));
}

const Json& Description::extensions() const noexcept
{
    const auto extensions = _description->find("extensions");
    return extensions != _description->end() ? *extensions : absentFact();
}

std::span<const Description::TypeChild> Description::typeChildren(std::string_view kind)
{
    static constexpr TypeChild target[] = {{"target", false}};
    static constexpr TypeChild attributed[] = {{"modified", false}, {"equivalent", false}};
    static constexpr TypeChild transform[] = {{"target", false}, {"underlying", false}};
    static constexpr TypeChild pointer[] = {{"pointee", false}};
    static constexpr TypeChild memberPointer[] = {{"pointee", false}, {"class", false}};
    static constexpr TypeChild reference[] = {{"referee", false}};
    static constexpr TypeChild element[] = {{"element", false}};
    static constexpr TypeChild function[] = {{"return", false}, {"params", true}};
    static constexpr TypeChild underlying[] = {{"underlying", false}};
    static constexpr TypeChild deduced[] = {{"deduced", false}};
    static constexpr TypeChild value[] = {{"value", false}};
    static constexpr TypeChild pattern[] = {{"pattern", false}};
    static constexpr TypeChild packIndex[] = {{"pattern", false}, {"params", true}};
    static constexpr TypeChild qualifier[] = {{"qualifier_type", false}};

    if (kind == "alias" || kind == "using" || kind == "sugar")
    {
        return target;
    }
    if (kind == "transform")
    {
        return transform;
    }
    if (kind == "attributed")
    {
        return attributed;
    }
    if (kind == "pointer" || kind == "block_pointer" || kind == "address_space")
    {
        return pointer;
    }
    if (kind == "member_pointer")
    {
        return memberPointer;
    }
    if (kind == "lvalue_reference" || kind == "rvalue_reference")
    {
        return reference;
    }
    if (kind == "array" || kind == "vector" || kind == "matrix" || kind == "complex")
    {
        return element;
    }
    if (kind == "function")
    {
        return function;
    }
    if (kind == "decltype" || kind == "typeof")
    {
        return underlying;
    }
    if (kind == "deduced")
    {
        return deduced;
    }
    if (kind == "atomic")
    {
        return value;
    }
    if (kind == "pack_expansion")
    {
        return pattern;
    }
    if (kind == "pack_index")
    {
        return packIndex;
    }
    if (kind == "dependent_name")
    {
        return qualifier;
    }
    return {};
}

std::vector<Description::TypeEdge> Description::typeEdges(const Json& node)
{
    std::vector<TypeEdge> edges;
    const auto kind = node.find("kind");
    if (kind == node.end() || !kind->is_string())
    {
        return edges;
    }
    for (const TypeChild& child : typeChildren(kind->get_ref<const std::string&>()))
    {
        const auto value = node.find(child.key);
        if (value == node.end())
        {
            continue;
        }
        const TypeRole role = *kind == "attributed" && std::string_view(child.key) == "modified"
                                  ? TypeRole::Written : TypeRole::Semantic;
        if (!child.sequence && value->is_object())
        {
            edges.push_back({&*value, role, nullptr});
        }
        else if (child.sequence && value->is_array())
        {
            for (const Json& element : *value)
            {
                if (element.is_object())
                {
                    edges.push_back({&element, role, nullptr});
                }
            }
        }
    }
    if (const auto written = node.find("written_referee"); written != node.end() && written->is_object())
    {
        edges.push_back({&*written, TypeRole::Written, nullptr});
    }
    if (const auto head = node.find("head"); head != node.end() && head->is_object())
    {
        if (const auto qualifier = head->find("qualifier_type"); qualifier != head->end() && qualifier->is_object())
        {
            edges.push_back({&*qualifier, TypeRole::Semantic, nullptr});
        }
    }
    const auto arguments = node.find("args");
    std::vector<const Json*> pending;
    if (arguments != node.end() && arguments->is_array())
    {
        for (auto argument = arguments->rbegin(); argument != arguments->rend(); ++argument)
        {
            pending.push_back(&*argument);
        }
    }
    if (const auto constraint = node.find("constraint"); constraint != node.end() && constraint->is_object())
    {
        if (const auto nestedArguments = constraint->find("args"); nestedArguments != constraint->end() && nestedArguments->is_array())
        {
            for (auto argument = nestedArguments->rbegin(); argument != nestedArguments->rend(); ++argument)
            {
                pending.push_back(&*argument);
            }
        }
    }
    if (const auto head = node.find("head"); head != node.end() && head->is_object())
    {
        if (const auto nestedArguments = head->find("args"); nestedArguments != head->end() && nestedArguments->is_array())
        {
            for (auto argument = nestedArguments->rbegin(); argument != nestedArguments->rend(); ++argument)
            {
                pending.push_back(&*argument);
            }
        }
    }
    while (!pending.empty())
    {
        const Json& argument = *pending.back();
        pending.pop_back();
        const auto argumentKind = argument.find("kind");
        if (argumentKind == argument.end() || !argumentKind->is_string())
        {
            continue;
        }
        if (*argumentKind == "pack")
        {
            const auto elements = argument.find("args");
            if (elements != argument.end() && elements->is_array())
            {
                for (auto element = elements->rbegin(); element != elements->rend(); ++element)
                {
                    pending.push_back(&*element);
                }
            }
        }
        else if (*argumentKind == "type" || *argumentKind == "value")
        {
            const auto type = argument.find("type");
            if (type != argument.end() && type->is_object())
            {
                edges.push_back({&*type, *argumentKind == "type" ? TypeRole::TypeArgument : TypeRole::ValueArgument,
                                 &argument});
            }
        }
        else if (*argumentKind == "template")
        {
            edges.push_back({&argument, TypeRole::TemplateArgument, &argument});
        }
    }
    return edges;
}

void Description::visitTypes(const Json& node, const std::function<bool(const TypeEdge&)>& visit)
{
    std::vector<TypeEdge> pending{{&node, TypeRole::Semantic, nullptr}};
    while (!pending.empty())
    {
        const TypeEdge edge = pending.back();
        pending.pop_back();
        if (!visit(edge) || edge.role == TypeRole::TemplateArgument)
        {
            continue;
        }
        const std::vector<TypeEdge> children = typeEdges(*edge.node);
        pending.insert(pending.end(), children.rbegin(), children.rend());
    }
}

Description::DeclarationOrderKey Description::orderKeyOf(const Json& entry, const std::vector<std::string>& headers) {
    const auto locationMember = entry.find("location");
    const Json noLocation;
    const Json& location = locationMember == entry.end() ? noLocation : *locationMember;
    std::string file;
    const auto fileValue = location.find("file");
    if (fileValue != location.end() && fileValue->is_string()) {
        file = fileValue->get<std::string>();
    }
    size_t group = 2;
    size_t headerIndex = 0;

    if (location.is_object()) {
        group = 1;
        const auto listed = std::find(headers.begin(), headers.end(), file);

        if (listed != headers.end()) {
            group = 0;
            headerIndex = static_cast<size_t>(listed - headers.begin());
        }
    }

    long long line = 0;
    const auto lineValue = location.find("line");
    if (lineValue != location.end() && lineValue->is_number_integer()) {
        line = lineValue->get<long long>();
    }
    long long column = 0;
    const auto columnValue = location.find("column");
    if (columnValue != location.end() && columnValue->is_number_integer()) {
        column = columnValue->get<long long>();
    }
    std::string id;
    const auto idValue = entry.find("id");
    if (idValue != entry.end() && idValue->is_string()) {
        id = idValue->get<std::string>();
    }
    return DeclarationOrderKey{group, headerIndex, file, line, column, id};
}

const Json* Description::reflection() const
{
    const auto found = _description->find("reflection");
    return found != _description->end() && found->is_object() ? &*found : nullptr;
}

std::string Description::compactIdOf(std::string_view publicName)
{
    uint64_t value = 14695981039346656037ull;
    for (const unsigned char character : publicName)
    {
        value ^= character;
        value *= 1099511628211ull;
    }
    return std::format("{:016x}", value);
}

const Json* Description::annotation(std::string_view declaration, std::string_view name) const
{
    const Json* facts = reflection();
    if (facts == nullptr)
    {
        return nullptr;
    }
    const auto annotations = facts->find("annotations");
    if (annotations == facts->end())
    {
        return nullptr;
    }
    const auto target = annotations->find(std::string(declaration));
    if (target == annotations->end())
    {
        return nullptr;
    }
    const auto value = target->find(std::string(name));
    return value == target->end() ? nullptr : &value->at("value");
}

bool Description::hasMarker(const Json& declaration, std::string_view marker) const
{
    if (const Json* completed = reflection(); completed != nullptr && completed->contains("annotations"))
    {
        const auto target = completed->at("annotations").find(declaration.value("id", std::string()));
        if (target == completed->at("annotations").end())
        {
            return false;
        }
        return std::any_of(target->begin(), target->end(), [&](const Json& value)
        {
            return value.value("marker", std::string()) == marker;
        });
    }
    const auto source = declaration.find("annotations");
    if (source != declaration.end() && source->is_array())
    {
        for (const Json& value : *source)
        {
            if (value.value("name", std::string()) == marker)
            {
                return true;
            }
        }
    }
    return false;
}

bool Description::isMarked(const Json& declaration) const
{
    const auto inputs = _description->find("inputs");
    if (inputs == _description->end() || !inputs->contains("select"))
    {
        return false;
    }
    for (const Json& marker : inputs->at("select"))
    {
        const auto selected = declaration.find("selected_by");
        if (marker.is_string() && (hasMarker(declaration, marker.get_ref<const std::string&>()) ||
            (selected != declaration.end() && selected->is_array() &&
             std::find(selected->begin(), selected->end(), marker) != selected->end())))
        {
            return true;
        }
    }
    return false;
}

bool Description::isSelectedField(const Json& record, const Json& field) const
{
    if (isMarked(field)) {
        return true;
    }

    return hasMarker(record, "entropy::class") && hasMarker(field, "entropy::field");
}

const Json* Description::reflectionRecord(std::string_view identity) const
{
    const auto found = _reflectionRecords.find(std::string(identity));
    return found == _reflectionRecords.end() ? nullptr : found->second;
}

Description::Description(const Json& description) : _description(&description) {
    if (const Json* facts = reflection(); facts != nullptr && facts->contains("records"))
    {
        for (const Json& record : facts->at("records"))
        {
            _reflectionRecords.emplace(record.at("id").get<std::string>(), &record);
        }
    }
    const auto declarations = description.find("declarations");

    if (declarations == description.end() || !declarations->is_array()) {
        return;
    }

    _entries.reserve(declarations->size());

    for (const Json& entry : *declarations) {
        const auto id = entry.find("id");

        if (id != entry.end() && id->is_string()) {
            const auto [found, inserted] = _entries.emplace(id->get<std::string>(), &entry);
            if (!inserted && found->second != nullptr)
            {
                _duplicateIds.push_back(found->first);
                found->second = nullptr;
            }
        }
    }
    visitDeclarations([&](const Json& entry)
    {
        for (const char* key : {"fields", "constructors", "destructors", "methods", "enumerators", "params"})
        {
            const auto members = entry.find(key);
            if (members != entry.end() && members->is_array())
            {
                for (const Json& member : *members)
                {
                    _owners.emplace(&member, &entry);
                }
            }
        }
        const auto id = entry.find("id");
        if (id != entry.end() && id->is_string())
        {
            const auto [found, inserted] = _declarations.emplace(id->get<std::string>(), &entry);
            if (!inserted)
            {
                found->second = nullptr;
            }
        }
    });
}

bool Description::validateIdentities(Report& report) const
{
    std::set<std::string> defined;
    std::set<std::string> reported;
    visitDeclarations([&](const Json& declaration)
    {
        const auto id = declaration.find("id");
        if (id == declaration.end() || !id->is_string() || id->get_ref<const std::string&>().empty())
        {
            report.error(declaration.value("location", Json()), "description declaration requires a nonempty id");
        }
        else if (!defined.insert(id->get<std::string>()).second && reported.insert(id->get<std::string>()).second)
        {
            report.error(declaration.value("location", Json()),
                         std::format("description contains duplicate declaration id '{}'", id->get<std::string>()));
        }
    });
    return !report.failed();
}

void Description::visitDeclarations(const std::function<void(const Json&)>& visit) const
{
    const auto declarations = _description->find("declarations");
    if (declarations == _description->end() || !declarations->is_array())
    {
        return;
    }
    for (const Json& declaration : *declarations)
    {
        if (!declaration.is_object())
        {
            continue;
        }
        visit(declaration);
        for (const char* key : {"fields", "constructors", "destructors", "methods", "enumerators"})
        {
            const auto members = declaration.find(key);
            if (members != declaration.end() && members->is_array())
            {
                for (const Json& member : *members)
                {
                    if (member.is_object())
                    {
                        visit(member);
                    }
                }
            }
        }
    }
}

const Json* Description::findDeclaration(std::string_view id) const
{
    const auto found = _declarations.find(std::string(id));
    return found == _declarations.end() ? nullptr : found->second;
}

// Reference traversal follows the published schema, never arbitrary keys in user-authored data.
// This is a visitor, not a JSON Schema validator: type and kind guards select the schema's structural branches.
bool Description::referenceBranchApplies(const Json& value,
                                      const Json& schema)
{
    if (schema.is_boolean())
    {
        return schema.get<bool>();
    }
    if (const auto type = schema.find("type"); type != schema.end())
    {
        const auto matches = [&value](const Json& name)
        {
            return (name == "object" && value.is_object()) || (name == "array" && value.is_array()) ||
                   (name == "string" && value.is_string()) || (name == "null" && value.is_null()) ||
                   (name == "boolean" && value.is_boolean()) || (name == "integer" && value.is_number_integer()) ||
                   (name == "number" && value.is_number());
        };
        const bool matchesType = type->is_array() ? std::any_of(type->begin(), type->end(), matches) : matches(*type);
        if (!matchesType)
        {
            return false;
        }
    }
    if (const auto constant = schema.find("const"); constant != schema.end() && value != *constant)
    {
        return false;
    }
    if (const auto values = schema.find("enum"); values != schema.end() &&
        std::find(values->begin(), values->end(), value) == values->end())
    {
        return false;
    }
    if (value.is_object())
    {
        const auto properties = schema.find("properties");
        if (properties != schema.end())
        {
            for (const auto& [name, property] : properties->items())
            {
                if (!property.contains("const") && !property.contains("enum"))
                {
                    continue;
                }
                const auto member = value.find(name);
                if (member != value.end() && !referenceBranchApplies(*member, property))
                {
                    return false;
                }
            }
        }
    }
    return true;
}

void Description::collectReferences(const Json& value, const Json& schema,
                                  const Json& document, std::map<std::string, Json>& references, Report& report,
                                  const Json& builtins, const Json& inheritedLocation, Json* normalized)
{
    if (!referenceBranchApplies(value, schema) || schema.is_boolean())
    {
        return;
    }
    const Json location = value.is_object() && value.contains("location") && value.at("location").is_object()
        ? value.at("location") : inheritedLocation;
    if (value.is_null())
    {
        for (const char* keyword : {"anyOf", "oneOf"})
        {
            const auto alternatives = schema.find(keyword);
            if (alternatives != schema.end() && std::any_of(alternatives->begin(), alternatives->end(), [](const Json& branch)
                { return branch.is_object() && branch.value("type", Json()) == "null"; }))
            {
                return;
            }
        }
    }
    if (schema.value("x-declaration-reference", false) && value.is_string())
    {
        const std::string identity = value.get<std::string>();
        const auto [found, inserted] = references.try_emplace(identity, location);
        if (!inserted && found->second.is_null() && !location.is_null())
        {
            found->second = location;
        }
    }
    if (const auto reference = schema.find("$ref"); reference != schema.end())
    {
        const std::string pointer = reference->get<std::string>();
        const Json& referred = document.at(Json::json_pointer(pointer.substr(1)));
        if (normalized != nullptr && pointer == "#/$defs/annotation" && normalized->is_object())
        {
            // Source spelling is preserved; consumer-supplied completion claims
            // never become part of the published source projection.
            const Json& properties = referred.at("properties");
            for (auto member = normalized->begin(); member != normalized->end();)
            {
                if (!properties.contains(member.key()))
                {
                    member = normalized->erase(member);
                }
                else
                {
                    ++member;
                }
            }
        }
        const Json& declarations = document.at("$defs").at("declaration").at("oneOf");
        if (pointer == "#/$defs/declaration")
        {
            const auto selected = std::find_if(declarations.begin(), declarations.end(), [&](const Json& declaration)
            {
                const std::string target = declaration.at("$ref").get<std::string>();
                return value.is_object() && value.contains("kind") &&
                    referenceBranchApplies(value, document.at(Json::json_pointer(target.substr(1))));
            });
            if (selected == declarations.end())
            {
                report.error(location, "description contains an unknown or malformed declaration kind");
            }
            else
            {
                collectReferences(value, *selected, document, references, report, builtins, location, normalized);
            }
            return;
        }
        const bool definesDeclaration = pointer == "#/$defs/field" || pointer == "#/$defs/enumerator" ||
            std::any_of(declarations.begin(), declarations.end(), [&](const Json& declaration)
                { return declaration.at("$ref") == pointer; });
        if (definesDeclaration)
        {
            const bool hasKind = referred.at("properties").contains("kind");
            if (!value.is_object() || !referenceBranchApplies(value, referred) ||
                (hasKind && !value.contains("kind")))
            {
                report.error(location, "description contains an unknown or malformed declaration/member kind");
                return;
            }
        }
        if (pointer == "#/$defs/typeNode")
        {
            const auto kind = value.find("kind");
            const Json& kinds = document.at("$defs").at("typeNode").at("properties").at("kind").at("enum");
            if (!value.is_object() || kind == value.end() || !kind->is_string() ||
                std::find(kinds.begin(), kinds.end(), *kind) == kinds.end())
            {
                report.error(location, "description contains an unknown or malformed type node");
                return;
            }
            for (const TypeChild& child : typeChildren(kind->get_ref<const std::string&>()))
            {
                const auto valueChild = value.find(child.key);
                const bool nullable = std::string_view(child.key) == "class" || std::string_view(child.key) == "underlying" ||
                                      std::string_view(child.key) == "deduced" || std::string_view(child.key) == "qualifier_type";
                if (valueChild != value.end() && !(nullable && valueChild->is_null()) &&
                    !(child.sequence ? valueChild->is_array() : valueChild->is_object()))
                {
                    report.error(location, std::format("description type '{}' has malformed '{}'",
                                                    kind->get<std::string>(), child.key));
                }
            }
            const Json& conditions = document.at("$defs").at("typeNode").at("allOf");
            for (const Json& condition : conditions)
            {
                if (referenceBranchApplies(value, condition.at("if")))
                {
                    const auto required = condition.at("then").find("required");
                    if (required != condition.at("then").end())
                    {
                        for (const Json& name : *required)
                        {
                            if (!value.contains(name.get<std::string>()))
                            {
                                report.error(location, std::format("description type '{}' requires '{}'",
                                                                kind->get<std::string>(), name.get<std::string>()));
                            }
                        }
                    }
                }
            }

            if (*kind == "builtin") {
                const std::string name(stringFact(value, "name"));

                if (!name.empty() && !builtins.contains(name)) {
                    report.error(location, std::format("builtin '{}' is referenced but missing from target.builtins", name));
                }
            }
        }

        if (pointer == "#/$defs/location" && value.is_object()) {
            const std::string file(stringFact(value, "file"));

            if (std::filesystem::u8path(file).has_root_path()) {
                report.error(value, std::format("location file '{}' is a host path", file));
            }
        }

        if (pointer == "#/$defs/templateArgument" || pointer == "#/$defs/templateHead")
        {
            const Json& choices = document.at(Json::json_pointer(pointer.substr(1))).at("oneOf");
            const auto selected = std::find_if(choices.begin(), choices.end(), [&](const Json& choice)
                { return referenceBranchApplies(value, choice); });
            if (!value.is_object() || !value.contains("kind") || !value.at("kind").is_string() || selected == choices.end())
            {
                report.error(location, "description contains an unknown template argument or head form");
                return;
            }
            if (const auto required = selected->find("required"); required != selected->end())
            {
                for (const Json& name : *required)
                {
                    // Presentation/availability metadata can be absent in supported saved descriptions.
                    // Require the structural payload here; consumers require their additional capabilities.
                    if (name == "defaulted" || name == "value_state" || name == "deduced" ||
                        name == "access" || name == "scopes")
                    {
                        continue;
                    }
                    if (!value.contains(name.get_ref<const std::string&>()))
                    {
                        report.error(location, std::format("description template form '{}' requires '{}'",
                                                        value.at("kind").get<std::string>(), name.get<std::string>()));
                    }
                }
            }
        }
        collectReferences(value, document.at(Json::json_pointer(pointer.substr(1))), document,
                          references, report, builtins, location, normalized);
    }
    for (const char* keyword : {"allOf", "anyOf", "oneOf"})
    {
        if (const auto branches = schema.find(keyword); branches != schema.end())
        {
            for (const auto& branch : *branches)
            {
                collectReferences(value, branch, document, references, report, builtins, location, normalized);
            }
        }
    }
    if (const auto condition = schema.find("if"); condition != schema.end())
    {
        const char* selected = referenceBranchApplies(value, *condition) ? "then" : "else";
        if (const auto branch = schema.find(selected); branch != schema.end())
        {
            collectReferences(value, *branch, document, references, report, builtins, location, normalized);
        }
    }
    if (value.is_object())
    {
        const auto properties = schema.find("properties");
        if (properties != schema.end())
        {
            for (const auto& [name, property] : properties->items())
            {
                if (const auto child = value.find(name); child != value.end())
                {
                    collectReferences(*child, property, document, references, report, builtins, location,
                                      normalized == nullptr ? nullptr : &normalized->at(name));
                }
            }
        }
        const auto additional = schema.find("additionalProperties");
        if (additional != schema.end() && additional->is_object())
        {
            for (const auto& [name, child] : value.items())
            {
                if (properties == schema.end() || !properties->contains(name))
                {
                    collectReferences(child, *additional, document, references, report, builtins, location,
                                      normalized == nullptr ? nullptr : &normalized->at(name));
                }
            }
        }
    }
    else if (value.is_array())
    {
        if (const auto items = schema.find("items"); items != schema.end())
        {
            for (size_t position = 0; position < value.size(); ++position)
            {
                collectReferences(value.at(position), *items, document, references, report, builtins, location,
                                  normalized == nullptr ? nullptr : &normalized->at(position));
            }
        }
    }
}

void Description::normalizeSourceAnnotations(Json& description, Report& report)
{
    static const Json schema = Json::parse(DESCRIPTION_SCHEMA);
    std::map<std::string, Json> references;
    Json& declarations = description.at("declarations");
    collectReferences(declarations, schema.at("properties").at("declarations"), schema, references, report,
                      description.at("target").at("builtins"), Json(), &declarations);
}

std::optional<std::string> Description::malformedAnnotationFacts(const Json& facts)
{
    static const Json schema = Json::parse(DESCRIPTION_SCHEMA);
    return malformedShape(facts, schema.at("properties").at("reflection").at("properties").at("annotation_facts"),
                          schema, "description.reflection.annotation_facts");
}

bool Description::validate(const Json& description, Report& report)
{
    if (!description.is_object() || !description.contains("format_version") ||
        !description.at("format_version").is_number_integer() || description.at("format_version") != FORMAT_VERSION) {
        report.error(Json(), std::format("description requires format_version {}", FORMAT_VERSION));
        return false;
    }
    for (const char* key : {"producer", "target", "inputs"})
    {
        if (!description.contains(key) || !description.at(key).is_object())
        {
            report.error(Json(), std::format("description requires object '{}'", key));
        }
    }
    for (const char* key : {"declarations", "diagnostics"})
    {
        if (!description.contains(key) || !description.at(key).is_array())
        {
            report.error(Json(), std::format("description requires array '{}'", key));
        }
    }
    if (report.failed())
    {
        return false;
    }
    for (const char* key : {"headers", "select", "describe"})
    {
        const auto values = description.at("inputs").find(key);
        if (values == description.at("inputs").end() || !values->is_array() ||
            !std::all_of(values->begin(), values->end(), [](const Json& value) { return value.is_string(); }))
        {
            report.error(Json(), std::format("description inputs requires string array '{}'", key));
        }
    }
    for (const Json& diagnostic : description.at("diagnostics"))
    {
        if (!diagnostic.is_object() || !diagnostic.contains("severity") || !diagnostic.at("severity").is_string() ||
            !diagnostic.contains("message") || !diagnostic.at("message").is_string())
        {
            report.error(Json(), "description contains malformed diagnostic");
        }
        else if (diagnostic.at("severity") == "error")
        {
            report.error(diagnostic.value("location", Json()), diagnostic.at("message").get<std::string>());
        }
    }
    static const Json schema = Json::parse(DESCRIPTION_SCHEMA);
    if (const auto error = malformedShape(description, schema, schema, "description"))
    {
        report.error(Json(), *error);
        return false;
    }
    const Json& declarationForms = schema.at("$defs").at("declaration").at("oneOf");
    for (const Json& declaration : description.at("declarations"))
    {
        if (!declaration.is_object() || !declaration.contains("kind") ||
            !std::any_of(declarationForms.begin(), declarationForms.end(), [&](const Json& form)
            {
                const std::string pointer = form.at("$ref").get<std::string>();
                return referenceBranchApplies(declaration, schema.at(Json::json_pointer(pointer.substr(1))));
            }))
        {
            report.error(Json(), "description contains an unknown or malformed declaration kind");
        }
        if (!declaration.is_object())
        {
            continue;
        }
        if (declaration.value("described", Json()) == "full")
        {
            if (const auto fields = declaration.find("fields"); fields != declaration.end() && fields->is_array())
            {
                for (const Json& field : *fields)
                {
                    if (!field.contains("type") || !field.at("type").is_object())
                    {
                        report.error(field.value("location", Json()), "description field requires a type object");
                    }
                }
            }
        }
        const auto destructor = declaration.find("destructor");
        if (destructor != declaration.end() && destructor->is_object())
        {
            const auto candidates = declaration.find("destructors");
            const auto identity = destructor->find("id");
            if (identity == destructor->end() || !identity->is_string() || candidates == declaration.end() ||
                !candidates->is_array() || std::none_of(candidates->begin(), candidates->end(), [&](const Json& candidate)
                    { return candidate.is_object() && candidate.value("id", Json()) == *identity && candidate == *destructor; }))
            {
                report.error(declaration.value("location", Json()),
                             "description selected destructor must match a preserved destructor candidate");
            }
        }
    }
    if (report.failed())
    {
        return false;
    }
    const Description index(description);
    (void)index.validateIdentities(report);
    std::set<std::string> defined;
    index.visitDeclarations([&](const Json& declaration)
    {
        const auto id = declaration.find("id");
        if (id != declaration.end() && id->is_string())
        {
            defined.insert(id->get<std::string>());
        }
        // Reference-only members are compiler identities whose owning record was not requested in full.
        const auto references = declaration.find("referenced_members");
        if (references != declaration.end() && references->is_array())
        {
            for (const Json& reference : *references)
            {
                if (!reference.is_string() || reference.get_ref<const std::string&>().empty())
                {
                    report.error(declaration.value("location", Json()), "reference-only member requires a nonempty id");
                }
                else
                {
                    defined.insert(reference.get<std::string>());
                }
            }
        }
    });
    std::map<std::string, Json> references;
    const Json& builtins = description.at("target").at("builtins");
    collectReferences(description.at("declarations"), schema.at("properties").at("declarations"), schema,
                      references, report, builtins);
    if (const auto reflection = description.find("reflection"); reflection != description.end())
    {
        const auto rejections = reflection->find("rejections");
        if (rejections != reflection->end()) {
            if (!rejections->is_object() || std::any_of(rejections->begin(), rejections->end(), [](const Json& reasons) {
                return !reasons.is_array() || std::any_of(reasons.begin(), reasons.end(), [](const Json& reason) {
                    return !reason.is_string();
                });
            })) {
                report.error(Json(), "completed reflection rejections requires an id-keyed string-array object");
                return false;
            }
        }

        collectReferences(*reflection, schema.at("properties").at("reflection"), schema, references, report, builtins);
        for (const char* key : {"annotations", "selection", "rejections"})
        {
            if (!reflection->contains(key)) {
                continue;
            }

            for (const auto& [identity, value] : reflection->at(key).items())
            {
                references.try_emplace(identity, Json());
            }
        }
        std::set<std::string> vocabularyNames;
        for (const Json& definition : reflection->at("annotation_facts").at("vocabulary"))
        {
            const std::string name = definition.at("name");
            const std::string tag = definition.at("tag");
            if (!vocabularyNames.insert(name).second || definition.at("targets").empty() ||
                definition.at("owner").empty() ||
                (definition.at("marker") == "" && (!tag.empty() || definition.value("composite", false) ||
                    !definition.value("role", std::string()).empty())) ||
                (definition.value("composite", false) && !tag.empty()))
            {
                report.error(Json(), std::format("completed annotation vocabulary has invalid definition '{}'", name));
            }
            if (!tag.empty())
            {
                references.try_emplace(tag, Json());
            }
        }
    }
    for (const auto& [reference, location] : references)
    {
        if (!defined.contains(reference))
        {
            report.error(location, std::format("id '{}' is referenced but not described", reference));
        }
    }
    // Relationship queries below require admitted shapes and unique identities.
    // Preserve located admission errors instead of letting a malformed scalar reach typed JSON access.
    if (report.failed())
    {
        return false;
    }

    index.visitDeclarations([&](const Json& declaration) {
        const std::string_view kind = stringFact(declaration, "kind");

        if (kind == "record" || kind == "enum" || kind == "class_template") {
            checkScopedName(declaration, report);
        }

        if (kind == "record") {
            checkLayout(declaration, report);
        } else if (kind == "field") {
            checkField(declaration, index, builtins, report);
        } else if (kind == "enum") {
            checkEnum(declaration, builtins, report);
        }
    });

    index.visitDeclarations([&](const Json& declaration)
    {
        const auto relationships = declaration.find("template");
        if (relationships == declaration.end() || !relationships->is_object())
        {
            return;
        }
        const char* primaryKey = stringFact(declaration, "kind") == "record" ? "id" : "primary";
        const auto primaryId = relationships->find(primaryKey);
        if (primaryId == relationships->end() || !primaryId->is_string())
        {
            return;
        }
        const Json* primary = index.findDeclaration(primaryId->get<std::string>());
        if (primary == nullptr || stringFact(*primary, "described") != "full")
        {
            return;
        }
        const Json& primaryRelationships = primary->contains("template") && primary->at("template").is_object()
                                              ? primary->at("template") : *primary;
        const auto specializations = primaryRelationships.find("specializations");
        if (specializations == primaryRelationships.end() || !specializations->is_array() ||
            std::find(specializations->begin(), specializations->end(), declaration.at("id")) == specializations->end())
        {
            report.error(declaration.value("location", Json()),
                         std::format("specialization '{}' is missing from primary '{}'",
                                     declaration.at("id").get<std::string>(), primaryId->get<std::string>()));
        }
    });
    if (!description.contains("extensions")) {
        return !report.failed();
    }
    const Json& extensions = description.at("extensions");
    if (!extensions.is_object() || extensions.size() != 2 + (extensions.contains("annotation_definitions") ? 1 : 0) ||
        !extensions.contains("facts") ||
        !extensions.at("facts").is_object() || !extensions.contains("annotations") ||
        !extensions.at("annotations").is_array())
    {
        report.error(Json(), "description extensions require facts object and annotations array");
        return false;
    }
    for (const auto& [name, extension] : extensions.at("facts").items())
    {
        if (name.empty() || !extension.is_object() || extension.size() != 2 ||
            !extension.contains("provenance") || extension.at("provenance") != "clang" ||
            !extension.contains("declarations") || !extension.at("declarations").is_object())
        {
            report.error(Json(), "description fact extension requires a namespace, clang provenance and declarations object");
            continue;
        }
        for (const auto& [id, facts] : extension.at("declarations").items())
        {
            if (!facts.is_object() || index.findDeclaration(id) == nullptr)
            {
                report.error(Json(), std::format("extension '{}' has invalid facts or unknown declaration '{}'", name, id));
            }
        }
    }
    for (const Json& annotation : extensions.at("annotations"))
    {
        // The schema owns annotation shape; admission resolves its declaration reference.
        if (index.findDeclaration(annotation.at("target").get<std::string>()) == nullptr)
        {
            report.error(Json(), std::format(
                "programmatic annotation '{}' from provider '{}' targets unknown declaration '{}'",
                annotation.at("name").get<std::string>(),
                annotation.at("provenance").at("provider").get<std::string>(),
                annotation.at("target").get<std::string>()));
        }
    }
    return !report.failed();
}

const Json* Description::find(const std::string& id) const {
    const auto found = _entries.find(id);

    if (found == _entries.end()) {
        return nullptr;
    }

    return found->second;
}

const Json& Description::description() const noexcept {
    return *_description;
}

std::vector<SelectStep> Description::baseWalk(const Json& record, bool publicOnly) const {
    std::vector<SelectStep> walk{SelectStep{&record, 0}};
    std::set<std::string> virtualBases;
    size_t position = 0;

    while (position < walk.size()) {
        const SelectStep step = walk[position];
        ++position;
        const auto bases = step.entry->find("bases");

        if (bases == step.entry->end() || !bases->is_array()) {
            continue;
        }

        for (const Json& base : *bases) {
            const auto access = base.find("access");
            if (publicOnly && (access == base.end() || *access != "public")) {
                continue;
            }

            const auto type = base.find("type");

            if (type == base.end() || type->is_null()) {
                continue;
            }

            const std::string baseId = recordIdOf(*type);
            const Json* baseEntry = nullptr;

            if (!baseId.empty()) {
                baseEntry = find(baseId);
            }

            if (baseEntry == nullptr) {
                continue;
            }

            const auto isVirtual = base.find("virtual");
            if (isVirtual != base.end() && isVirtual->is_boolean() && isVirtual->get<bool>()) {
                if (virtualBases.contains(baseId)) {
                    continue;
                }

                virtualBases.insert(baseId);
            }

            walk.push_back(SelectStep{baseEntry, step.depth + 1});
        }
    }

    return walk;
}

const char* Description::sugarKeyOf(const std::string& kind) {
    return TypeQueries::sugarKeyOf(kind);
}

const Json* Description::sugarStep(const Json& node) {
    const auto kind = node.find("kind");
    if (kind == node.end() || !kind->is_string()) {
        return nullptr;
    }
    const char* key = sugarKeyOf(kind->get_ref<const std::string&>());
    if (key == nullptr) {
        return nullptr;
    }
    const auto target = node.find(key);
    if (target == node.end() || target->is_null()) {
        return nullptr;
    }
    return &*target;
}

const Json* Description::objectSugarStep(const Json& step) {
    const Json* next = sugarStep(step);
    return next != nullptr && next->is_object() ? next : nullptr;
}

const Json& Description::innermostSugar(const Json& node) {
    const Json* current = &node;
    const Json* next = sugarStep(*current);

    while (next != nullptr) {
        current = next;
        next = sugarStep(*current);
    }

    return *current;
}

const Json& Description::innermostStep(const Json& node) {
    const Json* step = &node;
    const Json* next = objectSugarStep(*step);

    while (next != nullptr) {
        step = next;
        next = objectSugarStep(*step);
    }

    return *step;
}

bool Description::isConstAlongSugar(const Json& node) {
    const auto effective = node.find("effective_const");
    if (effective != node.end() && effective->is_boolean()) {
        return effective->get<bool>();
    }
    for (const Json* current = &node; current != nullptr; current = sugarStep(*current)) {
        const auto qualifier = current->find("const");
        if (qualifier != current->end() && *qualifier == true) {
            return true;
        }
    }
    return false;
}

Json Description::withLocalQualifiers(const Json& target, const Json& source)
{
    Json qualified = target;
    for (const char* key : {"const", "volatile", "restrict"})
    {
        const auto targetValue = target.find(key);
        const auto sourceValue = source.find(key);
        qualified[key] = (targetValue != target.end() && *targetValue == true) ||
                         (sourceValue != source.end() && *sourceValue == true);
    }
    return qualified;
}

std::string Description::namespacePath(const Json& entry) {
    std::string path;
    const Json* scopes = nullptr;
    const auto scopesMember = entry.find("scopes");
    if (scopesMember != entry.end() && !scopesMember->is_null()) {
        scopes = &*scopesMember;
    }

    if (scopes == nullptr || !scopes->is_array()) {
        return path;
    }

    for (const Json& scope : *scopes) {
        std::string kindText;
        const auto kindMember = scope.find("kind");
        if (kindMember != scope.end() && kindMember->is_string()) {
            kindText = kindMember->get<std::string>();
        }
        if (kindText != "namespace" || (scope.contains("inline") && scope.at("inline") == true)) {
            continue;
        }

        std::string name;
        const auto nameMember = scope.find("name");
        if (nameMember != scope.end() && nameMember->is_string()) {
            name = nameMember->get<std::string>();
        }

        if (name.empty()) {
            continue;
        }

        if (!path.empty()) {
            path += "::";
        }

        path += name;
    }

    return path;
}

std::string Description::recordIdOf(const Json& node) {
    const Json& core = innermostSugar(node);
    const auto kind = core.find("kind");
    if (kind == core.end() || *kind != "record") {
        return std::string();
    }
    const auto id = core.find("id");
    if (id == core.end() || !id->is_string()) {
        return std::string();
    }
    return id->get<std::string>();
}

bool Description::isVoid(const Json& node) {
    const Json& core = innermostSugar(node);
    const auto kind = core.find("kind");
    const auto name = core.find("name");
    return kind != core.end() && *kind == "builtin" && name != core.end() && *name == "void";
}

const Json* Description::templatePatternOf(const Json& record) const
{
    const DeclarationView declaration(*this, &record);
    if (const DeclarationView partial = declaration.selectedPartial())
    {
        return &partial.json();
    }
    const DeclarationView primary = declaration.primaryTemplate();
    return primary ? &primary.json() : nullptr;
}

const Json* Description::patternMemberOf(const Json* pattern, const Json& member) const
{
    if (pattern == nullptr)
    {
        return nullptr;
    }
    const auto source = member.find("instantiated_from");
    if (source == member.end() || !source->is_string())
    {
        return nullptr;
    }
    return findDeclaration(source->get_ref<const std::string&>());
}

// Id of the innermost record scope of declaration entry; empty when it has none.
std::string Description::scopeRecordIdOf(const Json& entry)
{
    const Json* scopes = nullptr;
    if (const auto scopesMember = entry.find("scopes"); scopesMember != entry.end() && scopesMember->is_array())
    {
        scopes = &*scopesMember;
    }
    std::string id;

    if (scopes == nullptr)
    {
        return id;
    }

    for (const Json& scope : *scopes)
    {
        if ((scope.contains("kind") && scope.at("kind") == "record"))
        {
            id = std::string();
            if (const auto member = scope.find("id"); member != scope.end() && member->is_string())
            {
                id = member->get_ref<const Json::string_t&>();
            }
        }
    }

    return id;
}
}  // namespace Volary::Core::Bind
