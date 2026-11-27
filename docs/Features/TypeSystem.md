---
title: Type System
---

# Feature: Type System

The Entropy Type System provides compile-time reflection, unique type identification (`TypeID`), and field introspection for C++ classes.

## Overview

`entropy-reflect` parses C++ declarations and writes a source description. Core provides native reflection tables (`Reflect`) and a shared SWIG interface generator (`Swig`). SWIG produces C, C# and Python bindings from that interface. Normal C++ compilation sees empty annotation macros.

The description records semantic type children, written forms and template argument types separately. Dependency discovery follows selected declarations to their required specializations without exporting unrelated members. Declaration-valued constants retain both their declaration identity and an evaluated value when Clang can establish one. Dependent types remain explicit description facts; their presence does not imply they have a concrete C representation.

Records retain the same `semantic_state` availability used by callable facts. `complete: false` with `semantic_state: "known"` describes an incomplete declaration; `semantic_state: "unavailable"` records failed optional compiler completion. A complete definition can also have unavailable optional member facts. Consumers can distinguish these outcomes from the persisted fields without parsing diagnostic messages; diagnostics still explain the failure.

Description and binding selection serve different purposes: `DESCRIBE` can include a qualified type in the source description even when it is not exported by a binding. Language bindings select marked declarations from that description.

Command-line hosts select no markers by default. Supply `--select` for the annotations the project exports; an empty selection intentionally produces no selected API. Target-property integration supplies its configured markers. `--describe-only` extracts compiler facts; annotation claiming and its unclaimed-operand diagnostics run when Reflect completes those facts during generation.

Clang supplies type identity, effective qualifiers, converted template arguments, declaration defaults and operation eligibility. The description retains written aliases alongside these facts, so project lowering rules can still match a specific alias. Template identity does not depend on whether an unrelated field caused its enclosing specialization to be discovered first. Discovery and specialization relationships finish before the binding modules consume the description.

Description format 3 separates opaque, declaration-kind-qualified identities from C++ spellings. Identities preserve complete declaring scopes, associated constraints and typed template argument values, including structural values and pointer subobject paths. Consumers must resolve an `id` through the description instead of parsing it as a type name. Scope facts separately record the source context used for spelling nested declarations. Constructor `explicit_specifier` facts distinguish known, dependent and failed evaluation. Reference validation follows the declaration-reference slots marked by the description schema, so documentation and extension strings are not interpreted as references.

Newly extracted type nodes also carry `canonical_identity` and `unqualified_identity`; these are compiler identity facts, while `canonical` and `unqualified_canonical` remain presentation spellings. Accessor matching and alias resugaring use the identity facts when present. Saved descriptions predating them retain their original fallback. An unnamed tag with a named field or variable declarator uses that declarator as its identity anchor, so moving the declaration does not change its identity. Truly unnamed declarations without such an anchor remain source-located. Compiler `member_lookup` facts include inherited nested types, class templates and enums, with the same access, using-declaration, hiding and ambiguity rules as methods.

Description is static reflection of the supplied C++ and its compilation target. It can include mixed visibility, nonstandard-layout records, references and unions. Each requested projection checks its own requirements; inclusion in the description does not guarantee that a declaration is supported by every language binding. A concrete method whose constraints are unsatisfied is not exported.

When members are described in full, records and class templates preserve every prospective destructor in `destructors`, including its constraints, access and annotations. The singular `destructor` identifies Clang's selected candidate for a complete, nondependent record and is null when selection is unavailable. Lifetime eligibility remains in `facts.special_members.destructor`; declaration order does not decide which destructor a binding uses.

## Usage

### 1. Marking
Put `ENTROPY_CLASS()` after the class-key and `ENTROPY_FIELD()` on its own line directly above each public data member.

