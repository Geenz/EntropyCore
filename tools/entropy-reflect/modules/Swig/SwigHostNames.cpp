/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#include "SwigHostNames.h"

#include "SwigPlan.h"
#include "SwigPolicy.h"

#include "bind/CodeText.h"
#include "bind/Report.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <utility>

namespace Volary::Core::Bind {
namespace {

constexpr std::array<SwigHost, 3> ALL_HOSTS{SwigHost::C, SwigHost::CSharp, SwigHost::Python};

std::string_view hostLabel(SwigHost host) {
    if (host == SwigHost::CSharp) {
        return "C#";
    }

    if (host == SwigHost::Python) {
        return "Python";
    }

    return "C";
}

std::string hostTarget(SwigHost host) {
    if (host == SwigHost::CSharp) {
        return "csharp";
    }

    if (host == SwigHost::Python) {
        return "python";
    }

    return "c";
}

std::string folded(std::string_view spelling) {
    std::string key(spelling);
    std::ranges::transform(key, key.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return key;
}

std::string locationText(const Json& location) {
    if (!location.is_object() || !location.contains("file") || !location.at("file").is_string()) {
        return "generated code";
    }

    std::string text = location.at("file").get<std::string>();

    if (location.contains("line") && location.at("line").is_number_integer()) {
        text += std::format(":{}", location.at("line").get<long long>());
    }

    return text;
}

std::string describedOf(const DeclarationView& declaration) {
    std::string_view name = declaration.qualifiedName();

    if (name.empty()) {
        name = declaration.name();
    }

    return std::format("'{}'", name);
}

TypeView overloadObject(const TypeView& type) {
    const TypeView semantic = type.semantic();

    if (semantic.kind() == "lvalue_reference" || semantic.kind() == "rvalue_reference") {
        return semantic.referee();
    }

    if (semantic.kind() == "pointer" && semantic.pointee().semantic().kind() == "record") {
        return semantic.pointee();
    }

    return type;
}

}  // namespace

SwigHostNames::SwigHostNames(const ModuleRun& run) : _run(run) {
    _stockMembers = SwigPolicy::get().hostReservedMembers();

    const std::string moduleClass = csharpModuleName(run.name);
    reserve(moduleClass, {}, SwigHost::CSharp, Json());
    reserve(moduleClass + "PINVOKE", {}, SwigHost::CSharp, Json());
}

std::string SwigHostNames::parameterName(const std::string& parameter, SwigHost host) {
    if (host == SwigHost::C) {
        return parameter;
    }

    const SwigRenameRule* rule = &SwigPolicy::get().pythonParameterRule();

    if (host == SwigHost::CSharp) {
        rule = &SwigPolicy::get().csharpParameterRule();
    }

    if (!rule->names.contains(parameter)) {
        return parameter;
    }

    return std::format("{}{}{}", rule->prefix, parameter, rule->suffix);
}

std::string SwigHostNames::hostSpelling(const std::string& name, SwigHost host, bool moduleScope) {
    if (host == SwigHost::C) {
        return name;
    }

    if (host == SwigHost::CSharp) {
        return parameterName(name, SwigHost::CSharp);
    }

    const std::string renamed = parameterName(name, SwigHost::Python);

    if (renamed != name) {
        return renamed;
    }

    bool reserved = SwigPolicy::get().isPythonMemberName(name);

    if (moduleScope) {
        reserved = SwigPolicy::get().isPythonModuleName(name);
    }

    if (!reserved) {
        return name;
    }

    const SwigRenameRule& rule = SwigPolicy::get().pythonParameterRule();
    return std::format("{}{}{}", rule.prefix, name, rule.suffix);
}

std::string SwigHostNames::instanceSpelling(const std::string& name) {
    const std::string csharp = hostSpelling(name, SwigHost::CSharp, true);

    if (csharp != name) {
        return csharp;
    }

    return hostSpelling(name, SwigHost::Python, true);
}

std::string SwigHostNames::pascalCase(std::string_view name) {
    std::string spelled(name);

    if (!spelled.empty()) {
        spelled.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(spelled.front())));
    }

