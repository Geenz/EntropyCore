# Component YAML generator

This standalone example consumes the installed `EntropyCore::Reflect` library.
Its only additional dependency is vcpkg's `yaml-cpp`. It does not link the
EntropyCore runtime or require C bindings.

The example uses `Description::declarations()`, `DeclarationView::fields()` and
`TypeView::semantic()` for traversal. Each view's `json()` retains the same facts
for direct JSON handling; this example uses it for evaluated initializer values.
Typed views are the preferred integration, while JSON remains supported for
serialization and dynamic consumers.

The module declares `parentName()` as `"Reflect"`. Its `ModuleRun` reads the
completed product with `run.completed<Volary::Core::Bind::Description>("Reflect")`; the
equivalent JSON is available through `run.completedJson("Reflect")`. The completed
document includes preserved source declarations, selection reasons and neutral
annotation inputs. Register this module's meanings in `registerAnnotations`, then
use `run.annotations->find(field.id(), name)` for interpreted values, including
annotations added programmatically. Provider interpretations do not enter their
parent's completed reflection product.

Only the immediate declared parent is visible. A module inserted between this
generator and reflection must publish the completed facts its own children need.
Raw input and arbitrary ancestor access are unavailable. A YAML/schema-only request
completes reflection without requesting C++ table templates. Explicit `Reflect`
generation still emits those templates and applies their accessibility rules.

Configure this directory with `EntropyReflect_DIR` pointing to the installed
`lib/cmake/EntropyReflect` directory and the usual vcpkg toolchain. Build
`component-yaml`, then run:

```sh
component-yaml app.description.json MovementComponent generated
```

The producer's description must include the selected class at full detail. An
explicit `ENTROPY_REFLECT_DESCRIBE` target property can select an unannotated
class. The example also demonstrates direct parsing through `Generator::describe`
in its tests; this is the same library path used by the command-line utility.

```cpp
class MovementComponent
{
public:
    bool enabled = false;
    float speed = 5.0f;

private:
    float _elapsed = 0.0f;
};
```

The output contains public, nonstatic fields with compiler-evaluated boolean,
integer or floating-point initializers. Private fields remain available in the
description. Unsupported types, unavailable constants and duplicate output names
produce diagnostics instead of incomplete presets. Constructors are not executed.

```yaml
component: MovementComponent
values:
  enabled: false
  speed: 5
```

Annotations are optional. A downstream parse-only enum can guide this module
through the existing variadic marker:

```cpp
namespace Example {
enum Tags {
    YamlName ENTROPY_ANNOTATION(R"({"name":"Example.YamlName","owner":"ComponentYaml","marker":"entropy::field","targets":["field"],"arguments":["string"]})")
};
}

ENTROPY_FIELD(Example::YamlName, "movementSpeed")
float speed = 5.0f;
```

The tag declaration supplies syntax once: the owner, meaning, marker, permitted
targets and operand kinds. Reflection completes those occurrence boundaries before
any generator runs. A USD host can therefore preserve a YAML-tagged field without
linking the YAML emitter. `ComponentYaml::registerAnnotations` attaches the
interpretation to that declared syntax; it cannot change the owner or operand
range. Whole-marker meanings already have a source boundary and need no tag
declaration.

Programmatic tools can persist the same declarative facts with
`Annotations::addDefinition(document, definition, "ComponentYaml", report)`.
The `extensions.annotation_definitions` JSON array exposes the equivalent input.
Interpreters and reserved C roles are never accepted from project metadata.
Unknown typed occurrences produce one neutral warning; the remaining operands are
preserved as an opaque tail rather than guessed into another generator's grammar.

An absent optional tag leaves the semantic definition available for programmatic
additions. Tests apply `Annotations::add`, save and reload the description, and
compare output with the source-annotated case. Both paths retain provenance and
reject conflicts.

Run `ctest --output-on-failure` in the example build directory to exercise the
installed library, mixed visibility, zero/false defaults, source/programmatic
annotation parity and rejection cases.
