/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#include "SwigLifetimes.h"

#include "SwigPolicy.h"

#include <format>

namespace Volary::Core::Bind {
namespace {

constexpr std::string_view DISPOSE_NATIVE =
    "      if (swigCPtr.Handle != global::System.IntPtr.Zero) {\n"
    "        if (swigCMemOwn) {\n"
    "          swigCMemOwn = false;\n"
    "          $imcall;\n"
    "        }\n"
    "        swigCPtr = new global::System.Runtime.InteropServices.HandleRef(null, global::System.IntPtr.Zero);\n"
    "      }\n";

std::string csharpResultOut(bool reference, bool pointer, bool lease, std::string_view declared,
                            std::string_view field, std::string_view owner) {
    std::string indent = "    ";
    std::string before;
    std::string attached;
    std::string pointerAttached;
    std::string after;

    if (lease) {
        indent = "        ";
        before = "    lock (this) {\n"
                 "      global::System.Action<bool> swigReleaseOwner = SwigAcquireDependent();\n"
                 "      bool swigAttachedOwner = false;\n"
                 "\n"
                 "      try {\n";
        attached = indent + "swigAttachedOwner = true;\n";
        pointerAttached = indent + "  swigAttachedOwner = true;\n";
        after = "      } finally {\n"
                "        if (!swigAttachedOwner) {\n"
                "          swigReleaseOwner(true);\n"
                "        }\n"
                "      }\n"
                "    }\n";
    }

    if (reference) {
        return std::format("%typemap(csout, excode=SWIGEXCODE) {} {{\n"
                           "{}{}$csclassname ret = new $csclassname($imcall, $owner);$excode\n"
                           "{}ret.{} = {};\n{}{}return ret;\n{}  }}\n",
                           declared, before, indent, indent, field, owner, attached, indent, after);
    }

    if (pointer) {
        return std::format("%typemap(csout, excode=SWIGEXCODE) {} {{\n"
                           "{}{}global::System.IntPtr cPtr = $imcall;$excode\n"
                           "{}$csclassname ret = null;\n\n"
                           "{}if (cPtr != global::System.IntPtr.Zero) {{\n"
                           "{}  ret = new $csclassname(cPtr, $owner);\n"
                           "{}  ret.{} = {};\n"
                           "{}"
                           "{}}}\n\n"
                           "{}return ret;\n{}  }}\n",
                           declared, before, indent, indent, indent, indent, indent, field, owner, pointerAttached,
                           indent, indent, after);
    }

    return std::format("%typemap(csout, excode=SWIGEXCODE) {} {{\n"
                       "{}{}$&csclassname ret = new $&csclassname($imcall, true);$excode\n"
                       "{}ret.{} = {};\n{}{}return ret;\n{}  }}\n",
                       declared, before, indent, indent, field, owner, attached, indent, after);
}

std::string memberFields(const HostMembers& members) {
    std::string fields;

    if (members.held || members.grouped) {
        fields += "  private sealed class SwigReferenceComparer : "
                  "global::System.Collections.Generic.IEqualityComparer<object> {\n"
                  "    public new bool Equals(object first, object second) {\n"
                  "      return global::System.Object.ReferenceEquals(first, second);\n"
                  "    }\n"
                  "\n"
                  "    public int GetHashCode(object value) {\n"
                  "      return global::System.Runtime.CompilerServices.RuntimeHelpers.GetHashCode(value);\n"
                  "    }\n"
                  "  }\n"
                  "\n"
                  "  private static readonly global::System.Collections.Generic.IEqualityComparer<object> "
                  "swigReferenceComparer = new SwigReferenceComparer();\n";
    }

    if (members.owner) {
        fields += "  internal global::System.IDisposable swigOwner;\n";
    }

    if (members.heldOwner) {
        fields += "  internal global::System.Action<bool> swigHeldOwner;\n";
    }

    if (members.deferredOwner) {
        fields += "  private int swigDependentLeases;\n"
                  "  private bool swigDisposePending;\n"
                  "  private bool swigDeferredDisposing;\n";
    }

    if (members.kept) {
        fields += "  internal global::System.Collections.Generic.Dictionary<global::System.IntPtr, global::System.IDisposable> "
                  "swigKept = new global::System.Collections.Generic.Dictionary<global::System.IntPtr, "
                  "global::System.IDisposable>();\n";
    }

    if (members.held) {
        fields += "  internal global::System.Collections.Generic.HashSet<object> swigHeld = "
                  "new global::System.Collections.Generic.HashSet<object>(swigReferenceComparer);\n";
    }

    if (members.grouped) {
        fields += "  private global::System.Collections.Generic.Dictionary<string, "
                  "global::System.Collections.Generic.HashSet<object>> swigGroups = "
                  "new global::System.Collections.Generic.Dictionary<string, "
                  "global::System.Collections.Generic.HashSet<object>>();\n";
    }

    return fields;
}

std::string memberMethods(const HostMembers& members) {
    std::string methods;

    if (members.deferredOwner) {
        methods += "\n  protected bool SwigDeferDispose(bool disposing) {\n"
                   "    lock (this) {\n"
                   "      if (swigDependentLeases == 0) {\n"
                   "        return false;\n"
                   "      }\n"
                   "\n"
                   "      swigDisposePending = true;\n"
                   "      swigDeferredDisposing |= disposing;\n"
                   "      return true;\n"
                   "    }\n"
                   "  }\n"
                   "\n"
                   "  internal global::System.Action<bool> SwigAcquireDependent() {\n"
                   "    lock (this) {\n"
                   "      if (swigDisposePending || swigCPtr.Handle == global::System.IntPtr.Zero) {\n"
                   "        throw new global::System.ObjectDisposedException(GetType().FullName);\n"
                   "      }\n"
                   "\n"
                   "      ++swigDependentLeases;\n"
                   "      return SwigReleaseDependent;\n"
                   "    }\n"
                   "  }\n"
                   "\n"
                   "  private void SwigReleaseDependent(bool dependentDisposing) {\n"
                   "    bool complete;\n"
                   "    bool disposing;\n"
                   "\n"
                   "    lock (this) {\n"
                   "      if (swigDependentLeases == 0) {\n"
                   "        return;\n"
                   "      }\n"
                   "\n"
                   "      --swigDependentLeases;\n"
                   "      complete = swigDependentLeases == 0 && swigDisposePending;\n"
                   "      disposing = dependentDisposing && swigDeferredDisposing;\n"
                   "    }\n"
                   "\n"
                   "    if (complete) {\n"
                   "      Dispose(disposing);\n"
                   "    }\n"
                   "  }\n";
    }

    if (members.kept) {
        methods += "\n  internal void SwigKeep(global::System.Runtime.InteropServices.HandleRef key, "
                   "global::System.Func<global::System.IDisposable> keep) {\n"
                   "    if (key.Handle == global::System.IntPtr.Zero) {\n"
                   "      return;\n"
                   "    }\n"
                   "\n"
                   "    lock (swigKept) {\n"
                   "      if (!swigKept.ContainsKey(key.Handle)) {\n"
                   "        swigKept.Add(key.Handle, keep());\n"
                   "      }\n"
                   "    }\n"
                   "  }\n";
    }

    if (members.held) {
        methods += "\n  internal void SwigHold(object held) {\n"
                   "    if (held == null) {\n"
                   "      return;\n"
                   "    }\n"
                   "\n"
                   "    lock (swigHeld) {\n"
                   "      swigHeld.Add(held);\n"
                   "    }\n"
                   "  }\n";
    }

    if (members.grouped) {
        methods += "\n  protected void SwigStore(string group, object held, bool replace) {\n"
                   "    lock (swigGroups) {\n"
                   "      if (!swigGroups.TryGetValue(group, out var values)) {\n"
                   "        values = new global::System.Collections.Generic.HashSet<object>(swigReferenceComparer);\n"
                   "        swigGroups.Add(group, values);\n"
                   "      }\n"
                   "\n"
                   "      if (replace) {\n"
                   "        values.Clear();\n"
                   "      }\n"
                   "\n"
                   "      if (held != null) {\n"
                   "        values.Add(held);\n"
                   "      }\n"
                   "    }\n"
                   "  }\n"
                   "\n"
                   "  protected void SwigReleaseGroup(string group) {\n"
                   "    lock (swigGroups) {\n"
                   "      swigGroups.Remove(group);\n"
                   "    }\n"
                   "  }\n";
    }

    return methods;
}

std::string memberReleases(const HostMembers& members) {
    std::string releases;

    if (members.owner) {
        releases += "\n      if (swigOwner != null) {\n"
                    "        if (disposing) {\n"
                    "          swigOwner.Dispose();\n"
                    "        }\n"
                    "\n"
                    "        swigOwner = null;\n"
                    "      }\n";
    }

    if (members.kept) {
        releases += "\n      lock (swigKept) {\n"
                    "        if (disposing) {\n"
                    "          foreach (global::System.IDisposable kept in swigKept.Values) {\n"
                    "            kept.Dispose();\n"
                    "          }\n"
                    "        }\n"
                    "\n"
                    "        swigKept.Clear();\n"
                    "      }\n";
    }

    if (members.held) {
        releases += "\n      lock (swigHeld) {\n"
                    "        swigHeld.Clear();\n"
                    "      }\n";
    }

    if (members.grouped) {
        releases += "\n      lock (swigGroups) {\n"
                    "        swigGroups.Clear();\n"
                    "      }\n";
    }

    return releases;
}

}  // namespace

SwigLifetimes::Result SwigLifetimes::resultOf(const DeclarationView& callable) const {
    const TypeView result = callable.returnType().semantic();
    TypeView object = result;
    Result described;

    if (result.kind() == "lvalue_reference" || result.kind() == "rvalue_reference") {
        object = result.referee().semantic();
        described.reference = true;
    } else if (result.kind() == "pointer") {
        object = result.pointee().semantic();
        described.pointer = true;
    }

    const DeclarationView resultRecord = object.declaration();
    const std::string identity(swigTextFact(object.json(), "unqualified_identity"));
    described.key = std::string(resultRecord.id());
    described.target = std::string(resultRecord.qualifiedName());

    if (SwigPolicy::get().isContainer(swigTextFact(object.json(), "qualified"))) {
        described.key = "container:" + identity;
        described.target = _speller.spelledRecordOf(object.json()).value_or(std::string());
    } else if (resultRecord.primaryTemplate()) {
        described.key = "specialization:" + identity;
        described.target = _plan.specializationSpelling(object).value_or(std::string());
    }

    if (described.target.starts_with("::")) {
        described.target.erase(0, 2);
    }

    return described;
}

SwigLifetimes::Hold SwigLifetimes::holdOf(const LifetimeEdge& edge, bool argument) const {
    Hold hold;
    hold.director = argument && _plan.wantsDirector(edge.kept);
    hold.counted = !hold.director && !edge.retain.empty() && !edge.release.empty();
    hold.proxy = SwigHostNames::proxyName(_description, edge.kept);
    const std::string csharpParameter = SwigHostNames::parameterName(edge.parameter, SwigHost::CSharp);
    const std::string pythonParameter = SwigHostNames::parameterName(edge.parameter, SwigHost::Python);
    std::string store = "_held";
    std::string key = std::format("id({})", pythonParameter);
    std::string value = pythonParameter;
    hold.csharpKeep = std::format("SwigHold({});", csharpParameter);
    hold.csharpPost = "SwigHold($csinput);";

    if (hold.counted) {
        store = "_kept";
        key = std::format("int({}.this)", pythonParameter);
        value = pythonParameter + ".swigRetain()";
        hold.csharpKeep = std::format("SwigKeep({}.getCPtr({}), () => {}.SwigRetain());",
                                      SwigHostNames::hostSpelling(hold.proxy, SwigHost::CSharp, true), csharpParameter,
                                      csharpParameter);
        hold.csharpPost = "SwigKeep($csclassname.getCPtr($csinput), () => $csinput.SwigRetain());";
    }

    hold.pythonBlock = std::format("    if {0} is not None:\n        holds = self.__dict__.setdefault(\"{1}\", {{}})\n"
                                   "        key = {2}\n\n        if key not in holds:\n            holds[key] = {3}\n",
                                   pythonParameter, store, key, value);
    return hold;
}

void SwigLifetimes::keepOwner(const LifetimeEdge& edge) {
    if (edge.kept.kind() == "record" && !edge.kept.primaryTemplate()) {
        _retainOwners.try_emplace(std::string(edge.kept.id()), edge.kept);
    }
}

void SwigLifetimes::reserveOnce(SwigHostNames& names, const std::vector<std::string_view>& spellings,
                                std::string_view scope, SwigHost host, const DeclarationView& callable) {
    for (const std::string_view spelling : spellings) {
        const auto identity = std::make_tuple(std::string(scope), static_cast<int>(host), std::string(spelling));

        if (!_reserved.insert(identity).second) {
            continue;
        }

        names.reserve(spelling, scope, host, callable.json().value("location", Json()));
    }
}

std::string SwigLifetimes::note(std::string_view dependent, std::string_view kept, const Hold& hold) {
    if (hold.director) {
        return std::format("/* Lifetime: {} keeps {} alive; native code owns the listener and the host must hold its "
                           "original director proxy while callbacks remain possible. */\n",
                           dependent, kept);
    }

    if (hold.counted) {
        return std::format("/* Lifetime: {} keeps {} alive; retain {} with its swigRetain function and release it "
                           "with its delete function while the dependent lives. */\n",
                           dependent, kept, hold.proxy);
    }

    return std::format("/* Lifetime: {} keeps {} alive; {} has no native reference count, so the caller must "
                       "keep it alive while the dependent lives. */\n",
                       dependent, kept, hold.proxy);
}

void SwigLifetimes::bindResult(const DeclarationView& callable, const LifetimeEdge& edge,
                               const std::array<bool, 3>& hosts, std::string_view declaredResult,
                               LifetimeBinding& binding, std::string& cLines, SwigHostNames& names) {
    const Result result = resultOf(callable);
    const Hold hold = holdOf(edge, false);
    std::string csharpBefore;
    std::string csharpAfter;
    std::string pythonBefore;
    std::string pythonAfter;

    if (hold.counted) {
        keepOwner(edge);
    }

    if (hosts[static_cast<size_t>(SwigHost::CSharp)]) {
        HostMembers& members = _members[result.key];
        members.target = result.target;
        std::string field = "swigHeldOwner";
        std::string owner = "this";

        if (!hold.counted) {
            members.heldOwner = true;
            HostMembers& ownerMembers = _members[std::string(edge.kept.id())];
            ownerMembers.target = edge.kept.qualifiedName();
            ownerMembers.deferredOwner = true;
            owner = "swigReleaseOwner";
            reserveOnce(names,
                        {"swigDependentLeases", "swigDisposePending", "swigDeferredDisposing",
                         "SwigDeferDispose", "SwigAcquireDependent", "SwigReleaseDependent"},
                        ownerMembers.target, SwigHost::CSharp, callable);
        } else {
            field = "swigOwner";
            owner = "this.SwigRetain()";
            members.owner = true;
            reserveOnce(names, {"SwigRetain"}, edge.kept.qualifiedName(), SwigHost::CSharp, callable);
        }

        reserveOnce(names, {field}, result.target, SwigHost::CSharp, callable);
        csharpBefore = csharpResultOut(result.reference, result.pointer, !hold.counted, declaredResult, field, owner);
        csharpAfter = std::format("%typemap(csout) {};\n", declaredResult);
    }

    if (hosts[static_cast<size_t>(SwigHost::Python)]) {
        std::string python = "    val._owner = self\n";

        if (result.pointer) {
            python = "    if val is not None:\n        val._owner = self\n";
        }

        if (hold.counted) {
            reserveOnce(names, {"swigRetain"}, edge.kept.qualifiedName(), SwigHost::Python, callable);
        }

        reserveOnce(names, {"_owner"}, result.target, SwigHost::Python, callable);
        pythonBefore = std::format("%feature(\"pythonappend\") {} %{{\n{}%}}\n", callable.name(), python);
        pythonAfter = std::format("%feature(\"pythonappend\", \"\") {};\n", callable.name());
    }

    if (!csharpBefore.empty() || !pythonBefore.empty()) {
        binding.before += std::format("#if defined(SWIGCSHARP)\n{}#elif defined(SWIGPYTHON)\n{}#endif\n", csharpBefore,
                                      pythonBefore);
        binding.after += std::format("#if defined(SWIGCSHARP)\n{}#elif defined(SWIGPYTHON)\n{}#endif\n", csharpAfter,
                                     pythonAfter);
    }

    if (hosts[static_cast<size_t>(SwigHost::C)]) {
        cLines += note(std::format("the result of '{}'", callable.qualifiedName()), "its receiver", hold);
    }
}

void SwigLifetimes::bindArguments(const DeclarationView& record, const DeclarationView& callable,
                                  const std::vector<LifetimeEdge>& edges, LifetimeBinding& binding,
                                  std::string& cLines, SwigHostNames& names) {
    const bool constructor = callable.kind() == "constructor";
    const std::string callableQualified(callable.qualifiedName());
    HostMembers& members = _members[std::string(record.id())];
    members.target = record.qualifiedName();
    std::string construct;
    std::string csharpBefore;
    std::string csharpAfter;
    std::string python;

    for (const LifetimeEdge& edge : edges) {
        Hold hold = holdOf(edge, true);

        if (!python.empty()) {
            python += '\n';
        }

        python += hold.pythonBlock;

        if (hold.counted) {
            members.kept = true;
            keepOwner(edge);
            reserveOnce(names, {"swigKept", "SwigKeep"}, members.target, SwigHost::CSharp, callable);
            reserveOnce(names, {"_kept"}, members.target, SwigHost::Python, callable);
            reserveOnce(names, {"SwigRetain"}, edge.kept.qualifiedName(), SwigHost::CSharp, callable);
            reserveOnce(names, {"swigRetain"}, edge.kept.qualifiedName(), SwigHost::Python, callable);

        } else {
            members.held = true;
            reserveOnce(names, {"swigHeld", "SwigHold", "SwigReferenceComparer", "swigReferenceComparer"},
                        members.target, SwigHost::CSharp, callable);
            reserveOnce(names, {"_held"}, members.target, SwigHost::Python, callable);
        }

        if (constructor) {
            construct += "    " + hold.csharpKeep + "\n";
        } else {
            std::string declared;
            std::string csharpInput = "$csclassname.getCPtr($csinput)";

            for (const DeclarationView& parameter : callable.parameters()) {
                if (parameter.name() == edge.parameter) {
                    declared = _plan.typeDeclaration(parameter.type(), edge.parameter, true, true)
                                   .value_or(std::string());

                    if (parameter.type().semantic().kind() == "record") {
                        const std::string proxy = SwigHostNames::hostSpelling(hold.proxy, SwigHost::CSharp, true);
                        csharpInput = std::format("{}.getCPtr($csinput)", proxy);

                        if (hold.counted) {
                            hold.csharpPost = std::format("SwigKeep({}.getCPtr($csinput), () => $csinput.SwigRetain());",
                                                          proxy);
                        }
                    }

                    break;
                }
            }

            csharpBefore += std::format("%typemap(csin, post=\"      {}\") {} \"{}\"\n",
                                        hold.csharpPost, declared, csharpInput);
            csharpAfter += std::format("%typemap(csin) {};\n", declared);
        }

        std::string dependentText = std::format("the receiver of '{}'", callableQualified);

        if (constructor) {
            dependentText = std::format("the object built by '{}'", callableQualified);
        }

        cLines += note(dependentText, std::format("argument '{}'", edge.parameter), hold);
    }

    if (constructor) {
        csharpBefore = std::format("%typemap(csconstruct, excode=SWIGEXCODE, directorconnect=\"\\n    SwigDirectorConnect();\") "
                                   "{} %{{: this($imcall, true) {{$excode$directorconnect\n{}  }}\n%}}\n",
                                   record.qualifiedName(), construct);
        csharpAfter = std::format("%typemap(csconstruct) {};\n", record.qualifiedName());
    }

    binding.before += std::format("#if defined(SWIGCSHARP)\n{}#elif defined(SWIGPYTHON)\n"
                                  "%feature(\"pythonappend\") {} %{{\n{}%}}\n#endif\n",
                                  csharpBefore, callable.name(), python);
    binding.after += std::format("#if defined(SWIGCSHARP)\n{}#elif defined(SWIGPYTHON)\n"
                                 "%feature(\"pythonappend\", \"\") {};\n#endif\n",
                                 csharpAfter, callable.name());
}

void SwigLifetimes::bindGrouped(const DeclarationView& record, const DeclarationView& callable,
                                const std::vector<LifetimeEdge>& edges, LifetimeBinding& binding,
                                std::string& cLines, SwigHostNames& names) {
    HostMembers& members = _members[std::string(record.id())];
    members.target = record.qualifiedName();
    members.grouped = true;
    reserveOnce(names, {"swigGroups", "SwigStore", "SwigReleaseGroup", "SwigReferenceComparer",
                        "swigReferenceComparer"}, members.target, SwigHost::CSharp, callable);
    reserveOnce(names, {"_swig_groups"}, members.target, SwigHost::Python, callable);
    std::string csharpActions;
    std::string pythonActions;

    for (const LifetimeEdge& edge : edges) {
        if (edge.mode == LifetimeMode::Clear) {
            csharpActions += std::format("      SwigReleaseGroup(\"{}\");\n", edge.group);
            pythonActions += std::format("    self.__dict__.get(\"_swig_groups\", {{}}).pop(\"{}\", None)\n",
                                         edge.group);
            cLines += std::format("/* Lifetime group '{}': '{}' releases its stored host proxies after the "
                                  "native call. */\n", edge.group, callable.qualifiedName());
            continue;
        }

        const std::string csharpParameter = SwigHostNames::parameterName(edge.parameter, SwigHost::CSharp);
        const std::string pythonParameter = SwigHostNames::parameterName(edge.parameter, SwigHost::Python);
        std::string replacement = "false";

        if (edge.mode == LifetimeMode::Replace) {
            replacement = "true";
        }

        csharpActions += std::format("      SwigStore(\"{}\", {}, {});\n", edge.group, csharpParameter,
                                     replacement);
        pythonActions += std::format("    groups = self.__dict__.setdefault(\"_swig_groups\", {{}})\n"
                                     "    holds = groups.setdefault(\"{}\", {{}})\n", edge.group);

        if (edge.mode == LifetimeMode::Replace) {
            pythonActions += "    holds.clear()\n";
        }

        pythonActions += std::format("    if {0} is not None:\n        holds[id({0})] = {0}\n", pythonParameter);
        cLines += std::format("/* Lifetime group '{}': '{}' stores the original host proxy after native "
                              "ownership is established. */\n", edge.group, callable.qualifiedName());
    }

    binding.before += std::format("#if defined(SWIGCSHARP)\n"
                                  "%typemap(csout, excode=SWIGEXCODE2) void {0} {{\n"
                                  "    lock (this) {{\n      $imcall;$excode\n{1}    }}\n  }}\n"
                                  "#elif defined(SWIGPYTHON)\n"
                                  "%feature(\"pythonappend\") {0} %{{\n{2}%}}\n#endif\n",
                                  callable.name(), csharpActions, pythonActions);
    binding.after += std::format("#if defined(SWIGCSHARP)\n%typemap(csout) void {0};\n"
                                 "#elif defined(SWIGPYTHON)\n%feature(\"pythonappend\", \"\") {0};\n#endif\n",
                                 callable.name());
}

LifetimeBinding SwigLifetimes::bind(const DeclarationView& record, const DeclarationView& callable,
                                    const std::vector<LifetimeEdge>& edges, const std::array<bool, 3>& resultHosts,
                                    std::string_view resultDeclaration, SwigHostNames& names) {
    LifetimeBinding binding;
    std::string cLines;
    std::vector<LifetimeEdge> arguments;
    std::vector<LifetimeEdge> grouped;

    for (const LifetimeEdge& edge : edges) {
        if (edge.fromResult) {
            bindResult(callable, edge, resultHosts, resultDeclaration, binding, cLines, names);
        } else if (edge.mode != LifetimeMode::Hold) {
            grouped.push_back(edge);
        } else {
            arguments.push_back(edge);
        }
    }

    if (!arguments.empty()) {
        bindArguments(record, callable, arguments, binding, cLines, names);
    }

    if (!grouped.empty()) {
        bindGrouped(record, callable, grouped, binding, cLines, names);
    }

    if (!cLines.empty()) {
        _cDirectives += "#if defined(SWIGC)\n%insert(\"cheader\") %{\n" + cLines + "%}\n#endif\n";
    }

    return binding;
}

std::string SwigLifetimes::hostMembers(const HostMembers& members, bool derived) {
    std::string_view typemap = "csdisposing";
    std::string_view baseDispose;

    if (derived) {
        typemap = "csdisposing_derived";
        baseDispose = "    base.Dispose(disposing);\n";
    }

    const bool deferred = members.deferredOwner || members.inheritedDeferredOwner;
    std::string guard;
    std::string heldDeclaration;
    std::string heldCapture;
    std::string heldRelease;

    if (deferred) {
        guard = "      if (SwigDeferDispose(disposing)) {\n"
                "        return;\n"
                "      }\n"
                "\n";
    }

    if (members.heldOwner) {
        heldDeclaration = "    global::System.Action<bool> swigReleaseOwner = null;\n";
        heldCapture = "      swigReleaseOwner = swigHeldOwner;\n"
                      "      swigHeldOwner = null;\n";
        heldRelease = "    swigReleaseOwner?.Invoke(disposing);\n";
    }

    return std::format("#if defined(SWIGCSHARP)\n%extend {0} {{\n%proxycode %{{\n{1}{2}%}}\n}}\n"
                       "%typemap({3}, methodname=\"Dispose\", methodmodifiers=\"protected\", "
                       "parameters=\"bool disposing\") {0} {{\n{4}    lock(this) {{\n{5}{6}{7}{8}    }}\n{9}{10}  }}\n#endif\n",
                       members.target, memberFields(members), memberMethods(members), typemap, heldDeclaration, guard,
                       DISPOSE_NATIVE, memberReleases(members), heldCapture, baseDispose, heldRelease);
}

std::string SwigLifetimes::hostMembers(std::string_view target, bool derived) const {
    for (const auto& [key, members] : _members) {
        if (members.target == target) {
            return hostMembers(members, derived);
        }
    }

    return std::string();
}

const std::map<std::string, HostMembers, std::less<>>& SwigLifetimes::members() const noexcept {
    return _members;
}

const std::map<std::string, DeclarationView, std::less<>>& SwigLifetimes::retainOwners() const noexcept {
    return _retainOwners;
}

const std::string& SwigLifetimes::cDirectives() const noexcept {
    return _cDirectives;
}

}  // namespace Volary::Core::Bind
