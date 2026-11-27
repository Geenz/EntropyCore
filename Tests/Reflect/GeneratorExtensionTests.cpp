/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/**
 * @file GeneratorExtensionTests.cpp
 * @brief Covers downstream module ordering, neutral selection and annotation persistence
 */

#include <gtest/gtest.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "Generator.h"
#include "bind/Annotations.h"
#include "bind/Binder.h"
#include "bind/Renderer.h"
#include "bind/RulesDocument.h"

namespace
{

using Volary::Core::Bind::Json;
using Volary::Core::Reflect::Generator;
using Volary::Core::Reflect::IReflectionExtension;

Json typeNode(const std::string& kind, const std::string& spelling)
{
    return Json{{"kind", kind}, {"spelling", spelling}, {"canonical", spelling}, {"unqualified_canonical", spelling},
        {"unqualified_identity", spelling}, {"effective_const", false}, {"effective_volatile", false}, {"effective_restrict", false},
        {"const", false}, {"volatile", false}, {"restrict", false}};
}

Json builtinType(const std::string& name)
{
    Json type = typeNode("builtin", name);
    type["name"] = name;
    return type;
}

Json recordType(const std::string& id, const std::string& qualified)
{
    Json type = typeNode("record", qualified);
    type["id"] = id;
    type["qualified"] = qualified;
    type["args"] = nullptr;
    return type;
}

Json scopesOf(const std::string& qualified)
{
    Json scopes = Json::array();
    std::string prefix;
    size_t begin = 0;
    size_t end = qualified.find("::");

    while (end != std::string::npos) {
        const std::string name = qualified.substr(begin, end - begin);

        if (!prefix.empty()) {
            prefix += "::";
        }

        prefix += name;
        scopes.push_back(Json{{"kind", "namespace"}, {"name", name}, {"inline", false}, {"id", nullptr},
            {"qualified", prefix}});
        begin = end + 2;
        end = qualified.find("::", begin);
    }

    return scopes;
}

std::string unqualifiedName(const std::string& qualified)
{
    const size_t separator = qualified.rfind("::");

    if (separator == std::string::npos) {
        return qualified;
    }

    return qualified.substr(separator + 2);
}

Json fieldNode(const std::string& id, const std::string& name, const std::string& access)
{
    return Json{{"kind", "field"}, {"id", id}, {"name", name}, {"type", builtinType("float")}, {"access", access},
        {"static", false}, {"mutable", false}, {"constexpr", false}, {"bit_width", nullptr},
        {"offset_bits", nullptr}, {"default", nullptr}, {"selected_by", Json::array()},
        {"annotations", Json::array()}, {"attributes", Json::array()}, {"doc", nullptr}, {"location", nullptr}};
}

Json recordNode(const std::string& id, const std::string& qualified, const Json& fields = Json::array())
{
    return Json{{"kind", "record"}, {"id", id}, {"name", unqualifiedName(qualified)}, {"qualified", qualified},
        {"scopes", scopesOf(qualified)}, {"described", "full"}, {"selected_by", Json::array()}, {"access", nullptr},
        {"tag", "struct"}, {"name_hidden", false}, {"complete", true}, {"template", nullptr}, {"args", nullptr},
        {"bases", Json::array()}, {"base_conversions", Json::array()}, {"facts", nullptr}, {"layout", nullptr},
        {"fields", fields}, {"constructors", Json::array()}, {"destructors", Json::array()},
        {"methods", Json::array()}, {"destructor", nullptr}, {"nested", Json::array()},
        {"referenced_members", Json::array()}, {"annotations", Json::array()}, {"attributes", Json::array()},
        {"doc", nullptr}, {"location", nullptr}};
}

Json baseNode(const Json& type)
{
    return Json{{"type", type}, {"access", "public"}, {"virtual", false}, {"offset", nullptr}};
}

Json variableNode(const std::string& id)
{
    return Json{{"kind", "variable"}, {"id", id}, {"name", unqualifiedName(id)}, {"qualified", id},
        {"scopes", scopesOf(id)}, {"described", "full"}, {"selected_by", Json::array()}, {"type", builtinType("int")},
        {"storage", "static"}, {"constexpr", false}, {"inline", false}, {"thread_local", false}, {"value", nullptr},
        {"annotations", Json::array()}, {"attributes", Json::array()}, {"doc", nullptr}, {"location", nullptr}};
}

Json aliasNode(const std::string& id, const std::string& qualified, const Json& target)
{
    return Json{{"kind", "alias"}, {"id", id}, {"name", unqualifiedName(qualified)}, {"qualified", qualified},
        {"scopes", scopesOf(qualified)}, {"described", "full"}, {"selected_by", Json::array()}, {"access", nullptr},
        {"using", true}, {"target", target}, {"template_params", nullptr}, {"annotations", Json::array()},
        {"attributes", Json::array()}, {"doc", nullptr}, {"location", nullptr}};
}

Json enumeratorNode(const std::string& id, const std::string& name, size_t value)
{
    const std::string text = std::to_string(value);

    return Json{{"id", id}, {"name", name}, {"value", {{"text", text}, {"value", {{"kind", "int"}, {"value", text}}}}},
        {"selected_by", Json::array()}, {"annotations", Json::array()}, {"attributes", Json::array()},
        {"doc", nullptr}, {"location", nullptr}};
}

Json enumNode(const std::string& id, const std::string& qualified, const std::vector<std::pair<std::string, std::string>>& names)
{
    Json enumerators = Json::array();

    for (const auto& [enumeratorId, enumeratorName] : names) {
        enumerators.push_back(enumeratorNode(enumeratorId, enumeratorName, enumerators.size()));
    }

    return Json{{"kind", "enum"}, {"id", id}, {"name", unqualifiedName(qualified)}, {"qualified", qualified},
        {"scopes", scopesOf(qualified)}, {"described", "full"}, {"selected_by", Json::array()}, {"access", nullptr},
        {"scoped", false}, {"name_hidden", false}, {"fixed_underlying", false}, {"complete", true},
        {"underlying", builtinType("int")}, {"enumerators", enumerators}, {"annotations", Json::array()},
        {"attributes", Json::array()}, {"doc", nullptr}, {"location", nullptr}};
}

Json parameterNode(const std::string& name, const Json& type)
{
    return Json{{"name", name}, {"type", type}, {"original_type", type}, {"signature_type", type},
        {"default", nullptr}, {"annotations", Json::array()}, {"attributes", Json::array()},
        {"adl_friend_owner", nullptr}};
}

Json functionNode(const std::string& id, const std::string& qualified, const Json& parameters = Json::array(),
                  const Json& returnType = builtinType("void"))
{
    const std::string name = unqualifiedName(qualified);

    return Json{{"kind", "function"}, {"id", id}, {"name", name}, {"qualified", qualified},
        {"signature_key", name + "()"}, {"dependent", false}, {"adl_only", false}, {"adl_calls", Json::array()},
        {"friend_owner", nullptr}, {"scopes", scopesOf(qualified)}, {"described", "full"},
        {"selected_by", Json::array()}, {"access", "public"}, {"operator", nullptr}, {"return", returnType},
        {"params", parameters}, {"static", false}, {"const", false}, {"volatile", false}, {"ref_qualifier", "none"},
        {"virtual", false}, {"pure", false}, {"override", false}, {"final", false}, {"overrides", Json::array()},
        {"explicit_specifier", {{"state", "known"}, {"value", false}, {"specified", false}, {"expression", nullptr}}},
        {"constexpr", false}, {"consteval", false}, {"inline", false}, {"deleted", false}, {"defaulted", false},
        {"implicit", false}, {"variadic", false},
        {"noexcept", {{"kind", "none"}, {"nothrow", false}, {"expression", nullptr}}},
        {"calling_convention", "cdecl"}, {"constraints", "none"}, {"constraint_expressions", Json::array()},
        {"inherited_from", nullptr}, {"template", nullptr}, {"annotations", Json::array()},
        {"attributes", Json::array()}, {"doc", nullptr}, {"location", nullptr}};
}

/** @brief An ordinary string value with the code units the replay validator requires. */
Json stringValue(const std::string& text)
{
    Json units = Json::array();

    for (const unsigned char unit : text) {
        units.push_back(unit);
    }

    return Json{{"kind", "string"}, {"value", text}, {"encoding", "ordinary"}, {"code_unit_width", 8},
        {"code_units", units}};
}

/** @brief One annotation operand as the compiler records it: spelling plus evaluated value. */
Json operandOf(const Json& value)
{
    return Json{{"text", ""}, {"value", value}};
}

Json annotationNode(const std::string& name, const Json& values)
{
    Json operands = Json::array();

    for (const Json& value : values) {
        operands.push_back(operandOf(value));
    }

    return Json{{"name", name}, {"args", operands}, {"location", nullptr}};
}

/** @brief Minimal complete compiler envelope with one mixed-visibility, unannotated component. */
Json description()
{
    Json document{{"format_version", Volary::Core::Bind::Description::FORMAT_VERSION},
        {"producer", {{"tool", "entropy-reflect"}, {"clang", "test"}}},
        {"target", {{"triple", "test"}, {"data_layout", ""}, {"builtins", {
            {"void", {{"size", nullptr}, {"align", nullptr}, {"signed", nullptr}}},
            {"int", {{"size", 4}, {"align", 4}, {"signed", true}}},
            {"float", {{"size", 4}, {"align", 4}, {"signed", true}}},
            {"__make_integer_seq", {{"size", nullptr}, {"align", nullptr}, {"signed", nullptr}}}}}}},
        {"inputs", {{"headers", Json::array({"component.h"})}, {"select", Json::array()},
                     {"describe", Json::array({"Movement"})}}},
        {"declarations", Json::array({recordNode("Movement", "Movement", Json::array({
            fieldNode("Movement::speed", "speed", "public"), fieldNode("Movement::_elapsed", "_elapsed", "private")}))})},
        {"diagnostics", Json::array()}};
    for (const std::string tag : {"Example::YamlName", "Example::Nested", "Other::Create", "Different::Create",
                                  "EntropyEngine::Core::Retain", "EntropyEngine::Core::transfer", "serde::transfer"})
    {
        document["declarations"].push_back(variableNode(tag));
    }
    return document;
}

/** @brief A downstream generator without templates or binding selection. */
class TestGenerator : public Volary::Core::Bind::IGeneratorModule
{
public:
    TestGenerator(std::string identity, std::string parent, std::vector<std::string>* order,
                  std::vector<std::string>* destroyed = nullptr, bool fail = false)
        : _identity(std::move(identity)), _parent(std::move(parent)), _order(order), _destroyed(destroyed), _fail(fail)
    {
    }

    ~TestGenerator() override
    {
        if (_destroyed != nullptr)
        {
            _destroyed->push_back(_identity);
        }
    }

    std::string_view name() const noexcept override
    {
        return _identity;
    }

    std::string_view parentName() const noexcept override
    {
        return _parent;
    }

    Json buildView(Volary::Core::Bind::ModuleRun& run) override
    {
        EXPECT_EQ(_calls++, 0);
        if (_parent.empty())
        {
            EXPECT_EQ(run.annotations, nullptr);
        }
        if (_parent == "Reflect")
        {
            EXPECT_NE(run.completed<Volary::Core::Bind::Description>("Reflect")->findDeclaration("Movement::_elapsed"), nullptr);
        }
        if (!_parent.empty())
        {
            EXPECT_NE(std::find(_order->begin(), _order->end(), _parent), _order->end());
        }
        _order->push_back(_identity);
        if (_fail)
        {
            throw std::runtime_error("module failure");
        }
        return _view;
    }

    std::vector<Volary::Core::Bind::OutputFile> emit(const Volary::Core::Bind::ModuleRun&, const Json& view) const override
    {
        return {{_identity + ".yaml", "component: " + view.at("component").get<std::string>() + "\n"}};
    }

private:
    std::string _identity;
    std::string _parent;
    std::vector<std::string>* _order;
    std::vector<std::string>* _destroyed;
    bool _fail;
    unsigned _calls = 0;
    Json _view = {{"component", "Movement"}};
};

/** @brief Supplies a requested annotation meaning without changing neutral Reflection. */
class AnnotationGenerator : public Volary::Core::Bind::IGeneratorModule
{
public:
    AnnotationGenerator(std::string identity, std::vector<std::string>& order)
        : _identity(std::move(identity)), _order(order)
    {
    }

    std::string_view name() const noexcept override
    {
        return _identity;
    }

    std::string_view parentName() const noexcept override
    {
        return "Reflect";
    }

    void registerAnnotations(Volary::Core::Bind::Annotations& annotations) const override
    {
        annotations.addDefinition({"example::label", "review::unknown", "Example::Unrecognized", {"function"},
            {Volary::Core::Bind::Annotations::ArgumentKind::String},
            [identity = _identity](const Json&, const Json& values, Volary::Core::Bind::Report&)
            {
                return values.at(0).at("value").get<std::string>() + ":" + identity;
            }});
    }

    Json buildView(Volary::Core::Bind::ModuleRun& run) override
    {
        EXPECT_FALSE(run.completedJson("Reflect")->at("reflection").at("annotations").empty());
        EXPECT_NE(run.annotations, nullptr);
        EXPECT_EQ(run.completedJson("Reflect")->at("reflection").at("annotations").dump().find("example::label"),
                  std::string::npos);
        run.annotations->facts().visitDeclarations([&](const Json& declaration)
        {
            if (const Json* label = run.annotations->find(declaration.at("id").get<std::string>(), "example::label"))
            {
                EXPECT_TRUE(label->get<std::string>().ends_with(":" + _identity));
            }
        });
        _order.push_back(_identity);
        return Json::object();
    }

private:
    std::string _identity;
    std::vector<std::string>& _order;
};

/** @brief Captures the neutral parent through both completed-product interfaces. */
class ReflectionCapture : public Volary::Core::Bind::IGeneratorModule
{
public:
    explicit ReflectionCapture(Json& captured) : _captured(captured)
    {
    }

    std::string_view name() const noexcept override
    {
        return "ReflectionCapture";
    }

    std::string_view parentName() const noexcept override
    {
        return "Reflect";
    }

    Json buildView(Volary::Core::Bind::ModuleRun& run) override
    {
        const auto* typed = run.completed<Volary::Core::Bind::Description>("Reflect");
        const Json* json = run.completedJson("Reflect");
        EXPECT_NE(typed, nullptr);
        EXPECT_NE(json, nullptr);
        if (typed != nullptr && json != nullptr)
        {
            EXPECT_EQ(typed->description(), *json);
            _captured = *json;
        }
        return Json::object();
    }

private:
    Json& _captured;
};

Json completedSelection(const Json& source, std::vector<Volary::Core::Bind::Annotations::Definition> definitions = {}) {
    class Capture final : public Volary::Core::Bind::IGeneratorModule {
    public:
        Capture(Json& facts, std::vector<Volary::Core::Bind::Annotations::Definition> definitions)
            : _facts(facts), _definitions(std::move(definitions)) {
        }

        std::string_view name() const noexcept override {
            return "SelectionCapture";
        }

        std::string_view parentName() const noexcept override {
            return "Reflect";
        }

        void registerAnnotations(Volary::Core::Bind::Annotations& annotations) const override {
            for (const auto& definition : _definitions) {
                annotations.addDefinition(definition);
            }
        }

        Json buildView(Volary::Core::Bind::ModuleRun& run) override {
            _facts = *run.completedJson("Reflect");
            return Json::object();
        }

    private:
        Json& _facts;
        std::vector<Volary::Core::Bind::Annotations::Definition> _definitions;
    };
    Json facts;
    Volary::Core::Bind::Binder::Config config;
    config.name = "selection";
    config.targets = {"SelectionCapture"};
    config.modules = {[&facts, definitions] { return std::make_unique<Capture>(facts, definitions); }};
    Json declared = source;
    Volary::Core::Bind::Report declarationReport;
    for (const auto& definition : definitions) {
        EXPECT_TRUE(Volary::Core::Bind::Annotations::addDefinition(declared, definition, "SelectionCapture", declarationReport));
    }

    const auto result = Volary::Core::Bind::Binder(config).run(declared);
    EXPECT_TRUE(result.succeeded);
    for (const auto& diagnostic : result.diagnostics) {
        EXPECT_NE(diagnostic.severity, "error") << diagnostic.message;
    }

    return facts;
}

/** @brief Records the complete phase-local context for both final contribution paths. */
class ContextGenerator : public Volary::Core::Bind::IGeneratorModule
{
public:
    explicit ContextGenerator(std::string identity) : _identity(std::move(identity))
    {
    }

    std::string_view name() const noexcept override
    {
        return _identity;
    }

    void prepareSelection(Volary::Core::Bind::ModuleRun& run) override
    {
        run.compatAliases.push_back(_identity + "Alias");
        run.library = _identity + "Library";
    }

    Json buildView(Volary::Core::Bind::ModuleRun& run) override
    {
        _context = contextOf(run);
        return Json::object();
    }

    void contributeCompat(const Volary::Core::Bind::ModuleRun& run, Json& output) const override
    {
        EXPECT_EQ(contextOf(run), _context);
        EXPECT_TRUE(run.published());
        output[_identity] = contextOf(run);
    }

    void contributeExports(const Volary::Core::Bind::ModuleRun& run, Json& output) const override
    {
        EXPECT_EQ(contextOf(run), _context);
        EXPECT_TRUE(run.published());
        output[_identity] = contextOf(run);
    }

private:
    static Json contextOf(const Volary::Core::Bind::ModuleRun& run)
    {
        const auto directory = run.setDirectory.generic_u8string();
        const std::string directoryText(directory.begin(), directory.end());
        return {{"directory", directoryText}, {"aliases", run.compatAliases},
                {"library", run.library}};
    }

    std::string _identity;
    Json _context;
};

/** @brief Exercises template admission through the existing completed-context generator. */
class TemplateGenerator : public ContextGenerator
{
public:
    TemplateGenerator(std::string identity, std::string parent, std::filesystem::path directory,
                      std::vector<Volary::Core::Bind::OutputFile> outputs = {}, Json view = Json::object())
        : ContextGenerator(std::move(identity)), _parent(std::move(parent)), _directory(std::move(directory)),
          _outputs(std::move(outputs)), _view(std::move(view))
    {
    }

    Json buildView(Volary::Core::Bind::ModuleRun& run) override
    {
        ContextGenerator::buildView(run);
        return _view;
    }

    std::string_view parentName() const noexcept override
    {
        return _parent;
    }

    bool usesTemplates() const noexcept override
    {
        return true;
    }

    std::filesystem::path templateDirectory() const override
    {
        return _directory;
    }

    std::vector<Volary::Core::Bind::OutputFile> emit(const Volary::Core::Bind::ModuleRun&, const Json&) const override
    {
        return _outputs;
    }

private:
    std::string _parent;
    std::filesystem::path _directory;
    std::vector<Volary::Core::Bind::OutputFile> _outputs;
    Json _view;
};

/** @brief Owns temporary sets for binder admission and output-order checks. */
class TemplateAdmissionTest : public testing::Test
{
protected:
    void SetUp() override
    {
        _directory =
            std::filesystem::temp_directory_path() /
            ("entropy-admission-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(_directory);
    }

    void TearDown() override
    {
        std::error_code error;
        std::filesystem::remove_all(_directory, error);
    }

    /** @brief Writes a set with a distinct output name unless a test supplies an explicit template name. */
    void writeSet(const std::string& relative, const Json& document, std::string templateName = {}) const
    {
        const auto directory = _directory / relative;
        std::filesystem::create_directories(directory);
        Json versionedDocument = document;
        versionedDocument["format_version"] = 1;
        std::ofstream set(directory / "set.jsonc", std::ios::binary);
        set << versionedDocument.dump();
        ASSERT_TRUE(set.good());
        if (templateName.empty())
        {
            templateName = relative;
            std::replace(templateName.begin(), templateName.end(), '/', '-');
            templateName += ".inja";
        }
        std::ofstream output(directory / templateName, std::ios::binary);
        output << relative;
        ASSERT_TRUE(output.good());
    }

    Volary::Core::Bind::Binder::Config config() const
    {
        Volary::Core::Bind::Binder::Config config;
        config.name = "component";
        config.moduleDir = _directory / "modules";
        config.targets = {"Second"};
        config.modules = {
            []
            {
                return std::make_unique<TemplateGenerator>("Second", "First", std::filesystem::path());
            },
            [directory = _directory / "custom-first"]
            {
                return std::make_unique<TemplateGenerator>("First", "", directory);
            }};
        return config;
    }

    std::filesystem::path _directory;
};

Volary::Core::Bind::GeneratorFactory factory(std::string name, std::string parent, std::vector<std::string>& order)
{
    return [name = std::move(name), parent = std::move(parent), &order]
    {
        return std::make_unique<TestGenerator>(name, parent, &order);
    };
}

Volary::Core::Bind::Annotations::Definition renameDefinition()
{
    return {"example::yaml_name", "entropy::field", "Example::YamlName", {"field"},
        {Volary::Core::Bind::Annotations::ArgumentKind::String},
        [](const Json&, const Json& arguments, Volary::Core::Bind::Report&) { return arguments.at(0).at("value"); }};
}

Json sourceRename(const Json& argument)
{
    return annotationNode("entropy::field", Json::array({
        Json{{"kind", "decl"}, {"id", "Example::YamlName"}, {"qualified", "Example::YamlName"},
            {"specialization", false}}, argument}));
}

/** @brief Reads facts through the scoped public hook without retaining compiler data. */
class FactExtension : public IReflectionExtension
{
public:
    explicit FactExtension(bool fail = false, std::map<std::string, size_t>* calls = nullptr)
        : _fail(fail), _calls(calls)
    {
    }

    std::string_view name() const noexcept override
    {
        return "Example";
    }