    return spelled;
}

std::string SwigHostNames::nameFragment(std::string_view spelling) {
    std::string name;
    bool capitalize = true;

    for (const char character : spelling) {
        const auto byte = static_cast<unsigned char>(character);

        if (std::isalnum(byte)) {
            if (capitalize) {
                name += static_cast<char>(std::toupper(byte));
            } else {
                name += character;
            }

            capitalize = false;
        } else {
            capitalize = true;
        }
    }

    return name;
}

std::string SwigHostNames::csharpModuleName(std::string_view module) {
    const std::string fragment = nameFragment(module);

    if (fragment == module) {
        return std::string(module) + "Module";
    }

    return fragment;
}

std::string SwigHostNames::proxyName(const Description& description, const DeclarationView& record) {
    std::string name(record.name());
    const DeclarationView scopeOwner = description.declaration(Description::scopeRecordIdOf(record.json()));

    if (scopeOwner && CodeText::isCIdentifier(scopeOwner.name()) && CodeText::isCIdentifier(record.name())) {
        name = std::string(scopeOwner.name()) + name;
    }

    return name;
}

bool SwigHostNames::declare(const DeclarationView& declaration, const std::array<bool, 3>& hosts,
                            std::string_view scope, const std::set<std::string>& parameterTypes) {
    // A class template has no host type; each instance reserves its own name.
    if (declaration.name().empty() || declaration.kind() == "constructor" || declaration.kind() == "destructor" ||
        declaration.kind() == "class_template") {
        return true;
    }

    const Category category = categoryOf(declaration);
    const bool moduleScope = !declaration.owner();
    bool declared = true;

    for (const SwigHost host : ALL_HOSTS) {
        if (!hosts[static_cast<size_t>(host)]) {
            continue;
        }

        Entry entry;
        entry.native = declaration.name();
        entry.spelling = spellingOf(entry.native, host, category, moduleScope);
        entry.identity = declaration.id();
        entry.described = describedOf(declaration);
        std::string qualified(declaration.qualifiedName());

        if (qualified.empty()) {
            qualified = std::string(declaration.name());

            if (!scope.empty()) {
                qualified = std::format("{}::{}", scope, declaration.name());
            }
        }

        entry.declarations.emplace(std::move(qualified), declaration);
        entry.location = declaration.json().value("location", Json());
        entry.category = category;
        entry.member = !moduleScope && (category == Category::Callable || category == Category::Field);

        // Generated C# calls Type.getCPtr(argument) in the class, where a method of that name would hide the type.
        if (host == SwigHost::CSharp && entry.member && category == Category::Callable &&
            parameterTypes.contains(pascalCase(entry.native))) {
            keepNative(entry, host);
        }

        declared = enter(host, scope, entry) && declared;

        if (host != SwigHost::C || category != Category::Field) {
            continue;
        }

        for (const std::string_view accessor : {"_get", "_set"}) {
            Entry accessorEntry = entry;
            accessorEntry.native += accessor;
            accessorEntry.spelling = accessorEntry.native;
            accessorEntry.identity += accessor;
            declared = enter(host, scope, accessorEntry) && declared;
        }
    }

    return declared;
}

bool SwigHostNames::reserve(std::string_view name, std::string_view scope, SwigHost host, const Json& location,
                            bool enclosingType) {
    Entry entry;
    entry.spelling = name;
    entry.native = name;
    entry.location = location;
    entry.category = Category::Generated;
    entry.described = "a generated member";

    if (enclosingType) {
        entry.category = Category::EnclosingType;
        entry.described = "the enclosing type";
    } else if (scope.empty()) {
        entry.described = "a generated type";
    }

    return enter(host, scope, entry);
}

