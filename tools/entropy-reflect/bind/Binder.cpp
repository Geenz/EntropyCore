/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

/**
 * @file Binder.cpp
 * @brief Coordinates selection, language module construction and rendered output collection
 */

#include "Binder.h"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Description.h"
#include "Annotations.h"
#include "IGeneratorModule.h"
#include "Reflect/ReflectLanguageModule.h"
#include "Swig/SwigLanguageModule.h"
#include "Renderer.h"
#include "Report.h"
#include "RulesDocument.h"

namespace Volary::Core::Bind
{

/** @brief Run-owned state for one module, indexed in dependency order alongside its instance. */
struct Binder::ModuleState
{
    std::filesystem::path defaultSet;
    std::vector<std::filesystem::path> sets;
    std::vector<std::string> aliases;
    bool active = false;
    bool admitted = false;
    std::unique_ptr<Annotations> annotations; ///< Only this module interprets its immediate parent
    ModuleRun run;
};

/** @brief Enforces reverse dependency teardown while the run's borrowed context is still alive. */
struct Binder::ModuleLifetime
{
    std::vector<std::unique_ptr<IGeneratorModule>>& modules;

    ~ModuleLifetime()
    {
        for (auto module = modules.rbegin(); module != modules.rend(); ++module)
        {
            module->reset();
        }
    }
};

std::vector<std::unique_ptr<IGeneratorModule>> Binder::createGeneratorModules() const
{
    std::vector<std::unique_ptr<IGeneratorModule>> modules;
    modules.push_back(std::make_unique<ReflectLanguageModule>());
    modules.push_back(std::make_unique<SwigLanguageModule>());
    for (const GeneratorFactory& factory : _config.modules)
    {
        modules.push_back(factory ? factory() : nullptr);
    }
    return modules;
}

std::string Binder::boundText(const Json& views, const Json& products) const
{
    Json bound = Json::object();
    bound["format_version"] = 1;
    bound["name"] = _config.name;
    bound["prefix"] = _config.prefix;
    bound["library"] = _config.library;
    bound["products"] = products;
    bound["views"] = views;

    std::string text = bound.dump(2, ' ', false, Json::error_handler_t::replace);
    text += "\n";
    return text;
}

// One entry of the types list of <name>.exports.json; modules add their own keys after these.
Json IGeneratorModule::exportedType(const std::string& id, const std::string& kind, const std::string& qualified)
{
    Json type = Json::object();
    type["id"] = id;
    type["kind"] = kind;
    type["qualified"] = qualified;
    return type;
}

// Each phase owns its contribution; shared declaration facts join by identity, never by mutation order.
std::string Binder::exportsText(const std::vector<std::unique_ptr<IGeneratorModule>>& modules,
                                const std::vector<ModuleState>& states) const
{
    Json exports = Json::object();
    exports["format_version"] = 1;
    exports["name"] = _config.name;
    exports["prefix"] = _config.prefix;
    exports["library"] = _config.library;
    exports["types"] = Json::array();

    using Identity = std::pair<std::string, std::string>;
    std::map<Identity, size_t> positions;
    std::vector<std::map<std::string, std::string>> typeOwners;
    std::map<std::string, std::string> reportOwners;
    std::map<std::string, std::string> defaultOwners;
    Json defaults = Json::object();
    Json types = Json::array();

    for (size_t position = 0; position < modules.size(); ++position)
    {
        if (!states[position].run.published())
        {
            continue;
        }
        const std::string owner(modules[position]->name());
        Report& report = *states[position].run.report;
        Json contribution = {{"types", Json::array()}};
        modules[position]->contributeExports(states[position].run, contribution);
        if (!contribution.is_object() || !contribution.contains("types") || !contribution.at("types").is_array())
        {
            report.error(Json(), std::format("module '{}' must contribute an exports object with a types array", owner));
            continue;
        }

        for (const auto& item : contribution.items())
        {
            if (item.key() == "types")
            {
                continue;
            }
            if (item.key() == "type_defaults")
            {
                if (!item.value().is_object())
                {
                    report.error(Json(), std::format("module '{}' must contribute type_defaults as an object", owner));
                    continue;
                }
                for (const auto& field : item.value().items())
                {
                    if (field.key() == "id" || field.key() == "kind" ||
                        !defaultOwners.emplace(field.key(), owner).second)
                    {
                        report.error(Json(), std::format("module '{}' contributes reserved or already owned export "
                                                        "default '{}'", owner, field.key()));
                        continue;
                    }
                    defaults[field.key()] = field.value();
                }
                continue;
            }
            if (exports.contains(item.key()) || !reportOwners.emplace(item.key(), owner).second)
            {
                report.error(Json(), std::format("module '{}' contributes export key '{}' already owned by the "
                                                "report or another module", owner, item.key()));
                continue;
            }
            exports[item.key()] = item.value();
        }

        std::set<Identity> contributed;
        for (const Json& entry : contribution.at("types"))
        {
            if (!entry.is_object() || !entry.contains("id") || !entry.at("id").is_string() ||
                !entry.contains("kind") || !entry.at("kind").is_string() || entry.at("id") == "" ||
                entry.at("kind") == "")
            {
                report.error(Json(), std::format("module '{}' contributes an exported type without a nonempty "
                                                "string id and kind", owner));
                continue;
            }
            const Identity identity{entry.at("id").get<std::string>(), entry.at("kind").get<std::string>()};
            if (!contributed.insert(identity).second)
            {
                report.error(Json(), std::format("module '{}' contributes exported {} '{}' more than once",
                                                owner, identity.second, identity.first));
                continue;
            }
            const auto [found, inserted] = positions.emplace(identity, types.size());
            if (inserted)
            {
                types.push_back(Json{{"id", identity.first}, {"kind", identity.second}});
                typeOwners.emplace_back();
            }
            Json& target = types.at(found->second);
            auto& owners = typeOwners.at(found->second);
            for (const auto& field : entry.items())
            {
                if (field.key() == "id" || field.key() == "kind")
                {
                    continue;
                }
                const bool common = field.key() == "qualified";
                const auto existing = target.find(field.key());
                if (existing == target.end())
                {
                    target[field.key()] = field.value();
                    owners.emplace(field.key(), owner);
                }
                else if (common && (*existing == field.value() || field.value() == ""))
                {
                    // Empty common fields reserve their serialized position until a backend supplies the fact.
                }
                else if (common && *existing == "")
                {
                    *existing = field.value();
                    owners[field.key()] = owner;
                }
                else
                {
                    report.error(Json(), std::format("module '{}' conflicts with '{}' on export field '{}' for "
                                                    "{} '{}'", owner, owners.at(field.key()), field.key(),
                                                    identity.second, identity.first));
                }
            }
        }
    }

    for (size_t position = 0; position < types.size(); ++position)
    {
        Json& entry = types.at(position);
        for (const auto& field : defaults.items())
        {
            if (!entry.contains(field.key()))
            {
                entry[field.key()] = field.value();
            }
            else if (typeOwners.at(position).at(field.key()) != defaultOwners.at(field.key()))
            {
                states.front().run.report->error(Json(), std::format("export field '{}' for {} '{}' is owned by "
                    "'{}', but '{}' supplies its default", field.key(), entry.at("kind").get<std::string>(),
                    entry.at("id").get<std::string>(), typeOwners.at(position).at(field.key()),
                    defaultOwners.at(field.key())));
            }
        }
    }

    // The types list stays the last key whatever keys the modules add.
    exports.erase("types");
    exports["types"] = std::move(types);

    std::string text = exports.dump(2, ' ', false, Json::error_handler_t::replace);
    text += "\n";
    return text;
}

// Position of the module named name in modules; NO_INDEX when none is.
size_t Binder::moduleIndexOf(const std::vector<std::unique_ptr<IGeneratorModule>>& modules, std::string_view name)
{
    for (size_t position = 0; position < modules.size(); ++position)
    {
        if (modules[position]->name() == name)
        {
            return position;
        }
    }

    return NO_INDEX;
}

// The names of modules in registration order, joined with ", ".
std::string Binder::registeredNamesOf(const std::vector<std::unique_ptr<IGeneratorModule>>& modules)
{
    std::string names;

    for (const std::unique_ptr<IGeneratorModule>& module : modules)
    {
        if (!names.empty())
        {
            names += ", ";
        }

        names += module->name();
    }

    return names;
}

Binder::Binder(Config config) : _config(std::move(config)) {}

void Binder::admitSet(const std::filesystem::path& directory, bool requireParent, size_t requiredOwner,
                      const std::vector<std::unique_ptr<IGeneratorModule>>& modules, std::vector<ModuleState>& states,
                      Report& report, bool emitTemplates)
{
    std::string parent;
    std::vector<std::string> aliases;
    RulesDocument document({directory / "set.jsonc", directory, "set", report});
    std::string view;

    if (document.load(std::string())) {
        view = document.setView(aliases, parent);
    }

    if (report.failed())
    {
        return;
    }

    const size_t position = moduleIndexOf(modules, view);
    if (requiredOwner != NO_INDEX && position != requiredOwner)
    {
        const auto path = directory.generic_u8string();
        const std::string pathText(path.begin(), path.end());
        report.error(Json(), std::format("default template set '{}' must select its owning module '{}'",
                                         pathText, modules[requiredOwner]->name()));
        return;
    }
    if (position == NO_INDEX)
    {
        const auto path = directory.generic_u8string();
        const std::string pathText(path.begin(), path.end());
        report.error(Json(), std::format("template set '{}' asks for module '{}', which is not registered; the "
                                         "registered modules are {}",
                                         pathText, view, registeredNamesOf(modules)));
        return;
    }

    const IGeneratorModule& module = *modules[position];
    ModuleState& state = states[position];
    state.active = true;
    if ((requireParent || !parent.empty()) && parent != module.parentName())
    {
        const auto path = directory.generic_u8string();
        const std::string pathText(path.begin(), path.end());
        report.error(Json(), std::format("template set '{}' names parent '{}', but module '{}' derives from '{}'",
                                         pathText, parent, module.name(), module.parentName()));
        return;
    }
    state.admitted = true;
    if (emitTemplates)
    {
        state.sets.push_back(directory);
    }
    state.aliases.insert(state.aliases.end(), aliases.begin(), aliases.end());
}

void Binder::orderModules(std::vector<std::unique_ptr<IGeneratorModule>>& modules, Report& report)
{
    std::map<std::string, size_t, std::less<>> names;
    for (size_t position = 0; position < modules.size(); ++position)
    {
        if (modules[position] == nullptr || modules[position]->name().empty())
        {
            report.error(Json(), "generator factory returned no named module");
            return;
        }
        if (!names.emplace(std::string(modules[position]->name()), position).second)
        {
            report.error(Json(), std::format("generator '{}' is registered more than once", modules[position]->name()));
        }
    }
    if (report.failed())
    {
        return;
    }

    std::vector<unsigned> states(modules.size(), 0);
    std::vector<size_t> order;
    std::function<void(size_t)> visit = [&](size_t position)
    {
        if (states[position] == 2 || report.failed())
        {
            return;
        }
        if (states[position] == 1)
        {
            report.error(Json(), std::format("generator dependency cycle includes '{}'", modules[position]->name()));
            return;
        }
        states[position] = 1;
        const std::string_view parent = modules[position]->parentName();
        if (!parent.empty())
        {
            const auto found = names.find(parent);
            if (found == names.end())
            {
                report.error(Json(), std::format("generator '{}' needs unregistered parent '{}'",
                                                 modules[position]->name(), parent));
                return;
            }
            visit(found->second);
        }
        states[position] = 2;
        order.push_back(position);
    };
    for (const auto& [name, position] : names)
    {
        visit(position);
    }
    if (report.failed())
    {
        return;
    }
    std::vector<std::unique_ptr<IGeneratorModule>> ordered;
    ordered.reserve(modules.size());
    for (size_t position : order)
    {
        ordered.push_back(std::move(modules[position]));
    }
    modules = std::move(ordered);
}

Binder::Result Binder::run(const Json& description) const
{
    Report report;
    if (!Description::validate(description, report))
    {
        return {false, {}, report.diagnostics()};
    }
    const Description index(description);
    std::set<std::filesystem::path> dependencies;
    Renderer renderer;
    renderer._dependencies = &dependencies;
    renderer._report = &report;
    Annotations annotations(index, report);
    std::vector<std::unique_ptr<IGeneratorModule>> modules = createGeneratorModules();
    orderModules(modules, report);
    std::vector<ModuleState> states(modules.size());
    ModuleRun moduleRun;
    const ModuleLifetime lifetime{modules};
    moduleRun.report = &report;
    moduleRun.renderer = &renderer;
    moduleRun.name = _config.name;
    moduleRun.prefix = _config.prefix;
    moduleRun.library = _config.library;
    moduleRun.profile = _config.profile;
    moduleRun.manifest = _config.manifest;
    for (size_t position = 0; position < modules.size() && !report.failed(); ++position)
    {
        ModuleState& state = states[position];
        state.defaultSet = modules[position]->templateDirectory();
        if (state.defaultSet.empty())
        {
            state.defaultSet = _config.moduleDir / std::string(modules[position]->name()) / "templates";
        }
    }
    Json views = Json::object();
    Json products = Json::object();
    std::vector<OutputFile> files;

    for (const std::string& target : _config.targets)
    {
        if (report.failed())
        {
            break;
        }

        const size_t position = moduleIndexOf(modules, target);
        if (position == NO_INDEX)
        {
            report.error(Json(), std::format("--generate asks for module '{}', which is not registered; the "
                                             "registered modules are {}",
                                             target, registeredNamesOf(modules)));
            break;
        }

        states[position].active = true;
    }

    for (const std::string& target : _config.targets)
    {
        if (report.failed())
        {
            break;
        }
        const size_t position = moduleIndexOf(modules, target);
        if (position != NO_INDEX && modules[position]->usesTemplates() && states[position].sets.empty())
        {
            admitSet(states[position].defaultSet, true, position, modules, states, report);
        }
    }
    for (const std::filesystem::path& directory : _config.templateSets)
    {
        if (report.failed())
        {
            break;
        }
        admitSet(directory, false, NO_INDEX, modules, states, report);
    }

    // Every parent sits before its children, so walking backward also reaches the parents of an added parent.
    for (size_t remaining = modules.size(); remaining > 0; --remaining)
    {
        if (report.failed())
        {
            break;
        }

        const size_t position = remaining - 1;
        const IGeneratorModule& module = *modules[position];

        if (!states[position].active || module.parentName().empty())
        {
            continue;
        }

        const size_t parent = moduleIndexOf(modules, module.parentName());

        if (parent != NO_INDEX)
        {
            states[parent].active = true;
        }
        // Reflection always completes the parent facts. Its native accessor
        // projection is requested separately; shared report policy still applies.
        if (parent != NO_INDEX && !states[parent].admitted && modules[parent]->usesTemplates())
        {
            const bool emitTemplates = modules[parent]->name() != "Reflect";
            if (emitTemplates || std::filesystem::exists(states[parent].defaultSet / "set.jsonc"))
            {
                admitSet(states[parent].defaultSet, true, parent, modules, states, report, emitTemplates);
            }
        }
        if (report.failed())
        {
            break;
        }

        if (parent == NO_INDEX || !states[parent].active)
        {
            report.error(Json(), std::format("module '{}' needs module '{}', which this run does not generate",
                                             module.name(), module.parentName()));
            break;
        }
    }

    if (!report.failed())
    {
        // Only project syntax and the fixed reflection vocabulary complete ranges.
        // Linked providers contribute interpretation later, when requested.
        annotations._provider = "Reflect";
        annotations.resolve(false);
    }

    if (!report.failed() && !_config.profile.empty())
    {
        std::vector<std::string> allowedKeys = {"format_version"};

        for (const std::unique_ptr<IGeneratorModule>& module : modules)
        {
            const std::vector<std::string> keys = module->profileKeys();
            allowedKeys.insert(allowedKeys.end(), keys.begin(), keys.end());
        }

        RulesDocument source({_config.profile, _config.profile.parent_path(), "profile", report});

        if (source.load(_config.prefix))
        {
            source.checkKeys(source.root(), allowedKeys, "the top level");
        }
    }

    for (size_t position = 0; position < modules.size(); ++position)
    {
        if (report.failed())
        {
            break;
        }

        IGeneratorModule& module = *modules[position];
        const std::string moduleName(module.name());
        ModuleState& state = states[position];
        ModuleRun& run = state.run;
        run = moduleRun;
        run._parent = module.parentName();
        run._emitsTemplates = !state.sets.empty();
        if (moduleName == annotations._provider)
        {
            run._input = &index;
            run.annotations = &annotations;
        }
        run.setDirectory = state.defaultSet;
        run.compatAliases = state.aliases;

        if (!state.active)
        {
            continue;
        }

        if (!module.parentName().empty())
        {
            const auto parent = moduleRun._products.find(module.parentName());
            const Annotations::Facts* inputs = parent == moduleRun._products.end()
                ? nullptr : parent->second.annotations();
            if (inputs != nullptr)
            {
                state.annotations = std::make_unique<Annotations>(*inputs, report);
                state.annotations->_provider = module.name();
                state.annotations->_neutral = false;
                module.registerAnnotations(*state.annotations);
                if (!report.failed())
                {
                    state.annotations->resolve(false);
                }
                run.annotations = state.annotations.get();
            }
        }
        if (report.failed())
        {
            break;
        }

        Json built;
        try
        {
            module.prepareSelection(run);
            if (report.failed())
            {
                break;
            }
            built = module.buildView(run);
        }
        catch (const Renderer::Error& exception)
        {
            report.errorAt(run.setDirectory / "set.jsonc", 0,
                           std::format("module '{}' rendering failed: {}", moduleName, exception.what()));
            break;
        }

        if (report.failed())
        {
            break;
        }

        const size_t moduleTemplatesBegin = files.size();
        for (const std::filesystem::path& setDirectory : states[position].sets)
        {
            try
            {
                std::vector<OutputFile> rendered = renderer.renderSet(setDirectory, built, _config.name);
                files.insert(files.end(), std::make_move_iterator(rendered.begin()),
                             std::make_move_iterator(rendered.end()));
            }
            catch (const std::runtime_error& exception)
            {
                report.errorAt(setDirectory / "set.jsonc", 0,
                               std::format("module '{}' rendering failed: {}", moduleName, exception.what()));
                break;
            }
        }
        if (report.failed())
        {
            break;
        }

        try
        {
            const size_t moduleTemplatesEnd = files.size();
            std::vector<OutputFile> emitted = module.emit(run, built);
            std::set<std::filesystem::path> emittedPaths;
            for (OutputFile& output : emitted)
            {
                const auto path = std::filesystem::u8path(output.relativePath).lexically_normal();
                if (!emittedPaths.insert(path).second)
                {
                    report.error(Json(), std::format("module '{}' emits output '{}' more than once",
                                                    moduleName, output.relativePath));
                    break;
                }
                const auto existing = std::find_if(files.begin(), files.end(), [&](const OutputFile& file)
                    { return std::filesystem::u8path(file.relativePath).lexically_normal() == path; });
                if (existing != files.end())
                {
                    const size_t position = static_cast<size_t>(existing - files.begin());
                    if (output.fallback && position >= moduleTemplatesBegin && position < moduleTemplatesEnd)
                    {
                        continue;
                    }
                    report.error(Json(), std::format(
                        "module '{}' owns output '{}'; a template set cannot replace its producer-owned implementation",
                        moduleName, output.relativePath));
                    break;
                }
                files.push_back(std::move(output));
            }
            if (report.failed())
            {
                break;
            }
        }
        catch (const Renderer::Error& exception)
        {
            report.errorAt(run.setDirectory / "set.jsonc", 0,
                           std::format("module '{}' rendering failed: {}", moduleName, exception.what()));
            break;
        }

        if (report.failed())
        {
            break;
        }

        run._published = true;
        const CompletedProduct product = module.completedProduct();
        moduleRun._products.emplace(moduleName, product);
        if (const Json* facts = product.json())
        {
            products[moduleName] = *facts;
        }
        views[moduleName] = std::move(built);
    }

    // Preserve each module's context while retaining checked ancestor products for report contributions.
    for (ModuleState& state : states)
    {
        state.run._products = moduleRun._products;
    }

    Json compatibility;

    if (!report.failed())
    {
        compatibility = Json::object();

        for (size_t position = 0; position < modules.size(); ++position)
        {
            Json contribution = Json::object();
            modules[position]->contributeCompat(states[position].run, contribution);

            for (const auto& item : contribution.items())
            {
                if (compatibility.contains(item.key()))
                {
                    report.error(Json(), std::format("module '{}' contributes compatibility key '{}' already "
                                                     "owned by another module",
                                                     modules[position]->name(), item.key()));
                    continue;
                }

                compatibility[item.key()] = item.value();
            }
        }
    }

    std::string exports;
    if (!report.failed())
    {
        exports = exportsText(modules, states);
    }

    if (!report.failed())
    {
        files.push_back(OutputFile{_config.name + ".exports.json", std::move(exports)});
        files.push_back(OutputFile{_config.name + ".compat.json",
                                   compatibility.dump(2, ' ', false, Json::error_handler_t::replace) + "\n"});
        files.push_back(OutputFile{_config.name + ".bound.json", boundText(views, products)});
        Json dependencyFiles = Json::array();

        for (const auto& dependency : dependencies) {
            const auto encoded = dependency.generic_u8string();
            dependencyFiles.push_back(std::string(encoded.begin(), encoded.end()));
        }

        files.push_back(OutputFile{_config.name + ".render.d",
                                   "# entropy-reflect-dependencies " + dependencyFiles.dump() + "\n"});
        std::set<std::filesystem::path> paths;
        for (const OutputFile& file : files)
        {
            const auto path = std::filesystem::u8path(file.relativePath).lexically_normal();
            if (path.empty() || path.has_root_path() || path == "." ||
                std::find(path.begin(), path.end(), std::filesystem::path("..")) != path.end())
            {
                report.error(Json(), std::format("invalid relative output '{}'", file.relativePath));
            }
            else if (!paths.insert(path).second)
            {
                report.error(Json(), std::format("two outputs named '{}'", file.relativePath));
            }
        }
        for (const auto& path : paths)
        {
            for (auto parent = path.parent_path(); !parent.empty(); parent = parent.parent_path())
            {
                if (paths.contains(parent))
                {
                    const auto parentText = parent.generic_u8string();
                    report.error(Json(), std::format("output '{}' is also an output directory",
                        std::string(parentText.begin(), parentText.end())));
                }
            }
        }
    }

    Result result;
    result.succeeded = !report.failed();
    result.diagnostics = report.diagnostics();
    if (result.succeeded)
    {
        result.files = std::move(files);
    }

    return result;
}

}  // namespace Volary::Core::Bind