```cpp
#include <EntropyCore/TypeSystem/Annotations.h>

class ENTROPY_CLASS() UserProfile {
public:
    ENTROPY_FIELD()
    float creditBalance = 0.0f;

    ENTROPY_FIELD()
    std::string username;

    ENTROPY_FIELD()
    glm::vec3 lastLocation;
};
```

Enable generation on an ordinary target. Its HEADERS file set supplies the parse
inputs; target compile settings supply the compiler context. No application-side
finalization call is required:

```cmake
find_package(EntropyReflect CONFIG REQUIRED)
add_library(MyApp src/UserProfile.cpp)
target_sources(MyApp PUBLIC FILE_SET HEADERS
    BASE_DIRS src FILES src/UserProfile.h)
set_target_properties(MyApp PROPERTIES
    ENTROPY_REFLECT ON
    ENTROPY_REFLECT_NAME my_app
    ENTROPY_REFLECT_PREFIX My)
```

`ENTROPY_REFLECT`, `ENTROPY_REFLECT_GENERATE_C` and
`ENTROPY_REFLECT_GENERATE_CSHARP` default to OFF. Requesting C implicitly enables
reflection; requesting C# enables reflection and C. These effective prerequisites
do not change the requested property values. Reflection writes the source
description and native metadata. Additional languages remain opt-in.

C# generation requires the SDK's installed `EntropyCanvasCSharpGen` package or
its in-tree host target. The helper discovers the package's `Tool` component
when the property is enabled. Core-only builds require no SDK dependency.

Use `ENTROPY_REFLECT_DESCRIBE` to include unannotated qualified types for downstream
generators. `ENTROPY_REFLECT_HEADERS` can override discovered header inputs. The
existing explicit `entropy_reflect()` function remains available to existing
projects; new application integration uses target properties.

Generation currently attaches to compiled libraries and executables, which own
the generated native definitions. Enabling it on an interface-only or utility
target is diagnosed during configuration. A header-only codebase can use the
library API directly or supply a compiled target to own its generated metadata.

### 2. Introspection
The generated `my_app.reflect.h` declares one `ReflectedType` per marked class, holding `ReflectedField` entries with each field's type as written, `offsetof` offset and `sizeof` size.

A bit-field has no address: its entry sets `bitWidth`, reports `offset` 0, and is copied out and in through its `read` and `write` functions.

```cpp
#include "generated/my_app.reflect.h"

const ReflectedType& type = MyUserProfileReflectedType;
Log::info("Inspecting type: {}", type.name);

for (std::size_t index = 0; index < type.fieldCount; ++index) {
    const ReflectedField& field = type.fields[index];
    Log::info("Field: {} {} (Offset: {}, Size: {})", field.type, field.name, field.offset, field.size);
}
```

`my_appReflectedTypes` lists every generated `ReflectedType`.

## Key Concepts

### `TypeID`
A 64-bit stable hash that uniquely identifies a type.

```cpp
TypeID id = createTypeId<UserProfile>();
```

### Annotation arguments
Every marker's arguments are recorded as written. Template sets read them from the description; `Reflect` stores them as strings in `ReflectedField::annotations`.

```cpp
ENTROPY_FIELD("intensity")
float lightIntensity = 1.0f;
```

## C, C# and Python bindings

The `Swig` module consumes the completed reflection description and emits one interface for the selected declarations. SWIG produces the requested C, C# and Python bindings from that interface. Generated names and APIs follow SWIG's language mappings. Inspect the generated interface and omission diagnostics when exposing a new API. For example, the shared interface omits an enum if any enumerator falls outside the signed `int` range, while the reflection description preserves the original value.

SWIG 4.5.1 marks its C backend experimental. C callers can invoke exposed native virtual methods. Implementing a native interface in the host uses SWIG directors, available in the C# and Python bindings for eligible classes. A C caller passing a task or buffer-edit callback transfers ownership of its context on entry, including when the wrapper rejects an argument. The caller supplies a release function if the context needs cleanup.