    Json extract(const clang::Decl&, const Json& described) const override
    {
        if (_calls != nullptr)
        {
            ++(*_calls)[described.at("id").get<std::string>()];
        }
        if (_fail)
        {
            throw std::runtime_error("extension failure");
        }
        return {{"name", described.at("name")}, {"from_compiler", true}};
    }

private:
    bool _fail;
    std::map<std::string, size_t>* _calls;
};

Generator::Config parseConfig()
{
    Generator::Config config;
    config.name = "component";
    config.headers = {REFLECT_EXTENSION_FIXTURE};
    config.sourceRoot = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path();
    config.arguments = {"-std=c++20"};
    config.describe = {"Movement"};
    config.resourceDir = REFLECT_EXTENSION_RESOURCES;
    return config;
}

}  // namespace

TEST(GeneratorExtensions, NeutralModulesUseDescriptionAndFreshDependencyOrderedInstances)
{
    std::vector<std::string> order;
    Volary::Core::Bind::Binder::Config config;
    config.name = "component";
    config.targets = {"Child"};
    config.modules = {factory("Child", "Parent", order), factory("Parent", "", order)};
    const Volary::Core::Bind::Binder binder(config);
    for (unsigned repeat = 0; repeat != 2; ++repeat)
    {
        const auto result = binder.run(description());
        ASSERT_TRUE(result.succeeded);
        ASSERT_EQ(result.files.size(), 6u);
        EXPECT_EQ(result.files.front().contents, "component: Movement\n");
    }
    EXPECT_EQ(order, (std::vector<std::string>{"Parent", "Child", "Parent", "Child"}));
}

TEST(GeneratorExtensions, DependentsAreDestroyedBeforeBorrowedProducersOnSuccessAndFailure)
{
    for (const bool fail : {false, true})
    {
        SCOPED_TRACE(fail);
        std::vector<std::string> order;
        std::vector<std::string> destroyed;
        Volary::Core::Bind::Binder::Config config;
        config.name = "component";
        config.targets = {"Child"};
        config.modules = {
            [&] { return std::make_unique<TestGenerator>("Child", "Parent", &order, &destroyed, fail); },
            [&] { return std::make_unique<TestGenerator>("Parent", "", &order, &destroyed); }};
        if (fail)
        {
            EXPECT_THROW((void)Volary::Core::Bind::Binder(config).run(description()), std::runtime_error);
        }
        else
        {
            EXPECT_TRUE(Volary::Core::Bind::Binder(config).run(description()).succeeded);
        }
        EXPECT_EQ(destroyed, std::vector<std::string>({"Child", "Parent"}));
    }
}

TEST(GeneratorExtensions, InvalidRegistrationsFailBeforeEmission)
{
    for (const std::string problem : {"duplicate", "missing", "cycle", "null", "builtin"})
    {
        SCOPED_TRACE(problem);
        std::vector<std::string> order;
        Volary::Core::Bind::Binder::Config config;
        config.name = "component";
        config.targets = {"Custom"};
        if (problem == "duplicate")
        {
            config.modules = {factory("Custom", "", order), factory("Custom", "", order)};
        }
        else if (problem == "missing")
        {
            config.modules = {factory("Custom", "Absent", order)};
        }
        else if (problem == "cycle")
        {
            config.modules = {factory("Custom", "Other", order), factory("Other", "Custom", order)};
        }
        else if (problem == "builtin")
        {
            config.modules = {factory("Reflect", "", order)};
        }
        else
        {
            config.modules = {Volary::Core::Bind::GeneratorFactory()};
        }
        const auto result = Volary::Core::Bind::Binder(config).run(description());
        EXPECT_FALSE(result.succeeded);
        EXPECT_TRUE(result.files.empty());
        EXPECT_TRUE(order.empty());
        EXPECT_FALSE(result.diagnostics.empty());
    }
}

TEST(GeneratorExtensions, ContributionsReceiveTheirCompletedModuleContext)
{
    Volary::Core::Bind::Binder::Config config;
    config.name = "component";
    config.moduleDir = "modules";
    config.targets = {"First", "Second"};
    config.modules = {[] { return std::make_unique<ContextGenerator>("First"); },
                      [] { return std::make_unique<ContextGenerator>("Second"); }};
    const auto result = Volary::Core::Bind::Binder(config).run(description());
    ASSERT_TRUE(result.succeeded);
    unsigned checked = 0;
    for (const auto& file : result.files)
    {
        if (file.relativePath == "component.compat.json" || file.relativePath == "component.exports.json")
        {
            const Json contribution = Json::parse(file.contents);
            for (const std::string identity : {"First", "Second"})
            {
                EXPECT_EQ(contribution.at(identity).at("directory"), "modules/" + identity + "/templates");
                EXPECT_EQ(contribution.at(identity).at("aliases"), Json::array({identity + "Alias"}));
                EXPECT_EQ(contribution.at(identity).at("library"), identity + "Library");
            }
            ++checked;
        }
    }
    EXPECT_EQ(checked, 2u);
}

TEST_F(TemplateAdmissionTest, KeepsInferredDefaultsProjectRulesAliasesAndRenderingInOrder)
{
    writeSet("custom-first", {{"view", "First"}, {"compat_aliases", {"RootAlias"}}});
    writeSet("modules/Second/templates",
             {{"view", "Second"}, {"parent", "First"}, {"compat_aliases", {"DefaultAlias"}}});
    writeSet("project-one", {{"view", "Second"}, {"compat_aliases", {"OneAlias"}}});
    writeSet("project-two", {{"view", "Second"}, {"compat_aliases", {"TwoAlias"}}});
    auto settings = config();
    settings.targets.push_back("Second");
    settings.templateSets = {_directory / "project-one", _directory / "project-two"};
    const auto result = Volary::Core::Bind::Binder(settings).run(description());
    ASSERT_TRUE(result.succeeded);
    ASSERT_EQ(result.files.size(), 8u);
    EXPECT_EQ(result.files[0].contents, "custom-first");
    EXPECT_EQ(result.files[1].contents, "modules/Second/templates");
    EXPECT_EQ(result.files[2].contents, "project-one");
    EXPECT_EQ(result.files[3].contents, "project-two");
    const Json exports = Json::parse(result.files[4].contents);
    const auto firstDirectory = (_directory / "custom-first").generic_u8string();
    const auto secondDirectory = (_directory / "modules/Second/templates").generic_u8string();
    EXPECT_EQ(exports.at("First").at("directory"), std::string(firstDirectory.begin(), firstDirectory.end()));
    EXPECT_EQ(exports.at("First").at("aliases"), Json::array({"RootAlias", "FirstAlias"}));
    EXPECT_EQ(exports.at("Second").at("directory"), std::string(secondDirectory.begin(), secondDirectory.end()));
    EXPECT_EQ(exports.at("Second").at("aliases"), Json::array({"DefaultAlias", "OneAlias", "TwoAlias", "SecondAlias"}));

    std::filesystem::rename(_directory / "project-one/project-one.inja", _directory / "project-one/custom-first.inja");
    const auto collision = Volary::Core::Bind::Binder(settings).run(description());
    EXPECT_FALSE(collision.succeeded);
    EXPECT_TRUE(collision.files.empty());
    ASSERT_EQ(collision.diagnostics.size(), 1u);
    EXPECT_EQ(collision.diagnostics[0].message, "two outputs named 'component.custom-first'");
}

TEST_F(TemplateAdmissionTest, RenderDependenciesFollowIncludesExtendsAndSyntaxCheckedFiles)
{
    writeSet("root", {{"view", "First"}});
    const std::map<std::filesystem::path, std::u8string> sources = {
        {"root/root.inja", u8"{% extends \"../\u5171\u4eab/base.txt\" %}{% block body %}"
                             u8"{% include \"../\u5171\u4eab/first.txt\" %}{% include \"../other/first.txt\" %}{% endblock %}"},
        {std::filesystem::path(u8"\u5171\u4eab/base.txt"), u8"prefix{% block body %}base{% endblock %}suffix"},
        {std::filesystem::path(u8"\u5171\u4eab/first.txt"), u8"first{% include \"nested/\u53f6;name.txt\" %}"},
        {std::filesystem::path(u8"\u5171\u4eab/nested/\u53f6;name.txt"), u8"leaf"},
        {"other/first.txt", u8"second"},
        {"root/checked/unused.inja", u8"checked"}
    };

    for (const auto& [relative, contents] : sources) {
        const auto filename = _directory / relative;
        std::filesystem::create_directories(filename.parent_path());
        std::ofstream(filename, std::ios::binary) << std::string(contents.begin(), contents.end());
    }

    std::ofstream(_directory / "root/unread.txt") << "unread";
    auto settings = config();
    settings.targets.clear();
    settings.templateSets = {_directory / "root"};
    settings.modules = {[directory = _directory / "root"] {
        return std::make_unique<TemplateGenerator>("First", "", directory);
    }};
    const auto result = Volary::Core::Bind::Binder(settings).run(description());

    for (const auto& diagnostic : result.diagnostics) {
        EXPECT_NE(diagnostic.severity, "error") << diagnostic.message;
    }

    ASSERT_TRUE(result.succeeded);
    EXPECT_EQ(result.files.front().contents, "prefixfirstleafsecondsuffix");
    ASSERT_EQ(result.files.back().relativePath, "component.render.d");
    const std::string prefix = "# entropy-reflect-dependencies ";
    ASSERT_TRUE(result.files.back().contents.starts_with(prefix));
    const auto dependencies = Json::parse(result.files.back().contents.substr(prefix.size())).get<std::set<std::string>>();
    std::set<std::string> expected;

    for (const auto& [relative, contents] : sources) {
        auto observed = _directory / relative;

        if (*relative.begin() != "root") {
            observed = _directory / "root/.." / relative;
        }

        const auto encoded = std::filesystem::absolute(observed).generic_u8string();
        expected.emplace(encoded.begin(), encoded.end());
    }

    EXPECT_EQ(dependencies, expected);
}

TEST_F(TemplateAdmissionTest, TemplateWarningsReachTheReportWithoutChangingOutput) {
    const Json view = {{"source_location", {{"file", "component.h"}, {"line", 37}}}};
    const auto writeTemplates = [this](const std::string& relative, const std::string& rootCall,
                                       const std::string& partialCall, const std::string& checkedCall) {
        writeSet(relative, {{"view", "First"}}, "root.inja");
        const std::map<std::filesystem::path, std::string> sources = {
            {"root.inja", "top\n" + rootCall + "{% include \"parts/part.txt\" %}\nend\n"},
            {"parts/part.txt", partialCall + "partial\n"},
            {"checked/unused.inja", "checked\n" + checkedCall}
        };

        for (const auto& [name, contents] : sources) {
            const auto filename = _directory / relative / name;
            std::filesystem::create_directories(filename.parent_path());
            std::ofstream(filename, std::ios::binary) << contents;
        }
    };

    const auto runSet = [this, &view](const std::string& relative) {
        auto settings = config();
        settings.targets.clear();
        settings.templateSets = {_directory / relative};
        settings.modules = {[directory = _directory / relative, view] {
            return std::make_unique<TemplateGenerator>("First", "", directory,
                std::vector<Volary::Core::Bind::OutputFile>{}, view);
        }};
        return Volary::Core::Bind::Binder(settings).run(description());
    };

    const auto messagesOf = [](const Volary::Core::Bind::Binder::Result& result, const std::string& severity) {
        std::vector<std::string> messages;

        for (const auto& diagnostic : result.diagnostics) {
            if (diagnostic.severity == severity) {
                messages.push_back(diagnostic.message);
            }
        }

        return messages;
    };

    writeTemplates("root", "{% set reported = warning(source_location, \"top-level note\") %}\n",
                   "{% set reported = warning(\"partial note\") %}\n",
                   "{% set reported = warning(\"unused note\") %}\n");

    const auto warned = runSet("root");
    ASSERT_TRUE(warned.succeeded);

    std::vector<Volary::Core::Bind::OutputFile> direct;
    EXPECT_NO_THROW(direct = Volary::Core::Bind::Renderer().renderSet(_directory / "root", view, "component"));

    writeTemplates("root", "", "", "");
    const auto plain = runSet("root");
    ASSERT_TRUE(plain.succeeded);
    ASSERT_EQ(warned.files.size(), plain.files.size());

    for (size_t index = 0; index < warned.files.size(); ++index) {
        EXPECT_EQ(warned.files[index].relativePath, plain.files[index].relativePath);
        EXPECT_EQ(warned.files[index].contents, plain.files[index].contents) << warned.files[index].relativePath;
    }

    ASSERT_FALSE(direct.empty());
    ASSERT_LE(direct.size(), plain.files.size());

    for (size_t index = 0; index < direct.size(); ++index) {
        EXPECT_EQ(direct[index].relativePath, plain.files[index].relativePath);
        EXPECT_EQ(direct[index].contents, plain.files[index].contents) << direct[index].relativePath;
    }

    EXPECT_TRUE(messagesOf(warned, "error").empty());
    EXPECT_TRUE(messagesOf(plain, "warning").empty());

    const auto warnings = messagesOf(warned, "warning");
    const auto setText = (_directory / "root").generic_u8string();
    const std::string setPrefix(setText.begin(), setText.end());
    ASSERT_EQ(warnings.size(), 2u);
    EXPECT_TRUE(warnings[0].starts_with(setPrefix)) << warnings[0];
    EXPECT_TRUE(warnings[0].ends_with(": top-level note")) << warnings[0];
    EXPECT_TRUE(warnings[1].starts_with(setPrefix)) << warnings[1];
    EXPECT_TRUE(warnings[1].ends_with(": partial note")) << warnings[1];
    const auto located = std::find_if(warned.diagnostics.begin(), warned.diagnostics.end(),
        [](const auto& diagnostic) {
            return diagnostic.severity == "warning" && diagnostic.message.ends_with(": top-level note");
        });
    ASSERT_NE(located, warned.diagnostics.end());
    EXPECT_EQ(located->file, "component.h");
    EXPECT_EQ(located->line, 37u);

    writeTemplates("bad", "{% set reported = warning(1) %}\n", "", "");
    const auto bad = runSet("bad");
    EXPECT_FALSE(bad.succeeded);
    const auto badErrors = messagesOf(bad, "error");
    ASSERT_FALSE(badErrors.empty());
    EXPECT_NE(badErrors.front().find("root.inja"), std::string::npos) << badErrors.front();
}

TEST_F(TemplateAdmissionTest, ReflectionDependencyRetainsReportPolicyWithoutRenderingTables)
{
    writeSet("modules/Reflect/templates", {{"view", "Reflect"}, {"compat_aliases", {"PortableAlias"}}});
    writeSet("child", {{"view", "Child"}, {"parent", "Reflect"}});
    auto settings = config();
    settings.targets = {"Child"};
    settings.modules = {[directory = _directory / "child"]
        {
            return std::make_unique<TemplateGenerator>("Child", "Reflect", directory);
        }};
    Json document = description();
    const Json integer = builtinType("int");
    Json aliasType = typeNode("alias", "PortableAlias");
    aliasType["id"] = "PortableAlias";
    aliasType["qualified"] = "PortableAlias";
    aliasType["using"] = true;
    aliasType["args"] = nullptr;
    aliasType["target"] = integer;
    document["declarations"].push_back(aliasNode("PortableAlias", "PortableAlias", integer));
    Json readFunction = functionNode("read", "read", Json::array(), aliasType);
    readFunction["selected_by"] = Json::array({"describe"});
    document["declarations"].push_back(readFunction);
    const auto dependent = Volary::Core::Bind::Binder(settings).run(document);
    for (const auto& diagnostic : dependent.diagnostics)
    {
        EXPECT_NE(diagnostic.severity, "error") << diagnostic.message;
    }
    ASSERT_TRUE(dependent.succeeded);
    ASSERT_EQ(dependent.files.size(), 5u);
    EXPECT_EQ(dependent.files[0].contents, "child");
    const Json compatibility = Json::parse(dependent.files[2].contents);
    EXPECT_EQ(compatibility.at("functions")[0].at("canonical_return"), "PortableAlias");

    settings.targets.push_back("Reflect");
    const auto explicitTables = Volary::Core::Bind::Binder(settings).run(document);
    ASSERT_TRUE(explicitTables.succeeded);
    ASSERT_EQ(explicitTables.files.size(), 6u);
    EXPECT_EQ(explicitTables.files[0].contents, "modules/Reflect/templates");
    EXPECT_EQ(explicitTables.files[1].contents, "child");
    EXPECT_EQ(Json::parse(explicitTables.files[3].contents), compatibility);

    // Built-in alias policy is independent of optional project alias additions.
    Json& alias = document["declarations"][document["declarations"].size() - 2];
    alias["id"] = "std::int32_t";
    alias["qualified"] = "std::int32_t";
    document["declarations"].back()["return"]["id"] = "std::int32_t";
    document["declarations"].back()["return"]["qualified"] = "std::int32_t";
    settings.targets = {"Child"};
    const auto withResources = Volary::Core::Bind::Binder(settings).run(document);
    ASSERT_TRUE(withResources.succeeded);
    writeSet("modules/Reflect/templates", {{"view", "Reflect"}});
    const auto withoutPolicy = Volary::Core::Bind::Binder(settings).run(document);
    ASSERT_TRUE(withoutPolicy.succeeded);
    EXPECT_EQ(Json::parse(withResources.files[2].contents), Json::parse(withoutPolicy.files[2].contents));

    // A library consumer of completed facts need not install native table templates.
    settings.moduleDir = _directory / "no-resources";
    const auto withoutResources = Volary::Core::Bind::Binder(settings).run(document);
    ASSERT_TRUE(withoutResources.succeeded);
    EXPECT_EQ(Json::parse(withResources.files[2].contents), Json::parse(withoutResources.files[2].contents));
}

TEST_F(TemplateAdmissionTest, ProjectSetsMayOmitParentsWhileDefaultsMustNameThem)
{
    writeSet("custom-first", {{"view", "First"}});
    writeSet("modules/Second/templates", {{"view", "Second"}});
    auto settings = config();
    const auto rejected = Volary::Core::Bind::Binder(settings).run(description());
    ASSERT_FALSE(rejected.succeeded);
    ASSERT_EQ(rejected.diagnostics.size(), 1u);
    EXPECT_NE(rejected.diagnostics[0].message.find("names parent ''"), std::string::npos);

    settings.targets.clear();
    settings.templateSets = {settings.moduleDir / "Second" / "templates"};
    const auto accepted = Volary::Core::Bind::Binder(settings).run(description());
    EXPECT_TRUE(accepted.succeeded);
}

TEST_F(TemplateAdmissionTest, InferredDefaultsMustSelectTheirOwner)
{
    writeSet("custom-first", {{"view", "Second"}, {"parent", "First"}});
    writeSet("modules/Second/templates", {{"view", "Second"}, {"parent", "First"}});
    const auto result = Volary::Core::Bind::Binder(config()).run(description());
    ASSERT_FALSE(result.succeeded);
    EXPECT_TRUE(result.files.empty());
    ASSERT_EQ(result.diagnostics.size(), 1u);
    EXPECT_NE(result.diagnostics[0].message.find("must select its owning module 'First'"), std::string::npos);
}

TEST_F(TemplateAdmissionTest, RequestedDefaultsMustSelectTheirOwner)
{
    writeSet("custom-first", {{"view", "First"}});
    writeSet("modules/Second/templates", {{"view", "First"}});
    const auto result = Volary::Core::Bind::Binder(config()).run(description());
    ASSERT_FALSE(result.succeeded);
    EXPECT_TRUE(result.files.empty());
    ASSERT_EQ(result.diagnostics.size(), 1u);
    EXPECT_NE(result.diagnostics[0].message.find("must select its owning module 'Second'"), std::string::npos);
}

TEST_F(TemplateAdmissionTest, RenderingFailureDiscardsEarlierOutputsAndRetainsTemplateContext)
{
    writeSet("custom-first", {{"view", "First"}});
    writeSet("modules/Second/templates", {{"view", "Second"}, {"parent", "First"}}, "output.inja");
    const auto broken = _directory / "modules/Second/templates/output.inja";
    {
        std::ofstream stream(broken);
        stream << "{{ missing.member }}";
    }
    Volary::Core::Bind::Binder::Result result;
    ASSERT_NO_THROW(result = Volary::Core::Bind::Binder(config()).run(description()));
    EXPECT_FALSE(result.succeeded);
    EXPECT_TRUE(result.files.empty());
    ASSERT_EQ(result.diagnostics.size(), 1u);
    const auto sourceFile = (_directory / "modules/Second/templates/set.jsonc").generic_u8string();
    EXPECT_EQ(result.diagnostics[0].file, std::string(sourceFile.begin(), sourceFile.end()));
    EXPECT_NE(result.diagnostics[0].message.find("output.inja"), std::string::npos);
    EXPECT_NE(result.diagnostics[0].message.find("Second"), std::string::npos);
}

TEST(GeneratorExtensions, AllModuleProductsAndReportsHaveDeterministicSiblingOrder)
{
    Volary::Core::Bind::Binder::Config settings;
    settings.name = "component";
    settings.targets = {"Second", "First"};
    settings.modules = {[] { return std::make_unique<ContextGenerator>("Second"); },
                        [] { return std::make_unique<ContextGenerator>("First"); }};
    const auto first = Volary::Core::Bind::Binder(settings).run(description());
    ASSERT_TRUE(first.succeeded);
    std::reverse(settings.modules.begin(), settings.modules.end());
    std::reverse(settings.targets.begin(), settings.targets.end());
    const auto second = Volary::Core::Bind::Binder(settings).run(description());
    ASSERT_TRUE(second.succeeded);
    ASSERT_EQ(first.files.size(), second.files.size());
    for (size_t index = 0; index < first.files.size(); ++index)
    {
        EXPECT_EQ(first.files[index].relativePath, second.files[index].relativePath);
        EXPECT_EQ(first.files[index].contents, second.files[index].contents);
    }
}

TEST(GeneratorExtensions, DuplicateAndConflictingOutputBundlesFailBeforePublication)
{
    class OutputGenerator final : public Volary::Core::Bind::IGeneratorModule
    {
    public:
        explicit OutputGenerator(std::vector<Volary::Core::Bind::OutputFile> outputs) : _outputs(std::move(outputs))
        {
        }
        std::string_view name() const noexcept override
        {
            return "Outputs";
        }
        Json buildView(Volary::Core::Bind::ModuleRun&) override
        {
            return Json::object();
        }
        std::vector<Volary::Core::Bind::OutputFile> emit(const Volary::Core::Bind::ModuleRun&, const Json&) const override
        {
            return _outputs;
        }
    private:
        std::vector<Volary::Core::Bind::OutputFile> _outputs;
    };
    for (const std::vector<Volary::Core::Bind::OutputFile> outputs : {
        std::vector<Volary::Core::Bind::OutputFile>{{"same.txt", "first"}, {"sub/../same.txt", "second"}},
        std::vector<Volary::Core::Bind::OutputFile>{{"same.txt", "first"}, {"same.txt/child", "second"}},
        std::vector<Volary::Core::Bind::OutputFile>{{"fixture.exports.json", "collision"}}})
    {
        Volary::Core::Bind::Binder::Config config;
        config.name = "fixture";
        config.targets = {"Outputs"};
        config.modules = {[outputs] { return std::make_unique<OutputGenerator>(outputs); }};
        const auto generated = Volary::Core::Bind::Binder(config).run(description());
        EXPECT_FALSE(generated.succeeded);
        EXPECT_TRUE(generated.files.empty());
        EXPECT_FALSE(generated.diagnostics.empty());
    }
}

TEST_F(TemplateAdmissionTest, UnicodeOutputCollisionChecksPreserveEmittedAndTemplatePaths) {
    size_t stemOrdinal = 0;
    for (const std::u8string stem : {u8"single", u8"\u7ec4", u8"\u540d"}) {
        const std::string stemText(stem.begin(), stem.end());
        SCOPED_TRACE(stemText);
        const std::string directoryName = "stems-" + std::to_string(stemOrdinal++);
        writeSet(directoryName, {{"view", "Outputs"}}, "empty.inja");
        const auto directory = _directory / directoryName;
        std::ofstream(directory / std::filesystem::path(stem + u8".inja")) << "template content";
        const std::string templateOutput = "component." + stemText;
        const std::string emittedOutput = "emitted." + stemText;
        Volary::Core::Bind::Binder::Config settings;
        settings.name = "component";
        settings.templateSets = {directory};

        for (const std::string& outputName : {std::string("emitted.txt"), emittedOutput}) {
            settings.modules = {[outputName] {
                return std::make_unique<TemplateGenerator>("Outputs", "", std::filesystem::path(),
                    std::vector<Volary::Core::Bind::OutputFile>{{outputName, "emitted content"}});
            }};
            const auto generated = Volary::Core::Bind::Binder(settings).run(description());
            ASSERT_TRUE(generated.succeeded);
            for (const auto& expected : std::vector<Volary::Core::Bind::OutputFile>{
                {templateOutput, "template content"},
                {outputName, "emitted content"}
            }) {
                const auto found = std::find_if(generated.files.begin(), generated.files.end(), [&expected](const auto& file) {
                    return file.relativePath == expected.relativePath;
                });
                ASSERT_NE(found, generated.files.end());
                EXPECT_EQ(found->contents, expected.contents);
            }
        }

        for (const bool fallback : {true, false}) {
            settings.modules = {[templateOutput, fallback] {
                return std::make_unique<TemplateGenerator>("Outputs", "", std::filesystem::path(),
                    std::vector<Volary::Core::Bind::OutputFile>{{"sub/../" + templateOutput, "emitted content", fallback}});
            }};
            const auto generated = Volary::Core::Bind::Binder(settings).run(description());
            EXPECT_EQ(generated.succeeded, fallback);
            if (fallback) {
                const auto found = std::find_if(generated.files.begin(), generated.files.end(), [&templateOutput](const auto& file) {
                    return file.relativePath == templateOutput;
                });
                ASSERT_NE(found, generated.files.end());
                EXPECT_EQ(found->contents, "template content");
                EXPECT_EQ(std::count_if(generated.files.begin(), generated.files.end(), [&templateOutput](const auto& file) {
                    return std::filesystem::u8path(file.relativePath).lexically_normal() == std::filesystem::u8path(templateOutput);
                }), 1);
            } else {
                EXPECT_TRUE(generated.files.empty());
                ASSERT_EQ(generated.diagnostics.size(), 1u);
                EXPECT_EQ(generated.diagnostics[0].message, "module 'Outputs' owns output 'sub/../" + templateOutput +
                    "'; a template set cannot replace its producer-owned implementation");
            }
        }

        settings.modules = {[emittedOutput] {
            return std::make_unique<TemplateGenerator>("Outputs", "", std::filesystem::path(),
                std::vector<Volary::Core::Bind::OutputFile>{
                    {emittedOutput, "first"},
                    {"sub/../" + emittedOutput, "second"}
                });
        }};
        const auto duplicate = Volary::Core::Bind::Binder(settings).run(description());
        EXPECT_FALSE(duplicate.succeeded);
        EXPECT_TRUE(duplicate.files.empty());
        ASSERT_EQ(duplicate.diagnostics.size(), 1u);
        EXPECT_EQ(duplicate.diagnostics[0].message,
            "module 'Outputs' emits output 'sub/../" + emittedOutput + "' more than once");
    }
}

TEST_F(TemplateAdmissionTest, RequiredFallbacksYieldOnlyToTheirOwnSelectedPresentation)
{
    writeSet("notes", {{"view", "Outputs"}}, "notes.inja");
    writeSet("header", {{"view", "Outputs"}}, "h.inja");
    writeSet("implementation", {{"view", "Outputs"}}, "cpp.inja");
    const std::vector<Volary::Core::Bind::OutputFile> files{{"component.h", "fallback", true},
                                              {"component.cpp", "implementation"}};
    for (const bool customHeader : {false, true})
    {
        SCOPED_TRACE(customHeader);
        Volary::Core::Bind::Binder::Config settings;
        settings.name = "component";
        settings.templateSets = {_directory / "notes"};
        if (customHeader)
        {
            settings.templateSets.push_back(_directory / "header");
        }
        settings.modules = {[files]
        {
            return std::make_unique<TemplateGenerator>("Outputs", "", std::filesystem::path(), files);
        }};
        const auto generated = Volary::Core::Bind::Binder(settings).run(description());
        ASSERT_TRUE(generated.succeeded);
        const auto header = std::find_if(generated.files.begin(), generated.files.end(), [](const Volary::Core::Bind::OutputFile& file)
        {
            return file.relativePath == "component.h";
        });
        ASSERT_NE(header, generated.files.end());
        EXPECT_EQ(header->contents, customHeader ? "header" : "fallback");

        auto duplicates = files;
        duplicates.push_back({"sub/../component.h", "competing fallback", true});
        settings.modules = {[duplicates]
        {
            return std::make_unique<TemplateGenerator>("Outputs", "", std::filesystem::path(), duplicates);
        }};
        EXPECT_FALSE(Volary::Core::Bind::Binder(settings).run(description()).succeeded);

        settings.modules = {[files]
        {
            return std::make_unique<TemplateGenerator>("Outputs", "", std::filesystem::path(), files);
        }};
        settings.templateSets.push_back(_directory / "implementation");
        EXPECT_FALSE(Volary::Core::Bind::Binder(settings).run(description()).succeeded);
    }

    // Fallback is a module-local presentation choice, never a cross-module
    // replacement rule. Both competing fallbacks and foreign explicit files fail.
    for (const bool firstFallback : {false, true})
    {
        for (const bool secondFallback : {false, true})
        {
            SCOPED_TRACE(firstFallback);
            SCOPED_TRACE(secondFallback);
            writeSet("first", {{"view", "First"}});
            writeSet("second", {{"view", "Second"}});
            Volary::Core::Bind::Binder::Config settings;
            settings.name = "component";
            settings.templateSets = {_directory / "first", _directory / "second"};
            settings.modules = {[firstFallback]
            {
                return std::make_unique<TemplateGenerator>("First", "", std::filesystem::path(),
                    std::vector<Volary::Core::Bind::OutputFile>{{"component.h", "first", firstFallback}});
            }, [secondFallback]
            {
                return std::make_unique<TemplateGenerator>("Second", "", std::filesystem::path(),
                    std::vector<Volary::Core::Bind::OutputFile>{{"component.h", "second", secondFallback}});
            }};
            const auto generated = Volary::Core::Bind::Binder(settings).run(description());
            EXPECT_FALSE(generated.succeeded);
            EXPECT_TRUE(generated.files.empty());
        }
    }
}

TEST(GeneratorAnnotations, SourceAndProgrammaticValuesShareValidationAndSurviveReload)
{
    Json document = description();
    const Json value = stringValue("movementSpeed");
    document["declarations"][0]["fields"][0]["annotations"] = Json::array({sourceRename(value)});
    Volary::Core::Bind::Report report;
    ASSERT_TRUE(Volary::Core::Bind::Annotations::add(document, "Movement::speed", "example::yaml_name",
                                      Json::array({value}), "Example", report));
    const Json reloaded = Json::parse(document.dump());
    const Volary::Core::Bind::Description index(reloaded);
    Volary::Core::Bind::Annotations annotations(index, report);
    ASSERT_TRUE(annotations.addDefinition(renameDefinition()));
    ASSERT_TRUE(annotations.resolve());
    ASSERT_NE(annotations.find("Movement::speed", "example::yaml_name"), nullptr);
    EXPECT_EQ(*annotations.find("Movement::speed", "example::yaml_name"), "movementSpeed");
    ASSERT_NE(annotations.provenance("Movement::speed", "example::yaml_name"), nullptr);
    EXPECT_EQ(annotations.provenance("Movement::speed", "example::yaml_name")->size(), 2u);
    EXPECT_EQ(reloaded["declarations"][0]["fields"][0]["annotations"][0], sourceRename(value));
}

TEST(GeneratorAnnotations, UnknownSemanticNamesFailWhileRawAnnotationsAndProviderFactsSurvive)
{
    Json document = description();
    document["declarations"][0]["annotations"] = Json::array({annotationNode("unregistered::raw", Json::array())});
    Volary::Core::Bind::Report report;
    ASSERT_TRUE(Volary::Core::Bind::Annotations::add(document, "Movement::speed", "example::misspelled",
                                     Json::array(), "fixture", report));
    document["extensions"]["facts"]["unregistered-provider"] = Json{
        {"provenance", "clang"}, {"declarations", {{"Movement", {{"arbitrary", "payload"}}}}}};
    ASSERT_TRUE(Volary::Core::Bind::Description::validate(document, report));
    const Volary::Core::Bind::Description index(document);
    Volary::Core::Bind::Annotations annotations(index, report);
    EXPECT_FALSE(annotations.resolve());
    ASSERT_EQ(report.diagnostics().size(), 1u);
    EXPECT_NE(report.diagnostics()[0].message.find("example::misspelled"), std::string::npos);
    document["extensions"]["annotations"].clear();
    Volary::Core::Bind::Report rawReport;
    const Volary::Core::Bind::Description rawIndex(document);
    Volary::Core::Bind::Annotations rawAnnotations(rawIndex, rawReport);
    EXPECT_TRUE(rawAnnotations.resolve());
    EXPECT_EQ(rawIndex.description().at("extensions").at("facts").at("unregistered-provider")
                  .at("declarations").at("Movement").at("arbitrary"),
              "payload");
    EXPECT_EQ(rawIndex.description().at("declarations")[0].at("annotations")[0].at("name"), "unregistered::raw");
}

TEST(GeneratorAnnotations, ProgrammaticOnlyMeaningsRemainIndependentOfSourceSyntax)
{
    Json document = description();
    const Json value = stringValue("movementSpeed");
    Volary::Core::Bind::Report report;
    for (const std::string name : {"example::yaml_name", "example::display_name"})
    {
        ASSERT_TRUE(Volary::Core::Bind::Annotations::add(document, "Movement::speed", name,
                                          Json::array({value}), "Example", report));
    }
    const Json raw{{"name", ""}, {"args", Json::array({Json{{"value", stringValue("raw")}}})}};
    document["declarations"][0]["fields"][0]["annotations"] = Json::array({raw});
    const Volary::Core::Bind::Description index(document);
    Volary::Core::Bind::Annotations annotations(index, report);
    for (const std::string name : {"example::yaml_name", "example::display_name"})
    {
        auto definition = renameDefinition();
        definition.name = name;
        definition.marker.clear();
        definition.tag.clear();
        ASSERT_TRUE(annotations.addDefinition(std::move(definition)));
    }
    ASSERT_TRUE(annotations.resolve());
    for (const std::string name : {"example::yaml_name", "example::display_name"})
    {
        ASSERT_NE(annotations.find("Movement::speed", name), nullptr);
        EXPECT_EQ(*annotations.find("Movement::speed", name), "movementSpeed");
        ASSERT_NE(annotations.provenance("Movement::speed", name), nullptr);
        EXPECT_EQ(annotations.provenance("Movement::speed", name)->size(), 1u);
    }
    EXPECT_EQ(annotations.bindingMarker(raw), (Json{{"name", ""}, {"args", Json::array()}}));
    auto duplicate = renameDefinition();
    duplicate.marker.clear();
    duplicate.tag.clear();
    EXPECT_FALSE(annotations.addDefinition(std::move(duplicate)));
}

TEST(GeneratorAnnotations, ProgrammaticOnlyDefinitionsRetainArgumentAndTargetValidation)
{
    for (const std::string problem : {"type", "arity", "target", "conflict"})
    {
        SCOPED_TRACE(problem);
        Json document = description();
        Volary::Core::Bind::Report report;
        Json arguments = Json::array({stringValue("movementSpeed")});
        if (problem == "type")
        {
            arguments[0] = Json{{"kind", "bool"}, {"value", false}};
        }
        else if (problem == "arity")
        {
            arguments.clear();
        }
        ASSERT_TRUE(Volary::Core::Bind::Annotations::add(document, problem == "target" ? "Movement" : "Movement::speed",
                                          "example::yaml_name", arguments, "Example", report));
        if (problem == "conflict")
        {
            ASSERT_TRUE(Volary::Core::Bind::Annotations::add(document, "Movement::speed", "example::yaml_name",
                Json::array({stringValue("different")}), "Example", report));
        }
        const Volary::Core::Bind::Description index(document);
        Volary::Core::Bind::Annotations annotations(index, report);
        auto definition = renameDefinition();
        definition.marker.clear();
        definition.tag.clear();
        ASSERT_TRUE(annotations.addDefinition(std::move(definition)));
        EXPECT_FALSE(annotations.resolve());
        EXPECT_TRUE(report.failed());
    }
    for (const std::string problem : {"tag", "role", "composite"})
    {
        SCOPED_TRACE(problem);
        const Json document = description();
        const Volary::Core::Bind::Description index(document);
        Volary::Core::Bind::Report report;
        Volary::Core::Bind::Annotations annotations(index, report);
        auto definition = renameDefinition();
        definition.marker.clear();
        if (problem != "tag")
        {
            definition.tag.clear();
        }
        definition.role = problem == "role" ? "Example.Role" : "";
        definition.composite = problem == "composite";
        EXPECT_FALSE(annotations.addDefinition(std::move(definition)));
        EXPECT_TRUE(report.failed());
    }
}

TEST(GeneratorAnnotations, BindingMeaningsUseQualifiedIdentityAndTheSameProgrammaticInterpreter)
{
    const Json operands = Json::array({Json{{"kind", "decl"}, {"id", "EntropyEngine::Core::transfer"}, {"qualified", "EntropyEngine::Core::transfer"}},
                                      stringValue("payload")});
    Json document = description();
    document["inputs"]["select"] = Json::array({"entropy::function"});
    Json consume = functionNode("function:consume", "consume", Json::array({parameterNode("payload", builtinType("int"))}));
    consume["annotations"] = Json::array({annotationNode("entropy::function", operands)});
    document["declarations"].push_back(consume);
    Volary::Core::Bind::Report sourceReport;
    const Volary::Core::Bind::Description sourceIndex(document);
    Volary::Core::Bind::Annotations source(sourceIndex, sourceReport);
    ASSERT_TRUE(source.resolve());
    const Json* sourceValue = source.find("function:consume", "Reflection.Marker.entropy::function");
    ASSERT_NE(sourceValue, nullptr);
    EXPECT_EQ(*sourceValue, operands);

    Json programmatic = document;
    programmatic["declarations"].back()["annotations"] = Json::array();
    Volary::Core::Bind::Report addedReport;
    ASSERT_TRUE(Volary::Core::Bind::Annotations::add(programmatic, "function:consume", "Reflection.Marker.entropy::function",
                                     operands, "test", addedReport));
    const Volary::Core::Bind::Description addedIndex(programmatic);
    Volary::Core::Bind::Annotations added(addedIndex, addedReport);
    ASSERT_TRUE(added.resolve());
    ASSERT_NE(added.find("function:consume", "Reflection.Marker.entropy::function"), nullptr);
    EXPECT_EQ(*added.find("function:consume", "Reflection.Marker.entropy::function"), *sourceValue);

    for (const bool includeQualified : {false, true})
    {
        for (const bool includeSpecialization : {false, true})
        {
            SCOPED_TRACE(includeQualified);
            SCOPED_TRACE(includeSpecialization);
            Json sparse = document;
            sparse["declarations"].back()["annotations"] = Json::array();
            Json arguments = operands;
            if (!includeQualified)
            {
                arguments[0].erase("qualified");
            }
            if (includeSpecialization)
            {
                arguments[0]["specialization"] = false;
            }
            Volary::Core::Bind::Report sparseReport;
            ASSERT_TRUE(Volary::Core::Bind::Annotations::add(sparse, "function:consume", "Reflection.Marker.entropy::function",
                                              arguments, "test", sparseReport));
            const Volary::Core::Bind::Description sparseIndex(sparse);
            Volary::Core::Bind::Annotations sparseAnnotations(sparseIndex, sparseReport);
            ASSERT_TRUE(sparseAnnotations.resolve());
            const Json* projected = sparseAnnotations.find("function:consume", "Reflection.Marker.entropy::function");
            ASSERT_NE(projected, nullptr);
            EXPECT_EQ(projected->at(0).at("id"), operands[0].at("id"));
        }
    }

    Json unrelated = document;
    unrelated["declarations"].back()["annotations"][0]["args"][0]["value"]["id"] = "serde::transfer";
    Volary::Core::Bind::Report unrelatedReport;
    const Volary::Core::Bind::Description unrelatedIndex(unrelated);
    Volary::Core::Bind::Annotations unrelatedAnnotations(unrelatedIndex, unrelatedReport);
    ASSERT_TRUE(unrelatedAnnotations.resolve());
    const Json* unrelatedValue = unrelatedAnnotations.find("function:consume", "Reflection.Marker.entropy::function");
    ASSERT_NE(unrelatedValue, nullptr);
    EXPECT_EQ(unrelatedValue->at(0).at("id"), "serde::transfer");
    EXPECT_EQ(unrelatedValue->at(0).at("qualified"), "serde::transfer");
    EXPECT_EQ(unrelatedIndex.description(), unrelated);
}

TEST(GeneratorAnnotations, OnlyRequestedDefinitionsInterpretTheCompletedNeutralProduct)
{
    auto settings = parseConfig();
    settings.select = {"review::unknown"};
    settings.prefix = "Test";
    settings.moduleDir = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path().parent_path().parent_path() /
                         "tools/entropy-reflect/modules";
    settings.targets = {"ReflectionCapture"};
    std::vector<std::string> order;
    Json captured;
    settings.modules = {[&order] { return std::make_unique<AnnotationGenerator>("Labels", order); },
                        [&captured] { return std::make_unique<ReflectionCapture>(captured); }};
    const auto described = Generator(settings).describe();
    ASSERT_TRUE(described.succeeded);

    const auto inactive = Generator(settings).generate(described.description);
    for (const auto& diagnostic : inactive.diagnostics)
    {
        EXPECT_NE(diagnostic.severity, "error") << diagnostic.message;
    }
    ASSERT_TRUE(inactive.succeeded);
    EXPECT_TRUE(order.empty());
    const Json neutral = captured;
    const auto checkPersistedProducts = [&](const auto& result, bool hasC)
    {
        const auto output = std::find_if(result.files.begin(), result.files.end(), [](const auto& file)
        {
            return file.relativePath.ends_with(".bound.json");
        });
        ASSERT_NE(output, result.files.end());
        const Json saved = Json::parse(output->contents);
        EXPECT_EQ(saved.at("products").at("Reflect"), captured);
        EXPECT_EQ(saved.at("products").contains("C"), hasC);
        EXPECT_FALSE(saved.at("products").contains("ReflectionCapture"));
        // Completed facts persist even when no native accessor tables were requested.
        EXPECT_TRUE(saved.at("views").at("Reflect").empty());
    };
    checkPersistedProducts(inactive, false);

    settings.targets.push_back("Labels");
    const auto active = Generator(settings).generate(described.description);
    ASSERT_TRUE(active.succeeded);
    EXPECT_EQ(order, std::vector<std::string>({"Labels"}));
    EXPECT_EQ(captured, neutral);
    checkPersistedProducts(active, false);
    Json replay = described.description;
    const Volary::Core::Bind::Description index(replay);
    Volary::Core::Bind::Report report;
    std::string target;
    index.visitDeclarations([&](const Json& declaration)
    {
        if (declaration.value("qualified", std::string()) == "unregistered")
        {
            target = declaration.at("id").get<std::string>();
        }
    });
    ASSERT_FALSE(target.empty());
    ASSERT_TRUE(Volary::Core::Bind::Annotations::add(replay, target, "example::label",
        Json::array({stringValue("preserved")}), "Labels", report));
    settings.targets = {"ReflectionCapture"};
    settings.modules = {[&captured] { return std::make_unique<ReflectionCapture>(captured); }};
    ASSERT_TRUE(Generator(settings).generate(replay).succeeded);
    EXPECT_EQ(captured.at("extensions"), replay.at("extensions"));

    settings.modules.push_back([&order] { return std::make_unique<AnnotationGenerator>("Labels", order); });
    settings.modules.push_back([&order] { return std::make_unique<AnnotationGenerator>("OtherLabels", order); });
    ASSERT_TRUE(Generator(settings).generate(replay).succeeded);
    settings.targets = {"Labels", "OtherLabels"};
    const auto duplicate = Generator(settings).generate(described.description);
    // A second linked emitter cannot take ownership of another module's meaning.
    EXPECT_FALSE(duplicate.succeeded);
    EXPECT_EQ(order, std::vector<std::string>({"Labels", "Labels"}));
}

TEST_F(TemplateAdmissionTest, ReflectionOwnsMarkerOperandsWithoutApplyingCGrammar)
{
    const auto header = _directory / "Annotations.h";
    {
        std::ofstream source(header);
        source << R"(
struct [[clang::annotate("entropy::class")]] Widget {
    [[clang::annotate("entropy::field", "ui", "Label")]] int value = 1;
};
[[clang::annotate("entropy::function", "first", "second")]] int number();
)";
    }
    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe.clear();
    settings.select = {"entropy::class", "entropy::field", "entropy::function"};
    settings.moduleDir = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path().parent_path().parent_path() /
        "tools/entropy-reflect/modules";
    settings.targets = {"Reflect", "ReflectionCapture"};
    Json captured;
    settings.modules = {[&captured] { return std::make_unique<ReflectionCapture>(captured); }};
    const auto extracted = Generator(settings).describe();
    ASSERT_TRUE(extracted.succeeded);
    const auto reflected = Generator(settings).generate(extracted.description);
    for (const auto& diagnostic : reflected.diagnostics)
    {
        EXPECT_NE(diagnostic.severity, "error") << diagnostic.message;
    }
    ASSERT_TRUE(reflected.succeeded);
    const Json original = captured;
    EXPECT_EQ(original.at("reflection").at("annotations").dump().find("C.Binding."), std::string::npos);
    std::vector<std::string> order;
    settings.modules.push_back(factory("UnusedLanguage", "Swig", order));
    ASSERT_TRUE(Generator(settings).generate(extracted.description).succeeded);
    EXPECT_EQ(captured, original);
    EXPECT_TRUE(order.empty());
}

