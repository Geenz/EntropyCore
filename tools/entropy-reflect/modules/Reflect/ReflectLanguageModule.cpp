/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 */

/**
 * @file ReflectLanguageModule.cpp
 * @brief Reflection view generation and compatibility baseline contributions
 */

#include "ReflectLanguageModule.h"

#include <string>
#include <string_view>
#include <vector>
#include <algorithm>
#include <deque>
#include <format>
#include <map>
#include <set>

#include "Annotations.h"
#include "CppTypeSpeller.h"
#include "DescriptionSchema.h"
#include "ReflectView.h"

namespace Volary::Core::Bind
{

ReflectLanguageModule::ReflectLanguageModule() = default;

ReflectLanguageModule::~ReflectLanguageModule() = default;

std::string_view ReflectLanguageModule::name() const noexcept
{
    return "Reflect";
}

CompletedProduct ReflectLanguageModule::completedProduct() const noexcept
{
    if (_description == nullptr)
    {
        return {};
    }
    return CompletedProduct::borrow(*_description, _description->description(), &_annotationFacts);
}

Json ReflectLanguageModule::buildView(ModuleRun& run)
{
    complete(*run._input, *run.annotations, *run.report);
    if (run.report->failed())
    {
        return Json::object();
    }
    // Standard alias policy belongs to Reflection even when a host emits no tables.
    // Template sets may add project aliases without changing the built-in policy.
    static const Json policy = Json::parse(REFLECT_DEFAULT_POLICY, nullptr, true, true);
    _compatAliases = policy.at("compat_aliases").get<std::vector<std::string>>();
    for (const std::string& alias : run.compatAliases)
    {
        if (std::find(_compatAliases.begin(), _compatAliases.end(), alias) == _compatAliases.end())
        {
            _compatAliases.push_back(alias);
        }
    }
    _view = std::make_unique<ReflectView>(*_description, run.name, run.prefix, _compatAliases, *run.report);
    return run.emitsTemplates() ? _view->build() : Json::object();
}

void ReflectLanguageModule::complete(const Description& input, const Annotations& annotations, Report& report)
{
    _facts = input.description();
    Description::normalizeSourceAnnotations(_facts, report);
    // Replay recomputes neutral marker values from preserved inputs.
    // No caller-supplied completed envelope can bypass this finalization boundary.
    _facts["reflection"] = Json{{"format_version", 1}, {"annotations", annotations.json()},
                                {"selection", Json::object()}, {"records", Json::array()},
                                {"functions", Json::array()}, {"rejections", Json::object()}};
    _annotationFacts = annotations.completedFacts();
    _facts["reflection"]["annotation_facts"] = _annotationFacts.json();
    const Description source(_facts);
    Json& reflection = _facts.at("reflection");
    const CppTypeSpeller speller(source);
    std::map<std::string, std::vector<const Json*>> markedAliases;
    std::map<std::string, std::map<std::string, const Json*>> usedAliases;
    std::map<std::string, CppTypeSpeller::WrittenType> written;
    std::map<std::string, CppTypeSpeller::WrittenType> recordOccurrences;
    std::deque<Json> occurrences;
    // Value uses require aggregate field dependencies; base-only uses do not.
    std::map<std::string, bool> reached;
    std::set<std::string> referenced;
    std::set<std::string> describedRecords;
    std::vector<std::string> pending;
    const auto isIndependentRoot = [&](const Json& declaration)
    {
        const Json reasons = declaration.value("selected_by", Json::array());
        if (std::find(reasons.begin(), reasons.end(), "describe") != reasons.end())
        {
            return true;
        }
        if (source.declaration(declaration.value("id", std::string())).specializationKind() == "explicit_specialization")
        {
            return true;
        }
        // Instantiation copies the pattern's markers. Those members contribute
        // through a selected owner; incidental instances must not select themselves
        // through a copy constructor, return type or nested declaration.
        const auto instantiated = [](std::string_view kind)
        {
            return kind == "implicit_instantiation" || kind == "explicit_instantiation_declaration" ||
                kind == "explicit_instantiation_definition";
        };
        const DeclarationView owner = source.declaration(declaration.value("id", std::string())).owner();
        if (owner && instantiated(owner.specializationKind()))
        {
            return false;
        }
        const Json scopes = declaration.value("scopes", Json::array());
        for (auto scope = scopes.rbegin(); scope != scopes.rend(); ++scope)
        {
            const auto id = scope->find("id");
            if (id == scope->end() || !id->is_string())
            {
                continue;
            }
            const std::string_view specialization = source.declaration(id->get_ref<const std::string&>()).specializationKind();
            if (specialization == "explicit_specialization")
            {
                return true;
            }
            if (instantiated(specialization))
            {
                return false;
            }
        }
        return true;
    };
    const auto reachRecord = [&](const std::string& id, bool structural = false)
    {
        const auto [record, newRecord] = reached.emplace(id, structural);
        const bool newStructure = structural && !record->second;
        record->second = record->second || structural;
        if (newRecord || newStructure)
        {
            pending.push_back(id);
        }
    };
    const auto noteType = [&](const Json& type, bool exposedArguments = true, bool structural = true)
    {
        // Resugared member occurrences are local copies; retain their nodes while
        // written specializations borrow them for subsequent member substitutions.
        occurrences.push_back(type);
        Description::visitTypes(occurrences.back(), [&](const Description::TypeEdge& edge)
        {
            if (!exposedArguments && (edge.role == Description::TypeRole::TypeArgument ||
                edge.role == Description::TypeRole::ValueArgument || edge.role == Description::TypeRole::TemplateArgument))
            {
                return false;
            }
            const Json& node = *edge.node;
            if (node.value("kind", std::string()) == "alias")
            {
                const Json& target = Description::innermostSugar(node);
                if (target.value("kind", std::string()) == "record")
                {
                    const auto identity = node.find("id");
                    const Json* alias = identity != node.end() && identity->is_string()
                        ? source.find(identity->get_ref<const std::string&>()) : nullptr;
                    if (alias != nullptr && speller.isNameable(node))
                    {
                        usedAliases[target.value("id", std::string())].emplace(
                            alias->value("qualified", std::string()), alias);
                        written.try_emplace(target.value("id", std::string()), CppTypeSpeller::WrittenType{
                            alias->at("qualified").get<std::string>(), &target, alias});
                    }
                }
            }
            if (node.value("kind", std::string()) == "record")
            {
                const std::string id = node.value("id", std::string());
                referenced.insert(id);
                reachRecord(id, structural);
                if (const auto name = speller.spelledRecordOf(node); name && speller.isNameable(node))
                {
                    recordOccurrences.try_emplace(id, CppTypeSpeller::WrittenType{*name, &node, nullptr});
                }
            }
            return true;
        });
    };
    source.visitDeclarations([&](const Json& declaration)
    {
        Json reasons = declaration.value("selected_by", Json::array());
        const bool marked = source.isMarked(declaration);
        const bool described = std::find(reasons.begin(), reasons.end(), "describe") != reasons.end();
        const bool independent = isIndependentRoot(declaration);
        if (marked)
        {
            if (std::find(reasons.begin(), reasons.end(), "marker") == reasons.end())
            {
                reasons.push_back("marker");
            }
        }
        if (independent && (marked || !reasons.empty()))
        {
            if (declaration.value("kind", std::string()) == "record" &&
                (described || !declaration.contains("template") || declaration.at("template").is_null()))
            {
                reachRecord(declaration.at("id").get<std::string>(), described);
                if (described)
                {
                    describedRecords.insert(declaration.at("id").get<std::string>());
                }
            }
            for (const char* key : {"type", "return", "target"})
            {
                const auto type = declaration.find(key);
                if (type != declaration.end() && type->is_object())
                {
                    noteType(*type, std::string_view(key) != "target");
                }
            }
            for (const DeclarationView parameter : source.declaration(declaration.value("id", std::string())).parameters())
            {
                if (parameter.type())
                {
                    noteType(parameter.type().json());
                }
            }
        }
        if (!reasons.empty())
        {
            reflection.at("selection")[declaration.value("id", std::string())] = std::move(reasons);
        }
        if (independent && declaration.value("kind", std::string()) == "alias" && (marked || described))
        {
            const auto target = declaration.find("target");
            if (target != declaration.end() && target->is_object())
            {
                const Json& core = Description::innermostSugar(*target);
                if (core.value("kind", std::string()) == "record")
                {
                    markedAliases[core.value("id", std::string())].push_back(&declaration);
                    if (described)
                    {
                        describedRecords.insert(core.at("id").get<std::string>());
                    }
                }
            }
        }
    });

    // Follow public bases, selected members and structural fields of unmarked aggregates.
    // Written base arguments retain aliases that substitution erases from inherited signatures.
    for (size_t next = 0; next < pending.size(); ++next)
    {
        const Json* record = source.find(pending[next]);
        if (record == nullptr || record->value("described", std::string()) != "full")
        {
            continue;
        }
        const std::string recordId = record->at("id").get<std::string>();
        const auto facts = record->find("facts");
        // A base reached through an opaque record contributes selected members, not
        // its unselected storage. A later value use can still expose that aggregate.
        const bool publicAggregate = reached.at(recordId) && !source.isMarked(*record) &&
            !markedAliases.contains(recordId) && facts != record->end() && facts->is_object() &&
            facts->value("aggregate", false);
        const auto aliasOwner = written.find(recordId);
        const auto recordOwner = recordOccurrences.find(recordId);
        const CppTypeSpeller::WrittenType* owner = aliasOwner != written.end() ? &aliasOwner->second
            : recordOwner != recordOccurrences.end() ? &recordOwner->second : nullptr;
        const Json* pattern = source.templatePatternOf(*record);
        const Json* patternBases = nullptr;
        if (pattern != nullptr)
        {
            const auto bases = pattern->find("bases");
            if (bases != pattern->end() && bases->is_array())
            {
                patternBases = &*bases;
            }
        }
        size_t baseIndex = 0;
        for (const Json& base : record->value("bases", Json::array()))
        {
            if (base.at("access") == "public")
            {
                Json occurrence = base.at("type");
                const Json* basePattern = patternBases != nullptr && baseIndex < patternBases->size()
                    ? &patternBases->at(baseIndex).at("type") : nullptr;
                if (owner != nullptr)
                {
                    speller.resugarType(occurrence, basePattern, *owner, written);
                }
                noteType(occurrence, false, publicAggregate);
            }
            ++baseIndex;
        }
        for (const char* collection : {"fields", "methods", "constructors"})
        {
            const auto members = record->find(collection);
            if (members == record->end() || !members->is_array())
            {
                continue;
            }
            for (const Json& member : *members)
            {
                const bool structuralField = publicAggregate && std::string_view(collection) == "fields" &&
                    member.value("access", std::string()) == "public" && !member.value("static", false);
                if (!source.isSelectedField(*record, member) && !structuralField)
                {
                    continue;
                }
                const Json occurrence = owner == nullptr ? member : speller.resugaredMember(
                    member, source.patternMemberOf(pattern, member), *owner, written);
                for (const char* key : {"type", "return"})
                {
                    if (const auto type = occurrence.find(key); type != occurrence.end() && type->is_object())
                    {
                        noteType(*type);
                    }
                }
                for (const Json& parameter : occurrence.value("params", Json::array()))
                {
                    noteType(parameter.at("type"));
                }
            }
        }
    }

    std::vector<const Json*> records;
    for (const Json& entry : _facts.at("declarations"))
    {
        if (entry.value("kind", std::string()) != "record" ||
            entry.value("described", std::string()) != "full")
        {
            continue;
        }
        const bool specialization = entry.contains("template") && !entry.at("template").is_null();
        const std::string id = entry.at("id").get<std::string>();
        if ((!specialization && source.isMarked(entry) && isIndependentRoot(entry)) ||
            reached.contains(id) || markedAliases.contains(id))
        {
            records.push_back(&entry);
        }
    }
    const auto headers = _facts.at("inputs").value("headers", std::vector<std::string>());
    std::stable_sort(records.begin(), records.end(), [&](const Json* first, const Json* second)
    {
        return Description::orderKeyOf(*first, headers) < Description::orderKeyOf(*second, headers);
    });
    std::map<std::string, std::string> compactOwners;
    std::set<std::string> functions;
    const auto noteFunction = [&](const Json& function, bool publiclyExposed = false, bool admissionRoute = true) {
        const std::string kind = function.value("kind", std::string());
        if (kind != "function" && kind != "method" && kind != "constructor" && kind != "destructor" && kind != "conversion") {
            return;
        }

        const Json selected = function.value("selected_by", Json::array());
        const bool described = std::find(selected.begin(), selected.end(), "describe") != selected.end();
        if (!source.isMarked(function) && !described) {
            return;
        }

        Json rejections = Json::array();
        if (function.value("dependent", false)) {
            rejections.push_back("dependent");
        }

        if (function.value("semantic_state", std::string()) == "unavailable") {
            rejections.push_back("unavailable");
        }

        if (function.contains("deleted") && function.at("deleted") == true) {
            rejections.push_back("deleted");
        }

        if (function.contains("template") && !function.at("template").is_null()) {
            rejections.push_back("template");
        }

        if (function.contains("access") && !function.at("access").is_null() &&
            function.at("access") != "public") {
            rejections.push_back("not_public");
        }

        const std::string id = function.at("id").get<std::string>();
        const bool admitted = kind != "conversion" && (!function.contains("deleted") || function.at("deleted") == false) &&
            (rejections.empty() || (publiclyExposed && rejections == Json::array({"not_public"})));
        if (admitted) {
            if (admissionRoute && functions.insert(id).second) {
                reflection.at("functions").push_back(id);
            }
        } else {
            reflection.at("rejections")[id] = std::move(rejections);
        }
    };
    for (const Json* entry : records)
    {
        const std::string id = entry->at("id").get<std::string>();
        Json& reasons = reflection.at("selection")[id];
        if (!reasons.is_array())
        {
            reasons = Json::array();
        }
        for (const std::string reason : {std::string("referenced"), std::string("describe")})
        {
            if ((reason == "referenced" ? referenced.contains(id) : describedRecords.contains(id)) &&
                std::find(reasons.begin(), reasons.end(), reason) == reasons.end())
            {
                reasons.push_back(reason);
            }
        }
        const bool specialization = entry->contains("template") && !entry->at("template").is_null();
        Json aliases = Json::array();
        if (const auto found = markedAliases.find(id); found != markedAliases.end())
        {
            for (const Json* alias : found->second)
            {
                aliases.push_back(alias->at("id"));
            }
        }
        else if (const auto used = usedAliases.find(id); used != usedAliases.end())
        {
            for (const auto& [name, alias] : used->second)
            {
                aliases.push_back(alias->at("id"));
            }
        }
        const Json* publicDeclaration = entry;
        if (specialization)
        {
            publicDeclaration = aliases.size() == 1 ? source.find(aliases.front().get<std::string>()) : nullptr;
        }
        // A compiler display name can omit the type of a deduced value argument in an
        // enclosing specialization. Use the same completed scope facts as C++ spelling.
        std::string publicName = publicDeclaration != nullptr
            ? speller.spell(*publicDeclaration).value_or(std::string()) : std::string();
        if (publicName.starts_with("::"))
        {
            publicName.erase(0, 2);
        }
        const std::string compact = publicName.empty() ? std::string() : Description::compactIdOf(publicName);
        if (!compact.empty())
        {
            const auto [owner, inserted] = compactOwners.emplace(compact, id);
            if (!inserted && owner->second != id)
            {
                report.error(entry->value("location", Json()),
                             std::format("public reflection identity '{}' collides with '{}'", publicName, owner->second));
            }
        }
        bool standardMarked = source.hasMarker(*entry, "entropy::class");
        bool markedAlias = false;
        for (const Json& alias : aliases)
        {
            const Json& declaration = *source.find(alias.get<std::string>());
            standardMarked = standardMarked || source.hasMarker(declaration, "entropy::class");
            markedAlias = markedAlias || source.isMarked(declaration);
        }
        Json fields = Json::array();
        for (const DeclarationView field : source.declaration(id).fields())
        {
            bool selected = source.isSelectedField(*entry, field.json());
            for (const Json& alias : aliases) {
                selected = selected || source.isSelectedField(*source.find(alias.get<std::string>()), field.json());
            }

            if (selected) {
                fields.push_back(field.id());
            }
        }
        Json publicFields = Json::array();
        for (const SelectStep& base : source.baseWalk(*entry, true))
        {
            for (const Json& field : base.entry->value("fields", Json::array()))
            {
                if (field.value("access", std::string()) == "public" && !field.value("static", false))
                {
                    publicFields.push_back(field.at("id"));
                }
            }
        }
        Json markers = Json::array();
        const auto noteMarkers = [&](const Json& declaration)
        {
            const auto values = reflection.at("annotations").find(declaration.at("id").get<std::string>());
            if (values == reflection.at("annotations").end())
            {
                return;
            }
            for (const Json& annotation : *values)
            {
                const std::string marker = annotation.value("marker", std::string());
                if (!marker.empty() && std::find(markers.begin(), markers.end(), marker) == markers.end())
                {
                    markers.push_back(marker);
                }
            }
        };
        noteMarkers(*entry);
        for (const Json& alias : aliases)
        {
            noteMarkers(*source.find(alias.get<std::string>()));
        }
        if (!standardMarked && !source.isMarked(*entry) && !markedAlias && describedRecords.contains(id))
        {
            fields = publicFields;
        }
        reflection.at("records").push_back(Json{{"id", id}, {"public_name", publicName},
            {"compact_id", compact}, {"marked", source.isMarked(*entry) || markedAlias},
            {"markers", std::move(markers)}, {"aliases", std::move(aliases)}, {"fields", std::move(fields)},
            {"public_fields", std::move(publicFields)}});
        for (const SelectStep& base : source.baseWalk(*entry, true))
        {
            for (const char* key : {"constructors", "methods"})
            {
                const auto members = base.entry->find(key);
                if (members != base.entry->end() && members->is_array())
                {
                    for (const Json& member : *members)
                    {
                        noteFunction(member);
                    }
                }
            }
        }
        // Compiler lookup facts preserve public using-declarations and inherited
        // exposures even when the declaring member itself is protected.
        const auto lookups = entry->find("member_lookup");
        if (lookups != entry->end() && lookups->is_array())
        {
            for (const Json& lookup : *lookups)
            {
                if (lookup.value("state", std::string()) != "resolved")
                {
                    continue;
                }
                for (const Json& member : lookup.at("members"))
                {
                    if (member.contains("access") && member.at("access") == "public")
                    {
                        if (const Json* declaration = source.findDeclaration(member.at("id").get<std::string>()))
                        {
                            noteFunction(*declaration, true);
                        }
                    }
                }
            }
        }
    }
    // Authored marked callables are roots independently of whether their owner is
    // selected. Instantiated members were admitted through the owner walk above.
    source.visitDeclarations([&](const Json& entry)
    {
        if (!isIndependentRoot(entry)) {
            noteFunction(entry, false, false);
            return;
        }

        const std::string& identity = entry.at("id").get_ref<const std::string&>();
        const DeclarationView declaration = source.declaration(identity);
        const DeclarationView owner = declaration.owner();

        if (owner && owner.kind() != "class_template") {
            const bool field = declaration.kind() == "field";
            bool selected = owner.kind() == "record" && source.isMarked(entry) && !functions.contains(identity);

            if (field) {
                selected = source.isSelectedField(owner.json(), entry);
            }

            if (selected && std::none_of(records.begin(), records.end(), [&](const Json* record) {
                    return record->at("id").get_ref<const std::string&>() == owner.id();
                })) {
                const std::string message = std::format("annotated {} '{}' has no selected reflection owner",
                                                        declaration.kind(), declaration.name());

                if (field) {
                    report.error(entry.value("location", Json()), message);
                } else {
                    report.warning(entry.value("location", Json()), message);
                }
            }
        }

        noteFunction(entry);
    });
    for (const std::string& id : functions) {
        reflection.at("rejections").erase(id);
    }

    if (Description::validate(_facts, report))
    {
        _description = std::make_unique<Description>(_facts);
    }
}

void ReflectLanguageModule::contributeCompat(const ModuleRun& run, Json& compat) const
{
    if (!run.published())
    {
        return;
    }

    compat = _view->compat();
}

void ReflectLanguageModule::contributeExports(const ModuleRun& run, Json& exports) const
{
    if (!run.published())
    {
        return;
    }

    exports.at("types") = _view->exports();
}

}  // namespace Volary::Core::Bind