Generated proxies and views follow the native objects' lifetimes. Keep the owner alive while using a borrowed vector or span and reacquire the view after an operation that reallocates its storage. Dispose owning C# proxies when finished. The generator diagnoses and omits explicit object transfers, retained raw results, and asynchronous lifetime relationships it cannot represent. For a receiver that borrows a native object, keep that object alive for the duration of the relationship.

For example, Core's `ReadStream::read` and `IReadStream::read` borrow an output buffer until asynchronous completion and are omitted. Binding consumers can use `FileSystemService::readFile` for an owned read result. The C binding copies enum reference results by value, including elements of enum vectors. It omits signatures that require aliasing the storage of a C++ enum through a C pointer.

Python retains a callable passed as `std::function<void(bool)>` for the lifetime of the native callback. Invocation and release acquire the GIL. Drain native callbacks before interpreter shutdown. The managed `Action` and `Action<bool>` bridges catch callback exceptions and write their details to standard error on the invoking thread.

For eligible packed numeric vectors, generated C# `CopyFrom<T>` and `CopyTo<T>` copy contiguous data and check the native element size and destination length. Byte spans provide corresponding `CopyFrom` and `CopyTo` methods that require an exact length. These checks do not establish semantic equivalence between different managed and native layouts; callers must supply a matching layout.

### Compatibility and verification

`<name>.compat.json` records compatibility contributions from the active modules. Review the generated outputs and diagnostics as well as compatibility reports when changing exposed bindings; SWIG language output follows the selected SWIG version.

Ordinary `entropy_reflect()` builds automatically regenerate stale files in the build tree and compile those outputs. A missing or outdated checked-in compatibility baseline does not require manual acceptance before building a consumer. Set `COMPAT` in `entropy_reflect()` to provide the explicit `<name>_compat_check` target, which compares the current compatibility contributions against that baseline without writing it.

Each requested build checks content hashes for the compiler inputs, discovered headers, selected templates, generator resources, host executable and the reflection publisher's outputs. Preserving a timestamp does not hide a content change in those inputs or outputs; unchanged content skips the reflection generator. SWIG's language outputs use CMake's ordinary output and dependency timestamps and are not covered by that content check. The first extraction can run twice when it discovers previously untracked headers, so the accepted result has a verified input snapshot. An input change during generation fails that build without accepting a fresh state; the next build retries. Reflection, language bindings and downstream schema generation use this same target scheduling path.

The publisher records generated file ownership in a private `.<name>.outputs.json` file. A successful generation retires previously recorded files omitted from its new output set, even if they were edited separately. Files outside the recorded output set remain untouched. Describe-only runs preserve the renderer's outputs. Output file links retain their link identity during updates; retiring a link removes the link rather than its target. Replacement and retirement share rollback if publication fails.

Review the generated changes, then run `<name>_compat_update` to publish the complete generated set and its configured compatibility file. This explicit target also exists for bindings without `COMPAT`. Publication requires `BASELINE_TRIPLE` and `BASELINE_CONFIG` (default `Release`); a different target or configuration is rejected before any source files are changed. All files are staged before replacement, and failed replacements restore the accepted files. Other files in the baseline directory are preserved. Source targets requesting generation require a host tool; configure `EntropyCore::ReflectTool` or `ENTROPY_REFLECT_EXECUTABLE` when the tool is not built locally. Checked-in snapshots never replace generation. Imported prebuilt libraries use the matching metadata shipped in their installed package without loading host tooling.

Run `<name>_generated_check` from the same canonical target and configuration to compare every publishable file against its checked-in baseline. This also checks generated documentation and implementation files.

`ENTROPY_REFLECT_COMPAT_KEYS` (or `COMPAT_KEYS` for the explicit function) lets a
producer compare its complete set of compatibility contributions against selected
keys in a combined baseline during an explicit compatibility check. The actual key set must exactly match the declared
scope, and every selected value is checked. Core-only builds use this to check
the native portion of the existing combined baseline. Scoped runs cannot publish
or verify the full generated baseline; use the full provider set for those targets.

