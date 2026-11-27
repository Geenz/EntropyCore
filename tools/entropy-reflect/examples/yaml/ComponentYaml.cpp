/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/**
 * @file ComponentYaml.cpp
 * @brief Emits a component preset using owned reflection facts and yaml-cpp
 */

#include "ComponentYaml.h"

#include <EntropyReflect/Annotations.h>
#include <EntropyReflect/Description.h>
#include <EntropyReflect/Report.h>
#include <yaml-cpp/yaml.h>

#include <cmath>
#include <format>
#include <set>
#include <utility>

namespace Example
{

ComponentYaml::ComponentYaml(std::string component) : _component(std::move(component)) {}

std::string_view ComponentYaml::name() const noexcept
{
    return "ComponentYaml";
}

void ComponentYaml::registerAnnotations(Volary::Core::Bind::Annotations& annotations) const
{
    Volary::Core::Bind::Annotations::Definition definition{"Example.YamlName",
                               "entropy::field",
                               "Example::YamlName",
                               {"field"},
                               {Volary::Core::Bind::Annotations::ArgumentKind::String},
                               [](const Volary::Core::Bind::Json& field, const Volary::Core::Bind::Json& arguments, Volary::Core::Bind::Report& report)
                               {
                                   const std::string value = arguments.at(0).at("value").get<std::string>();
                                   if (value.empty())
                                   {
                                       report.error(field.value("location", Volary::Core::Bind::Json()),
                                                    "YAML field name cannot be empty");
                                   }
                                   return Volary::Core::Bind::Json(value);
                               }};
    definition.optionalTag = true;
    annotations.addDefinition(std::move(definition));
}

std::vector<Volary::Core::Bind::OutputFile> ComponentYaml::emit(const Volary::Core::Bind::ModuleRun& run, const Volary::Core::Bind::Json&) const
{
    const Volary::Core::Bind::Description* description = run.completed<Volary::Core::Bind::Description>("Reflect");
    if (description == nullptr)
    {
        return {};
    }
    Volary::Core::Bind::DeclarationView component;
    const Volary::Core::Bind::Json* members = nullptr;
    for (const Volary::Core::Bind::Json& membership : description->reflection()->at("records"))
    {
        const Volary::Core::Bind::DeclarationView declaration = description->declaration(membership.at("id").get<std::string>());
        if (membership.at("public_name") == _component)
        {
            if (component)
            {
                run.report->error(declaration.json().value("location", Volary::Core::Bind::Json()), "ambiguous YAML component name");
                return {};
            }
            component = declaration;
            members = &membership.at("public_fields");
        }
    }
    if (!component || !component.json().contains("fields"))
    {
        run.report->error(Volary::Core::Bind::Json(), std::format("component '{}' is not fully described", _component));
        return {};
    }

    YAML::Node document;
    document["component"] = _component;
    YAML::Node values(YAML::NodeType::Map);
    std::set<std::string> names;
    for (const Volary::Core::Bind::Json& identity : *members)
    {
        const Volary::Core::Bind::DeclarationView field = description->declaration(identity.get<std::string>());
        // This example emits the component's own fields; Reflection has already
        // admitted their accessibility and membership.
        if (field.owner().id() != component.id())
        {
            continue;
        }
        const Volary::Core::Bind::Json location = field.json().value("location", Volary::Core::Bind::Json());
        const Volary::Core::Bind::Json* renamed = run.annotations->find(field.id(), "Example.YamlName");
        const std::string key = renamed == nullptr ? std::string(field.name()) : renamed->get<std::string>();
        if (key.empty() || !names.insert(key).second)
        {
            run.report->error(location, std::format("missing or duplicate YAML field name '{}'", key));
            continue;
        }
        const Volary::Core::Bind::TypeView type = field.type().semantic();
        const Volary::Core::Bind::Json constant = field.json().value("default", Volary::Core::Bind::Json());
        if (type.kind() != "builtin" || !constant.is_object() || !constant.contains("value") ||
            !constant.at("value").is_object())
        {
            run.report->error(location,
                              std::format("field '{}' needs a supported scalar type and a constant initializer", key));
            continue;
        }
        const Volary::Core::Bind::Json& described = constant.at("value");
        const Volary::Core::Bind::Json& value = described.contains("evaluated") && described.at("evaluated").is_object()
            ? described.at("evaluated") : described;
        const std::string kind = value.value("kind", std::string());
        try
        {
            if (kind == "bool")
            {
                values[key] = value.at("value").get<bool>();
            }
            else if (kind == "int")
            {
                values[key] = std::stoll(value.at("value").get<std::string>());
            }
            else if (kind == "uint")
            {
                values[key] = std::stoull(value.at("value").get<std::string>());
            }
            else if (kind == "float")
            {
                const double number = std::stod(value.at("value").get<std::string>());
                if (!std::isfinite(number))
                {
                    run.report->error(location, std::format("field '{}' requires a finite preset value", key));
                    continue;
                }
                values[key] = number;
            }
            else
            {
                run.report->error(location, std::format("field '{}' has unsupported constant kind '{}'", key, kind));
            }
        }
        catch (const std::exception& exception)
        {
            run.report->error(location, std::format("field '{}' cannot be represented by this YAML example: {}", key,
                                                    exception.what()));
        }
    }
    if (run.report->failed())
    {
        return {};
    }
    document["values"] = values;
    YAML::Emitter output;
    output << document;
    if (!output.good())
    {
        run.report->error(Volary::Core::Bind::Json(), output.GetLastError());
        return {};
    }
    return {{"component.yaml", std::string(output.c_str()) + '\n'}};
}

}  // namespace Example