SwigHostNames::Category SwigHostNames::categoryOf(const DeclarationView& declaration) {
    const std::string_view kind = declaration.kind();

    if (kind == "record" || kind == "enum" || kind == "alias") {
        return Category::Type;
    }

    if (kind == "function" || kind == "method" || kind == "conversion") {
        return Category::Callable;
    }

    if (kind == "field" || kind == "variable") {
        return Category::Field;
    }

    return Category::Constant;
}

// C keeps native names; C# members and functions are PascalCase after keyword renames.
std::string SwigHostNames::spellingOf(std::string_view native, SwigHost host, Category category, bool moduleScope) {
    if (host == SwigHost::C) {
        return std::string(native);
    }

    const std::string hosted = hostSpelling(std::string(native), host, moduleScope);

    if (host == SwigHost::CSharp && (category == Category::Callable || category == Category::Field)) {
        return pascalCase(hosted);
    }

    return hosted;
}

bool SwigHostNames::yields(const Entry& entry, const Entry& other, SwigHost host, std::string_view scope) {
    if (host != SwigHost::CSharp ||
        hostSpelling(entry.native, host, !entry.member) == entry.spelling) {
        return false;
    }

    if (entry.member) {
        return other.category == Category::EnclosingType;
    }

    return scope.empty() && entry.category == Category::Callable &&
        (other.category == Category::Type || other.category == Category::Generated);
}

void SwigHostNames::keepNative(Entry& entry, SwigHost host) {
    const std::string kept = hostSpelling(entry.native, host, !entry.member);

    if (kept == entry.spelling) {
        return;
    }

    entry.spelling = kept;

    for (const auto& [qualified, declaration] : entry.declarations) {
        _keptSpellings[qualified] = KeptSpelling{declaration, kept};
    }
}

bool SwigHostNames::compatible(const Entry& existing, const Entry& entry, std::string_view scope) {
    if (!entry.identity.empty() && existing.identity == entry.identity) {
        return true;
    }

    if (existing.category == Category::Callable && entry.category == Category::Callable &&
        existing.native == entry.native) {
        return true;
    }

    if (existing.category != Category::Generated || entry.category != Category::Generated ||
        existing.spelling != entry.spelling) {
        return false;
    }

    return !scope.empty() || existing.location == entry.location;
}

bool SwigHostNames::enter(SwigHost host, std::string_view scope, const Entry& entry) {
    if (host != SwigHost::C && entry.member && _stockMembers.contains(entry.spelling)) {
        _run.report->error(entry.location, std::format("SWIG {} name '{}' of {} is reserved for the generated host proxy",
                                                       hostLabel(host), entry.spelling, entry.described));
        return false;
    }

    if (!claim({host, std::string(scope), "=" + entry.spelling}, host, scope, entry)) {
        return false;
    }

    // SWIG writes one <name>.cs per C# type and module class, so their names must differ beyond case.
    if (host != SwigHost::CSharp || !scope.empty() ||
        (entry.category != Category::Type && entry.category != Category::Generated)) {
        return true;
    }

    return claim({host, std::string(scope), "~" + folded(entry.spelling)}, host, scope, entry);
}

bool SwigHostNames::claim(const Key& key, SwigHost host, std::string_view scope, const Entry& entry) {
    const auto [existing, inserted] = _names.try_emplace(key, entry);

    if (inserted) {
        return true;
    }

    if (compatible(existing->second, entry, scope)) {
        existing->second.declarations.insert(entry.declarations.begin(), entry.declarations.end());
        return true;
    }

    if (yields(entry, existing->second, host, scope)) {
        Entry kept = entry;
        keepNative(kept, host);
        return enter(host, scope, kept);
    }

    if (yields(existing->second, entry, host, scope)) {
        Entry kept = existing->second;
        existing->second = entry;
        keepNative(kept, host);
        return enter(host, scope, kept);
    }

    _run.report->error(entry.location,
                       std::format("SWIG {} name '{}' of {} conflicts with '{}' of {} at {}", hostLabel(host),
                                   entry.spelling, entry.described, existing->second.spelling,
                                   existing->second.described, locationText(existing->second.location)));
    return false;
}