TEST_F(TemplateAdmissionTest, TypedProvidersShareOperandBoundariesWithoutSharingInterpretation)
{
    class TypedProvider final : public Volary::Core::Bind::IGeneratorModule
    {
    public:
        TypedProvider(std::string identity, Json& values) : _identity(std::move(identity)), _values(values) {}
        std::string_view name() const noexcept override { return _identity; }
        std::string_view parentName() const noexcept override { return "Reflect"; }
        void registerAnnotations(Volary::Core::Bind::Annotations& annotations) const override
        {
            Volary::Core::Bind::Annotations::Definition definition;
            definition.name = _identity + ".Tag";
            definition.tag = _identity == "First" ? "TagA" : "TagB";
            if (_identity == "First")
            {
                definition.arguments = {Volary::Core::Bind::Annotations::ArgumentKind::Declaration};
            }
            definition.marker = "entropy::class";
            definition.targets = {"record"};
            annotations.addDefinition(definition);
            definition.name += ".Function";
            definition.marker = "entropy::function";
            definition.targets = {"function"};
            annotations.addDefinition(std::move(definition));
        }
        Json buildView(Volary::Core::Bind::ModuleRun& run) override
        {
            _values = run.annotations->json();
            return Json::object();
        }
    private:
        std::string _identity;
        Json& _values;
    };
    const auto header = _directory / "TypedProviders.h";
    {
        std::ofstream source(header);
        source << R"cpp(enum Tags {
            TagA [[clang::annotate("entropy::annotation", R"({"name":"First.Tag","owner":"First","marker":"entropy::class","targets":["record"],"arguments":["declaration"]})")]]
                 [[clang::annotate("entropy::annotation", R"({"name":"First.Tag.Function","owner":"First","marker":"entropy::function","targets":["function"],"arguments":["declaration"]})")]],
            TagB [[clang::annotate("entropy::annotation", R"({"name":"Second.Tag","owner":"Second","marker":"entropy::class","targets":["record"],"arguments":[]})")]]
                 [[clang::annotate("entropy::annotation", R"({"name":"Second.Tag.Function","owner":"Second","marker":"entropy::function","targets":["function"],"arguments":[]})")]]
        };
        )cpp"
                  "struct [[clang::annotate(\"entropy::class\", TagA, TagB, TagB)]] Both {};\n"
                  "[[clang::annotate(\"entropy::function\", TagA, TagB, TagB)]] int makeBoth();\n";
    }
    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe.clear();
    settings.select = {"entropy::class", "entropy::function"};
    settings.prefix = "Test";
    settings.moduleDir = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path().parent_path().parent_path() /
        "tools/entropy-reflect/modules";
    Json first, second, captured;
    settings.modules = {[&first] { return std::make_unique<TypedProvider>("First", first); },
        [&second] { return std::make_unique<TypedProvider>("Second", second); },
        [&captured] { return std::make_unique<ReflectionCapture>(captured); }};
    settings.targets = {"ReflectionCapture"};
    const auto described = Generator(settings).describe();
    ASSERT_TRUE(described.succeeded);
    ASSERT_TRUE(Generator(settings).generate(described.description).succeeded);
    const Json neutral = captured;
    const Volary::Core::Bind::Description description(described.description);
    std::string record;
    description.visitDeclarations([&](const Json& entry)
    {
        if (entry.value("qualified", std::string()) == "Both")
        {
            record = entry.at("id");
        }
    });
    ASSERT_FALSE(record.empty());
    for (const std::vector<std::string> providers : {std::vector<std::string>{"First"},
        std::vector<std::string>{"Second"}, std::vector<std::string>{"First", "Second"},
        std::vector<std::string>{"Swig"}, std::vector<std::string>{"First", "Second", "Swig"}})
    {
        settings.modules = {[&captured] { return std::make_unique<ReflectionCapture>(captured); }};
        if (std::find(providers.begin(), providers.end(), "First") != providers.end())
        {
            settings.modules.push_back([&first] { return std::make_unique<TypedProvider>("First", first); });
        }
        if (std::find(providers.begin(), providers.end(), "Second") != providers.end())
        {
            settings.modules.push_back([&second] { return std::make_unique<TypedProvider>("Second", second); });
        }
        settings.targets = providers;
        settings.targets.push_back("ReflectionCapture");
        const auto generated = Generator(settings).generate(Json::parse(described.description.dump()));
        for (const auto& diagnostic : generated.diagnostics)
        {
            EXPECT_NE(diagnostic.severity, "error") << diagnostic.message;
        }
        ASSERT_TRUE(generated.succeeded);
        EXPECT_EQ(captured, neutral);
        if (std::find(providers.begin(), providers.end(), "Second") != providers.end())
        {
            // TagB used as First's argument is not another Second invocation.
            EXPECT_EQ(second.at(record).at("Second.Tag").at("provenance").size(), 1u);
            EXPECT_FALSE(second.at(record).contains("First.Tag"));
        }
    }
}

TEST_F(TemplateAdmissionTest, WholeMarkerProvidersCannotEraseNeutralCallableMembership)
{
    class Labels : public Volary::Core::Bind::IGeneratorModule
    {
    public:
        explicit Labels(bool composite) : _composite(composite) {}

        std::string_view name() const noexcept override { return "Labels"; }
        std::string_view parentName() const noexcept override { return "Reflect"; }

        void registerAnnotations(Volary::Core::Bind::Annotations& annotations) const override
        {
            Volary::Core::Bind::Annotations::Definition definition{"label", "entropy::function", "", {"function"},
                {Volary::Core::Bind::Annotations::ArgumentKind::String},
                [](const Json&, const Json& values, Volary::Core::Bind::Report&) { return values; }};
            definition.composite = _composite;
            annotations.addDefinition(std::move(definition));
        }

        Json buildView(Volary::Core::Bind::ModuleRun& run) override
        {
            bool found = false;
            run.annotations->facts().visitDeclarations([&](const Json& declaration)
            {
                if (declaration.value("qualified", std::string()) == "number")
                {
                    const auto id = declaration.at("id").get<std::string>();
                    found = run.annotations->find(id, "label") != nullptr;
                    EXPECT_NE(run.annotations->find(id, "Reflection.Marker.entropy::function"), nullptr);
                }
            });
            EXPECT_TRUE(found);
            return Json::object();
        }
    private:
        bool _composite;
    };

    const auto header = _directory / "WholeMarker.h";
    {
        std::ofstream source(header);
        source << "[[clang::annotate(\"entropy::function\", \"label\")]] int number();\n";
    }
    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe.clear();
    settings.select = {"entropy::function"};
    settings.prefix = "Test";
    settings.moduleDir = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path().parent_path().parent_path() /
        "tools/entropy-reflect/modules";
    settings.targets = {"ReflectionCapture"};
    const auto described = Generator(settings).describe();
    ASSERT_TRUE(described.succeeded);
    Json unlinked;
    settings.modules = {[&unlinked] { return std::make_unique<ReflectionCapture>(unlinked); }};
    const auto baseline = Generator(settings).generate(described.description);
    ASSERT_TRUE(baseline.succeeded);
    for (const bool composite : {false, true})
    {
        SCOPED_TRACE(composite);
        Json document = described.description;
        Volary::Core::Bind::Annotations::Definition syntax{"label", "entropy::function", "", {"function"},
            {Volary::Core::Bind::Annotations::ArgumentKind::String}};
        syntax.composite = composite;
        Volary::Core::Bind::Report report;
        ASSERT_TRUE(Volary::Core::Bind::Annotations::addDefinition(document, syntax, "Labels", report));
        Json captured;
        settings.modules = {[&captured] { return std::make_unique<ReflectionCapture>(captured); }};
        settings.targets = {"ReflectionCapture"};
        const auto declaredBaseline = Generator(settings).generate(document);
        ASSERT_TRUE(declaredBaseline.succeeded);
        const Json declaredReflection = captured;
        EXPECT_EQ(captured.at("reflection").at("functions"), unlinked.at("reflection").at("functions"));
        settings.modules = {[composite] { return std::make_unique<Labels>(composite); },
                            [&captured] { return std::make_unique<ReflectionCapture>(captured); }};
        const auto inactive = Generator(settings).generate(document);
        ASSERT_TRUE(inactive.succeeded);
        EXPECT_EQ(captured, declaredReflection);
        const Json inactiveReflection = captured;
        settings.targets.push_back("Labels");
        const auto result = Generator(settings).generate(document);
        for (const auto& diagnostic : result.diagnostics)
        {
            EXPECT_NE(diagnostic.severity, "error") << diagnostic.message;
        }
        ASSERT_TRUE(result.succeeded);
        EXPECT_EQ(captured, inactiveReflection);
    }
    Json replay = unlinked;
    replay["reflection"]["annotation_facts"]["vocabulary"].push_back(Json{
        {"name", "Label"}, {"owner", "Labels"}, {"marker", "entropy::function"},
        {"tag", ""}, {"targets", Json::array({"function"})}, {"arguments", Json::array({"string"})},
        {"composite", false}, {"role", "C.Purpose.Release"}});
    settings.modules = {[&unlinked] { return std::make_unique<ReflectionCapture>(unlinked); }};
    settings.targets = {"ReflectionCapture"};
    const auto replayed = Generator(settings).generate(replay);
    ASSERT_TRUE(replayed.succeeded);
    EXPECT_EQ(unlinked.at("reflection").at("functions"), replay.at("reflection").at("functions"));
}

TEST_F(TemplateAdmissionTest, StandardMarkerKindsAreValidatedBeforeConsumers)
{
    const auto header = _directory / "WrongMarkers.h";
    std::ofstream(header) << "[[clang::annotate(\"entropy::field\")]] int notAField(int);\n"
        "[[clang::annotate(\"entropy::class\")]] int notAClass(int);\n"
        "struct [[clang::annotate(\"entropy::function\")]] NotAFunction {};\n";
    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe.clear();
    settings.select = {"entropy::class", "entropy::function", "entropy::field"};
    settings.moduleDir = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path().parent_path().parent_path() /
        "tools/entropy-reflect/modules";
    const auto described = Generator(settings).describe();
    ASSERT_TRUE(described.succeeded);
    for (const std::string target : {"Reflect", "Swig"})
    {
        settings.targets = {target};
        settings.prefix = "Test";
        const auto result = Generator(settings).generate(described.description);
        EXPECT_FALSE(result.succeeded);
        EXPECT_TRUE(std::any_of(result.diagnostics.begin(), result.diagnostics.end(), [](const auto& diagnostic)
        {
            return diagnostic.message.find("does not permit target kind") != std::string::npos;
        }));
    }
}

TEST_F(TemplateAdmissionTest, ConsumerRolesCannotBeAssignedByAnotherProvider)
{
    class Audit final : public Volary::Core::Bind::IGeneratorModule
    {
    public:
        std::string_view name() const noexcept override { return "Audit"; }
        std::string_view parentName() const noexcept override { return "Reflect"; }
        void registerAnnotations(Volary::Core::Bind::Annotations& annotations) const override
        {
            Volary::Core::Bind::Annotations::Definition definition{"Audit.Release", "audit::api", "", {"function"}, {}, {}};
            definition.role = "C.Purpose.Release";
            annotations.addDefinition(std::move(definition));
            Volary::Core::Bind::Annotations::Definition otherOwner{"Audit.Label", "audit::label", "", {"function"}, {}, {}};
            otherOwner.owner = "Other";
            annotations.addDefinition(std::move(otherOwner));
        }
        Json buildView(Volary::Core::Bind::ModuleRun&) override { return Json::object(); }
    };
    auto settings = parseConfig();
    settings.modules = {[] { return std::make_unique<Audit>(); }};
    settings.targets = {"Reflect"};
    settings.moduleDir = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path().parent_path().parent_path() /
        "tools/entropy-reflect/modules";
    const auto described = Generator(settings).describe();
    ASSERT_TRUE(described.succeeded);
    EXPECT_TRUE(Generator(settings).generate(described.description).succeeded);
    settings.targets.push_back("Audit");
    const auto result = Generator(settings).generate(described.description);
    EXPECT_FALSE(result.succeeded);
    EXPECT_TRUE(std::any_of(result.diagnostics.begin(), result.diagnostics.end(), [](const auto& diagnostic)
    {
        return diagnostic.message.find("assigns a C role") != std::string::npos;
    }));
    EXPECT_TRUE(std::any_of(result.diagnostics.begin(), result.diagnostics.end(), [](const auto& diagnostic)
    {
        return diagnostic.message.find("is owned by 'Other', not provider 'Audit'") != std::string::npos;
    }));
}


TEST_F(TemplateAdmissionTest, AnnotatedMembersWithoutACompletedReflectionOwnerAreDiagnosed)
{
    const auto header = _directory / "Orphan.h";
    {
        std::ofstream source(header);
        source << "struct Unmarked {\n"
            "    [[clang::annotate(\"entropy::field\")]] int lostField = 1;\n"
            "    [[clang::annotate(\"entropy::function\")]] int lostMethod();\n"
            "};\n";
    }
    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe.clear();
    settings.select = {"entropy::class", "entropy::field"};
    settings.prefix = "Test";
    settings.moduleDir = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path().parent_path().parent_path() /
        "tools/entropy-reflect/modules";
    const auto described = Generator(settings).describe();
    ASSERT_TRUE(described.succeeded);
    for (const std::string target : {"Reflect", "Swig"})
    {
        SCOPED_TRACE(target);
        settings.targets = {target};
        const auto result = Generator(settings).generate(described.description);
        EXPECT_FALSE(result.succeeded);
        EXPECT_TRUE(std::any_of(result.diagnostics.begin(), result.diagnostics.end(), [](const auto& diagnostic) {
            return diagnostic.severity == "error" && diagnostic.file == "Orphan.h" && diagnostic.line == 2 &&
                diagnostic.message == "annotated field 'lostField' has no selected reflection owner";
        }));
    }

    settings.select = {"entropy::class", "entropy::function"};
    const auto describedMethods = Generator(settings).describe();
    ASSERT_TRUE(describedMethods.succeeded);

    for (const std::string target : {"Reflect", "Swig"}) {
        SCOPED_TRACE(target);
        settings.targets = {target};
        const auto result = Generator(settings).generate(describedMethods.description);
        ASSERT_TRUE(result.succeeded);
        EXPECT_EQ(std::count_if(result.diagnostics.begin(), result.diagnostics.end(), [](const auto& diagnostic) {
            return diagnostic.severity == "warning" && diagnostic.file == "Orphan.h" && diagnostic.line == 3 &&
                diagnostic.message == "annotated method 'lostMethod' has no selected reflection owner";
        }), 1);

        if (target == "Swig") {
            const auto interface = std::find_if(result.files.begin(), result.files.end(), [&](const auto& file) {
                return file.relativePath == settings.name + ".i";
            });
            ASSERT_NE(interface, result.files.end());
            EXPECT_EQ(interface->contents.find("lostMethod"), std::string::npos);
        }
    }
}

TEST(GeneratorAnnotations, UnknownPersistedMeaningsAreReportedWithoutGuessingOwnership)
{
    auto settings = parseConfig();
    settings.select = {"review::unknown"};
    settings.moduleDir = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path().parent_path().parent_path() /
        "tools/entropy-reflect/modules";
    std::vector<std::string> order;
    Json captured;
    settings.modules = {[&order] { return std::make_unique<AnnotationGenerator>("Labels", order); },
                        [&captured] { return std::make_unique<ReflectionCapture>(captured); }};
    const auto described = Generator(settings).describe();
    ASSERT_TRUE(described.succeeded);
    Json document = described.description;
    const Volary::Core::Bind::Description index(document);
    std::string target;
    index.visitDeclarations([&](const Json& declaration)
    {
        if (declaration.value("qualified", std::string()) == "unregistered")
        {
            target = declaration.at("id");
        }
    });
    ASSERT_FALSE(target.empty());
    Volary::Core::Bind::Report report;
    ASSERT_TRUE(Volary::Core::Bind::Annotations::add(document, target, "example::lable", Json::array(), "Labels", report));
    settings.targets = {"ReflectionCapture"};
    EXPECT_TRUE(Generator(settings).generate(document).succeeded);
    settings.targets.push_back("Labels");
    const auto result = Generator(settings).generate(document);
    EXPECT_TRUE(result.succeeded);
    EXPECT_EQ(captured.at("extensions"), document.at("extensions"));
    EXPECT_TRUE(std::any_of(result.diagnostics.begin(), result.diagnostics.end(), [](const auto& diagnostic)
    {
        return diagnostic.severity == "warning" && diagnostic.message.find("example::lable") != std::string::npos &&
               diagnostic.message.find("no registered definition") != std::string::npos;
    }));

    // Supplier and semantic owner are independent. Only a requested owner rejects
    // its unknown meaning; neutral completion preserves it for another host.
    document["extensions"]["annotations"].clear();
    ASSERT_TRUE(Volary::Core::Bind::Annotations::add(document, target, "example::lable", Json::array(),
        "ProjectImporter", report, "Labels"));
    settings.targets = {"ReflectionCapture"};
    ASSERT_TRUE(Generator(settings).generate(document).succeeded);
    EXPECT_EQ(captured.at("reflection").at("annotation_facts").at("additions")[0].at("owner"), "Labels");
    const Json inactive = captured;
    settings.targets.push_back("Labels");
    const auto rejected = Generator(settings).generate(document);
    EXPECT_FALSE(rejected.succeeded);
    EXPECT_TRUE(std::any_of(rejected.diagnostics.begin(), rejected.diagnostics.end(), [](const auto& diagnostic)
    {
        return diagnostic.severity == "error" && diagnostic.message.find("example::lable") != std::string::npos;
    }));
    EXPECT_FALSE(Generator(settings).generate(inactive).succeeded);

    document["extensions"]["annotations"][0]["owner"] = "UnavailableGenerator";
    EXPECT_TRUE(Generator(settings).generate(document).succeeded);

    // Registration cannot add host-dependent owner facts to a source invocation.
    // The supplier and any explicit owner remain unchanged.
    auto& invocation = document["extensions"]["annotations"][0];
    invocation["name"] = "example::label";
    invocation["args"] = Json::array({stringValue("preserved")});
    invocation.erase("owner");
    settings.targets = {"ReflectionCapture"};
    ASSERT_TRUE(Generator(settings).generate(document).succeeded);
    const Json known = captured;
    const Json& addition = known.at("reflection").at("annotation_facts").at("additions")[0];
    EXPECT_FALSE(addition.contains("owner"));
    EXPECT_EQ(addition.at("provenance").at("provider"), "ProjectImporter");
    settings.targets.push_back("Labels");
    EXPECT_TRUE(Generator(settings).generate(document).succeeded);
    EXPECT_EQ(captured, known);
    EXPECT_TRUE(Generator(settings).generate(known).succeeded);

    invocation["owner"] = "ReflectionCapture";
    EXPECT_FALSE(Generator(settings).generate(document).succeeded);

    settings.modules.push_back([&order] { return std::make_unique<AnnotationGenerator>("OtherLabels", order); });
    invocation["owner"] = "Labels";
    invocation["args"] = Json::array();
    settings.targets = {"ReflectionCapture", "OtherLabels"};
    EXPECT_FALSE(Generator(settings).generate(document).succeeded);
    settings.targets.push_back("Labels");
    EXPECT_FALSE(Generator(settings).generate(document).succeeded);
}

TEST_F(TemplateAdmissionTest, SourceAndPersistedNeutralAnnotationsEmitIdenticalTables)
{
    const auto header = _directory / "TableAnnotations.h";
    {
        std::ofstream source(header);
        source << R"(
struct [[clang::annotate("entropy::class", "component")]] Widget {
    [[clang::annotate("entropy::field", "ui", "Label")]] int value = 1;
};
)";
    }
    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe.clear();
    settings.select = {"entropy::class", "entropy::field"};
    settings.moduleDir = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path().parent_path().parent_path() /
        "tools/entropy-reflect/modules";
    settings.targets = {"Reflect"};
    const auto extracted = Generator(settings).describe();
    ASSERT_TRUE(extracted.succeeded);
    const auto source = Generator(settings).generate(extracted.description);
    ASSERT_TRUE(source.succeeded);
    Json persisted = extracted.description;
    std::vector<Json> additions;
    const Volary::Core::Bind::Description index(extracted.description);
    index.visitDeclarations([&](const Json& declaration)
    {
        for (const Json& annotation : declaration.value("annotations", Json::array()))
        {
            Json values = Json::array();
            for (const Json& argument : annotation.at("args"))
            {
                values.push_back(argument.at("value"));
            }
            additions.push_back(Json{{"id", declaration.at("id")}, {"name", annotation.at("name")}, {"args", values}});
        }
    });
    const auto clear = [&](const auto& self, Json& node) -> void
    {
        if (node.is_object() && node.contains("annotations"))
        {
            node["annotations"] = Json::array();
        }
        if (node.is_structured())
        {
            for (Json& child : node)
            {
                self(self, child);
            }
        }
    };
    clear(clear, persisted.at("declarations"));
    Volary::Core::Bind::Report report;
    ASSERT_EQ(additions.size(), 2u);
    for (const Json& addition : additions)
    {
        ASSERT_TRUE(Volary::Core::Bind::Annotations::add(persisted, addition.at("id"),
            "Reflection.Marker." + addition.at("name").get<std::string>(), addition.at("args"), "fixture", report));
    }
    const auto replay = Generator(settings).generate(Json::parse(persisted.dump()));
    ASSERT_TRUE(replay.succeeded);
    size_t compared = 0;
    for (const auto& file : source.files)
    {
        if (!file.relativePath.ends_with(".h") && !file.relativePath.ends_with(".cpp"))
        {
            continue;
        }
        const auto match = std::find_if(replay.files.begin(), replay.files.end(), [&](const auto& other)
        {
            return other.relativePath == file.relativePath;
        });
        ASSERT_NE(match, replay.files.end());
        EXPECT_EQ(match->contents, file.contents);
        ++compared;
    }
    EXPECT_EQ(compared, 2u);

    // An independent output module has no authority over Reflection's owned markers,
    // regardless of its registration order or whether its output is requested.
    for (Json& invocation : persisted.at("extensions").at("annotations"))
    {
        invocation["owner"] = "Reflect";
    }
    Json captured;
    settings.modules = {[&captured] { return std::make_unique<ReflectionCapture>(captured); }};
    settings.targets = {"Reflect", "ReflectionCapture"};
    ASSERT_TRUE(Generator(settings).generate(persisted).succeeded);
    const Json expected = captured;
    ASSERT_TRUE(expected.at("reflection").at("records")[0].at("marked"));
    for (const std::string identity : {"BeforeReflect", "ResourceExports"})
    {
        std::vector<std::string> order;
        settings.modules.push_back([&order, identity]
        {
            return std::make_unique<TestGenerator>(identity, "", &order);
        });
        ASSERT_TRUE(Generator(settings).generate(Json::parse(persisted.dump())).succeeded);
        EXPECT_EQ(captured, expected);
        settings.targets.push_back(identity);
        ASSERT_TRUE(Generator(settings).generate(persisted).succeeded);
        EXPECT_EQ(captured, expected);
        settings.targets.pop_back();
        settings.modules.pop_back();
    }
}

TEST(GeneratorAnnotations, ExplicitMissingTagRegistrationFails)
{
    const Json document = description();
    const Volary::Core::Bind::Description index(document);
    Volary::Core::Bind::Report report;
    Volary::Core::Bind::Annotations annotations(index, report);
    auto definition = renameDefinition();
    definition.tag = "Example::Misspelled";
    EXPECT_FALSE(annotations.addDefinition(std::move(definition)));
    ASSERT_EQ(report.diagnostics().size(), 1u);
    EXPECT_NE(report.diagnostics()[0].message.find("missing tag"), std::string::npos);
}

TEST(GeneratorAnnotations, DefinitionVehicleIsReservedVocabularyInEveryParse) {
    const std::filesystem::path directory = std::filesystem::temp_directory_path() /
        ("entropy-vehicle-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const std::filesystem::path coreInclude =
        std::filesystem::path(REFLECT_DESCRIPTION_SCHEMA).parent_path().parent_path().parent_path() / "src";
    Json captured;
    const auto writeFile = [&](const std::string& fileName, const std::string& text) {
        std::ofstream source(directory / fileName);
        source << text;
    };
    const auto configFor = [&](const std::string& fileName, const std::string& text) {
        writeFile(fileName, text);
        const auto header = directory / fileName;
        auto settings = parseConfig();
        settings.headers = {header};
        settings.sourceRoot = directory;
        settings.describe.clear();
        settings.select = {"demo.api"};
        settings.arguments = {"-std=c++20", "-DDEMO_PARSE", "-I" + coreInclude.generic_string()};
        settings.moduleDir = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path().parent_path().parent_path() /
            "tools/entropy-reflect/modules";
        settings.targets = {"ReflectionCapture"};
        settings.modules = {[&captured] { return std::make_unique<ReflectionCapture>(captured); }};
        return settings;
    };

    // The published argument kind names are the contract every table in the tool must agree with.
    Json schema;
    {
        std::ifstream schemaFile{std::filesystem::path(REFLECT_DESCRIPTION_SCHEMA)};
        schema = Json::parse(schemaFile);
    }
    const Json kindNames = schema.at("$defs").at("annotationDefinition").at("properties").at("arguments").at("items").at("enum");
    ASSERT_FALSE(kindNames.empty());

    for (const std::string& kindName : kindNames) {
        const Json definition = Json{{"name", "demo." + kindName}, {"owner", "DemoGen"}, {"marker", "demo." + kindName},
            {"targets", Json::array({"field"})}, {"arguments", Json::array({kindName})}};
        EXPECT_FALSE(Volary::Core::Bind::Annotations::malformedDefinition(definition).has_value()) << kindName;
    }

    // Only a custom marker define: the tool's own define still supplies the vehicle and the purpose words.
    const auto vocabulary = configFor("Vocabulary.h", R"cpp(#include <TypeSystem/Annotations.h>
#if defined(DEMO_PARSE) && defined(__clang__)
namespace Demo {
enum class Tag {
    Pair ENTROPY_ANNOTATION(R"({"name":"demo.pair","owner":"DemoGen","marker":"demo.pair","targets":["field"],"arguments":["string","integer"]})"),
    All ENTROPY_ANNOTATION(R"()cpp" + Json{{"name", "demo.all"}, {"owner", "DemoGen"}, {"marker", "demo.all"},
        {"targets", Json::array({"field"})}, {"arguments", kindNames}}.dump() + R"cpp()")
};
}
#define DEMO_PAIR(first, second) [[clang::annotate("demo.pair", ::Demo::Tag::Pair, first, second)]]
#define DEMO_API(...) [[clang::annotate("demo.api" __VA_OPT__(, ) __VA_ARGS__)]]
#else
#define DEMO_PAIR(first, second)
#define DEMO_API(...)
#endif
namespace Demo {
struct DEMO_API() Widget {
    DEMO_PAIR("label", 1) int value = 0;
    DEMO_API(EntropyEngine::Core::Retain) Widget* retain();
};
}
)cpp");
    const auto described = Generator(vocabulary).describe();
    ASSERT_TRUE(described.succeeded);
    const auto generated = Generator(vocabulary).generate(described.description);

    for (const auto& result : {described.diagnostics, generated.diagnostics}) {
        for (const auto& diagnostic : result) {
            EXPECT_EQ(diagnostic.message.find("unclaimed operand"), std::string::npos) << diagnostic.message;
            EXPECT_NE(diagnostic.severity, "error") << diagnostic.message;
        }
    }

    ASSERT_TRUE(generated.succeeded);
    const Json& facts = captured.at("reflection").at("annotation_facts");
    const auto markers = facts.at("markers").get<std::vector<std::string>>();
    EXPECT_NE(std::find(markers.begin(), markers.end(), "demo.pair"), markers.end());
    EXPECT_EQ(std::find(markers.begin(), markers.end(), "entropy::annotation"), markers.end());
    bool pairDeclared = false;
    bool retainDeclared = false;
    Json allArguments;

    for (const Json& definition : facts.at("vocabulary")) {
        pairDeclared = pairDeclared || definition.at("name") == "demo.pair";
        retainDeclared = retainDeclared || definition.at("role") == "C.Purpose.Retain";

        if (definition.at("name") == "demo.all") {
            allArguments = definition.at("arguments");
        }
    }

    EXPECT_TRUE(pairDeclared);
    EXPECT_TRUE(retainDeclared);
    // Reading the published names and writing them back must be the identity for every kind.
    EXPECT_EQ(allArguments, kindNames);

    // Every malformed form fails at describe, with one message, wherever the vehicle sits.
    const std::vector<std::pair<std::string, std::string>> malformed = {
        {R"cpp(ENTROPY_ANNOTATION(R"({"name":"demo.broken","owner":"DemoGen","marker":"demo.broken","targets":["record"],"arguments":["nonsense"]})"))cpp",
            "invalid annotation syntax: unknown argument kind"},
        {R"cpp(ENTROPY_ANNOTATION(R"({"name":"demo.self","owner":"DemoGen","marker":"entropy::annotation","targets":["record"],"arguments":[]})"))cpp",
            "invalid annotation syntax: the definition vehicle is reserved and cannot be a meaning or marker"},
        {R"cpp(ENTROPY_ANNOTATION(R"({"name":"entropy::annotation","owner":"DemoGen","marker":"demo.broken","targets":["record"],"arguments":[]})"))cpp",
            "invalid annotation syntax: the definition vehicle is reserved and cannot be a meaning or marker"},
        {R"cpp(ENTROPY_ANNOTATION(R"({"name":"demo.broken","owner":"C","marker":"demo.broken","targets":["record"],"arguments":[]})"))cpp",
            "invalid annotation syntax: project syntax requires a non-reserved owner and meaning"},
        {R"cpp([[clang::annotate("entropy::annotation", R"({"name":"demo.broken","owner":"DemoGen","marker":"demo.broken","targets":["record"],"arguments":[]})", "stray")]])cpp",
            "invalid annotation syntax: annotation syntax requires one JSON definition string"},
        {R"cpp(ENTROPY_ANNOTATION(R"(not a definition)"))cpp",
            "invalid annotation syntax: definition must be an object"}
    };
    const std::vector<std::string> placements = {"described", "undescribed", "local", "unlisted"};
    size_t caseIndex = 0;

    for (const auto& [vehicle, expected] : malformed) {
        for (const std::string& placement : placements) {
            std::string tagBlock = std::string("#include <TypeSystem/Annotations.h>\n"
                "#if defined(DEMO_PARSE) && defined(__clang__)\n"
                "namespace Demo {\nenum class Tag {\n    Broken ") + vehicle + "\n};\n}\n#endif\n";
            if (placement == "local") {
                tagBlock = std::string("#include <TypeSystem/Annotations.h>\n"
                    "#if defined(DEMO_PARSE) && defined(__clang__)\n"
                    "namespace Demo {\ninline void unused() {\nenum class Tag {\n    Broken ") + vehicle +
                    "\n};\n}\n}\n#endif\n";
            }

            const std::string macroBlock = "#if defined(DEMO_PARSE) && defined(__clang__)\n"
                "#define DEMO_BROKEN [[clang::annotate(\"demo.broken\", ::Demo::Tag::Broken)]]\n"
                "#else\n#define DEMO_BROKEN\n#endif\n";
            const std::string stem = std::format("{}{}", placement, caseIndex);
            std::string listedText = tagBlock + macroBlock;

            if (placement == "unlisted") {
                writeFile("Unlisted" + stem + ".h", tagBlock);
                listedText = "#include \"Unlisted" + stem + ".h\"\n" + macroBlock;
            }

            if (placement == "undescribed" || placement == "local") {
                listedText += "struct [[clang::annotate(\"demo.api\")]] Holder { int value = 0; };\n";
            } else {
                listedText += "struct [[clang::annotate(\"demo.api\")]] DEMO_BROKEN Holder { int value = 0; };\n";
            }

            const auto result = Generator(configFor("Listed" + stem + ".h", listedText)).describe();
            EXPECT_FALSE(result.succeeded) << placement << ": " << expected;
            const auto reported = std::count_if(result.diagnostics.begin(), result.diagnostics.end(),
                [&expected](const auto& diagnostic) {
                    return diagnostic.severity == "error" && diagnostic.message == expected;
                });
            EXPECT_EQ(reported, 1) << placement << ": " << expected;
        }

        ++caseIndex;
    }

    std::error_code error;
    std::filesystem::remove_all(directory, error);
}

TEST_F(TemplateAdmissionTest, ReachedInstantiationRejectsUnavailableDestructorsAndHiddenFriends)
{
    const auto header = _directory / "RejectedInstantiation.h";
    {
        std::ofstream source(header);
        source << R"(
namespace rejected {
template<class T> struct Box {
    [[clang::annotate("bind")]] ~Box() {}
    [[clang::annotate("bind")]] friend void hidden(Box*) {}
};
using IntBox [[clang::annotate("bind")]] = Box<int>;
template struct Box<int>;
}
)";
    }

    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe = {"rejected::IntBox"};
    settings.select = {"bind"};
    const auto extracted = Generator(settings).describe();
    ASSERT_TRUE(extracted.succeeded);
    for (const std::string candidate : {"destructor", "friend"}) {
        SCOPED_TRACE(candidate);
        Json document = extracted.description;
        std::string target;
        for (Json& declaration : document.at("declarations")) {
            if (candidate == "destructor" && declaration.value("id", std::string()) == "record:rejected::Box<int>") {
                ASSERT_TRUE(declaration.contains("destructors"));
                ASSERT_FALSE(declaration.at("destructors").empty());
                Json& destructor = declaration.at("destructors").front();
                destructor["semantic_state"] = "unavailable";
                declaration["destructor"] = destructor;
                target = destructor.at("id");
            }

            if (candidate == "friend" && declaration.value("name", std::string()) == "hidden" &&
                !declaration.value("dependent", false)) {
                declaration["semantic_state"] = "unavailable";
                target = declaration.at("id");
            }
        }

        ASSERT_FALSE(target.empty()) << document.dump(2);
        const Json completed = completedSelection(document);
        const Json& functions = completed.at("reflection").at("functions");
        EXPECT_EQ(std::find(functions.begin(), functions.end(), target), functions.end());
        const Json& rejections = completed.at("reflection").at("rejections");
        EXPECT_TRUE(rejections.contains(target));
        if (rejections.contains(target)) {
            EXPECT_EQ(rejections.at(target), Json::array({"unavailable"}));
        }
    }

    const Json usable = completedSelection(extracted.description);
    const Json& usableFunctions = usable.at("reflection").at("functions");
    for (const Json& declaration : usable.at("declarations")) {
        if (declaration.value("id", std::string()) == "record:rejected::Box<int>") {
            for (const Json& destructor : declaration.at("destructors")) {
                EXPECT_EQ(std::find(usableFunctions.begin(), usableFunctions.end(), destructor.at("id")), usableFunctions.end());
            }
        }
    }
}

