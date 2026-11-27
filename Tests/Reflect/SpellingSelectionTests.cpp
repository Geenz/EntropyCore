/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 */

/** @file SpellingSelectionTests.cpp
 *  @brief Covers description facts, type-use spelling and ordered selection contracts.
 */

#include "Generator.h"
#include <gtest/gtest.h>
#include <gtest/gtest-spi.h>

#include <algorithm>
#include <chrono>
#include <optional>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "../../tools/entropy-reflect/bind/CppTypeSpeller.h"
#include "../../tools/entropy-reflect/bind/Binder.h"
#include "../../tools/entropy-reflect/bind/Description.h"
#include "../../tools/entropy-reflect/bind/TypeQueries.h"
#include "../../tools/entropy-reflect/modules/Reflect/ReflectView.h"

namespace
{

using Volary::Core::Bind::Json;

Json typeFacts(const std::string& kind, const std::string& spelling) {
    return Json{{"kind", kind}, {"spelling", spelling}, {"canonical", spelling}, {"unqualified_canonical", spelling},
                {"unqualified_identity", spelling}, {"effective_const", false}, {"effective_volatile", false}, {"effective_restrict", false},
                {"const", false}, {"volatile", false}, {"restrict", false}};
}

Json stringFacts(const std::string& text) {
    Json units = Json::array();

    for (const unsigned char unit : text) {
        units.push_back(unit);
    }

    return Json{{"kind", "string"}, {"value", text}, {"encoding", "ordinary"}, {"code_unit_width", 8},
                {"code_units", units}};
}

Json builtin(const std::string& name) {
    Json type = typeFacts("builtin", name);
    type["name"] = name;
    return type;
}

Json recordType(const std::string& id, const std::string& qualified, const Json& arguments = Json()) {
    Json type = typeFacts("record", qualified);
    type["id"] = id;
    type["qualified"] = qualified;
    type["args"] = arguments;
    return type;
}

Json location(const std::string& file, unsigned line) {
    return Json{{"file", file}, {"line", line}, {"column", 1}};
}

Json scopeEntry(const std::string& kind, const std::string& id, const std::string& name) {
    Json reference;

    if (!id.empty()) {
        reference = id;
    }

    return Json{{"kind", kind}, {"name", name}, {"inline", false}, {"id", reference}, {"qualified", nullptr}};
}

Json marker() {
    return Json::array({Json{{"name", "Bind"}, {"args", Json::array()}, {"location", nullptr}}});
}

/** @brief A purpose annotation with the same evaluated argument representation as compiler descriptions. */
Json purposeMarker(const std::string& word)
{
    return Json::array({Json{{"name", "Bind"}, {"args", Json::array({
        Json{{"text", ""}, {"value", Json{{"kind", "decl"}, {"id", "EntropyEngine::Core::" + word},
                            {"qualified", "EntropyEngine::Core::" + word}, {"specialization", false}}}}})},
        {"location", nullptr}}});
}

Json record(const std::string& id, const std::string& name, const Json& source) {
    return Json{{"kind", "record"}, {"id", id}, {"name", name}, {"qualified", id}, {"scopes", Json::array()},
                {"described", "full"}, {"selected_by", Json::array()}, {"access", "public"}, {"tag", "struct"},
                {"name_hidden", false}, {"complete", true}, {"template", nullptr}, {"args", nullptr},
                {"bases", Json::array()}, {"base_conversions", Json::array()}, {"facts", nullptr},
                {"layout", nullptr}, {"fields", Json::array()}, {"constructors", Json::array()},
                {"destructors", Json::array()}, {"methods", Json::array()}, {"destructor", nullptr},
                {"nested", Json::array()}, {"referenced_members", Json::array()}, {"annotations", marker()},
                {"attributes", Json::array()}, {"doc", nullptr}, {"location", source}};
}

Json parameterOf(const std::string& name, const Json& type) {
    return Json{{"name", name}, {"type", type}, {"original_type", type}, {"signature_type", type},
                {"default", nullptr}, {"annotations", Json::array()}, {"attributes", Json::array()},
                {"adl_friend_owner", nullptr}};
}

Json callable(const std::string& kind, const std::string& id, const std::string& name, const std::string& qualified) {
    return Json{{"kind", kind}, {"id", id}, {"name", name}, {"qualified", qualified},
                {"signature_key", name + "()"}, {"dependent", false}, {"adl_only", false},
                {"adl_calls", Json::array()}, {"friend_owner", nullptr}, {"scopes", Json::array()},
                {"described", "full"}, {"selected_by", Json::array()}, {"access", "public"}, {"operator", nullptr},
                {"return", builtin("void")}, {"params", Json::array()}, {"static", false}, {"const", false},
                {"volatile", false}, {"ref_qualifier", "none"}, {"virtual", false}, {"pure", false},
                {"override", false}, {"final", false}, {"overrides", Json::array()},
                {"explicit_specifier", {{"state", "known"}, {"value", false}, {"specified", false},
                                        {"expression", nullptr}}},
                {"constexpr", false}, {"consteval", false}, {"inline", false}, {"deleted", false},
                {"defaulted", false}, {"implicit", false}, {"variadic", false},
                {"noexcept", {{"kind", "none"}, {"nothrow", false}, {"expression", nullptr}}},
                {"calling_convention", "cdecl"}, {"constraints", "none"}, {"constraint_expressions", Json::array()},
                {"inherited_from", nullptr}, {"template", nullptr}, {"annotations", Json::array()},
                {"attributes", Json::array()}, {"doc", nullptr}, {"location", nullptr}};
}

Json fieldOf(const std::string& id, const std::string& name, const Json& type) {
    return Json{{"kind", "field"}, {"id", id}, {"name", name}, {"type", type}, {"access", "public"},
                {"static", false}, {"mutable", false}, {"constexpr", false}, {"bit_width", nullptr},
                {"offset_bits", nullptr}, {"default", nullptr}, {"selected_by", Json::array()},
                {"annotations", Json::array()}, {"attributes", Json::array()}, {"doc", nullptr},
                {"location", nullptr}};
}

Json classTemplateOf(const std::string& id, const std::string& name, const Json& specializations = Json::array()) {
    return Json{{"kind", "class_template"}, {"id", id}, {"name", name}, {"qualified", name},
                {"scopes", Json::array()}, {"described", "full"}, {"selected_by", Json::array()},
                {"tag", "struct"}, {"params", nullptr}, {"specializations", specializations}, {"bases", Json::array()},
                {"fields", Json::array()}, {"constructors", Json::array()}, {"destructors", Json::array()},
                {"methods", Json::array()}, {"destructor", nullptr}, {"nested", Json::array()},
                {"annotations", Json::array()}, {"attributes", Json::array()}, {"doc", nullptr},
                {"location", nullptr}};
}

Json aliasOf(const std::string& id, const std::string& name, const Json& target) {
    return Json{{"kind", "alias"}, {"id", id}, {"name", name}, {"qualified", name}, {"scopes", Json::array()},
                {"described", "full"}, {"selected_by", Json::array()}, {"access", nullptr}, {"using", true},
                {"target", target}, {"template_params", nullptr}, {"annotations", Json::array()},
                {"attributes", Json::array()}, {"doc", nullptr}, {"location", nullptr}};
}

Json referenceTo(const Json& referee) {
    Json type = typeFacts("lvalue_reference", referee.at("spelling").get<std::string>() + "&");
    type["referee"] = referee;
    return type;
}

Json variableOf(const std::string& id, const std::string& qualified) {
    return Json{{"kind", "variable"}, {"id", id}, {"name", id}, {"qualified", qualified},
                {"scopes", Json::array()}, {"described", "full"}, {"selected_by", Json::array()},
                {"type", builtin("int")}, {"storage", "static"}, {"constexpr", false}, {"inline", false},
                {"thread_local", false}, {"value", nullptr}, {"annotations", Json::array()},
                {"attributes", Json::array()}, {"doc", nullptr}, {"location", nullptr}};
}

Json unsignedArgument() {
    return Json{{"kind", "value"},
                {"defaulted", false},
                {"deduced", true},
                {"value_state", "known"},
                {"type", builtin("unsigned long")},
                {"value", Json{{"text", "7"}, {"value", Json{{"kind", "uint"}, {"value", "7"}}}}}};
}

Json selectionDescription(Json declarations) {
    std::set<std::string> tags;
    const auto collect = [&](const auto& self, const Json& node) -> void
    {
        if (node.is_object() && node.value("kind", Json()) == "decl" && node.contains("id"))
        {
            tags.insert(node.at("id").get<std::string>());
        }
        if (node.is_structured())
        {
            for (const Json& child : node)
            {
                self(self, child);
            }
        }
    };
    collect(collect, declarations);
    Json purposes = Json::array();
    for (const std::string& tag : tags)
    {
        const bool present = std::any_of(declarations.begin(), declarations.end(), [&tag](const Json& entry)
        {
            return entry.value("id", std::string()) == tag;
        });
        if (!present)
        {
            if (tag.starts_with("EntropyEngine::Core::"))
            {
                purposes.push_back(Json{{"id", tag}, {"name", tag.substr(std::string("EntropyEngine::Core::").size())},
                    {"value", Json{{"text", "0"}, {"value", Json{{"kind", "int"}, {"value", "0"}}}}},
                    {"selected_by", Json::array()}, {"annotations", Json::array()}, {"attributes", Json::array()},
                    {"doc", nullptr}, {"location", nullptr}});
            }
            else
            {
                declarations.push_back(variableOf(tag, tag));
            }
        }
    }
    if (!purposes.empty())
    {
        declarations.push_back(Json{{"kind", "enum"}, {"id", "enum:EntropyEngine::Core::ReflectPurpose"},
            {"name", "ReflectPurpose"}, {"qualified", "EntropyEngine::Core::ReflectPurpose"}, {"scoped", false},
            {"scopes", Json::array({scopeEntry("namespace", "", "EntropyEngine"),
                                    scopeEntry("namespace", "", "Core")})},
            {"described", "full"}, {"selected_by", Json::array()}, {"access", nullptr}, {"name_hidden", false},
            {"fixed_underlying", false}, {"complete", true}, {"underlying", builtin("int")},
            {"annotations", Json::array()}, {"attributes", Json::array()}, {"doc", nullptr}, {"location", nullptr},
            {"enumerators", std::move(purposes)}});
    }
    return Json{{"format_version", Volary::Core::Bind::Description::FORMAT_VERSION}, {"producer", {{"tool", "entropy-reflect"}, {"clang", "test"}}},
                {"target", {{"triple", "test"}, {"data_layout", ""}, {"builtins", {
                    {"void", {{"size", nullptr}, {"align", nullptr}, {"signed", nullptr}}},
                    {"char", {{"size", 1}, {"align", 1}, {"signed", true}}},
                    {"int", {{"size", 4}, {"align", 4}, {"signed", true}}},
                    {"float", {{"size", 4}, {"align", 4}, {"signed", true}}},
                    {"long", {{"size", 4}, {"align", 4}, {"signed", true}}},
                    {"unsigned long", {{"size", 4}, {"align", 4}, {"signed", false}}}}}}},
                {"diagnostics", Json::array()},
                {"inputs", Json{{"select", Json::array({"Bind"})}, {"describe", Json::array()},
                                {"headers", Json::array({"api.h"})}}},
                {"declarations", std::move(declarations)}};
}

/** @brief Captures the completed public reflection product through its declared parent. */
Json completeReflection(const Json& source, Volary::Core::Bind::Binder::Result* observed = nullptr)
{
    class Capture : public Volary::Core::Bind::IGeneratorModule
    {
    public:
        explicit Capture(Json& facts) : _facts(facts) {}
        std::string_view name() const noexcept override { return "Capture"; }
        std::string_view parentName() const noexcept override { return "Reflect"; }
        Json buildView(Volary::Core::Bind::ModuleRun& run) override
        {
            _facts = *run.completedJson("Reflect");
            return Json::object();
        }
    private:
        Json& _facts;
    };
    Json facts;
    Volary::Core::Bind::Binder::Config config;
    config.name = "sample";
    config.targets = {"Capture"};
    config.modules = {[&facts] { return std::make_unique<Capture>(facts); }};
    const auto result = Volary::Core::Bind::Binder(config).run(source);
    if (observed != nullptr) {
        *observed = result;
        return facts;
    }

    for (const auto& diagnostic : result.diagnostics)
    {
        EXPECT_NE(diagnostic.severity, "error") << diagnostic.message;
    }
    EXPECT_TRUE(result.succeeded);
    return facts;
}

void checkTypeTraversalSchema(const Json& schema) {
    const Json& definition = schema.at("$defs").at("typeNode");
    const auto containsTypeNode = [&schema](const auto& self, const Json& value, std::set<std::string>& visited) -> bool {
        if (value.is_object()) {
            const std::string reference = value.value("$ref", std::string());
            if (reference == "#/$defs/typeNode" || reference == "#/$defs/nullableTypeNode") {
                return true;
            }

            if (reference.starts_with("#/") && visited.insert(reference).second) {
                if (self(self, schema.at(Json::json_pointer(reference.substr(1))), visited)) {
                    return true;
                }
            }
        }

        if (value.is_structured()) {
            for (const Json& child : value) {
                if (self(self, child, visited)) {
                    return true;
                }
            }
        }

        return false;
    };
    const std::set<std::string> structural = {
        "address_space", "alias", "array", "atomic", "attributed", "block_pointer", "complex", "decltype",
        "deduced", "dependent_name", "function", "lvalue_reference", "matrix", "member_pointer", "pack_expansion",
        "pack_index", "pointer", "rvalue_reference", "sugar", "transform", "typeof", "using", "vector"
    };
    const std::set<std::string> leaves = {
        "bit_int", "builtin", "dependent_specialization", "enum", "objc_object_pointer", "other", "record",
        "substituted_pack", "template_parameter"
    };
    const std::set<std::string> nonTypeProperties = {
        "access", "address_expression", "annotations", "argument_state", "attribute", "bits_expression",
        "bits", "calling_convention", "canonical_identity", "canonical", "clang_class", "column_expression",
        "columns", "const", "count_expression", "count", "dependent", "depth", "effective_const",
        "effective_restrict", "effective_volatile", "expression", "extent_expression", "extent", "id",
        "index_expression", "index", "keyword", "kind", "method_const", "method_volatile", "name", "noexcept",
        "operand", "operation", "pack", "qualified", "qualifier", "ref_qualifier", "restrict", "row_expression",
        "rows", "scopes", "signed", "spelling", "unqualified_canonical", "unqualified_identity", "unqualified",
        "using", "variadic", "vector_kind", "volatile"
    };
    const std::set<std::string> nonStructuralTypeProperties = {"args", "constraint", "head"};
    std::set<std::string> expectedKinds = structural;
    expectedKinds.insert(leaves.begin(), leaves.end());
    EXPECT_EQ(definition.at("properties").at("kind").at("enum").get<std::set<std::string>>(), expectedKinds);
    const std::map<std::string, std::string> sugar = {
        {"alias", "target"},
        {"using", "target"},
        {"sugar", "target"},
        {"decltype", "underlying"},
        {"deduced", "deduced"},
        {"attributed", "equivalent"},
        {"typeof", "underlying"},
        {"transform", "underlying"}
    };

    for (const std::string& kind : expectedKinds) {
        SCOPED_TRACE(kind);
        std::vector<const Json*> branches;
        for (const Json& branch : definition.at("allOf")) {
            const Json& discriminator = branch.at("if").at("properties").at("kind");
            bool matches = discriminator.value("const", std::string()) == kind;
            if (discriminator.contains("enum")) {
                const auto kinds = discriminator.at("enum").get<std::set<std::string>>();
                matches = kinds.contains(kind);
            }

            if (matches) {
                branches.push_back(&branch.at("then"));
            }
        }

        ASSERT_EQ(branches.size(), 1u);
        std::map<std::string, bool> schemaChildren;
        for (const Json& admitted : branches.front()->at("propertyNames").at("enum")) {
            const std::string key = admitted.get<std::string>();
            const Json& property = definition.at("properties").at(key);
            const std::string reference = property.value("$ref", std::string());
            bool sequence = false;
            bool typed = reference == "#/$defs/typeNode" || reference == "#/$defs/nullableTypeNode";
            if (property.contains("items")) {
                sequence = property.at("items").value("$ref", std::string()) == "#/$defs/typeNode";
                typed = typed || sequence;
            }

            if (key == "written_referee") {
                continue;
            }

            std::set<std::string> visited;
            const bool nonStructuralType = nonStructuralTypeProperties.contains(key);
            EXPECT_EQ(typed || nonStructuralType, containsTypeNode(containsTypeNode, property, visited))
                << "unrecognized type-bearing schema for " << key;
            if (typed) {
                schemaChildren.emplace(key, sequence);
            }
            else {
                EXPECT_TRUE(nonTypeProperties.contains(key) || nonStructuralType) << key;
            }
        }

        std::map<std::string, bool> traversalChildren;
        for (const Volary::Core::Bind::Description::TypeChild& child : Volary::Core::Bind::Description::typeChildren(kind)) {
            traversalChildren.emplace(std::string(child.key), child.sequence);
            Json node{{"kind", kind}, {std::string(child.key), builtin("int")}};
            const auto semantic = sugar.find(kind);
            const Json* expected = nullptr;
            if (semantic != sugar.end() && semantic->second == child.key) {
                expected = &node.at(child.key);
            }

            EXPECT_EQ(Volary::Core::Bind::Description::sugarStep(node), expected) << child.key;
        }

        EXPECT_EQ(traversalChildren, schemaChildren);
        EXPECT_EQ(traversalChildren.empty(), leaves.contains(kind));
        EXPECT_EQ(Volary::Core::Bind::TypeQueries::isHiddenKind(kind), sugar.contains(kind) && kind != "alias" && kind != "using");
    }
}

/** @brief A lifetime marker that makes the return a nurse of patient. */
Json keepAliveMarker(const std::string& patient) {
    Json annotations = purposeMarker("lifetime");
    annotations[0]["args"].push_back(Json{{"value", stringFacts("return")}});
    annotations[0]["args"].push_back(Json{{"value", stringFacts(patient)}});
    return annotations;
}

/** @brief A standard library specialization with the qualified name and arguments the C rows match. */
Json standardRecord(const std::string& id, const std::string& qualified, Json arguments) {
    return recordType(id, qualified, arguments);
}

/** @brief A type template argument. */
Json typeArgument(const Json& type) {
    return Json{{"kind", "type"}, {"defaulted", false}, {"type", type}};
}

/** @brief C selection of vector fields and span returns; echo's parameter borrow stops it before any view is built. */

}  // namespace

