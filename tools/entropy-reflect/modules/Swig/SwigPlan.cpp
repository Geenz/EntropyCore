/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */
#include "SwigPlan.h"

#include "SwigHostNames.h"

#include "bind/Annotations.h"
#include "bind/CodeText.h"
#include "bind/Report.h"

#include <algorithm>
#include <format>
#include <stdexcept>

namespace Volary::Core::Bind {

namespace {

constexpr std::array<std::string_view, 6> SITE_NAMES{"Parameter", "Result", "Field", "Element", "Base",
                                                     "DirectorResult"};
constexpr std::array<std::string_view, 6> STORAGE_NAMES{"Omitted", "Copy", "View", "Counted", "Shared", "Opaque"};
constexpr std::array<std::string_view, 18> FORM_NAMES{
    "Builtin", "Enum", "ByteEnum", "StringAlias", "BorrowedString", "Duration", "TimePoint", "Record",
    "CountedRecord", "SharedPointer", "AdoptReference", "Callback", "Vector", "Array", "Span", "Optional",
    "TemplateParameter", "Void"};
constexpr std::array<std::string_view, 3> HOST_KEYS{"c", "csharp", "python"};
constexpr std::string_view BORROWED_RESULT = "borrowed result needs a native lifetime from 'return' to its owner";
constexpr std::string_view UNUSED_EDGE = "lifetime edge from 'return' has no effect on a copied result";

template<class Value, size_t Count>
Value namedValue(const std::array<std::string_view, Count>& names, std::string_view name) {
    for (size_t index = 0; index < Count; ++index) {
        if (names[index] == name) {
            return static_cast<Value>(index);
        }
    }

    throw std::runtime_error(std::format("Types.json names an unknown crossing value '{}'", name));
}

std::string_view formName(SwigForm form) {
    return FORM_NAMES[static_cast<size_t>(form)];
}

std::string_view siteName(SwigSite site) {
    return SITE_NAMES[static_cast<size_t>(site)];
}

std::string withoutQualifiers(std::string spelling) {
    if (spelling.starts_with("const ")) {
        spelling.erase(0, 6);
    }

    if (spelling.ends_with(" const")) {
        spelling.erase(spelling.size() - 6);
    }

    if (spelling.starts_with("::")) {
        spelling.erase(0, 2);
    }

    return spelling;
}

bool omittedEverywhere(const SwigCrossing& crossing) {
    return std::ranges::all_of(crossing.hosts, [](const SwigHostCrossing& host) {
        return host.storage == SwigStorage::Omitted;
    });
}

bool storedAs(const SwigCrossing& crossing, SwigStorage storage) {
    return std::ranges::any_of(crossing.hosts, [&](const SwigHostCrossing& host) {
        return host.storage == storage;
    });
}

bool isAliasForm(SwigForm form) {
    return form == SwigForm::StringAlias || form == SwigForm::BorrowedString || form == SwigForm::Duration ||
           form == SwigForm::TimePoint;
}

}  // namespace

SwigPlan::SwigPlan(const ModuleRun& run, const Description& description, const CppTypeSpeller& speller)
    : _run(run), _description(description), _speller(speller) {
    static const RecordSet sNoRecords;
    static const RecordMap sNoDeclarations;
    _proxies = &sNoRecords;
    _counted = &sNoRecords;
    _sharedProxies = &sNoDeclarations;
    _blockedConstShared = &sNoRecords;
    _blockedEnums = &sNoRecords;
    _adoptTemplates = &sNoDeclarations;

    for (const SwigCrossingPolicy& entry : SwigPolicy::get().crossings()) {
        Row table{entry.id, {}};

        for (size_t host = 0; host < HOST_KEYS.size(); ++host) {
            table.storage[host] = namedValue<SwigStorage>(STORAGE_NAMES, entry.storage[host]);
        }

        const auto key = std::make_tuple(namedValue<SwigForm>(FORM_NAMES, entry.form), entry.family,
                                         namedValue<SwigSite>(SITE_NAMES, entry.site));
        _rows.try_emplace(key, std::move(table));
    }

    const Json::json_pointer longFact("/target/builtins/long/size");

    if (description.description().contains(longFact) && description.description().at(longFact).is_number_unsigned()) {
        _longSize = description.description().at(longFact).get<size_t>();
    }
}

void SwigPlan::classify(const RecordSet& proxies, const RecordSet& counted, const RecordMap& sharedProxies,
                        const RecordSet& blockedConstShared, const RecordSet& blockedEnums,
                        const RecordMap& adoptTemplates) {
    _proxies = &proxies;
    _counted = &counted;
    _sharedProxies = &sharedProxies;
    _blockedConstShared = &blockedConstShared;
    _blockedEnums = &blockedEnums;
    _adoptTemplates = &adoptTemplates;
    _bindings.clear();
    _lifetimeMethods.clear();
}

const std::set<std::string>& SwigPlan::supportedBuiltins() {
    static const std::set<std::string> sBuiltins{
        "void",
        "bool",
        "char",
        "signed char",
        "unsigned char",
        "short",
        "unsigned short",
        "int",
        "unsigned int",
        "long",
        "unsigned long",
        "long long",
        "unsigned long long",
        "float",
        "double"
    };
    return sBuiltins;
}

std::optional<std::string> SwigPlan::dependentSpelling(const TypeView& type) {
    const TypeView semantic = type.semantic();

    if (semantic.kind() == "template_parameter") {
        const std::string name(swigTextFact(semantic.json(), "name"));

        if (CodeText::isCIdentifier(name) && !semantic.json().value("pack", false)) {
            if (type.isConst()) {
                return "const " + name;
            }

            return name;
        }
    }

    if (semantic.kind() == "pointer" || semantic.kind() == "lvalue_reference") {
        TypeView child = semantic.pointee();
        std::string suffix = "*";

        if (semantic.kind() == "lvalue_reference") {
            child = semantic.referee();
            suffix = "&";
        }

        const auto target = dependentSpelling(child);

        if (target) {
            return *target + suffix;
        }
    }

    return std::nullopt;
}

bool SwigPlan::qualifiedAlongPath(const TypeView& type) {
    for (TypeView step = type; step;) {
        if (step.json().value("effective_volatile", false) || step.json().value("effective_restrict", false)) {
            return true;
        }

        const TypeView semantic = step.semantic();
        TypeView next = semantic.pointee();

        if (!next) {
            next = semantic.referee();
        }

        if (!next) {
            next = semantic.element();
        }

        step = next;
    }

    return false;
}

TypeView SwigPlan::sharedPointee(const TypeView& type) const {
    const TypeView semantic = type.semantic();

    if (semantic.kind() != "record" ||
        swigTextFact(semantic.json(), "qualified") != SwigPolicy::get().sharedPointerFamily()) {
        return {};
    }

    const std::vector<TypeView> arguments = semantic.children();

    if (arguments.size() != 1) {
        return {};
    }

    const TypeView pointee = arguments.front().semantic();
    const DeclarationView record = pointee.declaration();

    if (pointee.kind() != "record" || !record || record.primaryTemplate() || record.qualifiedName().empty() ||
        !Description::scopeRecordIdOf(record.json()).empty()) {
        return {};
    }

    const auto facts = record.json().find("facts");

    if (facts == record.json().end() || !facts->is_object()) {
        return {};
    }

    const Json& destructor = facts->at("special_members").at("destructor");

    if (destructor.at("exists") != true || destructor.at("deleted") != false ||
        destructor.at("access") != "public" || destructor.at("resolution") != "success" ||
        destructor.at("noexcept") != true) {
        return {};
    }

    return arguments.front();
}

bool SwigPlan::hasMutableSurface(const DeclarationView& record) const {
    for (const DeclarationView& method : record.methods()) {
        const Json& entry = method.json();

        if (method.access() == "public" && _description.isMarked(entry) &&
            entry.at("static") == false && entry.at("const") == false) {
            return true;
        }
    }

    const Json facts = record.json().value("facts", Json());
    const bool dependencyFields = !_description.isMarked(record.json()) && facts.is_object() &&
        facts.at("standard_layout") == true;

    for (const DeclarationView& field : record.fields()) {
        if (field.access() == "public" && field.json().at("static") == false && !field.type().isConst() &&
            (dependencyFields || _description.isMarked(field.json()))) {
            return true;
        }
    }

    return false;
}

std::string_view SwigPlan::recordOmission(const DeclarationView& declaration) const {
    const Json& entry = declaration.json();
    const std::string tag(swigTextFact(entry, "tag"));
    const bool parameterized = declaration.kind() == "class_template";

    if ((tag != "class" && tag != "struct") || (!parameterized && !entry.value("complete", false)) ||
        !declaration.specializationKind().empty() || swigIsPresent(entry, "template")) {
        return "only concrete class and struct definitions are supported";
    }

    if (!parameterized && !entry.value("facts", Json()).is_object()) {
        return "record lifetime facts are unavailable";
    }

    if (!CodeText::isCIdentifier(declaration.name())) {
        return "anonymous record declarations are unsupported";
    }

    return {};
}

std::optional<std::string> SwigPlan::typeDeclaration(const TypeView& type, const std::string& declarator,
                                                     bool strings, bool callbackInput) const {
    const TypeView semantic = type.semantic();

    if (!semantic) {
        return std::nullopt;
    }

    if (semantic.kind() == "record") {
        const TypeView pointee = sharedPointee(semantic);

        if (pointee) {
            std::string spelling;

            if (type.isConst()) {
                spelling = "const ";
            }

            spelling += SwigPolicy::get().sharedPointerFamily();
            spelling += '<';

            if (pointee.isConst()) {
                spelling += "const ";
            }

            spelling += pointee.semantic().declaration().qualifiedName();
            return spelling + "> " + declarator;
        }

        if (const auto callback = SwigPolicy::get().cCallback(semantic)) {
            if (callbackInput) {
                return *callback + " " + declarator;
            }

            return std::nullopt;
        }

        const auto callback = SwigPolicy::get().callback(semantic);

        if (callback) {
            if (callbackInput) {
                return *callback + " " + declarator;
            }

            return std::nullopt;
        }
    }

    if (strings) {
        const TypeView referee = type.referee();
        TypeView aliasType = type;

        if (semantic.kind() == "lvalue_reference" && referee.isConst()) {
            aliasType = referee;
        }

        if (const auto alias = SwigPolicy::get().registeredAlias(aliasType)) {
            std::string spelling = alias->canonical;

            if (referee) {
                spelling = "const " + spelling + '&';
            }

            if (!referee && type.isConst()) {
                spelling = "const " + spelling;
            }

            return spelling + " " + declarator;
        }
    }

    if (semantic.kind() == "lvalue_reference" || semantic.kind() == "rvalue_reference" ||
        semantic.kind() == "pointer" || semantic.kind() == "array" || semantic.kind() == "record" ||
        semantic.kind() == "enum") {
        if (const auto dependent = dependentSpelling(type)) {
            return *dependent + " " + declarator;
        }

        const TypeView referee = semantic.referee();

        if (referee && referee.semantic().kind() == "record" && referee.semantic().declaration().primaryTemplate()) {
            const auto exact = _speller.spellExact(Description::withLocalQualifiers(referee.semantic().json(), referee.json()));

            if (exact) {
                if (semantic.kind() == "lvalue_reference") {
                    return *exact + "& " + declarator;
                }

                return *exact + "&& " + declarator;
            }
        }

        return _speller.spellDeclaration(Description::withLocalQualifiers(semantic.json(), type.json()), declarator);
    } else if (semantic.kind() == "template_parameter") {
        if (const auto dependent = dependentSpelling(type)) {
            return *dependent + " " + declarator;
        }

        return std::nullopt;
    } else if (semantic.kind() != "builtin") {
        return std::nullopt;
    }

    Json resolved = semantic.json();
    resolved["const"] = type.isConst();
    return _speller.spellDeclaration(resolved, declarator);
}

bool SwigPlan::usableSpecialMember(const DeclarationView& record, const char* member) {
    const auto facts = record.json().find("facts");

    if (facts == record.json().end() || !facts->is_object()) {
        return false;
    }

    const Json& operation = facts->at("special_members").at(member);
    return operation.at("exists") == true && operation.at("deleted") == false && operation.at("access") == "public" &&
           operation.at("resolution") == "success";
}

std::string_view SwigPlan::annotationString(const Json& operand) {
    const auto value = operand.find("value");

    if (value == operand.end() || !value->is_object() || swigTextFact(*value, "kind") != "string") {
        return {};
    }

    return swigTextFact(*value, "value");
}

DeclarationView SwigPlan::borrowedObjectArgument(const DeclarationView& callable, std::string_view site) {
    for (const DeclarationView& parameter : callable.parameters()) {
        if (parameter.name() != site) {
            continue;
        }

        const TypeView type = parameter.type().semantic();
        TypeView object = type.pointee();

        if (type.kind() == "lvalue_reference") {
            object = type.referee();
        }

        const DeclarationView record = object.semantic().declaration();

        if (object.semantic().kind() == "record" && record && record.kind() == "record" && !record.primaryTemplate() &&
            record.json().value("complete", false)) {
            return record;
        }

        return {};
    }

    return {};
}

bool SwigPlan::resolvesConstructor(const Json& entry, size_t arity) {
    const auto calls = entry.find("direct_calls");
    return calls != entry.end() && calls->is_array() && std::ranges::any_of(*calls, [&](const Json& call) {
        return call.at("arity") == arity && call.at("state") == "resolved";
    });
}

std::optional<std::string> SwigPlan::specializationSpelling(const TypeView& type) const {
    Json base = type.json();

    for (const std::string_view qualifier : {"const", "volatile", "restrict",
                                             "effective_const", "effective_volatile", "effective_restrict"}) {
        base[qualifier] = false;
    }

    return _speller.spellExact(base);
}

SwigDirectorReturn SwigPlan::directorReturnKind(const SwigCrossing& crossing) const {
    switch (crossing.form) {
    case SwigForm::Void:
        return SwigDirectorReturn::Void;
    case SwigForm::Builtin:
    case SwigForm::StringAlias:
        return SwigDirectorReturn::Scalar;
    case SwigForm::Record:
    case SwigForm::CountedRecord:
        return SwigDirectorReturn::Value;
    default:
        return SwigDirectorReturn::Unsupported;
    }
}

const SwigPlan::Row* SwigPlan::row(SwigForm form, std::string_view family, SwigSite site) const {
    const auto found = _rows.find(std::make_tuple(form, std::string(family), site));

    if (found == _rows.end()) {
        return nullptr;
    }

    return &found->second;
}

// An element row names its container family, or none for every family.
const SwigPlan::Row* SwigPlan::elementRow(SwigForm form, std::string_view family) const {
    if (const Row* found = row(form, family, SwigSite::Element)) {
        return found;
    }

    return row(form, {}, SwigSite::Element);
}

SwigCrossing SwigPlan::cross(const TypeView& type, SwigSite site) const {
    const Shape shape = shapeOf(type, site);
    SwigCrossing crossing;
    crossing.form = shape.form;
    crossing.handle = shape.handle;
    crossing.element = shape.element;
    std::string reason = shape.reason;
    const Row* found = nullptr;

    if (reason.empty() && shape.lookup == SwigSite::Element && shape.family.empty()) {
        found = elementRow(shape.form, {});

        for (auto entry = _rows.begin(); found == nullptr && entry != _rows.end(); ++entry) {
            if (std::get<0>(entry->first) == shape.form && std::get<2>(entry->first) == SwigSite::Element) {
                found = &entry->second;
            }
        }
    } else if (reason.empty()) {
        found = row(shape.form, shape.family, shape.lookup);
    }

    if (reason.empty() && found == nullptr) {
        reason = std::format("{} has no {} crossing", formName(shape.form), siteName(site));
    }

    for (size_t host = 0; host < crossing.hosts.size(); ++host) {
        if (found != nullptr) {
            crossing.hosts[host].storage = found->storage[host];
        } else {
            crossing.hosts[host].reason = reason;
        }
    }

    if (found != nullptr) {
        spell(crossing, type, shape);
    }

    return crossing;
}

SwigPlan::Shape SwigPlan::shapeOf(const TypeView& type, SwigSite site) const {
    const TypeView semantic = type.semantic();
    Shape shape;
    shape.lookup = site;
    shape.object = type;

    if (!semantic || qualifiedAlongPath(type)) {
        shape.reason = "volatile or restrict qualification";
        return shape;
    }

    const std::string_view kind = semantic.kind();

    if (kind == "builtin") {
        return builtinShape(type, site);
    }

    if (kind == "enum") {
        if (_blockedEnums->contains(semantic.id())) {
            std::string qualified(semantic.declaration().qualifiedName());

            if (qualified.empty()) {
                qualified = swigTextFact(semantic.json(), "unqualified_canonical");
            }

            shape.reason = std::format("enum '{}' has no host enum", qualified);
            return shape;
        }

        shape.form = SwigForm::Enum;

        if (SwigPolicy::get().isByteEnum(swigTextFact(semantic.json(), "qualified"))) {
            shape.form = SwigForm::ByteEnum;
        }

        return shape;
    }

    if (kind == "record") {
        return recordShape(type, site);
    }

    if (kind == "pointer" || kind == "lvalue_reference" || kind == "rvalue_reference") {
        return indirectionShape(semantic, site);
    }

    if (kind == "array") {
        return arrayShape(semantic, site);
    }

    if (kind == "template_parameter") {
        shape.form = SwigForm::TemplateParameter;
        return shape;
    }

    shape.reason = std::format("type kind '{}'", kind);
    return shape;
}

SwigPlan::Shape SwigPlan::builtinShape(const TypeView& type, SwigSite site) const {
    const std::string name(swigTextFact(type.semantic().json(), "name"));
    Shape shape;
    shape.lookup = site;
    shape.object = type;

    if (!supportedBuiltins().contains(name) ||
        (name == "void" && site != SwigSite::Result && site != SwigSite::DirectorResult)) {
        shape.reason = std::format("builtin type '{}'", name);
        return shape;
    }

    shape.form = SwigForm::Builtin;

    if (name == "void") {
        shape.form = SwigForm::Void;
    }

    return shape;
}

SwigPlan::Shape SwigPlan::recordShape(const TypeView& type, SwigSite site) const {
    const TypeView semantic = type.semantic();
    Shape shape;
    shape.lookup = site;
    shape.object = type;

    if (const auto alias = SwigPolicy::get().registeredAlias(type)) {
        shape.form = namedValue<SwigForm>(FORM_NAMES, alias->kind);
        return shape;
    }

    const std::string qualified(swigTextFact(semantic.json(), "qualified"));

    if (SwigPolicy::get().cCallback(semantic) || SwigPolicy::get().isHostCallback(semantic)) {
        shape.form = SwigForm::Callback;
        shape.handle = true;

        if (site != SwigSite::Parameter) {
            shape.reason = "callback outside a parameter";
        }

        return shape;
    }

    if (qualified == SwigPolicy::get().sharedPointerFamily()) {
        const TypeView pointee = sharedPointee(semantic);
        shape.form = SwigForm::SharedPointer;
        shape.handle = true;

        if (pointee) {
            const std::string_view pointeeId = pointee.semantic().id();

            if (_sharedProxies->contains(pointeeId) &&
                !(pointee.isConst() && _blockedConstShared->contains(pointeeId))) {
                return shape;
            }
        }

        std::string pointeeName(swigTextFact(semantic.json(), "unqualified_canonical"));
        const std::vector<TypeView> arguments = semantic.children();

        if (!arguments.empty() && arguments.front().semantic().declaration()) {
            pointeeName = arguments.front().semantic().declaration().qualifiedName();
        }

        shape.reason = std::format("shared pointer to '{}' has no shared proxy", pointeeName);
        return shape;
    }

    const auto family = SwigPolicy::get().containerForm(qualified);

    if (family) {
        Shape container = containerShape(semantic, namedValue<SwigForm>(FORM_NAMES, *family));
        container.lookup = site;
        container.object = type;
        return container;
    }

    return templateShape(type, site);
}

SwigPlan::Shape SwigPlan::containerShape(const TypeView& semantic, SwigForm form) const {
    Shape shape;
    shape.form = form;
    const std::vector<TypeView> elements = semantic.children();

    if (elements.empty()) {
        shape.reason = "container element has no host representation";
        return shape;
    }

    shape.element = elements.front();

    if (form == SwigForm::Span) {
        const TypeView scalar = shape.element.semantic();
        bool bulk = scalar.kind() == "builtin" &&
            SwigPolicy::get().isBulkScalar(swigTextFact(scalar.json(), "name"));

        if (scalar.kind() == "enum" && SwigPolicy::get().isByteEnum(swigTextFact(scalar.json(), "qualified"))) {
            bulk = true;
        }

        if (!bulk) {
            shape.reason = "container element has no host representation";
        }

        return shape;
    }

    const Shape element = shapeOf(shape.element, SwigSite::Element);

    if (!admitsElement(element, form) || !elementCopyable(shape.element, element.form, form)) {
        shape.reason = "container element has no host representation";
    }

    return shape;
}

SwigPlan::Shape SwigPlan::templateShape(const TypeView& type, SwigSite site) const {
    const TypeView semantic = type.semantic();
    const DeclarationView record = semantic.declaration();
    Shape shape;
    shape.lookup = site;
    shape.object = type;
    shape.form = SwigForm::Record;

    if (record && record.primaryTemplate()) {
        const std::vector<TypeView> arguments = semantic.children();

        if (isAdoptTemplate(record.primaryTemplate()) && arguments.size() == 1) {
            const DeclarationView pointed = arguments.front().semantic().declaration();

            if (pointed && _counted->contains(pointed.id()) && _proxies->contains(pointed.id())) {
                shape.form = SwigForm::AdoptReference;
                shape.handle = true;
                return shape;
            }
        }

        if (_proxies->contains(record.id()) && site != SwigSite::Base) {
            return shape;
        }

        std::string spelling(swigTextFact(semantic.json(), "unqualified_canonical"));

        if (const auto exact = specializationSpelling(semantic)) {
            spelling = *exact;
        }

        shape.reason = std::format("template specialization '{}' has no host proxy", spelling);
        return shape;
    }

    if (record && _proxies->contains(record.id())) {
        if (_counted->contains(record.id())) {
            shape.form = SwigForm::CountedRecord;
        }

        return shape;
    }

    std::string recordName(swigTextFact(semantic.json(), "qualified"));

    if (record) {
        recordName = record.qualifiedName();
    }

    shape.reason = std::format("record '{}' has no host proxy", recordName);
    return shape;
}

SwigPlan::Shape SwigPlan::indirectionShape(const TypeView& semantic, SwigSite site) const {
    const std::string_view kind = semantic.kind();
    TypeView object = semantic.pointee();

    if (kind != "pointer") {
        object = semantic.referee();
    }

    const TypeView target = object.semantic();
    const std::string_view targetKind = target.kind();
    const bool constReference = kind == "lvalue_reference" && object.isConst();
    Shape shape;
    shape.lookup = site;
    shape.object = object;
    shape.family = "Reference";

    if (kind == "pointer") {
        shape.family = "Pointer";
    }

    if (!target) {
        shape.reason = std::format("type kind '{}'", kind);
        return shape;
    }

    if (targetKind == "builtin") {
        const std::string name(swigTextFact(target.json(), "name"));

        if (kind == "pointer" && name == "char" && object.isConst()) {
            shape.form = SwigForm::BorrowedString;
            shape.family.clear();
            shape.handle = true;
        } else if (kind == "pointer" && name == "char") {
            shape.reason = "pointer to a builtin";
        } else if (kind == "pointer" && name == "void") {
            shape.form = SwigForm::Void;
        } else if (constReference && name != "void") {
            shape = shapeOf(object, SwigSite::Element);
        } else {
            shape.reason = "indirection to a value type";
        }

        return shape;
    }

    const bool alias = SwigPolicy::get().registeredAlias(object).has_value();

    if (targetKind == "enum" && constReference) {
        return shapeOf(object, SwigSite::Element);
    }

    if (targetKind == "enum" || (targetKind == "record" && alias && !constReference)) {
        shape.reason = "indirection to a value type";
        return shape;
    }

    if (targetKind == "record" && alias) {
        return shapeOf(object, site);
    }

    if (targetKind == "record" &&
        swigTextFact(target.json(), "qualified") == SwigPolicy::get().sharedPointerFamily()) {
        if (constReference) {
            return shapeOf(object, SwigSite::Element);
        }

        shape.reason = "indirection to a shared pointer";
        return shape;
    }

    if (targetKind == "template_parameter") {
        shape.form = SwigForm::TemplateParameter;

        if (constReference) {
            shape.family = "ConstReference";
        }

        return shape;
    }

    if (targetKind == "record") {
        return recordTargetShape(semantic, object, site);
    }

    shape.reason = std::format("indirection to a {}", targetKind);
    return shape;
}

SwigPlan::Shape SwigPlan::recordTargetShape(const TypeView& semantic, const TypeView& object, SwigSite site) const {
    Shape shape = shapeOf(object, SwigSite::Element);
    shape.lookup = site;

    if (!shape.reason.empty() || shape.form == SwigForm::SharedPointer || shape.form == SwigForm::AdoptReference) {
        return shape;
    }

    const TypeView target = object.semantic();
    const bool container = SwigPolicy::get().isContainer(swigTextFact(target.json(), "qualified"));
    const bool constReference = semantic.kind() == "lvalue_reference" && object.isConst();
    bool copy = container && shape.form != SwigForm::Span;

    if (!container && target.declaration()) {
        copy = copyable(target.declaration(), SwigSite::Parameter);
    }

    shape.family = "Reference";

    if (semantic.kind() == "pointer") {
        shape.family = "Pointer";
        shape.handle = true;
    } else if (constReference && copy && (site == SwigSite::Parameter || site == SwigSite::Result)) {
        shape.family = "ConstReference";
    }

    return shape;
}

SwigPlan::Shape SwigPlan::arrayShape(const TypeView& semantic, SwigSite site) const {
    Shape shape;
    shape.lookup = site;
    shape.object = semantic;
    shape.form = SwigForm::Array;

    if (site != SwigSite::Field) {
        shape.reason = "type kind 'array'";
        return shape;
    }

    const auto extent = semantic.json().find("extent");

    if (extent == semantic.json().end() || extent->is_null()) {
        shape.reason = "flexible array member";
        return shape;
    }

    shape.element = semantic.element();
    const Shape element = shapeOf(shape.element, SwigSite::Element);
    const Row* found = nullptr;

    if (element.reason.empty() && element.family.empty()) {
        found = elementRow(element.form, formName(SwigForm::Array));
    } else if (element.reason.empty()) {
        found = row(element.form, element.family, SwigSite::Element);
    }

    const bool copied = found != nullptr && std::ranges::all_of(found->storage, [](SwigStorage storage) {
        return storage == SwigStorage::Copy;
    });

    if (!extent->is_number_integer() || !copied) {
        shape.reason = "array element has no host representation";
    }

    return shape;
}

bool SwigPlan::admitsElement(const Shape& element, SwigForm container) const {
    if (!element.reason.empty()) {
        return false;
    }

    const Row* found = row(element.form, element.family, SwigSite::Element);

    if (element.family.empty()) {
        found = elementRow(element.form, formName(container));
    }

    if (found == nullptr) {
        return false;
    }

    return std::ranges::any_of(found->storage, [](SwigStorage storage) {
        return storage == SwigStorage::Copy || storage == SwigStorage::Shared || storage == SwigStorage::Counted;
    });
}

bool SwigPlan::elementCopyable(const TypeView& element, SwigForm elementForm, SwigForm container) const {
    if (elementForm == SwigForm::StringAlias || (container == SwigForm::Optional && elementForm == SwigForm::TimePoint)) {
        return true;
    }

    const TypeView semantic = element.semantic();

    if (semantic.kind() == "enum") {
        return true;
    }

    if (semantic.kind() == "builtin") {
        const std::string_view name = swigTextFact(semantic.json(), "name");
        return name == "bool" || SwigPolicy::get().isBulkScalar(name);
    }

    const DeclarationView record = semantic.declaration();

    if (semantic.kind() != "record" || !record) {
        return false;
    }

    return copyable(record, SwigSite::Element);
}

// SWIG's native by-value element shims default-construct output storage and assign copied input boxes.
bool SwigPlan::copyable(const DeclarationView& record, SwigSite site) const {
    const auto facts = record.json().find("facts");

    if (facts == record.json().end() || !facts->is_object() || facts->value("abstract", true)) {
        return false;
    }

    if (site != SwigSite::Element) {
        return usableSpecialMember(record, "copy_constructor");
    }

    for (const char* member : {"default_constructor", "copy_constructor", "copy_assignment", "destructor"}) {
        if (!usableSpecialMember(record, member)) {
            return false;
        }
    }

    return facts->at("special_members").at("destructor").at("noexcept") == true;
}

void SwigPlan::spell(SwigCrossing& crossing, const TypeView& type, const Shape& shape) const {
    const TypeView object = shape.object.semantic();

    switch (shape.form) {
    case SwigForm::Builtin:
    case SwigForm::Void:
    case SwigForm::TemplateParameter:
        crossing.spelling = swigTextFact(object.json(), "name");

        if (shape.form == SwigForm::Void && shape.family == "Pointer") {
            crossing.spelling += "*";
        }

        break;
    case SwigForm::BorrowedString:
    case SwigForm::StringAlias:
    case SwigForm::Duration:
    case SwigForm::TimePoint:
        crossing.spelling = "const char*";

        if (const auto alias = SwigPolicy::get().registeredAlias(shape.object)) {
            crossing.spelling = alias->canonical;
        }

        break;
    case SwigForm::Enum:
    case SwigForm::ByteEnum:
        crossing.spelling = swigTextFact(object.json(), "qualified");

        if (const auto exact = _speller.spellExact(object.json())) {
            crossing.spelling = withoutQualifiers(*exact);
        }

        break;
    case SwigForm::Callback:
        crossing.spelling = SwigPolicy::get().cCallback(object).value_or(std::string());

        if (crossing.spelling.empty()) {
            crossing.spelling = SwigPolicy::get().callback(object).value_or(std::string());
        }

        break;
    case SwigForm::Array:
        if (!object.json().contains("extent")) {
            crossing.spelling = recordSpelling(object.json());
        }

        break;
    default:
        crossing.spelling = recordSpelling(object.json());
        break;
    }

    if (crossing.element) {
        describeElement(crossing, shape);
    }

    if (shape.form == SwigForm::Array && type.semantic().kind() == "array" && !crossing.elementSpelling.empty()) {
        const std::string family = SwigPolicy::get().containerFamily(formName(SwigForm::Array)).value_or("");

        crossing.spelling = std::format("{}< {}, {} >", family, crossing.elementSpelling,
                                        type.semantic().json().at("extent").dump());
    }
}

// A7: one element spelling per form; std::byte keeps one host form in spans and optionals alike (A9).
void SwigPlan::describeElement(SwigCrossing& crossing, const Shape& shape) const {
    const TypeView scalar = crossing.element.semantic();
    const bool hostScalar = shape.form == SwigForm::Optional || shape.form == SwigForm::Span;

    if (scalar.kind() == "builtin") {
        const std::string name(swigTextFact(scalar.json(), "name"));
        bool packed = SwigPolicy::get().isBulkScalar(name);

        if (name == "bool" && shape.form == SwigForm::Optional) {
            packed = true;
        }

        const auto csharp = SwigHostNames::csharpBuiltin(name, _longSize);

        if (!packed || !csharp) {
            return;
        }

        crossing.elementSpelling = name;

        if (const auto spelled = _speller.spellExact(crossing.element.json())) {
            crossing.elementSpelling = withoutQualifiers(*spelled);
        }

        if (hostScalar) {
            crossing.csharpElement = std::string(*csharp);
        }

        return;
    }

    const std::string_view qualified = swigTextFact(scalar.json(), "qualified");

    if (scalar.kind() == "enum" && SwigPolicy::get().isByteEnum(qualified)) {
        crossing.elementSpelling = qualified;

        if (hostScalar) {
            crossing.csharpElement = "byte";
        }

        return;
    }

    if (shape.form == SwigForm::Span) {
        return;
    }

    if (const auto alias = SwigPolicy::get().registeredAlias(crossing.element)) {
        crossing.elementSpelling = alias->canonical;
        return;
    }

    std::optional<std::string> spelled;

    if (scalar.kind() == "record") {
        spelled = _speller.spelledRecordOf(scalar.json());
    } else {
        spelled = _speller.spellExact(scalar.json());
    }

    if (spelled) {
        crossing.elementSpelling = withoutQualifiers(*spelled);
    }
}

std::string SwigPlan::recordSpelling(const Json& record) const {
    if (!record.contains("qualified") || !record.at("qualified").is_string()) {
        return std::string();
    }

    const auto spelled = _speller.spelledRecordOf(record);

    if (!spelled) {
        return std::string();
    }

    return withoutQualifiers(*spelled);
}

std::string SwigPlan::annotationRole(const Json& operand) const {
    const auto value = operand.find("value");

    if (value == operand.end() || !value->is_object() || swigTextFact(*value, "kind") != "decl") {
        return {};
    }

    return _run.annotations->roleOf(swigTextFact(*value, "id"));
}

bool SwigPlan::hasLifetimePurpose(const DeclarationView& method, std::string_view purpose) const {
    const auto source = method.json().find("annotations");

    if (source == method.json().end() || !source->is_array()) {
        return false;
    }

    const std::string role = "C.Purpose." + std::string(purpose);

    for (const Json& annotation : *source) {
        const auto arguments = annotation.find("args");

        if (arguments == annotation.end() || !arguments->is_array() || arguments->empty()) {
            continue;
        }

        if (annotationRole(arguments->front()) == role) {
            return true;
        }
    }

    return false;
}

bool SwigPlan::isAdoptTemplate(const DeclarationView& declaration) const {
    return declaration && _adoptTemplates->contains(declaration.id());
}

std::optional<Omission> SwigPlan::ownershipOmission(const DeclarationView& callable) const {
    const auto source = callable.json().find("annotations");

    if (source == callable.json().end() || !source->is_array()) {
        return std::nullopt;
    }

    size_t operand = 0;

    for (const Json& annotation : *source) {
        const auto raw = annotation.find("args");

        if (raw == annotation.end() || !raw->is_array() || !std::ranges::any_of(*raw, [&](const Json& value) {
                const std::string role = annotationRole(value);
                return role == "C.Purpose.Adopt" || role == "C.UseSite.lifetime" ||
                       role == "C.UseSite.lifetime_store" || role == "C.UseSite.lifetime_release";
            })) {
            continue;
        }

        const Json completed = _run.annotations->bindingMarker(annotation);
        const Json& operands = completed.at("args");

        for (size_t index = 0; index < operands.size(); ++index) {
            if (annotationRole(operands[index]) == "C.Purpose.Adopt") {
                return Omission{operand + index,
                                "native ownership transfer needs a SWIG argument policy that disowns the caller"};
            }
        }

        operand += operands.size();
    }

    return std::nullopt;
}

bool SwigPlan::hasLifetimeStoreGroup(const DeclarationView& receiver, std::string_view group) const {
    for (const DeclarationView& method : receiver.methods()) {
        const auto source = method.json().find("annotations");

        if (source == method.json().end() || !source->is_array()) {
            continue;
        }

        const bool markedStore = std::ranges::any_of(*source, [&](const Json& annotation) {
            const auto raw = annotation.find("args");

            return raw != annotation.end() && raw->is_array() &&
                   std::ranges::any_of(*raw, [&](const Json& value) {
                       return annotationRole(value) == "C.UseSite.lifetime_store";
                   });
        });

        if (!markedStore) {
            continue;
        }

        const LifetimeEdges candidate = lifetimeEdges(method);

        if (!candidate.omission && std::ranges::any_of(candidate.edges, [&](const LifetimeEdge& edge) {
                return (edge.mode == LifetimeMode::Append || edge.mode == LifetimeMode::Replace) &&
                       edge.group == group;
            })) {
            return true;
        }
    }

    for (const DeclarationView& base : receiver.bases()) {
        if (hasLifetimeStoreGroup(base, group)) {
            return true;
        }
    }

    return false;
}

std::optional<SwigPlan::GroupDirective> SwigPlan::groupedLifetimeDirective(const DeclarationView& callable,
                                                                          const Json& operands, size_t index,
                                                                          size_t operand, LifetimeEdges& lifetime) const {
    const bool store = annotationRole(operands[index]) == "C.UseSite.lifetime_store";
    size_t required = 2;

    if (store) {
        required = 4;
    }

    if (operands.size() - index < required) {
        lifetime.omission = Omission{operand + index, "native lifetime group sites could not be determined"};
        return std::nullopt;
    }

    if (callable.kind() != "method" || callable.json().value("static", false) ||
        !Description::isVoid(callable.returnType().json())) {
        lifetime.omission = Omission{operand + index, "native lifetime groups require an instance void method"};
        return std::nullopt;
    }

    GroupDirective directive;
    directive.group = std::string(annotationString(operands[index + 1]));
    directive.operand = operand + index;

    if (!CodeText::isCIdentifier(directive.group)) {
        lifetime.omission = Omission{operand + index, "native lifetime group name must be a C identifier"};
        return std::nullopt;
    }

    if (store) {
        const std::string_view mode = annotationString(operands[index + 2]);
        directive.parameter = std::string(annotationString(operands[index + 3]));

        if (mode == "append") {
            directive.mode = LifetimeMode::Append;
        } else if (mode == "replace") {
            directive.mode = LifetimeMode::Replace;
        } else {
            lifetime.omission = Omission{operand + index, "native lifetime store mode must be 'append' or 'replace'"};
            return std::nullopt;
        }
    } else {
        directive.mode = LifetimeMode::Clear;
    }

    return directive;
}

void SwigPlan::appendLifetimeEdge(const DeclarationView& callable, const Json& operands, size_t index, size_t operand,
                                  LifetimeEdges& lifetime) const {
    if (operands.size() - index < 3) {
        lifetime.omission = Omission{operand + index, "native lifetime sites could not be determined"};
        return;
    }

    const std::string_view dependent = annotationString(operands[index + 1]);
    const std::string_view kept = annotationString(operands[index + 2]);
    const bool receiver = callable.owner() && callable.json().at("static") == false;

    if (receiver && dependent == "return" && kept == "this" &&
        !Description::isVoid(callable.returnType().json())) {
        const DeclarationView owner = callable.owner();
        const auto& [retain, release] = lifetimeMethods(owner);
        lifetime.edges.push_back(LifetimeEdge{true, owner, std::string(kept), retain, release});
        return;
    }

    const bool voidSurface = callable.kind() == "constructor" || Description::isVoid(callable.returnType().json());

    if (receiver && dependent == "this" && voidSurface) {
        DeclarationView keptRecord = borrowedObjectArgument(callable, kept);

        if (!keptRecord) {
            for (const DeclarationView& parameter : callable.parameters()) {
                if (parameter.name() != kept) {
                    continue;
                }

                const TypeView type = parameter.type().semantic();
                TypeView pointee = sharedPointee(type);

                if (!pointee && type.kind() == "record") {
                    const DeclarationView specialization = type.declaration();

                    if (specialization && isAdoptTemplate(specialization.primaryTemplate()) &&
                        type.children().size() == 1) {
                        pointee = type.children().front();
                    }
                }

                const DeclarationView candidate = pointee.semantic().declaration();

                if (pointee.semantic().kind() == "record" && candidate && candidate.kind() == "record" &&
                    !candidate.primaryTemplate() && candidate.json().value("complete", false)) {
                    keptRecord = candidate;
                }

                break;
            }
        }

        if (keptRecord) {
            const auto& [retain, release] = lifetimeMethods(keptRecord);
            lifetime.edges.push_back(LifetimeEdge{false, keptRecord, std::string(kept), retain, release});
            return;
        }
    }

    lifetime.omission = Omission{
        operand + index, std::format("native lifetime from '{}' to '{}' needs a SWIG lifetime policy", dependent, kept)};
}

void SwigPlan::applyGroupedLifetime(const DeclarationView& callable, const GroupDirective& grouped,
                                    LifetimeEdges& lifetime) const {
    if (grouped.mode == LifetimeMode::Clear) {
        if (!lifetime.edges.empty()) {
            lifetime.omission = Omission{
                grouped.operand, "native lifetime release cannot share a callable with a lifetime edge"};
            return;
        }

        if (!hasLifetimeStoreGroup(callable.owner(), grouped.group)) {
            lifetime.omission = Omission{grouped.operand, "native lifetime release names an unknown store group"};
            return;
        }

        lifetime.edges.push_back(LifetimeEdge{false, {}, {}, {}, {}, LifetimeMode::Clear, grouped.group});
        return;
    }

    if (lifetime.edges.size() != 1 || lifetime.edges.front().fromResult ||
        lifetime.edges.front().parameter != grouped.parameter) {
        lifetime.omission = Omission{
            grouped.operand, "native lifetime store requires a matching lifetime('this', argument) edge"};
        return;
    }

    lifetime.edges.front().mode = grouped.mode;
    lifetime.edges.front().group = grouped.group;
}

SwigPlan::LifetimeEdges SwigPlan::lifetimeEdges(const DeclarationView& callable) const {
    LifetimeEdges lifetime;
    std::optional<GroupDirective> grouped;
    const auto source = callable.json().find("annotations");
    static const Json sNoAnnotations = Json::array();
    const Json* annotations = &sNoAnnotations;

    if (source != callable.json().end() && source->is_array()) {
        annotations = &*source;
    }

    size_t operand = 0;

    for (const Json& annotation : *annotations) {
        const auto raw = annotation.find("args");

        if (raw == annotation.end() || !raw->is_array() || !std::ranges::any_of(*raw, [&](const Json& value) {
                const std::string role = annotationRole(value);
                return role == "C.Purpose.Adopt" || role == "C.UseSite.lifetime" ||
                       role == "C.UseSite.lifetime_store" || role == "C.UseSite.lifetime_release" ||
                       role == "C.UseSite.nullable";
            })) {
            continue;
        }

        // Operand positions must match ownershipOmission, which does not count nullable-only annotations.
        const bool ownershipRoles = std::ranges::any_of(*raw, [&](const Json& value) {
            const std::string role = annotationRole(value);
            return role == "C.Purpose.Adopt" || role == "C.UseSite.lifetime" ||
                   role == "C.UseSite.lifetime_store" || role == "C.UseSite.lifetime_release";
        });
        const Json completed = _run.annotations->bindingMarker(annotation);
        const Json& operands = completed.at("args");

        for (size_t index = 0; index < operands.size(); ++index) {
            const std::string role = annotationRole(operands[index]);

            if (role == "C.UseSite.nullable" && index + 1 < operands.size()) {
                lifetime.nullable.try_emplace(std::string(annotationString(operands[index + 1])),
                                              annotation.value("location", Json()));
                continue;
            }

            if (role == "C.UseSite.lifetime_store" || role == "C.UseSite.lifetime_release") {
                if (grouped) {
                    lifetime.omission = Omission{operand + index, "native lifetime group sites could not be determined"};
                    return lifetime;
                }

                grouped = groupedLifetimeDirective(callable, operands, index, operand, lifetime);

                if (lifetime.omission) {
                    return lifetime;
                }

                continue;
            }

            if (role != "C.UseSite.lifetime") {
                continue;
            }

            appendLifetimeEdge(callable, operands, index, operand, lifetime);

            if (lifetime.omission) {
                return lifetime;
            }
        }

        if (ownershipRoles) {
            operand += operands.size();
        }
    }

    if (grouped) {
        applyGroupedLifetime(callable, *grouped, lifetime);

        if (lifetime.omission) {
            return lifetime;
        }
    }

    inheritLifetimeEdges(callable, operand, lifetime);

    if (!lifetime.omission && lifetime.edges.size() != 1 &&
        std::ranges::any_of(lifetime.edges, [](const LifetimeEdge& edge) {
            return edge.mode != LifetimeMode::Hold;
        })) {
        lifetime.omission =
            Omission{operand, "grouped native lifetime cannot share a callable with another lifetime edge"};
    }

    return lifetime;
}

void SwigPlan::inheritLifetimeEdges(const DeclarationView& callable, size_t operand, LifetimeEdges& lifetime) const {
    const auto overrides = callable.json().find("overrides");

    if (overrides == callable.json().end() || !overrides->is_array()) {
        return;
    }

    const std::vector<DeclarationView> parameters = callable.parameters();

    for (const Json& overriddenId : *overrides) {
        if (!overriddenId.is_string()) {
            continue;
        }

        const DeclarationView overridden = _description.declaration(overriddenId.get_ref<const std::string&>());

        if (!overridden) {
            continue;
        }

        const std::vector<DeclarationView> overriddenParameters = overridden.parameters();
        const LifetimeEdges inherited = lifetimeEdges(overridden);

        if (inherited.omission) {
            lifetime.omission = Omission{operand, inherited.omission->reason};
            return;
        }

        for (const LifetimeEdge& edge : inherited.edges) {
            LifetimeEdge mapped = edge;

            if (edge.fromResult) {
                mapped.kept = callable.owner();
                const auto& [retain, release] = lifetimeMethods(mapped.kept);
                mapped.retain = retain;
                mapped.release = release;
            } else if (edge.mode != LifetimeMode::Clear) {
                const auto position = std::ranges::find_if(overriddenParameters, [&](const DeclarationView& parameter) {
                    return parameter.name() == edge.parameter;
                });
                const auto index = static_cast<size_t>(position - overriddenParameters.begin());

                if (position == overriddenParameters.end() || index >= parameters.size() ||
                    parameters[index].name().empty()) {
                    lifetime.omission = Omission{operand, "native lifetime sites could not be determined"};
                    return;
                }

                mapped.parameter = parameters[index].name();
            }

            if (std::ranges::none_of(lifetime.edges, [&](const LifetimeEdge& present) {
                    return present.fromResult == mapped.fromResult && present.parameter == mapped.parameter &&
                           present.mode == mapped.mode && present.group == mapped.group;
                })) {
                lifetime.edges.push_back(std::move(mapped));
            }
        }
    }
}

const std::pair<std::string, std::string>& SwigPlan::lifetimeMethods(const DeclarationView& declaration) const {
    const auto cached = _lifetimeMethods.find(std::string(declaration.id()));

    if (cached != _lifetimeMethods.end()) {
        return cached->second;
    }

    std::string retain;
    std::string release;

    for (const DeclarationView& method : declaration.methods()) {
        const bool retains = hasLifetimePurpose(method, "Retain");
        const bool releases = hasLifetimePurpose(method, "Release");

        if (!retains && !releases) {
            continue;
        }

        const auto exception = method.json().find("noexcept");

        if (method.access() != "public" || !method.parameters().empty() || !Description::isVoid(method.returnType().json()) ||
            exception == method.json().end() || !exception->is_object() || exception->at("nothrow") != true) {
            report(method.json().value("location", Json()),
                   std::format("SWIG lifetime method '{}' must be public, take no parameters, return void "
                               "and be noexcept",
                               method.qualifiedName()),
                   true);
            continue;
        }

        if (retains) {
            retain = method.qualifiedName();
        }

        if (releases) {
            release = method.qualifiedName();
        }
    }

    std::pair<std::string, std::string> methods;
    const auto bases = declaration.json().find("bases");

    if (!retain.empty() && !release.empty()) {
        methods = {retain, release};
    } else if (bases != declaration.json().end() && bases->is_array()) {
        for (const DeclarationView& base : declaration.bases()) {
            const bool publicBase = std::ranges::any_of(*bases, [&](const Json& spec) {
                const Json& type = Description::innermostStep(spec.at("type"));
                const auto identity = type.find("id");
                return spec.at("access") == "public" && identity != type.end() && identity->is_string() &&
                       identity->get_ref<const std::string&>() == base.id();
            });

            if (!publicBase) {
                continue;
            }

            const std::pair<std::string, std::string>& inherited = lifetimeMethods(base);

            if (!inherited.second.empty()) {
                methods = inherited;
                break;
            }
        }
    }

    if (methods.second.empty() && !retain.empty()) {
        report(declaration.json().value("location", Json()),
               std::format("'{}' marks a {} method without a {} method", declaration.qualifiedName(), "Retain",
                           "Release"),
               true);
    } else if (methods.second.empty() && !release.empty()) {
        report(declaration.json().value("location", Json()),
               std::format("'{}' marks a {} method without a {} method", declaration.qualifiedName(), "Release",
                           "Retain"),
               true);
    }

    return _lifetimeMethods.emplace(std::string(declaration.id()), std::move(methods)).first->second;
}

std::optional<std::string> SwigPlan::retainOfResult(const TypeView& result) const {
    const TypeView semantic = result.semantic();
    TypeView object = semantic.pointee();

    if (semantic.kind() == "lvalue_reference") {
        object = semantic.referee();
    }

    if (!object || object.semantic().kind() != "record") {
        return std::nullopt;
    }

    const DeclarationView record = object.semantic().declaration();

    if (!record || _sharedProxies->contains(record.id())) {
        return std::nullopt;
    }

    const auto& [retain, release] = lifetimeMethods(record);

    if (release.empty()) {
        return std::nullopt;
    }

    return retain;
}

std::vector<DeclarationView> SwigPlan::convertibleBases(const DeclarationView& record) const {
    std::vector<DeclarationView> bases;
    const auto conversions = record.json().find("base_conversions");

    if (conversions == record.json().end() || !conversions->is_array()) {
        return bases;
    }

    for (const Json& conversion : *conversions) {
        if (conversion.at("accessible") == true && conversion.at("ambiguous") == false) {
            const DeclarationView base = _description.declaration(swigTextFact(conversion, "id"));

            if (base) {
                bases.push_back(base);
            }
        }
    }

    return bases;
}

bool SwigPlan::wantsDirector(const DeclarationView& declaration) const {
    const auto facts = declaration.json().find("facts");

    if (facts == declaration.json().end() || !facts->is_object() || !facts->value("abstract", false) ||
        facts->value("final", false) || facts->at("special_members").at("destructor").at("virtual") != true) {
        return false;
    }

    for (const DeclarationView& base : declaration.bases()) {
        const auto baseFacts = base.json().find("facts");

        if (baseFacts == base.json().end() || baseFacts->value("abstract", false)) {
            return false;
        }
    }

    bool anyPure = false;

    for (const DeclarationView& method : declaration.methods()) {
        if (method.json().at("pure") != true &&
            !(method.json().at("virtual") == true && _description.isMarked(method.json()))) {
            continue;
        }

        if (!_description.isMarked(method.json()) || method.access() != "public" ||
            method.json().at("ref_qualifier") != "none") {
            return false;
        }

        if (ownershipOmission(method) || lifetimeEdges(method).omission) {
            return false;
        }

        const SwigCrossing result = cross(method.returnType(), SwigSite::DirectorResult);

        if (omittedEverywhere(result) || directorReturnKind(result) == SwigDirectorReturn::Unsupported ||
            std::ranges::any_of(method.parameters(), [&](const DeclarationView& parameter) {
                return omittedEverywhere(cross(parameter.type(), SwigSite::Parameter));
            })) {
            return false;
        }

        if (const auto exception = method.json().find("noexcept");
            exception != method.json().end() && exception->is_object() && exception->at("nothrow") == true) {
            return false;
        }

        anyPure = true;
    }

    return anyPure;
}

const SwigBinding& SwigPlan::bind(const DeclarationView& declaration) {
    const std::string identity(declaration.id());
    const auto cached = _bindings.find(identity);

    if (cached != _bindings.end()) {
        return cached->second;
    }

    SwigBinding binding;
    binding.hosts = {true, true, true};

    if (declaration.kind() == "field") {
        bindField(declaration, binding);
        return _bindings.emplace(identity, std::move(binding)).first->second;
    }

    LifetimeEdges lifetime;

    if (const auto reason = declarationOmission(declaration, lifetime)) {
        omit(binding, *reason);
        return _bindings.emplace(identity, std::move(binding)).first->second;
    }

    checkNullable(declaration, lifetime);
    binding.edges = std::move(lifetime.edges);

    if (declaration.kind() != "constructor") {
        bindResult(declaration, binding);
    }

    if (std::ranges::any_of(binding.hosts, [](bool bound) {
            return bound;
        })) {
        bindParameters(declaration, lifetime.nullable, binding);
    }

    return _bindings.emplace(identity, std::move(binding)).first->second;
}

std::optional<std::string> SwigPlan::declarationOmission(const DeclarationView& declaration,
                                                         LifetimeEdges& lifetime) const {
    const Json& entry = declaration.json();
    const bool member = static_cast<bool>(declaration.owner());
    const bool parameterized = member && declaration.owner().kind() == "class_template" &&
        declaration.kind() != "constructor";

    const bool specializedMember = member && !declaration.owner().specializationKind().empty();

    if ((member && declaration.access() != "public") || !CodeText::isCIdentifier(declaration.name()) ||
        (!declaration.specializationKind().empty() && !specializedMember) || swigIsPresent(entry, "template") ||
        swigIsPresent(entry, "friend_owner") || entry.at("semantic_state") != "known" ||
        (!parameterized && entry.at("dependent") == true) || entry.at("deleted") != false ||
        entry.at("variadic") == true || entry.at("consteval") == true || entry.at("volatile") == true ||
        entry.at("ref_qualifier") == "rvalue" || entry.at("calling_convention") != "cdecl") {
        return "unsupported callable declaration";
    }

    if (!member && !swigIsPresent(entry, "cpp_name")) {
        return "internal-linkage callable";
    }

    std::optional<Omission> omission = ownershipOmission(declaration);
    lifetime = lifetimeEdges(declaration);

    if (lifetime.omission && (!omission || lifetime.omission->operand < omission->operand)) {
        omission = lifetime.omission;
    }

    if (omission) {
        return omission->reason;
    }

    const std::vector<DeclarationView> parameters = declaration.parameters();

    if (std::ranges::any_of(parameters, [&](const DeclarationView& parameter) {
            return SwigPolicy::get().isReservedParameter(parameter.name());
        })) {
        return "parameter name is reserved for generated SWIG helpers";
    }

    std::set<std::string> generatedNames;

    for (size_t position = 0; position < parameters.size(); ++position) {
        if (parameters[position].name().empty()) {
            generatedNames.insert(std::format("arg{}", position));
        }
    }

    for (const DeclarationView& parameter : parameters) {
        if (generatedNames.contains(std::string(parameter.name()))) {
            return std::format("a generated parameter name collides with parameter '{}'", parameter.name());
        }
    }

    return std::nullopt;
}

// A6: `nullable` is accepted on every handle site and is an error anywhere else.
void SwigPlan::checkNullable(const DeclarationView& declaration, const LifetimeEdges& lifetime) const {
    for (const auto& [site, location] : lifetime.nullable) {
        TypeView siteType;
        SwigSite kind = SwigSite::Parameter;

        if (site == "return" && declaration.kind() != "constructor") {
            siteType = declaration.returnType();
            kind = SwigSite::Result;
        }

        if (site == declaration.name() && declaration.kind() == "field") {
            siteType = declaration.type();
            kind = SwigSite::Field;
        }

        for (const DeclarationView& parameter : declaration.parameters()) {
            if (parameter.name() == site) {
                siteType = parameter.type();
                kind = SwigSite::Parameter;
            }
        }

        if (siteType && !shapeOf(siteType, kind).handle) {
            report(location, std::format("nullable site '{}' of '{}' is not a pointer", site, declaration.qualifiedName()),
                   true);
        }
    }
}

void SwigPlan::bindResult(const DeclarationView& declaration, SwigBinding& binding) const {
    const TypeView resultType = declaration.returnType();
    const TypeView resultSemantic = resultType.semantic();
    const DeclarationView owner = declaration.owner();
    const DeclarationView resultRecord = resultSemantic.declaration();
    TypeView object = resultSemantic.pointee();

    if (resultSemantic.kind() == "lvalue_reference") {
        object = resultSemantic.referee();
    }

    binding.result = cross(resultType, SwigSite::Result);
    SwigCrossing& result = binding.result;

    if (omittedEverywhere(result)) {
        omit(binding, std::format("the result has no host representation: {}", result.hosts.front().reason));
        return;
    }

    if (resultSemantic.kind() == "record" && resultRecord && resultRecord.json().value("facts", Json()).is_object() &&
        !copyable(resultRecord, SwigSite::Result)) {
        omit(binding, "result type cannot be copied into a host object");
        return;
    }

    // A director's native override must keep the declared reference result.
    bool directorVirtual = false;

    if (owner && owner.kind() == "record" && declaration.json().at("virtual") == true) {
        directorVirtual = wantsDirector(owner);
    }

    const bool constReference = resultSemantic.kind() == "lvalue_reference" && object.isConst();
    binding.copiedResult = constReference && !storedAs(result, SwigStorage::View) && !directorVirtual;
    const bool copied = binding.copiedResult;

    if (!copied && (resultSemantic.kind() == "lvalue_reference" || resultSemantic.kind() == "pointer") &&
        object.isConst() && object.semantic().kind() == "record" && object.semantic().declaration() &&
        hasMutableSurface(object.semantic().declaration())) {
        omit(binding, "a const result of a type with mutable members has no const SWIG proxy");
        return;
    }

    TypeView spelledResult = resultType;
    Json valueObject;

    if (copied) {
        valueObject = object.json();
        valueObject["const"] = false;
        valueObject["effective_const"] = false;
        spelledResult = TypeView(_description, &valueObject);
    }

    if (!typeDeclaration(spelledResult, std::string(declaration.name()), true)) {
        omit(binding, "result type needs an explicit SWIG conversion or ownership policy");
        return;
    }

    const bool fromResult = std::ranges::any_of(binding.edges, [](const LifetimeEdge& edge) {
        return edge.fromResult;
    });

    if ((copied || retainOfResult(resultType)) && fromResult) {
        report(declaration.json().value("location", Json()),
               std::format("'{}': {}", declaration.qualifiedName(), UNUSED_EDGE), false);
        std::erase_if(binding.edges, [](const LifetimeEdge& edge) {
            return edge.fromResult;
        });
    } else if (!copied && !fromResult) {
        std::vector<std::string> unbound;

        for (size_t host = 0; host < result.hosts.size(); ++host) {
            if (result.hosts[host].storage == SwigStorage::View) {
                result.hosts[host] = SwigHostCrossing{SwigStorage::Omitted, std::string(BORROWED_RESULT)};
                binding.hosts[host] = false;
                unbound.emplace_back(HOST_KEYS[host]);
            }
        }

        if (unbound.size() == HOST_KEYS.size()) {
            binding.notes.push_back(Note{std::string(BORROWED_RESULT)});
        } else if (!unbound.empty()) {
            binding.notes.push_back(Note{std::string(BORROWED_RESULT), std::move(unbound)});
        }
    }
}

void SwigPlan::bindParameters(const DeclarationView& declaration, const std::map<std::string, Json>& nullable,
                              SwigBinding& binding) const {
    const Json& entry = declaration.json();
    const bool constructor = declaration.kind() == "constructor";
    const std::vector<DeclarationView> parameters = declaration.parameters();
    size_t arity = 0;

    for (size_t position = 0; position < parameters.size(); ++position) {
        const DeclarationView& parameter = parameters[position];
        std::string parameterName(parameter.name());

        if (parameterName.empty()) {
            parameterName = std::format("arg{}", position);
        }

        SwigCrossing crossing = cross(parameter.type(), SwigSite::Parameter);

        if (omittedEverywhere(crossing)) {
            if (constructor && swigIsPresent(parameter.json(), "default") && resolvesConstructor(entry, arity)) {
                binding.notes.push_back(Note{std::format("parameter '{}' has no host representation and is bound "
                                                         "only through its default", parameterName)});
                break;
            }

            omit(binding, std::format("parameter '{}' has no host representation: {}", parameterName,
                                      crossing.hosts.front().reason));
            return;
        }

        if (!typeDeclaration(parameter.type(), parameterName, true, true)) {
            omit(binding, "parameter type needs an explicit SWIG conversion or ownership policy");
            return;
        }

        if (crossing.handle && !nullable.contains(std::string(parameter.name()))) {
            binding.nonNull.push_back(parameterName);
        }

        binding.operands.push_back(std::move(crossing));
        ++arity;
    }

    const DeclarationView owner = declaration.owner();
    const bool directorConstructor = owner && parameters.empty() && wantsDirector(owner);

    if (constructor && !directorConstructor && !resolvesConstructor(entry, arity)) {
        omit(binding, "the compiler could not verify the exact constructor target");
    }
}

void SwigPlan::bindField(const DeclarationView& field, SwigBinding& binding) const {
    const LifetimeEdges lifetime = lifetimeEdges(field);
    binding.result = cross(field.type(), SwigSite::Field);
    checkNullable(field, lifetime);

    if (const auto reason = fieldOmission(field, binding.result)) {
        omit(binding, *reason);
        return;
    }

    const TypeView fieldSemantic = field.type().semantic();
    const bool staticField = field.json().at("static") == true;
    bool setter = binding.result.handle;

    if (fieldSemantic.kind() == "array") {
        setter = !field.type().isConst() && !fieldSemantic.element().isConst();
    } else if (storedAs(binding.result, SwigStorage::Copy) && fieldSemantic.kind() == "record" &&
               !isAliasForm(binding.result.form) && binding.result.form != SwigForm::Optional && !staticField) {
        setter = !field.type().isConst();

        if (binding.result.form == SwigForm::Record && fieldSemantic.declaration()) {
            setter = setter && usableSpecialMember(fieldSemantic.declaration(), "copy_assignment");
        }
    }

    if (setter && !lifetime.nullable.contains(std::string(field.name()))) {
        binding.nonNull.emplace_back(field.name());
    }
}

std::optional<std::string> SwigPlan::fieldOmission(const DeclarationView& field, const SwigCrossing& crossing) const {
    const DeclarationView owner = field.owner();
    // A template's fields are declared once in its pattern, as plain members, for every specialization.
    const bool parameterized = owner && (owner.kind() == "class_template" || !owner.specializationKind().empty());
    const std::string borrowedReason = "the field borrows native storage and a field carries no lifetime";

    if (!typeDeclaration(field.type(), std::string(field.name()), true) || field.access() != "public" ||
        !CodeText::isCIdentifier(field.name()) || swigIsPresent(field.json(), "bit_width")) {
        return "field type or access needs an explicit SWIG policy";
    }

    if (omittedEverywhere(crossing)) {
        const Shape shape = shapeOf(field.type(), SwigSite::Field);
        const bool borrows = !shape.family.empty() || shape.form == SwigForm::BorrowedString ||
            shape.form == SwigForm::Span;

        if (shape.reason.empty() && borrows) {
            return borrowedReason;
        }

        return std::format("the field has no host representation: {}", crossing.hosts.front().reason);
    }

    if (storedAs(crossing, SwigStorage::View) || storedAs(crossing, SwigStorage::Opaque)) {
        return borrowedReason;
    }

    const bool staticField = field.json().at("static") == true;
    const TypeView fieldSemantic = field.type().semantic();

    if (fieldSemantic.kind() == "array") {
        if (parameterized || staticField) {
            return borrowedReason;
        }

        const TypeView element = fieldSemantic.element();

        if (!elementCopyable(element, shapeOf(element, SwigSite::Element).form, SwigForm::Array)) {
            return "field type cannot be copied into a host object";
        }

        return std::nullopt;
    }

    const bool valueRecord = storedAs(crossing, SwigStorage::Copy) && fieldSemantic.kind() == "record" &&
        !isAliasForm(crossing.form) && crossing.form != SwigForm::Optional;

    if (!valueRecord || staticField) {
        return std::nullopt;
    }

    // A plain member hands out the native value, so the owned copy a record gets is not available here.
    if (parameterized) {
        return borrowedReason;
    }

    bool copied = false;

    if (crossing.form == SwigForm::Vector || crossing.form == SwigForm::Array) {
        copied = crossing.element && elementCopyable(crossing.element, shapeOf(crossing.element, SwigSite::Element).form,
                                                     crossing.form);
    } else if (crossing.form == SwigForm::Record && fieldSemantic.declaration()) {
        copied = copyable(fieldSemantic.declaration(), SwigSite::Field);
    }

    if (!copied) {
        return "field type cannot be copied into a host object";
    }

    return std::nullopt;
}

void SwigPlan::omit(SwigBinding& binding, std::string reason) const {
    binding.hosts = {false, false, false};
    binding.notes.push_back(Note{std::move(reason)});
}

void SwigPlan::report(const Json& location, const std::string& message, bool error) const {
    if (!_reported.emplace(location.dump(), message).second) {
        return;
    }

    if (error) {
        _run.report->error(location, message);
    } else {
        _run.report->warning(location, message);
    }
}

}  // namespace Volary::Core::Bind