TEST_F(TemplateAdmissionTest, ConversionAndNullableDeletionPreserveRejectionDiagnostics)
{
    for (const std::string mode : {
        "template_conversion",
        "unavailable_conversion",
        "plain_conversion",
        "null_method",
        "null_function",
        "true_method",
        "true_function",
        "false_method",
        "false_function"
    }) {
        SCOPED_TRACE(mode);
        const bool conversion = mode.ends_with("_conversion");
        const bool member = !mode.ends_with("_function");
        const auto header = _directory / "RejectedCandidate.h";
        {
            std::ofstream source(header);
            source << "namespace rejected {\n";
            if (member) {
                source << "struct [[clang::annotate(\"bind\")]] Candidate {\n";
            }

            if (mode == "template_conversion") {
                source << "template<class T> [[clang::annotate(\"bind\")]] operator T*() const;\n";
            } else if (conversion) {
                source << "[[clang::annotate(\"bind\")]] operator int() const;\n";
            } else {
                source << "[[clang::annotate(\"bind\")]] void call();\n";
            }

            if (member) {
                source << "};\n";
            }

            source << "}\n";
        }

        auto settings = parseConfig();
        settings.headers = {header};
        settings.sourceRoot = _directory;
        settings.describe.clear();
        settings.select = {"bind"};
        const auto extracted = Generator(settings).describe();
        ASSERT_TRUE(extracted.succeeded);
        Json document = extracted.description;
        Json* target = nullptr;
        for (Json& declaration : document.at("declarations")) {
            if (member && declaration.value("qualified", std::string()) == "rejected::Candidate") {
                for (Json& method : declaration.at("methods")) {
                    if ((conversion && method.value("kind", std::string()) == "conversion") ||
                        (!conversion && method.value("name", std::string()) == "call")) {
                        target = &method;
                    }
                }
            } else if (!member && declaration.value("qualified", std::string()) == "rejected::call") {
                target = &declaration;
            }
        }

        ASSERT_NE(target, nullptr);
        if (mode == "unavailable_conversion") {
            (*target)["semantic_state"] = "unavailable";
        } else if (mode.starts_with("null_")) {
            (*target)["deleted"] = nullptr;
        } else if (mode.starts_with("true_")) {
            (*target)["deleted"] = true;
        } else if (mode.starts_with("false_")) {
            (*target)["deleted"] = false;
        }

        const std::string identity = target->at("id");
        const std::string qualified = target->at("qualified");
        std::string display = target->at("name");
        if (member) {
            display = "Candidate::" + display;
        }

        const Json completed = completedSelection(document);
        const Json& functions = completed.at("reflection").at("functions");
        const bool admitted = mode.starts_with("false_");
        EXPECT_EQ(std::find(functions.begin(), functions.end(), identity) != functions.end(), admitted);
        const Json& rejections = completed.at("reflection").at("rejections");
        if (conversion || mode.starts_with("null_")) {
            EXPECT_TRUE(rejections.contains(identity));
        }

        std::string reason;
        if (mode == "template_conversion") {
            reason = "template";
        } else if (mode == "unavailable_conversion") {
            reason = "unavailable";
        } else if (mode.starts_with("true_")) {
            reason = "deleted";
        }

        if (!reason.empty()) {
            EXPECT_TRUE(rejections.contains(identity));
            if (rejections.contains(identity)) {
                EXPECT_NE(std::find(rejections.at(identity).begin(), rejections.at(identity).end(), reason),
                    rejections.at(identity).end());
            }
        } else if (mode == "plain_conversion" || mode.starts_with("null_")) {
            if (rejections.contains(identity)) {
                EXPECT_EQ(rejections.at(identity), Json::array());
            }
        }

    }
}

TEST_F(TemplateAdmissionTest, RejectedCallableReasonsDoNotDependOnPublicExposureOrder)
{
    const auto header = _directory / "RejectedRoutes.h";
    {
        std::ofstream source(header);
        source << R"(
namespace rejected {
template<class Value> struct Base {
protected:
    template<class T> [[clang::annotate("bind")]] void method(T);
    [[clang::annotate("bind")]] void accepted();
};
struct [[clang::annotate("bind")]] Derived : Base<int> {
    using Base<int>::method;
    using Base<int>::accepted;
};
}
)";
    }

    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe.clear();
    settings.select = {"bind"};
    const auto extracted = Generator(settings).describe();
    ASSERT_TRUE(extracted.succeeded);
    for (bool reverse : {false, true}) {
        SCOPED_TRACE(reverse);
        Json document = extracted.description;
        if (reverse) {
            std::reverse(document.at("declarations").begin(), document.at("declarations").end());
            for (Json& declaration : document.at("declarations")) {
                if (declaration.value("id", std::string()) == "record:rejected::Base<int>") {
                    for (Json& method : declaration.at("methods")) {
                        method["selected_by"] = Json::array({"describe"});
                    }
                }
            }
        }

        const Json completed = completedSelection(document);
        const Volary::Core::Bind::Description index(completed);
        bool checked = false;
        index.visitDeclarations([&](const Json& declaration) {
            if (declaration.value("qualified", std::string()) == "rejected::Base<int>::method") {
                const std::string identity = declaration.at("id");
                EXPECT_EQ(completed.at("reflection").at("rejections").at(identity),
                    Json::array({"dependent", "template", "not_public"}));
                checked = true;
            }

            if (declaration.value("qualified", std::string()) == "rejected::Base<int>::accepted") {
                EXPECT_FALSE(completed.at("reflection").at("rejections").contains(declaration.at("id").get<std::string>()));
            }
        });
        EXPECT_TRUE(checked);
    }
}

TEST_F(TemplateAdmissionTest, RegisteredPurposeUsesDeclarationIdentityOutsideTheCoreNamespace)
{
    const auto header = _directory / "Purposes.h";
    {
        std::ofstream source(header);
        source << R"(
namespace app {
enum class Purpose { Read };
struct [[clang::annotate("bind")]] Widget {
    [[clang::annotate("bind", Purpose::Read, "value")]] int read() const;
};
}
)";
    }
    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe.clear();
    settings.select = {"bind"};
    const auto extracted = Generator(settings).describe();
    ASSERT_TRUE(extracted.succeeded);
    Json document = extracted.description;
    for (Json& declaration : document.at("declarations"))
    {
        if (declaration.contains("methods"))
        {
            for (Json& method : declaration.at("methods"))
            {
                for (Json& annotation : method.at("annotations"))
                {
                    if (!annotation.at("args").empty())
                    {
                        annotation.at("args")[0]["value"]["qualified"] = "Unrelated::Spelling";
                    }
                }
            }
        }
    }
    const Volary::Core::Bind::Description index(document);
    Volary::Core::Bind::Report report;
    Volary::Core::Bind::Annotations annotations(index, report);
    Volary::Core::Bind::Annotations::Definition definition{"app::read", "bind", "app::Purpose::Read", {"method"},
        {Volary::Core::Bind::Annotations::ArgumentKind::String}, {}};
    definition.role = "C.Purpose.Retain";
    ASSERT_TRUE(annotations.addDefinition(definition));
    ASSERT_TRUE(annotations.resolve());
    EXPECT_TRUE(annotations.roleOf("Unrelated::Spelling").empty());
    bool checked = false;
    index.visitDeclarations([&](const Json& declaration) {
        if (declaration.value("qualified", std::string()) != "app::Widget::read") {
            return;
        }

        const Json binding = annotations.bindingMarker(declaration.at("annotations").front());
        ASSERT_EQ(binding.at("args").size(), 2u);
        const std::string identity = binding.at("args")[0].at("value").at("id");
        const Json* tag = index.findDeclaration(identity);
        ASSERT_NE(tag, nullptr);
        EXPECT_EQ(tag->value("name", std::string()), "Read");
        EXPECT_EQ(annotations.roleOf(identity), "C.Purpose.Retain");
        EXPECT_EQ(binding.at("args")[1].at("value").at("value"), "value");
        checked = true;
    });
    for (const auto& diagnostic : report.diagnostics())
    {
        EXPECT_NE(diagnostic.severity, "error") << diagnostic.message;
    }
    ASSERT_FALSE(report.failed());
    EXPECT_TRUE(checked);

}

TEST(GeneratorAnnotations, InvalidArgumentsTargetsAndConflictingValuesFail)
{
    for (const std::string problem : {"type", "arity", "target", "conflict"})
    {
        SCOPED_TRACE(problem);
        Json document = description();
        const Json valid = stringValue("movementSpeed");
        Json source = sourceRename(problem == "type" ? Json{{"kind", "bool"}, {"value", false}} : valid);
        if (problem == "arity")
        {
            source["args"].erase(1);
        }
        if (problem == "target")
        {
            document["declarations"][0]["annotations"] = Json::array({source});
        }
        else
        {
            document["declarations"][0]["fields"][0]["annotations"] = Json::array({source});
        }
        Volary::Core::Bind::Report report;
        if (problem == "conflict")
        {
            ASSERT_TRUE(Volary::Core::Bind::Annotations::add(document, "Movement::speed", "example::yaml_name",
                Json::array({stringValue("different")}), "Example", report));
        }
        const Volary::Core::Bind::Description index(document);
        Volary::Core::Bind::Annotations annotations(index, report);
        ASSERT_TRUE(annotations.addDefinition(renameDefinition()));
        EXPECT_FALSE(annotations.resolve());
        EXPECT_TRUE(report.failed());
    }
}

TEST(GeneratorAnnotations, EarlierErrorsDoNotSuppressLaterIndependentMeanings)
{
    Json document = description();
    document["declarations"][0]["fields"][0]["annotations"] = Json::array({
        sourceRename(Json{{"kind", "bool"}, {"value", false}})});
    document["declarations"][0]["fields"][1]["annotations"] = Json::array({
        sourceRename(stringValue("elapsed"))});
    const Volary::Core::Bind::Description index(document);
    Volary::Core::Bind::Report report;
    Volary::Core::Bind::Annotations annotations(index, report);
    ASSERT_TRUE(annotations.addDefinition(renameDefinition()));
    EXPECT_FALSE(annotations.resolve());
    EXPECT_TRUE(report.failed());
    EXPECT_EQ(annotations.find("Movement::speed", "example::yaml_name"), nullptr);
    EXPECT_NE(annotations.find("Movement::_elapsed", "example::yaml_name"), nullptr);
}

TEST(GeneratorAnnotations, ForeignTagsDoNotBecomeCNamesOrPurposes)
{
    Json document = description();
    for (Json& declaration : document["declarations"])
    {
        if (declaration.at("id") == "EntropyEngine::Core::Retain")
        {
            declaration = enumNode("EntropyEngine::Core::ReflectPurpose", "EntropyEngine::Core::ReflectPurpose",
                {{"EntropyEngine::Core::Retain", "Retain"}});
        }
    }
    Json marker = sourceRename(stringValue("movementSpeed"));
    marker["name"] = "entropy::function";
    marker["args"].push_back({{"value", {{"kind", "decl"}, {"id", "Other::Create"}, {"qualified", "Other::Create"}}}});
    marker["args"].push_back({{"value", stringValue("foreign")}});
    const Json purpose{{"value", {{"kind", "decl"}, {"id", "EntropyEngine::Core::Retain"}, {"qualified", "EntropyEngine::Core::Retain"}}}};
    marker["args"].push_back(purpose);
    Json tagged = functionNode("tagged", "tagged");
    tagged["annotations"] = Json::array({marker});
    document["declarations"].push_back(tagged);
    const Volary::Core::Bind::Description index(document);
    Volary::Core::Bind::Report report;
    Volary::Core::Bind::Annotations annotations(index, report);
    auto rename = renameDefinition();
    rename.marker = "entropy::function";
    rename.targets = {"function"};
    ASSERT_TRUE(annotations.addDefinition(rename));
    ASSERT_TRUE(annotations.addDefinition({"other::create", "entropy::function", "Other::Create", {"function"},
        {Volary::Core::Bind::Annotations::ArgumentKind::String}, {}}));
    ASSERT_TRUE(annotations.resolve());
    EXPECT_TRUE(report.diagnostics().empty());
    EXPECT_EQ(annotations.bindingMarker(marker).at("args"), Json::array({purpose}));
    EXPECT_EQ(marker.at("args").size(), 5u);

    Json unknown = marker;
    unknown["args"][2]["value"]["id"] = "serde::transfer";
    document["declarations"].back()["annotations"] = Json::array({unknown});
    const Volary::Core::Bind::Description unknownIndex(document);
    Volary::Core::Bind::Report unknownReport;
    Volary::Core::Bind::Annotations unknownAnnotations(unknownIndex, unknownReport);
    ASSERT_TRUE(unknownAnnotations.addDefinition(rename));
    EXPECT_FALSE(unknownAnnotations.resolve());
    // An unknown occurrence's extent is opaque. Later apparent tags may be
    // operands and cannot be guessed into a C contract.
    EXPECT_TRUE(unknownAnnotations.bindingMarker(unknown).at("args").empty());
    ASSERT_EQ(unknownReport.diagnostics().size(), 1u);
    EXPECT_NE(unknownReport.diagnostics().front().message.find("unclaimed operand"), std::string::npos);
    EXPECT_EQ(unknownReport.diagnostics().front().severity, "error");
}

TEST(GeneratorAnnotations, UnclaimedOperandHidingRegisteredTagIsAnError)
{
    const Json unknownOperand{{"value", {{"kind", "decl"}, {"id", "Different::Create"}, {"qualified", "Different::Create"}}}};
    const Json renameTag{{"value", {{"kind", "decl"}, {"id", "Example::YamlName"}, {"qualified", "Example::YamlName"}}}};
    const Json renameName{{"value", stringValue("speed")}};

    for (const bool hidesTag : {true, false}) {
        SCOPED_TRACE(hidesTag);
        Json marker{{"name", "entropy::function"}, {"args", Json::array()}};

        if (hidesTag) {
            marker["args"] = Json::array({unknownOperand, renameTag, renameName});
        } else {
            marker["args"] = Json::array({renameTag, renameName, unknownOperand});
        }

        Json document = description();
        Json tagged = functionNode("tagged", "tagged");
        tagged["annotations"] = Json::array({marker});
        document["declarations"].push_back(tagged);
        const Volary::Core::Bind::Description index(document);
        Volary::Core::Bind::Report report;
        Volary::Core::Bind::Annotations annotations(index, report);
        auto rename = renameDefinition();
        rename.marker = "entropy::function";
        rename.targets = {"function"};
        ASSERT_TRUE(annotations.addDefinition(rename));
        EXPECT_EQ(annotations.resolve(), !hidesTag);
        static_cast<void>(annotations.bindingMarker(marker));
        ASSERT_EQ(report.diagnostics().size(), 1u);
        const auto& diagnostic = report.diagnostics().front();
        EXPECT_NE(diagnostic.message.find("unclaimed operand"), std::string::npos) << diagnostic.message;

        if (hidesTag) {
            EXPECT_EQ(diagnostic.severity, "error");
            EXPECT_NE(diagnostic.message.find("this also prevents interpreting"), std::string::npos)
                << diagnostic.message;
        } else {
            EXPECT_EQ(diagnostic.severity, "warning");
        }
    }
}

TEST(GeneratorAnnotations, UnclaimedStringOperandIsReportedLikeEveryOtherUnclaimedOperand)
{
    Json marker{{"name", "entropy::function"},
                {"args", Json::array({Json{{"value", stringValue("serial")}}})}};
    Json document = description();
    Json tagged = functionNode("tagged", "tagged");
    tagged["annotations"] = Json::array({marker});
    document["declarations"].push_back(tagged);
    const Volary::Core::Bind::Description index(document);
    Volary::Core::Bind::Report report;
    Volary::Core::Bind::Annotations annotations(index, report);
    auto rename = renameDefinition();
    rename.marker = "entropy::function";
    rename.targets = {"function"};
    ASSERT_TRUE(annotations.addDefinition(rename));
    EXPECT_TRUE(annotations.resolve());
    static_cast<void>(annotations.bindingMarker(marker));
    ASSERT_EQ(report.diagnostics().size(), 1u);
    EXPECT_EQ(report.diagnostics().front().severity, "warning");
    EXPECT_NE(report.diagnostics().front().message.find("unclaimed operand"), std::string::npos);
}

TEST(GeneratorAnnotations, RegisteredOperandRangesPreserveCNamesOnEitherSide)
{
    Generator::Config config = parseConfig();
    config.select = {"entropy::function"};
    const auto described = Generator(config).describe();
    ASSERT_TRUE(described.succeeded);
    const Volary::Core::Bind::Description index(described.description);
    Volary::Core::Bind::Report report;
    Volary::Core::Bind::Annotations annotations(index, report);
    const Volary::Core::Bind::Annotations::Definition externalName{"example::external_name", "entropy::function", "Example::ExternalName",
        {"function"}, {Volary::Core::Bind::Annotations::ArgumentKind::String},
        [](const Json&, const Json& values, Volary::Core::Bind::Report&) { return values.at(0).at("value"); }};
    ASSERT_TRUE(annotations.addDefinition(externalName));
    ASSERT_TRUE(annotations.resolve());
    const Json completed = completedSelection(described.description, {externalName});
    EXPECT_EQ(completed.at("reflection").at("functions").size(), 2u);
}

TEST(GeneratorAnnotations, DeclaredForeignArgumentsRemainAvailableWithoutEnteringCGrammar)
{
    Generator::Config config = parseConfig();
    config.select = {"review::unknown"};
    const auto described = Generator(config).describe();
    ASSERT_TRUE(described.succeeded);
    const Volary::Core::Bind::Description index(described.description);
    Volary::Core::Bind::Report report;
    Volary::Core::Bind::Annotations annotations(index, report);
    ASSERT_TRUE(annotations.addDefinition(renameDefinition()));
    ASSERT_TRUE(annotations.resolve());
    bool inspected = false;
    for (const Json& declaration : described.description.at("declarations"))
    {
        if (declaration.value("qualified", std::string()) == "unregistered")
        {
            const Json& marker = declaration.at("annotations").at(0);
            EXPECT_TRUE(annotations.bindingMarker(marker).at("args").empty());
            ASSERT_EQ(marker.at("args").size(), 2u);
            EXPECT_EQ(marker.at("args").at(0).at("value").at("qualified"), "Example::Unrecognized");
            EXPECT_EQ(marker.at("args").at(1).at("value").at("value"), "preserved");
            inspected = true;
        }
    }
    ASSERT_TRUE(inspected);
    const Json completed = completedSelection(described.description, {renameDefinition()});
    EXPECT_EQ(completed.at("reflection").at("functions").size(), 1u);
}

TEST(GeneratorAnnotations, DeclaredReferenceOperandsAreNotReinterpretedAsTags)
{
    Json document = description();
    const Json reference{{"kind", "decl"}, {"id", "Example::Nested"}, {"qualified", "Example::Nested"}};
    document["declarations"][0]["fields"][0]["annotations"] = Json::array({sourceRename(reference)});
    Volary::Core::Bind::Report report;
    const Volary::Core::Bind::Description index(document);
    Volary::Core::Bind::Annotations annotations(index, report);
    auto definition = renameDefinition();
    definition.arguments = {Volary::Core::Bind::Annotations::ArgumentKind::Declaration};
    definition.interpret = {};
    ASSERT_TRUE(annotations.addDefinition(definition));
    ASSERT_TRUE(annotations.addDefinition({"example::nested", "example::other", "Example::Nested", {"field"}, {}, {}}));
    ASSERT_TRUE(annotations.resolve());
    EXPECT_EQ(annotations.find("Movement::speed", "example::nested"), nullptr);
    EXPECT_TRUE(annotations.bindingMarker(document["declarations"][0]["fields"][0]["annotations"][0]).at("args").empty());
}

TEST(GeneratorAnnotations, WholeMarkersStillRequireTheExactOperandCount)
{
    Json document = description();
    document["declarations"][0]["fields"][0]["annotations"] = Json::array({
        annotationNode("example::name", Json::array({
            stringValue("first"),
            stringValue("second")}))});
    Volary::Core::Bind::Report report;
    const Volary::Core::Bind::Description index(document);
    Volary::Core::Bind::Annotations annotations(index, report);
    ASSERT_TRUE(annotations.addDefinition({"example::name", "example::name", "", {"field"},
        {Volary::Core::Bind::Annotations::ArgumentKind::String}, {}}));
    EXPECT_FALSE(annotations.resolve());
}

TEST(GeneratorAnnotations, WholeMarkerSyntaxOwnsOperandsBeforeConventionalGrammar)
{
    Json document = description();
    document["declarations"][1]["location"] = Json{{"file", "component.h"}, {"line", 17}, {"column", 1}};
    document["declarations"].push_back(enumNode("Purposes", "EntropyEngine::Core::ReflectPurpose",
        {{"Retain", "Retain"}}));
    const Json marker = annotationNode("example::label", Json::array({stringValue("display label")}));
    document["declarations"][0]["annotations"] = Json::array({marker});
    Volary::Core::Bind::Annotations::Definition definition{"example::label", "example::label", "", {"record"},
        {Volary::Core::Bind::Annotations::ArgumentKind::String}};
    definition.owner = "Labels";

    Volary::Core::Bind::Report standaloneReport;
    const Json original = document;
    const Volary::Core::Bind::Description index(original);
    Volary::Core::Bind::Annotations standalone(index, standaloneReport);
    ASSERT_TRUE(standalone.addDefinition(definition));
    ASSERT_TRUE(standalone.resolve());
    ASSERT_NE(standalone.find("Movement", "example::label"), nullptr);
    EXPECT_EQ(*standalone.find("Movement", "example::label"),
        Json::array({stringValue("display label")}));
    EXPECT_TRUE(standalone.bindingMarker(marker).at("args").empty());

    Volary::Core::Bind::Report persistedReport;
    ASSERT_TRUE(Volary::Core::Bind::Annotations::addDefinition(document, definition, "Labels", persistedReport));
    const Json persisted = document;
    ASSERT_TRUE(Volary::Core::Bind::Annotations::addDefinition(document, definition, "Labels", persistedReport));
    EXPECT_EQ(document, persisted);
    const Json replayDocument = Json::parse(document.dump());
    const Volary::Core::Bind::Description replay(replayDocument);
    Volary::Core::Bind::Annotations reloaded(replay, persistedReport);
    ASSERT_TRUE(reloaded.addDefinition(definition));
    ASSERT_TRUE(reloaded.resolve());
    EXPECT_EQ(reloaded.json(), standalone.json());
    EXPECT_TRUE(reloaded.bindingMarker(marker).at("args").empty());

    for (const bool tagged : {false, true})
    {
        for (const bool wholeFirst : {false, true})
        {
            Volary::Core::Bind::Report conflictReport;
            Volary::Core::Bind::Annotations conflicting(index, conflictReport);
            Volary::Core::Bind::Annotations::Definition other = definition;
            other.name = "example::other_label";
            if (tagged)
            {
                other.tag = "Example::YamlName";
            }
            ASSERT_TRUE(conflicting.addDefinition(wholeFirst ? definition : other));
            EXPECT_FALSE(conflicting.addDefinition(wholeFirst ? other : definition));
            ASSERT_FALSE(conflictReport.diagnostics().empty());
            EXPECT_NE(conflictReport.diagnostics().back().message.find("conflicting registration"), std::string::npos);
            if (tagged && wholeFirst)
            {
                EXPECT_EQ(conflictReport.diagnostics().back().file, "component.h");
                EXPECT_EQ(conflictReport.diagnostics().back().line, 17u);
            }
        }
    }
}

TEST(GeneratorAnnotations, NumericOperandsValidateSyntaxWithoutNarrowingCompilerPrecision)
{
    struct Case
    {
        Volary::Core::Bind::Annotations::ArgumentKind kind;
        const char* spelling;
        const char* value;
        bool accepted;
    };
    using Kind = Volary::Core::Bind::Annotations::ArgumentKind;
    const Case cases[] = {
        {Kind::UnsignedInteger, "uint", "0", true},
        {Kind::UnsignedInteger, "uint", "340282366920938463463374607431768211455", true},
        {Kind::Integer, "int", "-170141183460469231731687303715884105728", true},
        {Kind::Integer, "int", "-0", true},
        {Kind::FloatingPoint, "float", "1.18973149535723176508575932662800702E+4932", true},
        {Kind::FloatingPoint, "float", "-0", true},
        {Kind::FloatingPoint, "float", "0.00000000000000000000000000000000000000001", true},
        {Kind::FloatingPoint, "float", "+Inf", true},
        {Kind::FloatingPoint, "float", "-inf", true},
        {Kind::FloatingPoint, "float", "NaN", true},
        {Kind::FloatingPoint, "float", "-nan", true},
        {Kind::UnsignedInteger, "uint", "-12garbage", false},
        {Kind::UnsignedInteger, "uint", "-1", false},
        {Kind::UnsignedInteger, "uint", "+1", false},
        {Kind::Integer, "int", "", false},
        {Kind::Integer, "int", "-", false},
        {Kind::Integer, "int", "12garbage", false},
        {Kind::Integer, "int", " 12", false},
        {Kind::Integer, "int", "1.0", false},
        {Kind::FloatingPoint, "float", "1e+", false},
        {Kind::FloatingPoint, "float", "1.0f", false},
        {Kind::FloatingPoint, "float", "NaNx", false},
        {Kind::FloatingPoint, "float", ".", false},
        {Kind::FloatingPoint, "float", "1.2 trailing", false}};
    for (const Case& test : cases)
    {
        for (bool programmatic : {false, true})
        {
            SCOPED_TRACE(test.value);
            SCOPED_TRACE(programmatic);
            Json document = description();
            const Json value{{"kind", test.spelling}, {"value", test.value}};
            Volary::Core::Bind::Report report;
            if (programmatic)
            {
                ASSERT_TRUE(Volary::Core::Bind::Annotations::add(document, "Movement::speed", "example::number",
                                                  Json::array({value}), "Example", report));
            }
            else
            {
                document["declarations"][0]["fields"][0]["annotations"] = Json::array({
                    annotationNode("example::number", Json::array({value}))});
            }
            const Volary::Core::Bind::Description index(document);
            Volary::Core::Bind::Annotations annotations(index, report);
            ASSERT_TRUE(annotations.addDefinition({"example::number", "example::number", "", {"field"}, {test.kind}, {}}));
            EXPECT_EQ(annotations.resolve(), test.accepted);
            if (test.accepted)
            {
                ASSERT_NE(annotations.find("Movement::speed", "example::number"), nullptr);
                EXPECT_EQ(*annotations.find("Movement::speed", "example::number"), Json::array({value}));
            }
        }
    }
}

TEST(GeneratorDescription, SharedAdmissionRejectsBrokenFactsAndPreservesOpaquePayloads)
{
    const auto extracted = Generator(parseConfig()).describe();
    ASSERT_TRUE(extracted.succeeded);
    const Json source = Json::parse(extracted.description.dump());
    size_t recordIndex = 0;
    while (recordIndex < source.at("declarations").size() &&
           source.at("declarations").at(recordIndex).value("qualified", "") != "Movement")
    {
        ++recordIndex;
    }
    ASSERT_LT(recordIndex, source.at("declarations").size());
    for (const std::string defect : {"duplicate_member", "dangling_reference", "unknown_type", "missing_pointee",
                                     "null_type", "argument_without_type", "head_without_identity", "malformed_kind",
                                     "malformed_field", "malformed_method", "malformed_enumerator",
                                     "malformed_field_name", "missing_field_type", "malformed_fields",
                                     "dangling_selected_destructor", "malformed_type_identity", "empty_type_identity",
                                     "unknown_key", "missing_required_key", "missing_name_hidden",
                                     "doc_on_non_declaration"})
    {
        Json document = source;
        Json& fields = document["declarations"][recordIndex]["fields"];
        ASSERT_GE(fields.size(), 2u);
        if (defect == "unknown_key")
        {
            document["declarations"][recordIndex]["invented_fact"] = true;
        }
        else if (defect == "doc_on_non_declaration")
        {
            ASSERT_TRUE(fields[0].contains("location"));
            fields[0]["location"]["doc"] = {{"injected", true}};
        }
        else if (defect == "missing_required_key")
        {
            fields[0].erase("static");
        }
        else if (defect == "missing_name_hidden")
        {
            document["declarations"][recordIndex].erase("name_hidden");
        }
        else if (defect == "malformed_type_identity")
        {
            fields[0]["type"]["canonical_identity"] = 42;
        }
        else if (defect == "empty_type_identity")
        {
            fields[0]["type"]["unqualified_identity"] = "";
        }
        else if (defect == "malformed_field_name")
        {
            fields[0]["name"] = 42;
        }
        else if (defect == "missing_field_type")
        {
            fields[0].erase("type");
        }
        else if (defect == "malformed_fields")
        {
            document["declarations"][recordIndex]["fields"] = 42;
        }
        else if (defect == "dangling_selected_destructor")
        {
            document["declarations"][recordIndex]["destructor"]["id"] = "destructor:Missing";
        }
        else if (defect == "malformed_field")
        {
            fields[0]["kind"] = 42;
        }
        else if (defect == "malformed_method")
        {
            document["declarations"][recordIndex]["methods"] = Json::array({Json{{"kind", 42},
                {"id", "method:Malformed"}, {"template", {{"primary", "missing:Primary"}}}}});
        }
        else if (defect == "malformed_enumerator")
        {
            document["declarations"].push_back(Json{{"kind", "enum"}, {"id", "enum:Malformed"},
                {"enumerators", Json::array({42})}});
        }
        else if (defect == "malformed_kind")
        {
            document["declarations"][recordIndex]["kind"] = 42;
            document["declarations"][recordIndex]["template"] = {{"id", "missing:Primary"}};
        }
        else if (defect == "duplicate_member")
        {
            fields[1]["id"] = fields[0]["id"];
        }
        else if (defect == "dangling_reference")
        {
            fields[0]["type"] = recordType("missing:Record", "Missing");
        }
        else if (defect == "unknown_type")
        {
            fields[0]["type"]["kind"] = "not_a_type";
        }
        else if (defect == "missing_pointee")
        {
            fields[0]["type"] = {{"kind", "pointer"}};
        }
        else if (defect == "null_type")
        {
            fields[0]["type"] = nullptr;
        }
        else if (defect == "argument_without_type")
        {
            fields[0]["type"] = {{"kind", "dependent_specialization"}, {"name", "Box"},
                                  {"args", Json::array({Json{{"kind", "type"}, {"defaulted", false}}})}};
        }
        else
        {
            fields[0]["type"] = {{"kind", "dependent_specialization"}, {"name", "Box"},
                                  {"args", Json::array()}, {"head", {{"kind", "declaration"}}}};
        }
        Volary::Core::Bind::Report report;
        EXPECT_FALSE(Volary::Core::Bind::Description::validate(document, report)) << defect;
        EXPECT_TRUE(report.failed()) << defect;

        if (defect == "unknown_key") {
            EXPECT_NE(report.diagnostics().front().message.find("invented_fact is not permitted"), std::string::npos);
        } else if (defect == "missing_required_key") {
            EXPECT_NE(report.diagnostics().front().message.find("requires 'static'"), std::string::npos);
        } else if (defect == "missing_name_hidden") {
            EXPECT_NE(report.diagnostics().front().message.find("requires 'name_hidden'"), std::string::npos);
        }
    }
    Json document = source;
    document["declarations"][recordIndex]["doc"] = {{"params", {{"inherited_from", "not a reference"}}}};
    const std::string id = document["declarations"][recordIndex]["id"];
    document["extensions"] = {{"facts", {{"Opaque", {{"provenance", "clang"},
        {"declarations", {{id, {{"id", "not a reference"}, {"kind", "decl"},
                               {"inherited_from", "not a reference"}}}}}}}}}, {"annotations", Json::array()}};
    Volary::Core::Bind::Report report;
    EXPECT_TRUE(Volary::Core::Bind::Description::validate(document, report));
}