void SwigHostNames::classifyOverloads(const std::vector<std::vector<DeclarationView>>& overloadSets, size_t longSize,
                                      SwigPlan& plan) {
    Recorded recorded;

    for (const SwigHost host : {SwigHost::CSharp, SwigHost::Python}) {
        for (const std::vector<DeclarationView>& overloads : hostGroups(overloadSets, host, plan)) {
            if (overloads.size() < 2) {
                continue;
            }

            classifyGroup(overloads, host, longSize, plan, recorded);
        }
    }

    noteOverloads(recorded);
}

// Each native-name set keeps the callables the host binds; differently named natives are never overloads.
std::vector<std::vector<DeclarationView>> SwigHostNames::hostGroups(
    const std::vector<std::vector<DeclarationView>>& overloadSets, SwigHost host, SwigPlan& plan) const {
    std::vector<std::vector<DeclarationView>> groups;

    for (const std::vector<DeclarationView>& overloads : overloadSets) {
        std::vector<DeclarationView>& group = groups.emplace_back();

        for (const DeclarationView& callable : overloads) {
            if (plan.bind(callable).hosts[static_cast<size_t>(host)]) {
                group.push_back(callable);
            }
        }
    }

    return groups;
}

std::optional<std::string_view> SwigHostNames::csharpBuiltin(std::string_view name, size_t longSize) {
    static const std::map<std::string, std::string, std::less<>> sCsharpNames{
        {"char", "char"},
        {"signed char", "sbyte"},
        {"unsigned char", "byte"},
        {"short", "short"},
        {"unsigned short", "ushort"},
        {"int", "int"},
        {"unsigned int", "uint"},
        {"long long", "long"},
        {"unsigned long long", "ulong"},
        {"float", "float"},
        {"double", "double"},
        {"bool", "bool"}
    };

    if (name == "long" && longSize == 8) {
        return "long";
    }

    if (name == "long") {
        return "int";
    }

    if (name == "unsigned long" && longSize == 8) {
        return "ulong";
    }

    if (name == "unsigned long") {
        return "uint";
    }

    const auto found = sCsharpNames.find(name);

    if (found != sCsharpNames.end()) {
        return std::string_view(found->second);
    }

    return std::nullopt;
}

std::string SwigHostNames::overloadKey(const TypeView& type, const SwigCrossing& crossing, SwigHost host,
                                       size_t longSize, const SwigPlan& plan) {
    const bool csharp = host == SwigHost::CSharp;
    const TypeView object = overloadObject(type);
    const TypeView target = object.semantic();
    const std::string name(swigTextFact(target.json(), "name"));

    switch (crossing.form) {
    case SwigForm::StringAlias:
    case SwigForm::BorrowedString:
        if (csharp) {
            return "string";
        }

        return "str";
    case SwigForm::Duration:
    case SwigForm::TimePoint:
        if (csharp) {
            return "long";
        }

        return "long long";
    case SwigForm::Builtin:
        if (!csharp) {
            return name;
        }

        if (const auto builtin = csharpBuiltin(name, longSize)) {
            return std::string(*builtin);
        }

        return name;
    case SwigForm::Enum:
    case SwigForm::ByteEnum:
        if (!csharp) {
            return "int";
        }

        break;
    case SwigForm::SharedPointer:
        return std::string(plan.sharedPointee(target).semantic().id());
    case SwigForm::Vector:
    case SwigForm::Span:
    case SwigForm::Optional:
    case SwigForm::Callback:
        return std::string(swigTextFact(target.json(), "unqualified_canonical"));
    case SwigForm::TemplateParameter:
        return name;
    default:
        break;
    }

    if (!target.id().empty()) {
        return std::string(target.id());
    }

    return std::string(swigTextFact(target.json(), "unqualified_canonical"));
}