The build tracks transitive included headers through the generator's `<name>.d` dependency file, so changing an included type or default argument regenerates the bindings. Each binding name has its own parse inputs and outputs under `entropy_reflect/<name>/<configuration>`, allowing multiple reflected targets in one CMake directory.

Linked reflected dependencies also supply explicit generated-header dependencies. A consumer's reflection step waits for the dependency's current build outputs, including on a clean parallel build and through interface targets or aliases. This refreshes dependent SDK artifacts during ordinary builds; publishing the accepted source baselines remains the explicit operation described above.

Dependency readiness follows the same effective include directories as the parse command. CMake resolves transitive usage requirements, including conditional links; only providers whose generated include roots are available to the consumer contribute generated-header dependencies. Excluded providers do not regenerate solely for that consumer's reflection step.

For language-guarded include chains, add `add_dependencies(Consumer Provider)` when the consumer parses a header generated by another reflected target. CMake cannot evaluate the language guard in a custom target's dependency graph. When the guard comes through a directory-scoped imported target, also set `ENTROPY_REFLECT_GUARDED_INCLUDES` to `ON` on the consumer in its CMake directory; the parent finalizer cannot inspect the import's interface. The reflector applies the explicit target edge to its parse step and reports a missing edge before parsing. Ordinary directory-scoped imports retain automatic dependency inference.

Mutually visible reflection providers are excluded from this automatic ordering: visibility alone would create false generated-file cycles for valid mutually linked static libraries. If a reflection step within such a group actually reads another provider's generated headers, supply that ordering explicitly in CMake. Independent reflected headers in the group continue to build normally.

Parsing, description or binding errors leave the previous generated output set intact. The failed command still fails the build; retained files do not indicate successful regeneration.

Description schema tests use Python 3.11 or newer and the pinned dependencies in `Tests/Reflect/requirements.txt`. Install these into a virtual environment and pass that interpreter as `Python3_EXECUTABLE` when configuring. On Windows, run compiler-invoking reflection tests from a Visual Studio developer command prompt.

### Generating bindings with SWIG

Request `GENERATE C CSharp Python` on an `entropy_reflect` target, or set its `ENTROPY_REFLECT_GENERATE_C`, `ENTROPY_REFLECT_GENERATE_CSHARP` and `ENTROPY_REFLECT_GENERATE_PYTHON` properties. The tool writes one `<name>.i` from the completed reflection description. CMake passes that file to SWIG for each requested language. The C backend emits the C header and C++ wrapper with names prefixed by the binding name. The managed backend puts C# types in the namespace named by the binding and links its native wrapper into the target named by `LIBRARY`. A consumer of `assets` can write `using assets;` or qualify a type when importing multiple bindings. The Python backend builds an extension next to its Python module and requires the host interpreter and stable-ABI development files for Python 3.10 or newer.

The monorepo vcpkg manifest and EntropyCore's standalone `reflect` feature install SWIG 4.5.1 for the build host. CI uses that feature on Windows, macOS and Linux. When using an installed EntropyReflect package, add its shipped SWIG overlay to the consuming vcpkg configuration and declare `{ "name": "swig", "host": true }` in the consuming manifest. A host SWIG installation is also discoverable on `PATH` or through `ENTROPY_REFLECT_SWIG_EXECUTABLE`. Configuration checks the version, standard library and C, C# and Python backends. Published bindings run without the generator.

To inspect an interface from a saved description, run:

```sh
entropy-reflect --description assets.description.json --name assets --prefix Assets --output-dir generated --generate Swig
```

To compile and exercise the generated bindings:

```sh
cmake -S EntropyCore -B build/swig-check -DENTROPY_ENABLE_TESTS=ON -DVCPKG_MANIFEST_FEATURES=reflect
cmake --build build/swig-check --config Release --target entropy-reflect
ctest --test-dir build/swig-check -C Release -R 'EntropyReflect.Swig' --output-on-failure
```