TEST(GeneratorDescription, BuiltinHeadsPreserveTypedJsonAndExtensionParity)
{
    Json document = description();
    document["declarations"][0]["fields"][0]["name"] = "speed";
    document["declarations"][0]["fields"][1]["name"] = "_elapsed";
    document["declarations"][0]["fields"][1]["type"] = builtinType("float");
    Json makeIntegerSequence = typeNode("dependent_specialization", "__make_integer_seq");
    makeIntegerSequence["name"] = "__make_integer_seq";
    makeIntegerSequence["args"] = Json::array();
    makeIntegerSequence["head"] = Json{{"kind", "builtin"}, {"name", "__make_integer_seq"}};
    document["declarations"][0]["fields"][0]["type"] = makeIntegerSequence;
    for (const bool extended : {false, true})
    {
        if (extended)
        {
            document["extensions"] = {{"facts", Json::object()}, {"annotations", Json::array()}};
        }
        Volary::Core::Bind::Report report;
        ASSERT_TRUE(Volary::Core::Bind::Description::validate(document, report));
        const Json replayed = Json::parse(document.dump());
        Volary::Core::Bind::Report replayReport;
        ASSERT_TRUE(Volary::Core::Bind::Description::validate(replayed, replayReport));
        const Volary::Core::Bind::Description fresh(document);
        const Volary::Core::Bind::Description replay(replayed);
        const auto freshType = fresh.declaration("Movement").fields()[0].type();
        const auto replayType = replay.declaration("Movement").fields()[0].type();
        EXPECT_EQ(freshType.json(), replayType.json());
        EXPECT_EQ(freshType.json().at("head").at("kind"), "builtin");
        EXPECT_EQ(freshType.json().at("head").at("name"), "__make_integer_seq");
    }
    document.erase("extensions");
    document["declarations"][0]["fields"][0]["type"]["head"].erase("name");
    Volary::Core::Bind::Report missingReport;
    EXPECT_FALSE(Volary::Core::Bind::Description::validate(document, missingReport));
}

TEST(GeneratorDescription, CompletedReflectionEnvelopeHasTypedJsonReplayAndCheckedReferences)
{
    Json document = description();
    document["declarations"][0]["fields"][0]["name"] = "speed";
    document["declarations"][0]["fields"][1]["name"] = "_elapsed";
    document["declarations"][0]["fields"][0]["type"] = builtinType("float");
    document["declarations"][0]["fields"][1]["type"] = builtinType("float");
    const Json value = {{"opaque", {{"id", "not a source reference"}}}};
    document["reflection"] = {{"format_version", 1},
        {"annotation_facts", {{"declarations", Json::object()}, {"additions", Json::array()},
            {"markers", Json::array()}, {"vocabulary", Json::array()}}},
        {"annotations", {{"Movement", {{"example::label", {{"value", value}, {"provenance", Json::array()},
            {"marker", "example::api"}, {"tag", "Example::Label"}}}}}}},
        {"selection", {{"Movement", Json::array({"describe"})}}},
        {"records", Json::array({Json{{"id", "Movement"}, {"public_name", "Movement"}, {"compact_id", "example"},
            {"aliases", Json::array()}, {"fields", Json::array({"Movement::speed"})},
            {"marked", true}, {"markers", Json::array({"example::api"})},
            {"public_fields", Json::array({"Movement::speed"})}}})},
        {"functions", Json::array()}};
    Volary::Core::Bind::Report report;
    ASSERT_TRUE(Volary::Core::Bind::Description::validate(document, report));
    const Json replayed = Json::parse(document.dump());
    Volary::Core::Bind::Report replayReport;
    ASSERT_TRUE(Volary::Core::Bind::Description::validate(replayed, replayReport));
    const Volary::Core::Bind::Description fresh(document);
    const Volary::Core::Bind::Description replay(replayed);
    ASSERT_NE(fresh.reflectionRecord("Movement"), nullptr);
    ASSERT_NE(replay.reflectionRecord("Movement"), nullptr);
    EXPECT_EQ(*fresh.reflectionRecord("Movement"), *replay.reflectionRecord("Movement"));
    ASSERT_NE(fresh.annotation("Movement", "example::label"), nullptr);
    ASSERT_NE(replay.annotation("Movement", "example::label"), nullptr);
    EXPECT_EQ(*fresh.annotation("Movement", "example::label"), value);
    EXPECT_EQ(*fresh.annotation("Movement", "example::label"), *replay.annotation("Movement", "example::label"));
    for (const std::string defect : {"record_reference", "selection_reference", "missing_container", "wrong_name",
                                   "vocabulary_shape", "vocabulary_reference"})
    {
        Json invalid = document;
        if (defect == "record_reference")
        {
            invalid["reflection"]["records"][0]["fields"][0] = "Missing::field";
        }
        else if (defect == "selection_reference")
        {
            invalid["reflection"]["selection"]["Missing"] = Json::array({"describe"});
        }
        else if (defect == "missing_container")
        {
            invalid["reflection"].erase("annotations");
        }
        else if (defect == "vocabulary_shape")
        {
            invalid["reflection"]["annotation_facts"]["vocabulary"].push_back(Json{{"name", "incomplete"}});
        }
        else if (defect == "vocabulary_reference")
        {
            invalid["reflection"]["annotation_facts"]["vocabulary"].push_back(Json{
                {"name", "missing"}, {"owner", "Example"}, {"marker", "example::api"},
                {"tag", "Missing::tag"}, {"targets", {"record"}}, {"arguments", Json::array()},
                {"composite", false}, {"role", ""}});
        }
        else
        {
            invalid["reflection"]["records"][0]["public_name"] = 42;
        }
        Volary::Core::Bind::Report invalidReport;
        EXPECT_FALSE(Volary::Core::Bind::Description::validate(invalid, invalidReport)) << defect;
    }
    Json missing = document;
    Json& field = missing["declarations"][0]["fields"][0];
    Json missingReference = annotationNode("example::api", Json::array({
        Json{{"kind", "decl"}, {"id", "Missing"}, {"qualified", "Missing"}, {"specialization", false}},
        Json{{"kind", "decl"}, {"id", "Missing"}, {"qualified", "Missing"}, {"specialization", false}}}));
    missingReference["location"] = Json{{"file", "component.h"}, {"line", 12}, {"column", 5}};
    field["annotations"] = Json::array({missingReference});
    field["doc"] = {{"text", "opaque"}, {"id", "NotAReference"}};
    Volary::Core::Bind::Report referenceReport;
    EXPECT_FALSE(Volary::Core::Bind::Description::validate(missing, referenceReport));
    ASSERT_EQ(referenceReport.diagnostics().size(), 1u);
    EXPECT_EQ(referenceReport.diagnostics()[0].file, "component.h");
    EXPECT_EQ(referenceReport.diagnostics()[0].line, 12u);
    EXPECT_NE(referenceReport.diagnostics()[0].message.find("Missing"), std::string::npos);

    Json unknownTarget = description();
    Volary::Core::Bind::Report additionReport;
    ASSERT_TRUE(Volary::Core::Bind::Annotations::add(unknownTarget, "Movement", "example::label", Json::array(),
                                     "Example", additionReport));
    unknownTarget["extensions"]["annotations"][0]["target"] = "Missing";
    EXPECT_FALSE(Volary::Core::Bind::Description::validate(unknownTarget, additionReport));
    ASSERT_EQ(additionReport.diagnostics().size(), 1u);
    EXPECT_NE(additionReport.diagnostics()[0].message.find("example::label"), std::string::npos);
    EXPECT_NE(additionReport.diagnostics()[0].message.find("Example"), std::string::npos);
    EXPECT_NE(additionReport.diagnostics()[0].message.find("Missing"), std::string::npos);
}

TEST_F(TemplateAdmissionTest, CompletedReflectionRetainsExplicitAndInheritedAliasRootsAcrossReplay)
{
    const auto header = _directory / "Closure.h";
    {
        std::ofstream source(header);
        source << R"(
namespace closure {
template<class T> struct Family { T value; };
using Explicit = Family<double>;
template<class T> struct [[clang::annotate("closure::api")]] Box {
    [[clang::annotate("closure::api")]] T value;
};
using IntBox = Box<int>;
template<class T> struct Base { [[clang::annotate("closure::api")]] T result(); };
using HiddenBase = Base<IntBox>;
struct [[clang::annotate("closure::api")]] Derived : HiddenBase {};
struct [[clang::annotate("closure::api")]] FieldDerived : IntBox {};
[[clang::annotate("closure::api")]] int freeFunction();
struct Owner { int value; };
template<auto Value> struct Values { struct Inner { int value; }; using Alias = Inner; };
struct [[clang::annotate("closure::api")]] TypedOwners {
    [[clang::annotate("closure::api")]] Values<nullptr>::Inner nullValue;
    [[clang::annotate("closure::api")]] Values<static_cast<int*>(nullptr)>::Alias pointerValue;
    [[clang::annotate("closure::api")]] Values<static_cast<const int*>(nullptr)>::Inner constPointerValue;
    [[clang::annotate("closure::api")]] Values<static_cast<int (*)()>(nullptr)>::Inner functionValue;
    [[clang::annotate("closure::api")]] Values<static_cast<int Owner::*>(nullptr)>::Inner memberValue;
    [[clang::annotate("closure::api")]] Values<1>::Inner signedValue;
    [[clang::annotate("closure::api")]] Values<1u>::Inner unsignedValue;
};
}
)";
    }
    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe = {"closure::Explicit"};
    settings.select = {"closure::api"};
    settings.targets = {"ReflectionCapture"};
    Json captured;
    settings.modules = {[&captured] { return std::make_unique<ReflectionCapture>(captured); }};
    const auto extracted = Generator(settings).describe();
    ASSERT_TRUE(extracted.succeeded);
    const auto generated = Generator(settings).generate(extracted.description);
    for (const auto& diagnostic : generated.diagnostics)
    {
        EXPECT_NE(diagnostic.severity, "error") << diagnostic.message;
    }
    ASSERT_TRUE(generated.succeeded);
    const Json fresh = captured;
    const Volary::Core::Bind::Description facts(fresh);
    const Json* explicitAlias = facts.find("alias:closure::Explicit");
    ASSERT_NE(explicitAlias, nullptr);
    const std::string explicitId = explicitAlias->at("target").at("id");
    const Json* explicitRecord = facts.reflectionRecord(explicitId);
    ASSERT_NE(explicitRecord, nullptr);
    EXPECT_EQ(explicitRecord->at("public_name"), "closure::Explicit");
    EXPECT_NE(std::find(fresh.at("reflection").at("selection").at(explicitId).begin(),
                        fresh.at("reflection").at("selection").at(explicitId).end(), "describe"),
              fresh.at("reflection").at("selection").at(explicitId).end());
    const Json* box = facts.reflectionRecord("record:closure::Box<int>");
    ASSERT_NE(box, nullptr);
    EXPECT_EQ(box->at("public_name"), "closure::IntBox");
    const Json& functions = fresh.at("reflection").at("functions");
    EXPECT_NE(std::find(functions.begin(), functions.end(), "function:closure::freeFunction()"), functions.end());
    EXPECT_EQ(std::find(functions.begin(), functions.end(), "field:closure::Box<int>::value"), functions.end());

    const Json* typedOwners = facts.find("record:closure::TypedOwners");
    ASSERT_NE(typedOwners, nullptr);
    const std::map<std::string, std::string> expectedNames{
        {"nullValue", "closure::Values<nullptr>::Inner"},
        {"pointerValue", "closure::Values<static_cast<int*>(nullptr)>::Inner"},
        {"constPointerValue", "closure::Values<static_cast<const int*>(nullptr)>::Inner"},
        {"functionValue", "closure::Values<static_cast<int (*)()>(nullptr)>::Inner"},
        {"memberValue", "closure::Values<static_cast<int (::closure::Owner::*)>(nullptr)>::Inner"},
        {"signedValue", "closure::Values<1>::Inner"},
        {"unsignedValue", "closure::Values<1u>::Inner"}};
    std::set<std::string> compactIds;
    for (const Json& field : typedOwners->at("fields"))
    {
        const Json& type = Volary::Core::Bind::Description::innermostSugar(field.at("type"));
        const Json* reflected = facts.reflectionRecord(type.at("id").get<std::string>());
        ASSERT_NE(reflected, nullptr);
        EXPECT_EQ(reflected->at("public_name"), expectedNames.at(field.at("name").get<std::string>()));
        EXPECT_TRUE(compactIds.insert(reflected->at("compact_id").get<std::string>()).second);
    }
    EXPECT_EQ(compactIds.size(), expectedNames.size());

    Json nullableLookup = extracted.description;
    for (Json& declaration : nullableLookup.at("declarations"))
    {
        const auto lookups = declaration.find("member_lookup");
        if (lookups != declaration.end() && lookups->is_array())
        {
            for (Json& lookup : *lookups)
            {
                for (Json& member : lookup.at("members"))
                {
                    member["access"] = nullptr;
                }
            }
        }
    }
    EXPECT_TRUE(Generator(settings).generate(nullableLookup).succeeded);

    const auto report = std::find_if(generated.files.begin(), generated.files.end(), [](const auto& file)
    {
        return file.relativePath.ends_with(".bound.json");
    });
    ASSERT_NE(report, generated.files.end());
    Json replay = Json::parse(report->contents).at("products").at("Reflect");
    EXPECT_EQ(replay, fresh);
    replay["reflection"]["records"][0]["public_name"] = "CallerSuppliedName";
    std::filesystem::remove(header);
    const auto regenerated = Generator(settings).generate(replay);
    ASSERT_TRUE(regenerated.succeeded);
    EXPECT_EQ(captured, fresh);
}

TEST_F(TemplateAdmissionTest, AggregateDependenciesAdmitWrapperCallsWithoutSelectingIncidentalFields)
{
    const auto header = _directory / "AggregateDependencies.h";
    {
        std::ofstream source(header);
        source << R"(
namespace EntropyEngine::Core {
enum ReflectPurpose { Retain, Release, Adopt };
}
namespace closure {
using enum EntropyEngine::Core::ReflectPurpose;
class Counted {
public:
    Counted() = default;
    Counted(const Counted&) = delete;
    [[clang::annotate("closure::api", Retain)]] void retain() const noexcept;
    [[clang::annotate("closure::api", Release)]] void release() const noexcept;
};
class [[clang::annotate("closure::api")]] DirectCounted : public Counted {};
class [[clang::annotate("closure::api")]] NestedCounted : public Counted {};
class PublicOnly {};
class PrivateOnly {};
class StaticOnly {};
template<class T> class Ptr {
public:
    Ptr() = default;
    [[clang::annotate("closure::api", Adopt)]] explicit Ptr(T* value);
    [[clang::annotate("closure::api")]] T* get() const;
};
struct Direct {
    Ptr<DirectCounted> value;
};
struct StaticAggregate { static Ptr<StaticOnly> ignored; };
struct Inner { Ptr<NestedCounted> value; };
struct Nested { Inner inner; };
struct [[clang::annotate("closure::api")]] PublicOpaque { Ptr<PublicOnly> ignored; };
class [[clang::annotate("closure::api")]] PrivateOpaque { Ptr<PrivateOnly> ignored; };
struct Internal {};
template<class T> struct [[clang::annotate("closure::api")]] WeakLike {
    [[clang::annotate("closure::api")]] WeakLike() = default;
    [[clang::annotate("closure::api")]] WeakLike(const WeakLike&) = default;
};
struct HiddenBase { WeakLike<Internal> ignored; };
class [[clang::annotate("closure::api")]] InheritedOpaque : public HiddenBase {};
struct Payload { int value; };
[[clang::annotate("closure::api")]] Direct makeDirect();
[[clang::annotate("closure::api")]] Nested makeNested();
[[clang::annotate("closure::api")]] Payload makePayload();
}
)";
    }
    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe.clear();
    settings.select = {"closure::api"};
    settings.prefix = "Test";
    settings.moduleDir = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path().parent_path().parent_path() /
        "tools/entropy-reflect/modules";
    Json captured;
    settings.modules = {[&captured] { return std::make_unique<ReflectionCapture>(captured); }};
    settings.targets = {"ReflectionCapture", "Swig"};
    const auto described = Generator(settings).describe();
    ASSERT_TRUE(described.succeeded);
    const auto generated = Generator(settings).generate(Json::parse(described.description.dump()));
    for (const auto& diagnostic : generated.diagnostics)
    {
        EXPECT_NE(diagnostic.severity, "error") << diagnostic.message;
    }
    ASSERT_TRUE(generated.succeeded);
    const Volary::Core::Bind::Description facts(captured);
    const Json& functions = captured.at("reflection").at("functions");
    for (const std::string aggregate : {"Direct", "Inner", "Nested"})
    {
        SCOPED_TRACE(aggregate);
        const std::string id = "record:closure::" + aggregate;
        const Json* reflected = facts.reflectionRecord(id);
        ASSERT_NE(reflected, nullptr);
        EXPECT_FALSE(reflected->at("marked"));
        EXPECT_TRUE(reflected->at("fields").empty());
        EXPECT_EQ(reflected->at("public_fields").size(), 1u);
        if (aggregate == "Nested")
        {
            continue;
        }
        const Json* record = facts.find(id);
        ASSERT_NE(record, nullptr);
        const std::string wrapperId = Volary::Core::Bind::Description::recordIdOf(record->at("fields").front().at("type"));
        ASSERT_FALSE(wrapperId.empty());
        ASSERT_NE(facts.reflectionRecord(wrapperId), nullptr);
        const Json* wrapper = facts.find(wrapperId);
        ASSERT_NE(wrapper, nullptr);
        size_t purposes = 0;
        for (const char* collection : {"constructors", "methods"})
        {
            for (const Json& member : wrapper->at(collection))
            {
                if (facts.hasMarker(member, "closure::api"))
                {
                    ++purposes;
                    EXPECT_NE(std::find(functions.begin(), functions.end(), member.at("id")), functions.end());
                }
            }
        }
        EXPECT_EQ(purposes, 2u);
    }
    std::string inheritedWrapperId;
    for (const std::string owner : {"PublicOpaque", "PrivateOpaque", "HiddenBase"})
    {
        SCOPED_TRACE(owner);
        const Json* record = facts.find("record:closure::" + owner);
        ASSERT_NE(record, nullptr);
        size_t ignoredFields = 0;
        for (const Json& field : record->at("fields"))
        {
            if (field.at("name") != "ignored")
            {
                continue;
            }
            ++ignoredFields;
            const std::string wrapperId = Volary::Core::Bind::Description::recordIdOf(field.at("type"));
            ASSERT_FALSE(wrapperId.empty());
            EXPECT_EQ(facts.reflectionRecord(wrapperId), nullptr);
            if (owner == "HiddenBase")
            {
                inheritedWrapperId = wrapperId;
            }
        }
        EXPECT_EQ(ignoredFields, 1u);
        const Json* reflected = facts.reflectionRecord(record->at("id").get<std::string>());
        ASSERT_NE(reflected, nullptr);
        EXPECT_TRUE(reflected->at("fields").empty());
    }

    settings.targets = {"ReflectionCapture"};
    Json missingFacts = Json::parse(described.description.dump());
    bool changed = false;
    for (Json& declaration : missingFacts.at("declarations"))
    {
        if (declaration.at("id") == "record:closure::Payload")
        {
            declaration["facts"] = nullptr;
            changed = true;
        }
    }
    ASSERT_TRUE(changed);
    Volary::Core::Bind::Report replayReport;
    ASSERT_TRUE(Volary::Core::Bind::Description::validate(missingFacts, replayReport));
    EXPECT_NO_THROW(
    {
        const auto replayed = Generator(settings).generate(missingFacts);
        EXPECT_TRUE(replayed.succeeded);
    });

    // Static fields are excluded from structural Reflection without requiring a C mirror form.
    settings.describe = {"closure::StaticAggregate"};
    const auto staticDescription = Generator(settings).describe();
    ASSERT_TRUE(staticDescription.succeeded);
    const auto staticResult = Generator(settings).generate(Json::parse(staticDescription.description.dump()));
    ASSERT_TRUE(staticResult.succeeded);
    const Volary::Core::Bind::Description staticFacts(captured);
    const Json* staticRecord = staticFacts.find("record:closure::StaticAggregate");
    ASSERT_NE(staticRecord, nullptr);
    ASSERT_EQ(staticRecord->at("fields").size(), 1u);
    EXPECT_TRUE(staticRecord->at("fields").front().at("static"));
    const std::string staticWrapperId = Volary::Core::Bind::Description::recordIdOf(staticRecord->at("fields").front().at("type"));
    ASSERT_FALSE(staticWrapperId.empty());
    EXPECT_EQ(staticFacts.reflectionRecord(staticWrapperId), nullptr);
    const Json* staticReflection = staticFacts.reflectionRecord(staticRecord->at("id").get<std::string>());
    ASSERT_NE(staticReflection, nullptr);
    EXPECT_TRUE(staticReflection->at("fields").empty());
    EXPECT_TRUE(staticReflection->at("public_fields").empty());
    settings.describe.clear();

    // Reach the same base through nested values after its base-only traversal.
    {
        std::ofstream source(header, std::ios::app);
        source << R"(
namespace closure {
struct BaseValue { HiddenBase base; };
struct DelayedValue { BaseValue value; };
[[clang::annotate("closure::api")]] DelayedValue baseValue();
}
)";
    }
    const auto exposed = Generator(settings).describe();
    ASSERT_TRUE(exposed.succeeded);
    const auto exposedResult = Generator(settings).generate(Json::parse(exposed.description.dump()));
    ASSERT_TRUE(exposedResult.succeeded);
    const Volary::Core::Bind::Description exposedFacts(captured);
    ASSERT_FALSE(inheritedWrapperId.empty());
    ASSERT_NE(exposedFacts.reflectionRecord(inheritedWrapperId), nullptr);
    const Json* inheritedWrapper = exposedFacts.find(inheritedWrapperId);
    ASSERT_NE(inheritedWrapper, nullptr);
    const Json& exposedFunctions = captured.at("reflection").at("functions");
    size_t exposedConstructors = 0;
    for (const Json& constructor : inheritedWrapper->at("constructors"))
    {
        if (exposedFacts.hasMarker(constructor, "closure::api"))
        {
            ++exposedConstructors;
            EXPECT_NE(std::find(exposedFunctions.begin(), exposedFunctions.end(), constructor.at("id")), exposedFunctions.end());
        }
    }
    EXPECT_EQ(exposedConstructors, 2u);
}

TEST(GeneratorDescription, ValidationRejectsAnOlderFormatVersion)
{
    Json document = description();
    document["format_version"] = Volary::Core::Bind::Description::FORMAT_VERSION - 1;
    Volary::Core::Bind::Report versionReport;
    EXPECT_FALSE(Volary::Core::Bind::Description::validate(document, versionReport));
    ASSERT_FALSE(versionReport.diagnostics().empty());
    EXPECT_NE(versionReport.diagnostics().front().message.find("description requires format_version 6"), std::string::npos);
}

TEST(GeneratorDescription, ExtensionEnvelopeRejectsUnknownTargets)
{
    Json document = description();
    document["extensions"] = {{"facts", Json::object()}, {"annotations", Json::array()}};
    document["extensions"]["facts"]["Example"] = {{"provenance", "clang"},
        {"declarations", {{"Missing", Json::object()}}}};
    Volary::Core::Bind::Report targetReport;
    EXPECT_FALSE(Volary::Core::Bind::Description::validate(document, targetReport));
}

TEST(GeneratorDescription, ReplayValidationRejectsEachInconsistentFact)
{
    Json base = description();
    base["declarations"][0]["layout"] = {{"size", 8}, {"align", 4}};
    base["declarations"][0]["fields"][0]["offset_bits"] = 0;
    base["declarations"][0]["fields"][1]["offset_bits"] = 32;
    Json mode = enumNode("Mode", "Mode", {{"Mode::A", "A"}});
    mode["conversion_range"] = {{"min", "0"}, {"max", "0"}};
    base["declarations"].push_back(mode);
    Volary::Core::Bind::Report control;
    ASSERT_TRUE(Volary::Core::Bind::Description::validate(base, control));

    struct Mutation {
        std::string label;
        std::function<void(Json&)> apply;
        std::string expected;
    };

    const std::vector<Mutation> mutations = {
        {"int value pattern",
         [](Json& document) { document["declarations"].back()["enumerators"][0]["value"]["value"]["value"] = "007"; },
         "outside its pattern"},
        {"uint value pattern",
         [](Json& document) {
             document["declarations"].back()["enumerators"][0]["value"]["value"] = {{"kind", "uint"}, {"value", "-1"}};
         },
         "outside its pattern"},
        {"float value pattern",
         [](Json& document) {
             document["declarations"].back()["enumerators"][0]["value"]["value"] = {{"kind", "float"}, {"value", "abc"}};
         },
         "outside its pattern"},
        {"count minimum",
         [](Json& document) { document["declarations"][0]["layout"]["size"] = -1; },
         "below its minimum"},
        {"identifier name",
         [](Json& document) { document["declarations"][0]["fields"][0]["name"] = "9bad"; },
         "outside its pattern"},
        {"align power of two",
         [](Json& document) { document["declarations"][0]["layout"]["align"] = 3; },
         "layout align 3 is not a power of two"},
        {"offset multiple of 8",
         [](Json& document) { document["declarations"][0]["fields"][1]["offset_bits"] = 12; },
         "offset_bits 12 is not a multiple of 8"},
        {"bit width bound",
         [](Json& document) { document["declarations"][0]["fields"][1]["bit_width"] = 40; },
         "bit_width 40 exceeds its type's 32 bits"},
        {"conversion range",
         [](Json& document) { document["declarations"].back()["conversion_range"] = {{"min", "5"}, {"max", "1"}}; },
         "conversion_range min 5 exceeds max 1"},
        {"enumerator range",
         [](Json& document) {
             document["declarations"].back()["enumerators"][0]["value"]["value"]["value"] = "999999999999";
         },
         "value 999999999999 is outside its enum's underlying type"},
        {"qualified scope",
         [](Json& document) { document["declarations"].back()["qualified"] = "Wrong::Mode"; },
         "qualified 'Wrong::Mode' does not match its scope"},
        {"missing builtin",
         [](Json& document) { document["declarations"][0]["fields"][0]["type"] = builtinType("double"); },
         "builtin 'double' is referenced but missing from target.builtins"},
        {"host path location",
         [](Json& document) {
             document["declarations"][0]["fields"][0]["location"] = {{"file", "/abs/file.h"}, {"line", 1}, {"column", 1}};
         },
         "location file '/abs/file.h' is a host path"}};

    for (const Mutation& mutation : mutations) {
        SCOPED_TRACE(mutation.label);
        Json document = base;
        mutation.apply(document);
        Volary::Core::Bind::Report report;
        EXPECT_FALSE(Volary::Core::Bind::Description::validate(document, report));
        bool found = false;

        for (const auto& diagnostic : report.diagnostics()) {
            if (diagnostic.message.find(mutation.expected) != std::string::npos) {
                found = true;
            }
        }

        EXPECT_TRUE(found) << mutation.expected;
    }
}

TEST(GeneratorDescription, TemplateRelationshipsShareTypedAndJsonIdentity)
{
    Json document = description();
    document["declarations"] = Json::array({
        Json{{"kind", "class_template"}, {"id", "Class"},
             {"specializations", Json::array({"ClassPartial", "ClassInt"})}},
        Json{{"kind", "record"}, {"id", "ClassPartial"},
             {"template", {{"id", "Class"}, {"specialization_kind", "partial_specialization"}, {"partial", nullptr}}}},
        Json{{"kind", "record"}, {"id", "ClassInt"},
             {"template", {{"id", "Class"}, {"specialization_kind", "implicit_instantiation"}, {"partial", "ClassPartial"}}}},
        Json{{"kind", "variable"}, {"id", "Value"},
             {"template", {{"primary", nullptr}, {"specializations", Json::array({"ValuePartial", "ValueInt"})}}}},
        Json{{"kind", "variable"}, {"id", "ValuePartial"},
             {"template", {{"primary", "Value"}, {"specialization_kind", "partial_specialization"}, {"partial", nullptr}}}},
        Json{{"kind", "variable"}, {"id", "ValueInt"},
             {"template", {{"primary", "Value"}, {"specialization_kind", "implicit_instantiation"}, {"partial", "ValuePartial"}}}}
    });
    const Volary::Core::Bind::Description index(document);
    for (const std::string family : {"Class", "Value"})
    {
        const auto primary = index.declaration(family);
        const auto specialization = index.declaration(family + "Int");
        ASSERT_EQ(primary.specializations().size(), 2u);
        EXPECT_EQ(primary.specializations()[1].id(), specialization.id());
        EXPECT_EQ(specialization.primaryTemplate().id(), family);
        EXPECT_EQ(specialization.selectedPartial().id(), family + "Partial");
        EXPECT_EQ(specialization.specializationKind(), "implicit_instantiation");
        EXPECT_EQ(specialization.selectedPartial().specializationKind(), "partial_specialization");
        EXPECT_EQ(specialization.json().at("template").at("partial").get<std::string>(), specialization.selectedPartial().id());
        EXPECT_FALSE(primary.primaryTemplate());
    }
}

TEST(GeneratorReflection, ScopedFactsAndAnnotationsSurviveCompilerDestruction)
{
    Generator::Config config = parseConfig();
    config.extensions = {std::make_shared<FactExtension>()};
    const auto result = Generator(config).describe();
    ASSERT_TRUE(result.succeeded);
    const Json saved = Json::parse(result.description.dump());
    EXPECT_EQ(saved.at("format_version"), Volary::Core::Bind::Description::FORMAT_VERSION);
    EXPECT_EQ(saved.at("extensions").at("facts").at("Example").at("provenance"), "clang");
    const Volary::Core::Bind::Description index(saved);
    const Json* component = nullptr;
    for (const Json& entry : saved.at("declarations"))
    {
        if (entry.value("qualified", std::string()) == "Movement")
        {
            component = &entry;
        }
    }
    ASSERT_NE(component, nullptr);
    ASSERT_EQ(component->at("fields").size(), 4u);
    EXPECT_EQ(component->at("fields").at(3).at("access"), "private");
    EXPECT_EQ(component->at("fields").at(0).at("default").at("value"), (Json{{"kind", "bool"}, {"value", false}}));
    EXPECT_EQ(component->at("fields").at(2).at("default").at("value").at("value"), "0");
    Volary::Core::Bind::Report report;
    EXPECT_TRUE(Volary::Core::Bind::Description::validate(saved, report));
    Volary::Core::Bind::Annotations annotations(index, report);
    ASSERT_TRUE(annotations.addDefinition(renameDefinition()));
    ASSERT_TRUE(annotations.resolve());
    const std::string field = component->at("fields").at(1).at("id");
    ASSERT_NE(annotations.find(field, "example::yaml_name"), nullptr);
    EXPECT_EQ(*annotations.find(field, "example::yaml_name"), "movementSpeed");
    EXPECT_EQ(index.declaration(field).annotation(annotations, "example::yaml_name"),
              &annotations.json().at(field).at("example::yaml_name").at("value"));
    EXPECT_EQ(annotations.provenance(field, "example::yaml_name"),
              &annotations.json().at(field).at("example::yaml_name").at("provenance"));
    EXPECT_EQ(saved.at("extensions").at("facts").at("Example").at("declarations").at(field).at("name"), "speed");
}

TEST_F(TemplateAdmissionTest, RecordAvailabilityDistinguishesIncompleteAndFailedCompletionAcrossReplay)
{
    const auto header = _directory / "Availability.h";
    {
        std::ofstream source(header);
        source << R"(
struct Forward;
template<class T> struct Broken { static_assert(sizeof(T) == 0); };
template<class T> struct Deferred { static_assert(sizeof(T) == 0); };
struct Available { int value; };
[[clang::annotate("availability::api")]] void incomplete(Forward);
[[clang::annotate("availability::api")]] void unavailable(Broken<int>);
[[clang::annotate("availability::api")]] void unrequested(Deferred<int>*);
[[clang::annotate("availability::api")]] void available(Available);
)";
        ASSERT_TRUE(source.good());
    }
    auto config = parseConfig();
    config.headers = {header};
    config.sourceRoot = _directory;
    config.describe.clear();
    config.select = {"availability::api"};
    config.targets = {"ReflectionCapture"};
    Json captured;
    config.modules = {[&captured] { return std::make_unique<ReflectionCapture>(captured); }};
    const auto described = Generator(config).describe();
    ASSERT_TRUE(described.succeeded);
    const Json saved = Json::parse(described.description.dump());
    const Volary::Core::Bind::Description index(saved);
    for (const auto& [id, complete, state] : {
             std::tuple{"record:Forward", false, "known"},
             std::tuple{"record:Broken<int>", false, "unavailable"},
             std::tuple{"record:Deferred<int>", false, "known"},
             std::tuple{"record:Available", true, "known"}})
    {
        SCOPED_TRACE(id);
        const auto declaration = index.declaration(id);
        ASSERT_TRUE(declaration);
        EXPECT_EQ(declaration.json().at("complete"), complete);
        EXPECT_EQ(declaration.json().at("semantic_state"), state);
    }
    Volary::Core::Bind::Report report;
    EXPECT_TRUE(Volary::Core::Bind::Description::validate(saved, report));
    ASSERT_TRUE(Generator(config).generate(described.description).succeeded);
    const Json direct = captured;
    ASSERT_TRUE(Generator(config).generate(saved).succeeded);
    EXPECT_EQ(captured, direct);
    EXPECT_EQ(Volary::Core::Bind::Description(captured).declaration("record:Broken<int>").json().at("semantic_state"), "unavailable");
    Json malformed = saved;
    for (Json& declaration : malformed.at("declarations"))
    {
        if (declaration.at("id") == "record:Broken<int>")
        {
            declaration["semantic_state"] = "guessed";
        }
    }
    Volary::Core::Bind::Report invalid;
    EXPECT_FALSE(Volary::Core::Bind::Description::validate(malformed, invalid));
}