TEST(ReflectDescription, TypeTraversalMatchesEverySchemaKindAndAdmittedChild) {
    std::ifstream input{std::filesystem::path(REFLECT_DESCRIPTION_SCHEMA)};
    ASSERT_TRUE(input.good());
    Json schema = Json::parse(input);
    checkTypeTraversalSchema(schema);

    SCOPED_TRACE("scalar_local_ref_cycle");
    schema.at("$defs")["scalarAlias"] = Json{{"$ref", "#/$defs/scalarCycle"}};
    schema.at("$defs")["scalarCycle"] = Json{{"anyOf", Json::array({
        Json{{"$ref", "#/$defs/scalarCycle"}},
        Json{{"$ref", "#/$defs/nullableInteger"}}
    })}};
    schema.at("$defs").at("typeNode").at("properties").at("count") = Json{{"$ref", "#/$defs/scalarAlias"}};
    checkTypeTraversalSchema(schema);
}

TEST(ReflectDescription, TypeTraversalRejectsUnclassifiedSchemaChanges) {
    std::ifstream input{std::filesystem::path(REFLECT_DESCRIPTION_SCHEMA)};
    ASSERT_TRUE(input.good());
    const Json original = Json::parse(input);
    for (const std::string mutation : {
        "kind",
        "pointer",
        "builtin",
        "anyOf",
        "known_non_type_anyOf",
        "known_non_type_local_ref",
        "known_non_type_indirect_ref",
        "known_non_type_cyclic_ref",
        "args_scalar",
        "constraint_scalar",
        "head_scalar"
    }) {
        SCOPED_TRACE(mutation);
        Json schema = original;
        if (mutation == "kind") {
            schema.at("$defs").at("typeNode").at("properties").at("kind").at("enum").push_back("unclassified");
        } else {
            Json property{{"$ref", "#/$defs/typeNode"}};
            if (mutation == "anyOf" || mutation == "known_non_type_anyOf") {
                property = Json{{"anyOf", Json::array({property, Json{{"type", "null"}}})}};
            }

            if (mutation == "known_non_type_local_ref") {
                property = Json{{"$ref", "#/$defs/templateArguments"}};
            }

            if (mutation == "known_non_type_indirect_ref") {
                schema.at("$defs")["unclassifiedTypeCarrier"] = Json{{"$ref", "#/$defs/templateArguments"}};
                property = Json{{"$ref", "#/$defs/unclassifiedTypeCarrier"}};
            }

            if (mutation == "known_non_type_cyclic_ref") {
                schema.at("$defs")["unclassifiedTypeCarrier"] = Json{{"anyOf", Json::array({
                    Json{{"$ref", "#/$defs/unclassifiedTypeCarrier"}},
                    Json{{"$ref", "#/$defs/templateArguments"}}
                })}};
                property = Json{{"$ref", "#/$defs/unclassifiedTypeCarrier"}};
            }

            std::string key = "unclassified_child";
            if (mutation.starts_with("known_non_type_")) {
                key = "count";
            }

            if (mutation == "args_scalar" || mutation == "constraint_scalar" || mutation == "head_scalar") {
                key = mutation.substr(0, mutation.size() - std::string("_scalar").size());
                property = Json{{"type", "integer"}};
            }

            Json& definition = schema.at("$defs").at("typeNode");
            definition.at("properties")[key] = property;
            std::string target = "pointer";
            if (mutation == "builtin") {
                target = "builtin";
            }

            bool changed = false;
            for (Json& branch : definition.at("allOf")) {
                const Json& discriminator = branch.at("if").at("properties").at("kind");
                bool matches = discriminator.value("const", std::string()) == target;
                if (discriminator.contains("enum")) {
                    matches = discriminator.at("enum").get<std::set<std::string>>().contains(target);
                }

                if (matches) {
                    branch.at("then").at("propertyNames").at("enum").push_back(key);
                    changed = true;
                }
            }

            ASSERT_TRUE(changed);
        }

        testing::TestPartResultArray failures;
        {
            testing::ScopedFakeTestPartResultReporter reporter(
                testing::ScopedFakeTestPartResultReporter::INTERCEPT_ONLY_CURRENT_THREAD, &failures);
            checkTypeTraversalSchema(schema);
        }

        EXPECT_GT(failures.size(), 0);
    }
}

