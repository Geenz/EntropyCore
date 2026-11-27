---
title: Type System
sidebar:
  order: 4
---

# Type System Architecture

The Entropy Type System provides static reflection for C++ classes. It creates a bridge between static C++ types and dynamic systems like Scripting and Serialization.

## Reflection Pipeline

`entropy-reflect` uses Clang to describe declarations selected from the configured C++ headers. Explicit `DESCRIBE` roots can include types that are not binding roots. Core's `Reflect` stage completes and publishes those reflection facts and generates `<name>.reflect.h` and `<name>.reflect.cpp` with constant-initialized `ReflectedType` tables. Only after Reflect succeeds does C consume its completed description and generate the native ABI. EntropyCanvasSDK owns `CSharp`, which consumes the completed C product through the same `EntropyCore::Reflect` library in `entropy-csharp-gen`. Schema and data generators consume completed reflection directly and do not require C.

Downstream language modules consume the public completed `CBinding` through
their parent module. The C backend's `Resolver`, `CRules` and `CView` remain
internal implementation: they construct that result, while downstream generators
read it without depending on their headers or rerunning C's decisions.
`ModuleRun::completed<T>()` checks declared ancestry and product type without RTTI.
Semantic description views and completed products expose JSON at equivalent
capability. Typed APIs are the recommended downstream interface; JSON remains
supported for interchange and dynamic consumers. Both share the producer's facts
and generation-run lifetime.

```mermaid
flowchart TD
    Source["Annotated C++"] --> Clang["Clang"]
    Clang --> Reflect["Completed reflection (Reflect)"]
    Reflect --> Tables["Generated ReflectedType tables"]
    Reflect -->|C module| C["Completed C ABI"]
    C -->|CSharp module| CS["C# API"]
    Reflect --> Schema["Schema / data generators"]
    Tables -->|Runtime| Usage["Serialization / Scripting"]
```

The generated compatibility manifest keeps `c_abi` and `cs_api` separate. Managed naming, properties, optional arguments and nullable types are checked without changing the native ABI hash. Both are compared through the explicit `<name>_compat_check` target; ordinary builds automatically regenerate stale outputs without requiring baseline acceptance. Project profiles supply managed naming and task-role mappings; they do not require duplicate C++ declarations. See [binding usage and verification](../../Features/TypeSystem.md#c-and-c-bindings).

## Core Components

### `ReflectedType`
Generated metadata for a single marked class.
*   **Name**: The class name.
*   **Id**: FNV-1a-64 hash of the qualified name.
*   **Size**: `sizeof` of the class.
*   **Fields**: Array of `ReflectedField`.

### `ReflectedField`
Generated metadata for a single marked public member variable.
*   **Name**: "creditBalance".
*   **Type**: The field's type as written in the source.
*   **Offset**: Byte offset from `this` (via `offsetof`).
*   **Size**: `sizeof` of the field.
*   **Annotations**: The `ENTROPY_FIELD()` arguments, recorded as written.
*   **Bit-fields**: `bitWidth` is the declared width; `read` and `write` copy the value out and in, and `offset` is 0.

## Serialization Workflow

The primary use case for the type system is zero-boilerplate serialization.

1.  **Traverse**: The `Serializer` iterates over `ReflectedType::fields`.
2.  **Access**: Uses `offset` to read data from the instance pointer.
3.  **Write**: Dispatches to the appropriate writer based on the field's `type`.