TEST_F(TemplateAdmissionTest, OptionalCompilerRetriesInvokeReadersOnlyForTheCompletedProduct)
{
    const auto header = _directory / "Recovery.h";
    {
        std::ofstream source(header);
        source << R"(
template<class T> struct Unused : T { using typename T::Type; Type ignored(Type); };
template<class T> struct Bad { using Missing = typename T::missing; static constexpr bool value = true; };
template<class T> struct Wrap { Wrap() noexcept(Bad<T>::value); };
template<class T> concept Safe = requires { { T() } noexcept; };
template<class T> constexpr bool SafeValue = __is_nothrow_constructible(T);
template<class T> struct First {
    void conceptValue() noexcept(Safe<T>);
    void variableValue() noexcept(SafeValue<T>);
};
template<class T> struct Second {
    void conceptValue() noexcept(Safe<T>);
    void variableValue() noexcept(SafeValue<T>);
};
struct Good { Good() noexcept; };
[[clang::annotate("recovery::api")]] void first(First<Wrap<int>>);
[[clang::annotate("recovery::api")]] void second(Second<Wrap<int>>);
[[clang::annotate("recovery::api")]] void positive(First<Good>);
)";
        ASSERT_TRUE(source.good());
    }
    auto config = parseConfig();
    config.headers = {header};
    config.sourceRoot = _directory;
    config.describe.clear();
    config.select = {"recovery::api"};
    std::map<std::string, size_t> calls;
    config.extensions = {std::make_shared<FactExtension>(false, &calls)};
    const auto result = Generator(config).describe();
    ASSERT_TRUE(result.succeeded);
    const Json saved = Json::parse(result.description.dump());
    const Volary::Core::Bind::Description index(saved);
    ASSERT_FALSE(calls.empty());
    bool retainedRecordFailure = false;
    bool retainedExceptionFailure = false;
    for (const Json& diagnostic : saved.at("diagnostics"))
    {
        const std::string message = diagnostic.at("message");
        if (message.starts_with("optional completion"))
        {
            EXPECT_EQ(diagnostic.at("severity"), "note");
            ASSERT_TRUE(diagnostic.at("location").is_object());
            EXPECT_GT(diagnostic.at("location").at("line").get<long long>(), 0);
            retainedRecordFailure |= message.find("record_definition") != std::string::npos;
            retainedExceptionFailure |= message.find("exception_specification") != std::string::npos;
        }
    }
    EXPECT_TRUE(retainedRecordFailure);
    EXPECT_TRUE(retainedExceptionFailure);
    EXPECT_EQ(calls.size(), saved.at("extensions").at("facts").at("Example").at("declarations").size());
    for (const auto& [id, count] : calls)
    {
        SCOPED_TRACE(id);
        EXPECT_EQ(count, 1u);
        EXPECT_TRUE(index.declaration(id));
    }
    size_t unavailable = 0;
    size_t known = 0;
    index.visitDeclarations([&](const Json& declaration)
    {
        const std::string id = declaration.at("id");
        if (declaration.value("kind", "") == "method" &&
            (declaration.value("name", "") == "conceptValue" || declaration.value("name", "") == "variableValue") &&
            (id.find("<record(Wrap<int>)>") != std::string::npos || id.find("<record(Good)>") != std::string::npos))
        {
            if (id.find("Wrap") != std::string::npos)
            {
                EXPECT_EQ(declaration.at("semantic_state"), "unavailable");
                ++unavailable;
            }
            else
            {
                EXPECT_EQ(declaration.at("semantic_state"), "known");
                EXPECT_EQ(declaration.at("noexcept").at("nothrow"), true);
                ++known;
            }
        }
    });
    EXPECT_EQ(unavailable, 4u);
    EXPECT_EQ(known, 2u);
}

TEST(GeneratorReflection, CompilerCompletionPreservesWholeProductsAcrossDemandOrders)
{
    const auto removeLocations = [](auto&& self, Json& value) -> void
    {
        if (value.is_object())
        {
            value.erase("location");
        }
        if (value.is_structured())
        {
            for (Json& child : value)
            {
                self(self, child);
            }
        }
    };
    Json expected;
    for (const std::string variant : {"cold", "warm", "reverse"})
    {
        SCOPED_TRACE(variant);
        auto config = parseConfig();
        config.headers = {std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path() /
                          "Describe" / "CompletionAuthority.h"};
        config.describe.clear();
        config.select = {"sample::api"};
        if (variant == "warm")
        {
            config.arguments.push_back("-DAUTHORITY_WARM");
        }
        else if (variant == "reverse")
        {
            config.arguments.push_back("-DAUTHORITY_REVERSE");
        }
        const auto result = Generator(config).describe();
        ASSERT_TRUE(result.succeeded);
        Json product = result.description.at("declarations");
        size_t publicationChecks = 0;
        for (const Json& declaration : product)
        {
            const std::string id = declaration.at("id");
            if (id == "enum:authority::EnumOwner<int>::Bad")
            {
                EXPECT_EQ(declaration.at("complete"), false);
                EXPECT_TRUE(declaration.at("enumerators").is_null());
                EXPECT_TRUE(declaration.at("conversion_range").is_null());
                EXPECT_TRUE(declaration.at("underlying").is_object());
                ++publicationChecks;
            }
            else if (id == "enum:authority::EnumOwner<int>::Good")
            {
                EXPECT_EQ(declaration.at("complete"), true);
                EXPECT_EQ(declaration.at("enumerators").size(), 1u);
                ++publicationChecks;
            }
            else if (id.starts_with("function:authority::unavailableFriend("))
            {
                EXPECT_EQ(declaration.at("params").at(0).at("adl_friend_owner"), true);
                EXPECT_TRUE(declaration.at("params").at(1).at("adl_friend_owner").is_null());
                ++publicationChecks;
            }
            else if (id.starts_with("function:authority::availableFriend("))
            {
                EXPECT_EQ(declaration.at("params").at(0).at("adl_friend_owner"), true);
                EXPECT_EQ(declaration.at("params").at(1).at("adl_friend_owner"), false);
                ++publicationChecks;
            }
            else if (id == "record:authority::DefaultProjection<int>")
            {
                const Json& initializer = declaration.at("fields").at(0).at("default");
                EXPECT_TRUE(initializer.at("value").is_null());
                EXPECT_FALSE(initializer.contains("identity"));
                const Json& bad = declaration.at("fields").at(1).at("default");
                EXPECT_TRUE(bad.at("value").is_null());
                EXPECT_FALSE(bad.contains("identity"));
                const Json& good = declaration.at("fields").at(2).at("default");
                EXPECT_EQ(good.at("value").at("value"), "7");
                EXPECT_TRUE(good.contains("identity"));
                size_t defaults = 0;
                for (const Json& method : declaration.at("methods"))
                {
                    if (method.at("name") == "unavailable")
                    {
                        const Json& argument = method.at("params").at(0).at("default");
                        EXPECT_TRUE(argument.at("value").is_null());
                        EXPECT_FALSE(argument.contains("identity"));
                        ++defaults;
                    }
                    else if (method.at("name") == "available")
                    {
                        const Json& argument = method.at("params").at(0).at("default");
                        EXPECT_EQ(argument.at("value").at("value"), "7");
                        EXPECT_TRUE(argument.contains("identity"));
                        EXPECT_EQ(method.at("noexcept").at("nothrow"), true);
                        ++defaults;
                    }
                }
                EXPECT_EQ(defaults, 2u);
                ++publicationChecks;
            }
        }
        EXPECT_EQ(publicationChecks, 5u);
        removeLocations(removeLocations, product);
        if (variant == "cold")
        {
            expected = std::move(product);
        }
        else
        {
            ASSERT_EQ(product, expected);
        }
    }
}

TEST(GeneratorReflection, FailedOrAmbiguousExtractorsPreventGeneration)
{
    for (bool duplicate : {false, true})
    {
        Generator::Config config = parseConfig();
        config.extensions = {std::make_shared<FactExtension>(!duplicate)};
        if (duplicate)
        {
            config.extensions.push_back(std::make_shared<FactExtension>());
        }
        const auto result = Generator(config).describe();
        EXPECT_FALSE(result.succeeded);
        EXPECT_FALSE(result.diagnostics.empty());
    }
}


TEST_F(TemplateAdmissionTest, NeutralMarkersPreserveNamespacesAndConversions)
{
    const auto header = _directory / "NeutralTargets.h";
    {
        std::ofstream source(header);
        source << R"(
namespace [[clang::annotate("sample::api")]] sample {
struct [[clang::annotate("sample::api")]] Item {
    [[clang::annotate("sample::api")]] operator bool() const;
    [[clang::annotate("entropy::function")]] operator int() const;
};
}
)";
    }
    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe.clear();
    settings.select = {"sample::api", "entropy::function"};
    Json captured;
    settings.modules = {[&captured] { return std::make_unique<ReflectionCapture>(captured); }};
    settings.targets = {"ReflectionCapture"};
    const auto described = Generator(settings).describe();
    ASSERT_TRUE(described.succeeded);
    const auto generated = Generator(settings).generate(described.description);
    for (const auto& diagnostic : generated.diagnostics)
    {
        EXPECT_NE(diagnostic.severity, "error") << diagnostic.message;
    }
    ASSERT_TRUE(generated.succeeded);
    size_t namespaces = 0;
    size_t conversions = 0;
    for (const Json& declaration : captured.at("reflection").at("annotation_facts").at("declarations"))
    {
        namespaces += declaration.value("kind", std::string()) == "namespace" && !declaration.at("annotations").empty();
        conversions += declaration.value("kind", std::string()) == "conversion" && !declaration.at("annotations").empty();
    }
    EXPECT_EQ(namespaces, 1u);
    EXPECT_EQ(conversions, 2u);
    const Json direct = captured;
    ASSERT_TRUE(Generator(settings).generate(Json::parse(described.description.dump())).succeeded);
    EXPECT_EQ(captured, direct);
}


TEST_F(TemplateAdmissionTest, RedeclaredMarkerOperandsRetainWrittenParameterNames)
{
    const auto header = _directory / "RedeclaredParameters.h";
    std::ofstream(header) << R"cpp(
namespace sample {
struct [[clang::annotate("sample::api")]] Item {};
[[clang::annotate("sample::api", "left")]] void first(Item* left, Item* right);
inline void first(Item* right, Item* left) {}
void last(Item* left, Item* right);
[[clang::annotate("sample::api", "right")]] inline void last(Item* right, Item* left) {}
}
)cpp";
    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe.clear();
    settings.select = {"sample::api"};
    const auto described = Generator(settings).describe();
    ASSERT_TRUE(described.succeeded);
    const Json replay = Json::parse(described.description.dump());
    size_t found = 0;
    for (const Json& declaration : replay.at("declarations")) {
        const std::string qualified = declaration.value("qualified", std::string());
        if (qualified != "sample::first" && qualified != "sample::last") {
            continue;
        }
        ASSERT_FALSE(declaration.at("annotations").empty());
        const Json& annotation = declaration.at("annotations").front();
        ASSERT_TRUE(annotation.contains("parameters"));
        ASSERT_EQ(annotation.at("parameters").size(), 2u);
        std::string expected = "left";
        if (qualified == "sample::last") {
            expected = "right";
        }
        EXPECT_EQ(annotation.at("parameters").at(0), expected);
        ++found;
    }
    EXPECT_EQ(found, 2u);
}

TEST_F(TemplateAdmissionTest, NeutralAnnotationFactsSurviveDescriptionReplay)
{
    auto settings = parseConfig();
    settings.select = {"review::unknown"};
    const auto described = Generator(settings).describe();
    ASSERT_TRUE(described.succeeded);
    const Json original = completedSelection(described.description);
    const Json replay = completedSelection(Json::parse(described.description.dump()));
    EXPECT_EQ(replay.at("reflection").at("annotation_facts"), original.at("reflection").at("annotation_facts"));
    EXPECT_EQ(replay.at("reflection").at("functions"), original.at("reflection").at("functions"));
}

TEST(GeneratorDescription, SemanticViewsResolveRelationshipsAndRetainOriginalFacts)
{
    Json document = description();
    document["extensions"] = {{"facts", {{"Example", {{"declarations", Json::object()}}}}}};
    Json& movement = document["declarations"][0];
    movement["name"] = "Movement";
    movement["fields"][0]["type"] = {{"kind", "alias"}, {"id", "Speed"},
        {"target", {{"kind", "pointer"}, {"pointee", {{"kind", "record"}, {"id", "Base"}, {"const", true}}}}}};
    movement["fields"][0]["example"] = {{"units", "m/s"}};
    movement["bases"] = Json::array({Json{{"access", "public"}, {"type", {{"kind", "record"}, {"id", "Base"}}}}});
    movement["methods"] = Json::array({Json{{"kind", "method"}, {"id", "Movement::move"},
        {"return", {{"kind", "builtin"}, {"name", "void"}}},
        {"params", Json::array({Json{{"name", "distance"}, {"type", {{"kind", "builtin"}, {"name", "float"}}}}})}}});
    document["declarations"].push_back(Json{{"kind", "record"}, {"id", "Base"}, {"name", "Base"}});
    document["declarations"].push_back(Json{{"kind", "alias"}, {"id", "Speed"},
        {"target", {{"kind", "builtin"}, {"name", "float"}}}});

    const Volary::Core::Bind::Description index(document);
    const auto record = index.declaration("Movement");
    ASSERT_TRUE(record);
    EXPECT_EQ(record.kind(), "record");
    EXPECT_EQ(record.name(), "Movement");
    EXPECT_EQ(record.qualifiedName(), "Movement");
    EXPECT_EQ(index.declarations().size(), document.at("declarations").size());
    ASSERT_EQ(record.fields().size(), 2u);
    const auto field = record.fields()[0];
    EXPECT_EQ(field.owner().id(), record.id());
    EXPECT_EQ(record.fields()[1].access(), "private");
    EXPECT_EQ(&field.json(), &document["declarations"][0]["fields"][0]);
    EXPECT_EQ(field.json().at("example").at("units"), "m/s");
    EXPECT_EQ(&index.extensions(), &document.at("extensions"));
    EXPECT_EQ(field.type().kind(), "alias");
    EXPECT_EQ(field.type().declaration().id(), "Speed");
    EXPECT_EQ(field.type().semantic().kind(), "pointer");
    EXPECT_EQ(field.type().pointee().declaration().id(), "Base");
    EXPECT_TRUE(field.type().pointee().isConst());
    ASSERT_EQ(field.type().children().size(), 1u);
    EXPECT_EQ(&field.type().children()[0].json(), &field.type().semantic().json());
    ASSERT_EQ(record.bases().size(), 1u);
    EXPECT_EQ(record.bases()[0].id(), "Base");
    ASSERT_EQ(record.methods().size(), 1u);
    const auto method = record.methods()[0];
    EXPECT_EQ(method.owner().id(), "Movement");
    EXPECT_EQ(method.returnType().json().at("name"), "void");
    ASSERT_EQ(method.parameters().size(), 1u);
    EXPECT_EQ(method.parameters()[0].name(), "distance");
    EXPECT_EQ(method.parameters()[0].owner().id(), "Movement::move");
    EXPECT_EQ(method.parameters()[0].type().json().at("name"), "float");
    EXPECT_FALSE(index.declaration("Missing"));
    EXPECT_TRUE(index.declaration("Missing").type().json().is_null());
}

namespace
{

/** @brief Neutral downstream product, independent of C selection and lowering. */
struct NeutralProduct
{
    int answer = 42;
};

/** @brief Publishes neutral facts or requests an ancestor through the checked API. */
class ProductGenerator : public Volary::Core::Bind::IGeneratorModule
{
public:
    ProductGenerator(std::string identity, std::string parent, std::string requested, bool wrongType,
                     bool failEmit, unsigned* consumers)
        : _identity(std::move(identity)), _parent(std::move(parent)), _requested(std::move(requested)),
          _wrongType(wrongType), _failEmit(failEmit), _consumers(consumers)
    {
    }

    std::string_view name() const noexcept override
    {
        return _identity;
    }

    std::string_view parentName() const noexcept override
    {
        return _parent;
    }

    Json buildView(Volary::Core::Bind::ModuleRun& run) override
    {
        if (!_requested.empty())
        {
            ++*_consumers;
            if (_wrongType)
            {
                EXPECT_EQ(run.completed<std::string>(_requested), nullptr);
            }
            else
            {
                const auto* facts = run.completed<NeutralProduct>(_requested);
                if (facts != nullptr)
                {
                    const Json* json = run.completedJson(_requested);
                    EXPECT_NE(json, nullptr);
                    if (json != nullptr)
                    {
                        EXPECT_EQ(json->at("answer"), facts->answer);
                        EXPECT_EQ(json->at("extension").at("meaning"), "life");
                        EXPECT_EQ(run.completed<const NeutralProduct>(_requested), facts);
                    }
                }
            }
        }
        return _json;
    }

    std::vector<Volary::Core::Bind::OutputFile> emit(const Volary::Core::Bind::ModuleRun& run, const Json&) const override
    {
        EXPECT_FALSE(run.published());
        if (_failEmit)
        {
            run.report->error(Json(), "producer emission failed");
        }
        return {};
    }

    Volary::Core::Bind::CompletedProduct completedProduct() const noexcept override
    {
        return Volary::Core::Bind::CompletedProduct::borrow(_facts, _json);
    }

private:
    std::string _identity;
    std::string _parent;
    std::string _requested;
    bool _wrongType;
    bool _failEmit;
    unsigned* _consumers;
    NeutralProduct _facts;
    Json _json = {{"answer", 42}, {"extension", {{"meaning", "life"}}}};
};

}  // namespace

TEST(GeneratorExtensions, CheckedProductsResolveImmediateParentsWithJsonParity)
{
    unsigned consumers = 0;
    Volary::Core::Bind::Binder::Config config;
    config.name = "component";
    config.targets = {"Consumer"};
    config.modules = {
        [&consumers] { return std::make_unique<ProductGenerator>("Consumer", "Middle", "Middle", false, false, &consumers); },
        [&consumers] { return std::make_unique<ProductGenerator>("Middle", "Producer", "Producer", false, false, &consumers); },
        [&consumers] { return std::make_unique<ProductGenerator>("Producer", "", "", false, false, &consumers); }};
    const auto result = Volary::Core::Bind::Binder(config).run(description());
    ASSERT_TRUE(result.succeeded);
    EXPECT_EQ(consumers, 2u);
}

TEST(GeneratorExtensions, CheckedProductsRejectWrongTypesMissingAndSiblingProducers)
{
    for (const std::string requested : {"Producer", "Missing", "Sibling"})
    {
        for (bool reverse : {false, true})
        {
            SCOPED_TRACE(requested);
            SCOPED_TRACE(reverse);
            unsigned consumers = 0;
            Volary::Core::Bind::Binder::Config config;
            config.name = "component";
            config.targets = {"Consumer", "Sibling"};
            config.modules = {
                [&consumers, requested] { return std::make_unique<ProductGenerator>("Consumer", "Producer", requested, requested == "Producer", false, &consumers); },
                [&consumers] { return std::make_unique<ProductGenerator>("Producer", "", "", false, false, &consumers); },
                [&consumers] { return std::make_unique<ProductGenerator>("Sibling", "", "", false, false, &consumers); }};
            if (reverse)
            {
                std::reverse(config.modules.begin(), config.modules.end());
            }
            const auto result = Volary::Core::Bind::Binder(config).run(description());
            EXPECT_FALSE(result.succeeded);
            ASSERT_FALSE(result.diagnostics.empty());
            EXPECT_NE(result.diagnostics[0].message.find(requested == "Producer" ? "incompatible type" : "unavailable"),
                      std::string::npos);
        }
    }
}

TEST(GeneratorExtensions, DescendantsCannotBypassTheirImmediateParent)
{
    unsigned consumers = 0;
    Volary::Core::Bind::Binder::Config config;
    config.name = "component";
    config.targets = {"Consumer"};
    config.modules = {
        [&] { return std::make_unique<ProductGenerator>("Producer", "", "", false, false, &consumers); },
        [&] { return std::make_unique<ProductGenerator>("Middle", "Producer", "Producer", false, false, &consumers); },
        [&] { return std::make_unique<ProductGenerator>("Consumer", "Middle", "Producer", false, false, &consumers); }};
    const auto result = Volary::Core::Bind::Binder(config).run(description());
    EXPECT_FALSE(result.succeeded);
    EXPECT_EQ(consumers, 2u);
    ASSERT_FALSE(result.diagnostics.empty());
    EXPECT_NE(result.diagnostics.back().message.find("declared parent"), std::string::npos);
    EXPECT_TRUE(result.files.empty());
}

TEST(GeneratorExtensions, FailedEmissionNeverPublishesAProductToConsumers)
{
    unsigned consumers = 0;
    Volary::Core::Bind::Binder::Config config;
    config.name = "component";
    config.targets = {"Consumer"};
    config.modules = {
        [&consumers] { return std::make_unique<ProductGenerator>("Producer", "", "", false, true, &consumers); },
        [&consumers] { return std::make_unique<ProductGenerator>("Consumer", "Producer", "Producer", false, false, &consumers); }};
    const auto result = Volary::Core::Bind::Binder(config).run(description());
    EXPECT_FALSE(result.succeeded);
    EXPECT_EQ(consumers, 0u);
    EXPECT_TRUE(result.files.empty());
}

TEST(GeneratorExtensions, CheckedProductsDiagnoseAncestorsWithoutPublishedFacts)
{
    unsigned consumers = 0;
    std::vector<std::string> order;
    Volary::Core::Bind::Binder::Config config;
    config.name = "component";
    config.targets = {"Consumer"};
    config.modules = {factory("Producer", "", order),
        [&consumers] { return std::make_unique<ProductGenerator>("Consumer", "Producer", "Producer", false, false, &consumers); }};
    const auto result = Volary::Core::Bind::Binder(config).run(description());
    EXPECT_FALSE(result.succeeded);
    ASSERT_FALSE(result.diagnostics.empty());
    EXPECT_NE(result.diagnostics[0].message.find("unavailable"), std::string::npos);
}

namespace
{

/** @brief Runs the public host entry point with owned mutable argument storage. */
int commandLine(std::vector<std::string> arguments, Generator::Config defaults)
{
    arguments.insert(arguments.begin(), "entropy-test");
    std::vector<char*> pointers;
    for (std::string& argument : arguments)
    {
        pointers.push_back(argument.data());
    }
    return Generator::runCommandLine(static_cast<int>(pointers.size()), pointers.data(), std::move(defaults));
}

}  // namespace

TEST_F(TemplateAdmissionTest, PrivateDirectoryEnumerationPreservesNativeNamesAndLinkedEntries)
{
    const auto root = _directory / "resources";
    std::filesystem::create_directories(root / "nested");
    std::set<std::string> expected{"nested"};
    std::vector<std::string> names{"plain.txt", "a;1.txt", "a[1].txt", "a[1.txt", "a]1.txt",
                                   "delete-" + std::string(1, '\x7f') + ".txt", "\xe7\xbb\x84\xe4\xbb\xb6.txt"};
#ifndef _WIN32
    names.insert(names.end(), {"trailing\\", "line\nname.txt", "tab\tname.txt"});
#endif
    for (const auto& name : names)
    {
        std::ofstream(root / "nested" / std::filesystem::u8path(name), std::ios::binary) << "resource";
        expected.insert("nested/" + name);
    }
    const auto external = _directory / "external";
    std::filesystem::create_directories(external);
    std::ofstream(external / "extra.txt") << "linked resource";
    std::error_code error;
    std::filesystem::create_directory_symlink(external, root / "nested" / "alias", error);
    if (!error)
    {
        expected.insert("nested/alias");
        expected.insert("nested/alias/extra.txt");
    }
    std::filesystem::create_directory_symlink(root, root / "loop", error);
    if (!error)
    {
        expected.insert("loop");
    }
    const auto enumerate = [&](const std::filesystem::path& path)
    {
        const auto encoded = path.generic_u8string();
        testing::internal::CaptureStdout();
        const int result = commandLine({"--entropy-internal-directory-entries",
            std::string(encoded.begin(), encoded.end())}, {});
        const std::string output = testing::internal::GetCapturedStdout();
        EXPECT_EQ(result, 0) << output;
        const auto entries = Json::parse(output);
        EXPECT_TRUE(entries.is_array());
        std::set<std::string> actual;
        for (const auto& entry : entries)
        {
            actual.insert(entry.get<std::string>());
        }
        EXPECT_EQ(actual.size(), entries.size());
        EXPECT_EQ(actual, expected);
    };
    enumerate(root);
    const auto alias = _directory / "root-alias";
    std::filesystem::create_directory_symlink(root, alias, error);
    if (!error)
    {
        enumerate(alias);
    }
    EXPECT_NE(commandLine({"--entropy-internal-directory-entries", "missing-directory"}, {}), 0);
    EXPECT_NE(commandLine({"--entropy-internal-directory-entries"}, {}), 0);
}

TEST_F(TemplateAdmissionTest, CommandLineUsesMergedDefaultsAndReplacesExplicitTargetLists)
{
    const auto input = _directory / "saved.json";
    {
        std::ofstream stream(input);
        stream << description().dump();
    }
    std::vector<std::string> order;
    Generator::Config defaults;
    defaults.name = "component";
    defaults.prefix = "Test";
    defaults.outputDir = _directory / "outputs";
    defaults.descriptionFile = input;
    defaults.targets = {"First"};
    defaults.modules = {factory("First", "", order), factory("Second", "", order)};
    EXPECT_EQ(commandLine({}, defaults), 0);
    EXPECT_EQ(order, (std::vector<std::string>{"First"}));
    order.clear();
    defaults.targets = {"Missing"};
    EXPECT_EQ(commandLine({"--generate", "First", "--generate", "Second"}, defaults), 0);
    EXPECT_EQ(order, (std::vector<std::string>{"First", "Second"}));
    for (const std::string invalid : {"name", "prefix"})
    {
        defaults.targets = {"First"};
        defaults.name = invalid == "name" ? "Invalid Name" : "component";
        defaults.prefix = invalid == "prefix" ? "invalid-prefix" : "Test";
        EXPECT_NE(commandLine({}, defaults), 0);
    }
}

TEST_F(TemplateAdmissionTest, CommandLineReplacesInputModesAndRejectsExplicitContradictions)
{
    const auto input = _directory / "saved.json";
    {
        std::ofstream stream(input);
        stream << description().dump();
    }
    auto defaults = parseConfig();
    defaults.outputDir = _directory / "outputs";
    const auto inputBytes = input.u8string();
    const std::string inputText(inputBytes.begin(), inputBytes.end());
    EXPECT_EQ(commandLine({"--description", inputText}, defaults), 0);
    defaults.descriptionFile = input;
    defaults.headers.clear();
    defaults.arguments.clear();
    defaults.describe.clear();
    const auto response = _directory / "arguments.rsp";
    const auto headers = _directory / "headers.txt";
    {
        std::ofstream stream(response);
        stream << "-std=c++20\n";
        std::ofstream headerStream(headers);
        const auto fixtureBytes = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).generic_u8string();
        headerStream << std::string(fixtureBytes.begin(), fixtureBytes.end()) << '\n';
    }
    const auto responseBytes = response.u8string();
    const auto headerBytes = headers.u8string();
    const std::vector<std::string> parse = {"--response-file", std::string(responseBytes.begin(), responseBytes.end()),
        "--header-list", std::string(headerBytes.begin(), headerBytes.end()), "--describe", "Movement"};
    EXPECT_EQ(commandLine(parse, defaults), 0);
    for (bool reverse : {false, true})
    {
        std::vector<std::string> contradictory = {"--description", inputText};
        if (reverse)
        {
            contradictory.insert(contradictory.begin(), parse.begin(), parse.end());
        }
        else
        {
            contradictory.insert(contradictory.end(), parse.begin(), parse.end());
        }
        EXPECT_NE(commandLine(contradictory, defaults), 0);
    }
}

TEST_F(TemplateAdmissionTest, CommandLineExplicitDescribeAndSelectReplaceInheritedLists)
{
    auto defaults = parseConfig();
    defaults.outputDir = _directory / "outputs";
    defaults.describe = {"Missing"};
    defaults.select = {"MissingMarker"};
    ASSERT_EQ(commandLine({"--describe", "Movement", "--select", "ExampleMarker", "--select", "OtherMarker"}, defaults), 0);
    std::ifstream stream(defaults.outputDir / "component.description.json");
    const Json saved = Json::parse(stream);
    EXPECT_EQ(saved.at("inputs").at("describe"), Json::array({"Movement"}));
    EXPECT_EQ(saved.at("inputs").at("select"), Json::array({"ExampleMarker", "OtherMarker"}));
}

TEST_F(TemplateAdmissionTest, CommandLineExplicitTemplateSetsReplaceInheritedAndAppend)
{
    writeSet("first", {{"view", "First"}});
    writeSet("second", {{"view", "Second"}});
    const auto input = _directory / "saved.json";
    {
        std::ofstream stream(input);
        stream << description().dump();
    }
    std::vector<std::string> order;
    Generator::Config defaults;
    defaults.name = "component";
    defaults.prefix = "Test";
    defaults.outputDir = _directory / "outputs";
    defaults.descriptionFile = input;
    defaults.templateSets = {_directory / "missing"};
    defaults.modules = {factory("First", "", order), factory("Second", "", order)};
    const auto firstBytes = (_directory / "first").u8string();
    const auto secondBytes = (_directory / "second").u8string();
    ASSERT_EQ(commandLine({"--template-set", std::string(firstBytes.begin(), firstBytes.end()),
        "--template-set", std::string(secondBytes.begin(), secondBytes.end())}, defaults), 0);
    EXPECT_TRUE(std::filesystem::is_regular_file(defaults.outputDir / "component.first"));
    EXPECT_TRUE(std::filesystem::is_regular_file(defaults.outputDir / "component.second"));
    EXPECT_EQ(order, (std::vector<std::string>{"First", "Second"}));
}

TEST_F(TemplateAdmissionTest, RulesDiagnosticsPreserveUnicodePaths)
{
    for (const std::u8string directoryName : {u8"Ascii", u8"\u7ec4\u4ef6"}) {
        const auto directory = _directory / std::filesystem::path(directoryName);
        std::filesystem::create_directories(directory);
        Volary::Core::Bind::Report missingReport;
        const auto missingProfile = directory / "missing-rules.jsonc";
        Volary::Core::Bind::RulesDocument rules({missingProfile, directory, "profile", missingReport});
        bool loaded = true;
        EXPECT_NO_THROW(loaded = rules.load("Test"));
        EXPECT_FALSE(loaded);
        EXPECT_EQ(missingReport.diagnostics().size(), 1u);
        const auto missingBytes = missingProfile.generic_u8string();
        const std::string missingText(missingBytes.begin(), missingBytes.end());
        if (missingReport.diagnostics().size() == 1u) {
            EXPECT_EQ(missingReport.diagnostics().front().file, missingText);
            EXPECT_EQ(missingReport.diagnostics().front().message, "cannot read '" + missingText + "'");
        }

        writeSet("collision", {{"view", "Collision"}}, "empty.inja");
        std::ofstream(_directory / "collision/empty.inja");
        const auto relativeBytes = directoryName + u8"/output";
        const std::string relativeText(relativeBytes.begin(), relativeBytes.end());
        auto settings = config();
        settings.targets = {"Collision"};
        settings.modules = {[set = _directory / "collision", relativeText] {
            return std::make_unique<TemplateGenerator>("Collision", "", set,
                std::vector<Volary::Core::Bind::OutputFile>{{relativeText, "parent"},
                    {relativeText + "/child", "child"}});
        }};
        EXPECT_NO_THROW({
            const auto generated = Volary::Core::Bind::Binder(settings).run(description());
            EXPECT_FALSE(generated.succeeded);
            EXPECT_TRUE(generated.files.empty());
            EXPECT_EQ(generated.diagnostics.size(), 1u);

            if (generated.diagnostics.size() == 1u) {
                EXPECT_EQ(generated.diagnostics.front().message,
                    "output '" + relativeText + "' is also an output directory");
            }
        });
    }
}