SwigHostNames::Candidate SwigHostNames::candidateOf(const DeclarationView& callable, SwigHost host, size_t longSize,
                                                    const SwigPlan& plan) {
    Candidate candidate{callable, {}, {}};
    const std::vector<DeclarationView> parameters = callable.parameters();
    size_t required = parameters.size();

    for (size_t index = 0; index < parameters.size(); ++index) {
        if (swigIsPresent(parameters[index].json(), "default")) {
            required = index;
            break;
        }
    }

    for (size_t index = 0; index < parameters.size(); ++index) {
        if (index >= required) {
            candidate.expanded.push_back(candidate.full);
        }

        const TypeView type = parameters[index].type();
        candidate.full.push_back(overloadKey(type, plan.cross(type, SwigSite::Parameter), host, longSize, plan));
    }

    return candidate;
}

// An exact repeat is excluded for the host; a default-argument form one host cannot tell apart loses its defaults.
void SwigHostNames::classifyGroup(const std::vector<DeclarationView>& overloads, SwigHost host, size_t longSize,
                                  const SwigPlan& plan, Recorded& recorded) {
    std::vector<Candidate> kept;

    for (const DeclarationView& callable : overloads) {
        Candidate candidate = candidateOf(callable, host, longSize, plan);
        const auto clash = std::ranges::find_if(kept, [&](const Candidate& other) {
            return other.full == candidate.full;
        });

        if (clash != kept.end()) {
            recordHost(callable, true, clash->callable, host, recorded);
            continue;
        }

        for (Candidate& other : kept) {
            if (std::ranges::find(other.expanded, candidate.full) != other.expanded.end()) {
                other.expanded.clear();
                recordHost(other.callable, false, callable, host, recorded);
            }
        }

        for (const Candidate& other : kept) {
            const bool meets = std::ranges::any_of(candidate.expanded, [&](const std::vector<std::string>& keys) {
                return keys == other.full || std::ranges::find(other.expanded, keys) != other.expanded.end();
            });

            if (meets) {
                candidate.expanded.clear();
                recordHost(callable, false, other.callable, host, recorded);
                break;
            }
        }

        kept.push_back(std::move(candidate));
    }
}

void SwigHostNames::recordHost(const DeclarationView& callable, bool excluded, const DeclarationView& other,
                               SwigHost host, Recorded& recorded) {
    const std::string identity(callable.id());
    recorded[{identity, excluded, std::string(swigTextFact(other.json(), "signature_key"))}].insert(hostTarget(host));
    _recordedCallables.try_emplace(identity, callable);

    if (excluded) {
        _hostExclusions[identity].insert(hostTarget(host));
    } else {
        _defaultExclusions.insert(identity);
    }
}

void SwigHostNames::noteOverloads(const Recorded& recorded) {
    for (const auto& [key, hosts] : recorded) {
        const auto& [identity, excluded, keptSignature] = key;
        std::string hostNames = "C# and Python";

        if (!hosts.contains("python")) {
            hostNames = "C#";
        } else if (!hosts.contains("csharp")) {
            hostNames = "Python";
        }

        std::string reason = std::format("{} cannot distinguish the default-argument form of this overload from '{}'; "
                                         "its defaults are dropped", hostNames, keptSignature);
        std::vector<std::string> targets{"csharp", "python"};

        if (excluded) {
            reason = std::format("{} cannot distinguish this overload from '{}'", hostNames, keptSignature);
            targets.assign(hosts.begin(), hosts.end());
        }

        _overloadNotes.push_back(OverloadNote{_recordedCallables.at(identity), std::move(reason), std::move(targets)});
    }
}

const std::map<std::string, std::set<std::string>>& SwigHostNames::hostExclusions() const {
    return _hostExclusions;
}

const std::set<std::string>& SwigHostNames::defaultExclusions() const {
    return _defaultExclusions;
}

const std::vector<OverloadNote>& SwigHostNames::overloadNotes() const {
    return _overloadNotes;
}

const std::map<std::string, KeptSpelling>& SwigHostNames::csharpKeptSpellings() const {
    return _keptSpellings;
}

}  // namespace Volary::Core::Bind