The shared fixture compiles a C consumer and, when their toolchains are available, executes .NET and Python consumers. The Python test includes callbacks from a native worker thread.

## Downstream generators and annotations

The installed `EntropyCore::Reflect` library owns parsing, description loading, generation and publication. `entropy-reflect` uses that same library. A downstream host tool links the library without linking the EntropyCore runtime. Include public headers from `EntropyReflect/`.

`find_package(EntropyReflect CONFIG REQUIRED)` exposes the library and host tool. A build that only runs the utility can request `COMPONENTS Tool`, which does not load Clang or other library development packages. The CMake target-property integration discovers that host component lazily, outside the cross-compilation target's package roots. A consuming project that generates bindings needs the host component or an explicit `ENTROPY_REFLECT_EXECUTABLE`.

`Generator::describe()` returns owned JSON and dependency paths; its compiler state has already been destroyed when it returns. Set `Config::headers` and `arguments` for direct inputs, or `descriptionFile` to load an existing artifact without parsing again. Set `describe` to explicitly include an ordinary, unannotated component. `Volary::Core::Bind::Description` borrows that document: keep the JSON alive and unchanged while using its index or returned pointers. `visitDeclarations()` traverses declarations and declared members; `visitTypes()` traverses typed semantic and written edges. Neither walks arbitrary documentation or extension strings.

Prefer `Description::declarations()` and `declaration(id)` when writing a generator. Their `DeclarationView` objects expose fields, methods, parameters, bases and owners; `TypeView` follows semantic sugar and resolves referenced declarations. These views borrow the original document and retain mixed visibility:

```cpp
const auto* reflection = run.completed<Volary::Core::Bind::Description>("Reflect");
if (reflection == nullptr)
{
    return {}; // Checked access already reported the missing product.
}
const auto component = reflection->declaration(componentId);
for (const auto field : component.fields())
{
    const auto type = field.type().semantic();
    // Select supported field/type facts for this generator's output.
}
```

Direct JSON access remains supported at equivalent capability. `description()`, each view's `json()` and `Description::extensions()` retain source facts and downstream data. Completed reflection stores effective annotation values and provenance in `reflection.annotations`; `Description::annotation(id, name)` reads the interpreted value. Use JSON for serialization, inspection, generic transformations or dynamic handling. Typed access is the recommended integration; both interfaces share the same storage and interpretation.

Callable source annotations retain a `parameters` array containing the parameter names at the declaration that wrote the annotation; null entries denote unnamed parameters. Callable `direct_calls` facts record Clang's exact-target overload outcome for supplied argument counts. Downstream generators can inspect these facts when applying their own policies.

Register a factory for each downstream `Volary::Core::Bind::IGeneratorModule`, then request its name in `targets`:

```cpp
config.modules.push_back([] { return std::make_unique<YamlGenerator>(); });
config.targets = {"Yaml"};
Generator generator(config);
auto described = generator.describe();
if (!described.succeeded)
{
    return 1;
}
auto generated = generator.generate(described.description);
return generated.succeeded && generator.publish(generated.files) ? 0 : 1;
```

A schema or data generator declares `parentName()` as `"Reflect"` and consumes `run.completed<Volary::Core::Bind::Description>("Reflect")`. A programmatic generator can override `emit(const ModuleRun&, const Json&)` and return `OutputFile` contents; it need not enable C bindings. `buildView()` supports a template projection, with `usesTemplates()` and `templateDirectory()` selecting its resources. Each run creates fresh instances and rejects duplicate names, missing parents and dependency cycles. Use `run.report` for located errors; failed generation returns no files to publish.

Completed public products can be serialized with `product.json().dump()` or `run.completedJson(parentName())->dump()`. The build also writes completed products under `products.<module>` in the `.bound.json` report. Its `views` member retains optional template projections. Completed Reflection is included even when a downstream generator does not request native C++ accessor tables.