TEST_F(TemplateAdmissionTest, CommandLineUtf8PathsPreserveSyntheticArgumentsAndNativeDefaults)
{
    for (const std::u8string directoryName : {u8"Ascii space's", u8"\u7ec4\u4ef6 caf\u00e9 space's"})
    {
        SCOPED_TRACE(std::string(directoryName.begin(), directoryName.end()));
        writeSet("path-first", {{"view", "First"}}, "first.inja");
        writeSet("path-second", {{"view", "Second"}}, "second.inja");
        writeSet("path-modules/First/templates", {{"view", "First"}}, "module.inja");
        const auto directory = _directory / std::filesystem::path(directoryName);
        std::filesystem::create_directories(directory / "resources/include");
        std::filesystem::rename(_directory / "path-first", directory / "first");
        std::filesystem::rename(_directory / "path-second", directory / "second");
        std::filesystem::rename(_directory / "path-modules", directory / "modules");
        std::filesystem::create_directories(directory / "first/layouts");
        std::filesystem::create_directories(directory / "first/left/nested");
        std::filesystem::create_directories(directory / "first/right/nested");
        std::u8string leafName = u8"value.inja";

        if (directoryName != u8"Ascii space's") {
            leafName = u8"\u5185\u5bb9.inja";
        }

        const std::string leafText(leafName.begin(), leafName.end());
        const auto leftLeaf = directory / "first/left/nested" / std::filesystem::path(leafName);
        const auto rightLeaf = directory / "first/right/nested" / std::filesystem::path(leafName);
        std::ofstream(directory / "first/first.inja")
            << "{% extends \"layouts/base.inja\" %}{% block body %}"
               "{% include \"left/part.inja\" %}|{% include \"right/part.inja\" %}{% endblock %}";
        std::ofstream(directory / "first/layouts/base.inja") << "<{% block body %}base{% endblock %}>";
        std::ofstream(directory / "first/left/part.inja") << "{% include \"nested/" << leafText << "\" %}";
        std::ofstream(directory / "first/right/part.inja") << "{% include \"nested/" << leafText << "\" %}";
        std::ofstream(leftLeaf) << "first-left";
        std::ofstream(rightLeaf) << "first-right";
        const auto namedSet = directory / "named-stems";
        std::filesystem::create_directories(namedSet);
        std::vector<Volary::Core::Bind::OutputFile> namedOutputs;

        for (const std::u8string stem : {u8"ascii", u8"\u7ec4\u4ef6"}) {
            std::ofstream(namedSet / std::filesystem::path(stem + u8".inja")) << "named {{ value }}\n";
        }

        EXPECT_NO_THROW(namedOutputs = Volary::Core::Bind::Renderer().renderSet(
            namedSet, Json{{"value", "content"}}, "component"));
        EXPECT_EQ(namedOutputs.size(), 2u);

        for (const std::u8string stem : {u8"ascii", u8"\u7ec4\u4ef6"}) {
            const std::string stemText(stem.begin(), stem.end());
            const auto found = std::find_if(namedOutputs.begin(), namedOutputs.end(), [&stemText](const auto& output) {
                return output.relativePath == "component." + stemText;
            });
            EXPECT_NE(found, namedOutputs.end());

            if (found != namedOutputs.end()) {
                EXPECT_EQ(found->contents, "named content\n");
            }
        }

        const Json expectedOutputs{{"first", "<first-left|first-right>"}, {"second", "path-second"}};
        const auto header = directory / "Api.h";
        const auto response = directory / "arguments.rsp";
        const auto headers = directory / "headers.txt";
        const auto profile = directory / "profile.jsonc";
        const auto nativeText = [](const std::filesystem::path& path)
        {
            const auto text = path.u8string();
            return std::string(text.begin(), text.end());
        };
        std::ofstream(header) << "struct UnicodeProbe { int value; };\n";
        std::ofstream(response) << "-std=c++20\n";
        std::ofstream(headers) << nativeText(header) << '\n';
        std::ofstream(profile) << "{\"format_version\":1}";
        std::vector<std::string> order;
        auto defaults = parseConfig();
        defaults.headers.clear();
        defaults.arguments.clear();
        defaults.describe = {"UnicodeProbe"};
        defaults.responseFile = response;
        defaults.headerList = headers;
        defaults.sourceRoot = directory;
        defaults.resourceDir = directory / "resources";
        defaults.moduleDir = directory / "modules";
        defaults.profile = profile;
        defaults.templateSets = {directory / "first", directory / "second"};
        defaults.modules = {factory("First", "", order), factory("Second", "", order)};
        Json savedDescription;

        for (const bool explicitArguments : {false, true})
        {
            SCOPED_TRACE(explicitArguments);
            defaults.outputDir = directory / "inherited-output";
            if (explicitArguments)
            {
                defaults.outputDir = directory / "explicit-output";
            }

            auto settings = defaults;
            std::vector<std::string> arguments;
            if (explicitArguments)
            {
                settings.responseFile = _directory / "missing.rsp";
                settings.headerList = _directory / "missing.txt";
                settings.resourceDir = _directory / "missing-resources";
                settings.moduleDir = _directory / "missing-modules";
                settings.profile = _directory / "missing-profile.jsonc";
                settings.templateSets = {_directory / "missing-set"};
                settings.sourceRoot = _directory / "missing-source";
                settings.outputDir = _directory / "missing-output";
                arguments = {"--response-file", nativeText(response), "--header-list", nativeText(headers),
                    "--output-dir", nativeText(defaults.outputDir), "--source-root", nativeText(directory),
                    "--resource-dir", nativeText(defaults.resourceDir), "--module-dir", nativeText(defaults.moduleDir),
                    "--profile", nativeText(profile), "--template-set", nativeText(directory / "first"),
                    "--template-set", nativeText(directory / "second")};
            }

            order.clear();
            ASSERT_EQ(commandLine(arguments, settings), 0);
            EXPECT_EQ(order, (std::vector<std::string>{"First", "Second"}));
            for (const auto& [extension, expected] : expectedOutputs.items())
            {
                std::ifstream output(defaults.outputDir / ("component." + extension), std::ios::binary);
                ASSERT_TRUE(output.good());
                std::string text;
                std::getline(output, text, '\0');
                EXPECT_EQ(text, expected.get<std::string>());
            }

            const auto savedPath = defaults.outputDir / "component.description.json";
            std::ifstream stream(savedPath);
            const Json saved = Json::parse(stream);
            EXPECT_EQ(saved.at("inputs").at("headers"), Json::array({"Api.h"}));
            savedDescription = saved;
            auto replay = defaults;
            replay.outputDir = defaults.outputDir / "replay";
            order.clear();
            ASSERT_EQ(commandLine({"--description", nativeText(savedPath)}, replay), 0);
            EXPECT_EQ(order, (std::vector<std::string>{"First", "Second"}));
            for (const auto& [extension, expected] : expectedOutputs.items())
            {
                std::ifstream output(replay.outputDir / ("component." + extension), std::ios::binary);
                ASSERT_TRUE(output.good());
                std::string text;
                std::getline(output, text, '\0');
                EXPECT_EQ(text, expected.get<std::string>());
            }
        }

        for (const bool explicitArguments : {false, true}) {
            SCOPED_TRACE(explicitArguments);
            auto moduleSettings = defaults;
            moduleSettings.templateSets.clear();
            moduleSettings.targets = {"First"};
            moduleSettings.modules = {[] {
                return std::make_unique<TemplateGenerator>("First", "", std::filesystem::path());
            }};
            moduleSettings.outputDir = directory / "inherited-module-output";
            std::vector<std::string> arguments;

            if (explicitArguments) {
                moduleSettings.moduleDir = _directory / "missing-modules";
                moduleSettings.outputDir = directory / "explicit-module-output";
                arguments = {"--module-dir", nativeText(defaults.moduleDir)};
            }

            ASSERT_EQ(commandLine(arguments, moduleSettings), 0);

            {
                std::ifstream output(moduleSettings.outputDir / "component.module", std::ios::binary);
                ASSERT_TRUE(output.good());
                std::string text;
                std::getline(output, text, '\0');
                EXPECT_EQ(text, "path-modules/First/templates");
            }

            const auto savedPath = moduleSettings.outputDir / "component.description.json";
            moduleSettings.moduleDir = defaults.moduleDir;
            moduleSettings.outputDir /= "replay";
            ASSERT_EQ(commandLine({"--description", nativeText(savedPath)}, moduleSettings), 0);
            std::ifstream output(moduleSettings.outputDir / "component.module", std::ios::binary);
            ASSERT_TRUE(output.good());
            std::string text;
            std::getline(output, text, '\0');
            EXPECT_EQ(text, "path-modules/First/templates");
        }


        const std::u8string missingName = u8"\u7f3a\u5931.inja";
        const std::string missingText(missingName.begin(), missingName.end());

        for (const bool missingInclude : {false, true}) {
            SCOPED_TRACE(missingInclude);

            {
                std::ofstream broken(leftLeaf);

                if (missingInclude) {
                    broken << "{% include \"" << missingText << "\" %}";
                } else {
                    broken << "{% if %}";
                }

                ASSERT_TRUE(broken.good());
            }

            std::vector<Volary::Core::Bind::OutputFile> failedOutputs;

            try {
                failedOutputs = Volary::Core::Bind::Renderer().renderSet(directory / "first", Json::object(), "component");
                ADD_FAILURE() << "Expected a template error";
            } catch (const Volary::Core::Bind::Renderer::Error& error) {
                const std::string message = error.what();

                if (missingInclude) {
                    EXPECT_NE(message.find("first.inja"), std::string::npos) << message;
                    EXPECT_NE(message.find("failed accessing file at"), std::string::npos) << message;
                    EXPECT_NE(message.find(missingText), std::string::npos) << message;
                } else {
                    const auto path = leftLeaf.generic_u8string();
                    const std::string pathText(path.begin(), path.end());
                    EXPECT_NE(message.find(pathText), std::string::npos) << message;
                    EXPECT_NE(message.find("unmatched if"), std::string::npos) << message;
                }
            }

            EXPECT_TRUE(failedOutputs.empty());
            const auto generated = Generator(defaults).generate(savedDescription);
            EXPECT_FALSE(generated.succeeded);
            EXPECT_TRUE(generated.files.empty());
            ASSERT_EQ(generated.diagnostics.size(), 1u);
            const std::string& message = generated.diagnostics.front().message;

            if (missingInclude) {
                const auto path = (directory / "first/first.inja").generic_u8string();
                const std::string pathText(path.begin(), path.end());
                EXPECT_NE(message.find(pathText), std::string::npos) << message;
                EXPECT_NE(message.find("failed accessing file at"), std::string::npos) << message;
                EXPECT_NE(message.find(missingText), std::string::npos) << message;
            } else {
                const auto path = leftLeaf.generic_u8string();
                const std::string pathText(path.begin(), path.end());
                EXPECT_NE(message.find(pathText), std::string::npos) << message;
                EXPECT_NE(message.find("unmatched if"), std::string::npos) << message;
            }
        }

        Volary::Core::Bind::Report pathReport;
        EXPECT_NO_THROW(pathReport.errorAt(leftLeaf, 7, "template path diagnostic"));
        EXPECT_TRUE(pathReport.failed());
        EXPECT_EQ(pathReport.diagnostics().size(), 1u);

        if (pathReport.diagnostics().size() == 1u) {
            const auto path = leftLeaf.generic_u8string();
            EXPECT_EQ(pathReport.diagnostics().front().file, std::string(path.begin(), path.end()));
            EXPECT_EQ(pathReport.diagnostics().front().line, 7u);
            EXPECT_EQ(pathReport.diagnostics().front().message, "template path diagnostic");
        }

        for (const std::string failure : {"unknown-module", "wrong-parent", "wrong-default-owner"}) {
            SCOPED_TRACE(failure);
            auto admissionSettings = defaults;
            admissionSettings.targets.clear();
            Json firstSet{{"format_version", 1}, {"view", "First"}};
            Json secondSet{{"format_version", 1}, {"view", "Second"}};
            Json defaultSet{{"format_version", 1}, {"view", "First"}};
            std::string expectedCause;
            std::vector<std::filesystem::path> expectedPaths{directory / "first"};

            if (failure == "unknown-module") {
                firstSet["view"] = "Missing";
                expectedCause = "asks for module 'Missing', which is not registered";
            } else if (failure == "wrong-parent") {
                firstSet["parent"] = "Wrong";
                expectedCause = "names parent 'Wrong', but module 'First' derives from ''";
            } else {
                defaultSet["view"] = "Second";
                admissionSettings.templateSets.clear();
                admissionSettings.targets = {"First"};
                admissionSettings.modules = {
                    [] {
                        return std::make_unique<TemplateGenerator>("First", "", std::filesystem::path());
                    },
                    factory("Second", "", order)
                };
                expectedCause = "must select its owning module 'First'";
                expectedPaths = {directory / "modules/First/templates"};
            }

            std::ofstream(directory / "first/set.jsonc") << firstSet.dump();
            std::ofstream(directory / "second/set.jsonc") << secondSet.dump();
            std::ofstream(directory / "modules/First/templates/set.jsonc") << defaultSet.dump();
            const auto generated = Generator(admissionSettings).generate(savedDescription);
            EXPECT_FALSE(generated.succeeded);
            EXPECT_TRUE(generated.files.empty());
            ASSERT_EQ(generated.diagnostics.size(), 1u);
            const std::string& message = generated.diagnostics.front().message;
            EXPECT_NE(message.find(expectedCause), std::string::npos) << message;

            for (const std::filesystem::path& expectedPath : expectedPaths) {
                const auto path = expectedPath.generic_u8string();
                EXPECT_NE(message.find(std::string(path.begin(), path.end())), std::string::npos) << message;
            }
        }
    }
}

namespace
{

/** @brief Supplies independently owned export metadata through the ordinary module interface. */
class ExportGenerator : public Volary::Core::Bind::IGeneratorModule
{
public:
    ExportGenerator(std::string identity, std::string parent, Json contribution)
        : _identity(std::move(identity)), _parent(std::move(parent)), _contribution(std::move(contribution))
    {
    }

    std::string_view name() const noexcept override
    {
        return _identity;
    }

    std::string_view parentName() const noexcept override
    {
        return _parent;
    }

    void contributeExports(const Volary::Core::Bind::ModuleRun&, Json& exports) const override
    {
        EXPECT_EQ(exports, Json({{"types", Json::array()}}));
        exports = _contribution;
    }

private:
    std::string _identity;
    std::string _parent;
    Json _contribution;
};

/** @brief Captures one export fixture in a normal per-run module factory. */
Volary::Core::Bind::GeneratorFactory exportFactory(std::string name, std::string parent, Json contribution)
{
    return [name = std::move(name), parent = std::move(parent), contribution = std::move(contribution)]
    {
        return std::make_unique<ExportGenerator>(name, parent, contribution);
    };
}

}  // namespace

TEST(GeneratorExtensions, ExportsMergeOwnedContributionsIndependentlyOfSiblingOrder)
{
    const Json source = Volary::Core::Bind::IGeneratorModule::exportedType("type", "record", "Type");
    const Json native = Volary::Core::Bind::IGeneratorModule::exportedType("type", "record", "Type");
    const Json resource = Volary::Core::Bind::IGeneratorModule::exportedType("resource", "resource", "Texture");
    const Json mirror = Volary::Core::Bind::IGeneratorModule::exportedType("type", "mirror", "Type");
    std::string previous;
    for (bool reverse : {false, true})
    {
        Volary::Core::Bind::Binder::Config config;
        config.name = "component";
        config.targets = {"Managed", "Sibling"};
        config.modules = {
            exportFactory("Source", "", {{"types", Json::array({source})}}),
            exportFactory("Native", "Source", {{"types", Json::array({native, mirror})}, {"header", "component.h"}}),
            exportFactory("Managed", "Native", {{"types", Json::array({
                Json{{"id", "type"}, {"kind", "record"}, {"cs", "global::Type"}},
                Json{{"id", "type"}, {"kind", "mirror"}, {"cs", "global::Mirror"}}})},
                {"type_defaults", {{"cs", nullptr}}}}),
            exportFactory("Sibling", "", {{"types", Json::array({resource})}, {"resource_namespace", "Images"}})};
        if (reverse)
        {
            std::reverse(config.modules.begin(), config.modules.end());
        }
        const auto result = Volary::Core::Bind::Binder(config).run(description());
        ASSERT_TRUE(result.succeeded);
        const auto output = std::find_if(result.files.begin(), result.files.end(), [](const Volary::Core::Bind::OutputFile& file)
        {
            return file.relativePath == "component.exports.json";
        });
        ASSERT_NE(output, result.files.end());
        const Json exports = Json::parse(output->contents);
        EXPECT_FALSE(exports.contains("type_defaults"));
        EXPECT_EQ(exports.at("header"), "component.h");
        EXPECT_EQ(exports.at("resource_namespace"), "Images");
        ASSERT_EQ(exports.at("types").size(), 3u);
        EXPECT_EQ(exports.at("types").at(0).at("cs"), "global::Type");
        EXPECT_EQ(exports.at("types").at(1).at("kind"), "mirror");
        EXPECT_EQ(exports.at("types").at(2).at("kind"), "resource");
        EXPECT_TRUE(exports.at("types").at(2).at("cs").is_null());
        if (reverse)
        {
            EXPECT_EQ(output->contents, previous);
        }
        previous = output->contents;
    }
}

TEST(GeneratorExtensions, ExportConflictsAndMalformedIdentitiesFailWithoutOutput)
{
    const Json source = Volary::Core::Bind::IGeneratorModule::exportedType("type", "record", "Type");
    const Json tagged = {{"id", "type"}, {"kind", "record"}, {"label", "same value"}};
    const std::vector<std::pair<Json, Json>> conflicts = {
        {{{"types", Json::array({source})}}, {{"types", Json::array({
            Volary::Core::Bind::IGeneratorModule::exportedType("type", "record", "Different")})}}},
        {{{"types", Json::array({tagged})}}, {{"types", Json::array({tagged})}}},
        {{{"types", Json::array({source, source})}}, {{"types", Json::array()}}},
        {{{"types", Json::array({Json{{"kind", "record"}}})}}, {{"types", Json::array()}}},
        {{{"types", Json::array()}, {"name", "replacement"}}, {{"types", Json::array()}}},
        {{{"types", Json::array()}, {"header", "first.h"}}, {{"types", Json::array()}, {"header", "second.h"}}},
        {{{"types", Json::array({tagged})}}, {{"types", Json::array()}, {"type_defaults", {{"label", nullptr}}}}}};
    for (const auto& [first, second] : conflicts)
    {
        SCOPED_TRACE(first.dump());
        SCOPED_TRACE(second.dump());
        Volary::Core::Bind::Binder::Config config;
        config.name = "component";
        config.targets = {"First", "Second"};
        config.modules = {exportFactory("First", "", first), exportFactory("Second", "", second)};
        const auto result = Volary::Core::Bind::Binder(config).run(description());
        EXPECT_FALSE(result.succeeded);
        EXPECT_FALSE(result.diagnostics.empty());
        EXPECT_TRUE(result.files.empty());
    }
}

TEST_F(TemplateAdmissionTest, CommandLineDescribeOnlyReplacesInheritedGenerationRequests)
{
    auto defaults = parseConfig();
    defaults.outputDir = _directory / "outputs";
    defaults.descriptionFile = _directory / "missing.json";
    defaults.targets = {"Missing"};
    defaults.templateSets = {_directory / "missing-set"};
    defaults.prefix = "Inherited";
    ASSERT_EQ(commandLine({"--describe-only"}, defaults), 0);
    EXPECT_TRUE(std::filesystem::is_regular_file(defaults.outputDir / "component.description.json"));
    EXPECT_FALSE(std::filesystem::exists(defaults.outputDir / "component.bound.json"));
    for (const std::string option : {"--generate", "--template-set"})
    {
        SCOPED_TRACE(option);
        EXPECT_NE(commandLine({"--describe-only", option, "Missing"}, defaults), 0);
        EXPECT_NE(commandLine({option, "Missing", "--describe-only"}, defaults), 0);
    }
}

TEST_F(TemplateAdmissionTest, CommandLineSelectionModifiersReplaceInheritedSavedDescriptionMode)
{
    for (const std::string option : {"--describe", "--select"})
    {
        SCOPED_TRACE(option);
        auto defaults = parseConfig();
        defaults.outputDir = _directory / (option == "--describe" ? "described" : "selected");
        defaults.descriptionFile = _directory / "missing.json";
        ASSERT_EQ(commandLine({option, option == "--describe" ? "Movement" : "ExampleMarker"}, defaults), 0);
        std::ifstream stream(defaults.outputDir / "component.description.json");
        const Json saved = Json::parse(stream);
        EXPECT_FALSE(saved.at("declarations").empty());
        EXPECT_EQ(saved.at("inputs").at("describe"), Json::array({"Movement"}));
    }
}

TEST_F(TemplateAdmissionTest, DirectStagesValidateOnlySettingsTheyConsume)
{
    auto settings = parseConfig();
    settings.name.clear();
    const auto described = Generator(settings).describe();
    ASSERT_TRUE(described.succeeded);
    settings.name = "component";
    settings.targets = {"Neutral"};
    settings.modules = {[] { return std::make_unique<ProductGenerator>("Neutral", "", "", false, false, nullptr); }};
    const auto generated = Generator(settings).generate(described.description);
    ASSERT_TRUE(generated.succeeded);
    ASSERT_FALSE(generated.files.empty());
    EXPECT_TRUE(settings.outputDir.empty());
    EXPECT_TRUE(settings.prefix.empty());

    // Already-owned facts make parser settings irrelevant to generation.
    settings.headers = {_directory / "does-not-exist.h"};
    settings.arguments = {"--invalid-compiler-argument"};
    EXPECT_TRUE(Generator(settings).generate(described.description).succeeded);

    settings = parseConfig();
    settings.targets = {"Neutral"};
    settings.modules = {[] { return std::make_unique<ProductGenerator>("Neutral", "", "", false, false, nullptr); }};
    settings.outputDir = _directory / "outputs";
    EXPECT_EQ(commandLine({}, settings), 0);
}

TEST_F(TemplateAdmissionTest, DirectAndCommandLineRejectContradictoryEffectiveInputModes)
{
    const auto input = _directory / "saved.json";
    {
        std::ofstream stream(input);
        stream << description().dump();
    }
    auto settings = parseConfig();
    settings.descriptionFile = input;
    settings.outputDir = _directory / "outputs";
    const auto described = Generator(settings).describe();
    EXPECT_FALSE(described.succeeded);
    ASSERT_FALSE(described.diagnostics.empty());
    EXPECT_NE(described.diagnostics[0].message.find("cannot be combined with parsing inputs"), std::string::npos);
    EXPECT_NE(commandLine({}, settings), 0);

    settings.headers.clear();
    settings.arguments.clear();
    settings.describe.clear();
    settings.name.clear();
    settings.outputDir.clear();
    EXPECT_TRUE(Generator(settings).describe().succeeded);
}

TEST_F(TemplateAdmissionTest, DirectAndCommandLineRejectInvalidGeneratedIdentity)
{
    for (const std::string invalid : {"name", "prefix"})
    {
        SCOPED_TRACE(invalid);
        auto settings = parseConfig();
        settings.targets = {"Neutral"};
        settings.modules = {[] { return std::make_unique<ProductGenerator>("Neutral", "", "", false, false, nullptr); }};
        settings.name = invalid == "name" ? "INVALID-NAME" : "component";
        settings.prefix = invalid == "prefix" ? "invalid-prefix" : "";
        settings.outputDir = _directory / "outputs";
        const auto generated = Generator(settings).generate(description());
        EXPECT_FALSE(generated.succeeded);
        EXPECT_TRUE(generated.files.empty());
        ASSERT_FALSE(generated.diagnostics.empty());
        EXPECT_NE(generated.diagnostics[0].message.find("invalid --" + invalid), std::string::npos);
        EXPECT_NE(commandLine({}, settings), 0);
        EXPECT_FALSE(Generator(settings).run());
    }
}

TEST_F(TemplateAdmissionTest, DirectAndCommandLineAcceptHeaderListsWithDefaultCompilerArguments)
{
    const auto headers = _directory / "headers.txt";
    {
        std::ofstream stream(headers);
        const auto fixtureBytes = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).generic_u8string();
        stream << std::string(fixtureBytes.begin(), fixtureBytes.end()) << '\n';
    }
    auto settings = parseConfig();
    settings.headers.clear();
    settings.arguments.clear();
    settings.headerList = headers;
    EXPECT_TRUE(Generator(settings).describe().succeeded);
    settings.outputDir = _directory / "outputs";
    EXPECT_EQ(commandLine({}, settings), 0);
}

TEST_F(TemplateAdmissionTest, ReplayDefaultTailMethodsPreserveDeclarationAndReceiverCallFacts) {
    for (const std::string form : {"public_default", "private_default", "public_nodefault", "private_nodefault"}) {
        SCOPED_TRACE(form);
        const bool privateBase = form.starts_with("private_");
        const bool defaultTail = form.ends_with("_default");

        for (const bool sourceMarked : {false, true}) {
            SCOPED_TRACE(sourceMarked);
            std::string source = R"(
namespace replay {
class Tail {
public:
    Tail() = default;
private:
    int value = 0;
};
class Base {
public:
#ifdef REPLAY_SOURCE_MARKER
    [[clang::annotate("replay::api")]]
#endif
    int read(int value DEFAULT_TAIL) const {
        return value;
    }
};
class [[clang::annotate("replay::api")]] Derived : BASE_ACCESS Base {
public:
    using Base::read;
};
}
)";
            std::string access = "public";
            if (privateBase) {
                access = "private";
            }

            source.replace(source.find("BASE_ACCESS"), std::string("BASE_ACCESS").size(), access);
            std::string tail;
            if (defaultTail) {
                tail = ", Tail tail = {}";
            }

            source.replace(source.find("DEFAULT_TAIL"), std::string("DEFAULT_TAIL").size(), tail);
            const auto header = _directory / "ReplayMethods.h";
            std::ofstream(header) << source;
            auto settings = parseConfig();
            settings.headers = {header};
            settings.sourceRoot = _directory;
            settings.describe.clear();
            settings.select = {"replay::api"};
            settings.targets = {"Swig"};
            settings.prefix = "Test";
            settings.moduleDir = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path().parent_path().parent_path() /
                "tools/entropy-reflect/modules";
            if (sourceMarked) {
                settings.arguments.push_back("-DREPLAY_SOURCE_MARKER");
            }

            const auto described = Generator(settings).describe();
            ASSERT_TRUE(described.succeeded);
            Json document = described.description;
            Json& declarations = document.at("declarations");
            const auto base = std::find_if(declarations.begin(), declarations.end(), [](const Json& declaration) {
                return declaration.value("qualified", "") == "replay::Base";
            });
            const auto derived = std::find_if(declarations.begin(), declarations.end(), [](const Json& declaration) {
                return declaration.value("qualified", "") == "replay::Derived";
            });
            ASSERT_NE(base, declarations.end());
            ASSERT_NE(derived, declarations.end());
            Json& methods = base->at("methods");
            const auto method = std::find_if(methods.begin(), methods.end(), [](const Json& declaration) {
                return declaration.value("name", "") == "read";
            });
            ASSERT_NE(method, methods.end());
            Json expectedCalls = Json::array({Json{{"arity", 1}, {"state", "resolved"}}});
            if (defaultTail) {
                expectedCalls.push_back(Json{{"arity", 2}, {"state", "resolved"}});
                ASSERT_TRUE(method->contains("direct_calls"));
                EXPECT_EQ(method->at("direct_calls"), expectedCalls);
            } else {
                EXPECT_FALSE(method->contains("direct_calls"));
            }

            Json& lookups = derived->at("member_lookup");
            const auto lookup = std::find_if(lookups.begin(), lookups.end(), [](const Json& row) {
                return row.value("name", "") == "read";
            });
            ASSERT_NE(lookup, lookups.end());
            ASSERT_EQ(lookup->at("members").size(), 1u);
            const Json& exposure = lookup->at("members").front();
            EXPECT_EQ(exposure.at("id"), method->at("id"));
            EXPECT_EQ(exposure.at("access"), "public");
            EXPECT_EQ(exposure.at("using"), true);
            ASSERT_TRUE(exposure.contains("direct_calls"));
            EXPECT_EQ(exposure.at("direct_calls"), expectedCalls);
            if (!sourceMarked) {
                EXPECT_TRUE(method->at("selected_by").empty());
                (*method)["annotations"] = derived->at("annotations");
                (*method)["selected_by"] = derived->at("selected_by");
            }

            EXPECT_EQ(Json::parse(document.dump()), document);
        }
    }
}

TEST_F(TemplateAdmissionTest, ReplayDefaultTailFactsFollowUnselectedFreeFunctionsAndConstructors) {
    for (const std::string kind : {"free", "constructor_default", "constructor_nodefault"}) {
        SCOPED_TRACE(kind);
        const bool constructor = kind != "free";
        const bool defaultTail = kind != "constructor_nodefault";

        for (const bool sourceMarked : {false, true}) {
            SCOPED_TRACE(sourceMarked);
            const auto header = _directory / "ReplayCallables.h";
            std::ofstream source(header);
            source << "namespace replay {\n";
            if (defaultTail) {
                source << R"(
class Tail {
public:
    Tail() = default;
private:
    int value = 0;
};
)";
            } else {
                source << R"(
struct Tail {
    int value = 0;
};
)";
            }

            source << R"(
class [[clang::annotate("replay::api")]] Marker {
};
)";
            if (kind == "free") {
                source << R"(
#ifdef REPLAY_SOURCE_MARKER
[[clang::annotate("replay::api")]]
#endif
inline int freeCall(int value, Tail tail = {}) {
    return value;
}
inline constexpr auto anchor = &freeCall;
)";
            } else {
                source << R"(
class
#ifdef REPLAY_SOURCE_MARKER
[[clang::annotate("replay::api")]]
#endif
Created {
public:
#ifdef REPLAY_SOURCE_MARKER
    [[clang::annotate("replay::api")]]
#endif
)";
                source << "    Created(Tail tail";
                if (defaultTail) {
                    source << " = {}";
                }

                source << R"() {
    }
};
struct [[clang::annotate("replay::api")]] Carrier {
    Created value;
};
)";
            }

            source << "}\n";
            source.close();
            auto settings = parseConfig();
            settings.headers = {header};
            settings.sourceRoot = _directory;
            settings.describe.clear();
            settings.select = {"replay::api"};
            settings.targets = {"Swig"};
            settings.prefix = "Test";
            settings.moduleDir = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path().parent_path().parent_path() /
                "tools/entropy-reflect/modules";
            std::string qualified = "replay::Created";
            unsigned firstArity = 0;
            if (!defaultTail) {
                firstArity = 1;
            }

            if (kind == "free") {
                settings.describe = {"replay::anchor"};
                qualified = "replay::freeCall";
                firstArity = 1;
            }

            if (sourceMarked) {
                settings.arguments.push_back("-DREPLAY_SOURCE_MARKER");
            }

            const auto described = Generator(settings).describe();
            ASSERT_TRUE(described.succeeded);
            Json document = described.description;
            Json& declarations = document.at("declarations");
            const auto owner = std::find_if(declarations.begin(), declarations.end(), [&](const Json& declaration) {
                return declaration.value("qualified", "") == qualified;
            });
            const auto marker = std::find_if(declarations.begin(), declarations.end(), [](const Json& declaration) {
                return declaration.value("qualified", "") == "replay::Marker";
            });
            ASSERT_NE(owner, declarations.end());
            ASSERT_NE(marker, declarations.end());
            Json* callable = &*owner;
            size_t constructorIndex = 0;
            if (constructor) {
                Json& constructors = owner->at("constructors");
                const auto found = std::find_if(constructors.begin(), constructors.end(), [](const Json& declaration) {
                    return declaration.at("params").size() == 1 &&
                        declaration.at("params").front().at("type").value("spelling", "") == "Tail";
                });
                ASSERT_NE(found, constructors.end());
                constructorIndex = static_cast<size_t>(std::distance(constructors.begin(), found));
                callable = &*found;
                EXPECT_EQ(callable->at("params").front().at("default").is_null(), !defaultTail);
            }

            ASSERT_TRUE(callable->contains("direct_calls"));
            Json expectedCalls = Json::array({Json{{"arity", firstArity}, {"state", "resolved"}}});
            if (defaultTail) {
                expectedCalls.push_back(Json{{"arity", firstArity + 1}, {"state", "resolved"}});
            }

            EXPECT_EQ(callable->at("direct_calls"), expectedCalls);
            if (!sourceMarked) {
                EXPECT_TRUE(owner->at("selected_by").empty());
                EXPECT_TRUE(callable->at("selected_by").empty());
                (*callable)["annotations"] = marker->at("annotations");
                (*callable)["selected_by"] = marker->at("selected_by");
                if (constructor) {
                    (*owner)["annotations"] = marker->at("annotations");
                    (*owner)["selected_by"] = marker->at("selected_by");
                }
            }

            EXPECT_EQ(Json::parse(document.dump()), document);
        }
    }
}