TEST(ReflectDescription, OrderUsesExplicitHeadersAndStrictLocationMetadata) {
    const Json located = Json::parse(R"({"id":"record","location":{"file":false,"line":2.5,"column":12}})");
    const Volary::Core::Bind::Description::DeclarationOrderKey order = Volary::Core::Bind::Description::orderKeyOf(located, {});
    EXPECT_EQ(std::get<0>(order), 1u);
    EXPECT_TRUE(std::get<2>(order).empty());
    EXPECT_EQ(std::get<3>(order), 0);
    EXPECT_EQ(std::get<4>(order), 12);
    EXPECT_EQ(std::get<5>(order), "record");

    const Json first{{"id", "first"}, {"location", {{"file", "first.h"}, {"line", 50}}}};
    const Json second{{"id", "second"}, {"location", {{"file", "second.h"}, {"line", 1}}}};
    const Json unlisted{{"id", "unlisted"}, {"location", {{"file", "other.h"}, {"line", 1}}}};
    const Json absent{{"id", "absent"}, {"location", nullptr}};
    const std::vector<std::string> headers{"first.h", "second.h"};
    EXPECT_LT(Volary::Core::Bind::Description::orderKeyOf(first, headers), Volary::Core::Bind::Description::orderKeyOf(second, headers));
    EXPECT_LT(Volary::Core::Bind::Description::orderKeyOf(second, headers), Volary::Core::Bind::Description::orderKeyOf(unlisted, headers));
    EXPECT_LT(Volary::Core::Bind::Description::orderKeyOf(unlisted, headers), Volary::Core::Bind::Description::orderKeyOf(absent, headers));
}

