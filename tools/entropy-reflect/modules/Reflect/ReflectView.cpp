/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

/**
 * @file ReflectView.cpp
 * @brief Reflection field metadata and compatibility baseline construction
 */

#include "ReflectView.h"
#include "TypeQueries.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "CodeText.h"
#include "CppTypeSpeller.h"
#include "Description.h"
#include "IGeneratorModule.h"
#include "Report.h"

namespace Volary::Core::Bind
{

// name with its first ASCII letter lowercased.
std::string ReflectView::lowerFirstLetter(std::string name) {
    for (char& character : name) {
        if (character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
            break;
        }

        if (character >= 'a' && character <= 'z') {
            break;
        }
    }

    return name;
}

// text as a quoted C++ string literal; bytes outside printable ASCII become octal escapes.
std::string ReflectView::stringLiteralOf(std::string_view text) {
    std::string literal(1, '"');

    for (const char character : text) {
        const unsigned char byte = static_cast<unsigned char>(character);

        if (character == '"' || character == '\\') {
            literal.push_back('\\');
            literal.push_back(character);
        } else if (byte < 0x20 || byte > 0x7E) {
            literal += std::format("\\{:03o}", static_cast<unsigned>(byte));
        } else {
            literal.push_back(character);
        }
    }

    literal.push_back('"');
    return literal;
}

// What marker argument argument stands for: a declaration's qualified name, a string, a number's text, true or
// false; its written text for any other value.
std::string ReflectView::argumentStringOf(const Json& argument) {
    std::string text;
    if (const auto textMember = argument.find("text"); textMember != argument.end() && textMember->is_string()) {
        text = textMember->get_ref<const Json::string_t&>();
    }
    const Json* value = nullptr;
    if (const auto valueMember = argument.find("value"); valueMember != argument.end() && !valueMember->is_null()) {
        value = &*valueMember;
    }

    if (value == nullptr) {
        return text;
    }
    std::string kind;
    if (const auto kindMember = value->find("kind"); kindMember != value->end() && kindMember->is_string()) {
        kind = kindMember->get_ref<const Json::string_t&>();
    }

    if (kind == "decl") {
        const auto valueText = value->find("qualified");
        return valueText != value->end() && valueText->is_string() ? valueText->get_ref<const Json::string_t&>()
                                                                   : std::string();
    }

    if (kind == "string" || kind == "int" || kind == "uint" || kind == "float") {
        const auto valueText = value->find("value");
        return valueText != value->end() && valueText->is_string() ? valueText->get_ref<const Json::string_t&>()
                                                                   : std::string();
    }

    if (kind == "bool") {
        if ((value->contains("value") && value->at("value") == true)) {
            return "true";
        }

        return "false";
    }

    return text;
}

Json ReflectView::annotationObjects(const Json& declaration) const
{
    Json objects = Json::array();
    Json annotations = declaration.value("annotations", Json::array());
    if (!annotations.is_array())
    {
        annotations = Json::array();
    }
    const Json absent = Json::object();
    const auto found = _index.reflection()->find("annotations");
    const Json& effective = found == _index.reflection()->end() ? absent : *found;
    const auto owner = effective.find(declaration.value("id", std::string()));
    if (owner != effective.end())
    {
        for (const auto& [name, meaning] : owner->items())
        {
            if (!name.starts_with("Reflection.Marker."))
            {
                continue;
            }
            const std::string marker = meaning.at("marker").get<std::string>();
            Json arguments = Json::array();
            for (const Json& value : meaning.at("value"))
            {
                const Json argument{{"value", value}};
                arguments.push_back(Json{{"value", value}, {"text", argumentStringOf(argument)}});
            }
            bool present = false;
            for (Json& annotation : annotations)
            {
                if (annotation.value("name", std::string()) == marker)
                {
                    annotation["args"] = arguments;
                    present = true;
                }
            }
            if (!present)
            {
                annotations.push_back(Json{{"name", marker}, {"args", std::move(arguments)}});
            }
        }
    }

    for (const Json& annotation : annotations) {
        Json arguments = Json::array();
        const Json* written = nullptr;
        if (const auto writtenMember = annotation.find("args");
            writtenMember != annotation.end() && writtenMember->is_array()) {
            written = &*writtenMember;
        }

        if (written != nullptr) {
            for (const Json& argument : *written) {
                const std::string text = argumentStringOf(argument);
                Json object = Json::object();
                object["text"] = std::string();
                if (const auto member = argument.find("text"); member != argument.end() && member->is_string()) {
                    object["text"] = member->get_ref<const Json::string_t&>();
                }
                object["value"] = Json();
                if (const auto copiedValue = argument.find("value"); copiedValue != argument.end()) {
                    object["value"] = *copiedValue;
                }

                std::string valueKind;

                if (const auto valueMember = object.at("value").find("kind");
                    object.at("value").is_object() && valueMember != object.at("value").end() &&
                    valueMember->is_string()) {
                    valueKind = valueMember->get_ref<const Json::string_t&>();
                }

                std::string kind = "Other";

                if (valueKind == "null") {
                    kind = "Null";
                } else if (valueKind == "bool") {
                    kind = "Boolean";
                } else if (valueKind == "int") {
                    kind = "Integer";
                } else if (valueKind == "uint") {
                    kind = "Unsigned";
                } else if (valueKind == "float") {
                    kind = "Float";
                } else if (valueKind == "string") {
                    kind = "String";
                } else if (valueKind == "decl") {
                    kind = "Declaration";
                }

                std::string argumentText = text;

                if (kind == "Null") {
                    argumentText.clear();
                }

                object["kind"] = kind;
                object["string"] = argumentText;
                object["literal"] = stringLiteralOf(argumentText);
                object["length"] = argumentText.size();
                arguments.push_back(std::move(object));
            }
        }

        Json object = Json::object();
        object["name"] = std::string();
        if (const auto member = annotation.find("name"); member != annotation.end() && member->is_string()) {
            object["name"] = member->get_ref<const Json::string_t&>();
        }
        object["args"] = std::move(arguments);
        objects.push_back(std::move(object));
    }

    return objects;
}

std::vector<const Json*> ReflectView::reflectedFieldsOf(const TableRecord& record) const
{
    std::vector<const Json*> fields;
    for (const Json& identity : record.facts->at("fields"))
    {
        const auto direct = std::find_if(record.entry.at("fields").begin(), record.entry.at("fields").end(),
            [&](const Json& field) { return field.at("id") == identity; });
        if (direct != record.entry.at("fields").end())
        {
            fields.push_back(&*direct);
        }
        else if (const Json* field = _index.findDeclaration(identity.get<std::string>()))
        {
            fields.push_back(field);
        }
    }
    return fields;
}

// type spelled as written; exactly, through index, when it is nameable, which spells a name nested in a
// specialization from the specialization's arguments.
std::optional<std::string> ReflectView::writtenTypeOf(const Json& type) {
    if (CppTypeSpeller(_index).isNameable(type)) {
        const std::optional<std::string> exact = CppTypeSpeller(_index).spellExact(type);

        if (exact) {
            return exact;
        }
    }

    return CppTypeSpeller(_index).spell(type);
}

std::string ReflectView::reportedTypeOf(const Json& type)
{
    // Reports retain compiler facts even when a type cannot be named in an
    // emitted C++ accessor. Only the requested table projection requires that.
    return CppTypeSpeller(_index).spell(type).value_or(type.value("spelling", type.value("canonical", std::string())));
}

// The type of field of record spelled as written; nullopt, with an error, when it cannot be spelled.
std::optional<std::string> ReflectView::fieldTypeOf(const Json& record, const Json& field) {
    const Json noLocation;
    std::string fieldName;
    if (const auto fieldNameMember = field.find("name");
        fieldNameMember != field.end() && fieldNameMember->is_string()) {
        fieldName = fieldNameMember->get_ref<const Json::string_t&>();
    }

    const std::string name = record.value("qualified", std::string()) + "::" + fieldName;

    if (field.value("access", std::string()) != "public" ||
        (field.contains("static") && field.at("static") == true))
    {
        _report.error(field.value("location", Json()), "reflection table field '" + name + "' must be public and nonstatic");
        return std::nullopt;
    }
    if (TypeQueries::isReference(field.at("type")))
    {
        _report.error(field.value("location", Json()), "reflection table field '" + name + "' cannot be a reference");
        return std::nullopt;
    }

    if (fieldName.empty()) {
        _report.error(field.value("location", Json()),
                      std::format("reflection table field '{}::(unnamed)' must be named",
                                  record.value("qualified", std::string())));
        return std::nullopt;
    }

    const Json& semantic = Description::innermostSugar(field.at("type"));
    const std::string semanticKind = semantic.value("kind", std::string());

    if (semanticKind == "array") {
        const auto extentMember = semantic.find("extent");

        if (extentMember == semantic.end() || extentMember->is_null()) {
            _report.error(field.value("location", Json()),
                          std::format("reflection table field '{}' is a flexible array member", name));
            return std::nullopt;
        }
    }

    if (semanticKind == "record") {
        const Json* typeEntry = _index.find(semantic.value("id", std::string()));
        std::string typeName;

        if (typeEntry != nullptr) {
            if (const auto typeNameMember = typeEntry->find("name");
                typeNameMember != typeEntry->end() && typeNameMember->is_string()) {
                typeName = typeNameMember->get_ref<const Json::string_t&>();
            }
        }

        if (typeEntry != nullptr && !CodeText::isCIdentifier(typeName)) {
            _report.error(field.value("location", Json()),
                          std::format("reflection table field '{}' has an anonymous type", name));
            return std::nullopt;
        }
    }
    const Json* type = nullptr;
    if (const auto typeMember = field.find("type"); typeMember != field.end() && !typeMember->is_null()) {
        type = &*typeMember;
    }
    std::optional<std::string> spelled;

    if (type != nullptr) {
        spelled = writtenTypeOf(*type);
    }

    if (!spelled) {
        std::string recordName;
        if (const auto recordNameMember = record.find("name");
            recordNameMember != record.end() && recordNameMember->is_string()) {
            recordName = recordNameMember->get_ref<const Json::string_t&>();
        }
        _report.error((field.contains("location") ? field.at("location") : noLocation),
                      std::format("annotated field '{}::{}' has a type the reflection table cannot spell", recordName,
                                  fieldName));
    }

    return spelled;
}

// "builtin", "enum" or "record" for type past its sugar; "other" for any other kind.
std::string ReflectView::fieldKindOf(const Json& type) {
    std::string kind;
    if (const auto kindMember = (Description::innermostSugar(type)).find("kind");
        kindMember != (Description::innermostSugar(type)).end() && kindMember->is_string()) {
        kind = kindMember->get_ref<const Json::string_t&>();
    }

    if (kind == "builtin" || kind == "enum" || kind == "record") {
        return kind;
    }

    return "other";
}

// The evaluated integer of enumerator as text, or its source text when it has none.
std::string ReflectView::enumeratorValueOf(const Json& enumerator) {
    const Json* constant = nullptr;
    if (const auto constantMember = enumerator.find("value");
        constantMember != enumerator.end() && !constantMember->is_null()) {
        constant = &*constantMember;
    }

    if (constant == nullptr) {
        return std::string();
    }
    const Json* value = nullptr;
    if (const auto valueMember = constant->find("value"); valueMember != constant->end() && !valueMember->is_null()) {
        value = &*valueMember;
    }

    if (value != nullptr) {
        std::string kind;
        if (const auto kindMember = value->find("kind"); kindMember != value->end() && kindMember->is_string()) {
            kind = kindMember->get_ref<const Json::string_t&>();
        }

        if (kind == "int" || kind == "uint") {
            const auto valueText = value->find("value");
            return valueText != value->end() && valueText->is_string() ? valueText->get_ref<const Json::string_t&>()
                                                                       : std::string();
        }
    }

    const auto valueText = constant->find("text");
    return valueText != constant->end() && valueText->is_string() ? valueText->get_ref<const Json::string_t&>()
                                                                  : std::string();
}

// The view object of the enum type names past its sugar (qualified, underlying spelling, enumerators); null when
// it names no enum.
Json ReflectView::enumObjectOf(const Json& type) {
    const Json& core = Description::innermostSugar(type);

    if ((!core.contains("kind") || core.at("kind") != "enum")) {
        return Json();
    }

    std::string underlying;
    Json enumerators = Json::array();
    std::string coreId;
    if (const auto coreIdMember = core.find("id"); coreIdMember != core.end() && coreIdMember->is_string()) {
        coreId = coreIdMember->get_ref<const Json::string_t&>();
    }
    const Json* entry = _index.find(coreId);

    if (entry != nullptr) {
        const Json* underlyingType = nullptr;
        if (const auto underlyingTypeMember = entry->find("underlying");
            underlyingTypeMember != entry->end() && !underlyingTypeMember->is_null()) {
            underlyingType = &*underlyingTypeMember;
        }
        const Json* declared = nullptr;
        if (const auto declaredMember = entry->find("enumerators");
            declaredMember != entry->end() && declaredMember->is_array()) {
            declared = &*declaredMember;
        }

        if (underlyingType != nullptr) {
            underlying = CppTypeSpeller(_index).spellExact(*underlyingType).value_or(std::string());
        }

        if (declared != nullptr) {
            for (const Json& enumerator : *declared) {
                Json object = Json::object();
                object["name"] = std::string();
                if (const auto member = enumerator.find("name"); member != enumerator.end() && member->is_string()) {
                    object["name"] = member->get_ref<const Json::string_t&>();
                }
                object["id"] = std::string();
                if (const auto member = enumerator.find("id"); member != enumerator.end() && member->is_string()) {
                    object["id"] = member->get_ref<const Json::string_t&>();
                }
                object["value"] = enumeratorValueOf(enumerator);
                enumerators.push_back(std::move(object));
            }
        }
    }

    Json object = Json::object();
    object["qualified"] = std::string();
    if (const auto member = core.find("qualified"); member != core.end() && member->is_string()) {
        object["qualified"] = member->get_ref<const Json::string_t&>();
    }
    object["underlying"] = underlying;
    object["enumerators"] = std::move(enumerators);
    return object;
}

// Adds the enums type names through sugar, pointers, references, arrays, function signatures and record
// template arguments to enums, each once.
void ReflectView::collectEnums(const Json& type, std::vector<const Json*>& enums, std::set<std::string>& seen)
{
    Description::visitTypes(type, [&](const Description::TypeEdge& edge)
    {
        if (edge.role == Description::TypeRole::Written || edge.role == Description::TypeRole::TemplateArgument)
        {
            return false;
        }

        const Json& node = *edge.node;
        if (const Json* semantic = Description::sugarStep(node))
        {
            collectEnums(*semantic, enums, seen);
            return false;
        }

        const auto kind = node.find("kind");
        if (kind != node.end() && *kind == "enum")
        {
            const auto id = node.find("id");
            if (id != node.end() && id->is_string())
            {
                const std::string& identity = id->get_ref<const std::string&>();
                if (const Json* entry = _index.find(identity); entry != nullptr && seen.insert(identity).second)
                {
                    enums.push_back(entry);
                }
            }
            return false;
        }
        return true;
    });
}

std::string ReflectView::declarationPathOf(const Json& entry) {
    std::string path = std::format("{}:", entry.at("kind").get<std::string>());

    if (const auto scopes = entry.find("scopes"); scopes != entry.end() && scopes->is_array()) {
        for (const Json& scope : *scopes) {
            if (const auto name = scope.find("name"); name != scope.end() && name->is_string() && !name->get_ref<const Json::string_t&>().empty()) {
                path += name->get_ref<const Json::string_t&>() + "::";
            }
        }
    }

    if (const auto name = entry.find("name"); name != entry.end() && name->is_string()) {
        path += name->get_ref<const Json::string_t&>();
    }

    return path;
}

// Project alias targets retain their type identity without exposing a standard alias's platform-specific builtin.
std::string ReflectView::compatibilityTypeOf(const Json& type) {
    std::string typeCanonical;
    if (const auto typeCanonicalMember = type.find("canonical");
        typeCanonicalMember != type.end() && typeCanonicalMember->is_string()) {
        typeCanonical = typeCanonicalMember->get_ref<const Json::string_t&>();
    }
    if (const auto spelled = CppTypeSpeller().spell(type, true, _compatAliases))
    {
        return *spelled;
    }
    // Public alias spelling remains the compatibility presentation when it is supported.
    // Opaque compiler types still have structural identities; do not fall back to their
    // platform-dependent presentation unless replaying a description that predates this fact.
    if (const auto identity = type.find("canonical_identity"); identity != type.end() && identity->is_string())
    {
        return identity->get<std::string>();
    }
    return typeCanonical;
}

// Resolved parameter types retain alias targets that the written overload key can hide.
Json ReflectView::canonicalParametersOf(const Json& function) {
    Json types = Json::array();
    const Json* parameters = nullptr;
    if (const auto parametersMember = function.find("params");
        parametersMember != function.end() && parametersMember->is_array()) {
        parameters = &*parametersMember;
    }

    if (parameters != nullptr) {
        for (const Json& parameter : *parameters) {
            const Json* type = nullptr;
            if (const auto typeMember = parameter.find("type");
                typeMember != parameter.end() && !typeMember->is_null()) {
                type = &*typeMember;
            }

            if (type != nullptr) {
                types.push_back(compatibilityTypeOf(*type));
            }
        }
    }

    return types;
}

ReflectView::ReflectView(const Description& index, std::string name, std::string prefix,
                         const std::vector<std::string>& compatAliases, Report& report)
    : _index(index),
      _headers(index.description().at("inputs").value("headers", std::vector<std::string>())),
      _name(std::move(name)),
      _prefix(std::move(prefix)),
      _compatAliases(compatAliases),
      _report(report)
{
    std::map<std::string, CppTypeSpeller::WrittenType> written;
    for (const Json& facts : _index.reflection()->at("records"))
    {
        if (facts.at("aliases").size() == 1)
        {
            const Json* alias = _index.find(facts.at("aliases").front().get<std::string>());
            const Json& target = alias->at("target");
            written.emplace(facts.at("id").get<std::string>(), CppTypeSpeller::WrittenType{
                alias->at("qualified").get<std::string>(), &Description::innermostSugar(target), alias});
        }
    }
    std::map<std::string, size_t> symbols;
    std::set<std::string> tableOwners;
    for (const Json& facts : _index.reflection()->at("records"))
    {
        const Json& entry = *_index.find(facts.at("id").get<std::string>());
        if (!facts.at("marked").get<bool>())
        {
            continue;
        }
        TableRecord record{entry, &facts, _prefix};
        for (const SelectStep& base : _index.baseWalk(entry, true))
        {
            tableOwners.insert(base.entry->at("id").get<std::string>());
        }
        for (const Json& scope : record.entry.at("scopes"))
        {
            if (scope.value("kind", std::string()) == "record")
            {
                const Json* enclosing = _index.reflectionRecord(scope.value("id", std::string()));
                record.symbol += enclosing != nullptr && !enclosing->at("aliases").empty()
                    ? CppTypeSpeller::lastComponent(enclosing->at("public_name").get<std::string>())
                    : scope.value("name", std::string());
            }
        }
        const std::string publicName = facts.at("public_name").get<std::string>();
        record.symbol += publicName.empty() ? record.entry.value("name", std::string())
                                           : CppTypeSpeller::lastComponent(publicName);
        ++symbols[record.symbol];
        if (const auto occurrence = written.find(facts.at("id").get<std::string>()); occurrence != written.end())
        {
            const Json* pattern = _index.templatePatternOf(record.entry);
            for (Json& member : record.entry.at("fields"))
            {
                member = CppTypeSpeller(_index).resugaredMember(member,
                    _index.patternMemberOf(pattern, member), occurrence->second, written);
            }
        }
        _records.push_back(std::move(record));
    }
    for (const Json& id : _index.reflection()->at("functions"))
    {
        const Json& function = *_index.findDeclaration(id.get<std::string>());
        const std::string owner = Description::scopeRecordIdOf(function);
        if (!owner.empty() && !tableOwners.contains(owner))
        {
            continue;
        }
        const auto occurrence = written.find(owner);
        if (occurrence == written.end())
        {
            _functions.push_back(function);
        }
        else
        {
            const Json* pattern = _index.templatePatternOf(*_index.find(owner));
            _functions.push_back(CppTypeSpeller(_index).resugaredMember(function,
                _index.patternMemberOf(pattern, function), occurrence->second, written));
        }
    }
    // Reserve original names before allocating alternatives: a legal source name
    // may itself match another record's identity suffix.
    std::set<std::string> reserved;
    for (const auto& [symbol, count] : symbols)
    {
        reserved.insert(symbol);
    }
    for (TableRecord& record : _records)
    {
        if (symbols.at(record.symbol) > 1)
        {
            const std::string base = record.symbol + "_" +
                Description::compactIdOf(record.facts->at("id").get<std::string>());
            std::string candidate = base;
            size_t ordinal = 2;
            while (!reserved.insert(candidate).second)
            {
                candidate = std::format("{}_{}", base, ordinal++);
            }
            record.symbol = std::move(candidate);
        }
    }
}

Json ReflectView::exports() const
{
    Json types = Json::array();
    for (const Json& facts : _index.reflection()->at("records"))
    {
        const Json& entry = *_index.find(facts.at("id").get<std::string>());
        types.push_back(Json{{"id", entry.at("id")}, {"kind", "record"},
            {"qualified", entry.at("qualified")}});
    }
    return types;
}

void ReflectView::completeSymbols(Json& view)
{
    struct Symbol
    {
        std::string preferred;
        std::string identity;
        Json::json_pointer destination;
    };
    std::vector<Symbol> symbols;
    std::map<std::string, size_t> occurrences;
    const auto add = [&](std::string preferred, std::string identity, const std::string& destination)
    {
        ++occurrences[preferred];
        symbols.push_back(Symbol{std::move(preferred), std::move(identity), Json::json_pointer(destination)});
    };
    Json& types = view.at("types");
    for (size_t typeIndex = 0; typeIndex < types.size(); ++typeIndex)
    {
        Json& type = types.at(typeIndex);
        const std::string path = "/types/" + std::to_string(typeIndex);
        const std::string source = type.at("source_id").get<std::string>();
        const std::string prefix = type.at("symbol").get<std::string>();
        add(prefix + "ReflectedType", source + "/type", path + "/type_symbol");
        Json& fields = type.at("fields");
        if (!fields.empty())
        {
            add(prefix + "ReflectedCppType", source + "/cpp_type", path + "/cpp_symbol");
            add(prefix + "Fields", source + "/fields", path + "/fields_symbol");
        }
        for (size_t fieldIndex = 0; fieldIndex < fields.size(); ++fieldIndex)
        {
            Json& field = fields.at(fieldIndex);
            const std::string fieldPath = path + "/fields/" + std::to_string(fieldIndex);
            const std::string fieldSource = field.at("source_id").get<std::string>();
            const std::string fieldPrefix = prefix + "_" + field.at("name").get<std::string>();
            Json& annotations = field.at("annotations");
            if (!annotations.empty())
            {
                add(fieldPrefix + "Annotations", fieldSource + "/annotations", fieldPath + "/annotations_symbol");
            }
            for (size_t annotation = 0; annotation < annotations.size(); ++annotation)
            {
                if (!annotations.at(annotation).at("args").empty())
                {
                    const std::string ordinal = std::to_string(annotation);
                    add(fieldPrefix + "Annotation" + ordinal + "Arguments", fieldSource + "/annotation/" + ordinal,
                        fieldPath + "/annotations/" + ordinal + "/arguments_symbol");
                }
            }
            if (!field.at("bit_width").is_null() && field.at("bit_width") != 0)
            {
                add(fieldPrefix + "Read", fieldSource + "/read", fieldPath + "/read_symbol");
                if (field.at("const") != true)
                {
                    add(fieldPrefix + "Write", fieldSource + "/write", fieldPath + "/write_symbol");
                }
            }
            field.erase("source_id");
        }
        type.erase("source_id");
    }

    const std::set<std::string> fixed{"ReflectedArgument", "ReflectedArgumentKind", "ReflectedAnnotation",
                                      "ReflectedField", "ReflectedType",
                                      view.at("name").get<std::string>() + "ReflectedTypes"};
    std::set<std::string> reserved = fixed;
    for (const Symbol& symbol : symbols)
    {
        reserved.insert(symbol.preferred);
    }
    for (const Symbol& symbol : symbols)
    {
        if (occurrences.at(symbol.preferred) == 1 && !fixed.contains(symbol.preferred))
        {
            continue;
        }
        const std::string base = symbol.preferred + "_" + Description::compactIdOf(symbol.identity);
        std::string candidate = base;
        size_t ordinal = 2;
        while (!reserved.insert(candidate).second)
        {
            candidate = std::format("{}_{}", base, ordinal++);
        }
        view[symbol.destination] = std::move(candidate);
    }
}

Json ReflectView::build() {
    Json types = Json::array();

    for (const TableRecord& record : _records) {
        Json fields = Json::array();

        for (const Json* field : reflectedFieldsOf(record)) {
            const std::optional<std::string> spelled = fieldTypeOf(record.entry, *field);

            if (!spelled) {
                continue;
            }

            fields.push_back(fieldObjectOf(*field, *spelled));
        }

        const std::string identity = record.facts->at("public_name").get<std::string>();
        const std::string name = CppTypeSpeller::lastComponent(identity);
        std::optional<std::string> cpp = CppTypeSpeller(_index).spellExact(record.entry);
        if (!cpp && record.facts->at("aliases").size() == 1)
        {
            const Json& alias = *_index.find(record.facts->at("aliases").front().get<std::string>());
            cpp = CppTypeSpeller(_index).spelledRecordOf(alias);
        }
        if (identity.empty() || !cpp)
        {
            _report.error(record.entry.value("location", Json()),
                "reflection table requires a unique accessible public name for '" +
                record.entry.value("qualified", std::string()) + "'");
            continue;
        }

        Json object = Json::object();
        object["source_id"] = record.entry.at("id");
        object["name"] = name;
        object["lower_name"] = lowerFirstLetter(name);
        object["qualified"] = identity;
        object["cpp"] = *cpp;
        // This is a reflection table symbol, independent of native binding names.
        object["symbol"] = record.symbol;
        object["id"] = record.facts->at("compact_id");
        object["layout"] = Json();

        if (const auto copiedLayout = record.entry.find("layout"); copiedLayout != record.entry.end()) {
            object["layout"] = *copiedLayout;
        }

        object["annotations"] = annotationObjects(record.entry);
        object["fields"] = std::move(fields);
        types.push_back(std::move(object));
    }

    Json includes = Json::object();
    std::set<std::string> files;
    for (const TableRecord& record : _records)
    {
        files.insert(record.entry.value("location", Json::object()).value("file", std::string()));
    }
    includes["bound"] = Json::array();
    for (const std::string& header : _headers)
    {
        if (files.contains(header))
        {
            includes["bound"].push_back(header);
        }
    }

    Json view = Json::object();
    view["name"] = _name;
    view["prefix"] = _prefix;
    view["includes"] = std::move(includes);
    view["types"] = std::move(types);
    completeSymbols(view);
    view["value_types"] = valueTypesOf();
    return view;
}

Json ReflectView::fieldObjectOf(const Json& field, const std::string& spelled) {
    const Json& type = field.at("type");
    Json object = Json::object();
    object["source_id"] = field.at("id");
    object["name"] = std::string();
    object["location"] = field.value("location", Json());

    if (const auto member = field.find("name"); member != field.end() && member->is_string()) {
        object["name"] = member->get_ref<const Json::string_t&>();
    }

    object["type"] = spelled;
    object["nameable"] = CppTypeSpeller(_index).isNameable(type);
    object["cpp"] = CppTypeSpeller(_index).spellExact(type).value_or(std::string());
    object["kind"] = fieldKindOf(type);
    object["const"] = Description::isConstAlongSugar(type);
    object["enum"] = enumObjectOf(type);
    object["default"] = Json();

    if (const auto copiedValue = field.find("default"); copiedValue != field.end()) {
        object["default"] = *copiedValue;
    }

    object["bit_width"] = Json();

    if (const auto copiedValue = field.find("bit_width"); copiedValue != field.end()) {
        object["bit_width"] = *copiedValue;
    }

    object["offset_bits"] = Json();

    if (const auto copiedValue = field.find("offset_bits"); copiedValue != field.end()) {
        object["offset_bits"] = *copiedValue;
    }

    object["annotations"] = annotationObjects(field);
    return object;
}

Json ReflectView::valueTypesOf() {
    Json valueTypes = Json::array();
    std::set<std::string> seen;

    for (const TableRecord& record : _records) {
        for (const Json* field : reflectedFieldsOf(record)) {
            collectValueTypes(field->at("type"), seen, valueTypes);
        }
    }

    return valueTypes;
}

void ReflectView::collectValueTypes(const Json& type, std::set<std::string>& seen, Json& valueTypes) {
    Description::visitTypes(type, [&](const Description::TypeEdge& edge) {
        if (edge.role == Description::TypeRole::Written || edge.role == Description::TypeRole::TemplateArgument) {
            return false;
        }

        const Json& node = *edge.node;

        if (node.value("kind", std::string()) != "record") {
            return true;
        }

        const std::string identity = node.value("id", std::string());
        const Json* facts = _index.reflectionRecord(identity);
        const Json* entry = _index.find(identity);

        if (entry == nullptr || (facts != nullptr && facts->at("marked").get<bool>()) ||
            !seen.insert(identity).second) {
            return false;
        }

        if (entry->contains("template") && !entry->at("template").is_null()) {
            return true;
        }

        const auto entryFacts = entry->find("facts");

        if (facts == nullptr || entry->value("described", std::string()) != "full" || entryFacts == entry->end() ||
            !entryFacts->is_object() || !entryFacts->value("aggregate", false)) {
            return false;
        }

        const std::string publicName = facts->at("public_name").get<std::string>();
        const std::optional<std::string> cpp = CppTypeSpeller(_index).spellExact(*entry);

        if (publicName.empty() || !cpp) {
            return false;
        }

        Json recordFacts = *facts;
        recordFacts["fields"] = facts->at("public_fields");
        const TableRecord record{*entry, &recordFacts, std::string()};
        Json fields = Json::array();
        std::vector<const Json*> fieldTypes;

        for (const Json* field : reflectedFieldsOf(record)) {
            const Json& fieldType = field->at("type");
            const std::optional<std::string> spelled = writtenTypeOf(fieldType);

            if (!spelled || TypeQueries::isReference(fieldType)) {
                return false;
            }

            Json object = fieldObjectOf(*field, *spelled);
            object.erase("source_id");
            fields.push_back(std::move(object));
            fieldTypes.push_back(&fieldType);
        }

        const std::string name = CppTypeSpeller::lastComponent(publicName);
        Json object = Json::object();
        object["name"] = name;
        object["lower_name"] = lowerFirstLetter(name);
        object["qualified"] = publicName;
        object["cpp"] = *cpp;
        object["id"] = facts->at("compact_id");
        object["annotations"] = annotationObjects(*entry);
        object["fields"] = std::move(fields);
        valueTypes.push_back(std::move(object));

        for (const Json* fieldType : fieldTypes) {
            collectValueTypes(*fieldType, seen, valueTypes);
        }

        return false;
    });
}

Json ReflectView::compat() {
    const Json noLocation;
    std::vector<const Json*> enumEntries;
    std::set<std::string> seenEnums;
    for (const auto& [identity, reasons] : _index.reflection()->at("selection").items())
    {
        const Json* declaration = _index.find(identity);
        if (declaration != nullptr && declaration->value("kind", std::string()) == "enum")
        {
            collectEnums(*declaration, enumEntries, seenEnums);
        }
    }
    Json records = Json::array();

    for (const TableRecord& record : _records) {
        Json fields = Json::array();

        for (const Json* field : reflectedFieldsOf(record)) {
            const std::string spelled = writtenTypeOf(field->at("type")).value_or(reportedTypeOf(field->at("type")));

            const Json& type = field->at("type");
            collectEnums(type, enumEntries, seenEnums);
            Json object = Json::object();
            object["name"] = std::string();
            if (const auto member = field->find("name"); member != field->end() && member->is_string()) {
                object["name"] = member->get_ref<const Json::string_t&>();
            }
            object["type"] = spelled;
            object["canonical_type"] = compatibilityTypeOf(type);
            fields.push_back(std::move(object));
        }

        Json virtuals = Json::array();
        const Json* methods = nullptr;
        if (const auto methodsMember = record.entry.find("methods");
            methodsMember != record.entry.end() && methodsMember->is_array()) {
            methods = &*methodsMember;
        }

        std::vector<const Json*> virtualCandidates;

        if (methods != nullptr) {
            for (const Json& method : *methods) {
                virtualCandidates.push_back(&method);
            }
        }

        if (const auto destructorMember = record.entry.find("destructor");
            destructorMember != record.entry.end() && destructorMember->is_object()) {
            virtualCandidates.push_back(&*destructorMember);
        }

        if (!virtualCandidates.empty()) {
            for (const Json* candidate : virtualCandidates) {
                const Json& method = *candidate;

                if (!(method.contains("virtual") && method.at("virtual") == true)) {
                    continue;
                }
                const Json* returned = nullptr;
                if (const auto returnedMember = method.find("return");
                    returnedMember != method.end() && !returnedMember->is_null()) {
                    returned = &*returnedMember;
                }
                const Json* parameters = nullptr;
                if (const auto parametersMember = method.find("params");
                    parametersMember != method.end() && parametersMember->is_array()) {
                    parameters = &*parametersMember;
                }
                std::optional<std::string> spelledReturn;

                if (returned != nullptr) {
                    spelledReturn = reportedTypeOf(*returned);
                    collectEnums(*returned, enumEntries, seenEnums);
                }

                if (parameters != nullptr) {
                    for (const Json& parameter : *parameters) {
                        const Json* type = nullptr;
                        if (const auto typeMember = parameter.find("type");
                            typeMember != parameter.end() && !typeMember->is_null()) {
                            type = &*typeMember;
                        }

                        if (type != nullptr) {
                            collectEnums(*type, enumEntries, seenEnums);
                        }
                    }
                }

                if (!spelledReturn) {
                    std::string methodQualified;
                    if (const auto methodQualifiedMember = method.find("qualified");
                        methodQualifiedMember != method.end() && methodQualifiedMember->is_string()) {
                        methodQualified = methodQualifiedMember->get_ref<const Json::string_t&>();
                    }
                    _report.error(
                        (method.contains("location") ? method.at("location") : noLocation),
                        std::format("'{}' has a return type the compatibility file cannot spell", methodQualified));
                    continue;
                }

                Json virtualObject = Json::object();
                virtualObject["signature_key"] = std::string();
                if (const auto member = method.find("signature_key"); member != method.end() && member->is_string()) {
                    virtualObject["signature_key"] = member->get_ref<const Json::string_t&>();
                }
                virtualObject["return"] = *spelledReturn;
                virtualObject["canonical_return"] = compatibilityTypeOf(*returned);
                virtualObject["canonical_parameters"] = canonicalParametersOf(method);
                virtuals.push_back(std::move(virtualObject));
            }
        }

        const std::string identity = record.facts->at("public_name").get<std::string>();

        Json object = Json::object();
        object["qualified"] = identity;
        object["declaration"] = declarationPathOf(record.entry);
        object["id"] = record.facts->at("compact_id");
        object["fields"] = std::move(fields);
        object["virtuals"] = std::move(virtuals);
        records.push_back(std::move(object));
    }

    Json functions = Json::array();
    for (const Json& entry : _functions)
    {
        const Json* function = &entry;
        const Json* parameters = nullptr;
        if (const auto parametersMember = (*function).find("params");
            parametersMember != (*function).end() && parametersMember->is_array()) {
            parameters = &*parametersMember;
        }
        const Json* returned = nullptr;
        if (const auto returnedMember = (*function).find("return");
            returnedMember != (*function).end() && !returnedMember->is_null()) {
            returned = &*returnedMember;
        }

        if (parameters != nullptr) {
            for (const Json& parameter : *parameters) {
                const Json* type = nullptr;
                if (const auto typeMember = parameter.find("type");
                    typeMember != parameter.end() && !typeMember->is_null()) {
                    type = &*typeMember;
                }

                if (type != nullptr) {
                    collectEnums(*type, enumEntries, seenEnums);
                }
            }
        }

        if (returned != nullptr) {
            collectEnums(*returned, enumEntries, seenEnums);
        }

        std::optional<std::string> spelledReturn;

        if (returned != nullptr) {
            spelledReturn = reportedTypeOf(*returned);
        }

        if (!spelledReturn) {
            std::string functionQualified;
            if (const auto functionQualifiedMember = function->find("qualified");
                functionQualifiedMember != function->end() && functionQualifiedMember->is_string()) {
                functionQualified = functionQualifiedMember->get_ref<const Json::string_t&>();
            }
            _report.error((function->contains("location") ? function->at("location") : noLocation),
                          std::format("'{}' has a return type the compatibility file cannot spell", functionQualified));
            continue;
        }

        Json object = Json::object();
        object["qualified"] = std::string();
        if (const auto member = (*function).find("qualified");
            member != (*function).end() && member->is_string()) {
            object["qualified"] = member->get_ref<const Json::string_t&>();
        }

        object["declaration"] = declarationPathOf(*function);
        object["signature_key"] = std::string();
        if (const auto member = (*function).find("signature_key");
            member != (*function).end() && member->is_string()) {
            object["signature_key"] = member->get_ref<const Json::string_t&>();
        }
        object["return"] = *spelledReturn;
        object["canonical_return"] = compatibilityTypeOf(*returned);
        object["canonical_parameters"] = canonicalParametersOf(*function);
        functions.push_back(std::move(object));
    }

    const std::vector<std::string>& headers = _headers;
    std::stable_sort(enumEntries.begin(), enumEntries.end(), [&headers](const Json* first, const Json* second) {
        return Description::orderKeyOf(*first, headers) < Description::orderKeyOf(*second, headers);
    });

    Json enums = Json::array();

    for (const Json* entry : enumEntries) {
        Json enumerators = Json::array();
        const Json* declared = nullptr;
        if (const auto declaredMember = entry->find("enumerators");
            declaredMember != entry->end() && declaredMember->is_array()) {
            declared = &*declaredMember;
        }

        if (declared != nullptr) {
            for (const Json& enumerator : *declared) {
                Json object = Json::object();
                object["name"] = std::string();
                if (const auto member = enumerator.find("name"); member != enumerator.end() && member->is_string()) {
                    object["name"] = member->get_ref<const Json::string_t&>();
                }
                object["value"] = enumeratorValueOf(enumerator);
                enumerators.push_back(std::move(object));
            }
        }
        const Json* underlying = nullptr;
        if (const auto underlyingMember = entry->find("underlying");
            underlyingMember != entry->end() && !underlyingMember->is_null()) {
            underlying = &*underlyingMember;
        }
        std::string canonicalUnderlying;

        if (underlying != nullptr && (entry->contains("fixed_underlying") && entry->at("fixed_underlying") == true)) {
            canonicalUnderlying = compatibilityTypeOf(*underlying);
        }

        Json object = Json::object();
        object["qualified"] = std::string();
        if (const auto member = entry->find("qualified"); member != entry->end() && member->is_string()) {
            object["qualified"] = member->get_ref<const Json::string_t&>();
        }

        object["declaration"] = declarationPathOf(*entry);
        object["canonical_underlying"] = std::move(canonicalUnderlying);
        object["enumerators"] = std::move(enumerators);
        enums.push_back(std::move(object));
    }

    Json compatibility = Json::object();
    compatibility["format_version"] = 1;
    compatibility["name"] = _name;
    compatibility["records"] = std::move(records);
    compatibility["functions"] = std::move(functions);
    compatibility["enums"] = std::move(enums);
    return compatibility;
}

}  // namespace Volary::Core::Bind