TEST_F(TemplateAdmissionTest, UnicodeHeaderPathsRetainFullDeclarationsAndRelativeLocations) {
    for (const std::u8string directoryName : {u8"Ascii", u8"caf\u00e9", u8"\u7ec4\u4ef6"}) {
        const auto directory = _directory / std::filesystem::path(directoryName);
        std::filesystem::create_directories(directory);
        const auto header = directory / "UnicodeProbe.h";
        std::ofstream(header) << "struct UnicodeProbe { int value; };\n";
        const auto headerText = header.generic_u8string();
        const std::string absoluteHeader(headerText.begin(), headerText.end());
        SCOPED_TRACE(absoluteHeader);
        const auto headerList = _directory / "headers.txt";

        {
            std::ofstream stream(headerList, std::ios::binary);
            stream << absoluteHeader << '\n';
            ASSERT_TRUE(stream.good());
        }

        for (const bool listed : {false, true}) {
            SCOPED_TRACE(listed);

            for (const int rootMode : {1, 2}) {
                SCOPED_TRACE(rootMode);
                auto settings = parseConfig();
                settings.describe = {"UnicodeProbe"};
                settings.headers = {header};
                std::string expectedHeader = absoluteHeader;

                if (listed) {
                    settings.headers.clear();
                    settings.headerList = headerList;
                }

                if (rootMode == 1) {
                    settings.sourceRoot = directory;
                    expectedHeader = "UnicodeProbe.h";
                } else if (rootMode == 2) {
                    settings.sourceRoot = _directory;
                    expectedHeader = std::string(directoryName.begin(), directoryName.end()) + "/UnicodeProbe.h";
                }

                const auto described = Generator(settings).describe();
                ASSERT_TRUE(described.succeeded);
                EXPECT_NE(std::find(described.dependencies.begin(), described.dependencies.end(),
                                    std::filesystem::absolute(header).lexically_normal()), described.dependencies.end());
                const Json document = Json::parse(described.description.dump());
                EXPECT_EQ(document.at("inputs").at("headers"), Json::array({expectedHeader}));
                const auto& declarations = document.at("declarations");
                const auto record = std::find_if(declarations.begin(), declarations.end(), [](const Json& declaration) {
                    return declaration.value("qualified", std::string()) == "UnicodeProbe";
                });
                ASSERT_NE(record, declarations.end());
                EXPECT_EQ(record->at("described"), "full");
                EXPECT_EQ(record->at("location").at("file"), expectedHeader);
                ASSERT_EQ(record->at("fields").size(), 1u);
                EXPECT_EQ(record->at("fields").at(0).at("name"), "value");
                EXPECT_EQ(record->at("fields").at(0).at("location").at("file"), expectedHeader);

                settings.outputDir = directory / "outputs";
                ASSERT_TRUE(Generator(settings).run());
                std::ifstream depfile(settings.outputDir / "component.d", std::ios::binary);
                ASSERT_TRUE(depfile.good());
                std::string makeDependencies;
                Json dependencyFiles;
                std::string line;
                const std::string dependencyMarker = "# entropy-reflect-dependencies ";

                while (std::getline(depfile, line)) {
                    if (line.starts_with(dependencyMarker)) {
                        dependencyFiles = Json::parse(line.substr(dependencyMarker.size()));
                    } else {
                        makeDependencies += line + '\n';
                    }
                }

                ASSERT_TRUE(dependencyFiles.is_array());
                EXPECT_NE(std::find(dependencyFiles.begin(), dependencyFiles.end(), Json(absoluteHeader)),
                          dependencyFiles.end());
                std::string escapedHeader;

                for (const char character : absoluteHeader) {
                    if (character == '$') {
                        escapedHeader += '$';
                    } else if (character == ' ' || character == '\t' || character == '#' || character == '\\') {
                        escapedHeader += '\\';
                    }

                    escapedHeader += character;
                }

                EXPECT_TRUE(makeDependencies.find("\n  " + escapedHeader + '\n') != std::string::npos ||
                            makeDependencies.find("\n  " + escapedHeader + " \\\n") != std::string::npos);
            }
        }
    }
}


TEST_F(TemplateAdmissionTest, DirectRunAndCommandLineRejectUnusedBindingOptions)
{
    auto settings = parseConfig();
    settings.outputDir = _directory / "prefix";
    settings.prefix = "Test";
    EXPECT_FALSE(Generator(settings).run());
    EXPECT_NE(commandLine({}, settings), 0);
    EXPECT_FALSE(std::filesystem::exists(settings.outputDir));
}

TEST(GeneratorDescription, RequiredSemanticChildrenCannotDisappearFromPresentSignaturesAndFields)
{
    Json complete = description();
    Json& record = complete["declarations"][0];
    record["described"] = "reference";
    record["fields"][0]["name"] = "speed";
    record["fields"][0]["type"] = builtinType("float");
    record["fields"][1]["name"] = "_elapsed";
    record["fields"][1]["type"] = builtinType("float");
    record["bases"] = Json::array({baseNode(recordType("Base", "Base"))});
    complete["declarations"].push_back(recordNode("Base", "Base"));
    const std::size_t functionIndex = complete["declarations"].size();
    complete["declarations"].push_back(functionNode("function:consume", "consume",
        Json::array({parameterNode("payload", builtinType("int"))})));
    Volary::Core::Bind::Report control;
    const bool controlValid = Volary::Core::Bind::Description::validate(complete, control);
    ASSERT_TRUE(controlValid) << (control.diagnostics().empty() ? std::string() : control.diagnostics().front().message);
    Volary::Core::Bind::Report legacy;
    EXPECT_TRUE(Volary::Core::Bind::Description::validate(description(), legacy));
    for (const std::string missing : {"parameter_type", "function_return", "function_params", "field_name", "field_type", "base_type"})
    {
        SCOPED_TRACE(missing);
        Json malformed = complete;
        if (missing == "parameter_type")
        {
            malformed["declarations"][functionIndex]["params"][0].erase("type");
        }
        else if (missing == "function_return")
        {
            malformed["declarations"][functionIndex].erase("return");
        }
        else if (missing == "function_params")
        {
            malformed["declarations"][functionIndex].erase("params");
        }
        else if (missing == "base_type")
        {
            malformed["declarations"][0]["bases"][0].erase("type");
        }
        else
        {
            malformed["declarations"][0]["fields"][0].erase(missing == "field_name" ? "name" : "type");
        }
        Volary::Core::Bind::Report report;
        EXPECT_FALSE(Volary::Core::Bind::Description::validate(malformed, report));
        ASSERT_FALSE(report.diagnostics().empty());
        EXPECT_NE(report.diagnostics().front().message.find("requires '"), std::string::npos);
        Volary::Core::Bind::Binder::Config config;
        config.name = "component";
        const auto rejected = Volary::Core::Bind::Binder(config).run(malformed);
        EXPECT_FALSE(rejected.succeeded);
        EXPECT_TRUE(rejected.files.empty());
    }
}

TEST(GeneratorAnnotations, OverloadedRegistrationNamesRequireAnExactDeclarationIdentity)
{
    for (const bool reverse : {false, true})
    {
        SCOPED_TRACE(reverse);
        Json document = description();
        Json overloads = Json::array();
        for (const std::string type : {"int", "float"})
        {
            Json overload = functionNode("function:tag:" + type, "Example::tag",
                Json::array({parameterNode("value", builtinType(type))}));
            overload["signature_key"] = "tag(" + type + ")";
            overloads.push_back(overload);
        }
        if (reverse)
        {
            std::reverse(overloads.begin(), overloads.end());
        }
        for (const Json& overload : overloads)
        {
            document["declarations"].push_back(overload);
        }
        document["declarations"][0]["fields"][0]["annotations"] = Json::array({
            annotationNode("entropy::field", Json::array({
                Json{{"kind", "decl"}, {"id", "function:tag:float"}, {"qualified", "Example::tag"},
                    {"specialization", false}},
                stringValue("speedLabel")}))});

        Volary::Core::Bind::Report validation;
        ASSERT_TRUE(Volary::Core::Bind::Description::validate(document, validation));
        const Volary::Core::Bind::Description index(document);
        auto definition = renameDefinition();
        definition.tag = "Example::tag";
        Volary::Core::Bind::Report ambiguousReport;
        Volary::Core::Bind::Annotations ambiguous(index, ambiguousReport);
        EXPECT_FALSE(ambiguous.addDefinition(definition));
        ASSERT_EQ(ambiguousReport.diagnostics().size(), 1u);
        EXPECT_NE(ambiguousReport.diagnostics()[0].message.find("ambiguous tag 'Example::tag'"), std::string::npos);

        definition.tag = "function:tag:float";
        Volary::Core::Bind::Report exactReport;
        Volary::Core::Bind::Annotations exact(index, exactReport);
        ASSERT_TRUE(exact.addDefinition(definition));
        ASSERT_TRUE(exact.resolve());
        const Json* value = exact.find("Movement::speed", "example::yaml_name");
        ASSERT_NE(value, nullptr);
        EXPECT_EQ(*value, "speedLabel");
        EXPECT_TRUE(exactReport.diagnostics().empty());
    }
}



TEST_F(TemplateAdmissionTest, BuiltinPurposePlacementAndProjectRoleSpoofingFailBeforeConsumers)
{
    const auto header = _directory / "OccurrenceTargets.h";
    std::ofstream(header) << R"cpp(
namespace EntropyEngine::Core { enum ReflectPurpose { Retain }; }
struct [[clang::annotate("entropy::class")]] Component {
    [[clang::annotate("entropy::field", EntropyEngine::Core::Retain)]] int value;
};
)cpp";
    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe.clear();
    settings.select = {"entropy::class", "entropy::field"};
    settings.prefix = "Test";
    settings.moduleDir = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path().parent_path().parent_path() /
        "tools/entropy-reflect/modules";
    const auto described = Generator(settings).describe();
    ASSERT_TRUE(described.succeeded);
    for (const std::string target : {"Reflect", "Swig"})
    {
        settings.targets = {target};
        const auto result = Generator(settings).generate(described.description);
        EXPECT_FALSE(result.succeeded);
        EXPECT_TRUE(std::any_of(result.diagnostics.begin(), result.diagnostics.end(), [](const auto& diagnostic)
        {
            return diagnostic.message.find("does not permit target kind 'field'") != std::string::npos;
        }));
    }
    Json document = described.description;
    Volary::Core::Bind::Report report;
    Volary::Core::Bind::Annotations::Definition definition{"Project.Retain", "entropy::field", "EntropyEngine::Core::Retain", {"field"}, {}, {}};
    definition.role = "C.Purpose.Retain";
    EXPECT_FALSE(Volary::Core::Bind::Annotations::addDefinition(document, definition, "Project", report));
    EXPECT_EQ(document, described.description);
}

TEST_F(TemplateAdmissionTest, WholeMarkerDeclarationsRemainNeutralAcrossHostsAndReplay)
{
    class Labels final : public Volary::Core::Bind::IGeneratorModule
    {
    public:
        explicit Labels(bool optionalTag) : _optionalTag(optionalTag) {}
        std::string_view name() const noexcept override { return "Labels"; }
        std::string_view parentName() const noexcept override { return "Reflect"; }
        void registerAnnotations(Volary::Core::Bind::Annotations& annotations) const override
        {
            Volary::Core::Bind::Annotations::Definition definition{"example::label", "example::label", "", {"record"},
                {Volary::Core::Bind::Annotations::ArgumentKind::String}};
            definition.optionalTag = _optionalTag;
            annotations.addDefinition(std::move(definition));
        }
        Json buildView(Volary::Core::Bind::ModuleRun& run) override
        {
            bool found = false;
            run.annotations->facts().visitDeclarations([&](const Json& declaration)
            {
                if (declaration.value("qualified", std::string()) == "Sample")
                {
                    const Json* value = run.annotations->find(declaration.at("id").get_ref<const std::string&>(), "example::label");
                    EXPECT_NE(value, nullptr);
                    if (value != nullptr)
                    {
                        EXPECT_EQ(value->at(0).at("value"), "a display label");
                        found = true;
                    }
                }
            });
            EXPECT_TRUE(found);
            return Json::object();
        }
    private:
        bool _optionalTag;
    };
    const auto header = _directory / "WholeMarker.h";
    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe.clear();
    settings.select = {"example::api", "example::label"};
    settings.prefix = "Test";
    settings.moduleDir = std::filesystem::path(REFLECT_EXTENSION_FIXTURE).parent_path().parent_path().parent_path().parent_path() /
        "tools/entropy-reflect/modules";
    for (const bool conventionalPurpose : {false, true})
    {
        {
            std::ofstream source(header);
            if (conventionalPurpose)
            {
                source << "namespace EntropyEngine::Core { enum ReflectPurpose { Retain, Release }; }\n";
            }
            source << "struct [[clang::annotate(\"example::label\", \"a display label\")]] Sample {\n";
            if (conventionalPurpose)
            {
                source << "[[clang::annotate(\"example::api\", EntropyEngine::Core::Retain, \"number\")]] void number() const noexcept;\n";
                source << "[[clang::annotate(\"example::api\", EntropyEngine::Core::Release)]] void drop() const noexcept;\n";
            }
            source << "};\n";
        }
        const auto described = Generator(settings).describe();
        ASSERT_TRUE(described.succeeded);
        for (const bool optionalTag : {false, true})
        {
            settings.modules = {[optionalTag] { return std::make_unique<Labels>(optionalTag); }};
            settings.targets = {"Labels"};
            const auto missing = Generator(settings).generate(described.description);
            EXPECT_FALSE(missing.succeeded);
            EXPECT_TRUE(std::any_of(missing.diagnostics.begin(), missing.diagnostics.end(), [](const auto& diagnostic)
            {
                return diagnostic.message.find("has no matching project syntax declaration") != std::string::npos;
            }));
        }
        Json document = described.description;
        Volary::Core::Bind::Report report;
        ASSERT_TRUE(Volary::Core::Bind::Annotations::addDefinition(document,
            {"example::label", "example::label", "", {"record"}, {Volary::Core::Bind::Annotations::ArgumentKind::String}},
            "Labels", report));
        Json captured;
        settings.modules = {[&captured] { return std::make_unique<ReflectionCapture>(captured); },
            [] { return std::make_unique<Labels>(false); }};
        settings.targets = {"ReflectionCapture"};
        ASSERT_TRUE(Generator(settings).generate(document).succeeded);
        const Json neutral = captured;
        settings.targets = {"Swig", "Labels", "ReflectionCapture"};
        const auto native = Generator(settings).generate(document);
        for (const auto& diagnostic : native.diagnostics)
        {
            EXPECT_NE(diagnostic.severity, "error") << diagnostic.message;
        }
        ASSERT_TRUE(native.succeeded);
        EXPECT_EQ(captured, neutral);
        const auto replay = Generator(settings).generate(Json::parse(document.dump()));
        ASSERT_TRUE(replay.succeeded);
        EXPECT_EQ(captured, neutral);
        ASSERT_EQ(replay.files.size(), native.files.size());
        for (size_t index = 0; index < native.files.size(); ++index)
        {
            EXPECT_EQ(replay.files[index].relativePath, native.files[index].relativePath);
            EXPECT_EQ(replay.files[index].contents, native.files[index].contents);
        }
    }
}

TEST(GeneratorAnnotations, PersistedSyntaxUsesTheSameDefinitionAndPreservesItsOwner)
{
    Json document = description();
    document["declarations"][0]["fields"][0]["annotations"] = Json::array({
        sourceRename(stringValue("movementSpeed"))});
    Volary::Core::Bind::Report report;
    ASSERT_TRUE(Volary::Core::Bind::Annotations::addDefinition(document, renameDefinition(), "Yaml", report));
    ASSERT_EQ(document.at("extensions").at("annotation_definitions").size(), 1u);
    EXPECT_EQ(document.at("extensions").at("annotation_definitions")[0].at("owner"), "Yaml");
    EXPECT_FALSE(document.at("extensions").at("annotation_definitions")[0].contains("role"));
    const Json reloaded = Json::parse(document.dump());
    ASSERT_TRUE(Volary::Core::Bind::Description::validate(reloaded, report));
    const Volary::Core::Bind::Description index(reloaded);
    Volary::Core::Bind::Annotations annotations(index, report);
    ASSERT_TRUE(annotations.addDefinition(renameDefinition()));
    ASSERT_TRUE(annotations.resolve());
    ASSERT_NE(annotations.find("Movement::speed", "example::yaml_name"), nullptr);
    EXPECT_EQ(*annotations.find("Movement::speed", "example::yaml_name"), "movementSpeed");
    Json forged = reloaded;
    forged["extensions"]["annotation_definitions"][0]["role"] = "Example.Role";
    Volary::Core::Bind::Report invalid;
    EXPECT_FALSE(Volary::Core::Bind::Description::validate(forged, invalid));
    ASSERT_EQ(invalid.diagnostics().size(), 1u);
    EXPECT_NE(invalid.diagnostics()[0].message.find("role"), std::string::npos);
}

TEST(GeneratorAnnotations, ProjectSyntaxOwnershipCannotDependOnDeclarationOrder)
{
    for (const std::string firstOwner : {"Yaml", "Usd"})
    {
        const std::string secondOwner = firstOwner == "Yaml" ? "Usd" : "Yaml";
        Json document = description();
        Volary::Core::Bind::Report report;
        ASSERT_TRUE(Volary::Core::Bind::Annotations::addDefinition(document, renameDefinition(), firstOwner, report));
        const Json before = document;
        EXPECT_FALSE(Volary::Core::Bind::Annotations::addDefinition(document, renameDefinition(), secondOwner, report));
        EXPECT_EQ(document, before);
        ASSERT_EQ(report.diagnostics().size(), 1u);
        EXPECT_NE(report.diagnostics().front().message.find("is owned by"), std::string::npos);

        Json conflicting = before;
        Json duplicate = conflicting["extensions"]["annotation_definitions"][0];
        duplicate["owner"] = secondOwner;
        conflicting["extensions"]["annotation_definitions"].push_back(std::move(duplicate));
        Volary::Core::Bind::Report replayReport;
        ASSERT_TRUE(Volary::Core::Bind::Description::validate(conflicting, replayReport));
        const Volary::Core::Bind::Description replay(conflicting);
        Volary::Core::Bind::Annotations annotations(replay, replayReport);
        EXPECT_FALSE(annotations.resolve());
        ASSERT_EQ(replayReport.diagnostics().size(), 1u);
        EXPECT_NE(replayReport.diagnostics().front().message.find("is owned by"), std::string::npos);

        Json source = description();
        Json syntax = before.at("extensions").at("annotation_definitions")[0];
        syntax.erase("tag");
        Json declarations = Json::array();
        for (const std::string owner : {firstOwner, secondOwner})
        {
            syntax["owner"] = owner;
            declarations.push_back(Json{{"name", "entropy::annotation"}, {"args", Json::array({
                Json{{"value", stringValue(syntax.dump())}}})}});
        }
        source["declarations"][1]["annotations"] = std::move(declarations);
        Volary::Core::Bind::Report sourceReport;
        const Volary::Core::Bind::Description sourceIndex(source);
        Volary::Core::Bind::Annotations sourceAnnotations(sourceIndex, sourceReport);
        EXPECT_FALSE(sourceAnnotations.resolve());
        ASSERT_FALSE(sourceReport.diagnostics().empty());
        EXPECT_NE(sourceReport.diagnostics().front().message.find("is owned by"), std::string::npos);
    }
}

TEST_F(TemplateAdmissionTest, NormalOverloadRejectionPreservesIndependentSpecialMembers)
{
    const auto header = _directory / "Outcomes.h";
    std::ofstream(header) << R"cpp(
template<bool Enabled, class T = void> struct Enable {};
template<class T> struct Enable<true, T> { using type = T; };
template<bool Enabled> using EnableT = typename Enable<Enabled>::type;
struct [[clang::annotate("sample::api")]] Sfinae
{
    template<class... Args, class = EnableT<(sizeof...(Args) > 0)>> explicit Sfinae(Args&&...);
};
struct [[clang::annotate("sample::api")]] Constraint
{
    template<class T = int> requires (sizeof(typename T::missing) > 0) Constraint();
};
struct [[clang::annotate("sample::api")]] Requires
{
    template<class... Args> requires (sizeof...(Args) > 0) explicit Requires(Args&&...);
};
struct [[clang::annotate("sample::api")]] Assignment
{
    template<class T, class = EnableT<(sizeof(T) == 0)>> Assignment& operator=(T&&);
};
template<class T> struct ConstrainedMember
{
    [[clang::annotate("sample::api")]] void unavailable() requires (sizeof(typename T::missing) > 0);
};
[[clang::annotate("sample::api")]] void use(ConstrainedMember<int>);
static_assert(!__is_constructible(Sfinae) && __is_constructible(Sfinae, const Sfinae&) && __is_destructible(Sfinae));
static_assert(!__is_constructible(Constraint) && __is_constructible(Constraint, const Constraint&) && __is_destructible(Constraint));
static_assert(!__is_constructible(Requires) && __is_constructible(Requires, const Requires&) && __is_destructible(Requires));
static_assert(__is_assignable(Assignment&, const Assignment&));
)cpp";
    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe.clear();
    settings.select = {"sample::api"};
    const auto result = Generator(settings).describe();
    ASSERT_TRUE(result.succeeded);
    EXPECT_TRUE(result.diagnostics.empty());
    size_t checked = 0;
    for (const Json& declaration : result.description.at("declarations"))
    {
        const std::string name = declaration.value("name", "");
        if (name == "Sfinae" || name == "Constraint" || name == "Requires" || name == "Assignment")
        {
            SCOPED_TRACE(name);
            EXPECT_EQ(declaration.at("semantic_state"), "known");
            const Json& members = declaration.at("facts").at("special_members");
            for (const auto& [kind, member] : members.items())
            {
                EXPECT_EQ(member.at("resolution"), kind == "default_constructor" && name != "Assignment"
                    ? "missing_or_deleted" : "success") << kind;
            }
            ++checked;
        }
        else if (declaration.value("id", "") == "record:ConstrainedMember<int>")
        {
            const Json& methods = declaration.at("methods");
            const auto method = std::find_if(methods.begin(), methods.end(), [](const Json& candidate)
            {
                return candidate.value("name", "") == "unavailable";
            });
            ASSERT_NE(method, methods.end());
            EXPECT_EQ(method->at("constraints"), "unsatisfied");
            ++checked;
        }
    }
    EXPECT_EQ(checked, 5u);
}

TEST_F(TemplateAdmissionTest, FailedSpecialMemberLookupPreservesIndependentOperations)
{
    const auto header = _directory / "Partial.h";
    std::ofstream(header) << R"cpp(
template<class T> struct Hard { using type = typename T::missing; };
struct [[clang::annotate("sample::api")]] Partial
{
    Partial() = default;
    Partial(Partial&);
    template<class U, class = typename Hard<U>::type> Partial(const U&);
};
void validUses() { Partial first; Partial second; second = first; }
)cpp";
    auto settings = parseConfig();
    settings.headers = {header};
    settings.sourceRoot = _directory;
    settings.describe.clear();
    settings.select = {"sample::api"};
    const auto result = Generator(settings).describe();
    ASSERT_TRUE(result.succeeded);
    const Volary::Core::Bind::Description description(result.description);
    const auto recordView = description.declaration("record:Partial");
    ASSERT_TRUE(recordView);
    const Json* record = &recordView.json();
    EXPECT_EQ(record->at("semantic_state"), "known");
    const Json& members = record->at("facts").at("special_members");
    EXPECT_EQ(members.at("copy_constructor").at("resolution"), "failed");
    for (const std::string kind : {"default_constructor", "copy_assignment", "move_assignment", "destructor"})
    {
        EXPECT_EQ(members.at(kind).at("resolution"), "success") << kind;
    }
    for (const std::string kind : {"constructors", "destructors", "methods"})
    {
        for (const Json& member : record->at(kind))
        {
            EXPECT_EQ(member.at("semantic_state"), "known") << member.at("id");
        }
    }
}

TEST_F(TemplateAdmissionTest, SharedDeductionAndConstraintFailuresAreBatchedAcrossHolders)
{
    const auto header = _directory / "Shared.h";
    for (const bool constraint : {false, true})
    {
        Json expected;
        for (const bool reverse : {false, true})
        {
            SCOPED_TRACE(constraint);
            SCOPED_TRACE(reverse);
            std::ofstream source(header);
            source << (constraint ? "template<class T> struct Hard { static constexpr bool value = sizeof(typename T::missing) > 0; };\n"
                                  : "template<class T> struct Hard { using type = typename T::missing; };\n");
            source << "struct Root {};\nstruct GoodRoot { using missing = int; };\n";
            for (size_t ordinal = 0; ordinal != 10; ++ordinal)
            {
                const size_t index = reverse ? 9 - ordinal : ordinal;
                source << "struct [[clang::annotate(\"sample::api\")]] Holder" << index << " { ";
                source << (constraint ? "template<class U = Root> requires Hard<U>::value "
                                      : "template<class U = Root, class = typename Hard<U>::type> ");
                source << "Holder" << index << "(); };\n";
            }
            source << "struct [[clang::annotate(\"sample::api\")]] Good { ";
            source << (constraint ? "template<class U = GoodRoot> requires Hard<U>::value "
                                  : "template<class U = GoodRoot, class = typename Hard<U>::type> ");
            source << "Good(); int value = 7; };\n";
            source << "namespace Control { template<class T> struct Hard { using type = int; "
                      "static constexpr bool value = true; };\n"
                      "struct [[clang::annotate(\"sample::api\")]] SameSpelling { ";
            source << (constraint ? "template<class U = ::Root> requires Hard<U>::value "
                                  : "template<class U = ::Root, class = typename Hard<U>::type> ");
            source << "SameSpelling(); }; }\n";
            source.close();
            auto settings = parseConfig();
            settings.headers = {header};
            settings.sourceRoot = _directory;
            settings.describe.clear();
            settings.select = {"sample::api"};
            const auto result = Generator(settings).describe();
            ASSERT_TRUE(result.succeeded);
            EXPECT_EQ(std::count_if(result.diagnostics.begin(), result.diagnostics.end(), [](const auto& diagnostic)
            {
                return diagnostic.message.find("2 frontend attempts") != std::string::npos;
            }), 1);
            Json product = result.description.at("declarations");
            const auto normalize = [](auto&& self, Json& value) -> void
            {
                if (value.is_object())
                {
                    value.erase("location");
                }
                if (value.is_structured())
                {
                    for (Json& child : value)
                    {
                        self(self, child);
                    }
                }
            };
            normalize(normalize, product);
            std::sort(product.begin(), product.end(), [](const Json& left, const Json& right)
            {
                return left.at("id").template get<std::string>() < right.at("id").template get<std::string>();
            });
            if (reverse)
            {
                EXPECT_EQ(product, expected);
            }
            else
            {
                expected = product;
            }
            const Volary::Core::Bind::Description description(result.description);
            const auto goodView = description.declaration("record:Good");
            ASSERT_TRUE(goodView);
            const Json* good = &goodView.json();
            EXPECT_EQ(good->at("semantic_state"), "known");
            for (const auto& [kind, member] : good->at("facts").at("special_members").items())
            {
                EXPECT_EQ(member.at("resolution"), "success") << kind;
            }
            const auto sameSpelling = description.declaration("record:Control::SameSpelling");
            ASSERT_TRUE(sameSpelling);
            EXPECT_EQ(sameSpelling.json().at("semantic_state"), "known");
            for (const auto& [kind, member] : sameSpelling.json().at("facts").at("special_members").items())
            {
                EXPECT_EQ(member.at("resolution"), "success") << kind;
            }
        }
    }
}

TEST_F(TemplateAdmissionTest, ConstraintFailureKeysPreserveEveryEnclosingTemplateLevel)
{
    const auto header = _directory / "Nested.h";
    Json expected;
    for (const bool reverse : {false, true})
    {
        SCOPED_TRACE(reverse);
        std::ofstream source(header);
        source << "template<class T> struct Hard { static constexpr bool value = sizeof(typename T::missing) > 0; };\n"
                  "struct Root {};\nstruct GoodRoot { using missing = int; };\n"
                  "template<class T> struct Outer { template<class V> struct Nested { "
                  "template<class U = Root> requires (Hard<T>::value || sizeof(U) == 0) Nested(); }; };\n";
        const std::string goodAlias = "using OuterGood [[clang::annotate(\"sample::api\")]] = Outer<GoodRoot>::Nested<int>;\n";
        const std::string badAlias = "using OuterBad [[clang::annotate(\"sample::api\")]] = Outer<Root>::Nested<int>;\n";
        source << (reverse ? goodAlias + badAlias : badAlias + goodAlias);
        source.close();
        auto settings = parseConfig();
        settings.headers = {header};
        settings.sourceRoot = _directory;
        settings.describe.clear();
        settings.select = {"sample::api"};
        const auto result = Generator(settings).describe();
        ASSERT_TRUE(result.succeeded);
        const Volary::Core::Bind::Description description(result.description);
        for (const std::string name : {"OuterGood", "OuterBad"})
        {
            SCOPED_TRACE(name);
            const auto alias = description.declaration("alias:" + name);
            ASSERT_TRUE(alias);
            const auto record = alias.underlyingType().semantic().declaration();
            ASSERT_TRUE(record);
            EXPECT_EQ(record.kind(), "record");
            EXPECT_EQ(record.json().at("semantic_state"), "known");
            EXPECT_EQ(record.json().at("facts").at("special_members")
                .at("default_constructor").at("resolution"), name == "OuterGood" ? "success" : "failed");
        }
        Json product = result.description.at("declarations");
        const auto normalize = [](auto&& self, Json& value) -> void
        {
            if (value.is_object())
            {
                value.erase("location");
            }
            if (value.is_structured())
            {
                for (Json& child : value)
                {
                    self(self, child);
                }
            }
        };
        normalize(normalize, product);
        std::sort(product.begin(), product.end(), [](const Json& left, const Json& right)
        {
            return left.at("id").template get<std::string>() < right.at("id").template get<std::string>();
        });
        if (reverse)
        {
            EXPECT_EQ(product, expected);
        }
        else
        {
            expected = product;
        }

        // Compile the valid construction in a separate frontend so this positive control
        // cannot warm the optional facts being checked above.
        const auto control = _directory / "NestedNative.h";
        std::ofstream(control) << "#include \"Nested.h\"\n"
                                 "void validUse() { Outer<GoodRoot>::Nested<int> value; }\n";
        settings.headers = {control};
        settings.sourceRoot = _directory;
        settings.select.clear();
        EXPECT_TRUE(Generator(settings).describe().succeeded);
    }
}

TEST_F(TemplateAdmissionTest, FailedCompletionBatchesIndependentRootsAndReportsDiagnosticsOnce)
{
    const auto header = _directory / "Failures.h";
    for (const bool shared : {false, true})
    {
        SCOPED_TRACE(shared);
        std::ofstream source(header);
        source << "#pragma message(\"completion-source-warning\")\n"
                  "#pragma message(\"completion-other-warning\")\n"
                  "[[deprecated(\"completion-repeated-note\")]] void deprecatedSource();\n"
                  "inline void parsedWarnings() { deprecatedSource(); deprecatedSource(); }\n"
                  "template<int N> struct Missing;\n"
                  "template<int N> struct Lazy { Lazy() noexcept(sizeof(typename Missing<N>::type) > 0); };\n";
        for (size_t index = 0; index != 20; ++index)
        {
            source << "struct [[clang::annotate(\"sample::api\")]] Holder" << index
                   << " { Lazy<" << (shared ? 0 : index) << "> member; };\n";
        }
        source.close();
        auto settings = parseConfig();
        settings.headers = {header};
        settings.sourceRoot = _directory;
        settings.describe.clear();
        settings.select = {"sample::api"};
        testing::internal::CaptureStderr();
        const auto result = Generator(settings).describe();
        const std::string compilerOutput = testing::internal::GetCapturedStderr();
        ASSERT_TRUE(result.succeeded);
        for (const std::string warning : {"warning: completion-source-warning", "warning: completion-other-warning"})
        {
            const size_t first = compilerOutput.find(warning);
            ASSERT_NE(first, std::string::npos);
            EXPECT_EQ(compilerOutput.find(warning, first + warning.size()), std::string::npos);
        }
        const std::string note = "note: 'deprecatedSource' has been explicitly marked deprecated here";
        const size_t firstNote = compilerOutput.find(note);
        ASSERT_NE(firstNote, std::string::npos);
        const size_t secondNote = compilerOutput.find(note, firstNote + note.size());
        ASSERT_NE(secondNote, std::string::npos);
        EXPECT_EQ(compilerOutput.find(note, secondNote + note.size()), std::string::npos);
        size_t retries = 0;
        size_t failures = 0;
        for (const auto& diagnostic : result.diagnostics)
        {
            if (diagnostic.message.find("frontend attempts") != std::string::npos)
            {
                EXPECT_NE(diagnostic.message.find("2 frontend attempts"), std::string::npos);
                ++retries;
            }
            else
            {
                EXPECT_NE(diagnostic.message.find("failed during exception_specification"), std::string::npos)
                    << diagnostic.message;
                ++failures;
            }
        }
        EXPECT_EQ(retries, 1u);
        EXPECT_EQ(failures, shared ? 1u : 20u);
        const Volary::Core::Bind::Description description(result.description);
        size_t unavailable = 0;
        description.visitDeclarations([&](const Json& declaration)
        {
            if (declaration.value("kind", "") == "constructor" && declaration.value("name", "") == "Lazy" &&
                !declaration.value("dependent", false) && !declaration.value("implicit", false) &&
                declaration.at("params").empty())
            {
                EXPECT_EQ(declaration.at("semantic_state"), "unavailable");
                ++unavailable;
            }
        });
        EXPECT_EQ(unavailable, shared ? 1u : 20u);
    }
}

TEST_F(TemplateAdmissionTest, ClosureCreationReferencesStayCompactAndDistinct)
{
    const auto header = _directory / "Closures.h";
    Json expected;
    for (const bool shifted : {false, true})
    {
        std::ofstream source(header);
        if (shifted)
        {
            source << "\nstruct Unrelated { int value; };\n";
        }
        source << "[[clang::annotate(\"sample::api\")]] void many(";
        for (size_t index = 0; index != 16; ++index)
        {
            source << (index != 0 ? ", " : "") << "decltype([] { return 1; }) p" << index;
        }
        source << ");\n";
        source.close();
        auto settings = parseConfig();
        settings.headers = {header};
        settings.sourceRoot = _directory;
        settings.describe.clear();
        settings.select = {"sample::api"};
        const auto result = Generator(settings).describe();
        ASSERT_TRUE(result.succeeded);
        Json product = result.description.at("declarations");
        std::set<std::string> closures;
        for (const Json& declaration : product)
        {
            if (declaration.value("kind", "") == "function" && declaration.value("name", "") == "many")
            {
                for (const Json& parameter : declaration.at("params"))
                {
                    const std::string id = parameter.at("type").at("canonical_identity");
                    EXPECT_LT(id.size(), 128u);
                    closures.insert(id);
                }
            }
        }
        EXPECT_EQ(closures.size(), 16u);
        EXPECT_LT(product.dump().size(), 1000000u);
        const auto normalize = [](auto&& self, Json& value) -> void
        {
            if (value.is_object())
            {
                value.erase("location");
            }
            if (value.is_structured())
            {
                for (Json& child : value)
                {
                    self(self, child);
                }
            }
        };
        normalize(normalize, product);
        if (!shifted)
        {
            expected = std::move(product);
        }
        else
        {
            EXPECT_EQ(product, expected);
        }
    }
}
