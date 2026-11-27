/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/**
 * @file Annotations.cpp
 * @brief Shared interpretation of source and programmatic generator annotations
 */

#include "Annotations.h"
#include "Report.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <format>
#include <iterator>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>

namespace Volary::Core::Bind
{

namespace {

// Indexed by Annotations::ArgumentKind; description.schema.json publishes the same names.
constexpr std::array<const char*, 6> ARGUMENT_KIND_NAMES = {
    "string", "boolean", "integer", "unsigned_integer", "floating_point", "declaration"};

std::optional<Annotations::ArgumentKind> argumentKindOf(const std::string& name) {
    for (size_t index = 0; index < ARGUMENT_KIND_NAMES.size(); ++index) {
        if (name == ARGUMENT_KIND_NAMES[index]) {
            return static_cast<Annotations::ArgumentKind>(index);
        }
    }

    return std::nullopt;
}

std::string invalidSyntax(std::string_view reason) {
    return std::format("invalid annotation syntax: {}", reason);
}

} // namespace

Annotations::Facts::Facts()
    : _json{{"declarations", Json::object()}, {"additions", Json::array()}, {"markers", Json::array()}}
{
}

Annotations::Facts::Facts(const Json& serialized) : _json(serialized), _completed(true)
{
}

Annotations::Facts::Facts(const Description& description) : Facts()
{
    const Json& document = description.description();
    std::set<std::string> markers;
    if (const auto inputs = document.find("inputs"); inputs != document.end())
    {
        for (const std::string& marker : inputs->value("select", std::vector<std::string>()))
        {
            markers.insert(marker);
        }
    }
    _json["markers"] = markers;
    if (const auto extensions = document.find("extensions"); extensions != document.end())
    {
        _json["additions"] = extensions->value("annotations", Json::array());
        _json["definitions"] = extensions->value("annotation_definitions", Json::array());
    }
    description.visitDeclarations([&](const Json& declaration)
    {
        const std::string identity = declaration.value("id", std::string());
        if (identity.empty())
        {
            return;
        }
        Json metadata = Json::object();
        for (const Json& annotation : declaration.value("annotations", Json::array()))
        {
            if (annotation.contains("name") && annotation.at("name").is_string() && annotation.at("name") != "")
            {
                markers.insert(annotation.at("name").get<std::string>());
            }
        }
        for (const char* key : {"id", "kind", "name", "qualified", "signature_key", "scopes", "doc", "location",
                                "extension", "scoped", "value", "access"})
        {
            if (const auto value = declaration.find(key); value != declaration.end())
            {
                metadata[key] = *value;
            }
        }
        if (const auto annotations = declaration.find("annotations"); annotations != declaration.end())
        {
            metadata["annotations"] = Json::array();
            for (const Json& annotation : *annotations)
            {
                if (annotation.is_object() && annotation.contains("name") && annotation.at("name").is_string() &&
                    isDefinitionVehicle(annotation.at("name").get_ref<const std::string&>()))
                {
                    _definitionOccurrences.push_back(Json{{"args", annotation.value("args", Json::array())},
                        {"location", annotation.value("location", Json())}, {"tag", identity}});
                    continue;
                }

                // Source operands and completed occurrence boundaries have different
                // authorities. Replay always derives the latter from the former.
                Json source = Json::object();
                for (const char* key : {"name", "args", "location", "parameters"})
                {
                    if (const auto value = annotation.find(key); value != annotation.end())
                    {
                        source[key] = *value;
                    }
                }
                metadata["annotations"].push_back(std::move(source));
            }
        }
        const DeclarationView view = description.declaration(identity);
        const DeclarationView owner = view.owner();
        if (owner)
        {
            metadata["owner"] = owner.id();
        }
        if (!metadata.contains("kind") && (owner && owner.kind() == "enum" || !view.kind().empty()))
        {
            metadata["kind"] = owner && owner.kind() == "enum" ? "enumerator" : std::string(view.kind());
        }
        if (view.qualifiedName().empty() && owner && owner.kind() == "enum")
        {
            std::string prefix;
            for (const Json& scope : owner.json().value("scopes", Json::array()))
            {
                const auto name = scope.find("name");
                if (name != scope.end() && name->is_string() && !name->get_ref<const std::string&>().empty())
                {
                    prefix += name->get_ref<const std::string&>() + "::";
                }
            }
            if (owner.json().value("scoped", false))
            {
                prefix += std::string(owner.name()) + "::";
            }
            metadata["qualified"] = prefix + std::string(view.name());
        }
        if (const auto parameters = declaration.find("params"); parameters != declaration.end() && parameters->is_array())
        {
            metadata["params"] = Json::array();
            for (const Json& parameter : *parameters)
            {
                metadata["params"].push_back(Json{{"name", parameter.value("name", Json())}});
            }
        }
        _json["declarations"][identity] = std::move(metadata);
    });
    for (const Json& addition : _json.at("additions"))
    {
        const std::string name = addition.at("name");
        constexpr std::string_view prefix = "Reflection.Marker.";
        if (name.starts_with(prefix))
        {
            markers.insert(name.substr(prefix.size()));
        }
    }

    std::erase_if(markers, [](const std::string& marker)
    {
        return isDefinitionVehicle(marker);
    });
    _json["markers"] = markers;
}

const Json* Annotations::Facts::findDeclaration(std::string_view identity) const
{
    const Json& declarations = _json.at("declarations");
    const auto found = declarations.find(std::string(identity));
    return found == declarations.end() ? nullptr : &*found;
}

void Annotations::Facts::visitDeclarations(const std::function<void(const Json&)>& visitor) const
{
    for (const Json& declaration : _json.at("declarations"))
    {
        visitor(declaration);
    }
}

bool Annotations::Facts::validateCompleted(Report& report) const
{
    if (const auto error = Description::malformedAnnotationFacts(_json))
    {
        report.error(Json(), *error);
        return false;
    }
    for (const Json& declaration : _json.at("declarations"))
    {
        const auto annotations = declaration.find("annotations");
        if (annotations == declaration.end() || annotations->is_null())
        {
            continue;
        }
        for (const Json& annotation : *annotations)
        {
            for (const Json& occurrence : annotation.at("occurrences"))
            {
                size_t previous = 0;
                for (const char* key : {"begin", "arguments", "end"})
                {
                    const auto position = occurrence.find(key);
                    if (position == occurrence.end() || !position->is_number_integer() ||
                        (!position->is_number_unsigned() && position->get<int64_t>() < 0) ||
                        position->get<size_t>() < previous || position->get<size_t>() > annotation.at("args").size())
                    {
                        report.error(annotation.value("location", Json()), "completed annotation occurrence has invalid boundaries");
                        return false;
                    }
                    previous = position->get<size_t>();
                }
            }
        }
    }
    return true;
}

Annotations::Annotations(const Description& description, Report& report)
    : _ownedFacts(std::make_unique<Facts>(description)), _facts(*_ownedFacts), _report(report)
{
    Annotations neutral(_facts, report);
    copyDefinitions(neutral);
}

Annotations::Annotations(const Facts& facts, Report& report)
    : _facts(facts), _report(report)
{
    if (facts._completed && !facts.validateCompleted(report))
    {
        return;
    }
    for (const std::string& marker : facts.json().at("markers"))
    {
        Definition definition;
        definition.name = "Reflection.Marker." + marker;
        definition.marker = marker;
        definition.targets = {"function", "method", "constructor", "destructor", "conversion", "namespace",
                              "record", "class_template", "alias", "alias_template", "field", "variable",
                              "enum", "enumerator", "parameter"};
        if (marker == "entropy::class")
        {
            definition.targets = {"record", "class_template", "alias", "alias_template"};
        }
        else if (marker == "entropy::field")
        {
            definition.targets = {"field"};
        }
        else if (marker == "entropy::function")
        {
            definition.targets = {"function", "method", "constructor", "destructor", "conversion"};
        }
        definition.composite = true;
        definition.interpret = [](const Json&, const Json& arguments, Report&) { return arguments; };
        addDefinition(std::move(definition));
    }
    readDefinitions();
}

void Annotations::copyDefinitions(const Annotations& registered)
{
    _definitions = registered._definitions;
    _tagIdentities = registered._tagIdentities;
    _conventionalDefinitions = registered._conventionalDefinitions;
    _provider = registered._provider;
    _neutral = registered._neutral;
    _completedFacts = registered._completedFacts;
    for (const auto& [name, identity] : _tagIdentities)
    {
        if (!identity.empty() && _facts.findDeclaration(identity) == nullptr)
        {
            _report.error(Json(), std::format("annotation '{}' lost tag '{}' in its parent product", name, identity));
        }
    }
}

Annotations::Facts Annotations::completedFacts() const
{
    return Facts(_completedFacts);
}

Json Annotations::definitionJson(const Definition& definition, const std::string& tag) {
    Json arguments = Json::array();

    for (const ArgumentKind kind : definition.arguments) {
        arguments.push_back(ARGUMENT_KIND_NAMES.at(static_cast<size_t>(kind)));
    }

    return Json{{"name", definition.name}, {"owner", definition.owner}, {"marker", definition.marker},
        {"tag", tag}, {"targets", definition.targets}, {"arguments", arguments},
        {"composite", definition.composite}, {"role", definition.role}};
}

bool Annotations::isDefinitionVehicle(std::string_view name) {
    return name == "entropy::annotation";
}

std::optional<std::string> Annotations::malformedDefinition(const Json& value, bool completed) {
    if (!value.is_object()) {
        return invalidSyntax("definition must be an object");
    }

    for (const auto& member : value.items()) {
        if (member.key() != "name" && member.key() != "owner" && member.key() != "marker" &&
            member.key() != "tag" && member.key() != "targets" && member.key() != "arguments" &&
            member.key() != "composite" && (!completed || member.key() != "role")) {
            return invalidSyntax("unsupported member '" + member.key() + "'");
        }
    }

    for (const char* key : {"name", "owner", "marker"}) {
        if (!value.contains(key) || !value.at(key).is_string()) {
            return invalidSyntax(std::format("member '{}' must be a string", key));
        }
    }

    for (const char* key : {"tag", "role"}) {
        if (value.contains(key) && !value.at(key).is_string()) {
            return invalidSyntax(std::format("member '{}' must be a string", key));
        }
    }

    if (value.contains("composite") && !value.at("composite").is_boolean()) {
        return invalidSyntax("member 'composite' must be a boolean");
    }

    for (const char* key : {"targets", "arguments"}) {
        const auto isString = [](const Json& item) {
            return item.is_string();
        };

        if (!value.contains(key) || !value.at(key).is_array() ||
            !std::all_of(value.at(key).begin(), value.at(key).end(), isString)) {
            return invalidSyntax(std::format("member '{}' must be an array of strings", key));
        }
    }

    const std::string& name = value.at("name").get_ref<const std::string&>();
    const std::string& owner = value.at("owner").get_ref<const std::string&>();

    if (owner.empty() || (!completed && (owner == "C" || owner == "Reflect" ||
        name.starts_with("C.") || name.starts_with("Reflection.")))) {
        return invalidSyntax("project syntax requires a non-reserved owner and meaning");
    }

    if (isDefinitionVehicle(name) || isDefinitionVehicle(value.at("marker").get_ref<const std::string&>())) {
        return invalidSyntax("the definition vehicle is reserved and cannot be a meaning or marker");
    }

    for (const Json& argument : value.at("arguments")) {
        if (!argumentKindOf(argument.get_ref<const std::string&>())) {
            return invalidSyntax("unknown argument kind");
        }
    }

    return std::nullopt;
}

std::optional<std::string> Annotations::malformedSourceDefinition(const Json& arguments) {
    if (!arguments.is_array() || arguments.size() != 1 || !arguments[0].is_object() || !arguments[0].contains("value") ||
        !accepts(arguments[0].at("value"), ArgumentKind::String)) {
        return invalidSyntax("annotation syntax requires one JSON definition string");
    }

    return malformedDefinition(Json::parse(arguments[0].at("value").at("value").get<std::string>(), nullptr, false));
}

bool Annotations::readDefinition(const Json& value, const Json& location, std::string tag, bool completed) {
    if (const auto message = malformedDefinition(value, completed)) {
        _report.error(location, *message);
        return false;
    }

    Definition definition;
    definition.name = value.at("name").get<std::string>();
    definition.owner = value.at("owner").get<std::string>();
    definition.marker = value.at("marker").get<std::string>();
    definition.tag = value.value("tag", std::string());

    if (!tag.empty()) {
        definition.tag = std::move(tag);
    }

    definition.targets = value.at("targets").get<std::vector<std::string>>();
    definition.composite = value.value("composite", false);

    if (completed) {
        definition.role = value.value("role", std::string());
    }

    for (const Json& argument : value.at("arguments")) {
        definition.arguments.push_back(argumentKindOf(argument.get<std::string>()).value());
    }

    if (definition.composite) {
        definition.interpret = [](const Json&, const Json& arguments, Report&) { return arguments; };
    }

    return addDefinition(std::move(definition));
}

void Annotations::readDefinitions()
{
    if (const auto vocabulary = _facts.json().find("vocabulary"); vocabulary != _facts.json().end())
    {
        for (const Json& definition : *vocabulary)
        {
            readDefinition(definition, Json(), {}, true);
        }
        return;
    }
    for (const Json& definition : _facts.json().value("definitions", Json::array()))
    {
        readDefinition(definition, Json());
    }

    for (const Json& occurrence : _facts._definitionOccurrences) {
        const Json& location = occurrence.at("location");

        if (const auto message = malformedSourceDefinition(occurrence.at("args"))) {
            _report.error(location, *message);
            continue;
        }

        const Json& arguments = occurrence.at("args");
        readDefinition(Json::parse(arguments[0].at("value").at("value").get<std::string>()), location,
                       occurrence.at("tag").get<std::string>());
    }

    const std::set<std::string> purposes = {"Retain", "Release", "Adopt"};
    const std::set<std::string> useSites = {"nullable", "lifetime", "lifetime_store", "lifetime_release"};
    _facts.visitDeclarations([&](const Json& declaration)
    {
        const Json* owner = _facts.findDeclaration(declaration.value("owner", std::string()));
        if (owner == nullptr || owner->value("kind", std::string()) != "enum" ||
            owner->value("qualified", std::string()) != "EntropyEngine::Core::ReflectPurpose")
        {
            return;
        }
        const std::string word = declaration.value("name", std::string());
        if (!purposes.contains(word) && !useSites.contains(word))
        {
            return;
        }
        for (const std::string& marker : _facts.json().at("markers"))
        {
            // Project grammar owns the whole marker before conventional typed
            // purposes can supply a fallback for otherwise unclaimed syntax.
            if (std::any_of(_definitions.begin(), _definitions.end(), [&](const Definition& definition)
            {
                return definition.marker == marker && definition.tag.empty() && !definition.composite;
            }))
            {
                continue;
            }
            Definition definition;
            definition.role = (useSites.contains(word) ? "C.UseSite." : "C.Purpose.") + word;
            definition.name = definition.role + ":" + marker;
            definition.owner = "C";
            definition.marker = marker;
            definition.tag = declaration.at("id");
            definition.targets = {"function", "method", "constructor", "destructor", "conversion"};
            if (word == "nullable") {
                definition.arguments = {ArgumentKind::String};
            }

            if (word == "lifetime") {
                definition.arguments = {ArgumentKind::String, ArgumentKind::String};
            }

            if (word == "lifetime_store") {
                definition.arguments = {ArgumentKind::String, ArgumentKind::String, ArgumentKind::String};
            }

            if (word == "lifetime_release") {
                definition.arguments = {ArgumentKind::String};
            }

            const std::string name = definition.name;
            if (addDefinition(std::move(definition)))
            {
                _conventionalDefinitions.insert(name);
            }
        }
    });
}

std::string Annotations::roleOf(std::string_view declaration) const
{
    if (declaration.empty())
    {
        return {};
    }
    for (const Definition& definition : _definitions)
    {
        if (_tagIdentities.at(definition.name) == declaration && !definition.role.empty())
        {
            return definition.role;
        }
    }
    return {};
}

bool Annotations::addDefinition(Definition definition)
{
    const Json* declaration = _facts.findDeclaration(definition.tag);
    const Json location = declaration != nullptr ? declaration->value("location", Json()) : Json();
    if (!_provider.empty() && _provider != "C" && definition.role.starts_with("C."))
    {
        _report.error(location, std::format("annotation '{}' assigns a C role from provider '{}'", definition.name, _provider));
        return false;
    }
    if (definition.name.empty() || definition.targets.empty() ||
        (definition.marker.empty() && (!definition.tag.empty() || definition.composite || !definition.role.empty())) ||
        (definition.composite && (!definition.tag.empty() || !definition.interpret)))
    {
        _report.error(location, "annotation definition requires a name and permitted targets; source tags, roles and composites require a marker");
        return false;
    }
    std::string tagIdentity;
    if (!definition.tag.empty())
    {
        if (const Json* tag = _facts.findDeclaration(definition.tag))
        {
            tagIdentity = tag->at("id").get<std::string>();
        }
        else
        {
            bool ambiguous = false;
            _facts.visitDeclarations([&](const Json& declaration)
            {
                const std::string id = declaration.value("id", std::string());
                if (declarationName(Json{{"id", id}}) == definition.tag)
                {
                    ambiguous = ambiguous || (!tagIdentity.empty() && tagIdentity != id);
                    tagIdentity = id;
                }
            });
            if (ambiguous)
            {
                _report.error(location, std::format("annotation '{}' names ambiguous tag '{}'; register its declaration id",
                                                  definition.name, definition.tag));
                return false;
            }
        }
        if (tagIdentity.empty() && !definition.optionalTag)
        {
            _report.error(location, std::format("annotation '{}' names missing tag '{}'", definition.name, definition.tag));
            return false;
        }
    }
    if (definition.owner.empty())
    {
        definition.owner = _provider;
    }
    else if (!_provider.empty() && definition.owner != _provider)
    {
        _report.error(location, std::format("annotation '{}' is owned by '{}', not provider '{}'",
            definition.name, definition.owner, _provider));
        return false;
    }
    for (Definition& existing : _definitions)
    {
        if (existing.name != definition.name)
        {
            continue;
        }
        if (!definition.owner.empty() && !existing.owner.empty() && existing.owner != definition.owner)
        {
            _report.error(location, std::format("annotation '{}' is owned by '{}', not '{}'",
                definition.name, existing.owner, definition.owner));
            return false;
        }
        if (!existing.owner.empty() && existing.marker == definition.marker &&
            _tagIdentities.at(existing.name) == tagIdentity && existing.targets == definition.targets &&
            existing.arguments == definition.arguments && existing.composite == definition.composite &&
            existing.role == definition.role)
        {
            if (definition.interpret)
            {
                existing.interpret = std::move(definition.interpret);
            }
            return true;
        }
    }
    if (!_provider.empty() && _facts.json().contains("vocabulary") && !definition.marker.empty() &&
        !(definition.optionalTag && !definition.tag.empty() && tagIdentity.empty()))
    {
        _report.error(location, std::format("annotation '{}' has no matching project syntax declaration", definition.name));
        return false;
    }
    // An absent optional declaration cannot match a source operand. Retain its
    // framing so active-provider validation and programmatic additions still
    // use the same definition when that declaration is not part of the input.
    const bool ownsMarker = !definition.marker.empty() && definition.tag.empty() && !definition.composite &&
        _provider.empty() && !_facts.json().contains("vocabulary");
    for (const Definition& existing : _definitions)
    {
        if (existing.name != definition.name && existing.name == "Reflection.Marker." + existing.marker)
        {
            // Neutral capture has no provider grammar or operand ownership.
            continue;
        }
        if (ownsMarker && existing.marker == definition.marker && _conventionalDefinitions.contains(existing.name))
        {
            continue;
        }
        if (existing.name == definition.name ||
            (!definition.marker.empty() && existing.marker == definition.marker && (existing.tag == definition.tag ||
             (!tagIdentity.empty() && _tagIdentities.at(existing.name) == tagIdentity) ||
             (existing.tag.empty() && !existing.composite) || (definition.tag.empty() && !definition.composite))))
        {
            _report.error(location, std::format("annotation '{}' has conflicting registration", definition.name));
            return false;
        }
    }
    if (ownsMarker)
    {
        // Standalone declarations have the same precedence as persisted syntax.
        // Completed products and explicit project definitions are never replaced.
        std::erase_if(_definitions, [&](const Definition& existing)
        {
            if (existing.marker != definition.marker || !_conventionalDefinitions.erase(existing.name))
            {
                return false;
            }
            _tagIdentities.erase(existing.name);
            return true;
        });
    }
    _tagIdentities.emplace(definition.name, std::move(tagIdentity));
    _definitions.push_back(std::move(definition));
    return true;
}

bool Annotations::accepts(const Json& value, ArgumentKind kind)
{
    if (!value.is_object() || !value.contains("kind") || !value.at("kind").is_string())
    {
        return false;
    }
    const std::string& actual = value.at("kind").get_ref<const std::string&>();
    if (kind == ArgumentKind::Declaration)
    {
        return actual == "decl" && value.contains("id") && value.at("id").is_string();
    }
    if (!value.contains("value"))
    {
        return false;
    }
    if (kind == ArgumentKind::Boolean)
    {
        return actual == "bool" && value.at("value").is_boolean();
    }
    if (!value.at("value").is_string())
    {
        return false;
    }
    switch (kind)
    {
        case ArgumentKind::String: return actual == "string";
        case ArgumentKind::Integer:
            return actual == "int" && acceptsNumber(value.at("value").get_ref<const std::string&>(), kind);
        case ArgumentKind::UnsignedInteger:
            return actual == "uint" && acceptsNumber(value.at("value").get_ref<const std::string&>(), kind);
        case ArgumentKind::FloatingPoint:
            return actual == "float" && acceptsNumber(value.at("value").get_ref<const std::string&>(), kind);
        default: return false;
    }
}

bool Annotations::acceptsNumber(std::string_view value, ArgumentKind kind)
{
    size_t position = 0;
    if (!value.empty() && kind != ArgumentKind::UnsignedInteger &&
        (value.front() == '-' || (kind == ArgumentKind::FloatingPoint && value.front() == '+')))
    {
        ++position;
    }
    if (kind == ArgumentKind::FloatingPoint)
    {
        const std::string_view magnitude = value.substr(position);
        if (magnitude == "inf" || magnitude == "Inf" || magnitude == "nan" || magnitude == "NaN")
        {
            return true;
        }
    }
    const auto consumeDigits = [&]()
    {
        const size_t begin = position;
        while (position < value.size() && value[position] >= '0' && value[position] <= '9')
        {
            ++position;
        }
        return position != begin;
    };
    bool hasDigits = consumeDigits();
    if (kind == ArgumentKind::FloatingPoint && position < value.size() && value[position] == '.')
    {
        ++position;
        hasDigits = consumeDigits() || hasDigits;
    }
    if (!hasDigits)
    {
        return false;
    }
    if (kind == ArgumentKind::FloatingPoint && position < value.size() &&
        (value[position] == 'e' || value[position] == 'E'))
    {
        ++position;
        if (position < value.size() && (value[position] == '-' || value[position] == '+'))
        {
            ++position;
        }
        if (!consumeDigits())
        {
            return false;
        }
    }
    return position == value.size();
}

std::vector<Annotations::Invocation> Annotations::invocationsOf(const Json& annotation) const
{
    std::vector<Invocation> invocations;
    const Json raw = annotation.contains("args") && annotation.at("args").is_array()
        ? annotation.at("args") : Json::array();
    const std::string marker = annotation.value("name", std::string());
    if (marker.empty())
    {
        return invocations;
    }
    if (const auto occurrences = annotation.find("occurrences"); occurrences != annotation.end())
    {
        for (const Json& occurrence : *occurrences)
        {
            const auto definition = std::find_if(_definitions.begin(), _definitions.end(), [&](const Definition& value)
            {
                return value.name == occurrence.at("name").get<std::string>();
            });
            if (definition != _definitions.end())
            {
                invocations.push_back({&*definition, occurrence.at("begin"), occurrence.at("arguments"), occurrence.at("end")});
            }
        }
        // A whole-marker interpreter uses the existing marker boundary. It
        // cannot claim, remove or reframe any typed occurrence in that marker.
        for (const Definition& definition : _definitions)
        {
            if (definition.marker == marker && definition.tag.empty() &&
                std::none_of(invocations.begin(), invocations.end(), [&](const Invocation& invocation)
                {
                    return invocation.definition->name == definition.name;
                }))
            {
                invocations.push_back({&definition, 0, 0, raw.size()});
            }
        }
        return invocations;
    }
    const auto appendComposites = [&]()
    {
        for (const Definition& definition : _definitions)
        {
            if (definition.marker == marker && definition.composite)
            {
                invocations.push_back({&definition, 0, 0, raw.size()});
            }
        }
    };
    for (const Definition& definition : _definitions)
    {
        if (definition.marker == marker && definition.tag.empty() && !definition.composite)
        {
            invocations.push_back({&definition, 0, 0, raw.size()});
            appendComposites();
            return invocations;
        }
    }
    for (size_t position = 0; position < raw.size(); ++position)
    {
        const Json value = raw[position].value("value", Json::object());
        const std::string valueKind = value.is_object() ? value.value("kind", std::string()) : std::string();
        if (valueKind == "string")
        {
            continue;
        }
        const std::string identity = value.is_object() ? value.value("id", std::string()) : std::string();
        const auto definition = std::find_if(_definitions.begin(), _definitions.end(), [&](const Definition& candidate)
        {
            return candidate.marker == marker && !candidate.tag.empty() && !identity.empty() &&
                _tagIdentities.at(candidate.name) == identity;
        });
        if (definition == _definitions.end())
        {
            // An unknown occurrence owns no guessed range. Its entire tail is
            // opaque because later apparent tags may be its operands.
            break;
        }
        const size_t arguments = position + 1;
        const size_t end = arguments + std::min(definition->arguments.size(), raw.size() - arguments);
        invocations.push_back({&*definition, position, arguments, end});
        position = end - 1;
    }
    appendComposites();
    return invocations;
}

Json Annotations::completeMarker(const Json& annotation, const Json& declaration) const
{
    Json completed = annotation;
    if (const auto parameters = annotation.find("parameters"); parameters != annotation.end() &&
        (!parameters->is_array() || parameters->size() != declaration.value("params", Json::array()).size()))
    {
        _report.error(annotation.value("location", Json()), "annotation parameter context does not match its callable");
    }
    const Json raw = annotation.contains("args") && annotation.at("args").is_array()
        ? annotation.at("args") : Json::array();
    completed["occurrences"] = Json::array();
    completed["binding"] = Json::array();
    const auto invocations = invocationsOf(annotation);
    std::vector<bool> claimed(raw.size(), false);
    std::vector<bool> foreign(raw.size(), false);
    for (const Invocation& invocation : invocations)
    {
        const Definition& definition = *invocation.definition;
        completed["occurrences"].push_back(Json{{"name", definition.name}, {"begin", invocation.begin},
            {"arguments", invocation.arguments}, {"end", invocation.end}});
        if (definition.composite)
        {
            continue;
        }
        const std::string kind = declaration.value("kind", std::string("enumerator"));
        if (declaration.contains("id") &&
            std::find(definition.targets.begin(), definition.targets.end(), kind) == definition.targets.end())
        {
            _report.error(annotation.value("location", Json()), std::format(
                "annotation '{}' does not permit target kind '{}'", definition.name, kind));
        }
        if (invocation.end - invocation.arguments != definition.arguments.size())
        {
            _report.error(annotation.value("location", Json()), std::format(
                "annotation '{}' expects {} arguments, received {}", definition.name,
                definition.arguments.size(), invocation.end - invocation.arguments));
        }
        for (size_t position = invocation.arguments; position < invocation.end &&
            position - invocation.arguments < definition.arguments.size(); ++position)
        {
            if (!accepts(raw[position].value("value", Json()), definition.arguments[position - invocation.arguments]))
            {
                _report.error(annotation.value("location", Json()), std::format(
                    "annotation '{}' argument {} has an invalid or unavailable constant value",
                    definition.name, position - invocation.arguments + 1));
            }
        }
        if (declaration.contains("id") &&
            (definition.role == "C.UseSite.nullable" || definition.role == "C.UseSite.lifetime")) {
            const std::string word = definition.role.substr(std::string_view("C.UseSite.").size());
            std::set<std::string> names;

            if (kind == "method" || kind == "constructor" || kind == "destructor" || kind == "conversion") {
                names.insert("this");
            }

            if (kind == "function" || kind == "method" || kind == "conversion") {
                names.insert("return");
            }

            Json parameters = declaration.value("params", Json::array());

            if (annotation.contains("parameters") && annotation.at("parameters").is_array()) {
                parameters = annotation.at("parameters");
            }

            for (const Json& parameter : parameters) {
                Json name = parameter;

                if (parameter.is_object()) {
                    name = parameter.value("name", Json());
                }

                if (name.is_string()) {
                    names.insert(name.get<std::string>());
                }
            }

            for (size_t position = invocation.arguments; position < invocation.end; ++position) {
                const Json value = raw[position].value("value", Json::object());

                if (!value.is_object() || value.value("kind", std::string()) != "string" ||
                    !value.contains("value") || !value.at("value").is_string()) {
                    continue;
                }

                const std::string text = value.at("value").get<std::string>();

                if (!names.contains(text)) {
                    _report.error(annotation.value("location", Json()), std::format(
                        "annotation '{}' on '{}' operand {} names '{}', which is not 'this', 'return' or a parameter of '{}'",
                        word, definition.marker, position + 1, text, declaration.value("qualified", std::string())));
                }
            }
        }

        std::fill(claimed.begin() + invocation.begin, claimed.begin() + invocation.end, true);
        if (definition.role.empty())
        {
            std::fill(foreign.begin() + invocation.begin, foreign.begin() + invocation.end, true);
        }
    }
    for (size_t position = 0; position < raw.size(); ++position)
    {
        const Json value = raw[position].value("value", Json::object());
        const std::string valueKind = value.is_object() ? value.value("kind", std::string()) : std::string();
        if (!claimed[position])
        {
            if (valueKind.empty())
            {
                // The neutral value validator reports malformed constants.
                break;
            }
            const std::string identity = value.is_object() ? value.value("id", std::string()) : std::string();
            const auto known = std::find_if(_definitions.begin(), _definitions.end(), [&](const Definition& definition)
            {
                return !identity.empty() && _tagIdentities.at(definition.name) == identity;
            });
            if (known != _definitions.end())
            {
                _report.error(annotation.value("location", Json()), std::format(
                    "annotation '{}' is not permitted under marker '{}'", known->name,
                    annotation.value("name", std::string())));
            }
            else
            {
                std::string operand = raw[position].value("text", std::string());
                if (operand.empty())
                {
                    operand = valueKind == "decl" ? declarationName(value) : value.dump();
                }
                std::string suppressed;
                for (size_t later = position + 1; later < raw.size(); ++later)
                {
                    const Json laterValue = raw[later].value("value", Json::object());
                    const std::string laterIdentity = laterValue.is_object()
                        ? laterValue.value("id", std::string()) : std::string();
                    for (const Definition& definition : _definitions)
                    {
                        if (definition.marker == annotation.value("name", std::string()) &&
                            !laterIdentity.empty() && _tagIdentities.at(definition.name) == laterIdentity)
                        {
                            if (!suppressed.empty())
                            {
                                suppressed += ", ";
                            }
                            suppressed += std::format("'{}' at operand {}", definition.name, later + 1);
                        }
                    }
                }

                std::string suppressedNote;

                if (!suppressed.empty()) {
                    suppressedNote = "; this also prevents interpreting " + suppressed;
                }

                const std::string unclaimedMessage = std::format(
                    "unclaimed operand {} ('{}') under marker '{}' has no declared annotation syntax; "
                    "supply its annotation syntax declaration (owner, meaning and operands) independently of its generator. "
                    "Operands {} through {} are preserved without interpretation because their boundaries are unknown{}",
                    position + 1, operand, annotation.value("name", std::string()), position + 1, raw.size(),
                    suppressedNote);

                if (!suppressed.empty()) {
                    _report.error(annotation.value("location", Json()), unclaimedMessage);
                } else {
                    _report.warning(annotation.value("location", Json()), unclaimedMessage);
                }
            }
            break;
        }
        if (!foreign[position])
        {
            completed["binding"].push_back(raw[position]);
        }
    }
    return completed;
}

void Annotations::apply(const Definition& definition, const Json& declaration, const Json& arguments,
                        const Json& origin, const Json& location)
{
    const std::string kind = declaration.value("kind", std::string("enumerator"));
    if (std::find(definition.targets.begin(), definition.targets.end(), kind) == definition.targets.end())
    {
        _report.error(location, std::format("annotation '{}' does not permit target kind '{}'", definition.name, kind));
        return;
    }
    if (!definition.composite && arguments.size() != definition.arguments.size())
    {
        _report.error(location, std::format("annotation '{}' expects {} arguments, received {}", definition.name,
                                           definition.arguments.size(), arguments.size()));
        return;
    }
    for (size_t position = 0; !definition.composite && position < arguments.size(); ++position)
    {
        if (!accepts(arguments[position], definition.arguments[position]))
        {
            _report.error(location, std::format("annotation '{}' argument {} has an invalid or unavailable constant value",
                                               definition.name, position + 1));
            return;
        }
    }
    Json resolved = arguments;
    for (Json& argument : resolved)
    {
        if (!argument.is_object() || !argument.contains("kind") || !argument.at("kind").is_string())
        {
            _report.error(location, std::format("annotation '{}' has a malformed operand", definition.name));
            return;
        }
        if (argument.at("kind") == "string" &&
            (!argument.contains("value") || !argument.at("value").is_string()))
        {
            _report.error(location, std::format("annotation '{}' has a malformed string operand", definition.name));
            return;
        }
        if (argument.is_object() && argument.value("kind", std::string()) == "decl")
        {
            const Json* referenced = _facts.findDeclaration(argument.value("id", std::string()));
            if (referenced == nullptr)
            {
                _report.error(location, std::format("annotation '{}' has an unresolved declaration operand", definition.name));
                return;
            }
            // Qualified spelling is presentation. Identity resolves the declaration
            // before any interpreter assigns a semantic meaning to the operand.
            argument["qualified"] = declarationName(argument);
        }
    }
    Json value;
    const size_t diagnosticBegin = _report.diagnostics().size();
    try
    {
        value = definition.interpret ? definition.interpret(declaration, resolved, _report) : resolved;
    }
    catch (const std::exception& exception)
    {
        _report.error(location, std::format("annotation '{}' interpretation failed: {}", definition.name, exception.what()));
        return;
    }
    if (std::any_of(_report.diagnostics().begin() + diagnosticBegin, _report.diagnostics().end(),
                    [](const Diagnostic& diagnostic) { return diagnostic.severity == "error"; }))
    {
        return;
    }
    const std::string identity = declaration.value("id", std::string());
    Json& values = _values[identity];
    if (values.is_null())
    {
        values = Json::object();
    }
    auto existing = values.find(definition.name);
    if (existing != values.end())
    {
        // Callable marker operands are written in their own redeclaration contexts.
        // Preserve every occurrence for the consuming generator to compare after
        // resolving parameter references; Reflection cannot interpret that grammar.
        const bool callableMarker = definition.composite &&
            definition.name == "Reflection.Marker." + definition.marker && declaration.contains("params");
        if (existing->at("value") != value && !callableMarker)
        {
            _report.error(location, std::format("annotation '{}' has conflicting values on '{}'", definition.name, identity));
            return;
        }
        existing->at("provenance").push_back(origin);
        return;
    }
    values[definition.name] = Json{{"value", std::move(value)}, {"provenance", Json::array({origin})},
                                  {"marker", definition.marker}, {"tag", definition.tag}};
    if (!definition.tag.empty())
    {
        values[definition.name]["tag_id"] = _tagIdentities.at(definition.name);
    }
    if (!definition.role.empty())
    {
        values[definition.name]["role"] = definition.role;
    }
}

std::string Annotations::declarationName(const Json& operand) const
{
    const Json* declaration = _facts.findDeclaration(operand.value("id", std::string()));
    return declaration == nullptr ? std::string() : declaration->value("qualified", std::string());
}

bool Annotations::resolve(bool requireRegistered)
{
    _values = Json::object();
    if ((!_neutral || _facts._completed) && !_facts.validateCompleted(_report))
    {
        return false;
    }
    _completedFacts = _facts.json();
    if (!_facts.json().contains("vocabulary"))
    {
        _completedFacts.erase("definitions");
        _completedFacts["vocabulary"] = Json::array();
        for (const Definition& definition : _definitions)
        {
            if (!definition.owner.empty())
            {
                _completedFacts["vocabulary"].push_back(definitionJson(definition, _tagIdentities.at(definition.name)));
            }
        }
        for (const Json& addition : _completedFacts.at("additions"))
        {
            std::string name = addition.at("name");
            if (name.starts_with("C.Binding."))
            {
                name.replace(0, std::string_view("C.Binding.").size(), "Reflection.Marker.");
            }
            if (!name.starts_with("Reflection.Marker.") ||
                (addition.contains("owner") && addition.at("owner") != "Reflect"))
            {
                continue;
            }
            const std::string target = addition.at("target");
            if (!_completedFacts.at("declarations").contains(target))
            {
                continue;
            }
            Json arguments = Json::array();
            for (const Json& value : addition.at("args"))
            {
                arguments.push_back(Json{{"value", value}});
            }
            Json& declaration = _completedFacts["declarations"][target];
            if (!declaration.contains("annotations") || !declaration.at("annotations").is_array())
            {
                declaration["annotations"] = Json::array();
            }
            declaration["annotations"].push_back(Json{
                {"name", name.substr(std::string_view("Reflection.Marker.").size())},
                {"args", std::move(arguments)}, {"location", declaration.value("location", Json())},
                {"provenance", addition.at("provenance")}});
        }
        for (Json& declaration : _completedFacts.at("declarations"))
        {
            if (!declaration.contains("annotations"))
            {
                continue;
            }
            for (Json& annotation : declaration.at("annotations"))
            {
                if (annotation.is_object() && annotation.contains("name") && annotation.at("name").is_string())
                {
                    annotation = completeMarker(annotation, declaration);
                }
            }
        }
    }
    for (const Json& declaration : _completedFacts.at("declarations"))
    {
        for (const Json& annotation : declaration.value("annotations", Json::array()))
        {
            if (!annotation.is_object() || !annotation.contains("name") || !annotation.at("name").is_string())
            {
                continue;
            }
            const Json location = annotation.value("location", Json());
            const Json origin = annotation.value("provenance", Json{{"kind", "source"}, {"location", location}});
            const Json raw = annotation.contains("args") && annotation.at("args").is_array()
        ? annotation.at("args") : Json::array();
            for (const Invocation& invocation : invocationsOf(annotation))
            {
                const Definition& definition = *invocation.definition;
                const bool neutral = definition.name == "Reflection.Marker." + definition.marker;
                if (!neutral && !_provider.empty() && definition.owner != _provider)
                {
                    continue;
                }
                const Json operands = definition.composite && !neutral ? annotation.at("binding") : raw;
                Json arguments = Json::array();
                const size_t begin = definition.composite ? 0 : invocation.arguments;
                const size_t end = definition.composite ? operands.size() : invocation.end;
                for (size_t position = begin; position < end; ++position)
                {
                    arguments.push_back(operands[position].value("value", Json()));
                }
                apply(definition, declaration, arguments, origin, location);
                if (neutral && _values.contains(declaration.at("id").get<std::string>()) &&
                    _values.at(declaration.at("id").get<std::string>()).contains(definition.name))
                {
                    Json& envelope = _values[declaration.at("id").get<std::string>()][definition.name];
                    envelope["binding"] = Json::array();
                    for (const Json& operand : annotation.at("binding"))
                    {
                        envelope["binding"].push_back(operand.at("value"));
                    }
                }
            }
        }
    }
    for (const Json& added : _facts.json().at("additions"))
    {
        const Json* declaration = _facts.findDeclaration(added.at("target").get<std::string>());
        if (declaration == nullptr)
        {
            _report.error(Json(), std::format("programmatic annotation targets missing declaration '{}'", added.at("target").get<std::string>()));
            continue;
        }
        std::string name = added.at("name").get<std::string>();
        if (name.starts_with("C.Binding."))
        {
            name.replace(0, std::string_view("C.Binding.").size(), "Reflection.Marker.");
        }
        const std::string owner = added.value("owner", std::string());
        const auto definition = std::find_if(_definitions.begin(), _definitions.end(), [&](const Definition& candidate)
        {
            return name == candidate.name;
        });
        const bool neutral = name.starts_with("Reflection.Marker.");
        const std::string declaredOwner = neutral ? "Reflect" :
            definition == _definitions.end() ? std::string() : definition->owner;
        if (!owner.empty() && !declaredOwner.empty() && owner != declaredOwner)
        {
            _report.error(Json(), std::format("programmatic annotation '{}' is not owned by '{}'", name, owner));
            continue;
        }
        if (definition == _definitions.end())
        {
            if (requireRegistered || (!owner.empty() && owner == _provider))
            {
                _report.error(declaration->value("location", Json()),
                    std::format("programmatic annotation '{}' has no registered definition", name));
            }
            else if (_neutral)
            {
                _report.warning(declaration->value("location", Json()), std::format(
                    "programmatic annotation '{}' has no registered definition; preserved without interpretation", name));
            }
            continue;
        }
        if (!_provider.empty() && !neutral && declaredOwner != _provider)
        {
            continue;
        }
        if (!neutral)
        {
            apply(*definition, *declaration, added.at("args"), added.at("provenance"), declaration->value("location", Json()));
        }
    }
    return !_report.failed();
}

const Json* Annotations::entry(std::string_view declaration, std::string_view name) const
{
    const auto owner = _values.find(std::string(declaration));
    if (owner == _values.end())
    {
        return nullptr;
    }
    const auto value = owner->find(std::string(name));
    return value == owner->end() ? nullptr : &*value;
}

const Json* Annotations::find(std::string_view declaration, std::string_view name) const
{
    const Json* value = entry(declaration, name);
    return value == nullptr ? nullptr : &value->at("value");
}

const Json* Annotations::provenance(std::string_view declaration, std::string_view name) const
{
    const Json* value = entry(declaration, name);
    return value == nullptr ? nullptr : &value->at("provenance");
}

bool Annotations::add(Json& description, std::string declaration, std::string name, Json arguments,
                      std::string provider, Report& report, std::string owner)
{
    if (!Description::validate(description, report))
    {
        return false;
    }
    const Description index(description);
    if (name.empty() || provider.empty() || !arguments.is_array() || index.findDeclaration(declaration) == nullptr)
    {
        report.error(Json(), "programmatic annotation requires a known target, name, provider and typed argument array");
        return false;
    }
    if (!description.contains("extensions"))
    {
        description["extensions"] = Json{{"facts", Json::object()}, {"annotations", Json::array()}};
    }
    Json invocation{{"target", std::move(declaration)}, {"name", std::move(name)},
        {"args", std::move(arguments)}, {"provenance", Json{{"kind", "programmatic"}, {"provider", std::move(provider)}}}};
    if (!owner.empty())
    {
        invocation["owner"] = std::move(owner);
    }
    description["extensions"]["annotations"].push_back(std::move(invocation));
    return true;
}

bool Annotations::addDefinition(Json& description, Definition definition, std::string owner, Report& report)
{
    if (!Description::validate(description, report))
    {
        return false;
    }
    definition.owner = std::move(owner);
    definition.interpret = {};
    definition.optionalTag = false;
    if (!definition.role.empty() || definition.owner.empty() || definition.owner == "C" || definition.owner == "Reflect" ||
        definition.name.starts_with("C.") || definition.name.starts_with("Reflection."))
    {
        report.error(Json(), "project annotation syntax cannot assign reserved meanings or roles");
        return false;
    }
    Json syntax = definitionJson(definition, definition.tag);
    syntax.erase("role");
    Json candidate = description;
    if (!candidate.contains("extensions"))
    {
        candidate["extensions"] = Json{{"facts", Json::object()}, {"annotations", Json::array()}};
    }
    Json& definitions = candidate["extensions"]["annotation_definitions"];
    if (definitions.is_null())
    {
        definitions = Json::array();
    }
    const bool appended = std::find(definitions.begin(), definitions.end(), syntax) == definitions.end();
    if (appended)
    {
        definitions.push_back(syntax);
    }
    if (!Description::validate(candidate, report))
    {
        return false;
    }
    const Description index(candidate);
    Annotations annotations(index, report);
    if (report.failed())
    {
        return false;
    }
    syntax["tag"] = annotations._tagIdentities.at(definition.name);
    if (appended)
    {
        definitions.erase(std::prev(definitions.end()));
        if (std::find(definitions.begin(), definitions.end(), syntax) == definitions.end())
        {
            definitions.push_back(std::move(syntax));
        }
    }
    description = std::move(candidate);
    return true;
}

Json Annotations::bindingMarker(const Json& annotation) const
{
    // Only the owned completed envelope can supply the operand partition.
    // A source occurrence may contain arbitrary replay keys, including "binding".
    Json filtered = Json::object();
    for (const char* key : {"name", "args", "location", "parameters"})
    {
        if (const auto value = annotation.find(key); value != annotation.end())
        {
            filtered[key] = *value;
        }
    }
    const auto declarations = _completedFacts.find("declarations");
    if (declarations == _completedFacts.end())
    {
        _report.error(annotation.value("location", Json()), "marker is absent from completed annotation facts");
        filtered["args"] = Json::array();
        return filtered;
    }
    for (const Json& declaration : *declarations)
    {
        for (const Json& completed : declaration.value("annotations", Json::array()))
        {
            if (completed.is_object() && completed.value("name", std::string()) == annotation.value("name", std::string()) &&
                completed.value("args", Json::array()) == annotation.value("args", Json::array()) &&
                completed.value("location", Json()) == annotation.value("location", Json()) &&
                completed.value("parameters", Json()) == annotation.value("parameters", Json()))
            {
                filtered["args"] = completed.at("binding");
                return filtered;
            }
        }
    }
    _report.error(annotation.value("location", Json()), "marker is absent from completed annotation facts");
    filtered["args"] = Json::array();
    return filtered;
}

}  // namespace Volary::Core::Bind