TEST(ReflectDescription, SemanticQueriesKeepNullableTargetsAndTypedFallbacks) {
    Json alias = Json::parse(R"({"kind":"alias","effective_const":false,
        "target":{"kind":"builtin","name":"int","const":true}})");
    EXPECT_FALSE(Volary::Core::Bind::Description::isConstAlongSugar(alias));
    alias["effective_const"] = nullptr;
    EXPECT_TRUE(Volary::Core::Bind::Description::isConstAlongSugar(alias));
    alias["effective_const"] = 1;
    EXPECT_TRUE(Volary::Core::Bind::Description::isConstAlongSugar(alias));
    EXPECT_EQ(&Volary::Core::Bind::Description::innermostSugar(alias), &alias.at("target"));
    alias["target"] = nullptr;
    EXPECT_EQ(&Volary::Core::Bind::Description::innermostSugar(alias), &alias);
    EXPECT_EQ(Volary::Core::Bind::Description::sugarStep(Json::array()), nullptr);

    const std::pair<const char*, const char*> sugarKinds[] = {
        {"decltype", "underlying"}, {"deduced", "deduced"}, {"attributed", "equivalent"}};
    for (const auto& [kind, key] : sugarKinds) {
        SCOPED_TRACE(kind);
        Json node{{"kind", kind}};
        EXPECT_EQ(Volary::Core::Bind::Description::sugarStep(node), nullptr);
        node[key] = nullptr;
        EXPECT_EQ(Volary::Core::Bind::Description::sugarStep(node), nullptr);
        node[key] = 7;
        EXPECT_EQ(Volary::Core::Bind::Description::sugarStep(node), &node.at(key));
        node[key] = {{"kind", "builtin"}, {"name", "int"}};
        EXPECT_EQ(Volary::Core::Bind::Description::sugarStep(node), &node.at(key));
        EXPECT_EQ(Volary::Core::Bind::CppTypeSpeller().spell(node), std::optional<std::string>{"int"});
    }

    const Json pointer{{"kind", "pointer"}, {"pointee", 7}};
    EXPECT_FALSE(Volary::Core::Bind::CppTypeSpeller().spell(pointer).has_value());
    const Json scoped = Json::parse(R"({"scopes":[null,3,
        {"kind":"namespace","name":"outer"},{"kind":"namespace","name":7},
        {"kind":"namespace","name":"hidden","inline":true},
        {"kind":"namespace","name":"inner","inline":1}]})");
    EXPECT_EQ(Volary::Core::Bind::Description::namespacePath(scoped), "outer::inner");
}

TEST(ReflectDescription, RejectsAmbiguousDeclarationIdentities)
{
    const Json entry = record("Repeated", "Repeated", location("api.h", 1));
    const Json description = selectionDescription(Json::array({entry, entry, entry}));
    const Volary::Core::Bind::Description index(description);
    Volary::Core::Bind::Report report;
    EXPECT_EQ(index.find("Repeated"), nullptr);
    EXPECT_FALSE(index.validateIdentities(report));
    ASSERT_EQ(report.diagnostics().size(), 1u);
    EXPECT_EQ(report.diagnostics()[0].message, "description contains duplicate declaration id 'Repeated'");
}

TEST(ReflectDescription, TraversesArgumentRolesAndWrittenEdgesWithoutFollowingDeclarations)
{
    using Role = Volary::Core::Bind::Description::TypeRole;
    const Json arguments = Json::array({
        Json{{"kind", "pack"}, {"args", Json::array({
            Json{{"kind", "type"}, {"type", builtin("int")}},
            Json{{"kind", "pack"}, {"args", Json::array({
                Json{{"kind", "value"}, {"type", builtin("long")}},
                Json{{"kind", "template"}, {"qualified", "Container"}}})}}})}}});
    const Json type{{"kind", "alias"}, {"id", "Alias"}, {"args", arguments},
                    {"target", Json{{"kind", "pointer"}, {"pointee", builtin("char")}}}};
    const auto edges = Volary::Core::Bind::Description::typeEdges(type);
    ASSERT_EQ(edges.size(), 4u);
    EXPECT_EQ(edges[0].role, Role::Semantic);
    EXPECT_EQ(edges[1].role, Role::TypeArgument);
    EXPECT_EQ(edges[2].role, Role::ValueArgument);
    EXPECT_EQ(edges[3].role, Role::TemplateArgument);
    EXPECT_NE(edges[1].argument, nullptr);
    std::vector<std::string> visited;
    Volary::Core::Bind::Description::visitTypes(type, [&](const Volary::Core::Bind::Description::TypeEdge& edge)
    {
        visited.push_back(edge.node->at("kind").get<std::string>());
        return edge.node->at("kind") != "pointer";
    });
    EXPECT_EQ(visited, (std::vector<std::string>{"alias", "pointer", "builtin", "builtin", "template"}));
    const Json reference{{"kind", "lvalue_reference"}, {"referee", builtin("int")},
                         {"written_referee", builtin("long")}};
    ASSERT_EQ(Volary::Core::Bind::Description::typeEdges(reference).size(), 2u);
    EXPECT_EQ(Volary::Core::Bind::Description::typeEdges(reference)[1].role, Role::Written);
}

TEST(ReflectDescription, SpecializationMembersResolveToTheirPatternMembers)
{
    Json specialization = record("Box<int>", "Box", location("api.h", 3));
    specialization["template"] = {{"id", "Box"}};
    specialization["methods"] = Json::array({Json{{"kind", "method"}, {"id", "Box<int>::read()"},
        {"instantiated_from", "Box::read()"}, {"name", "read"}, {"location", location("api.h", 5)}}});
    const Json pattern{{"kind", "class_template"}, {"id", "Box"},
        {"methods", Json::array({Json{{"kind", "method"}, {"id", "Box::read()"},
            {"name", "read"}, {"location", location("other.h", 9)}}})}};
    const Json document = selectionDescription(Json::array({pattern, specialization}));
    const Volary::Core::Bind::Description description(document);
    const Json& member = description.declaration("Box<int>::read()").json();
    EXPECT_EQ(description.patternMemberOf(description.templatePatternOf(specialization), member),
              description.findDeclaration("Box::read()"));
}