Checked product access exposes only the module's declared direct parent, reports
absent or wrong-type products, and works without RTTI. Root reflection alone
receives the input description. Each dependent interprets its own annotations from its completed parent. Descendants cannot
read a sibling or skip their parent to access raw input or an earlier product.
A producer overrides `completedProduct()` and
returns `CompletedProduct::borrow(facts, jsonFacts, annotationFacts)`. The optional third argument forwards the producer's neutral `Annotations::Facts`; include its equivalent `annotation_facts` envelope in the product JSON. All borrowed objects must remain alive and
unmodified through report collection. Products become visible only after the
producer's view, templates and emission all succeed. Modules are noncopyable and
nonmovable; consumers borrow products within the generation run. `run.published()`
checks whether the calling module completed successfully during report collection.
The registry is private, and dependent modules are destroyed before their producers.

`contributeExports()` receives an isolated object with an empty `types` array.
Join identities by `(id, kind)` and add metadata owned by your module. Common
`qualified`, `c_name` and `form` facts must agree; empty common spellings can be
completed by a descendant. Other fields and report-level keys have one owner.
Optional `type_defaults` supply that owner's missing fields after assembly, such
as inactive managed names, and are not serialized. Parent-first assembly uses
stable sibling ordering and diagnoses conflicting ownership.

Downstream generators register through the existing CMake generator registration and their host calls `Generator::runCommandLine()` with its module factories and resource defaults. Schema and data generators can consume completed reflection independently of the SWIG language outputs.

A downstream data generator can register a default `PROFILE` and a
`PROFILE_PROPERTY` naming its per-target override. The selected file is passed
through the existing `--profile` option and tracked by content for that
generator's replay. Relative defaults resolve at registration; relative target
overrides resolve from the target's source directory. This does not change the
primary reflection or binding profile. Binding modules continue to share the
owner's `ENTROPY_REFLECT_PROFILE`.

Downstream annotations do not require additions to Core's purpose enum. Declare
the tag's syntax once, alongside its declaration, and use the existing variadic
markers. `ENTROPY_ANNOTATION` is empty outside reflection parsing:

```cpp
#if defined(ENTROPY_REFLECT_PARSE)
namespace Example {
enum Annotation {
    YamlName ENTROPY_ANNOTATION(R"({"name":"example::yaml_name","owner":"ComponentYaml",
        "marker":"entropy::field","targets":["field"],"arguments":["string"]})")
};
}
#endif

ENTROPY_FIELD(Example::YamlName, "movementSpeed")
float speed = 5.0f;
```

The `ComponentYaml` generator attaches its interpretation to that completed
definition through `registerAnnotations()`:

```cpp
annotations.addDefinition({"example::yaml_name", "entropy::field",
    "Example::YamlName", {"field"}, {Annotations::ArgumentKind::String},
    [](const Json&, const Json& values, Report&) { return values.at(0).at("value"); }});
```

The semantic name, source marker and typed tag are distinct identities. A
definition records its owner, marker/tag pair, allowed declaration kinds and
exact operand types. Reflection resolves the tag to its declaration ID and
completes each occurrence's operand range once. Consumers use those ranges; they
do not scan raw operands again. A known tag consumes exactly its declared
operands, so a C name can appear before or after that invocation. Whole custom
markers also declare syntax before Reflection completion, with an empty tag.
That declaration owns all of the marker's operands and takes precedence over
conventional C purpose syntax; C does not reinterpret its payload. A requested
generator then attaches interpretation to the matching completed definition.
Programmatic-only meanings have no source marker and may be registered directly
by their requested generator.

Accepted operand categories are strings, booleans, signed and unsigned integers,
floating values and declaration references. Numeric values validate their
complete compiler spelling and retain the original string, including integers
wider than 64 bits, extended-precision floating values, infinities and NaNs;
validation never converts them to a narrower machine type. Interpretation
receives supported declaration metadata and validated typed values. An absent
callback keeps the typed argument array. Each module reads its own result with
`run.annotations->find(declarationId, "example::yaml_name")` and its origins with
`provenance()`.

