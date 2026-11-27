/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */
#include "SwigContainers.h"
#include "SwigHostNames.h"
#include "SwigPolicy.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <limits>

namespace Volary::Core::Bind {

namespace {
// A dependent extent has no evaluated integer in the compiler description.
const std::string* extentDigits(const Json& arguments) {
    static const Json::json_pointer sExtent("/1/value/value/value");

    if (!arguments.contains(sExtent)) {
        return nullptr;
    }

    return arguments.at(sExtent).get_ptr<const std::string*>();
}

std::string_view containerSuffix(SwigForm form) {
    switch (form) {
    case SwigForm::Vector:
        return "Vector";
    case SwigForm::Array:
        return "Array";
    case SwigForm::Span:
        return "Span";
    case SwigForm::Optional:
        return "Optional";
    default:
        return std::string_view();
    }
}

bool crossesAnyHost(const SwigCrossing& crossing) {
    for (const SwigHostCrossing& host : crossing.hosts) {
        if (host.storage != SwigStorage::Omitted) {
            return true;
        }
    }

    return false;
}
}

// A raw copy is valid only for numeric data with no pointers, hidden state or
// padding. Use target layout facts, including for cross-compiled SDKs.
std::optional<size_t> SwigContainers::packedNumericSize(const TypeView& use) const {
    const TypeView type = use.semantic();

    if (type.kind() == "builtin") {
        const std::string name = type.json().at("name");

        if (!SwigPolicy::get().isBulkScalar(name)) {
            return {};
        }

        return _description.description().at("target").at("builtins").at(name).at("size").get<size_t>();
    }

    if (type.kind() != "record") {
        return {};
    }

    const Json& node = type.json();

    if (node.at("qualified").is_string() &&
        SwigPolicy::get().containerForm(node.at("qualified").get_ref<const std::string&>()) == "Array") {
        const Json& args = node.at("args");
        const auto* digits = extentDigits(args);

        if (!digits || !args.at(0).contains("type")) {
            return {};
        }

        const auto element = packedNumericSize(TypeView(_description, &args.at(0).at("type")));

        if (!element) {
            return {};
        }

        size_t extent{};
        const auto end = digits->data() + digits->size();
        auto parsed = std::from_chars(digits->data(), end, extent);

        if (parsed.ec != std::errc{} || parsed.ptr != end || !extent ||
            extent > std::numeric_limits<size_t>::max() / *element) {
            return {};
        }

        return extent * *element;
    }

    const DeclarationView record = type.declaration();

    if (!record || record.json().value("tag", Json()) == "union") {
        return {};
    }

    const Json& facts = record.json().at("facts");

    if (!facts.is_object() || facts.value("aggregate", Json()) != true ||
        facts.value("standard_layout", Json()) != true || facts.value("trivially_copyable", Json()) != true ||
        !record.json().at("bases").empty()) {
        return {};
    }

    size_t size = 0;

    for (const auto& field : record.fields()) {
        if (field.json().at("static") == true) {
            continue;
        }

        if (field.access() != "public" || !field.json().at("bit_width").is_null() ||
            field.json().at("offset_bits") != size * 8 || field.type().isConst()) {
            return {};
        }

        const auto bytes = packedNumericSize(field.type());

        if (!bytes) {
            return {};
        }

        size += *bytes;
    }

    if (!size || record.json().at("layout").value("size", Json()) != size) {
        return {};
    }

    return size;
}

void SwigContainers::note(const TypeView& type, const Json& location) {
    if (type.kind() != "record") {
        return;
    }

    const SwigCrossing container = _plan.cross(type, SwigSite::Parameter);
    const std::string_view suffix = containerSuffix(container.form);

    if (suffix.empty() || container.spelling.empty() || !crossesAnyHost(container)) {
        return;
    }

    const Json& record = type.json();
    const Json& args = record.at("args");
    const TypeView element(_description, &args.at(0).at("type"));
    const SwigCrossing elementCrossing = _plan.cross(element, SwigSite::Element);

    if (!crossesAnyHost(elementCrossing)) {
        return;
    }

    std::string name = SwigHostNames::nameFragment(args.at(0).at("type").at("canonical").get_ref<const std::string&>());

    if (container.form == SwigForm::Array ||
        (container.form == SwigForm::Span && args.size() > 1 && !args.at(1).value("defaulted", false))) {
        const auto* digits = extentDigits(args);

        if (!digits) {
            return;
        }

        name += *digits;
    }

    name += suffix;

    Form form = Form::Template;

    if (container.form == SwigForm::Optional) {
        form = Form::Optional;
    } else if (container.form == SwigForm::Span) {
        form = Form::Span;
    }

    const std::string identity = record.at("unqualified_identity");
    Instance instance{name, container.spelling, form, std::string(), std::string(),
                      container.form == SwigForm::Vector && packedNumericSize(element).has_value(), location, type,
                      TypeView(), SwigForm::Void};

    if (container.form == SwigForm::Array) {
        instance.arrayIdentity = std::format("array({},{})",
            args.at(0).at("type").at("unqualified_identity").get<std::string>(), *extentDigits(args));
    }

    if (form != Form::Template) {
        describeElement(instance, container, elementCrossing);
    }

    _instances.try_emplace(identity, std::move(instance));
}

void SwigContainers::describeElement(Instance& instance, const SwigCrossing& container,
                                     const SwigCrossing& element) const {
    instance.element = container.elementSpelling;
    instance.csharpType = container.csharpElement;
    instance.elementType = container.element.semantic();
    instance.elementForm = element.form;
}

std::string SwigContainers::noteArray(const TypeView& element, std::string_view spelling, size_t extent,
                                      const Json& location, Report& report) {
    const std::string family = SwigPolicy::get().containerFamily("Array").value_or("");

    const std::string name = std::format("{}{}Array",
        SwigHostNames::nameFragment(element.json().value("unqualified_canonical", std::string())), extent);
    const std::string arrayIdentity = std::format("array({},{})",
        element.json().at("unqualified_identity").get<std::string>(), extent);
    std::string arraySpelling = std::format("{}< {}, {} >", family, spelling, extent);

    for (const auto& [identity, instance] : _instances) {
        if (instance.name == name) {
            if (instance.arrayIdentity != arrayIdentity) {
                report.error(location, std::format("SWIG array name '{}' for '{}' conflicts with '{}'",
                                                   name, arraySpelling, instance.spelling));
            }

            return arraySpelling;
        }
    }

    _instances.try_emplace(std::format("array({})", name),
                           Instance{name, arraySpelling, Form::Template, std::string(), std::string(), false,
                                    location, TypeView(), element, SwigForm::Void, arrayIdentity});
    return arraySpelling;
}

const std::map<std::string, SwigContainers::Instance>& SwigContainers::instanceTable() const {
    return _instances;
}

std::string SwigContainers::optionalDirective(const Instance& instance, std::string_view module) const {
    if (instance.element.empty()) {
        return std::string();
    }

    const std::string name = std::format("{}_{}", module, instance.name);

    if (instance.elementForm == SwigForm::ByteEnum) {
        return std::format("%optional_value({0}, unsigned char, byte, {1}, static_cast<unsigned char>, static_cast<{0}>)\n",
                           instance.element, name);
    }

    if (!instance.csharpType.empty()) {
        if (instance.element == "bool") {
            return std::format("%optional_scalar(bool, bool, {}, bool, [global::System.Runtime.InteropServices.MarshalAs("
                               "global::System.Runtime.InteropServices.UnmanagedType.U1)])\n", name);
        }

        return std::format("%optional_scalar({}, {}, {}, {})\n", instance.element, instance.csharpType, name,
                           swigTextFact(instance.elementType.json(), "name"));
    }

    if (instance.elementForm == SwigForm::StringAlias) {
        return "%optional_string()\n";
    }

    if (instance.elementForm == SwigForm::TimePoint) {
        return std::format("%optional_value({0}, long long, long, {1}, volaryNanoseconds, volaryTimePoint<{0}>)\n",
                           instance.element, name);
    }

    if (instance.elementForm == SwigForm::Enum) {
        return std::format("%optional_value({0}, int, int, {1}, static_cast<int>, static_cast<{0}>)\n",
                           instance.element, name);
    }

    if (instance.elementForm == SwigForm::Record) {
        return std::format("%optional_proxy({}, {})\n", instance.element, name);
    }

    return std::string();
}

std::string SwigContainers::spanDirective(const Instance& instance) {
    if (instance.element.empty() || instance.csharpType.empty()) {
        return std::string();
    }

    if (instance.csharpType == "byte") {
        return std::format("%span_bytes({}, byte)\n", instance.element);
    }

    if (instance.csharpType == "sbyte" || instance.csharpType == "char") {
        return std::format("%span_bytes({}, sbyte)\n", instance.element);
    }

    return std::format("%span_scalar({}, {}, {})\n", instance.element, instance.csharpType,
                       swigTextFact(instance.elementType.json(), "name"));
}

std::string SwigContainers::typemapInstances(const std::set<std::string, std::less<>>& admitted,
                                             std::string_view module) const {
    std::string output;
    std::set<std::string> emitted;

    for (const auto& [identity, declaration] : _instances) {
        if (!admitted.contains(identity) || declaration.form == Form::Template) {
            continue;
        }

        std::string directive;

        if (declaration.form == Form::Optional) {
            directive = optionalDirective(declaration, module);
        } else {
            directive = spanDirective(declaration);
        }

        if (!directive.empty() && emitted.insert(directive).second) {
            output += directive;
        }
    }

    return output;
}

std::string SwigContainers::templateInstances(const std::set<std::string, std::less<>>& admitted) const {
    std::string output;

    for (const auto& [identity, declaration] : _instances) {
        if (!admitted.contains(identity) || declaration.form != Form::Template) {
            continue;
        }

        if (declaration.bulk) {
            output += std::format("#ifdef SWIGCSHARP\nVOLARY_BULK_VECTOR({})\n#endif\n", declaration.spelling);
        }

        output += std::format("%defaultdtor {};\n%template({}) {};\n",
                              declaration.spelling, declaration.name, declaration.spelling);
    }

    return output;
}

}  // namespace Volary::Core::Bind