TEST(ReflectSpelling, PreservesCallingConventionsAndRestrictAcrossSugar)
{
    const Json description{{"declarations", Json::array()}};
    const Volary::Core::Bind::Description index(description);
    const Volary::Core::Bind::CppTypeSpeller speller(index);
    Json function{{"kind", "function"}, {"return", builtin("int")},
                  {"params", Json::array({builtin("int")})}, {"calling_convention", "stdcall"}};
    Json pointer{{"kind", "pointer"}, {"pointee", function}};
    EXPECT_EQ(speller.spellDeclaration(pointer, "callback"), "int (__stdcall *callback)(int)");
    pointer["pointee"]["calling_convention"] = "unknown_future_convention";
    EXPECT_FALSE(speller.spellExact(pointer));

    const Json restricted{{"kind", "sugar"}, {"restrict", true},
                          {"target", Json{{"kind", "pointer"}, {"pointee", builtin("int")}}}};
    EXPECT_EQ(speller.spellExact(restricted), "int* __restrict");
    EXPECT_EQ(speller.spell(restricted, true), "int* __restrict");
    const Json dependentArray{{"kind", "array"}, {"element", builtin("int")}, {"extent", nullptr},
                             {"extent_expression", Json{{"text", "Count"}, {"value", nullptr}}}};
    EXPECT_FALSE(speller.spellExact(dependentArray));
    EXPECT_FALSE(speller.spell(dependentArray, true));
}











TEST(ReflectSpelling, RejectsUnavailableConstantsAndUnsupportedTypeShapes)
{
    const Json description{{"declarations", Json::array()}};
    const Volary::Core::Bind::Description index(description);
    const Volary::Core::Bind::CppTypeSpeller speller(index);
    Json argument{{"kind", "value"}, {"type", builtin("int")},
                  {"value_state", "unavailable"}, {"value", Json{{"value", nullptr}}}};
    Json owner = record("Box", "Box", location("api.h", 1));
    owner["args"] = Json::array({argument});
    const Json withOwner{{"declarations", Json::array({owner})}};
    const Volary::Core::Bind::Description ownerIndex(withOwner);
    EXPECT_FALSE(Volary::Core::Bind::CppTypeSpeller(ownerIndex).isNameable(owner));
    EXPECT_FALSE(Volary::Core::Bind::CppTypeSpeller(ownerIndex).spellExact(owner));

    for (const Json& unavailable : {Json{{"kind", "type"}, {"type", nullptr}}, Json{{"kind", "future_argument"}}})
    {
        Json incomplete = owner;
        incomplete["args"] = Json::array({unavailable});
        EXPECT_FALSE(Volary::Core::Bind::CppTypeSpeller(ownerIndex).isNameable(incomplete));
    }

    for (const char* kind : {"other", "template_parameter", "vector", "atomic", "pack_expansion"})
    {
        SCOPED_TRACE(kind);
        EXPECT_FALSE(speller.isNameable(Json{{"kind", kind}, {"element", builtin("int")}}));
    }
    EXPECT_FALSE(speller.isNameable(Json{{"kind", "pointer"}, {"pointee", nullptr}}));
    EXPECT_FALSE(speller.isNameable(Json{{"kind", "function"}, {"return", builtin("void")}}));
    const Json function{{"kind", "function"}, {"return", builtin("int")},
                        {"params", Json::array({Json{{"kind", "pointer"}, {"pointee", builtin("int")}}})}};
    EXPECT_TRUE(speller.isNameable(function));
}

TEST(ReflectSpelling, PreservesDescriptiveAndCompatibilityTemplateRules) {
    const Volary::Core::Bind::CppTypeSpeller speller;
    const Json typed =
        Json{{"kind", "record"}, {"id", "Tag<7>"}, {"qualified", "Tag"}, {"args", Json::array({unsignedArgument()})}};
    EXPECT_EQ(speller.spell(typed), "::Tag<7ul>");
    EXPECT_EQ(speller.spell(typed, true), "::Tag<7>");

    const Json defaults =
        Json{{"kind", "alias"},
             {"qualified", "Defaults"},
             {"target", builtin("int")},
             {"args", Json::array({Json{{"kind", "type"}, {"defaulted", true}, {"type", builtin("int")}}})}};
    EXPECT_EQ(speller.spell(defaults), "Defaults<>");
    EXPECT_EQ(speller.spell(defaults, true), "int");
    EXPECT_EQ(speller.spell(defaults, true, {"Defaults"}), "Defaults");
}

TEST(ReflectSpelling, UsesIndexedTypedArgumentsForNestedNames) {
    const Json owner = Json{{"kind", "record"},   {"id", "opaque-owner"},     {"name", "Box"},
                            {"qualified", "Box"}, {"access", "public"}, {"args", Json::array({unsignedArgument()})}};
    const Json scope{{"kind", "record"}, {"id", "opaque-owner"}, {"name", "Box"}, {"qualified", "Box<7>"}};
    const Json nested = Json{
        {"kind", "enum"},     {"id", "opaque-enum"},
        {"name", "Code"},     {"qualified", "Box<7>::Code"},
        {"access", "public"}, {"scopes", Json::array({scope})}};
    const Json description = Json{{"declarations", Json::array({owner, nested})}};
    const Volary::Core::Bind::Description index(description);
    const Volary::Core::Bind::CppTypeSpeller speller(index);
    EXPECT_TRUE(speller.isNameable(nested));
    EXPECT_EQ(speller.spell(nested), "::Box<7ul>::Code");
    EXPECT_EQ(speller.spellExact(nested), "::Box<7ul>::Code");

    const Json value{{"kind", "value"}, {"defaulted", false}, {"deduced", true}, {"type", nested},
                     {"access", "public"}, {"scopes", Json::array({scope})},
                     {"value", Json{{"value", Json{{"kind", "decl"}, {"id", "opaque-value"},
                                                  {"qualified", "Box<7>::Code::Ready"}}}}}};
    const Json holder{{"kind", "record"}, {"qualified", "Holder"}, {"args", Json::array({value})}};
    EXPECT_EQ(speller.spell(holder), "::Holder< ::Box<7ul>::Code::Ready>");
}

TEST(ReflectSpelling, KeepsInaccessibleTypesUnspellable) {
    const Json owner = record("Owner", "Owner", location("api.h", 1));
    Json hidden = record("Owner::Hidden", "Hidden", location("api.h", 2));
    hidden["access"] = "private";
    hidden["scopes"] = Json::array({Json{{"kind", "record"}, {"id", "Owner"}, {"name", "Owner"}}});
    const Json alias = Json{{"kind", "alias"},
                            {"id", "PublicAlias"},
                            {"qualified", "PublicAlias"},
                            {"access", "public"},
                            {"target", hidden}};
    const Json description = Json{{"declarations", Json::array({owner, hidden, alias})}};
    const Volary::Core::Bind::Description index(description);
    const Volary::Core::Bind::CppTypeSpeller speller(index);

    EXPECT_FALSE(speller.spellExact(hidden));
}




TEST(ReflectSelector, PreservesDiagnosticsForNullAndWronglyTypedMarkerPayloads) {
    const std::vector<Json> arguments = {Json{{"text", ""}, {"value", Json{{"kind", "string"}, {"value", nullptr},
                                                 {"encoding", "ordinary"}, {"code_unit_width", 8},
                                                 {"code_units", Json::array()}}}},
                                         Json{{"text", ""}, {"value", Json{{"kind", "string"}, {"value", 17},
                                                 {"encoding", "ordinary"}, {"code_unit_width", 8},
                                                 {"code_units", Json::array()}}}},
                                         Json{{"text", nullptr}, {"value", nullptr}}};
    const std::vector<std::string> expected = {"annotation 'Reflection.Marker.Bind' has a malformed string operand",
        "description.declarations[0].annotations[0].args[0].value.value has an invalid value shape",
        "description.declarations[0].annotations[0].args[0].text has an invalid value shape"};

    for (size_t position = 0; position < arguments.size(); ++position) {
        SCOPED_TRACE(position);
        Json function = callable("function", "bad()", "bad", "bad");
        function["annotations"] = Json::array({Json{{"name", "Bind"}, {"args", Json::array({arguments[position]})},
                                                    {"location", nullptr}}});
        function["location"] = location("api.h", 1);
        const Json description = selectionDescription(Json::array({function}));
        Volary::Core::Bind::Binder::Result result;
        (void)completeReflection(description, &result);
        EXPECT_FALSE(result.succeeded);
        std::vector<std::string> errors;

        for (const auto& diagnostic : result.diagnostics) {
            if (diagnostic.severity == "error") {
                errors.push_back(diagnostic.message);
            }
        }

        ASSERT_EQ(errors.size(), 1u);
        EXPECT_EQ(errors[0], expected[position]);
    }
}


