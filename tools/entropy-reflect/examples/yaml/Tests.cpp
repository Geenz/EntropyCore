/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

/** @file Tests.cpp
 *  @brief Exercises a downstream module against real compiler facts and saved descriptions
 */

#include <EntropyReflect/Annotations.h>
#include <EntropyReflect/Generator.h>
#include <yaml-cpp/yaml.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>

#include "ComponentYaml.h"

using Volary::Core::Reflect::Generator;

/** @brief Runs the example's positive and rejection cases using the installed library. */
class ExampleTests
{
public:
    /** @brief Stores the installed compiler resources and isolated test directory. */
    ExampleTests(const std::filesystem::path& resources, const std::filesystem::path& directory)
    {
        std::filesystem::create_directories(directory);
        _config.resourceDir = resources;
        _config.moduleDir = ENTROPY_REFLECT_MODULE_DIR;
        _config.outputDir = directory;
        _config.sourceRoot = directory;
        _config.name = "component";
        _config.describe = {"MovementComponent"};
        _config.headers = {directory / "Component.h"};
        _config.arguments = {"-std=c++20"};
        _config.targets = {"ComponentYaml"};
        _config.modules.push_back([] { return std::make_unique<Example::ComponentYaml>("MovementComponent"); });
    }

    /** @brief Checks scalar defaults, extension parity and failure without partial output. */
    void run()
    {
        const Volary::Core::Bind::Json plain = describe("bool enabled = false; int count = 0; float speed = 5.0f;");
        const auto generated = generate(plain);
        require(generated.succeeded, "unannotated mixed-visibility component must generate");
        const auto yaml = YAML::Load(yamlText(generated));
        require(!yaml["values"]["enabled"].as<bool>(), "false must remain false");
        require(yaml["values"]["count"].as<int>() == 0, "zero must remain zero");
        require(yaml["values"]["speed"].as<float>() == 5.0f, "float default must be retained");
        require(!yaml["values"]["_elapsed"], "private state must not be emitted");
        require(Volary::Core::Bind::Json::parse(plain.dump()) == plain, "description roundtrip must retain facts");

        const Volary::Core::Bind::Json constants = describe(
            "static constexpr bool Enabled = false; static constexpr int Count = 0; "
            "static constexpr float Speed = 5.0f; static constexpr float Indirect = Speed; "
            "bool enabled = Enabled; int count = Count; float speed = Indirect;");
        const auto evaluated = generate(constants);
        require(evaluated.succeeded && yamlText(evaluated) == yamlText(generated),
                "evaluated constant chains must retain the equivalent literal preset");

        const auto source = describe(
            "[[clang::annotate(\"entropy::field\", Example::YamlName, \"movementSpeed\")]] float speed = 5.0f;");
        const auto renamed = generate(source);
        require(renamed.succeeded, "source rename must generate");
        Volary::Core::Bind::Json programmatic = describe("float speed = 5.0f;", false);
        std::string speed;
        Volary::Core::Bind::Description(programmatic)
            .visitDeclarations(
                [&](const Volary::Core::Bind::Json& declaration)
                {
                    if (declaration.value("kind", std::string()) == "field" &&
                        declaration.value("name", std::string()) == "speed")
                    {
                        speed = declaration.at("id").get<std::string>();
                    }
                });
        Volary::Core::Bind::Report report;
        require(Volary::Core::Bind::Annotations::add(programmatic, speed, "Example.YamlName",
                                       Volary::Core::Bind::Json::array({Volary::Core::Bind::Json{{"kind", "string"}, {"value", "movementSpeed"}}}),
                                       "ExampleTests", report, "ComponentYaml"),
                "programmatic rename must be accepted");
        const auto saved = _config.outputDir / "saved.description.json";
        {
            std::ofstream stream(saved);
            stream << programmatic.dump(2);
        }
        Generator::Config loadConfig;
        loadConfig.descriptionFile = saved;
        const auto loaded = Generator(loadConfig).describe();
        require(loaded.succeeded, "extended saved description must load");
        const auto added = generate(loaded.description);
        require(added.succeeded && yamlText(renamed) == yamlText(added),
                "source/programmatic/save-load output must agree");

        Volary::Core::Bind::Json misspelled = loaded.description;
        misspelled["extensions"]["annotations"][0]["name"] = "Example.YamlNmae";
        const auto rejectedMeaning = generate(misspelled);
        require(!rejectedMeaning.succeeded && rejectedMeaning.files.empty(),
                "a requested owner must reject its unknown programmatic meaning");
        Generator::Config reflectionOnly = _config;
        reflectionOnly.targets = {"Reflect"};
        require(Generator(reflectionOnly).generate(misspelled).succeeded,
                "an inactive semantic owner must not reject neutral Reflection");

        Volary::Core::Bind::Json ambiguousDescription = source;
        bool duplicatedTag = false;
        for (Volary::Core::Bind::Json& declaration : ambiguousDescription.at("declarations")) {
            if (declaration.value("qualified", std::string()) != "Example::Tags") {
                continue;
            }

            Volary::Core::Bind::Json duplicateTag;
            for (const Volary::Core::Bind::Json& enumerator : declaration.at("enumerators")) {
                if (enumerator.value("name", std::string()) == "YamlName") {
                    duplicateTag = enumerator;
                    break;
                }
            }

            require(!duplicateTag.is_null(), "source tag must retain its declaration identity");
            duplicateTag["id"] = "duplicate:YamlName";
            duplicateTag.erase("annotations");
            declaration["enumerators"].push_back(duplicateTag);
            duplicatedTag = true;
            break;
        }

        require(duplicatedTag, "source enum must retain its declaration identity");
        const Volary::Core::Bind::Description ambiguousInput(ambiguousDescription);
        Volary::Core::Bind::Report ambiguousReport;
        Volary::Core::Bind::Annotations ambiguousAnnotations(ambiguousInput, ambiguousReport);
        Example::ComponentYaml("MovementComponent").registerAnnotations(ambiguousAnnotations);
        require(ambiguousReport.failed() &&
                ambiguousReport.diagnostics().front().message.find("ambiguous tag") != std::string::npos,
                "ambiguous optional source tags must fail registration");

        reject("[[clang::annotate(\"entropy::field\", Example::YamlName, 1)]] float speed = 5.0f;",
               "invalid rename argument");
        reject(
            "[[clang::annotate(\"entropy::field\", Example::YamlName, \"enabled\")]] float speed = 5.0f; bool enabled "
            "= true;",
            "duplicate output key");
        reject("int* pointer = nullptr;", "unsupported field type");
        reject("float speed;", "unavailable constant");
        reject("float speed = initialSpeed();", "nonconstant initializer");

        Volary::Core::Bind::Json conflicting = source;
        std::string sourceSpeed;
        Volary::Core::Bind::Description(conflicting)
            .visitDeclarations(
                [&](const Volary::Core::Bind::Json& declaration)
                {
                    if (declaration.value("name", std::string()) == "speed")
                    {
                        sourceSpeed = declaration.at("id").get<std::string>();
                    }
                });
        Volary::Core::Bind::Report conflicts;
        require(Volary::Core::Bind::Annotations::add(conflicting, sourceSpeed, "Example.YamlName",
                                       Volary::Core::Bind::Json::array({Volary::Core::Bind::Json{{"kind", "string"}, {"value", "other"}}}),
                                       "ExampleTests", conflicts),
                "conflict is validated by the registered module");
        require(!generate(conflicting).succeeded, "conflicting annotation values must fail");

        Volary::Core::Bind::Json wrongTarget = plain;
        const auto& declarations = wrongTarget.at("declarations");
        for (const auto& declaration : declarations)
        {
            if (declaration.value("qualified", std::string()) == "MovementComponent")
            {
                Volary::Core::Bind::Report invalid;
                const std::string id = declaration.at("id").get<std::string>();
                require(Volary::Core::Bind::Annotations::add(wrongTarget, id, "Example.YamlName",
                                               Volary::Core::Bind::Json::array({Volary::Core::Bind::Json{{"kind", "string"}, {"value", "wrong"}}}),
                                               "ExampleTests", invalid),
                        "target policy is validated by the registered module");
                break;
            }
        }
        require(!generate(wrongTarget).succeeded, "field annotation on a record must fail");
    }

private:
    /** @brief Parses a real mixed-visibility class; extra source annotations remain optional. */
    Volary::Core::Bind::Json describe(const std::string& members, bool declareTag = true) const
    {
        {
            std::ofstream stream(_config.headers.front());
            if (declareTag)
            {
                stream << R"cpp(namespace Example { enum Tags {
                    YamlName [[clang::annotate("entropy::annotation", R"({"name":"Example.YamlName","owner":"ComponentYaml","marker":"entropy::field","targets":["field"],"arguments":["string"]})")]]
                }; })cpp" << '\n';
            }
            stream << "float initialSpeed();\nclass MovementComponent { public: "
                   << members << " private: float _elapsed = 0.0f; };\n";
        }
        const auto result = Generator(_config).describe();
        require(result.succeeded, "fixture must describe successfully");
        return result.description;
    }

    /** @brief Runs only the downstream module after parsing has completed. */
    Volary::Core::Bind::Binder::Result generate(const Volary::Core::Bind::Json& description) const
    {
        const auto result = Generator(_config).generate(description);
        for (const auto& diagnostic : result.diagnostics)
        {
            std::cerr << diagnostic.message << '\n';
        }
        return result;
    }

    /** @brief Checks that a rejected case never returns partially publishable files. */
    void reject(const std::string& members, const std::string& reason) const
    {
        const auto result = generate(describe(members));
        require(!result.succeeded && result.files.empty(), reason);
    }

    /** @brief Finds the module's output among the shared generator reports. */
    static std::string yamlText(const Volary::Core::Bind::Binder::Result& result)
    {
        for (const auto& output : result.files)
        {
            if (output.relativePath == "component.yaml")
            {
                return output.contents;
            }
        }
        throw std::runtime_error("component.yaml missing");
    }

    /** @brief Fails with a concrete assertion rather than relying on release-disabled assert. */
    static void require(bool condition, const std::string& message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    Generator::Config _config;
};

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    try
    {
        if (argc != 3)
        {
            throw std::runtime_error("expected installed resource directory and test output directory");
        }
        ExampleTests(argv[1], argv[2]).run();
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
