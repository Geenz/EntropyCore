/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#include "SwigInterface.h"

#include "SwigResources.h"
#include "SwigPolicy.h"
#include "bind/CodeText.h"
#include "bind/Report.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <format>
#include <stdexcept>

namespace Volary::Core::Bind {
namespace {

// Matching the full name keeps std_vector.i and std_array.i members (Capacity would clash with capacity) untouched.
constexpr std::string_view CSHARP_RENAME =
    "%rename(\"%(regex:/^(.*::)?(.)(.*)$/\\\\u\\\\2\\\\3/)s\", {}, regextarget=1, fullname=1) \"{}\";\n";

constexpr std::array<bool, 3> EVERY_HOST{true, true, true};
constexpr std::array<std::string_view, 3> HOST_TARGETS{"c", "csharp", "python"};

// The #if condition naming the hosts a declaration reaches: empty for every host, nullopt for none.
std::optional<std::string> hostCondition(const std::array<bool, 3>& hosts) {
    constexpr std::array<std::string_view, 3> macros{"SWIGC", "SWIGCSHARP", "SWIGPYTHON"};

    if (hosts == EVERY_HOST) {
        return std::string();
    }

    std::string condition;

    for (size_t host = 0; host < hosts.size(); ++host) {
        if (!hosts[host]) {
            continue;
        }

        if (!condition.empty()) {
            condition += " || ";
        }

        condition += std::format("defined({})", macros[host]);
    }

    if (condition.empty()) {
        return std::nullopt;
    }

    return condition;
}

// Same predicates as SwigPlan.cpp's file-local omittedEverywhere and storedAs.
bool boundAnywhere(const SwigBinding& binding) {
    return std::ranges::any_of(binding.hosts, [](bool bound) {
        return bound;
    });
}

bool storedAs(const SwigCrossing& crossing, SwigStorage storage) {
    return std::ranges::any_of(crossing.hosts, [&](const SwigHostCrossing& host) {
        return host.storage == storage;
    });
}

std::string omissionReason(const SwigBinding& binding) {
    if (boundAnywhere(binding) || binding.notes.empty()) {
        return std::string();
    }

    return binding.notes.front().reason;
}

// B1: the native wrapper hands the C caller a heap copy (new, strdup or malloc) for these results.
bool cCopyResult(const SwigCrossing& result) {
    if (result.hosts[static_cast<size_t>(SwigHost::C)].storage != SwigStorage::Copy) {
        return false;
    }

    switch (result.form) {
    case SwigForm::StringAlias:
    case SwigForm::Optional:
    case SwigForm::Vector:
    case SwigForm::Array:
    case SwigForm::Record:
        return true;
    case SwigForm::BorrowedString:
        return result.spelling != "const char*";
    default:
        return false;
    }
}

// A specialization reaches SWIG only when its primary template is selected or annotates a method.
bool primarySelected(const TypeView& type, const SwigPlan& plan) {
    const auto arguments = type.json().find("args");

    if (arguments == type.json().end() || !arguments->is_array() || arguments->empty()) {
        return true;
    }

    if (swigTextFact(type.json(), "qualified") == SwigPolicy::get().sharedPointerFamily()) {
        return static_cast<bool>(plan.sharedPointee(type));
    }

    const DeclarationView primary = type.declaration().primaryTemplate();

    if (!primary) {
        return false;
    }

    const auto markers = primary.json().find("selected_by");

    if (markers != primary.json().end() && markers->is_array() && !markers->empty()) {
        return true;
    }

    return std::ranges::any_of(primary.methods(), [](const DeclarationView& method) {
        const auto annotations = method.json().find("annotations");
        return annotations != method.json().end() && annotations->is_array() && !annotations->empty();
    });
}

std::string swigCallableQualifiers(const Json& entry) {
    std::string qualifiers;

    if (entry.at("const") == true) {
        qualifiers += " const";
    }

    // SWIG already invokes members through an lvalue receiver. Its explicit &
    // grammar drops const from the generated receiver for this combination.
    if (const auto exception = entry.find("noexcept"); exception != entry.end() && exception->is_object() &&
        exception->at("nothrow") == true) {
        qualifiers += " noexcept";
    }

    return qualifiers;
}

void appendSpanThreadDirective(const DeclarationView& declaration, const SwigBinding& binding,
                               const std::array<bool, 3>& hosts, const std::vector<std::string>& arguments,
                               std::string_view qualifiers, std::string& directives) {
    if (!hosts[static_cast<size_t>(SwigHost::Python)] ||
        !std::ranges::any_of(binding.operands, [](const SwigCrossing& operand) {
            return operand.form == SwigForm::Span;
        })) {
        return;
    }

    std::string target(declaration.qualifiedName());

    if (declaration.kind() == "constructor") {
        const DeclarationView owner = declaration.owner();
        target = std::format("{}::{}", owner.qualifiedName(), owner.name());
    }

    if (target.starts_with("::")) {
        target.erase(0, 2);
    }

    const std::vector<DeclarationView> parameters = declaration.parameters();
    directives += "#if defined(SWIGPYTHON)\n";

    for (size_t count = arguments.size();;) {
        std::string joinedArguments;

        for (size_t position = 0; position < count; ++position) {
            if (!joinedArguments.empty()) {
                joinedArguments += ", ";
            }

            joinedArguments += arguments[position];
        }

        directives += std::format("%feature(\"nothreadallow\") {}({}){};\n", target, joinedArguments,
                                  qualifiers);

        if (count == 0 || !swigIsPresent(parameters[count - 1].json(), "default")) {
            break;
        }

        --count;
    }

    directives += "#endif\n";
}

void appendCopyResultDirective(const DeclarationView& declaration, const SwigBinding& binding, bool parameterized,
                               std::string& directives) {
    if (declaration.kind() == "constructor" || parameterized || !binding.hosts[static_cast<size_t>(SwigHost::C)] ||
        !cCopyResult(binding.result)) {
        return;
    }

    directives += std::format("#if defined(SWIGC)\n%newobject {};\n#endif\n", declaration.qualifiedName());
}

std::string escapeDocText(std::string_view text) {
    std::string escaped;

    for (size_t index = 0; index < text.size(); ++index) {
        const char character = text[index];

        if (character == '*' && index + 1 < text.size() && text[index + 1] == '/') {
            escaped += "* ";
        } else if (character == '\\' || character == '@' || character == '<' || character == '>') {
            escaped += '\\';
            escaped += character;
        } else {
            escaped += character;
        }
    }

    return escaped;
}

void appendDocLines(std::string& block, std::string_view indent, std::string_view lead, std::string_view text) {
    const std::string escaped = escapeDocText(text);
    size_t start = 0;
    bool first = true;

    while (start <= escaped.size()) {
        size_t end = escaped.find('\n', start);

        if (end == std::string::npos) {
            end = escaped.size();
        }

        const std::string_view line = std::string_view(escaped).substr(start, end - start);
        block += indent;
        block += " *";

        if (first && !lead.empty()) {
            block += ' ';
            block += lead;
        }

        if (!line.empty()) {
            block += ' ';
            block += line;
        }

        block += '\n';
        first = false;
        start = end + 1;
    }
}

}  // namespace

SwigInterface::SwigInterface(const ModuleRun& run, const Description& description)
    : _run(run),
      _description(description),
      _speller(description),
      _seams(run, description),
      _plan(run, description, _speller),
      _names(run),
      _lifetimes(description, _speller, _plan) {
    _plan.classify(_proxies, _counted, _sharedProxies, _blockedConstShared, _blockedEnums, _adoptTemplates);
    _containers.emplace(description, _plan);
}

std::optional<std::string> SwigInterface::namespaceOf(const DeclarationView& declaration) {
    if (!CodeText::isCIdentifier(declaration.name()) || declaration.owner()) {
        return std::nullopt;
    }

    std::string scope;

    for (const Json& entry : declaration.json().at("scopes")) {
        const auto name = entry.find("name");

        if (entry.at("kind") != "namespace" || name == entry.end() || !name->is_string() ||
            !CodeText::isCIdentifier(name->get_ref<const std::string&>())) {
            return std::nullopt;
        }

        if (entry.value("inline", false)) {
            scope += "inline ";
        }

        scope += "namespace ";
        scope += name->get_ref<const std::string&>() + " {\n";
    }

    return scope;
}

void SwigInterface::appendScoped(std::string& contents, const DeclarationView& declaration, const std::string& scope,
                                 const std::string& body) {
    contents += scope;
    contents += body;

    for (size_t index = 0; index < declaration.json().at("scopes").size(); ++index) {
        contents += "}\n";
    }

    contents += '\n';
}

std::string SwigInterface::withoutNestedGlobalScope(std::string spelling) {
    for (const std::string_view nested : {"< ::", ", ::"}) {
        for (size_t at = spelling.find(nested); at != std::string::npos; at = spelling.find(nested, at)) {
            spelling.erase(at + 2, 2);
        }
    }

    return spelling;
}

std::string SwigInterface::cStringLiteral(std::string_view value) {
    std::string literal(1, '"');

    for (const char character : value) {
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

std::optional<std::string> SwigInterface::defaultSpelling(const Json& parameter) {
    const auto constant = parameter.find("default");

    if (constant == parameter.end() || !constant->is_object()) {
        return "{}";
    }

    const auto value = constant->find("value");

    if (value == constant->end() || !value->is_object()) {
        const std::string_view spelled = swigTextFact(*constant, "text");

        if (spelled == "{}" || spelled == "nullptr") {
            return "{}";
        }

        return std::nullopt;
    }

    const std::string_view kind = swigTextFact(*value, "kind");
    const std::string_view spelled = swigTextFact(*value, "value");

    if ((kind == "int" || kind == "uint") && !spelled.empty()) {
        return std::string(spelled);
    }

    if (kind == "float" && !spelled.empty() && spelled.find_first_of("in") == std::string_view::npos) {
        return std::string(spelled);
    }

    if (kind == "bool" && value->at("value").is_boolean()) {
        std::string result = "false";

        if (value->at("value").get<bool>()) {
            result = "true";
        }

        return result;
    }

    const std::string_view encoding = swigTextFact(*value, "encoding");

    if (kind == "string" && value->at("value").is_string() && (encoding == "ordinary" || encoding == "utf8")) {
        return cStringLiteral(spelled);
    }

    if (kind == "null") {
        return "nullptr";
    }

    if (kind == "decl" && !swigTextFact(*value, "qualified").empty()) {
        return std::format("::{}", swigTextFact(*value, "qualified"));
    }

    return "{}";
}

std::string SwigInterface::lifetimeCall(std::string_view object, std::string_view member) {
    const size_t separator = member.rfind("::");
    return std::format("static_cast<{}*>({})->{}()", member.substr(0, separator), object, member.substr(separator + 2));
}

size_t SwigInterface::baseDepth(const DeclarationView& declaration) {
    size_t depth = 0;

    for (const DeclarationView& base : declaration.bases()) {
        depth = std::max(depth, baseDepth(base) + 1);
    }

    return depth;
}

bool SwigInterface::hasMarkedSurface(const DeclarationView& declaration) const {
    const auto marked = [&](const DeclarationView& member) {
        return _description.isMarked(member.json());
    };

    if (std::ranges::any_of(declaration.methods(), marked) || std::ranges::any_of(declaration.fields(), marked) ||
        std::ranges::any_of(declaration.constructors(), marked)) {
        return true;
    }

    for (const DeclarationView& base : declaration.bases()) {
        if (base && hasMarkedSurface(base)) {
            return true;
        }
    }

    return false;
}

std::string SwigInterface::docComment(const Json& doc, std::string_view indent) {
    if (!doc.is_object()) {
        return {};
    }

    const std::string_view brief = swigTextFact(doc, "brief");
    const std::string_view detail = swigTextFact(doc, "detail");
    const std::string_view returns = swigTextFact(doc, "returns");
    const auto parameters = doc.find("params");
    const bool hasParameters = parameters != doc.end() && parameters->is_object() && !parameters->empty();

    if (brief.empty() && detail.empty() && returns.empty() && !hasParameters) {
        return {};
    }

    std::string block(indent);
    block += "/**\n";

    if (!brief.empty()) {
        appendDocLines(block, indent, "@brief", brief);
    }

    if (!detail.empty()) {
        if (!brief.empty()) {
            block += indent;
            block += " *\n";
        }

        appendDocLines(block, indent, {}, detail);
    }

    if (hasParameters) {
        for (const auto& [name, value] : parameters->items()) {
            if (!value.is_string()) {
                continue;
            }

            appendDocLines(block, indent, "@param " + escapeDocText(name), value.get_ref<const std::string&>());
        }
    }

    if (!returns.empty()) {
        appendDocLines(block, indent, "@return", returns);
    }

    block += indent;
    block += " */\n";
    return block;
}

std::vector<OutputFile> SwigInterface::build() {
    if (!declarePrologue()) {
        return {};
    }

    discover();
    declareOverloads();
    feedSeams();
    declareHostNames();
    declareCallbackSlots();

    if (!declareSharedProxies()) {
        return {};
    }

    declareReferencedAliases();
    declareAdoptTemplates();
    declareRecordsAndFunctions();
    declareEnums();
    renameNestedNames();
    instantiateTemplates();
    declareKeptSpellings();

    if (_run.report->failed()) {
        return {};
    }

    if (_seams.split()) {
        return seamOutputs();
    }

    _contents += _containers->typemapInstances(_admittedContainers, _run.name);
    _contents += _bindings;
    _contents += _containerHostMembers;
    _contents += _specializationTemplates;
    _contents += "#if defined(SWIGPYTHON)\n%feature(\"kwargs\", \"0\");\n#endif\n";
    _contents += _containers->templateInstances(_admittedContainers);
    _contents += "#if defined(SWIGPYTHON)\n%feature(\"kwargs\");\n#endif\n";
    return {{_run.name + ".i", withoutNestedGlobalScope(std::move(_contents))}};
}

bool SwigInterface::declarePrologue() {
    _contents = "#pragma SWIG nowarn=524\n";

    if (!_seams.split()) {
        _contents = std::format("#if defined(SWIGCSHARP)\n%module {}\n#else\n%module {}\n#endif\n"
                                "#pragma SWIG nowarn=524\n",
                                SwigHostNames::csharpModuleName(_run.name), _run.name);
    }

    const Json::json_pointer longFact("/target/builtins/long/size");

    if (_description.description().contains(longFact) && _description.description().at(longFact) == 8) {
        _contents += "#if defined(SWIGCSHARP)\n%apply long long { long };\n%apply unsigned long long { unsigned long };\n"
                     "%apply const long long & { const long & };\n"
                     "%apply const unsigned long long & { const unsigned long & };\n#endif\n";
    }

    if (_seams.split()) {
        _contents += "\n%{\n";
    } else {
        _contents += std::format("\n#ifdef SWIGC\n%begin %{{\n#define SWIG_CException {}_CExceptionRuntime\n"
                                 "#define SWIG_exit {}_exitRuntime\n%}}\n#define %mangle(Type...) {}_ ## #@Type\n"
                                 "#endif\n\n%{{\n",
                                 _run.name, _run.name, _run.name);
    }

    for (const Json& header : _description.description().at("inputs").at("headers")) {
        const std::string& path = header.get_ref<const std::string&>();

        if (path.find_first_of("\"\n\r") != std::string::npos) {
            _run.report->error(Json(), "SWIG cannot spell an input header as a native include");
            return false;
        }

        _contents += std::format("#include \"{}\"\n", path);
    }

    _contents += "%}\n\n";
    _contents += std::format("#define VOLARY_PENDING_HOME {}PINVOKE\n", SwigHostNames::csharpModuleName(_run.name));

    if (!_seams.split()) {
        _contents += "#define VOLARY_PENDING_OWNER\n";
    }

    _contents += SwigResources::POLICY;
    _contents += '\n';
    _contents += SwigResources::STD_OPTIONAL;
    _contents += '\n';
    _contents += SwigResources::STD_SPAN;
    _contents += '\n';
    return true;
}

std::vector<OutputFile> SwigInterface::seamOutputs() {
    std::vector<OutputFile> outputs;
    outputs.push_back({_run.name + ".i", withoutNestedGlobalScope(std::move(_contents))});

    for (const std::string& seam : _seams.seams()) {
        const std::string body = seamBody(seam);
        std::vector<std::string> imports;

        if (seam != _seams.runtime()) {
            imports.emplace_back(_seams.runtime());
        }

        if (seam != _seams.runtime() && (!body.empty() || seam == _seams.functions())) {
            imports = _seams.importsOf(seam);
        }

        std::string text = seamHead(seam);
        text += seamImports(seam, imports, !body.empty());
        text += body;
        outputs.push_back({seam + ".i", withoutNestedGlobalScope(std::move(text))});
    }

    outputs.push_back({_run.name + ".h", umbrellaHeader()});
    return outputs;
}

std::string SwigInterface::seamHead(const std::string& seam) const {
    std::string csharpModule = std::format("%module {}\n"
                                           "%pragma(csharp) moduleclassmodifiers=\"internal static class\"\n",
                                           SwigHostNames::csharpModuleName(seam));

    if (seam == _seams.functions()) {
        csharpModule = std::format("%module {}\n", SwigHostNames::csharpModuleName(_run.name));
    }

    std::string head = std::format("#if defined(SWIGCSHARP)\n{}#else\n%module {}\n#endif\n\n#ifdef SWIGC\n%begin %{{\n"
                                   "#define SWIG_CException {}_CExceptionRuntime\n#define SWIG_exit {}_exitRuntime\n%}}\n"
                                   "#endif\n\n",
                                   csharpModule, seam, _run.name, seam);

    if (seam != _seams.runtime()) {
        head += "#define VOLARY_SPAN_DELETE_IMPORTED\n";
    }

    if (seam == _seams.functions()) {
        head += "#define VOLARY_PENDING_OWNER\n";
    }

    head += std::format("%include \"{}.i\"\n", _run.name);
    return head;
}

std::string SwigInterface::seamImports(const std::string& seam, const std::vector<std::string>& imports, bool owned) {
    std::string text;

    for (const std::string& imported : imports) {
        text += std::format("%import \"{}.i\"\n", imported);
    }

    text += std::format("#ifdef SWIGC\n#undef %mangle\n#define %mangle(Type...) {}_ ## #@Type\n", _run.name);

    if (imports.empty()) {
        return text + "#endif\n";
    }

    text += "#define VOLARY_C_HEADER_IMPORTED\n%insert(\"cheader\") %{\n";

    for (const std::string& imported : imports) {
        text += std::format("#include \"{}.h\"\n", imported);
    }

    text += "%}\n#endif\n";
    std::set<std::string, std::less<>> reinvoked;
    std::string clears;
    const std::set<std::string, std::less<>> noContainers;
    const std::set<std::string, std::less<>>* containers = &noContainers;

    if (owned) {
        containers = &_admittedContainers;
    }

    for (const std::string& identity : *containers) {
        const std::string_view owner = instanceSeam(identity);

        if (owner == seam || std::find(imports.begin(), imports.end(), owner) == imports.end()) {
            continue;
        }

        const SwigContainers::Instance& instance = _containers->instanceTable().at(identity);

        if (instance.form == SwigContainers::Form::Template) {
            clears += std::format("%clear {0}, const {0}&;\n", instance.spelling);
        } else if (instance.form == SwigContainers::Form::Optional) {
            reinvoked.insert(identity);
        }
    }

    text += _containers->typemapInstances(reinvoked, _run.name);
    text += "#ifdef SWIGC\n#undef VOLARY_C_HEADER_IMPORTED\n#endif\n";
    return text + clears;
}

std::string SwigInterface::seamBody(const std::string& seam) {
    std::set<std::string, std::less<>> owned;

    for (const std::string& identity : _admittedContainers) {
        if (instanceSeam(identity) == seam) {
            owned.insert(identity);
        }
    }

    static const SeamText sNoText;
    const SeamText* text = &sNoText;
    const auto found = _seamTexts.find(seam);

    if (found != _seamTexts.end()) {
        text = &found->second;
    } else if (owned.empty()) {
        return std::string();
    }

    std::string body = "%feature(\"flatnested\");\n";
    body += text->contents;
    body += _containers->typemapInstances(owned, _run.name);
    body += text->bindings;
    body += text->containerHostMembers;
    // Specializations precede the container instances, so their members cross containers as plain declarations do.
    body += text->specializationTemplates;
    body += "#if defined(SWIGPYTHON)\n%feature(\"kwargs\", \"0\");\n#endif\n";
    body += _containers->templateInstances(owned);
    body += "#if defined(SWIGPYTHON)\n%feature(\"kwargs\");\n#endif\n";
    return body;
}

std::string SwigInterface::umbrellaHeader() const {
    std::string header = std::format("#ifndef SWIG_{0}_H_\n#define SWIG_{0}_H_\n\n", _run.name);

    for (const std::string& seam : _seams.ordered()) {
        header += std::format("#include \"{}.h\"\n", seam);
    }

    return header + "\n#endif\n";
}

void SwigInterface::discover() {
    const size_t prologueEnd = _contents.size();
    std::optional<std::set<std::string>> admitted;
    _quiet = true;

    while (true) {
        _contents.resize(prologueEnd);
        const std::set<std::string>* restriction = nullptr;

        if (admitted) {
            restriction = &*admitted;
        }

        classify(restriction);
        std::set<std::string> next = admittedMembers();

        if (admitted && next == *admitted) {
            break;
        }

        admitted = std::move(next);
    }

    _quiet = false;
    _contents.resize(prologueEnd);
    const std::set<std::string>* restriction = nullptr;

    if (admitted) {
        restriction = &*admitted;
    }

    classify(restriction);
}

void SwigInterface::feedSeams() {
    if (!_seams.split()) {
        return;
    }

    for (const std::string& seam : _seams.seams()) {
        if (seam != _seams.functions()) {
            const std::string moduleClass = SwigHostNames::csharpModuleName(seam);
            const Json location{{"file", seam}};
            _names.reserve(moduleClass, {}, SwigHost::CSharp, location);
            _names.reserve(moduleClass + "PINVOKE", {}, SwigHost::CSharp, location);
        }
    }

    for (const DeclarationView& declaration : _declarations) {
        const std::string identity(declaration.id());

        if (_needed.contains(identity) || _usedEnums.contains(identity)) {
            _seams.place(declaration);
        }
    }

    for (const auto& [identity, alias] : _referencedAliases) {
        _seams.place(alias.first);
    }

    for (const auto& [identity, adopt] : _adoptTemplates) {
        _seams.place(adopt);
    }

    for (const DeclarationView& declaration : _declarations) {
        if (declaration.kind() != "record" || !_needed.contains(std::string(declaration.id())) ||
            _plan.lifetimeMethods(declaration).second.empty()) {
            continue;
        }

        for (const auto& [identity, adopt] : _adoptTemplates) {
            _seams.use(declaration, adopt);
        }
    }

    for (const auto& [type, item] : _specializations) {
        _seams.place(item.declaration);
    }

    for (const auto& [user, used] : _noteUses) {
        _seams.use(user, used);
    }

    for (const auto& [identity, instance] : _containers->instanceTable()) {
        if (instance.type) {
            _seams.placeInstance(DeclarationView(), typeComponents(instance.type.json()));
        }
    }

    colocateDirectors();
    _seams.settle();
}

void SwigInterface::colocateDirectors() {
    std::map<std::string, DeclarationView, std::less<>> directors;

    for (const DeclarationView& declaration : _declarations) {
        if (declaration.kind() == "record" && !declaration.primaryTemplate() && _proxies.contains(declaration.id()) &&
            hostCondition(directorHosts(declaration))) {
            directors.try_emplace(std::string(declaration.id()), declaration);
            _seams.colocate(declaration, declaration);
        }
    }

    if (directors.empty()) {
        return;
    }

    const auto directorIn = [&](const TypeView& type) {
        DeclarationView found;

        if (!type) {
            return found;
        }

        Description::visitTypes(type.json(), [&](const Description::TypeEdge& edge) {
            if (edge.role == Description::TypeRole::TemplateArgument) {
                return true;
            }

            const auto match = directors.find(TypeView(_description, edge.node).id());

            if (match != directors.end()) {
                found = match->second;
            }

            return true;
        });

        return found;
    };

    for (const DeclarationView& declaration : _declarations) {
        if ((declaration.kind() != "record" && declaration.kind() != "class_template") ||
            !_proxies.contains(declaration.id())) {
            continue;
        }

        std::vector<DeclarationView> callables = declaration.methods();
        const std::vector<DeclarationView> constructors = declaration.constructors();
        callables.insert(callables.end(), constructors.begin(), constructors.end());

        for (const DeclarationView& callable : callables) {
            if (!_description.isMarked(callable.json())) {
                continue;
            }

            std::vector<TypeView> types{callable.returnType()};

            for (const DeclarationView& parameter : callable.parameters()) {
                types.push_back(parameter.type());
            }

            for (const TypeView& type : types) {
                const DeclarationView director = directorIn(type);

                if (director) {
                    _seams.colocate(declaration, director);
                }
            }
        }
    }
}

void SwigInterface::noteSeamUse(const Description::TypeEdge& edge) {
    if (!_seams.split() || !_noteUser || edge.role == Description::TypeRole::TemplateArgument) {
        return;
    }

    const TypeView type(_description, edge.node);
    const DeclarationView used = type.declaration();

    if (used) {
        _noteUses.emplace_back(_noteUser, used);
    }
}

std::vector<DeclarationView> SwigInterface::typeComponents(const Json& node) const {
    std::vector<DeclarationView> components;

    Description::visitTypes(node, [&](const Description::TypeEdge& edge) {
        if (edge.role == Description::TypeRole::TemplateArgument) {
            return true;
        }

        const DeclarationView declaration = TypeView(_description, edge.node).declaration();

        if (declaration) {
            components.push_back(declaration);
        }

        return true;
    });

    return components;
}

std::string_view SwigInterface::instanceSeam(const std::string& identity) {
    if (!_seams.split()) {
        return _run.name;
    }

    const auto cached = _instanceSeams.find(identity);

    if (cached != _instanceSeams.end()) {
        return cached->second;
    }

    const SwigContainers::Instance& instance = _containers->instanceTable().at(identity);
    std::vector<DeclarationView> components;

    if (instance.type) {
        components = typeComponents(instance.type.json());
    } else if (instance.elementType) {
        components = typeComponents(instance.elementType.json());
    }

    const std::string seam(_seams.placeInstance(DeclarationView(), components));
    return _instanceSeams.emplace(identity, seam).first->second;
}

void SwigInterface::route(std::string& buffer, size_t mark, std::string_view seam, std::string SeamText::*field) {
    if (!_seams.split() || buffer.size() == mark) {
        return;
    }

    auto text = _seamTexts.find(seam);

    if (text == _seamTexts.end()) {
        text = _seamTexts.emplace(std::string(seam), SeamText()).first;
    }

    (text->second.*field).append(buffer, mark);
    buffer.resize(mark);
}

void SwigInterface::classify(const std::set<std::string>* admitted) {
    _declarations.clear();
    _pending.clear();
    _needed.clear();
    _callbackSlots.clear();
    _specializations.clear();
    _referencedAliases.clear();
    _adoptTemplates.clear();
    _mutableShared.clear();
    _constShared.clear();
    _mutableUses.clear();
    _blockedConstShared.clear();
    _constProxies.clear();
    _sharedProxies.clear();
    _usedEnums.clear();
    _enumDeclarations.clear();
    _blockedEnums.clear();
    _proxies.clear();
    _counted.clear();
    _interfaces.clear();
    _noteUser = DeclarationView();
    _noteUses.clear();
    _containerUses.clear();
    _containers.emplace(_description, _plan);
    collectUses(admitted);
    classifySharedProxies();
    classifyEnums();
    classifyRecords();
    _plan.classify(_proxies, _counted, _sharedProxies, _blockedConstShared, _blockedEnums, _adoptTemplates);

    // Container crossings read the record sets, so instances are noted once they are classified.
    for (const auto& [type, location] : _containerUses) {
        try {
            _containers->note(type, location);
        } catch (const Json::exception& error) {
            throw std::runtime_error(std::format("cannot project SWIG container use '{}': {}", type.spelling(), error.what()));
        }
    }
}

std::set<std::string> SwigInterface::admittedMembers() {
    std::set<std::string> admitted;

    for (const DeclarationView& declaration : _declarations) {
        const std::string identity(declaration.id());

        if (declaration.owner() || !_needed.contains(identity) || !namespaceOf(declaration)) {
            continue;
        }

        if (declaration.kind() == "function") {
            if (boundAnywhere(_plan.bind(declaration))) {
                admitted.insert(identity);
            }
        } else if ((declaration.kind() == "record" || declaration.kind() == "class_template") &&
                   _proxies.contains(identity)) {
            admitRecordMembers(declaration, admitted);
        }
    }

    return admitted;
}

void SwigInterface::admitRecordMembers(const DeclarationView& record, std::set<std::string>& admitted) {
    const bool parameterized = record.kind() == "class_template";

    for (const Json& nestedId : record.json().at("nested")) {
        const DeclarationView nested = _description.declaration(nestedId.get_ref<const std::string&>());

        if (nested && nested.kind() == "record" && nested.access() == "public" && _plan.recordOmission(nested).empty() &&
            (_description.isMarked(nested.json()) || _needed.contains(std::string(nested.id())))) {
            admitRecordMembers(nested, admitted);
        }
    }

    if (!parameterized) {
        for (const DeclarationView& constructor : record.constructors()) {
            std::array<bool, 3> directorConstructor{};

            if (_description.isMarked(constructor.json()) && constructible(record, constructor, directorConstructor) &&
                boundAnywhere(_plan.bind(constructor))) {
                admitted.insert(std::string(constructor.id()));
            }
        }
    }

    const Json facts = record.json().value("facts", Json());
    const bool valueDependency = !_description.isMarked(record.json()) && facts.is_object() &&
        facts.at("standard_layout") == true;

    for (const DeclarationView& field : record.fields()) {
        const bool dependencyField = valueDependency && field.access() == "public" && field.json().at("static") == false;

        if ((_description.isSelectedField(record.json(), field.json()) || dependencyField) &&
            boundAnywhere(_plan.bind(field))) {
            admitted.insert(std::string(field.id()));
        }
    }

    for (const DeclarationView& method : record.methods()) {
        if (_description.isMarked(method.json()) && !_plan.hasLifetimePurpose(method, "Retain") &&
            !_plan.hasLifetimePurpose(method, "Release") && boundAnywhere(_plan.bind(method))) {
            admitted.insert(std::string(method.id()));
        }
    }
}

void SwigInterface::collectUses(const std::set<std::string>* admitted) {
    const auto bound = [&](const DeclarationView& member) {
        return admitted == nullptr || admitted->contains(std::string(member.id()));
    };

    _declarations = _description.declarations();
    std::stable_sort(_declarations.begin(), _declarations.end(), [](const DeclarationView& left, const DeclarationView& right) {
        return baseDepth(left) < baseDepth(right);
    });

    for (const DeclarationView& declaration : _declarations) {
        if (declaration.kind() != "class_template" || !namespaceOf(declaration)) {
            continue;
        }

        if (std::ranges::any_of(declaration.constructors(), [&](const DeclarationView& constructor) {
                return constructor.access() == "public" && _plan.hasLifetimePurpose(constructor, "Adopt");
            })) {
            _adoptTemplates.try_emplace(std::string(declaration.id()), declaration);
        }
    }

    for (const DeclarationView& declaration : _declarations) {
        if (!_description.isMarked(declaration.json())) {
            continue;
        }

        if (declaration.kind() == "alias") {
            const TypeView target = declaration.underlyingType().semantic();
            _noteUser = declaration;
            note(target, declaration.json().value("location", Json()));

            if (target) {
                const auto spelling = _plan.specializationSpelling(target);

                if (spelling && _specializations.contains(*spelling)) {
                    _specializations.at(*spelling).name = declaration.name();
                }
            }
        } else if (declaration.kind() != "record" || !declaration.primaryTemplate()) {
            add(declaration);
        }
    }

    for (size_t position = 0; position < _pending.size(); ++position) {
        const DeclarationView declaration = _pending[position];
        _noteUser = declaration;
        add(declaration.owner());
        add(_description.declaration(Description::scopeRecordIdOf(declaration.json())));

        for (const DeclarationView& base : declaration.bases()) {
            if (!base.primaryTemplate()) {
                add(base);
            }

            if (_seams.split()) {
                _noteUses.emplace_back(declaration, base);
            }
        }

        if (declaration.kind() == "function" && bound(declaration)) {
            noteCallable(declaration, false);
        }

        for (const DeclarationView& method : declaration.methods()) {
            if (_description.isMarked(method.json()) &&
                (bound(method) || _plan.hasLifetimePurpose(method, "Retain") || _plan.hasLifetimePurpose(method, "Release"))) {
                noteCallable(method, method.json().at("static") == false);
            }
        }

        for (const DeclarationView& constructor : declaration.constructors()) {
            if (_description.isMarked(constructor.json()) && bound(constructor)) {
                noteCallable(constructor, false);
            }
        }

        const Json facts = declaration.json().value("facts", Json());
        const bool valueDependency = !_description.isMarked(declaration.json()) && facts.is_object() &&
            facts.at("standard_layout") == true;

        for (const DeclarationView& field : declaration.fields()) {
            if ((_description.isSelectedField(declaration.json(), field.json()) ||
                 (valueDependency && field.access() == "public" && field.json().at("static") == false)) &&
                bound(field)) {
                note(field.type(), field.json().value("location", Json()));
            }
        }
    }
}

void SwigInterface::declareCallbackSlots() {
    if (_seams.split()) {
        std::map<std::string, std::set<size_t>, std::less<>> seamSlots;

        for (const auto& [slot, users] : _callbackSlots) {
            for (const DeclarationView& user : users) {
                seamSlots[std::string(_seams.seamOf(user))].insert(slot);
            }
        }

        for (const auto& [seam, slots] : seamSlots) {
            std::string& contents = _seamTexts[seam].contents;
            contents += "#ifdef SWIGC\n";

            for (const size_t slot : slots) {
                contents += std::format("VOLARY_C_CALLBACK_SLOT({})\n", slot);
            }

            contents += "#endif\n";
        }

        return;
    }

    if (!_callbackSlots.empty()) {
        _contents += "#ifdef SWIGC\n";

        for (const auto& [slot, users] : _callbackSlots) {
            _contents += std::format("VOLARY_C_CALLBACK_SLOT({})\n", slot);
        }

        _contents += "#endif\n";
    }
}

void SwigInterface::classifySharedProxies() {
    _sharedProxies = _mutableShared;

    for (const auto& [identity, pointee] : _constShared) {
        const auto mutableSurface = [&](const DeclarationView& receiver) {
            return receiver && (_mutableUses.contains(receiver.id()) || _plan.hasMutableSurface(receiver));
        };

        bool blocked = mutableSurface(pointee);

        for (const DeclarationView& base : _plan.convertibleBases(pointee)) {
            if (mutableSurface(base)) {
                blocked = true;
                break;
            }
        }

        if (blocked) {
            _blockedConstShared.emplace(identity);
        } else {
            _sharedProxies.try_emplace(identity, pointee);
            _constProxies.emplace(identity);
        }
    }

    // A public derived record of a shared proxy crosses as a shared proxy too.
    for (const DeclarationView& declaration : _declarations) {
        if (declaration.kind() != "record" || declaration.primaryTemplate() ||
            !_needed.contains(std::string(declaration.id())) || _sharedProxies.contains(declaration.id())) {
            continue;
        }

        for (const DeclarationView& base : _plan.convertibleBases(declaration)) {
            const std::string_view baseId = base.id();

            if (_sharedProxies.contains(baseId)) {
                _sharedProxies.try_emplace(std::string(declaration.id()), declaration);

                if (_constProxies.contains(baseId)) {
                    _constProxies.emplace(declaration.id());
                }

                break;
            }
        }
    }

    const auto sharedRoots = _sharedProxies;

    for (const auto& [identity, pointee] : sharedRoots) {
        for (const DeclarationView& base : _plan.convertibleBases(pointee)) {
            if (sharedRoots.contains(base.id()) || _description.isMarked(base.json()) ||
                 std::ranges::any_of(base.methods(), [&](const DeclarationView& method) {
                     return _description.isMarked(method.json());
                 }) ||
                 std::ranges::any_of(base.fields(), [&](const DeclarationView& field) {
                     return _description.isSelectedField(base.json(), field.json());
                 })) {
                _sharedProxies.try_emplace(std::string(base.id()), base);

                if (_constProxies.contains(identity)) {
                    _constProxies.emplace(base.id());
                }
            }
        }
    }
}

bool SwigInterface::declareSharedProxies() {
    for (const auto& [identity, pointee] : _sharedProxies) {
        if (!_plan.lifetimeMethods(pointee).second.empty()) {
            _run.report->error(pointee.json().value("location", Json()),
                               std::format("SWIG cannot mix shared and intrusive ownership for '{}'", pointee.qualifiedName()));
            return false;
        }

        const size_t mark = _contents.size();
        _contents += std::format("%shared_ptr({})\n", pointee.qualifiedName());
        // SWIG 4.5 C tests the wrapper storage address, which stays
        // non-null for an empty native shared pointer.
        const std::string_view family = SwigPolicy::get().sharedPointerFamily();
        const std::string_view qualified = pointee.qualifiedName();
        _contents += std::format("#ifdef SWIGC\n%typemap(out) {}<{}>, {}<const {}> %{{\n"
                                 "  const auto& owner = *(&$1);\n"
                                 "  $result = (owner ? new $1_ltype(owner) : nullptr);\n%}}\n",
                                 family, qualified, family, qualified);

        // A field getter or reference result hands C its own copy, as a value result does, never the native storage.
        for (const std::string_view constness : {"", "const "}) {
            _contents += std::format("%typemap(out) const {0}<{1}{2}>& %{{\n"
                                     "  $result = (*$1 ? new {0}<{1}{2}>(*$1) : nullptr);\n%}}\n",
                                     family, constness, qualified);
        }

        _contents += "#endif\n";
        _contents += std::format("#ifdef SWIGPYTHON\nVOLARY_SHARED_ELEMENT({})\n#endif\n", qualified);
        route(_contents, mark, _seams.seamOf(pointee), &SeamText::contents);
    }

    return true;
}

void SwigInterface::classifyEnums() {
    const auto renameEnumerators = [&](const DeclarationView& enumeration) {
        std::string scope(enumeration.qualifiedName());

        if (enumeration.json().value("scoped", false)) {
            scope += "::";
        } else if (scope.ends_with(enumeration.name())) {
            scope.resize(scope.size() - enumeration.name().size());
        }

        for (const DeclarationView& enumerator : enumeration.enumerators()) {
            renameHostKeywords(enumerator.name(), scope + std::string(enumerator.name()), NameScope::Module, true);
        }
    };

    // A9: a byte enum crosses as unsigned char through BYTE_ENUM in Policy.i, never as a host enum.
    for (const DeclarationView& declaration : _declarations) {
        if (declaration.kind() != "enum" ||
            SwigPolicy::get().isByteEnum(declaration.qualifiedName())) {
            continue;
        }

        const bool marked = _description.isMarked(declaration.json());
        const auto scope = namespaceOf(declaration);

        if (!scope) {
            if (marked) {
                warnOmitted(declaration, "nested and anonymous enum declarations are unsupported");
            }

            const DeclarationView scopeOwner = _description.declaration(Description::scopeRecordIdOf(declaration.json()));
            bool ownerOmitted = false;

            if (scopeOwner) {
                const DeclarationView outermost = outermostRecordOf(scopeOwner);
                ownerOmitted = !_needed.contains(std::string(outermost.id())) || !_plan.recordOmission(outermost).empty();
            }

            if (!CodeText::isCIdentifier(declaration.name()) || declaration.access() != "public" ||
                !enumOf(declaration, false) || ownerOmitted) {
                _blockedEnums.emplace(declaration.id());
            } else {
                renameEnumerators(declaration);
            }

            continue;
        }

        const auto body = enumOf(declaration, marked);

        if (body) {
            renameHostKeywords(declaration.name(), declaration.qualifiedName(), NameScope::Module, true);
            renameEnumerators(declaration);
            appendScoped(_enumDeclarations[std::string(declaration.id())], declaration, *scope, *body);

            if (marked) {
                _usedEnums.emplace(declaration.id());
            }
        } else {
            _blockedEnums.emplace(declaration.id());
        }
    }
}

void SwigInterface::classifyRecords() {
    const auto emittable = [&](const DeclarationView& record) {
        if (!_plan.recordOmission(record).empty()) {
            return false;
        }

        if (record.kind() != "class_template") {
            return true;
        }

        return std::ranges::all_of(record.json().at("params"), [](const Json& parameter) {
            return parameter.at("kind") == "type" && parameter.at("pack") != true &&
                   CodeText::isCIdentifier(std::string(swigTextFact(parameter, "name"))) &&
                   !swigIsPresent(parameter, "default");
        });
    };

    for (const DeclarationView& declaration : _declarations) {
        const std::string identity(declaration.id());

        if ((declaration.kind() != "record" && declaration.kind() != "class_template") || declaration.owner() ||
            !_needed.contains(identity)) {
            continue;
        }

        bool proxy = emittable(declaration);
        DeclarationView nested = declaration;

        while (proxy && !namespaceOf(nested)) {
            const DeclarationView scopeOwner = _description.declaration(Description::scopeRecordIdOf(nested.json()));
            proxy = scopeOwner && scopeOwner.kind() == "record" && nested.kind() == "record" &&
                    nested.access() == "public" && _needed.contains(std::string(scopeOwner.id())) && emittable(scopeOwner);
            nested = scopeOwner;
        }

        if (proxy) {
            _proxies.emplace(identity);
        }
    }

    for (auto& [type, item] : _specializations) {
        const DeclarationView primary = item.declaration.primaryTemplate();

        if (!primary || !_proxies.contains(primary.id())) {
            continue;
        }

        std::string name = item.name;
        const auto arguments = item.declaration.json().find("args");

        if (name.empty() && arguments != item.declaration.json().end() && arguments->is_array()) {
            std::string generated(item.declaration.name());

            for (const Json& argument : *arguments) {
                std::string fragment;

                if (argument.at("kind") == "type") {
                    fragment = SwigHostNames::nameFragment(swigTextFact(argument.at("type"), "canonical"));
                }

                if (fragment.empty()) {
                    generated.clear();
                    break;
                }

                generated += fragment;
            }

            name = generated;
        }

        if (name.empty()) {
            warnOmitted(item.declaration, "template specialization arguments cannot form a SWIG name");
            continue;
        }

        item.name = SwigHostNames::instanceSpelling(name);
        _proxies.emplace(item.declaration.id());
    }

    for (const DeclarationView& declaration : _declarations) {
        if (declaration.kind() == "record" && !declaration.primaryTemplate() && _proxies.contains(declaration.id()) &&
            !_plan.lifetimeMethods(declaration).second.empty()) {
            _counted.emplace(declaration.id());
        }
    }

    classifyInterfaces();
}

void SwigInterface::classifyInterfaces() {
    for (const DeclarationView& declaration : _declarations) {
        if (declaration.kind() != "record" || declaration.primaryTemplate() || !_proxies.contains(declaration.id())) {
            continue;
        }

        const auto bases = crossingBasesOf(declaration, nullptr);

        if (!bases || bases->size() < 2) {
            continue;
        }

        for (const CrossingBase& base : *bases) {
            if (interfaceEligible(base.declaration)) {
                _interfaces.emplace(base.declaration.id());
            }
        }
    }
}

std::vector<std::vector<DeclarationView>> SwigInterface::groupedOverloads() {
    std::vector<std::vector<DeclarationView>> overloadSets;
    std::map<std::string, size_t> setOfName;
    const auto group = [&](const std::string& key, const DeclarationView& callable) {
        if (!_description.isMarked(callable.json()) || _plan.hasLifetimePurpose(callable, "Retain") ||
            _plan.hasLifetimePurpose(callable, "Release") || !boundAnywhere(_plan.bind(callable))) {
            return;
        }

        const auto [entry, inserted] = setOfName.try_emplace(key, overloadSets.size());

        if (inserted) {
            overloadSets.emplace_back();
        }

        overloadSets[entry->second].push_back(callable);
    };

    for (const DeclarationView& declaration : _declarations) {
        const std::string identity(declaration.id());

        if (!_needed.contains(identity)) {
            continue;
        }

        if (declaration.kind() == "function" && !declaration.owner() && namespaceOf(declaration)) {
            group(std::format("::{}", declaration.name()), declaration);
        } else if ((declaration.kind() == "record" || declaration.kind() == "class_template") &&
                   _proxies.contains(identity)) {
            for (const DeclarationView& method : declaration.methods()) {
                group(std::format("{}::{}", identity, method.name()), method);
            }

            for (const DeclarationView& constructor : declaration.constructors()) {
                group(std::format("{}::<constructor>", identity), constructor);
            }
        }
    }

    for (const auto& [type, item] : _specializations) {
        for (const DeclarationView& method : item.declaration.methods()) {
            group(std::format("{}::{}", type, method.name()), method);
        }
    }

    return overloadSets;
}

void SwigInterface::declareOverloads() {
    size_t longSize = 0;
    const Json::json_pointer longFact("/target/builtins/long/size");

    if (_description.description().contains(longFact) && _description.description().at(longFact).is_number_unsigned()) {
        longSize = _description.description().at(longFact).get<size_t>();
    }

    _names.classifyOverloads(groupedOverloads(), longSize, _plan);

    for (const OverloadNote& note : _names.overloadNotes()) {
        warnOmitted(note.callable, note.reason, note.targets);
    }
}

void SwigInterface::declareHostNames() {
    std::set<std::string> namespaces;
    std::set<std::string> globals;

    for (const DeclarationView& declaration : _declarations) {
        if (declaration.owner() || !_needed.contains(std::string(declaration.id()))) {
            continue;
        }

        const Json& scopes = declaration.json().at("scopes");

        if (scopes.empty()) {
            if (declaration.kind() == "function" && CodeText::isCIdentifier(declaration.name())) {
                globals.emplace(declaration.name());
            }

            continue;
        }

        const std::string outer(swigTextFact(scopes.front(), "name"));

        if (scopes.front().at("kind") == "namespace" && CodeText::isCIdentifier(outer) && outer != "std") {
            namespaces.insert(outer);
        }
    }

    if (!namespaces.empty() || !globals.empty()) {
        _contents += "#if defined(SWIGCSHARP)\n";

        for (const std::string& scope : namespaces) {
            _contents += std::format(CSHARP_RENAME, "%$isfunction", std::format("^{}::", scope));
            _contents += std::format(CSHARP_RENAME, "%$isvariable", std::format("^{}::", scope));
        }

        for (const std::string& global : globals) {
            _contents += std::format(CSHARP_RENAME, "%$isfunction", std::format("^{}$", global));
        }

        _contents += "#endif\n";
    }

    std::map<std::string, std::pair<size_t, std::set<std::string>>> pythonCallables;
    const auto count = [&](const std::string& key, std::string qualified) {
        auto& [callables, names] = pythonCallables[key];
        ++callables;
        names.insert(std::move(qualified));
    };
    const auto pythonBound = [&](const DeclarationView& callable) {
        return boundHosts(callable)[static_cast<size_t>(SwigHost::Python)];
    };

    for (const DeclarationView& declaration : _declarations) {
        const std::string identity(declaration.id());

        if (declaration.owner() || !_needed.contains(identity)) {
            continue;
        }

        if (declaration.kind() == "function" && namespaceOf(declaration) && pythonBound(declaration)) {
            count(std::format("::{}", declaration.name()), std::string(declaration.qualifiedName()));
        }

        const bool parameterized = declaration.kind() == "class_template";

        if ((declaration.kind() != "record" && !parameterized) || !_proxies.contains(identity)) {
            continue;
        }

        for (const DeclarationView& method : declaration.methods()) {
            if (_description.isMarked(method.json()) && !_plan.hasLifetimePurpose(method, "Retain") &&
                !_plan.hasLifetimePurpose(method, "Release") && pythonBound(method)) {
                count(std::string(method.qualifiedName()), std::string(method.qualifiedName()));
            }
        }

        if (parameterized) {
            continue;
        }

        const std::string constructorName = std::format("{}::{}", declaration.qualifiedName(), declaration.name());

        if (emitsImplicitConstructor(declaration)) {
            count(constructorName, constructorName);
        }

        for (const DeclarationView& constructor : declaration.constructors()) {
            std::array<bool, 3> directorConstructor{};

            if (_description.isMarked(constructor.json()) &&
                constructible(declaration, constructor, directorConstructor) && pythonBound(constructor) &&
                (!hostCondition(directorConstructor) || directorConstructor[static_cast<size_t>(SwigHost::Python)])) {
                count(constructorName, constructorName);
            }
        }
    }

    for (const auto& [key, entry] : pythonCallables) {
        if (entry.first < 2) {
            continue;
        }

        for (const std::string& qualified : entry.second) {
            _contents += std::format("#if defined(SWIGPYTHON)\n%feature(\"kwargs\", \"0\") {};\n#endif\n", qualified);
        }
    }
}

void SwigInterface::declareReferencedAliases() {
    for (const auto& [identity, alias] : _referencedAliases) {
        const auto scope = namespaceOf(alias.first);

        if (scope) {
            const size_t mark = _contents.size();
            appendScoped(_contents, alias.first, *scope, std::format("typedef {} {};\n", alias.second, alias.first.name()));
            route(_contents, mark, _seams.seamOf(alias.first), &SeamText::contents);
        }
    }
}

void SwigInterface::declareAdoptTemplates() {
    for (const auto& [identity, adopt] : _adoptTemplates) {
        const size_t mark = _contents.size();
        appendScoped(_contents, adopt, *namespaceOf(adopt),
                         std::format("template <typename T> class {} {{}};\n", adopt.name()));
        route(_contents, mark, _seams.seamOf(adopt), &SeamText::contents);
    }
}

void SwigInterface::declareRecordsAndFunctions() {
    if (!_seams.split()) {
        _contents += "%feature(\"flatnested\");\n";
    }

    for (const DeclarationView& declaration : _declarations) {
        if (declaration.kind() == "enum" || declaration.owner() || !_needed.contains(std::string(declaration.id()))) {
            continue;
        }

        const size_t contentsMark = _contents.size();
        const size_t bindingsMark = _bindings.size();
        const size_t lifetimeMark = _lifetimeDirectives.size();
        declareTopLevel(declaration);
        const std::string_view seam = _seams.seamOf(declaration);
        route(_contents, contentsMark, seam, &SeamText::contents);
        route(_bindings, bindingsMark, seam, &SeamText::bindings);
        route(_lifetimeDirectives, lifetimeMark, seam, &SeamText::lifetimeDirectives);
    }

    _recordBefore.clear();
    _recordAfter.clear();
}

void SwigInterface::declareTopLevel(const DeclarationView& declaration) {
    const auto scope = namespaceOf(declaration);

    if (!scope) {
        if (std::ranges::any_of(declaration.json().at("scopes"), [](const Json& scopeEntry) {
                return scopeEntry.at("kind") == "record" || scopeEntry.at("kind") == "class_template";
            })) {
            return;
        }

        warnOmitted(declaration, "nested and anonymous declaration scopes are unsupported");
        return;
    }

    const bool record = declaration.kind() == "record" || declaration.kind() == "class_template";
    _recordBefore.clear();
    _recordAfter.clear();
    std::optional<std::string> body;
    std::array<bool, 3> hosts = EVERY_HOST;

    if (record) {
        body = recordOf(declaration);
    } else if (declaration.kind() == "function") {
        const auto callable = declareCallable(declaration, {});
        hosts = boundHosts(declaration);

        if (callable) {
            body = callable->prototype;
            _recordBefore += callable->directives;
        }
    } else {
        warnOmitted(declaration, "declaration kind is unsupported");
    }

    if (!body || !_names.declare(declaration, hosts, {})) {
        return;
    }

    if (declaration.kind() != "class_template") {
        renameHostKeywords(declaration.name(), declaration.qualifiedName(), NameScope::Module,
                           declaration.kind() == "record");
    }

    if (declaration.kind() == "record") {
        renameHostKeywords(declaration.name(), std::format("{}::{}", declaration.qualifiedName(), declaration.name()),
                           NameScope::Module, true);
    }

    if (declaration.kind() == "class_template") {
        _contents += std::format("%feature(\"valuewrapper\") {};\n", declaration.qualifiedName());
        _emittedTemplates.emplace(declaration.id());
    }

    if (record) {
        _emittedRecords.emplace(declaration.id());
        *body = docComment(declaration.json().value("doc", Json()), {}) + *body;
    }

    if (declaration.kind() == "record") {
        declareRecordMembers(declaration);
    }

    if (_interfaces.contains(declaration.id())) {
        _contents += std::format("#if defined(SWIGCSHARP)\n%interface_impl({});\n#endif\n",
                                 declaration.qualifiedName());
    }

    _bindings += _recordBefore;
    appendScoped(_bindings, declaration, *scope, *body);
    _bindings += _recordAfter;
}

void SwigInterface::declareRecordMembers(const DeclarationView& declaration) {
    const Json& facts = declaration.json().at("facts");
    const Json& defaultConstructor = facts.at("special_members").at("default_constructor");

    if (defaultConstructor.at("exists") != true || defaultConstructor.at("deleted") != false ||
        defaultConstructor.at("access") != "public" || defaultConstructor.at("resolution") != "success") {
        _contents += std::format("%feature(\"valuewrapper\") {};\n", declaration.qualifiedName());
    }

    declareBaseConversions(declaration);

    declareDirector(declaration);
    declareCounted(declaration);
}

void SwigInterface::declareBaseConversions(const DeclarationView& declaration) {
    const std::string_view derived = declaration.qualifiedName();
    const std::vector<DeclarationView> directBases = declaration.bases();
    static const std::set<std::string, std::less<>> sNoBases;
    const auto crossing = _crossingBases.find(declaration.id());
    const std::set<std::string, std::less<>>* crossingBases = &sNoBases;

    if (crossing != _crossingBases.end()) {
        crossingBases = &crossing->second;
    }

    for (const DeclarationView& base : _plan.convertibleBases(declaration)) {
        if (!CodeText::isCIdentifier(base.name()) || base.qualifiedName().empty()) {
            continue;
        }

        const bool direct = std::ranges::any_of(directBases, [&](const DeclarationView& directBase) {
            return directBase.id() == base.id();
        });

        if ((direct && !crossingBases->contains(base.id())) ||
            (!direct && (!_proxies.contains(base.id()) || base.primaryTemplate()))) {
            continue;
        }

        const bool sharedConversion = _sharedProxies.contains(declaration.id()) && _sharedProxies.contains(base.id());
        const bool rawConversion = !_sharedProxies.contains(declaration.id()) && !_sharedProxies.contains(base.id());

        if (!sharedConversion && !rawConversion) {
            continue;
        }

        const std::string asName = "as" + SwigHostNames::proxyName(_description, base);

        if (!_names.reserve(asName, derived, SwigHost::C, declaration.json().value("location", Json()))) {
            continue;
        }

        if (sharedConversion) {
            const std::string_view family = SwigPolicy::get().sharedPointerFamily();
            std::string_view sourceConst;
            std::string_view targetConst;

            if (_constProxies.contains(declaration.id())) {
                sourceConst = "const ";
            }

            if (!sourceConst.empty() || _constProxies.contains(base.id())) {
                targetConst = "const ";
            }

            _contents += std::format("#ifdef SWIGC\n%extend {} {{\n    static {}<{}{}> {}({}<{}{}> source) "
                                     "{{ return source; }}\n}}\n#endif\n",
                                     derived, family, targetConst, base.qualifiedName(), asName, family, sourceConst,
                                     derived);
        } else {
            _contents += std::format("#ifdef SWIGC\n%extend {} {{\n"
                                     "    {} *{}() {{ return $self; }}\n}}\n#endif\n",
                                     derived, base.qualifiedName(), asName);
        }
    }
}

void SwigInterface::declareDirector(const DeclarationView& declaration) {
    const auto hosts = directorHosts(declaration);
    const auto condition = hostCondition(hosts);

    if (!condition) {
        return;
    }

    _contents += std::format("#if {}\n%feature(\"director\") {};\n#endif\n", *condition, declaration.qualifiedName());

    if (!hosts[static_cast<size_t>(SwigHost::CSharp)]) {
        return;
    }

    std::string directorReturns;

    for (const DeclarationView& method : declaration.methods()) {
        if (method.json().at("pure") != true &&
            !(method.json().at("virtual") == true && _description.isMarked(method.json()))) {
            continue;
        }

        if (!assess(method).hosts[static_cast<size_t>(SwigHost::CSharp)]) {
            continue;
        }

        const TypeView result = method.returnType();
        const SwigDirectorReturn returnKind = _plan.directorReturnKind(_plan.cross(result, SwigSite::DirectorResult));
        std::string_view macro;

        if (returnKind == SwigDirectorReturn::Scalar) {
            macro = "VOLARY_DIRECTOR_SCALAR";
        } else if (returnKind == SwigDirectorReturn::Value) {
            macro = "VOLARY_DIRECTOR_VALUE";
        }

        std::string spelling = _plan.typeDeclaration(result, {}, true).value_or(std::string());

        while (!spelling.empty() && spelling.back() == ' ') {
            spelling.pop_back();
        }

        if (spelling.starts_with("::")) {
            spelling.erase(0, 2);
        }

        if (macro.empty() || spelling.empty() || !_directorReturns.insert(spelling).second) {
            continue;
        }

        directorReturns += std::format("{}({})\n", macro, spelling);
        TypeView object = result.semantic();

        if (object.kind() == "lvalue_reference" || object.kind() == "rvalue_reference") {
            object = object.referee().semantic();
        }

        // M4: VOLARY_DIRECTOR_VALUE extends the result type with an internal C# copy member.
        if (const DeclarationView returned = object.declaration()) {
            for (const std::string_view member : {"swigDirectorCopy", "SwigDirectorCopy"}) {
                _names.reserve(member, returned.qualifiedName(), SwigHost::CSharp, method.json().value("location", Json()));
            }
        }
    }

    if (!directorReturns.empty()) {
        _contents += "#if defined(SWIGCSHARP)\n" + directorReturns + "#endif\n";
    }
}

std::array<bool, 3> SwigInterface::directorHosts(const DeclarationView& declaration) {
    if (!namespaceOf(declaration) || !_plan.wantsDirector(declaration)) {
        return {};
    }

    // SWIG 4.5.1 with -outfile nests SwigImpl, which a C# director delegate then cannot name.
    std::array<bool, 3> hosts{false, !_interfaces.contains(declaration.id()), true};

    for (const DeclarationView& method : declaration.methods()) {
        if (method.json().at("pure") != true) {
            continue;
        }

        if (_plan.hasLifetimePurpose(method, "Retain") || _plan.hasLifetimePurpose(method, "Release")) {
            return {};
        }

        const auto memberHosts = assess(method).hosts;

        for (size_t host = 0; host < hosts.size(); ++host) {
            hosts[host] = hosts[host] && memberHosts[host];
        }
    }

    return hosts;
}

void SwigInterface::declareCounted(const DeclarationView& declaration) {
    const auto [retain, release] = _plan.lifetimeMethods(declaration);

    if (release.empty()) {
        return;
    }

    const std::string_view qualified = declaration.qualifiedName();
    const size_t separator = retain.rfind("::");
    const std::string owner = retain.substr(0, separator);
    const std::string retainName = retain.substr(separator + 2);
    _contents += std::format("%unrefobject {} \"{};\";\n", qualified, lifetimeCall("$this", release));
    _contents += std::format("VOLARY_COUNTED({}, {}, {})\n", qualified, owner, retainName);

    for (const auto& [identity, adopt] : _adoptTemplates) {
        _contents += std::format("VOLARY_REF({}, {}, {}, {})\n", adopt.qualifiedName(), qualified, owner, retainName);
    }
}

void SwigInterface::declareEnums() {
    for (const DeclarationView& declaration : _declarations) {
        const std::string identity(declaration.id());

        if (declaration.kind() == "enum" && (_usedEnums.contains(identity) || _needed.contains(identity)) &&
            _enumDeclarations.contains(identity) && _names.declare(declaration, EVERY_HOST, {})) {
            const size_t mark = _contents.size();
            _contents += _enumDeclarations.at(identity);
            route(_contents, mark, _seams.seamOf(declaration), &SeamText::contents);
            const bool scoped = declaration.json().value("scoped", false);

            for (const DeclarationView& enumerator : declaration.enumerators()) {
                std::string flatName(enumerator.name());

                if (scoped) {
                    flatName = std::format("{}_{}", declaration.name(), enumerator.name());
                }

                _names.reserve(flatName, {}, SwigHost::C,
                               enumerator.json().value("location", declaration.json().value("location", Json())));
            }
        }
    }
}

void SwigInterface::renameNestedNames() {
    for (const DeclarationView& declaration : _declarations) {
        if (!_needed.contains(std::string(declaration.id()))) {
            continue;
        }

        const DeclarationView scopeOwner = _description.declaration(Description::scopeRecordIdOf(declaration.json()));

        if (!scopeOwner || !CodeText::isCIdentifier(scopeOwner.name()) || !CodeText::isCIdentifier(declaration.name())) {
            continue;
        }

        const DeclarationView outermost = outermostRecordOf(scopeOwner);

        if (!_emittedRecords.contains(std::string(outermost.id()))) {
            continue;
        }

        const std::string renamed = SwigHostNames::proxyName(_description, declaration);
        reserveName(renamed, declaration.json().value("location", Json()));
        const size_t mark = _contents.size();
        _contents += std::format("%rename({}) {};\n", renamed, declaration.qualifiedName());
        route(_contents, mark, _seams.seamOf(outermost), &SeamText::contents);
    }
}

void SwigInterface::instantiateTemplates() {
    std::map<std::string, std::set<std::string>> ignoredNames;
    std::map<std::string, std::string> ignoreDirectives;
    const auto emitted = [&](const Specialization& item) {
        const DeclarationView primary = item.declaration.primaryTemplate();
        return primary && _emittedTemplates.contains(std::string(primary.id())) && _proxies.contains(item.declaration.id());
    };

    for (const auto& [type, item] : _specializations) {
        if (emitted(item)) {
            checkSpecializationMembers(type, item, ignoredNames[type], ignoreDirectives[type]);
        }
    }

    std::map<std::string, LifetimeBinding> specializationLifetimes;

    for (const auto& [type, item] : _specializations) {
        if (emitted(item)) {
            const size_t mark = _lifetimeDirectives.size();
            specializationLifetimes[type] = bindSpecializationLifetimes(type, item, ignoredNames[type]);
            route(_lifetimeDirectives, mark, _seams.seamOf(item.declaration), &SeamText::lifetimeDirectives);
        }
    }

    declareLifetimeMembers();
    std::set<std::string, std::less<>> containerTargets;

    for (const auto& [identity, instance] : _containers->instanceTable()) {
        _admittedContainers.insert(identity);

        if (instance.form != SwigContainers::Form::Template) {
            continue;
        }

        reserveName(instance.name, instance.location);
        containerTargets.insert(instance.spelling);
        const auto members = _lifetimes.members().find("container:" + identity);

        if (members != _lifetimes.members().end()) {
            const size_t mark = _containerHostMembers.size();
            _containerHostMembers += SwigLifetimes::hostMembers(members->second, false);
            route(_containerHostMembers, mark, instanceSeam(identity), &SeamText::containerHostMembers);
        }
    }

    for (const auto& [type, item] : _specializations) {
        if (emitted(item)) {
            const size_t mark = _specializationTemplates.size();
            declareSpecialization(type, item, specializationLifetimes[type], ignoreDirectives[type], containerTargets);
            route(_specializationTemplates, mark, _seams.seamOf(item.declaration), &SeamText::specializationTemplates);
        }
    }
}

void SwigInterface::checkSpecializationMembers(const std::string& type, const Specialization& item,
                                               std::set<std::string>& ignored, std::string& ignoreDirectives) {
    const DeclarationView primary = item.declaration.primaryTemplate();
    const auto emitted = _templateMembers.find(std::string(primary.id()));

    if (emitted == _templateMembers.end()) {
        return;
    }

    CheckedMembers checked;

    for (const DeclarationView& method : item.declaration.methods()) {
        const std::string signature(swigTextFact(method.json(), "signature_key"));

        if (method.json().at("ref_qualifier") == "rvalue") {
            continue;
        }

        if (!emitted->second.contains(signature) && !emitted->second.contains(std::string(method.name()))) {
            continue;
        }

        checked.emplace_back(method, omissionReason(_plan.bind(method)));
        const auto overloads = _names.hostExclusions().find(std::string(method.id()));
        ParameterText text;

        // The pattern declares instance members once, so a per-host overload exclusion ignores this instance's signature.
        if (overloads != _names.hostExclusions().end() && !assessParameters(method, _plan.bind(method), text)) {
            std::string condition;

            for (const std::string& host : overloads->second) {
                std::string macro = host;
                std::ranges::transform(macro, macro.begin(), [](unsigned char character) {
                    return static_cast<char>(std::toupper(character));
                });

                if (!condition.empty()) {
                    condition += " || ";
                }

                condition += std::format("defined(SWIG{})", macro);
            }

            std::string_view target = type;

            if (target.starts_with("::")) {
                target.remove_prefix(2);
            }

            ignoreDirectives += std::format("#if {}\n%ignore {}::{}({}){};\n#endif\n", condition, target,
                                            method.name(), text.plain, swigCallableQualifiers(method.json()));
        }
    }

    checkSpecializationFields(type, item, emitted->second, checked, ignored, ignoreDirectives);
}

void SwigInterface::checkSpecializationFields(const std::string& type, const Specialization& item,
                                              const std::set<std::string>& emitted, CheckedMembers& checked,
                                              std::set<std::string>& ignored, std::string& ignoreDirectives) {
    for (const DeclarationView& field : item.declaration.fields()) {
        if (!emitted.contains(std::string(field.name()))) {
            continue;
        }

        checked.emplace_back(field, omissionReason(_plan.bind(field)));
    }

    std::string_view target = type;

    if (target.starts_with("::")) {
        target.remove_prefix(2);
    }

    for (const auto& [member, reason] : checked) {
        if (!reason.empty() && ignored.emplace(member.name()).second) {
            ignoreDirectives += std::format("%ignore {}::{};\n", target, member.name());
        }
    }

    for (const auto& [member, reason] : checked) {
        if (!reason.empty()) {
            warnOmitted(member, reason);
        } else if (ignored.contains(std::string(member.name()))) {
            warnOmitted(member, "another overload of this name has no host representation; every overload of the "
                                "name is ignored");
        }
    }
}

LifetimeBinding SwigInterface::bindSpecializationLifetimes(const std::string& type, const Specialization& item,
                                                           const std::set<std::string>& ignored) {
    LifetimeBinding lifetime;
    const DeclarationView primary = item.declaration.primaryTemplate();
    const auto members = _templateLifetimeMembers.find(std::string(primary.id()));

    if (members == _templateLifetimeMembers.end()) {
        return lifetime;
    }

    for (const DeclarationView& method : item.declaration.methods()) {
        if (!_description.isMarked(method.json()) || method.json().at("ref_qualifier") == "rvalue" ||
            !members->second.contains(std::string(swigTextFact(method.json(), "signature_key"))) ||
            ignored.contains(std::string(method.name()))) {
            continue;
        }

        const SwigBinding& planned = _plan.bind(method);

        if (!boundAnywhere(planned) || planned.edges.empty() || !storedAs(planned.result, SwigStorage::View)) {
            continue;
        }

        const auto binding = lifetimeBinding(item.declaration, method, planned.edges);

        if (!binding) {
            _run.report->error(method.json().value("location", Json()),
                               std::format("SWIG cannot keep '{}' of '{}' alive", method.name(), type));
            continue;
        }

        lifetime.before += binding->before;
        lifetime.after += binding->after;
    }

    return lifetime;
}

void SwigInterface::declareLifetimeMembers() {
    for (const DeclarationView& declaration : _declarations) {
        const std::string identity(declaration.id());

        if (declaration.kind() != "record" || declaration.primaryTemplate()) {
            continue;
        }

        const auto found = _lifetimes.members().find(identity);
        const bool inheritedDeferredOwner = csharpBaseChainHas(identity, &HostMembers::deferredOwner);

        if (found == _lifetimes.members().end() && !inheritedDeferredOwner) {
            continue;
        }

        HostMembers declared;

        if (found != _lifetimes.members().end()) {
            declared = found->second;
        }

        declared.target = declaration.qualifiedName();
        declared.inheritedDeferredOwner = inheritedDeferredOwner;
        declared.deferredOwner = declared.deferredOwner && !inheritedDeferredOwner;
        declared.owner = declared.owner && !csharpBaseChainHas(identity, &HostMembers::owner);
        declared.heldOwner = declared.heldOwner && !csharpBaseChainHas(identity, &HostMembers::heldOwner);
        declared.kept = declared.kept && !csharpBaseChainHas(identity, &HostMembers::kept);
        declared.held = declared.held && !csharpBaseChainHas(identity, &HostMembers::held);
        declared.grouped = declared.grouped && !csharpBaseChainHas(identity, &HostMembers::grouped);

        if (!declared.owner && !declared.heldOwner && !declared.kept && !declared.held &&
            !declared.grouped && !declared.deferredOwner && !declared.inheritedDeferredOwner) {
            continue;
        }

        const auto bases = _csharpBases.find(identity);
        const bool derived = bases != _csharpBases.end() && !bases->second.empty();
        const size_t mark = _contents.size();
        _contents += SwigLifetimes::hostMembers(declared, derived);
        route(_contents, mark, _seams.seamOf(declaration), &SeamText::contents);
    }

    for (const auto& [identity, owner] : _lifetimes.retainOwners()) {
        const std::string_view qualified = owner.qualifiedName();
        const std::string& retain = _plan.lifetimeMethods(owner).first;
        const size_t mark = _contents.size();
        _contents += std::format("%newobject {}::swigRetain;\n#if defined(SWIGCSHARP)\n"
                                 "%csmethodmodifiers {}::swigRetain \"internal\";\n#endif\n",
                                 qualified, qualified);
        _contents += std::format("%extend {} {{\n    {}* swigRetain() {{\n        {};\n        return $self;\n"
                                 "    }}\n}}\n",
                                 qualified, qualified, lifetimeCall("$self", retain));
        route(_contents, mark, _seams.seamOf(owner), &SeamText::contents);
    }

    for (auto& [seam, text] : _seamTexts) {
        text.contents += text.lifetimeDirectives;
        text.lifetimeDirectives.clear();
    }

    _contents += _lifetimeDirectives;
}

void SwigInterface::declareSpecialization(const std::string& type, const Specialization& item,
                                          const LifetimeBinding& lifetime, const std::string& ignoreDirectives,
                                          const std::set<std::string, std::less<>>& containerTargets) {
    std::string_view target = type;

    if (target.starts_with("::")) {
        target.remove_prefix(2);
    }

    reserveName(item.name, item.location);
    HostMembers declared;
    bool hasMembers = false;

    for (const std::string& key : {"specialization:" + item.identity, std::string(item.declaration.id()),
                                   std::string(item.declaration.primaryTemplate().id())}) {
        const auto members = _lifetimes.members().find(key);

        if (members == _lifetimes.members().end()) {
            continue;
        }

        hasMembers = true;
        declared.owner |= members->second.owner;
        declared.heldOwner |= members->second.heldOwner;
        declared.kept |= members->second.kept;
        declared.held |= members->second.held;
        declared.grouped |= members->second.grouped;
        declared.deferredOwner |= members->second.deferredOwner;
    }

    if (hasMembers && !containerTargets.contains(target)) {
        declared.target = target;
        _specializationTemplates += SwigLifetimes::hostMembers(declared, false);
    }

    _specializationTemplates += lifetime.before;
    _specializationTemplates += ignoreDirectives;
    _specializationTemplates += std::format("%template({}) {};\n", item.name, target);
    _specializationTemplates += lifetime.after;
}

void SwigInterface::add(const DeclarationView& target) {
    if (target && !_plan.isAdoptTemplate(target) && _needed.emplace(target.id()).second) {
        _pending.push_back(target);
    }
}

void SwigInterface::note(const TypeView& use, const Json& location) {
    if (!use || !_plan.typeDeclaration(use, {}, true, true)) {
        return;
    }

    Description::visitTypes(use.json(), [&](const Description::TypeEdge& edge) {
        noteSeamUse(edge);
        const TypeView type(_description, edge.node);

        if (type.kind() == "alias" &&
            SwigPolicy::get().hasAlias(swigTextFact(type.json(), "qualified"))) {
            return false;
        }

        const TypeView smart = _plan.sharedPointee(type);

        if (smart) {
            const DeclarationView pointee = smart.semantic().declaration();
            add(pointee);

            if (smart.isConst()) {
                _constShared.try_emplace(std::string(pointee.id()), pointee);
            } else {
                _mutableShared.try_emplace(std::string(pointee.id()), pointee);
                _mutableUses.emplace(pointee.id());
            }

            return true;
        }

        TypeView indirect = type.pointee();

        if (!indirect) {
            indirect = type.referee();
        }

        if (indirect && !indirect.isConst() && indirect.semantic().kind() == "record") {
            _mutableUses.emplace(indirect.semantic().id());
        }

        _containerUses.emplace_back(type, location);
        const DeclarationView target = type.declaration();

        if (target && type.kind() == "alias" &&
            !SwigPolicy::get().hasAlias(target.qualifiedName())) {
            const auto alias = SwigPolicy::get().registeredAlias(target.underlyingType());

            if (alias) {
                _referencedAliases.try_emplace(std::string(target.id()), target, alias->canonical);
            }

            const TypeView base = type.semantic();
            const DeclarationView specialization = base.declaration();

            if (target.kind() == "alias" && specialization.primaryTemplate() &&
                !_plan.isAdoptTemplate(specialization.primaryTemplate()) && primarySelected(base, _plan) &&
                !SwigPolicy::get().isContainer(swigTextFact(base.json(), "qualified"))) {
                const auto name = _plan.specializationSpelling(base);

                if (name) {
                    add(specialization.primaryTemplate());
                    auto [entry, inserted] = _specializations.try_emplace(
                        *name, Specialization{std::string(target.name()), specialization,
                                              std::string(swigTextFact(base.json(), "unqualified_identity")), location});

                    if (!inserted && entry->second.name.empty()) {
                        entry->second.name = target.name();
                    }
                }
            }
        }

        if (!target || (type.kind() != "record" && type.kind() != "enum")) {
            return true;
        }

        const DeclarationView primary = target.primaryTemplate();

        if (primary && _plan.isAdoptTemplate(primary)) {
            return true;
        }

        if (primary && primarySelected(type, _plan) &&
            !SwigPolicy::get().isContainer(swigTextFact(type.json(), "qualified"))) {
            const auto spelling = _plan.specializationSpelling(type);

            if (spelling) {
                add(primary);
                _specializations.try_emplace(*spelling, Specialization{std::string(), target,
                                                                       std::string(swigTextFact(type.json(),
                                                                                                "unqualified_identity")),
                                                                       location});
            }
        } else if (!primary) {
            add(target);
        }

        return true;
    });
}

void SwigInterface::noteCallable(const DeclarationView& callable, bool receiver) {
    const Json location = callable.json().value("location", Json());
    note(callable.returnType(), location);
    size_t slot = 1;

    if (receiver) {
        ++slot;
    }

    for (const DeclarationView& parameter : callable.parameters()) {
        note(parameter.type(), location);

        if (SwigPolicy::get().cCallback(parameter.type())) {
            _callbackSlots[slot].push_back(callable);
        }

        ++slot;
    }
}

void SwigInterface::noteEnum(const TypeView& type) {
    const TypeView semantic = type.semantic();

    if (semantic.kind() == "enum") {
        _usedEnums.emplace(semantic.id());
    }
}

DeclarationView SwigInterface::outermostRecordOf(const DeclarationView& scopeOwner) const {
    DeclarationView outermost = scopeOwner;

    while (true) {
        const DeclarationView next = _description.declaration(Description::scopeRecordIdOf(outermost.json()));

        if (!next) {
            break;
        }

        outermost = next;
    }

    return outermost;
}

// A generated module-scope type (container instance, specialization, flattened nested record) on every host.
void SwigInterface::reserveName(std::string_view name, const Json& location) {
    for (const SwigHost host : {SwigHost::C, SwigHost::CSharp, SwigHost::Python}) {
        _names.reserve(name, {}, host, location);
    }
}

// The table settles every C# spelling while declarations are visited; the renames follow it into their seams.
void SwigInterface::declareKeptSpellings() {
    for (const auto& [qualified, kept] : _names.csharpKeptSpellings()) {
        DeclarationView home = kept.declaration;
        const DeclarationView owner = home.owner();

        if (owner) {
            home = outermostRecordOf(owner);
        }

        const size_t mark = _contents.size();
        _contents += std::format("#if defined(SWIGCSHARP)\n%rename(\"{}\") {};\n#endif\n", kept.spelling, qualified);
        route(_contents, mark, _seams.seamOf(home), &SeamText::contents);
    }
}

void SwigInterface::renameHostKeywords(std::string_view name, std::string_view qualified, NameScope scope,
                                       bool csharp) {
    const std::string native(name);
    std::vector<std::pair<SwigHost, std::string_view>> hosts{{SwigHost::Python, "SWIGPYTHON"}};

    if (csharp || scope == NameScope::TemplateMember) {
        hosts.emplace_back(SwigHost::CSharp, "SWIGCSHARP");
    }

    for (const auto& [host, target] : hosts) {
        std::string renamed = SwigHostNames::hostSpelling(native, host, scope == NameScope::Module);

        // SWIG 4.5.1 feeds the class's full name to the regex rename for template instance members.
        if (host == SwigHost::CSharp && scope == NameScope::TemplateMember) {
            renamed = SwigHostNames::pascalCase(native);
        }

        if (renamed != native) {
            _contents += std::format("#if defined({})\n%rename(\"{}\") {};\n#endif\n", target, renamed, qualified);
        }
    }
}

void SwigInterface::warnOmitted(const DeclarationView& declaration, std::string_view reason,
                                std::vector<std::string> targets) {
    if (_quiet) {
        return;
    }

    std::string name(declaration.qualifiedName());

    if (name.empty()) {
        const DeclarationView owner = declaration.owner();

        if (owner) {
            name = std::string(owner.qualifiedName()) + "::";
        }

        if (declaration.name().empty()) {
            name += declaration.id();
        } else {
            name += declaration.name();
        }
    }

    _run.report->warning(declaration.json().value("location", Json()),
                         std::format("{} omits '{}': {}", _run.name, name, reason));
    _omissions.try_emplace(std::make_pair(std::string(declaration.id()), std::string(reason)),
                           Json{{"id", std::string(declaration.id())}, {"qualified", name}, {"reason", std::string(reason)},
                                {"targets", std::move(targets)}});
}

Json SwigInterface::omissions() const {
    Json omitted = Json::array();

    for (const auto& [key, omission] : _omissions) {
        omitted.push_back(omission);
    }

    return omitted;
}

bool SwigInterface::csharpBaseChainHas(std::string_view identity, bool HostMembers::*member) const {
    const auto bases = _csharpBases.find(identity);

    if (bases == _csharpBases.end()) {
        return false;
    }

    return std::ranges::any_of(bases->second, [&](const std::string& base) {
        const auto members = _lifetimes.members().find(base);
        return (members != _lifetimes.members().end() && members->second.*member) || csharpBaseChainHas(base, member);
    });
}

SwigInterface::Assessment SwigInterface::assess(const DeclarationView& declaration, std::string_view indent) {
    Assessment assessment;
    const SwigBinding& binding = _plan.bind(declaration);
    assessment.notes = binding.notes;

    if (!boundAnywhere(binding)) {
        return assessment;
    }

    const auto omit = [&](std::string reason) {
        assessment.notes.push_back(Note{std::move(reason)});
        return assessment;
    };
    const Json& entry = declaration.json();
    const DeclarationView owner = declaration.owner();
    const bool constructor = declaration.kind() == "constructor";
    const bool parameterized = owner && owner.kind() == "class_template";
    std::string name(declaration.name());

    if (constructor) {
        name = owner.name();
    }

    const std::string qualifiers = swigCallableQualifiers(entry);
    ResultShape result;

    if (!constructor) {
        if (const auto reason = assessResult(declaration, binding, result)) {
            return omit(*reason);
        }
    }

    ParameterText parameterText;

    if (const auto reason = assessParameters(declaration, binding, parameterText)) {
        return omit(*reason);
    }

    const bool resultEdge = std::ranges::any_of(binding.edges, [](const LifetimeEdge& edge) {
        return edge.fromResult;
    });
    const bool deferredResult = parameterized && result.object &&
        result.object.semantic().kind() == "template_parameter" && resultEdge;

    if (owner && !deferredResult) {
        if (const auto reason = lifetimeOmission(owner, declaration, binding.edges)) {
            return omit(*reason);
        }
    }

    TypeView spelledResult = declaration.returnType();

    if (result.copied) {
        spelledResult = TypeView(_description, &result.valueObject);
    }

    const auto declare = [&](const std::string& parameters) -> std::optional<std::string> {
        std::string text = std::format("{}({}){}", name, parameters, qualifiers);

        if (!constructor) {
            const auto spelled = _plan.typeDeclaration(spelledResult, text, true);

            if (!spelled) {
                return std::nullopt;
            }

            text = *spelled;
        }

        if (entry.at("static") == true) {
            text = "static " + text;
        } else if (entry.at("virtual") == true) {
            text = "virtual " + text;
        }

        if (entry.at("pure") == true) {
            text += " = 0";
        }

        return std::string(indent) + text + ";\n";
    };

    std::string parameterList = parameterText.defaulted;

    if (_names.defaultExclusions().contains(std::string(declaration.id()))) {
        parameterList = parameterText.plain;
    }

    const auto prototype = declare(parameterList);

    if (!prototype) {
        return omit("result type needs an explicit SWIG conversion or ownership policy");
    }

    const auto hosts = boundHosts(declaration, &assessment.notes);
    const auto condition = hostCondition(hosts);

    if (!condition) {
        return assessment;
    }

    std::string declarations = docComment(entry.value("doc", Json()), indent) + *prototype;

    if (!condition->empty()) {
        declarations = std::format("#if {}\n{}#endif\n", *condition, declarations);
    }

    std::string before, after;
    bracketNonNull(declaration, binding, parameterText, before, after);
    std::string directives;

    appendSpanThreadDirective(declaration, binding, hosts, parameterText.arguments, qualifiers, directives);

    appendCopyResultDirective(declaration, binding, parameterized, directives);

    assessment.callable = CallableDeclaration{before + declarations + after, binding.edges,
                                              std::move(result.declaration), result.copied, std::move(directives)};
    assessment.hosts = hosts;
    return assessment;
}

std::set<std::string> SwigInterface::excludedHosts(const DeclarationView& declaration, const SwigBinding& binding,
                                                   std::vector<Note>* notes) const {
    std::set<std::string> excluded;

    for (size_t host = 0; host < HOST_TARGETS.size(); ++host) {
        if (!binding.hosts[host]) {
            excluded.emplace(HOST_TARGETS[host]);
        }
    }

    const std::vector<DeclarationView> parameters = declaration.parameters();
    std::optional<Note> limit;

    if (std::ranges::any_of(parameters, [](const DeclarationView& parameter) {
            return SwigPolicy::get().isCOnlyCallback(parameter.type());
        })) {
        limit = Note{"callback type has no C# or Python representation", {"csharp", "python"}};
    } else if (std::ranges::any_of(parameters, [](const DeclarationView& parameter) {
                   return SwigPolicy::get().cCallback(parameter.type()).has_value();
               })) {
        limit = Note{"callback type has no Python representation", {"python"}};
    }

    if (limit) {
        excluded.insert(limit->targets.begin(), limit->targets.end());

        if (notes != nullptr) {
            notes->push_back(*limit);
        }
    }

    const auto overloads = _names.hostExclusions().find(std::string(declaration.id()));

    if (overloads != _names.hostExclusions().end()) {
        excluded.insert(overloads->second.begin(), overloads->second.end());
    }

    return excluded;
}

std::array<bool, 3> SwigInterface::boundHosts(const DeclarationView& declaration, std::vector<Note>* notes) {
    const SwigBinding& binding = _plan.bind(declaration);
    std::array<bool, 3> hosts{};

    if (!boundAnywhere(binding)) {
        return hosts;
    }

    const std::set<std::string> excluded = excludedHosts(declaration, binding, notes);

    for (size_t host = 0; host < hosts.size(); ++host) {
        hosts[host] = !excluded.contains(std::string(HOST_TARGETS[host]));
    }

    return hosts;
}

std::optional<std::string> SwigInterface::assessResult(const DeclarationView& declaration, const SwigBinding& binding,
                                                       ResultShape& shape) const {
    const TypeView resultType = declaration.returnType();
    const TypeView resultSemantic = resultType.semantic();
    TypeView object = resultSemantic.pointee();

    if (resultSemantic.kind() == "lvalue_reference") {
        object = resultSemantic.referee();
    }

    shape.object = object;

    if (!object) {
        shape.object = resultSemantic;
    }

    shape.copied = binding.copiedResult;
    TypeView spelledResult = resultType;

    if (shape.copied) {
        shape.valueObject = object.json();
        shape.valueObject["const"] = false;
        shape.valueObject["effective_const"] = false;
        spelledResult = TypeView(_description, &shape.valueObject);
    }

    const auto result = _plan.typeDeclaration(spelledResult, std::string(declaration.name()), true);

    if (!result) {
        return "result type needs an explicit SWIG conversion or ownership policy";
    }

    shape.declaration = *result;
    return std::nullopt;
}

std::optional<std::string> SwigInterface::assessParameters(const DeclarationView& declaration,
                                                           const SwigBinding& binding, ParameterText& text) const {
    const bool receiver = declaration.owner() && declaration.kind() != "constructor" &&
        declaration.json().at("static") == false;
    const std::vector<DeclarationView> parameters = declaration.parameters();
    bool unspellableDefault = false;

    for (size_t position = 0; position < binding.operands.size(); ++position) {
        const DeclarationView& parameter = parameters[position];
        std::string parameterName(parameter.name());

        if (parameterName.empty()) {
            parameterName = std::format("arg{}", position);
        }

        std::string declarator = parameterName;

        if (SwigPolicy::get().cCallback(parameter.type())) {
            size_t slot = text.arity + 1;

            if (receiver) {
                ++slot;
            }

            declarator = std::format("VOLARY_C_ARGUMENT({}, {})", parameterName, slot);
        }

        const auto argument = _plan.typeDeclaration(parameter.type(), declarator, true, true);

        if (!argument) {
            return "parameter type needs an explicit SWIG conversion or ownership policy";
        }

        if (text.arity != 0) {
            text.plain += ", ";
            text.defaulted += ", ";
        }

        text.plain += *argument;
        text.defaulted += *argument;
        text.arguments.push_back(*argument);

        if (swigIsPresent(parameter.json(), "default")) {
            const auto spelled = defaultSpelling(parameter.json());

            if (spelled) {
                text.defaulted += " = " + *spelled;
            } else {
                unspellableDefault = true;
            }
        }

        ++text.arity;
    }

    if (unspellableDefault) {
        text.defaulted = text.plain;
    }

    return std::nullopt;
}

// Contract 4.4: the one non-null emission point; REF and callback types bring their own NONNULL check typemap.
void SwigInterface::emitNonNull(const SwigCrossing& crossing, bool constReference, std::string_view target,
                                std::string& before, std::string& after) {
    std::string source = "Pointer NONNULL";

    if ((crossing.form == SwigForm::Callback || crossing.form == SwigForm::SharedPointer) && constReference) {
        source = "const SWIGTYPE& NONNULL";
    } else if (crossing.form == SwigForm::Callback || crossing.form == SwigForm::SharedPointer) {
        source = "SWIGTYPE NONNULL";
    } else if (crossing.form == SwigForm::AdoptReference && constReference) {
        source = std::format("const {}& NONNULL", crossing.spelling);
    } else if (crossing.form == SwigForm::AdoptReference) {
        source = crossing.spelling + " NONNULL";
    }

    before += std::format("%apply {} {{ {} }};\n", source, target);
    after += std::format("%typemap(check) {};\n", target);
}

void SwigInterface::bracketNonNull(const DeclarationView& declaration, const SwigBinding& binding,
                                   const ParameterText& text, std::string& before, std::string& after) const {
    const std::vector<DeclarationView> parameters = declaration.parameters();

    for (const std::string& site : binding.nonNull) {
        for (size_t position = 0; position < text.arguments.size(); ++position) {
            std::string parameterName(parameters[position].name());

            if (parameterName.empty()) {
                parameterName = std::format("arg{}", position);
            }

            if (parameterName == site) {
                const bool constReference = parameters[position].type().semantic().kind() == "lvalue_reference";
                emitNonNull(binding.operands[position], constReference, text.arguments[position], before, after);
            }
        }
    }
}

std::optional<SwigInterface::CallableDeclaration> SwigInterface::declareCallable(const DeclarationView& declaration,
                                                                                 std::string_view indent) {
    Assessment assessment = assess(declaration, indent);

    for (Note& note : assessment.notes) {
        warnOmitted(declaration, note.reason, std::move(note.targets));
    }

    if (!assessment.callable) {
        return std::nullopt;
    }

    noteEnum(declaration.returnType());

    for (const DeclarationView& parameter : declaration.parameters()) {
        noteEnum(parameter.type());
    }

    return std::move(assessment.callable);
}

bool SwigInterface::constructible(const DeclarationView& record, const DeclarationView& constructor,
                                  std::array<bool, 3>& directorConstructor) {
    directorConstructor = {};
    const Json facts = record.json().value("facts", Json());

    if (!facts.is_object()) {
        return false;
    }

    const Json& destructor = facts.at("special_members").at("destructor");
    const bool canOwn = destructor.at("exists") == true && destructor.at("resolution") == "success" &&
        destructor.at("access") == "public" && destructor.at("deleted") == false && destructor.at("noexcept") == true;
    const bool canConstruct = canOwn && facts.at("abstract") == false;

    if (canOwn && !canConstruct && constructor.parameters().empty()) {
        directorConstructor = directorHosts(record);
    }

    return (canConstruct || hostCondition(directorConstructor)) && constructor.json().at("implicit") != true;
}

bool SwigInterface::emitsImplicitConstructor(const DeclarationView& record) const {
    const Json facts = record.json().value("facts", Json());

    if (record.kind() != "record" || !facts.is_object() || facts.at("abstract") != false ||
        facts.at("standard_layout") != true) {
        return false;
    }

    const Json& destructor = facts.at("special_members").at("destructor");
    const Json& defaultConstructor = facts.at("special_members").at("default_constructor");
    const bool canOwn = destructor.at("exists") == true && destructor.at("resolution") == "success" &&
        destructor.at("access") == "public" && destructor.at("deleted") == false && destructor.at("noexcept") == true;
    return canOwn && defaultConstructor.at("implicit") == true && defaultConstructor.at("exists") == true &&
           defaultConstructor.at("resolution") == "success" && defaultConstructor.at("access") == "public" &&
           defaultConstructor.at("deleted") == false;
}

std::optional<std::string> SwigInterface::enumOf(const DeclarationView& declaration, bool marked) {
    const SwigCrossing underlyingCrossing = _plan.cross(declaration.underlyingType(), SwigSite::Element);
    const bool admitted = std::ranges::all_of(underlyingCrossing.hosts, [](const SwigHostCrossing& host) {
        return host.storage == SwigStorage::Copy;
    });
    const auto underlying = _plan.typeDeclaration(declaration.underlyingType(), "");

    if (!admitted || !underlying || !declaration.json().value("complete", false)) {
        if (marked) {
            warnOmitted(declaration, "incomplete or unsupported enum representation");
        }

        return std::nullopt;
    }

    std::string body = "enum ";

    if (declaration.json().value("scoped", false)) {
        body += "class ";
    }

    body += std::string(declaration.name()) + " : " + *underlying + " {\n";

    for (const DeclarationView& enumerator : declaration.enumerators()) {
        const Json& value = enumerator.json().at("value").at("value");

        if (!value.is_object() || !value.at("value").is_string() || !CodeText::isCIdentifier(enumerator.name())) {
            if (marked) {
                warnOmitted(declaration, "enum value is unavailable");
            }

            return std::nullopt;
        }

        const std::string& digits = value.at("value").get_ref<const std::string&>();
        int number = 0;
        const auto result = std::from_chars(digits.data(), digits.data() + digits.size(), number);

        if (result.ec != std::errc() || result.ptr != digits.data() + digits.size()) {
            if (marked) {
                warnOmitted(declaration, "enum value needs an explicit SWIG integer representation policy");
            }

            return std::nullopt;
        }

        body += std::format("    {} = {},\n", enumerator.name(), number);
    }

    return body + "};\n";
}

std::optional<std::vector<SwigInterface::CrossingBase>> SwigInterface::crossingBasesOf(
    const DeclarationView& declaration, std::vector<Note>* notes) {
    std::vector<CrossingBase> crossing;

    for (const Json& base : declaration.json().at("bases")) {
        if (base.at("access") != "public") {
            continue;
        }

        const TypeView nativeBase(_description, &base.at("type"));
        const DeclarationView baseDeclaration = nativeBase.semantic().declaration();
        std::string baseName(swigTextFact(nativeBase.semantic().json(), "unqualified_canonical"));

        if (baseDeclaration) {
            baseName = baseDeclaration.qualifiedName();
        }

        const SwigCrossing baseCrossing = _plan.cross(nativeBase, SwigSite::Base);

        if (std::ranges::all_of(baseCrossing.hosts, [](const SwigHostCrossing& host) {
                return host.storage == SwigStorage::Omitted;
            })) {
            if (notes != nullptr) {
                notes->push_back(Note{std::format("base '{}' has no host proxy; the base is dropped", baseName)});
            }

            continue;
        }

        if (_sharedProxies.contains(declaration.id()) != _sharedProxies.contains(nativeBase.semantic().id())) {
            if (notes != nullptr) {
                notes->push_back(Note{std::format("base '{}' and '{}' differ in shared-pointer ownership; the base is "
                                                  "dropped", baseName, declaration.qualifiedName())});
            }

            continue;
        }

        const auto spelling = _speller.spellExact(base.at("type"));

        if (!spelling) {
            return std::nullopt;
        }

        std::string baseSpelling = "public ";

        if (base.at("virtual") == true) {
            baseSpelling += "virtual ";
        }

        crossing.push_back(CrossingBase{baseDeclaration, baseSpelling + *spelling});
    }

    return crossing;
}

bool SwigInterface::interfaceEligible(const DeclarationView& base) {
    if (!base || base.kind() != "record" || base.primaryTemplate() || !_proxies.contains(base.id()) ||
        _sharedProxies.contains(base.id()) || _counted.contains(base.id()) || !namespaceOf(base)) {
        return false;
    }

    return std::ranges::none_of(base.json().at("bases"), [](const Json& spec) {
        return spec.at("access") == "public";
    });
}

std::optional<std::string> SwigInterface::lifetimeOmission(const DeclarationView& record,
                                                           const DeclarationView& callable,
                                                           const std::vector<LifetimeEdge>& edges) {
    if (edges.empty()) {
        return std::nullopt;
    }

    const bool constructor = callable.kind() == "constructor";
    const std::string sharedReason = "native lifetime cannot attach to a shared pointer proxy";
    const bool returnEdge = std::ranges::any_of(edges, [](const LifetimeEdge& edge) {
        return edge.fromResult;
    });

    if (returnEdge) {
        const TypeView result = callable.returnType().semantic();
        TypeView object = result;

        if (result.kind() == "lvalue_reference" || result.kind() == "rvalue_reference") {
            object = result.referee().semantic();
        } else if (result.kind() == "pointer") {
            object = result.pointee().semantic();
        }

        if (_plan.sharedPointee(callable.returnType())) {
            return sharedReason;
        }

        const DeclarationView resultRecord = object.declaration();
        bool proxy = false;
        bool container = false;
        DeclarationView primary;

        if (object.kind() == "record" && resultRecord) {
            container = SwigPolicy::get().isContainer(swigTextFact(object.json(), "qualified"));
            primary = resultRecord.primaryTemplate();
            proxy = container || _needed.contains(std::string(resultRecord.id())) ||
                    (primary && _needed.contains(std::string(primary.id())));
        }

        std::optional<std::string> templateTarget;

        if (proxy && container) {
            templateTarget = _speller.spelledRecordOf(object.json());
        } else if (proxy && primary) {
            templateTarget = _plan.specializationSpelling(object);
        }

        if (!proxy || ((container || primary) && !templateTarget)) {
            return "native lifetime result has no SWIG proxy to hold its kept object";
        }

        if (_sharedProxies.contains(resultRecord.id())) {
            return sharedReason;
        }
    }

    for (const LifetimeEdge& edge : edges) {
        if (edge.mode == LifetimeMode::Clear) {
            if (_sharedProxies.contains(record.id()) || !_plan.lifetimeMethods(record).second.empty()) {
                return "a native-owned receiver can outlive its host proxy; grouped host holds need a receiver lifetime";
            }

            continue;
        }

        if ((edge.fromResult && _sharedProxies.contains(edge.kept.id())) ||
            (!edge.fromResult && _sharedProxies.contains(record.id()))) {
            return sharedReason;
        }

        if (!edge.fromResult && !_plan.lifetimeMethods(record).second.empty()) {
            return "a reference-counted receiver can outlive its host proxy; native code must own what it keeps";
        }

        if (!edge.fromResult && _interfaces.contains(edge.kept.id())) {
            return std::format("native lifetime from '{}' to '{}' needs a SWIG lifetime policy", "this",
                               edge.parameter);
        }

        if (!Description::scopeRecordIdOf(edge.kept.json()).empty() && !edge.retain.empty() && !edge.release.empty()) {
            std::string dependent = "this";

            if (edge.fromResult) {
                dependent = "return";
            }

            return std::format("native lifetime from '{}' to '{}' needs a SWIG lifetime policy", dependent,
                               edge.parameter);
        }
    }

    std::vector<DeclarationView> siblings = record.methods();

    if (constructor) {
        siblings = record.constructors();
    }

    if (std::ranges::any_of(siblings, [&](const DeclarationView& sibling) {
            return sibling.id() != callable.id() && sibling.name() == callable.name() && _description.isMarked(sibling.json());
        })) {
        return "native lifetime cannot attach to one overload of an overloaded SWIG name";
    }

    return std::nullopt;
}

std::optional<LifetimeBinding> SwigInterface::lifetimeBinding(const DeclarationView& record,
                                                              const DeclarationView& callable,
                                                              const std::vector<LifetimeEdge>& edges,
                                                              std::string_view resultDeclaration) {
    if (edges.empty()) {
        return LifetimeBinding{};
    }

    if (const auto omission = lifetimeOmission(record, callable, edges)) {
        warnOmitted(callable, *omission);
        return std::nullopt;
    }

    std::string declaredResult(resultDeclaration);

    if (callable.kind() != "constructor" && declaredResult.empty()) {
        const auto spelled = _plan.typeDeclaration(callable.returnType(), std::string(callable.name()), true);

        if (!spelled) {
            warnOmitted(callable, "native lifetime result has no SWIG proxy to hold its kept object");
            return std::nullopt;
        }

        declaredResult = *spelled;
    }

    // A result kept for a View host (rule A4) is a converted copy elsewhere, which cannot hold its owner.
    const auto& resultCrossing = _plan.bind(callable).result.hosts;
    std::array<bool, 3> resultHosts = EVERY_HOST;

    if (std::ranges::any_of(resultCrossing, [](const SwigHostCrossing& host) {
            return host.storage == SwigStorage::View;
        })) {
        for (size_t host = 0; host < resultHosts.size(); ++host) {
            resultHosts[host] = resultCrossing[host].storage == SwigStorage::View;
        }
    }

    const size_t mark = _lifetimes.cDirectives().size();
    LifetimeBinding binding = _lifetimes.bind(record, callable, edges, resultHosts, declaredResult, _names);
    _lifetimeDirectives += _lifetimes.cDirectives().substr(mark);
    return binding;
}

std::optional<std::string> SwigInterface::declareRecordHead(const DeclarationView& declaration,
                                                            const std::string& head) {
    std::vector<Note> notes;
    const auto bases = crossingBasesOf(declaration, &notes);

    for (Note& note : notes) {
        warnOmitted(declaration, note.reason, std::move(note.targets));
    }

    if (!bases) {
        warnOmitted(declaration, "a public base type cannot be spelled");
        return std::nullopt;
    }

    const std::string identity(declaration.id());
    std::set<std::string, std::less<>>& crossingBases = _crossingBases[identity];
    crossingBases.clear();
    std::vector<size_t> classBases;
    std::string allBases;

    for (size_t index = 0; index < bases->size(); ++index) {
        const CrossingBase& base = (*bases)[index];
        crossingBases.emplace(base.declaration.id());

        if (!_interfaces.contains(base.declaration.id())) {
            classBases.push_back(index);
        }

        if (index == 0) {
            allBases += " : ";
        } else {
            allBases += ", ";
        }

        allBases += base.spelling;
    }

    std::vector<std::string>& csharpBases = _csharpBases[identity];
    csharpBases.clear();

    if (classBases.size() <= 1) {
        for (const size_t index : classBases) {
            if ((*bases)[index].declaration) {
                csharpBases.emplace_back((*bases)[index].declaration.id());
            }
        }

        return std::format("{}{} {{\n", head, allBases);
    }

    size_t kept = classBases.front();

    for (const size_t index : classBases) {
        const DeclarationView& base = (*bases)[index].declaration;

        if (base && hasMarkedSurface(base)) {
            kept = index;
            break;
        }
    }

    std::string csharpList;

    for (size_t index = 0; index < bases->size(); ++index) {
        const CrossingBase& base = (*bases)[index];

        if (index != kept && !_interfaces.contains(base.declaration.id())) {
            std::string dropped = base.spelling;

            if (base.declaration) {
                dropped = base.declaration.qualifiedName();
            }

            warnOmitted(declaration, std::format("C# proxies take one base class; base '{}' is dropped", dropped),
                        {"csharp"});
            continue;
        }

        if (csharpList.empty()) {
            csharpList += " : ";
        } else {
            csharpList += ", ";
        }

        csharpList += base.spelling;
    }

    if ((*bases)[kept].declaration) {
        csharpBases.emplace_back((*bases)[kept].declaration.id());
    }

    return std::format("#if defined(SWIGCSHARP)\n{}{} {{\n#else\n{}{} {{\n#endif\n", head, csharpList, head, allBases);
}

void SwigInterface::declareArrayField(const DeclarationView& declaration, const DeclarationView& field,
                                      const SwigBinding& binding, std::string& setterNonNull) {
    const TypeView fieldSemantic = field.type().semantic();
    const std::string_view qualified = declaration.qualifiedName();
    const std::string fieldQualified = std::format("{}::{}", qualified, field.name());
    const TypeView element = fieldSemantic.element();
    Json elementValue = element.json();
    elementValue["const"] = false;
    elementValue["effective_const"] = false;
    std::string elementSpelling =
        _plan.typeDeclaration(TypeView(_description, &elementValue), {}, true).value_or(std::string());

    while (!elementSpelling.empty() && elementSpelling.back() == ' ') {
        elementSpelling.pop_back();
    }

    const size_t extent = fieldSemantic.json().at("extent").get<size_t>();
    const bool readonly = std::ranges::find(binding.nonNull, field.name()) == binding.nonNull.end();
    renameHostKeywords(field.name(), fieldQualified, NameScope::Member, false);
    const std::string arraySpelling =
        _containers->noteArray(element, elementSpelling, extent, field.json().value("location", Json()), *_run.report);
    const std::string copy = std::format("new {}({}(self_->{}))", arraySpelling,
                                         SwigPolicy::get().arrayCopyFunction(), field.name());
    _recordBefore += std::format("%newobject {}::{};\n", qualified, field.name());

    if (readonly) {
        _recordBefore += std::format("%attribute_readonly({0}, %arg({1}), {2}, {2}, %arg({3}))\n", qualified,
                                     arraySpelling, field.name(), copy);
    } else {
        emitNonNull(binding.result, false, std::format("{} *{}", arraySpelling, field.name()), setterNonNull,
                    _recordAfter);
        _recordBefore += std::format("%attribute_custom({0}, %arg({1}), {2}, {2}, {2}, %arg({3}), "
                                     "%arg({4}(val_->begin(), val_->end(), self_->{2})))\n",
                                     qualified, arraySpelling, field.name(), copy,
                                     SwigPolicy::get().arrayAssignFunction());
    }

    noteEnum(element);
}

std::vector<DeclarationView> SwigInterface::declareFields(const DeclarationView& declaration, std::string& body,
                                                          std::string& setterNonNull, bool parameterized) {
    const Json& entry = declaration.json();
    const Json facts = entry.value("facts", Json());
    std::vector<DeclarationView> emittedFields;

    for (const DeclarationView& field : declaration.fields()) {
        const bool dependencyField = !_description.isMarked(entry) && facts.is_object() &&
            facts.at("standard_layout") == true && field.access() == "public" && field.json().at("static") == false;

        if (!_description.isSelectedField(entry, field.json()) && !dependencyField) {
            continue;
        }

        const SwigBinding& binding = _plan.bind(field);

        if (!boundAnywhere(binding)) {
            for (const Note& note : binding.notes) {
                warnOmitted(field, note.reason, note.targets);
            }

            continue;
        }

        const bool staticField = field.json().at("static") == true;
        const TypeView fieldSemantic = field.type().semantic();
        const std::string_view qualified = declaration.qualifiedName();
        const std::string fieldQualified = std::format("{}::{}", qualified, field.name());
        const SwigForm form = binding.result.form;
        const bool setter = std::ranges::find(binding.nonNull, field.name()) != binding.nonNull.end();
        const bool valueRecord = storedAs(binding.result, SwigStorage::Copy) && fieldSemantic.kind() == "record" &&
            (form == SwigForm::Record || form == SwigForm::Vector || form == SwigForm::Array);

        if (fieldSemantic.kind() == "array") {
            declareArrayField(declaration, field, binding, setterNonNull);
            emittedFields.push_back(field);
            continue;
        }

        if (valueRecord && !staticField) {
            std::string spelling = _plan.typeDeclaration(field.type(), {}, true).value_or(std::string());

            while (!spelling.empty() && spelling.back() == ' ') {
                spelling.pop_back();
            }

            renameHostKeywords(field.name(), fieldQualified, NameScope::Member, false);
            const std::string copy = std::format("new {}(self_->{})", spelling, field.name());
            _recordBefore += std::format("%newobject {}::{};\n", qualified, field.name());

            if (setter) {
                emitNonNull(binding.result, false, std::format("{} *{}", spelling, field.name()), setterNonNull,
                            _recordAfter);
                _recordBefore += std::format("%attribute_custom({0}, %arg({1}), {2}, {2}, {2}, %arg({3}), "
                                             "%arg(self_->{2} = *val_))\n",
                                             qualified, spelling, field.name(), copy);
            } else {
                _recordBefore += std::format("%attribute_readonly({0}, %arg({1}), {2}, {2}, %arg({3}))\n", qualified,
                                             spelling, field.name(), copy);
            }

            noteEnum(field.type());
            emittedFields.push_back(field);
            continue;
        }

        if (form == SwigForm::SharedPointer || form == SwigForm::AdoptReference) {
            _recordBefore += std::format("%naturalvar {}::{};\n", qualified, field.name());
        }

        const auto member = _plan.typeDeclaration(field.type(), std::string(field.name()), true);
        std::string before;
        std::string after;

        // Handle fields are %naturalvar, so SWIG's setter takes the field by const reference under the field's name.
        if (setter) {
            std::string spelling = _plan.typeDeclaration(field.type(), {}, true).value_or(std::string());

            while (!spelling.empty() && spelling.back() == ' ') {
                spelling.pop_back();
            }

            emitNonNull(binding.result, true, std::format("const {} &{}", spelling, field.name()), before, after);
        }

        body += before + docComment(field.json().value("doc", Json()), "    ") + "    ";

        if (staticField) {
            body += "static ";
        }

        body += *member + ";\n" + after;
        NameScope scope = NameScope::Member;

        if (parameterized && _templateMembers[std::string(declaration.id())].insert(std::string(field.name())).second) {
            scope = NameScope::TemplateMember;
        }

        renameHostKeywords(field.name(), fieldQualified, scope, false);
        noteEnum(field.type());
        emittedFields.push_back(field);
    }

    return emittedFields;
}

std::vector<DeclarationView> SwigInterface::declareMethods(const DeclarationView& declaration, std::string& body,
                                                           bool parameterized) {
    std::vector<DeclarationView> emittedMethods;

    for (const DeclarationView& method : declaration.methods()) {
        if (!_description.isMarked(method.json()) || _plan.hasLifetimePurpose(method, "Retain") ||
            _plan.hasLifetimePurpose(method, "Release")) {
            continue;
        }

        const auto callable = declareCallable(method, "    ");

        if (!callable) {
            continue;
        }

        const std::string identity(declaration.id());
        const TypeView result = method.returnType().semantic();
        TypeView object = result;

        if (result.kind() == "lvalue_reference" || result.kind() == "rvalue_reference") {
            object = result.referee().semantic();
        } else if (result.kind() == "pointer") {
            object = result.pointee().semantic();
        }

        const std::string signature(swigTextFact(method.json(), "signature_key"));

        const auto renameMember = [&]() {
            NameScope scope = NameScope::Member;

            if (parameterized) {
                _templateMembers[identity].insert(signature);

                if (_templateMembers[identity].insert(std::string(method.name())).second) {
                    scope = NameScope::TemplateMember;
                }
            }

            renameHostKeywords(method.name(), method.qualifiedName(), scope, false);
        };

        if (parameterized && object.kind() == "template_parameter") {
            if (std::ranges::any_of(callable->edges, [](const LifetimeEdge& edge) {
                    return edge.fromResult;
                })) {
                _templateLifetimeMembers[identity].insert(signature);
                _recordBefore += callable->directives;
                body += callable->prototype;
                renameMember();
                continue;
            }

            if (!callable->copiedResult) {
                _templateLifetimeMembers[identity].insert(signature);
            }
        }

        const auto binding = lifetimeBinding(declaration, method, callable->edges, callable->resultDeclaration);

        if (!binding) {
            continue;
        }

        _recordBefore += callable->directives;
        body += binding->before + callable->prototype + binding->after;
        renameMember();
        emittedMethods.push_back(method);
    }

    return emittedMethods;
}

std::optional<std::string> SwigInterface::recordOf(const DeclarationView& declaration) {
    const Json& entry = declaration.json();
    const std::string tag(swigTextFact(entry, "tag"));
    const bool parameterized = declaration.kind() == "class_template";

    if (const std::string_view omission = _plan.recordOmission(declaration); !omission.empty()) {
        warnOmitted(declaration, omission);
        return std::nullopt;
    }

    const Json facts = entry.value("facts", Json());

    Json destructor;

    if (!parameterized) {
        destructor = facts.at("special_members").at("destructor");
    }

    bool canOwn = !parameterized && destructor.at("exists") == true && destructor.at("resolution") == "success" &&
        destructor.at("access") == "public" && destructor.at("deleted") == false && destructor.at("noexcept") == true;
    std::string body;

    if (parameterized) {
        body = "template <";
        bool first = true;

        for (const Json& parameter : entry.at("params")) {
            const std::string parameterName(swigTextFact(parameter, "name"));

            if (parameter.at("kind") != "type" || parameter.at("pack") == true ||
                !CodeText::isCIdentifier(parameterName) || swigIsPresent(parameter, "default")) {
                warnOmitted(declaration, "template parameters need an explicit SWIG policy");
                return std::nullopt;
            }

            if (!first) {
                body += ", ";
            }

            body += "typename " + parameterName;
            first = false;
        }

        body += ">\n";
        canOwn = true;

        for (const DeclarationView& member : declaration.destructors()) {
            if (member.access() != "public" || member.json().at("deleted") == true) {
                canOwn = false;
            }
        }
    }

    std::string head = std::format("{} {}", tag, declaration.name());

    if (facts.is_object() && facts.at("final") == true) {
        head += " final";
    }

    const auto heading = declareRecordHead(declaration, head);

    if (!heading) {
        return std::nullopt;
    }

    body += *heading;
    body += "public:\n";

    declareNested(declaration, body);

    if (!parameterized) {
        declareConstructors(declaration, body);
    }

    if (canOwn) {
        if (!parameterized && destructor.at("virtual") == true) {
            body += "    virtual ";
        } else {
            body += "    ";
        }

        body += std::format("~{}();\n", declaration.name());
    }

    std::string setterNonNull;
    const std::vector<DeclarationView> emittedFields = declareFields(declaration, body, setterNonNull, parameterized);
    const std::vector<DeclarationView> emittedMethods = declareMethods(declaration, body, parameterized);

    if (!parameterized) {
        registerRecordNames(declaration, emittedFields, emittedMethods);
    }

    std::vector<std::string>& members = _emittedMembers[std::string(declaration.id())];

    for (const std::vector<DeclarationView>* emitted : {&emittedFields, &emittedMethods}) {
        for (const DeclarationView& member : *emitted) {
            members.emplace_back(member.name());
        }
    }

    body += inheritedUsings(declaration, emittedFields, emittedMethods);
    // %attribute setters are %extend members that SWIG appends after the class body, so their bracket opens here.
    body += setterNonNull;

    return body + "};\n";
}

void SwigInterface::declareNested(const DeclarationView& declaration, std::string& body) {
    for (const Json& nestedId : declaration.json().at("nested")) {
        const DeclarationView nested = _description.declaration(nestedId.get_ref<const std::string&>());

        if (!nested || nested.access() != "public" ||
            (!_description.isMarked(nested.json()) && !_needed.contains(std::string(nested.id())))) {
            continue;
        }

        std::optional<std::string> nestedBody;

        if (nested.kind() == "record") {
            nestedBody = recordOf(nested);
        } else if (nested.kind() == "enum") {
            nestedBody = enumOf(nested, true);
        }

        if (nestedBody) {
            body += *nestedBody;
        }
    }
}

void SwigInterface::registerRecordNames(const DeclarationView& declaration,
                                        const std::vector<DeclarationView>& emittedFields,
                                        const std::vector<DeclarationView>& emittedMethods) {
    const std::string proxy = SwigHostNames::proxyName(_description, declaration);
    const std::string_view qualified = declaration.qualifiedName();
    _names.reserve(SwigHostNames::hostSpelling(proxy, SwigHost::CSharp, true), qualified, SwigHost::CSharp,
                   declaration.json().value("location", Json()), true);
    std::set<std::string> flatNames{std::format("new_{}", proxy), std::format("delete_{}", proxy)};
    std::set<std::string> parameterProxies;

    for (const DeclarationView& method : emittedMethods) {
        for (const DeclarationView& parameter : method.parameters()) {
            TypeView object = parameter.type().semantic();

            if (object.kind() == "lvalue_reference" || object.kind() == "rvalue_reference") {
                object = object.referee().semantic();
            } else if (object.kind() == "pointer") {
                object = object.pointee().semantic();
            }

            if (object.kind() == "record" && object.declaration()) {
                parameterProxies.insert(SwigHostNames::proxyName(_description, object.declaration()));
            }
        }
    }

    for (const DeclarationView& method : emittedMethods) {
        _names.declare(method, boundHosts(method), qualified, parameterProxies);
        flatNames.insert(std::format("{}_{}", proxy, method.name()));
    }

    for (const DeclarationView& field : emittedFields) {
        _names.declare(field, _plan.bind(field).hosts, qualified);

        for (const std::string_view accessor : {"get", "set"}) {
            flatNames.insert(std::format("{}_{}_{}", proxy, field.name(), accessor));
        }
    }

    // SWIG C flattens every member wrapper to module scope as <proxy>_<member>.
    for (const std::string& name : flatNames) {
        _names.reserve(name, {}, SwigHost::C, declaration.json().value("location", Json()));
    }
}

void SwigInterface::declareConstructors(const DeclarationView& declaration, std::string& body) {
    for (const DeclarationView& constructor : declaration.constructors()) {
        if (!_description.isMarked(constructor.json())) {
            continue;
        }

        std::array<bool, 3> directorConstructor{};

        if (!constructible(declaration, constructor, directorConstructor)) {
            warnOmitted(constructor, "construction requires a concrete type and a resolved public nonthrowing destructor");
            continue;
        }

        const auto callable = declareCallable(constructor, "    ");

        if (!callable) {
            continue;
        }

        const auto binding = lifetimeBinding(declaration, constructor, callable->edges);

        if (!binding) {
            continue;
        }

        const auto condition = hostCondition(directorConstructor);

        if (condition) {
            std::vector<std::string> excluded;

            for (size_t host = 0; host < directorConstructor.size(); ++host) {
                if (!directorConstructor[host]) {
                    excluded.emplace_back(HOST_TARGETS[host]);
                }
            }

            warnOmitted(constructor, "a director constructor exists only on hosts that bind directors",
                        std::move(excluded));
            body += std::format("#if {}\n", *condition);
        }

        _recordBefore += callable->directives;
        body += binding->before + callable->prototype + binding->after;

        if (condition) {
            body += "#endif\n";
        }
    }

    if (emitsImplicitConstructor(declaration)) {
        body += std::format("    {}();\n", declaration.name());
    }
}

// SWIG C cannot link a member inherited through a base from another seam unless the derived proxy names it.
std::string SwigInterface::inheritedUsings(const DeclarationView& record, const std::vector<DeclarationView>& fields,
                                           const std::vector<DeclarationView>& methods) const {
    const auto crossing = _crossingBases.find(record.id());

    if (!_seams.split() || crossing == _crossingBases.end()) {
        return std::string();
    }

    const std::string_view seam = _seams.seamOf(record);
    std::set<std::string, std::less<>> declared;

    for (const std::vector<DeclarationView>* members : {&fields, &methods}) {
        for (const DeclarationView& member : *members) {
            declared.emplace(member.name());
        }
    }

    std::string usings;

    for (const std::string& baseId : crossing->second) {
        const DeclarationView base = _description.declaration(baseId);

        if (!base || _seams.seamOf(base) == seam) {
            continue;
        }

        const auto baseMembers = _emittedMembers.find(baseId);

        if (baseMembers != _emittedMembers.end()) {
            declared.insert(baseMembers->second.begin(), baseMembers->second.end());
        }

        std::vector<DeclarationView> ancestors = base.bases();

        for (size_t position = 0; position < ancestors.size(); ++position) {
            const DeclarationView ancestor = ancestors[position];
            const auto inherited = _emittedMembers.find(ancestor.id());

            if (inherited != _emittedMembers.end() && !ancestor.primaryTemplate()) {
                for (const std::string& name : inherited->second) {
                    if (declared.insert(name).second) {
                        usings += std::format("    using ::{}::{};\n", ancestor.qualifiedName(), name);
                    }
                }
            }

            const std::vector<DeclarationView> next = ancestor.bases();
            ancestors.insert(ancestors.end(), next.begin(), next.end());
        }
    }

    if (usings.empty()) {
        return usings;
    }

    return "#if defined(SWIGC)\n" + usings + "#endif\n";
}

}  // namespace Volary::Core::Bind