TEST(ReflectSelector, PreservesOptionalAnnotationMetadataInReflectionView) {
    Json owner = record("Owner", "Owner", location("api.h", 1));
    owner["annotations"][0]["args"] = Json::object();
    Json field = Json{{"name", "value"},
                      {"id", "Owner::value"},
                      {"access", "public"},
                      {"static", nullptr},
                      {"type", builtin("int")},
                      {"selected_by", Json::array({"Bind"})},
                      {"annotations", nullptr}};
    Json described = field;
    described["id"] = "Owner::described";
    described["name"] = "described";
    described["annotations"] = Json::array(
        {Json{{"name", false},
              {"args", Json::array({Json{{"text", nullptr}, {"value", Json{{"kind", "string"}, {"value", nullptr}}}},
                                    Json{{"value", Json{{"kind", "bool"}, {"value", 1}}}}})}}});
    owner["fields"] = Json::array({field, described});
    Json description = selectionDescription(Json::array({owner}));
    // Renderer normalization is tested directly; malformed source admission has separate coverage.
    description["reflection"] = Json{{"records", Json::array({Json{{"id", "Owner"}, {"public_name", "Owner"},
        {"compact_id", Volary::Core::Bind::Description::compactIdOf("Owner")}, {"aliases", Json::array()},
        {"marked", true}, {"markers", Json::array({"Bind"})},
        {"public_fields", Json::array({"Owner::value", "Owner::described"})},
        {"fields", Json::array({"Owner::value", "Owner::described"})}}})}, {"functions", Json::array()}};
    const Volary::Core::Bind::Description index(description);
    Volary::Core::Bind::Report report;
    const std::vector<std::string> aliases;
    const Json view = Volary::Core::Bind::ReflectView(index, "sample", "T", aliases, report).build();

    EXPECT_FALSE(report.failed());
    const Json& reflected = view.at("types").at(0);
    EXPECT_TRUE(reflected.at("annotations").at(0).at("args").empty());
    EXPECT_TRUE(reflected.at("fields").at(0).at("annotations").empty());
    const Json& annotation = reflected.at("fields").at(1).at("annotations").at(0);
    EXPECT_EQ(annotation.at("name"), "");
    EXPECT_EQ(annotation.at("args").at(0).at("text"), "");
    EXPECT_EQ(annotation.at("args").at(0).at("string"), "");
    EXPECT_EQ(annotation.at("args").at(1).at("string"), "false");
}

TEST(ReflectSelector, ReflectionOwnsItsProjectionWithoutInterpretingBindingPurposes)
{
    Json owner = record("Owner", "Owner", location("api.h", 1));
    Json count = fieldOf("Owner::count", "count", builtin("int"));
    count["selected_by"] = Json::array({"Bind"});
    count["annotations"] = marker();
    owner["fields"] = Json::array({count});
    Json read = callable("method", "Owner::read", "read", "Owner::read");
    read["static"] = true;
    read["return"] = builtin("int");
    read["location"] = location("api.h", 3);
    read["annotations"] = purposeMarker("CustomPurpose");
    owner["methods"] = Json::array({read});
    owner["methods"][0]["annotations"][0]["args"][0]["value"]["id"] = "CustomPurpose";
    const Json document = selectionDescription(Json::array({owner,
        variableOf("CustomPurpose", "EntropyEngine::Core::CustomPurpose")}));
    const Json completed = completeReflection(document);
    const Volary::Core::Bind::Description index(completed);
    Volary::Core::Bind::Report reflected;
    const std::vector<std::string> aliases;
    Volary::Core::Bind::ReflectView projection(index, "sample", "T", aliases, reflected);
    const Json view = projection.build();
    const Json compat = projection.compat();
    ASSERT_FALSE(reflected.failed());
    ASSERT_EQ(view.at("types").size(), 1u);
    EXPECT_EQ(view.at("types")[0].at("fields")[0].at("name"), "count");
    ASSERT_EQ(compat.at("functions").size(), 1u);
    EXPECT_EQ(compat.at("functions")[0].at("qualified"), "Owner::read");

}

TEST(ReflectSelector, ReflectionRecordsEveryNeutralRejectionAndRecomputesOnReplay) {
    Json owner = record("Owner", "Owner", location("api.h", 1));
    const Json emptyTemplate{{"params", nullptr}, {"primary", nullptr}, {"args", nullptr}, {"specializations", nullptr}};
    const std::map<std::string, Json> rejected = {
        {"dependent", Json{{"dependent", true}}},
        {"unavailable", Json{{"semantic_state", "unavailable"}}},
        {"deleted", Json{{"deleted", true}}},
        {"template", Json{{"template", emptyTemplate}}},
        {"not_public", Json{{"access", "private"}}}
    };
    for (const auto& [reason, facts] : rejected) {
        Json method = callable("method", "Owner::" + reason, reason, "Owner::" + reason);
        method["annotations"] = marker();
        method.update(facts);
        owner["methods"].push_back(std::move(method));
    }

    Json completed = completeReflection(selectionDescription(Json::array({owner})));
    const Json& rejections = completed.at("reflection").at("rejections");
    ASSERT_EQ(rejections.size(), rejected.size());
    for (const auto& [reason, facts] : rejected) {
        EXPECT_EQ(rejections.at("Owner::" + reason), Json::array({reason}));
    }

    completed["reflection"]["rejections"] = Json{{"Owner::deleted", Json::array({"unavailable"})}};
    const Json replay = completeReflection(completed);
    EXPECT_EQ(replay.at("reflection").at("rejections").at("Owner::deleted"), Json::array({"deleted"}));
    Json old = replay;
    old["reflection"].erase("rejections");
    Volary::Core::Bind::Report oldReport;
    EXPECT_TRUE(Volary::Core::Bind::Description::validate(old, oldReport));
    for (const Json invalid : {Json::array(), Json{{"Owner::deleted", 1}},
         Json{{"Owner::deleted", Json::array({1})}}, Json{{"missing", Json::array({"deleted"})}}}) {
        Json malformed = replay;
        malformed["reflection"]["rejections"] = invalid;
        Volary::Core::Bind::Report report;
        EXPECT_FALSE(Volary::Core::Bind::Description::validate(malformed, report));
    }
}

TEST(ReflectSelector, NeutralRejectionsPreserveCombinedDiagnosticPrecedence) {
    const std::vector<std::string> freeExpected = {
        "annotated function has unavailable compiler semantics",
        "annotated function 'call' is a template",
        "annotated function 'call' is not a named function"
    };
    const std::vector<Json> freeRejections = {
        Json::array({"unavailable", "deleted", "template"}),
        Json::array({"deleted", "template"}),
        Json::array({"deleted"})
    };
    Json function = callable("function", "call", "call", "call");
    function["semantic_state"] = "unavailable";
    function["template"] = Json{{"params", nullptr}, {"primary", nullptr}, {"args", nullptr}, {"specializations", nullptr}};
    function["deleted"] = true;
    function["annotations"] = marker();
    function["location"] = location("api.h", 2);
    for (size_t position = 0; position < freeExpected.size(); ++position) {
        const Json completed = completeReflection(selectionDescription(Json::array({function})));
        EXPECT_EQ(completed.at("reflection").at("rejections").at("call"), freeRejections[position]);
        EXPECT_TRUE(completed.at("reflection").at("functions").empty());
        if (position == 0) {
            function.erase("semantic_state");
        } else {
            function["template"] = nullptr;
        }
    }
}