Neutral source occurrences, declarative vocabulary, programmatic additions and
referenced declaration metadata travel through the declared parent as
`Annotations::Facts`. This projection contains no compiler type graph. Access it
through `run.completedAnnotations(parentName())`; generators needing type
information use their completed parent's typed product.

Registration accepts a declaration ID or resolves a qualified registration name
to an ID, including scoped enumerators. A requested generator may attach an
interpreter only to matching syntax owned by that generator. Conflicting owners
or framing fail regardless of declaration order. The fixed C purpose/use-site
vocabulary is completed by Reflection from Core's declaration IDs; project
metadata cannot grant `C.*` or `Reflection.*` meanings or consumer roles. Ordinary
select markers use `Reflection.Marker.<marker>` for source/programmatic parity;
the former `C.Binding.<marker>` programmatic name resolves to that neutral marker.
Reflection validates shared annotation framing, including permitted target kinds,
even when C is not requested. C validates its exported names and the semantic
requirements of its purposes and use-site grammar only when C is requested.

Programmatic additions use the same definition and validation. Add them before constructing any borrowed index:

```cpp
Annotations::Definition syntax{"example::yaml_name", "entropy::field", "Example::YamlName",
    {"field"}, {Annotations::ArgumentKind::String}, {}};
Annotations::addDefinition(document, syntax, "ComponentYaml", report);
Annotations::add(document, fieldId, "example::yaml_name",
    Json::array({Json{{"kind", "string"}, {"value", "movementSpeed"}}}),
    "ProjectImporter", report, "ComponentYaml");
```

`addDefinition` stores syntax under `extensions.annotation_definitions`; an
interpreter is never serialized. It is unnecessary when the source declaration
already supplies the same syntax. The final optional argument of `add` names the
generator owning the meaning, separately from the supplier recorded in
`provenance.provider`. Declared names resolve ownership from completed vocabulary.
Unknown names with an explicit owner fail when that owner runs; absent owners
preserve their additions for replay. Unknown names without an owner are preserved
with a warning.

Source annotations remain unchanged. Reflection completes syntax and membership
before any requested module registers interpretation. Linking a provider does
not change neutral facts, operand claiming or diagnostics. Known syntax with
invalid targets, operand counts or types fails during neutral completion, even
when its generator is absent. An unclaimed source operand produces one warning;
the remaining tail stays opaque and is preserved without interpretation. It is
not passed to C for guessing. Equal source and programmatic results retain both
origins; conflicting interpreted values fail in their owning generator. Custom
annotations remain optional for ordinary schema inputs.

For facts absent from the neutral description, implement `IReflectionExtension::name()` and `extract(const clang::Decl&, const Json&)`, then add a shared const instance to `Config::extensions`. `extract()` runs while that declaration's AST is alive and returns an owned object; it may read Clang APIs but must not retain AST pointers or mutate compiler state. Repeated completion can revisit a declaration, so extraction must be deterministic. Empty objects add no facts. Invalid registrations, nonobject results and exceptions produce errors and prevent publication.

An extractor that calls Clang APIs explicitly adds the relevant compiler headers
and libraries to its own target, such as `clangAST` and `CLANG_INCLUDE_DIRS` from
`find_package(Clang CONFIG REQUIRED)`. Ordinary modules that consume the saved
description needs only the installed public generator API.

Descriptions without extensions remain format 3. Facts, programmatic annotations
or declarative syntax use format 4's `extensions` envelope: `facts[namespace]`
carries compiler provenance and declaration-keyed owned objects; `annotations`
carries programmatic provider provenance; optional `annotation_definitions`
carries syntax and ownership. These survive save/load without changing compiler
facts. The published JSON Schema describes these forms, and loading validates
the version, envelope, diagnostics and extension declaration references before
generation.