TEST(ReflectSelector, ReflectionRetainsMarkedHelpersWithoutSelectingTheirOwner)
{
    Json helper = record("Access", "Access", location("api.h", 1));
    helper["annotations"] = Json::array();
    Json setter = callable("method", "Access::set", "set", "Access::set");
    setter["static"] = true;
    setter["annotations"] = purposeMarker("Retain");
    helper["methods"] = Json::array({setter});
    const Json completed = completeReflection(selectionDescription(Json::array({helper})));
    EXPECT_TRUE(completed.at("reflection").at("records").empty());
    EXPECT_EQ(completed.at("reflection").at("functions"), Json::array({"Access::set"}));
}

TEST(ReflectSelector, ReflectionReachesImplicitSpecializationMembersOnlyThroughSelectedOwners)
{
    const Json primary = classTemplateOf("Generic", "Generic");
    Json dependency = record("Payload", "Payload", location("api.h", 10));
    dependency["annotations"] = Json::array();
    Json declarations = Json::array({primary, dependency});
    for (const std::string type : {"int", "float"})
    {
        const std::string id = "Generic<" + type + ">";
        const Json scopes = Json::array({scopeEntry("record", id, "Generic")});
        const Json self = recordType(id, "Generic", Json::array({typeArgument(builtin(type))}));
        Json owner = record(id, "Generic", location("api.h", 2));
        owner["annotations"] = Json::array();
        owner["qualified"] = "Generic";
        owner["template"] = Json{{"id", "Generic"}, {"specialization_kind", "implicit_instantiation"}, {"params", nullptr}};
        owner["args"] = self.at("args");
        Json copy = callable("constructor", id + "::copy", "Generic", "Generic::Generic");
        copy["scopes"] = scopes;
        copy["annotations"] = marker();
        copy["params"] = Json::array({parameterOf("other", referenceTo(self))});
        owner["constructors"] = Json::array({copy});
        Json payload = fieldOf(id + "::payload", "payload", recordType("Payload", "Payload"));
        payload["annotations"] = marker();
        owner["fields"] = Json::array({payload});
        declarations.push_back(owner);
        declarations[0]["specializations"].push_back(id);
        if (type == "int")
        {
            const Json completed = completeReflection(selectionDescription(declarations));
            EXPECT_TRUE(completed.at("reflection").at("records").empty());
            EXPECT_TRUE(completed.at("reflection").at("functions").empty());
        }
        else
        {
            Json chosen = aliasOf("Chosen", "Chosen", self);
            chosen["annotations"] = marker();
            declarations.push_back(chosen);
        }
    }
    const Json completed = completeReflection(selectionDescription(declarations));
    const Json& reflected = completed.at("reflection").at("records");
    ASSERT_EQ(reflected.size(), 2u);
    EXPECT_EQ(reflected[0].at("id"), "Generic<float>");
    EXPECT_EQ(reflected[0].at("public_name"), "Chosen");
    EXPECT_EQ(reflected[0].at("fields"), Json::array({"Generic<float>::payload"}));
    EXPECT_EQ(reflected[1].at("id"), "Payload");
    EXPECT_EQ(completed.at("reflection").at("functions"), Json::array({"Generic<float>::copy"}));
}

TEST(ReflectSelector, ReflectionDoesNotRootCopiedNestedRecordsOrTheirMembers)
{
    Json owner = record("Generic<int>", "Generic", location("api.h", 1));
    owner["annotations"] = Json::array();
    owner["qualified"] = "Generic";
    owner["template"] = Json{{"id", "Generic"}, {"specialization_kind", "implicit_instantiation"}, {"params", nullptr}};
    Json nested = record("Generic<int>::Nested", "Nested", location("api.h", 2));
    nested["specialization_kind"] = "implicit_instantiation";
    nested["scopes"] = Json::array({scopeEntry("record", "Generic<int>", "Generic")});
    Json scopes = nested.at("scopes");
    scopes.push_back(scopeEntry("record", "Generic<int>::Nested", "Nested"));
    Json read = callable("method", "Generic<int>::Nested::read", "read", "Generic::Nested::read");
    read["scopes"] = scopes;
    read["annotations"] = marker();
    read["return"] = builtin("int");
    nested["methods"] = Json::array({read});
    Json value = fieldOf("Generic<int>::Nested::value", "value", builtin("int"));
    value["annotations"] = marker();
    nested["fields"] = Json::array({value});
    const Json completed = completeReflection(selectionDescription(Json::array({
        classTemplateOf("Generic", "Generic", Json::array({"Generic<int>"})), owner, nested})));
    EXPECT_TRUE(completed.at("reflection").at("records").empty());
    EXPECT_TRUE(completed.at("reflection").at("functions").empty());
}

TEST(ReflectSelector, ReflectionRetainsExplicitlyDescribedImplicitSpecializationMembers)
{
    Json owner = record("Generic<int>", "Generic", location("api.h", 1));
    owner["annotations"] = Json::array();
    owner["qualified"] = "Generic";
    owner["template"] = Json{{"id", "Generic"}, {"specialization_kind", "implicit_instantiation"}, {"params", nullptr}};
    Json read = callable("method", "Generic<int>::read", "read", "Generic::read");
    read["selected_by"] = Json::array({"describe"});
    read["scopes"] = Json::array({scopeEntry("record", "Generic<int>", "Generic")});
    read["return"] = builtin("int");
    owner["methods"] = Json::array({read});
    const Json completed = completeReflection(selectionDescription(Json::array({
        classTemplateOf("Generic", "Generic", Json::array({"Generic<int>"})), owner})));
    EXPECT_TRUE(completed.at("reflection").at("records").empty());
    EXPECT_EQ(completed.at("reflection").at("functions"), Json::array({"Generic<int>::read"}));
}

TEST(ReflectSelector, ReflectionRetainsAuthoredExplicitSpecializationMembers)
{
    for (const std::string authored : {"owner", "member", "nested"})
    {
        SCOPED_TRACE(authored);
        Json owner = record("Generic<int>", "Generic", location("api.h", 1));
        owner["annotations"] = Json::array();
        owner["qualified"] = "Generic";
        owner["args"] = Json::array({typeArgument(builtin("int"))});
        owner["template"] = Json{{"id", "Generic"}, {"specialization_kind",
            authored == "owner" ? "explicit_specialization" : "implicit_instantiation"}, {"params", nullptr}};
        Json nested = record("Generic<int>::Nested", "Nested", location("api.h", 2));
        nested["specialization_kind"] = "explicit_specialization";
        nested["scopes"] = Json::array({scopeEntry("record", "Generic<int>", "Generic")});
        Json scopes = nested.at("scopes");
        const std::string memberOwner = authored == "nested" ? "Generic<int>::Nested" : "Generic<int>";
        if (authored == "nested")
        {
            scopes.push_back(scopeEntry("record", memberOwner, "Nested"));
            Json value = fieldOf(memberOwner + "::value", "value", builtin("int"));
            value["annotations"] = marker();
            nested["fields"] = Json::array({value});
        }
        Json method = callable("method", memberOwner + "::read", "read", memberOwner + "::read");
        method["annotations"] = marker();
        method["scopes"] = scopes;
        method["return"] = builtin("int");
        if (authored == "member")
        {
            method["specialization_kind"] = "explicit_specialization";
        }
        (authored == "nested" ? nested : owner)["methods"] = Json::array({method});
        Json declarations = Json::array({
            classTemplateOf("Generic", "Generic", Json::array({"Generic<int>"})), owner});
        if (authored == "nested")
        {
            declarations.push_back(nested);
        }
        const Json completed = completeReflection(selectionDescription(declarations));
        const Json& reflected = completed.at("reflection").at("records");
        if (authored == "nested")
        {
            ASSERT_EQ(reflected.size(), 1u);
            EXPECT_EQ(reflected[0].at("id"), memberOwner);
            EXPECT_EQ(reflected[0].at("fields"), Json::array({memberOwner + "::value"}));
        }
        else
        {
            EXPECT_TRUE(reflected.empty());
        }
        EXPECT_EQ(completed.at("reflection").at("functions"), Json::array({memberOwner + "::read"}));
    }
}


TEST(ReflectDescription, ResugaringKeepsCompilerIdentityAndPresentation)
{
    Json first{{"kind", "record"}, {"id", "record:Outer::first"},
        {"canonical", "Outer::(unnamed struct)"},
        {"canonical_identity", "record(Outer::first)"}, {"unqualified_identity", "record(Outer::first)"}};
    Json second = first;
    second["id"] = "record:Outer::second";
    second["canonical_identity"] = "record(Outer::second)";
    second["unqualified_identity"] = "record(Outer::second)";

    const Json document = selectionDescription(Json::array());
    const Volary::Core::Bind::Description description(document);
    const Volary::Core::Bind::CppTypeSpeller speller(description);
    const Json pattern{{"kind", "template_parameter"}, {"depth", 0}, {"index", 0}};
    Json owner{{"args", Json::array({Json{{"kind", "type"}, {"type", second}}})}};
    Volary::Core::Bind::CppTypeSpeller::WrittenType written{"", &owner};
    Json resugared = first;
    speller.resugarType(resugared, &pattern, written, {});
    EXPECT_EQ(resugared, first);
    owner["args"][0]["type"] = first;
    owner["args"][0]["type"]["canonical"] = "a different presentation of the same type";
    speller.resugarType(resugared, &pattern, written, {});
    EXPECT_EQ(resugared.at("canonical_identity"), first.at("canonical_identity"));
    EXPECT_EQ(resugared.at("canonical"), first.at("canonical"));
}

TEST(ReflectSelector, CompatibilityUsesCompilerIdentityForOpaqueTypesAndPreservesPublicSpelling)
{
    Json owner = record("Owner", "Owner", location("api.h", 1));
    owner["methods"] = Json::array();
    for (const std::string name : {"opaque", "ordinary"})
    {
        Json returned = builtin("int");
        if (name == "opaque") {
            returned = typeFacts("other", "unstable bound-name spelling");
            returned["clang_class"] = "DependentSizedExtVector";
            returned["dependent"] = true;
            returned["canonical_identity"] = "ext_vector(parameter(type,0,0),4)";
        }

        Json method = callable("method", "Owner::" + name, name, "Owner::" + name);
        method["annotations"] = marker();
        method["return"] = returned;
        owner["methods"].push_back(method);
    }
    const Json completed = completeReflection(selectionDescription(Json::array({owner})));
    const Volary::Core::Bind::Description index(completed);
    Volary::Core::Bind::Report report;
    const std::vector<std::string> aliases;
    const Json compat = Volary::Core::Bind::ReflectView(index, "sample", "T", aliases, report).compat();
    ASSERT_FALSE(report.failed());
    ASSERT_EQ(compat.at("functions").size(), 2u);
    EXPECT_EQ(compat.at("functions")[0].at("canonical_return"), "ext_vector(parameter(type,0,0),4)");
    EXPECT_EQ(compat.at("functions")[1].at("canonical_return"), "int");
}

namespace {

Json describeHeaderText(const std::string& text) {
    const auto directory = std::filesystem::temp_directory_path() /
                           ("entropy-facts-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(directory);
    const auto header = directory / "Facts.h";
    {
        std::ofstream source(header);
        source << text;
    }

    Volary::Core::Reflect::Generator::Config config;
    config.name = "facts";
    config.headers = {header};
    config.sourceRoot = directory;
    config.arguments = {"-std=c++20"};
    config.select = {"fixture::api"};
    config.resourceDir = REFLECT_EXTENSION_RESOURCES;
    const auto described = Volary::Core::Reflect::Generator(config).describe();

    std::error_code error;
    std::filesystem::remove_all(directory, error);

    if (!described.succeeded) {
        return Json();
    }

    return described.description;
}

const Json* declarationNamed(const Json& description, const std::string& qualified) {
    for (const Json& entry : description.at("declarations")) {
        if (entry.value("qualified", std::string()) == qualified) {
            return &entry;
        }
    }

    return nullptr;
}

const Json* memberNamed(const Json& record, const char* list, const std::string& name) {
    for (const Json& member : record.at(list)) {
        if (member.value("name", std::string()) == name) {
            return &member;
        }
    }

    return nullptr;
}

}

TEST(ReflectDescription, UnionDefaultRecordsItsActiveMemberIdAndValue) {
    const Json description = describeHeaderText(R"(
#define API() [[clang::annotate("fixture::api")]]
namespace fixture {
union U { int i; float f; };
class API() Holder {
public:
    API()
    U u = U{.f = 1.0f};
};
}
)");
    ASSERT_FALSE(description.is_null());
    const Json* holder = declarationNamed(description, "fixture::Holder");
    const Json* unionRecord = declarationNamed(description, "fixture::U");
    ASSERT_NE(holder, nullptr);
    ASSERT_NE(unionRecord, nullptr);
    const Json* field = memberNamed(*holder, "fields", "u");
    const Json* member = memberNamed(*unionRecord, "fields", "f");
    ASSERT_NE(field, nullptr);
    ASSERT_NE(member, nullptr);
    EXPECT_EQ(field->at("default").at("value"),
              (Json{{"kind", "union"}, {"member", member->at("id")}, {"value", Json{{"kind", "float"}, {"value", "1"}}}}));
}

TEST(ReflectSpelling, TransformNodeRecordsItsUnderlyingTypeAndSpellsIt) {
    const Json description = describeHeaderText(R"(
#include <type_traits>
#define API() [[clang::annotate("fixture::api")]]
namespace fixture {
enum class API() Color : unsigned char { Red };
class API() Holder {
public:
    API()
    void take2(__underlying_type(Color) value);
};
}
)");
    ASSERT_FALSE(description.is_null());
    const Json* holder = declarationNamed(description, "fixture::Holder");
    ASSERT_NE(holder, nullptr);
    const Json* method = memberNamed(*holder, "methods", "take2");
    ASSERT_NE(method, nullptr);
    const Json& type = method->at("params").at(0).at("type");
    EXPECT_EQ(type.at("kind"), "transform");
    EXPECT_EQ(type.at("target").at("kind"), "enum");
    EXPECT_EQ(type.at("underlying").at("kind"), "builtin");
    EXPECT_EQ(type.at("underlying").at("name"), "unsigned char");
    const Volary::Core::Bind::Description index(description);
    EXPECT_EQ(Volary::Core::Bind::CppTypeSpeller(index).spell(type), std::optional<std::string>{"unsigned char"});
}

TEST(ReflectSpelling, HiddenRecordNameIsSpelledWithItsTagKeyword) {
    const Json description = describeHeaderText(R"(
#define API() [[clang::annotate("fixture::api")]]
namespace fixture {
struct Thing { int value; };
inline int Thing(int x) { return x; }
class API() Holder {
public:
    API() struct Thing item;
};
}
)");
    ASSERT_FALSE(description.is_null());
    const Json* thing = declarationNamed(description, "fixture::Thing");
    const Json* holder = declarationNamed(description, "fixture::Holder");
    ASSERT_NE(thing, nullptr);
    ASSERT_NE(holder, nullptr);
    EXPECT_TRUE(thing->value("name_hidden", false));
    EXPECT_FALSE(holder->value("name_hidden", false));
    const Volary::Core::Bind::Description index(description);
    const Volary::Core::Bind::CppTypeSpeller speller(index);
    const Json* item = memberNamed(*holder, "fields", "item");
    ASSERT_NE(item, nullptr);
    EXPECT_EQ(speller.spell(item->at("type")), std::optional<std::string>{"struct ::fixture::Thing"});
    EXPECT_EQ(speller.spell(Json{{"kind", "record"}, {"id", holder->at("id")}, {"qualified", "fixture::Holder"}}),
              std::optional<std::string>{"::fixture::Holder"});
}



