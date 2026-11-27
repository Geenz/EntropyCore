# Valid C++ must describe without an infinite completion chain or fatal optional exception-specification queries.
foreach(_entropy_variable IN ITEMS TOOL SOURCE_DIR WORK_DIR CXX GENERATOR)
    if("${${_entropy_variable}}" STREQUAL "")
        message(FATAL_ERROR "CheckDescriberTraversal: ${_entropy_variable} is required")
    endif()
endforeach()

include("${CMAKE_CURRENT_LIST_DIR}/CheckBuild.cmake")

file(MAKE_DIRECTORY "${WORK_DIR}")

# Lowerings need compiler facts even when selected declarations use none of these native scalar types.
# Explicit targets keep this regression independent of the host ABI and require no target SDK headers.
file(WRITE "${WORK_DIR}/NativeScalarFacts.h" [=[
void __attribute__((annotate("sample::api"))) nativeScalarFacts();
]=])
file(WRITE "${WORK_DIR}/native-headers.txt" "${WORK_DIR}/NativeScalarFacts.h\n")
foreach(_entropy_target IN ITEMS i686-pc-windows-msvc x86_64-pc-windows-msvc x86_64-unknown-linux-gnu)
    file(WRITE "${WORK_DIR}/native-flags.rsp" "-std=c++20\n--target=${_entropy_target}\n-funsigned-char\n")
    execute_process(COMMAND "${TOOL}" --response-file "${WORK_DIR}/native-flags.rsp"
        --header-list "${WORK_DIR}/native-headers.txt" --source-root "${WORK_DIR}"
        --output-dir "${WORK_DIR}/native-${_entropy_target}" --name native --select sample::api
        TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Native scalar facts generation failed for ${_entropy_target} (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()
    file(READ "${WORK_DIR}/native-${_entropy_target}/native.description.json" _entropy_native)
    if(_entropy_target MATCHES "^i686")
        set(_entropy_native_size 4)
    else()
        set(_entropy_native_size 8)
    endif()
    foreach(_entropy_type IN ITEMS size_t ptrdiff_t intptr_t uintptr_t intmax_t uintmax_t)
        if(_entropy_type MATCHES "max_t$")
            set(_entropy_expected_size 8)
        else()
            set(_entropy_expected_size "${_entropy_native_size}")
        endif()
        if(_entropy_type MATCHES "^(size_t|u)")
            set(_entropy_expected_signed OFF)
        else()
            set(_entropy_expected_signed ON)
        endif()
        string(JSON _entropy_size GET "${_entropy_native}" target builtins "${_entropy_type}" size)
        string(JSON _entropy_signed GET "${_entropy_native}" target builtins "${_entropy_type}" signed)
        if(NOT _entropy_size EQUAL _entropy_expected_size OR
           NOT "${_entropy_signed}" STREQUAL "${_entropy_expected_signed}")
            message(FATAL_ERROR "${_entropy_target} ${_entropy_type}: expected size=${_entropy_expected_size}, signed=${_entropy_expected_signed}; got size=${_entropy_size}, signed=${_entropy_signed}")
        endif()
    endforeach()
    string(JSON _entropy_bool_size GET "${_entropy_native}" target builtins bool size)
    string(JSON _entropy_char_signed GET "${_entropy_native}" target builtins char signed)
    string(JSON _entropy_long_size GET "${_entropy_native}" target builtins long size)
    string(JSON _entropy_wchar_size GET "${_entropy_native}" target builtins wchar_t size)
    string(JSON _entropy_wchar_signed GET "${_entropy_native}" target builtins wchar_t signed)
    if(_entropy_target MATCHES "linux")
        set(_entropy_expected_long_size 8)
        set(_entropy_expected_wchar_size 4)
        set(_entropy_expected_wchar_signed ON)
    else()
        set(_entropy_expected_long_size 4)
        set(_entropy_expected_wchar_size 2)
        set(_entropy_expected_wchar_signed OFF)
    endif()
    if(NOT _entropy_bool_size EQUAL 1 OR _entropy_char_signed OR
       NOT _entropy_long_size EQUAL _entropy_expected_long_size OR
       NOT _entropy_wchar_size EQUAL _entropy_expected_wchar_size OR
       NOT "${_entropy_wchar_signed}" STREQUAL "${_entropy_expected_wchar_signed}")
        message(FATAL_ERROR "${_entropy_target}: compiler bool, char, long or wchar_t facts were lost")
    endif()
endforeach()

set(_entropy_fixture "${SOURCE_DIR}/Tests/Reflect/Describe")
file(WRITE "${WORK_DIR}/headers.txt" "${_entropy_fixture}/Traversal.h\n")
entropy_reflect_check_build(traversal OBJECT SOURCES "${_entropy_fixture}/Traversal.h"
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Traversal source is not valid C++ (${_entropy_result})\n${_entropy_output}")
endif()

execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
    --header-list "${WORK_DIR}/headers.txt" --source-root "${_entropy_fixture}"
    --output-dir "${WORK_DIR}/generated" --name traversal --select sample::api
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Traversal generation failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()

file(READ "${WORK_DIR}/generated/traversal.description.json" _entropy_description)
string(JSON _entropy_count LENGTH "${_entropy_description}" declarations)
if(_entropy_count GREATER 40)
    message(FATAL_ERROR "Traversal expanded more than the finite fixture declarations")
endif()
math(EXPR _entropy_last "${_entropy_count} - 1")
set(_entropy_finite 0)
set(_entropy_terminating 0)
set(_entropy_selected FALSE)
foreach(_entropy_index RANGE ${_entropy_last})
    string(JSON _entropy_entry GET "${_entropy_description}" declarations ${_entropy_index})
    string(JSON _entropy_kind GET "${_entropy_entry}" kind)
    string(JSON _entropy_name ERROR_VARIABLE _entropy_missing GET "${_entropy_entry}" qualified)
    string(JSON _entropy_level GET "${_entropy_entry}" described)
    if(_entropy_kind STREQUAL "record" AND _entropy_level STREQUAL "full")
        if(_entropy_name STREQUAL "sample::Finite")
            math(EXPR _entropy_finite "${_entropy_finite} + 1")
        elseif(_entropy_name STREQUAL "sample::Terminating")
            math(EXPR _entropy_terminating "${_entropy_terminating} + 1")
        elseif(_entropy_name STREQUAL "sample::ExceptionSpecs")
            string(JSON _entropy_methods LENGTH "${_entropy_entry}" methods)
            math(EXPR _entropy_method_last "${_entropy_methods} - 1")
            foreach(_entropy_method RANGE ${_entropy_method_last})
                string(JSON _entropy_method_name GET "${_entropy_entry}" methods ${_entropy_method} name)
                if(_entropy_method_name STREQUAL "selected")
                    string(JSON _entropy_selected GET "${_entropy_entry}" methods ${_entropy_method} noexcept nothrow)
                endif()
            endforeach()
        endif()
    endif()
endforeach()
if(NOT _entropy_finite EQUAL 2 OR NOT _entropy_terminating EQUAL 1 OR NOT _entropy_selected)
    message(FATAL_ERROR "Finite nesting or selected noexcept facts were lost: finite=${_entropy_finite}, terminating=${_entropy_terminating}, noexcept=${_entropy_selected}")
endif()
# Pointer-only edges stop at identity, including an already-defined explicit specialization.
# The full-level count above therefore includes only the directly required Terminating<int>.


# Keep these semantic cases separate from the expanding fixture: unrelated owner uses must not fill in missing facts.
entropy_reflect_check_build(semantic OBJECT SOURCES "${_entropy_fixture}/SemanticFacts.h"
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Semantic facts source is not valid C++ (${_entropy_result})\n${_entropy_output}")
endif()

file(WRITE "${WORK_DIR}/semantic-headers.txt" "${_entropy_fixture}/SemanticFacts.h\n")
execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
    --header-list "${WORK_DIR}/semantic-headers.txt" --source-root "${_entropy_fixture}"
    --output-dir "${WORK_DIR}/semantic" --name facts --select sample::api
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Semantic facts generation failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()
file(READ "${WORK_DIR}/semantic/facts.description.json" _entropy_facts)
string(JSON _entropy_fact_count LENGTH "${_entropy_facts}" declarations)
math(EXPR _entropy_fact_last "${_entropy_fact_count} - 1")

macro(_entropy_index_facts)
    # CMake reparses the complete JSON argument for every string(JSON) call. Index entries once rather than
    # repeatedly rescanning the large description for every semantic assertion.
    set(_entropy_fact_keys)
    foreach(_entropy_index RANGE ${_entropy_fact_last})
        string(JSON _entropy_indexed_entry GET "${_entropy_facts}" declarations ${_entropy_index})
        string(JSON _entropy_name GET "${_entropy_indexed_entry}" qualified)
        string(JSON _entropy_kind GET "${_entropy_indexed_entry}" kind)
        string(SHA256 _entropy_key "${_entropy_kind}|${_entropy_name}")
        if(NOT _entropy_key IN_LIST _entropy_fact_keys)
            list(APPEND _entropy_fact_keys "${_entropy_key}")
            set(_entropy_fact_${_entropy_key} "${_entropy_indexed_entry}")
        endif()
    endforeach()
endmacro()

function(_entropy_fact_entry output name kind)
    string(SHA256 _entropy_key "${kind}|${name}")
    if(NOT _entropy_key IN_LIST _entropy_fact_keys)
        message(FATAL_ERROR "Missing ${kind} ${name}")
    endif()
    set(${output} "${_entropy_fact_${_entropy_key}}" PARENT_SCOPE)
endfunction()

_entropy_index_facts()

function(_entropy_fact_equal object expected)
    string(JSON _entropy_value GET "${object}" ${ARGN})
    if(NOT "${_entropy_value}" STREQUAL "${expected}")
        message(FATAL_ERROR "${ARGN}: expected '${expected}', got '${_entropy_value}'")
    endif()
endfunction()

function(_entropy_fact_core output type)
    while(TRUE)
        string(JSON _entropy_kind GET "${type}" kind)
        if(_entropy_kind STREQUAL "alias" OR _entropy_kind STREQUAL "using")
            string(JSON type GET "${type}" target)
        elseif(_entropy_kind STREQUAL "deduced")
            string(JSON type GET "${type}" deduced)
        elseif(_entropy_kind STREQUAL "decltype")
            string(JSON type GET "${type}" underlying)
        elseif(_entropy_kind STREQUAL "attributed")
            string(JSON type GET "${type}" equivalent)
        else()
            set(${output} "${type}" PARENT_SCOPE)
            return()
        endif()
    endwhile()
endfunction()

_entropy_fact_entry(_entropy_entry "facts::LaterDefault" class_template)
_entropy_fact_equal("${_entropy_entry}" int params 0 default type name)
_entropy_fact_entry(_entropy_entry "facts::namedDefault" function)
_entropy_fact_equal("${_entropy_entry}" decl params 0 default value kind)
_entropy_fact_equal("${_entropy_entry}" "variable:facts::count" params 0 default value id)
_entropy_fact_equal("${_entropy_entry}" int params 0 default value evaluated kind)
_entropy_fact_equal("${_entropy_entry}" 4 params 0 default value evaluated value)
_entropy_fact_entry(_entropy_entry "facts::macroDefault" function)
_entropy_fact_equal("${_entropy_entry}" "FACTS_COUNT + 1" params 0 default text)
_entropy_fact_equal("${_entropy_entry}" 5 params 0 default value value)
_entropy_fact_entry(_entropy_entry "facts::DependentTypes" class_template)
_entropy_fact_equal("${_entropy_entry}" dependent_name fields 0 type kind)
_entropy_fact_equal("${_entropy_entry}" value_type fields 0 type name)
_entropy_fact_equal("${_entropy_entry}" template_parameter fields 0 type qualifier_type kind)
_entropy_fact_equal("${_entropy_entry}" dependent_specialization fields 1 type pointee kind)
_entropy_fact_equal("${_entropy_entry}" template_parameter fields 1 type pointee args 0 type kind)
_entropy_fact_equal("${_entropy_entry}" Count fields 2 type extent_expression text)
_entropy_fact_equal("${_entropy_entry}" record fields 3 type pointee kind)
_entropy_fact_entry(_entropy_entry "facts::laterFunction" function)
_entropy_fact_equal("${_entropy_entry}" 19 params 0 default value value)
_entropy_fact_equal("${_entropy_entry}" "sample::api" annotations 0 name)
foreach(_entropy_function IN ITEMS leadingConstraint parameterConstraint)
    _entropy_fact_entry(_entropy_entry "facts::${_entropy_function}" function)
    _entropy_fact_equal("${_entropy_entry}" dependent constraints)
    string(JSON _entropy_constraints LENGTH "${_entropy_entry}" constraint_expressions)
    if(NOT _entropy_constraints EQUAL 1)
        message(FATAL_ERROR "${_entropy_function}: its associated constraint expression was lost")
    endif()
endforeach()
_entropy_fact_entry(_entropy_entry "facts::Defaults" record)
string(JSON _entropy_methods LENGTH "${_entropy_entry}" methods)
math(EXPR _entropy_method_last "${_entropy_methods} - 1")
foreach(_entropy_method RANGE ${_entropy_method_last})
    string(JSON _entropy_name GET "${_entropy_entry}" methods ${_entropy_method} name)
    if(_entropy_name STREQUAL "later")
        _entropy_fact_equal("${_entropy_entry}" 17 methods ${_entropy_method} params 0 default value value)
    endif()
endforeach()

# Dependent values must not masquerade as zero, including an implicit successor.
foreach(_entropy_enum IN ITEMS "facts::EnumValues::Value" "facts::EnumValues<4>::Value")
    _entropy_fact_entry(_entropy_entry "${_entropy_enum}" enum)
    _entropy_fact_equal("${_entropy_entry}" 7 enumerators 0 value value value)
    _entropy_fact_equal("${_entropy_entry}" 9 enumerators 3 value value value)
    _entropy_fact_equal("${_entropy_entry}" 10 enumerators 4 value value value)
    if(_entropy_enum STREQUAL "facts::EnumValues::Value")
        foreach(_entropy_enumerator IN ITEMS 1 2)
            string(JSON _entropy_value_type TYPE "${_entropy_entry}" enumerators ${_entropy_enumerator} value value)
            if(NOT _entropy_value_type STREQUAL "NULL")
                message(FATAL_ERROR "Dependent enumerator ${_entropy_enumerator} fabricated an integer")
            endif()
        endforeach()
    else()
        _entropy_fact_equal("${_entropy_entry}" 4 enumerators 1 value value value)
        _entropy_fact_equal("${_entropy_entry}" 5 enumerators 2 value value value)
    endif()
endforeach()

_entropy_fact_entry(_entropy_entry "facts::DeferredOwner" record)
string(JSON _entropy_noexcept_type TYPE "${_entropy_entry}" facts special_members copy_constructor noexcept)
if(NOT _entropy_noexcept_type STREQUAL "NULL")
    message(FATAL_ERROR "Unused implicit copy exception specification was evaluated")
endif()

_entropy_fact_entry(_entropy_entry "facts::hiddenValue" function)
_entropy_fact_equal("${_entropy_entry}" "sample::api" selected_by 0)
_entropy_fact_equal("${_entropy_entry}" ON adl_only)
_entropy_fact_equal("${_entropy_entry}" OFF dependent)
_entropy_fact_equal("${_entropy_entry}" "record:facts::ConstructorDerived" friend_owner)
_entropy_fact_equal("${_entropy_entry}" ON params 0 adl_friend_owner)
_entropy_fact_equal("${_entropy_entry}" 1 adl_calls 0 arity)
_entropy_fact_equal("${_entropy_entry}" resolved adl_calls 0 state)
_entropy_fact_entry(_entropy_entry "facts::inspectAmbiguous" function)
_entropy_fact_equal("${_entropy_entry}" 1 adl_calls 0 arity)
_entropy_fact_equal("${_entropy_entry}" ambiguous adl_calls 0 state)
_entropy_fact_entry(_entropy_entry "facts::inspectDefault" function)
_entropy_fact_equal("${_entropy_entry}" 1 adl_calls 0 arity)
_entropy_fact_equal("${_entropy_entry}" ambiguous adl_calls 0 state)
_entropy_fact_equal("${_entropy_entry}" 2 adl_calls 1 arity)
_entropy_fact_equal("${_entropy_entry}" resolved adl_calls 1 state)
_entropy_fact_entry(_entropy_entry "facts::ConstructorDerived" record)
string(JSON _entropy_constructors LENGTH "${_entropy_entry}" constructors)
math(EXPR _entropy_constructor_last "${_entropy_constructors} - 1")
set(_entropy_inherited_found FALSE)
foreach(_entropy_constructor RANGE ${_entropy_constructor_last})
    string(JSON _entropy_base GET "${_entropy_entry}" constructors ${_entropy_constructor} inherited_from)
    if(_entropy_base MATCHES "ConstructorBase\\((const )?ConstructorBase")
        message(FATAL_ERROR "Derived record incorrectly inherited its base's copy or move constructor")
    endif()
    if(_entropy_base STREQUAL "constructor:facts::ConstructorBase::ConstructorBase(int)")
        _entropy_fact_equal("${_entropy_entry}" int constructors ${_entropy_constructor} params 0 type name)
        set(_entropy_inherited_found TRUE)
    endif()
endforeach()
if(NOT _entropy_inherited_found)
    message(FATAL_ERROR "Derived record lost its inherited int constructor")
endif()

_entropy_fact_entry(_entropy_entry "facts::TemplateConstructorDerived" record)
string(JSON _entropy_constructors LENGTH "${_entropy_entry}" constructors)
math(EXPR _entropy_constructor_last "${_entropy_constructors} - 1")
set(_entropy_template_ids)
foreach(_entropy_constructor RANGE ${_entropy_constructor_last})
    string(JSON _entropy_candidate GET "${_entropy_entry}" constructors ${_entropy_constructor})
    string(JSON _entropy_base GET "${_entropy_candidate}" inherited_from)
    if(_entropy_base MATCHES "TemplateConstructorBase::TemplateConstructorBase<")
        _entropy_fact_equal("${_entropy_candidate}" ON dependent)
        _entropy_fact_equal("${_entropy_candidate}" type template params 0 kind)
        _entropy_fact_equal("${_entropy_candidate}" T template params 0 name)
        _entropy_fact_equal("${_entropy_candidate}" dependent constraints)
        string(JSON _entropy_constraints LENGTH "${_entropy_candidate}" constraint_expressions)
        string(JSON _entropy_specializations LENGTH "${_entropy_candidate}" template specializations)
        string(JSON _entropy_noexcept_type TYPE "${_entropy_candidate}" noexcept nothrow)
        string(JSON _entropy_id GET "${_entropy_candidate}" id)
        if(NOT _entropy_constraints EQUAL 1 OR NOT _entropy_specializations EQUAL 0 OR
            NOT _entropy_noexcept_type STREQUAL "NULL" OR NOT _entropy_id MATCHES "<type>.* requires ")
            message(FATAL_ERROR "Inherited constructor template lost its template, constraint or lazy exception facts")
        endif()
        string(SHA256 _entropy_identity_hash "${_entropy_id}")
        list(APPEND _entropy_template_ids "${_entropy_identity_hash}")
    endif()
endforeach()
list(REMOVE_DUPLICATES _entropy_template_ids)
list(LENGTH _entropy_template_ids _entropy_template_count)
if(NOT _entropy_template_count EQUAL 2)
    message(FATAL_ERROR "Inherited constrained constructor templates collapsed or became concrete constructors")
endif()

set(_entropy_dependent_friend 0)
set(_entropy_concrete_friend 0)
foreach(_entropy_index RANGE ${_entropy_fact_last})
    string(JSON _entropy_entry GET "${_entropy_facts}" declarations ${_entropy_index})
    string(JSON _entropy_name GET "${_entropy_entry}" qualified)
    if(NOT _entropy_name STREQUAL "facts::inspectValue")
        continue()
    endif()
    _entropy_fact_equal("${_entropy_entry}" ON adl_only)
    _entropy_fact_equal("${_entropy_entry}" "sample::api" selected_by 0)
    string(JSON _entropy_dependent GET "${_entropy_entry}" dependent)
    if(_entropy_dependent)
        math(EXPR _entropy_dependent_friend "${_entropy_dependent_friend} + 1")
        _entropy_fact_equal("${_entropy_entry}" "class_template:facts::FriendValue" friend_owner)
        string(JSON _entropy_adl_type TYPE "${_entropy_entry}" params 0 adl_friend_owner)
        string(JSON _entropy_call_type TYPE "${_entropy_entry}" adl_calls)
        if(NOT _entropy_adl_type STREQUAL "NULL" OR NOT _entropy_call_type STREQUAL "NULL")
            message(FATAL_ERROR "Dependent hidden friend invented concrete ADL associations")
        endif()
    else()
        math(EXPR _entropy_concrete_friend "${_entropy_concrete_friend} + 1")
        _entropy_fact_equal("${_entropy_entry}" "record:facts::FriendValue<int>" friend_owner)
        _entropy_fact_equal("${_entropy_entry}" ON params 0 adl_friend_owner)
        _entropy_fact_equal("${_entropy_entry}" resolved adl_calls 0 state)
    endif()
endforeach()
if(NOT _entropy_dependent_friend EQUAL 1 OR NOT _entropy_concrete_friend EQUAL 1)
    message(FATAL_ERROR "Hidden-friend pattern or lazily instantiated concrete friend was lost")
endif()

_entropy_fact_entry(_entropy_entry "facts::OffsetPosition" alias)
_entropy_fact_equal("${_entropy_entry}" unavailable target args 0 value_state)
string(JSON _entropy_argument_value_type TYPE "${_entropy_entry}" target args 0 value value)
if(NOT _entropy_argument_value_type STREQUAL "NULL")
    message(FATAL_ERROR "Unsupported pointer subobject argument was assigned a fictitious value")
endif()

# Constraints identify overloads independently of discovery order and unrelated declarations.
set(_entropy_first "template<class T> API void choose(T) requires(sizeof(T) == 4);\ntemplate<class T> API auto convert(T) -> typename T::First;\n")
set(_entropy_second "template<class T> API void choose(T) requires(sizeof(T) == 8);\ntemplate<class T> API auto convert(T) -> typename T::Second;\n")
string(APPEND _entropy_first "template<int Value> API void key();\ntemplate<template<class> class Type> API void nested();\ntemplate<class Type> API void packed();\n")
string(APPEND _entropy_second "template<unsigned Value> API void key();\ntemplate<template<int> class Type> API void nested();\ntemplate<class... Types> API void packed();\n")
string(APPEND _entropy_first "template<template<class... Types> class Type> API void nestedPack();\ntemplate<template<template<int> class... Types> class Type> API void nestedDeep();\ntemplate<template<class T> requires(sizeof(T) == 4) class Type> API void nestedRequires();\n")
string(APPEND _entropy_second "template<template<class Type> class Type> API void nestedPack();\ntemplate<template<template<unsigned> class... Types> class Type> API void nestedDeep();\ntemplate<template<class T> requires(sizeof(T) == 8) class Type> API void nestedRequires();\n")
set(_entropy_prelude "#define API [[clang::annotate(\"sample::api\")]]\nnamespace ordered {\n")
file(WRITE "${WORK_DIR}/constraint-first.h" "${_entropy_prelude}${_entropy_first}${_entropy_second}}\n")
file(WRITE "${WORK_DIR}/constraint-second.h"
    "${_entropy_prelude}struct Unrelated {};\n${_entropy_second}${_entropy_first}}\n")
foreach(_entropy_order IN ITEMS first second)
    file(WRITE "${WORK_DIR}/constraint-${_entropy_order}.txt" "${WORK_DIR}/constraint-${_entropy_order}.h\n")
    execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
        --header-list "${WORK_DIR}/constraint-${_entropy_order}.txt" --source-root "${WORK_DIR}"
        --output-dir "${WORK_DIR}/constraint-${_entropy_order}" --name ordered --select sample::api
        TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Constrained-overload generation failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()
    file(READ "${WORK_DIR}/constraint-${_entropy_order}/ordered.description.json" _entropy_ordered)
    string(JSON _entropy_count LENGTH "${_entropy_ordered}" declarations)
    if(NOT _entropy_count EQUAL 16)
        message(FATAL_ERROR "Expected all selected constraint, return-type and parameter-kind overloads")
    endif()
    set(_entropy_ids)
    foreach(_entropy_index RANGE 0 15)
        string(JSON _entropy_function GET "${_entropy_ordered}" declarations ${_entropy_index})
        string(JSON _entropy_id GET "${_entropy_function}" id)
        string(JSON _entropy_name GET "${_entropy_function}" name)
        if(_entropy_name STREQUAL "choose")
            string(JSON _entropy_expression GET "${_entropy_function}" constraint_expressions 0)
            string(JSON _entropy_source_signature GET "${_entropy_function}" signature_key)
            if(NOT _entropy_id MATCHES " requires ")
                message(FATAL_ERROR "Constraint is absent from normalized identity: ${_entropy_id}")
            endif()
        else()
            string(JSON _entropy_expression GET "${_entropy_function}" return spelling)
            string(JSON _entropy_source_signature GET "${_entropy_function}" signature_key)
        endif()
        string(FIND "${_entropy_source_signature}" "${_entropy_expression}" _entropy_constraint_position)
        if(_entropy_constraint_position LESS 0 OR _entropy_id MATCHES " #[0-9]+$")
            message(FATAL_ERROR "Constraint or template return type is absent from its signature: ${_entropy_id}")
        endif()
        list(APPEND _entropy_ids "${_entropy_id}")
    endforeach()
    foreach(_entropy_required IN ITEMS
        "function:ordered::key<value:int>() -> void"
        "function:ordered::key<value:unsigned int>() -> void"
        "function:ordered::nested<template<type>>() -> void"
        "function:ordered::nested<template<value:int>>() -> void"
        "function:ordered::packed<type>() -> void"
        "function:ordered::packed<type...>() -> void"
        "function:ordered::nestedPack<template<type>>() -> void"
        "function:ordered::nestedPack<template<type...>>() -> void"
        "function:ordered::nestedDeep<template<template<value:int>...>>() -> void"
        "function:ordered::nestedDeep<template<template<value:unsigned int>...>>() -> void")
        list(FIND _entropy_ids "${_entropy_required}" _entropy_found)
        if(_entropy_found LESS 0)
            message(FATAL_ERROR "Template parameter kind or pack was lost from identity: ${_entropy_required}")
        endif()
    endforeach()
    list(SORT _entropy_ids)
    set(_entropy_${_entropy_order}_ids "${_entropy_ids}")
endforeach()
if(NOT _entropy_first_ids STREQUAL _entropy_second_ids)
    message(FATAL_ERROR "Constrained-overload identities changed after declaration reordering")
endif()

_entropy_fact_entry(_entropy_entry "facts::Child" class_template)
string(JSON _entropy_specializations GET "${_entropy_entry}" specializations)
if(NOT _entropy_specializations MATCHES "facts::Child<int>")
    message(FATAL_ERROR "Late Child<int> specialization is absent from its primary")
endif()
_entropy_fact_entry(_entropy_entry "facts::Child" record)
_entropy_fact_equal("${_entropy_entry}" "{}" fields 0 default text)
# Safe exception completion of the implicit default constructor completes this initializer.
_entropy_fact_equal("${_entropy_entry}" 0 fields 0 default value value)

foreach(_entropy_alias IN ITEMS PointerRoot AliasPointerRoot)
    _entropy_fact_entry(_entropy_entry "facts::${_entropy_alias}" alias)
    string(JSON _entropy_type GET "${_entropy_entry}" target args 0 type)
    _entropy_fact_core(_entropy_type "${_entropy_type}")
    _entropy_fact_equal("${_entropy_type}" pointer kind)
    _entropy_fact_equal("${_entropy_type}" ON pointee effective_const)
    _entropy_fact_equal("${_entropy_entry}" ON target args 0 cast)
endforeach()
_entropy_fact_entry(_entropy_entry "facts::ReferenceRoot" alias)
_entropy_fact_equal("${_entropy_entry}" lvalue_reference target args 0 type kind)
_entropy_fact_equal("${_entropy_entry}" ON target args 0 type referee effective_const)
_entropy_fact_equal("${_entropy_entry}" ON target args 0 cast)

_entropy_fact_entry(_entropy_entry "facts::ReorderedRoot" alias)
_entropy_fact_equal("${_entropy_entry}" int target args 0 type name)
string(JSON _entropy_type GET "${_entropy_entry}" target args 1 type)
_entropy_fact_core(_entropy_type "${_entropy_type}")
_entropy_fact_equal("${_entropy_type}" pointer kind)
string(JSON _entropy_type GET "${_entropy_entry}" target target args 0 type)
_entropy_fact_core(_entropy_type "${_entropy_type}")
_entropy_fact_equal("${_entropy_type}" pointer kind)
_entropy_fact_equal("${_entropy_entry}" int target target args 1 type name)
_entropy_fact_equal("${_entropy_entry}" null target target args 2 value value kind)
_entropy_fact_entry(_entropy_entry "facts::PartialRoot" alias)
_entropy_fact_equal("${_entropy_entry}" pointer target args 0 type kind)
_entropy_fact_equal("${_entropy_entry}" ON target args 0 type pointee effective_const)
_entropy_fact_equal("${_entropy_entry}" null target args 1 value value kind)
_entropy_fact_entry(_entropy_entry "facts::AllDefaults" alias)
_entropy_fact_equal("${_entropy_entry}" int target args 0 type name)
_entropy_fact_equal("${_entropy_entry}" ON target args 0 defaulted)
_entropy_fact_equal("${_entropy_entry}" 7 target args 1 value value value)
_entropy_fact_equal("${_entropy_entry}" ON target args 1 defaulted)
_entropy_fact_entry(_entropy_entry "facts::SomeDefaults" alias)
_entropy_fact_equal("${_entropy_entry}" long target args 0 type name)
_entropy_fact_equal("${_entropy_entry}" 7 target args 1 value value value)
_entropy_fact_equal("${_entropy_entry}" ON target args 1 defaulted)
_entropy_fact_entry(_entropy_entry "facts::CastConstant" alias)
_entropy_fact_equal("${_entropy_entry}" ON target args 0 args 0 cast)
_entropy_fact_equal("${_entropy_entry}" ON target args 0 args 1 cast)

set(_entropy_null_owner FALSE)
foreach(_entropy_index RANGE ${_entropy_fact_last})
    string(JSON _entropy_entry GET "${_entropy_facts}" declarations ${_entropy_index})
    string(JSON _entropy_name GET "${_entropy_entry}" qualified)
    string(JSON _entropy_kind GET "${_entropy_entry}" kind)
    if(_entropy_name STREQUAL "facts::ValueHolder" AND _entropy_kind STREQUAL "record")
        string(JSON _entropy_value_kind ERROR_VARIABLE _entropy_missing GET "${_entropy_entry}" args 0 value value kind)
        if(NOT _entropy_missing AND _entropy_value_kind STREQUAL "null")
            string(JSON _entropy_type GET "${_entropy_entry}" args 0 type)
            _entropy_fact_core(_entropy_type "${_entropy_type}")
            _entropy_fact_equal("${_entropy_type}" pointer kind)
            set(_entropy_null_owner TRUE)
        endif()
    endif()
endforeach()
if(NOT _entropy_null_owner)
    message(FATAL_ERROR "Nested-only owner lost its typed null argument")
endif()

_entropy_fact_entry(_entropy_entry "facts::PackRoot" alias)
_entropy_fact_equal("${_entropy_entry}" alias target args 0 args 0 type kind)
_entropy_fact_entry(_entropy_entry "facts::Types" record)
_entropy_fact_equal("${_entropy_entry}" ON fields 0 type effective_const)
_entropy_fact_equal("${_entropy_entry}" ON fields 1 type effective_volatile)
string(JSON _entropy_methods LENGTH "${_entropy_entry}" methods)
math(EXPR _entropy_method_last "${_entropy_methods} - 1")
foreach(_entropy_method RANGE ${_entropy_method_last})
    string(JSON _entropy_name GET "${_entropy_entry}" methods ${_entropy_method} name)
    if(_entropy_name STREQUAL "parameters")
        _entropy_fact_equal("${_entropy_entry}" array methods ${_entropy_method} params 0 original_type kind)
        _entropy_fact_equal("${_entropy_entry}" pointer methods ${_entropy_method} params 0 signature_type kind)
        _entropy_fact_equal("${_entropy_entry}" OFF methods ${_entropy_method} params 1 signature_type effective_const)
    endif()
endforeach()

_entropy_fact_entry(_entropy_entry "facts::Conditional" record)
_entropy_fact_equal("${_entropy_entry}" success facts special_members copy_constructor resolution)
_entropy_fact_equal("${_entropy_entry}" OFF facts special_members copy_constructor deleted)
string(JSON _entropy_methods LENGTH "${_entropy_entry}" methods)
math(EXPR _entropy_method_last "${_entropy_methods} - 1")
set(_entropy_satisfied 0)
set(_entropy_unsatisfied 0)
foreach(_entropy_method RANGE ${_entropy_method_last})
    string(JSON _entropy_name GET "${_entropy_entry}" methods ${_entropy_method} name)
    if(_entropy_name STREQUAL "category")
        string(JSON _entropy_state GET "${_entropy_entry}" methods ${_entropy_method} constraints)
        if(_entropy_state STREQUAL "satisfied")
            math(EXPR _entropy_satisfied "${_entropy_satisfied} + 1")
        elseif(_entropy_state STREQUAL "unsatisfied")
            math(EXPR _entropy_unsatisfied "${_entropy_unsatisfied} + 1")
        endif()
    elseif(_entropy_name STREQUAL "unavailable" OR _entropy_name STREQUAL "privateUnavailable")
        _entropy_fact_equal("${_entropy_entry}" unsatisfied methods ${_entropy_method} constraints)
    endif()
endforeach()
if(NOT _entropy_satisfied EQUAL 1 OR NOT _entropy_unsatisfied EQUAL 1)
    message(FATAL_ERROR "Complementary constrained overloads lost their compiler satisfaction states")
endif()
_entropy_fact_entry(_entropy_entry "facts::AmbiguousDefault" record)
_entropy_fact_equal("${_entropy_entry}" ambiguous facts special_members default_constructor resolution)
_entropy_fact_entry(_entropy_entry "facts::MutableCopy" record)
_entropy_fact_equal("${_entropy_entry}" missing_or_deleted facts special_members copy_constructor resolution)

# Prospective declarations remain distinct even though only one destructor is selected after instantiation.
foreach(_entropy_record IN ITEMS DestructorFirst DestructorLast DestructorPrivate DestructorDeleted DestructorUnconstrained)
    if(_entropy_record STREQUAL "DestructorUnconstrained")
        set(_entropy_destructor_count 1)
    else()
        set(_entropy_destructor_count 2)
    endif()
    math(EXPR _entropy_destructor_last "${_entropy_destructor_count} - 1")
    _entropy_fact_entry(_entropy_entry "facts::${_entropy_record}" class_template)
    string(JSON _entropy_count LENGTH "${_entropy_entry}" destructors)
    if(NOT _entropy_count EQUAL _entropy_destructor_count)
        message(FATAL_ERROR "${_entropy_record}: dependent destructor candidates were lost")
    endif()
    string(JSON _entropy_selected_type TYPE "${_entropy_entry}" destructor)
    if(NOT _entropy_selected_type STREQUAL "NULL")
        message(FATAL_ERROR "${_entropy_record}: dependent pattern has a selected destructor")
    endif()
    set(_entropy_ids)
    foreach(_entropy_candidate RANGE ${_entropy_destructor_last})
        string(JSON _entropy_id GET "${_entropy_entry}" destructors ${_entropy_candidate} id)
        string(SHA256 _entropy_identity_hash "${_entropy_id}")
        list(APPEND _entropy_ids "${_entropy_identity_hash}")
        if(_entropy_destructor_count EQUAL 2)
            _entropy_fact_equal("${_entropy_entry}" dependent destructors ${_entropy_candidate} constraints)
            if(NOT _entropy_id MATCHES " requires " OR _entropy_id MATCHES " #[0-9]+$")
                message(FATAL_ERROR "${_entropy_record}: destructor identity lost its requires clause: ${_entropy_id}")
            endif()
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _entropy_ids)
    list(LENGTH _entropy_ids _entropy_unique_count)
    if(NOT _entropy_unique_count EQUAL _entropy_destructor_count)
        message(FATAL_ERROR "${_entropy_record}: dependent destructor identities collide")
    endif()

    _entropy_fact_entry(_entropy_entry "facts::${_entropy_record}" record)
    string(JSON _entropy_count LENGTH "${_entropy_entry}" destructors)
    if(NOT _entropy_count EQUAL _entropy_destructor_count)
        message(FATAL_ERROR "${_entropy_record}: concrete destructor candidates were lost")
    endif()
    string(JSON _entropy_selected GET "${_entropy_entry}" destructor)
    string(JSON _entropy_selected_id GET "${_entropy_selected}" id)
    set(_entropy_selected_found FALSE)
    set(_entropy_unsatisfied 0)
    set(_entropy_ids)
    foreach(_entropy_candidate RANGE ${_entropy_destructor_last})
        string(JSON _entropy_destructor GET "${_entropy_entry}" destructors ${_entropy_candidate})
        string(JSON _entropy_id GET "${_entropy_destructor}" id)
        string(SHA256 _entropy_identity_hash "${_entropy_id}")
        list(APPEND _entropy_ids "${_entropy_identity_hash}")
        if(_entropy_id STREQUAL _entropy_selected_id)
            set(_entropy_selected_found TRUE)
            if(NOT _entropy_selected STREQUAL _entropy_destructor)
                message(FATAL_ERROR "${_entropy_record}: selected destructor differs from its candidate")
            endif()
        else()
            _entropy_fact_equal("${_entropy_destructor}" unsatisfied constraints)
            math(EXPR _entropy_unsatisfied "${_entropy_unsatisfied} + 1")
        endif()
        if(_entropy_record STREQUAL "DestructorFirst" OR _entropy_record STREQUAL "DestructorLast")
            if(_entropy_id STREQUAL _entropy_selected_id)
                _entropy_fact_equal("${_entropy_destructor}" "facts::chosen" annotations 0 name)
            else()
                _entropy_fact_equal("${_entropy_destructor}" "facts::alternative" annotations 0 name)
                _entropy_fact_equal("${_entropy_destructor}" private access)
                _entropy_fact_equal("${_entropy_destructor}" ON deleted)
            endif()
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _entropy_ids)
    list(LENGTH _entropy_ids _entropy_unique_count)
    if(NOT _entropy_selected_found OR NOT _entropy_unique_count EQUAL _entropy_destructor_count
        OR NOT _entropy_unsatisfied EQUAL _entropy_destructor_last)
        message(FATAL_ERROR "${_entropy_record}: concrete destructor selection or identities are inconsistent")
    endif()
    if(_entropy_destructor_count EQUAL 2)
        _entropy_fact_equal("${_entropy_selected}" satisfied constraints)
    else()
        _entropy_fact_equal("${_entropy_selected}" none constraints)
    endif()
    if(_entropy_record STREQUAL "DestructorPrivate")
        set(_entropy_access private)
    else()
        set(_entropy_access public)
    endif()
    if(_entropy_record STREQUAL "DestructorDeleted")
        set(_entropy_deleted ON)
    else()
        set(_entropy_deleted OFF)
    endif()
    _entropy_fact_equal("${_entropy_selected}" "${_entropy_access}" access)
    _entropy_fact_equal("${_entropy_entry}" "${_entropy_access}" facts special_members destructor access)
    _entropy_fact_equal("${_entropy_selected}" "${_entropy_deleted}" deleted)
    _entropy_fact_equal("${_entropy_entry}" "${_entropy_deleted}" facts special_members destructor deleted)
endforeach()

foreach(_entropy_record IN ITEMS DestructorAmbiguous DestructorUnavailable)
    _entropy_fact_entry(_entropy_entry "facts::${_entropy_record}" class_template)
    string(JSON _entropy_selected_type TYPE "${_entropy_entry}" destructor)
    if(NOT _entropy_selected_type STREQUAL "NULL")
        message(FATAL_ERROR "${_entropy_record}: dependent pattern selected a destructor prematurely")
    endif()
    if(_entropy_record STREQUAL "DestructorAmbiguous")
        set(_entropy_expected_count 2)
    else()
        set(_entropy_expected_count 1)
    endif()
    string(JSON _entropy_count LENGTH "${_entropy_entry}" destructors)
    if(NOT _entropy_count EQUAL _entropy_expected_count)
        message(FATAL_ERROR "${_entropy_record}: unresolved destructor candidates were lost")
    endif()
    math(EXPR _entropy_last "${_entropy_count} - 1")
    foreach(_entropy_candidate RANGE ${_entropy_last})
        _entropy_fact_equal("${_entropy_entry}" dependent destructors ${_entropy_candidate} constraints)
    endforeach()
endforeach()

_entropy_fact_entry(_entropy_entry "facts::DestructorImplicit" record)
string(JSON _entropy_count LENGTH "${_entropy_entry}" destructors)
if(NOT _entropy_count EQUAL 1)
    message(FATAL_ERROR "Implicit destructor was lost")
endif()
_entropy_fact_equal("${_entropy_entry}" ON destructor implicit)
_entropy_fact_equal("${_entropy_entry}" ON destructors 0 implicit)
string(JSON _entropy_selected_id GET "${_entropy_entry}" destructor id)
_entropy_fact_equal("${_entropy_entry}" "${_entropy_selected_id}" destructors 0 id)

# Satisfaction alone does not identify the selected destructor: the shared concept makes one subsume the other.
foreach(_entropy_record IN ITEMS DestructorMoreFirst DestructorMoreLast)
    _entropy_fact_entry(_entropy_entry "facts::${_entropy_record}" record)
    string(JSON _entropy_count LENGTH "${_entropy_entry}" destructors)
    if(NOT _entropy_count EQUAL 2)
        message(FATAL_ERROR "${_entropy_record}: overlapping destructor candidates were lost")
    endif()
    _entropy_fact_equal("${_entropy_entry}" "facts::chosen" destructor annotations 0 name)
    string(JSON _entropy_selected GET "${_entropy_entry}" destructor)
    string(JSON _entropy_selected_id GET "${_entropy_selected}" id)
    set(_entropy_selected_found FALSE)
    foreach(_entropy_candidate RANGE 1)
        string(JSON _entropy_destructor GET "${_entropy_entry}" destructors ${_entropy_candidate})
        _entropy_fact_equal("${_entropy_destructor}" satisfied constraints)
        string(JSON _entropy_id GET "${_entropy_destructor}" id)
        if(_entropy_id STREQUAL _entropy_selected_id)
            set(_entropy_selected_found TRUE)
            if(NOT _entropy_selected STREQUAL _entropy_destructor)
                message(FATAL_ERROR "${_entropy_record}: selected destructor differs from its candidate")
            endif()
        else()
            _entropy_fact_equal("${_entropy_destructor}" uninstantiated noexcept kind)
        endif()
    endforeach()
    if(NOT _entropy_selected_found)
        message(FATAL_ERROR "${_entropy_record}: selected destructor is absent from candidates")
    endif()
endforeach()

_entropy_fact_entry(_entropy_entry "facts::DestructorOutOfLine" record)
string(JSON _entropy_count LENGTH "${_entropy_entry}" destructors)
if(NOT _entropy_count EQUAL 1)
    message(FATAL_ERROR "Out-of-line destructor redeclarations produced duplicate candidates")
endif()
string(JSON _entropy_selected_id GET "${_entropy_entry}" destructor id)
_entropy_fact_equal("${_entropy_entry}" "${_entropy_selected_id}" destructors 0 id)
_entropy_fact_equal("${_entropy_entry}" ON destructor inline)
string(JSON _entropy_count LENGTH "${_entropy_entry}" destructor annotations)
if(NOT _entropy_count EQUAL 2)
    message(FATAL_ERROR "Out-of-line destructor lost its redeclaration annotations")
endif()
set(_entropy_annotation_names)
foreach(_entropy_annotation RANGE 1)
    string(JSON _entropy_name GET "${_entropy_entry}" destructor annotations ${_entropy_annotation} name)
    list(APPEND _entropy_annotation_names "${_entropy_name}")
endforeach()
list(SORT _entropy_annotation_names)
if(NOT _entropy_annotation_names STREQUAL "facts::declaration;facts::definition")
    message(FATAL_ERROR "Out-of-line destructor has incorrect redeclaration annotations")
endif()

foreach(_entropy_derived IN ITEMS Diamond VirtualDiamond PrivateBase)
    _entropy_fact_entry(_entropy_entry "facts::${_entropy_derived}" record)
    string(JSON _entropy_bases LENGTH "${_entropy_entry}" base_conversions)
    math(EXPR _entropy_base_last "${_entropy_bases} - 1")
    set(_entropy_found_base FALSE)
    foreach(_entropy_base RANGE ${_entropy_base_last})
        string(JSON _entropy_id GET "${_entropy_entry}" base_conversions ${_entropy_base} id)
        if(_entropy_id STREQUAL "record:facts::Base")
            set(_entropy_found_base TRUE)
            if(_entropy_derived STREQUAL "Diamond")
                _entropy_fact_equal("${_entropy_entry}" ON base_conversions ${_entropy_base} ambiguous)
            else()
                _entropy_fact_equal("${_entropy_entry}" OFF base_conversions ${_entropy_base} ambiguous)
            endif()
            if(_entropy_derived STREQUAL "PrivateBase")
                _entropy_fact_equal("${_entropy_entry}" OFF base_conversions ${_entropy_base} accessible)
            else()
                _entropy_fact_equal("${_entropy_entry}" ON base_conversions ${_entropy_base} accessible)
            endif()
        endif()
    endforeach()
    if(NOT _entropy_found_base)
        message(FATAL_ERROR "Missing transitive Base conversion for ${_entropy_derived}")
    endif()
endforeach()

# Each closure case owns its header and output directory. An exposed use must discover its unmarked
# specialization alias without an unrelated selected declaration making that alias available first.
function(_entropy_closure_case case body expected_records)
    set(_entropy_case "${WORK_DIR}/closure-${case}")
    file(MAKE_DIRECTORY "${_entropy_case}")
    file(WRITE "${_entropy_case}/Input.h" "/** @file Input.h\n * @brief Isolated ${case} specialization dependency fixture.\n */\n#pragma once\n#include <optional>\n#include <vector>\n#if defined(__clang__)\n#define API() [[clang::annotate(\"closure::api\")]]\n#else\n#define API()\n#endif\nnamespace closure\n{\ntemplate<class T> struct API() Box\n{\n    API() T value;\n};\nusing IntBox = Box<int>;\n${body}\n}\n")
    file(WRITE "${_entropy_case}/headers.txt" "${_entropy_case}/Input.h\n")
    entropy_reflect_check_build(closure-${case}-input OBJECT SOURCES "${_entropy_case}/Input.h"
        RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Closure ${case} is not valid C++ (${_entropy_result})\n${_entropy_output}")
    endif()
    execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
        --header-list "${_entropy_case}/headers.txt" --source-root "${_entropy_case}"
        --output-dir "${_entropy_case}/generated" --name fixture --prefix Fx --select closure::api --generate Reflect
        TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Closure ${case} generation failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()

    file(READ "${_entropy_case}/generated/fixture.exports.json" _entropy_exports)
    file(READ "${_entropy_case}/generated/fixture.bound.json" _entropy_bound)
    string(JSON _entropy_reflected GET "${_entropy_bound}" views Reflect)
    list(SORT expected_records)

    # Reflection exports source identities. Table symbols are checked independently below.
    string(JSON _entropy_count LENGTH "${_entropy_exports}" types)
    list(LENGTH expected_records _entropy_expected_count)
    if(_entropy_count LESS _entropy_expected_count)
        message(FATAL_ERROR "Closure ${case}: reflection exports lost source records")
    endif()
    file(READ "${_entropy_case}/generated/fixture.description.json" _entropy_source_description)
    string(JSON _entropy_source_count LENGTH "${_entropy_source_description}" declarations)
    math(EXPR _entropy_source_last "${_entropy_source_count} - 1")
    set(_entropy_source_record_ids)
    foreach(_entropy_source_index RANGE ${_entropy_source_last})
        string(JSON _entropy_source_kind GET "${_entropy_source_description}" declarations ${_entropy_source_index} kind)
        if(_entropy_source_kind STREQUAL record)
            string(JSON _entropy_source_id GET "${_entropy_source_description}" declarations ${_entropy_source_index} id)
            list(APPEND _entropy_source_record_ids "${_entropy_source_id}")
        endif()
    endforeach()
    math(EXPR _entropy_last "${_entropy_count} - 1")
    foreach(_entropy_index RANGE ${_entropy_last})
        string(JSON _entropy_source_id GET "${_entropy_exports}" types ${_entropy_index} id)
        if(NOT _entropy_source_id IN_LIST _entropy_source_record_ids)
            message(FATAL_ERROR "Closure ${case}: reflection export lost its source association")
        endif()
    endforeach()

    string(JSON _entropy_count LENGTH "${_entropy_reflected}" types)
    set(_entropy_records "")
    if(_entropy_count GREATER 0)
        math(EXPR _entropy_last "${_entropy_count} - 1")
        foreach(_entropy_index RANGE ${_entropy_last})
            string(JSON _entropy_name GET "${_entropy_reflected}" types ${_entropy_index} symbol)
            list(APPEND _entropy_records "${_entropy_name}")
        endforeach()
    endif()
    list(SORT _entropy_records)
    if(NOT _entropy_records STREQUAL expected_records)
        message(FATAL_ERROR "Closure ${case}: expected records '${expected_records}', got '${_entropy_records}'")
    endif()
    entropy_reflect_check_build(closure-${case}-reflect OBJECT SOURCES "${_entropy_case}/generated/fixture.reflect.cpp"
        INCLUDES "${_entropy_case}" "${_entropy_case}/generated"
        RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Closure ${case} generated C++ does not compile (${_entropy_result})\n${_entropy_output}")
    endif()
endfunction()

_entropy_closure_case(field [=[
template<class T> struct API() Outer
{
    API() T value;
};
using Public API() = Outer<IntBox>;
]=] "FxIntBox;FxPublic")
_entropy_closure_case(method [=[
template<class T> struct API() Outer
{
    API() T result();
};
using Public API() = Outer<IntBox>;
]=] "FxIntBox;FxPublic")
_entropy_closure_case(pointer [=[
template<class T> struct API() Outer
{
    API() T* result();
};
using Public API() = Outer<IntBox>;
]=] "FxIntBox;FxPublic")
# Container cases exercise semantic closure of the owned element.
_entropy_closure_case(vector [=[
template<class T> struct API() Outer
{
    API() std::vector<T> result();
};
using Public API() = Outer<IntBox>;
]=] "FxIntBox;FxPublic")
_entropy_closure_case(optional [=[
template<class T> struct API() Outer
{
    API() std::optional<T> result();
};
using Public API() = Outer<IntBox>;
]=] "FxIntBox;FxPublic")
_entropy_closure_case(inherited [=[
template<class T> struct Base
{
    API() T result();
};
using HiddenBase = Base<IntBox>;
struct API() Derived : HiddenBase
{
};
]=] "FxDerived;FxIntBox")
_entropy_closure_case(transitive_inherited [=[
template<class T> struct Base
{
    API() T result();
};
template<class T> struct Middle : Base<T>
{
};
using HiddenBase = Middle<IntBox>;
struct API() Derived : HiddenBase
{
};
]=] "FxDerived;FxIntBox")
_entropy_closure_case(marked_base [=[
template<class T> struct API() Base
{
    API() T value();
};
using IntBase = Base<int>;
struct API() Derived : IntBase
{
};
]=] "FxDerived;FxIntBase")
_entropy_closure_case(dependent_base [=[
template<class T> struct API() Derived : T
{
};
using Public API() = Derived<IntBox>;
]=] "FxIntBox;FxPublic")
_entropy_closure_case(dependent_base_alias [=[
template<class T> struct API() Base
{
    API() T value();
};
using IntBase = Base<int>;
template<class T> struct API() Derived : T
{
};
using Public API() = Derived<IntBase>;
]=] "FxIntBase;FxPublic")
_entropy_closure_case(opaque_aliases [=[
template<class T, int N> struct API() Outer
{
};
using A = Box<int>;
using B = Box<int>;
using First API() = Outer<A, 1>;
using Second API() = Outer<B, 2>;
]=] "FxFirst;FxSecond")

# These nested definitions come from explicit reflection demand, without incidental source layout uses.
entropy_reflect_check_build(demand OBJECT SOURCES "${_entropy_fixture}/DemandFacts.h"
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Demand facts source is not valid C++ (${_entropy_result})\n${_entropy_output}")
endif()
file(WRITE "${WORK_DIR}/demand-headers.txt" "${_entropy_fixture}/DemandFacts.h\n")
foreach(_entropy_identity IN ITEMS reached named surface_roots)
    set(_entropy_describe)
    if(_entropy_identity STREQUAL named)
        list(APPEND _entropy_describe --describe demand::Same)
    elseif(_entropy_identity STREQUAL surface_roots)
        list(APPEND _entropy_describe --describe demand::MarkedSurfaceAlias
            --describe demand::MarkedFloatSurfaceAlias --describe demand::RecursiveSurfaceAlias)
    endif()
    execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
        --header-list "${WORK_DIR}/demand-headers.txt" --source-root "${_entropy_fixture}"
        --output-dir "${WORK_DIR}/demand-${_entropy_identity}" --name demand --select sample::api
        ${_entropy_describe}
        TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Demand facts generation failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()
    file(READ "${WORK_DIR}/demand-${_entropy_identity}/demand.description.json" _entropy_facts)
    string(JSON _entropy_fact_count LENGTH "${_entropy_facts}" declarations)
    math(EXPR _entropy_fact_last "${_entropy_fact_count} - 1")
    _entropy_index_facts()
    _entropy_fact_equal("${_entropy_facts}" 6 format_version)
    _entropy_fact_entry(_entropy_entry "demand::Same" record)
    _entropy_fact_equal("${_entropy_entry}" "record:demand::Same" id)
    _entropy_fact_entry(_entropy_entry "demand::Same" alias)
    _entropy_fact_equal("${_entropy_entry}" "alias:demand::Same" id)
    _entropy_fact_equal("${_entropy_entry}" "record:demand::Same" target id)
    # Selected callable surfaces deliberately describe selected families; this is separate from
    # ordinary pointer fields and nested template arguments, which still request identity only.
    set(_entropy_indirect_checked 0)
    foreach(_entropy_fact_index RANGE ${_entropy_fact_last})
        string(JSON _entropy_indirect_entry GET "${_entropy_facts}" declarations ${_entropy_fact_index})
        string(JSON _entropy_indirect_id GET "${_entropy_indirect_entry}" id)
        if(_entropy_indirect_id MATCHES "^record:demand::MarkedSurface<(int|float)>$" OR
           _entropy_indirect_id STREQUAL "record:demand::RecursiveSurface<int>")
            _entropy_fact_equal("${_entropy_indirect_entry}" full described)
            _entropy_fact_equal("${_entropy_indirect_entry}" ON complete)
            math(EXPR _entropy_indirect_checked "${_entropy_indirect_checked} + 1")
        endif()
    endforeach()
    if(NOT _entropy_indirect_checked EQUAL 3)
        message(FATAL_ERROR "Missing pointer-only family specialization or explicit completion root")
    endif()
endforeach()

foreach(_entropy_family IN ITEMS MarkedSurface RecursiveSurface)
    _entropy_fact_entry(_entropy_family_entry "demand::${_entropy_family}" class_template)
    _entropy_fact_equal("${_entropy_family_entry}" full described)
endforeach()

foreach(_entropy_surface IN ITEMS SurfaceDirect SurfacePointer SurfaceReference SurfaceAliasTarget SurfaceCallback)
    _entropy_fact_entry(_entropy_surface_entry "demand::${_entropy_surface}" record)
    _entropy_fact_equal("${_entropy_surface_entry}" full described)
    string(JSON _entropy_surface_fields LENGTH "${_entropy_surface_entry}" fields)
    if(NOT _entropy_surface_fields EQUAL 1)
        message(FATAL_ERROR "Indirect signature lost the available surface of demand::${_entropy_surface}")
    endif()
endforeach()
set(_entropy_surface_checked 0)
foreach(_entropy_fact_index RANGE ${_entropy_fact_last})
    string(JSON _entropy_surface_entry GET "${_entropy_facts}" declarations ${_entropy_fact_index})
    string(JSON _entropy_surface_id GET "${_entropy_surface_entry}" id)
    if(_entropy_surface_id MATCHES "^record:demand::MarkedSurface<(int|float|char)>$" OR
       _entropy_surface_id STREQUAL "record:demand::RecursiveSurface<int>" OR
       _entropy_surface_id STREQUAL "record:demand::RecursiveSurface<pointer(int)>")
        _entropy_fact_equal("${_entropy_surface_entry}" full described)
        math(EXPR _entropy_surface_checked "${_entropy_surface_checked} + 1")
    elseif(_entropy_surface_id STREQUAL "record:demand::MarkedSurface<long>" OR
           _entropy_surface_id STREQUAL "record:demand::RecursiveSurface<pointer(pointer(int))>")
        _entropy_fact_equal("${_entropy_surface_entry}" name described)
        math(EXPR _entropy_surface_checked "${_entropy_surface_checked} + 1")
    endif()
endforeach()
if(NOT _entropy_surface_checked EQUAL 7)
    message(FATAL_ERROR "Indirect signature lost an expected marked or bounded specialization")
endif()

_entropy_fact_entry(_entropy_entry "demand::Outer<int>::Inner" record)
foreach(_entropy_receiver IN ITEMS LookupHidden LookupUsing LookupPrivate LookupAmbiguous LookupVirtual)
    _entropy_fact_entry(_entropy_receiver_entry "demand::${_entropy_receiver}" record)
    string(JSON _entropy_lookup_count LENGTH "${_entropy_receiver_entry}" member_lookup)
    math(EXPR _entropy_lookup_last "${_entropy_lookup_count} - 1")
    set(_entropy_value_lookup "")
    foreach(_entropy_lookup_index RANGE ${_entropy_lookup_last})
        string(JSON _entropy_lookup_name GET "${_entropy_receiver_entry}" member_lookup ${_entropy_lookup_index} name)
        if(_entropy_lookup_name STREQUAL "value")
            string(JSON _entropy_value_lookup GET "${_entropy_receiver_entry}" member_lookup ${_entropy_lookup_index})
        endif()
    endforeach()
    if(_entropy_value_lookup STREQUAL "")
        message(FATAL_ERROR "${_entropy_receiver} lost compiler lookup for value")
    endif()
    if(_entropy_receiver STREQUAL "LookupAmbiguous")
        _entropy_fact_equal("${_entropy_value_lookup}" ambiguous state)
        continue()
    endif()
    _entropy_fact_equal("${_entropy_value_lookup}" resolved state)
    string(JSON _entropy_members LENGTH "${_entropy_value_lookup}" members)
    if(_entropy_receiver STREQUAL "LookupHidden")
        if(NOT _entropy_members EQUAL 1)
            message(FATAL_ERROR "A derived declaration must hide both inherited overloads")
        endif()
        _entropy_fact_equal("${_entropy_value_lookup}" "record:demand::LookupHidden" members 0 declaring_record)
    else()
        if(NOT _entropy_members EQUAL 2)
            message(FATAL_ERROR "${_entropy_receiver} lost an inherited overload")
        endif()
        foreach(_entropy_member_index RANGE 0 1)
            _entropy_fact_equal("${_entropy_value_lookup}" "record:demand::LookupBase" members ${_entropy_member_index} declaring_record)
            if(_entropy_receiver STREQUAL "LookupPrivate")
                _entropy_fact_equal("${_entropy_value_lookup}" private members ${_entropy_member_index} access)
            else()
                _entropy_fact_equal("${_entropy_value_lookup}" public members ${_entropy_member_index} access)
            endif()
            if(_entropy_receiver STREQUAL "LookupUsing")
                _entropy_fact_equal("${_entropy_value_lookup}" ON members ${_entropy_member_index} using)
                _entropy_fact_equal("${_entropy_value_lookup}" resolved members ${_entropy_member_index} direct_calls 0 state)
            endif()
        endforeach()
    endif()
endforeach()
_entropy_fact_entry(_entropy_using "demand::LookupUsing" record)
# Types and class templates obey the same compiler lookup as callable members. A public
# using-declaration exposes a private base member; local declarations hide; unrelated bases conflict.
foreach(_entropy_receiver IN ITEMS LookupHidden LookupUsing LookupPrivate LookupAmbiguous LookupVirtual LookupTypeAmbiguous)
    _entropy_fact_entry(_entropy_receiver_entry "demand::${_entropy_receiver}" record)
    string(JSON _entropy_lookup_count LENGTH "${_entropy_receiver_entry}" member_lookup)
    math(EXPR _entropy_lookup_last "${_entropy_lookup_count} - 1")
    set(_entropy_type_lookups 0)
    foreach(_entropy_lookup_index RANGE ${_entropy_lookup_last})
        string(JSON _entropy_lookup GET "${_entropy_receiver_entry}" member_lookup ${_entropy_lookup_index})
        string(JSON _entropy_name GET "${_entropy_lookup}" name)
        if(NOT _entropy_name MATCHES "^(Nested|Family|Choice)$")
            continue()
        endif()
        math(EXPR _entropy_type_lookups "${_entropy_type_lookups} + 1")
        if(_entropy_receiver STREQUAL LookupTypeAmbiguous)
            _entropy_fact_equal("${_entropy_lookup}" ambiguous state)
            continue()
        endif()
        _entropy_fact_equal("${_entropy_lookup}" resolved state)
        string(JSON _entropy_member_count LENGTH "${_entropy_lookup}" members)
        if(NOT _entropy_member_count EQUAL 1)
            message(FATAL_ERROR "${_entropy_receiver}::${_entropy_name} lost its unique compiler target")
        endif()
        if(_entropy_receiver STREQUAL LookupHidden)
            set(_entropy_owner "LookupHidden")
        else()
            set(_entropy_owner "LookupBase")
        endif()
        _entropy_fact_equal("${_entropy_lookup}" "record:demand::${_entropy_owner}" members 0 declaring_record)
        if(_entropy_name STREQUAL Family)
            set(_entropy_kind class_template)
        elseif(_entropy_name STREQUAL Choice)
            set(_entropy_kind enum)
        else()
            set(_entropy_kind record)
        endif()
        _entropy_fact_equal("${_entropy_lookup}" "${_entropy_kind}:demand::${_entropy_owner}::${_entropy_name}" members 0 id)
        if(_entropy_receiver STREQUAL LookupPrivate)
            _entropy_fact_equal("${_entropy_lookup}" private members 0 access)
        else()
            _entropy_fact_equal("${_entropy_lookup}" public members 0 access)
        endif()
        if(_entropy_receiver STREQUAL LookupUsing)
            _entropy_fact_equal("${_entropy_lookup}" ON members 0 using)
        else()
            _entropy_fact_equal("${_entropy_lookup}" OFF members 0 using)
        endif()
    endforeach()
    if(NOT _entropy_type_lookups EQUAL 3)
        message(FATAL_ERROR "${_entropy_receiver} lost nested type, class-template or enum lookup facts")
    endif()
endforeach()
string(JSON _entropy_lookup_count LENGTH "${_entropy_using}" member_lookup)
math(EXPR _entropy_lookup_last "${_entropy_lookup_count} - 1")
set(_entropy_expected_call_members
    "method:demand::LookupBase::defaulted(int, int)"
    "method:demand::LookupBase::defaulted(int)"
    "method:demand::LookupBase::mixed(int)"
    "method:demand::LookupBase::mixed(lvalue_reference(qualified(const,int)))"
    "method:demand::LookupBase::qualified(lvalue_reference(int)) const &"
    "method:demand::LookupBase::qualified(rvalue_reference(int)) &&"
    "method:demand::LookupBase::value(int)"
    "method:demand::LookupBase::value(double)")
foreach(_entropy_lookup_index RANGE ${_entropy_lookup_last})
    string(JSON _entropy_lookup GET "${_entropy_using}" member_lookup ${_entropy_lookup_index})
    string(JSON _entropy_name GET "${_entropy_lookup}" name)
    string(JSON _entropy_member_count LENGTH "${_entropy_lookup}" members)
    if(_entropy_member_count EQUAL 0)
        continue()
    endif()
    math(EXPR _entropy_member_last "${_entropy_member_count} - 1")
    foreach(_entropy_member_index RANGE ${_entropy_member_last})
        string(JSON _entropy_call_type ERROR_VARIABLE _entropy_call_error TYPE "${_entropy_lookup}" members ${_entropy_member_index} direct_calls)
        if(_entropy_call_error)
            continue()
        endif()
        string(JSON _entropy_member_id GET "${_entropy_lookup}" members ${_entropy_member_index} id)
        list(FIND _entropy_expected_call_members "${_entropy_member_id}" _entropy_expected_member)
        if(_entropy_expected_member EQUAL -1)
            message(FATAL_ERROR "Public using exact-call facts contain an unexpected or duplicate member: ${_entropy_member_id}")
        endif()
        list(REMOVE_ITEM _entropy_expected_call_members "${_entropy_member_id}")
        string(JSON _entropy_call_count LENGTH "${_entropy_lookup}" members ${_entropy_member_index} direct_calls)
        set(_entropy_expected_calls 1)
        if(_entropy_member_id STREQUAL "method:demand::LookupBase::defaulted(int, int)")
            set(_entropy_expected_calls 2)
        endif()
        if(NOT _entropy_call_count EQUAL _entropy_expected_calls)
            message(FATAL_ERROR "Public using exact-call facts have the wrong arity count for ${_entropy_member_id}")
        endif()
        _entropy_fact_equal("${_entropy_lookup}" 1 members ${_entropy_member_index} direct_calls 0 arity)
        if(_entropy_name STREQUAL "mixed" OR _entropy_name STREQUAL "defaulted")
            _entropy_fact_equal("${_entropy_lookup}" ambiguous members ${_entropy_member_index} direct_calls 0 state)
        else()
            _entropy_fact_equal("${_entropy_lookup}" resolved members ${_entropy_member_index} direct_calls 0 state)
        endif()
        if(_entropy_member_id STREQUAL "method:demand::LookupBase::defaulted(int, int)")
            _entropy_fact_equal("${_entropy_lookup}" 2 members ${_entropy_member_index} direct_calls 1 arity)
            _entropy_fact_equal("${_entropy_lookup}" resolved members ${_entropy_member_index} direct_calls 1 state)
        endif()
    endforeach()
endforeach()
if(_entropy_expected_call_members)
    message(FATAL_ERROR "Public using exact-call facts lost expected overloads: ${_entropy_expected_call_members}")
endif()
_entropy_fact_equal("${_entropy_entry}" ON complete)
_entropy_fact_equal("${_entropy_entry}" value fields 0 name)
_entropy_fact_equal("${_entropy_entry}" int fields 0 type name)
_entropy_fact_equal("${_entropy_entry}" "demand::Outer<int>" scopes 1 qualified)
_entropy_fact_entry(_entropy_entry "demand::Outer<int>::Scoped" enum)
_entropy_fact_equal("${_entropy_entry}" ON complete)
_entropy_fact_equal("${_entropy_entry}" Item enumerators 0 name)
_entropy_fact_equal("${_entropy_entry}" 7 enumerators 0 value value value)
_entropy_fact_entry(_entropy_entry "demand::Outer<int>::Forward" record)
_entropy_fact_equal("${_entropy_entry}" OFF complete)

_entropy_fact_entry(_entropy_entry "demand::documented" function)
_entropy_fact_equal("${_entropy_entry}" "Ordinary documentation, not a declaration." doc params inherited_from)
_entropy_fact_equal("${_entropy_entry}" "decl" doc params kind)
_entropy_fact_entry(_entropy_entry "demand::ExplicitPattern" class_template)
foreach(_entropy_member IN ITEMS constructors methods)
    _entropy_fact_equal("${_entropy_entry}" dependent ${_entropy_member} 0 explicit_specifier state)
    _entropy_fact_equal("${_entropy_entry}" B ${_entropy_member} 0 explicit_specifier expression)
    string(JSON _entropy_explicit_type TYPE "${_entropy_entry}" ${_entropy_member} 0 explicit_specifier value)
    if(NOT _entropy_explicit_type STREQUAL "NULL")
        message(FATAL_ERROR "Dependent explicitness fabricated a boolean")
    endif()
endforeach()
_entropy_fact_entry(_entropy_entry "demand::KnownExplicit" record)
set(_entropy_known_int FALSE)
set(_entropy_known_double FALSE)
set(_entropy_known_char FALSE)
string(JSON _entropy_constructor_count LENGTH "${_entropy_entry}" constructors)
math(EXPR _entropy_constructor_last "${_entropy_constructor_count} - 1")
foreach(_entropy_constructor RANGE ${_entropy_constructor_last})
    string(JSON _entropy_candidate GET "${_entropy_entry}" constructors ${_entropy_constructor})
    string(JSON _entropy_parameter_count LENGTH "${_entropy_candidate}" params)
    if(NOT _entropy_parameter_count EQUAL 1)
        continue()
    endif()
    string(JSON _entropy_type ERROR_VARIABLE _entropy_missing GET "${_entropy_candidate}" params 0 type name)
    if(_entropy_type STREQUAL int OR _entropy_type STREQUAL double OR _entropy_type STREQUAL char)
        _entropy_fact_equal("${_entropy_candidate}" known explicit_specifier state)
        set(_entropy_value OFF)
        set(_entropy_specified ON)
        if(_entropy_type STREQUAL int)
            set(_entropy_value ON)
        elseif(_entropy_type STREQUAL char)
            set(_entropy_specified OFF)
        endif()
        _entropy_fact_equal("${_entropy_candidate}" "${_entropy_value}" explicit_specifier value)
        _entropy_fact_equal("${_entropy_candidate}" "${_entropy_specified}" explicit_specifier specified)
        set(_entropy_known_${_entropy_type} TRUE)
    endif()
endforeach()
if(NOT _entropy_known_int OR NOT _entropy_known_double OR NOT _entropy_known_char)
    message(FATAL_ERROR "Known explicitness cases were not all described")
endif()

set(_entropy_identity_ids)
set(_entropy_partial_ids)
set(_entropy_variable_partial_ids)
foreach(_entropy_index RANGE ${_entropy_fact_last})
    string(JSON _entropy_candidate GET "${_entropy_facts}" declarations ${_entropy_index})
    string(JSON _entropy_id GET "${_entropy_candidate}" id)
    list(APPEND _entropy_identity_ids "${_entropy_id}")
    if(_entropy_id MATCHES "^record:demand::Partial<.* requires ")
        string(SHA256 _entropy_identity_hash "${_entropy_id}")
        list(APPEND _entropy_partial_ids "${_entropy_identity_hash}")
    elseif(_entropy_id MATCHES "^variable:demand::partialValue<.* requires ")
        string(SHA256 _entropy_identity_hash "${_entropy_id}")
        list(APPEND _entropy_variable_partial_ids "${_entropy_identity_hash}")
    endif()
endforeach()
foreach(_entropy_required IN ITEMS
    "record:demand::api::v1::Versioned"
    "record:demand::api::v2::Versioned"
    "function:demand::versioned(record(demand::api::v1::Versioned))"
    "function:demand::versioned(record(demand::api::v2::Versioned))")
    if(NOT _entropy_required IN_LIST _entropy_identity_ids)
        message(FATAL_ERROR "Inline namespace was lost from semantic identity: ${_entropy_required}")
    endif()
endforeach()
list(REMOVE_DUPLICATES _entropy_partial_ids)
list(REMOVE_DUPLICATES _entropy_variable_partial_ids)
list(LENGTH _entropy_partial_ids _entropy_partial_count)
list(LENGTH _entropy_variable_partial_ids _entropy_variable_partial_count)
if(NOT _entropy_partial_count EQUAL 2 OR NOT _entropy_variable_partial_count EQUAL 2)
    message(FATAL_ERROR "Constrained class or variable partial specialization identities collided")
endif()

# Clang represents class NTTP values as TemplateParamObjectDecl on this target. They are values, not unnamed
# declaration references; their identities must retain the complete structural value even when JSON facts omit
# an unsupported nested pointer or deliberately flatten a union to its active value.
foreach(_entropy_function IN ITEMS objects objectBits objectArrays objectPointers objectUnions unions)
    _entropy_fact_entry(_entropy_entry "demand::${_entropy_function}" function)
    string(JSON _entropy_first_id GET "${_entropy_entry}" params 0 type id)
    string(JSON _entropy_second_id GET "${_entropy_entry}" params 1 type id)
    if(_entropy_first_id STREQUAL _entropy_second_id OR _entropy_first_id MATCHES "TemplateParamObject")
        message(FATAL_ERROR "Structural values collapsed to one declaration identity: ${_entropy_function}")
    endif()
    foreach(_entropy_parameter RANGE 0 1)
        _entropy_fact_equal("${_entropy_entry}" known params ${_entropy_parameter} type args 0 value_state)
        _entropy_fact_equal("${_entropy_entry}" record params ${_entropy_parameter} type args 0 type kind)
    endforeach()
endforeach()
_entropy_fact_entry(_entropy_entry "demand::objects" function)
_entropy_fact_equal("${_entropy_entry}" aggregate params 0 type args 0 value value kind)
_entropy_fact_equal("${_entropy_entry}" 1 params 0 type args 0 value value values 0 value)
_entropy_fact_equal("${_entropy_entry}" 2 params 1 type args 0 value value values 0 value)
_entropy_fact_entry(_entropy_entry "demand::objectBits" function)
_entropy_fact_equal("${_entropy_entry}" 1 params 0 type args 0 value value values 1 value)
_entropy_fact_equal("${_entropy_entry}" 2 params 0 type args 0 value value values 3 value)
_entropy_fact_equal("${_entropy_entry}" 3 params 1 type args 0 value value values 3 value)
foreach(_entropy_bitfield IN ITEMS 0 2)
    string(JSON _entropy_placeholder TYPE "${_entropy_entry}" params 0 type args 0 value value values ${_entropy_bitfield})
    if(NOT _entropy_placeholder STREQUAL NULL)
        message(FATAL_ERROR "Unnamed bitfield lost its APValue placeholder")
    endif()
endforeach()
_entropy_fact_entry(_entropy_entry "demand::objectArrays" function)
_entropy_fact_equal("${_entropy_entry}" 0 params 0 type args 0 value value values 0 values 2 value)
_entropy_fact_equal("${_entropy_entry}" 3 params 1 type args 0 value value values 0 values 2 value)
foreach(_entropy_function IN ITEMS memberPaths nestedMemberPaths pointerPaths nestedPointerPaths)
    _entropy_fact_entry(_entropy_entry "demand::${_entropy_function}" function)
    string(JSON _entropy_first_id GET "${_entropy_entry}" params 0 type id)
    string(JSON _entropy_second_id GET "${_entropy_entry}" params 1 type id)
    if(_entropy_first_id STREQUAL _entropy_second_id)
        message(FATAL_ERROR "Repeated-base subobject paths collapsed: ${_entropy_function}")
    endif()
endforeach()

# Completed source facts: monotonic demand and compiler-independent structural relationships.
_entropy_fact_entry(_entropy_entry "demand::PointerDemand" record)
string(JSON _entropy_pointer_id GET "${_entropy_entry}" fields 0 type pointee id)
_entropy_fact_entry(_entropy_selected_pointer "demand::SelectedPointerOnly" record)
string(JSON _entropy_selected_pointer_level GET "${_entropy_selected_pointer}" described)
string(JSON _entropy_selected_pointer_complete GET "${_entropy_selected_pointer}" complete)
if(NOT _entropy_selected_pointer_level STREQUAL name OR _entropy_selected_pointer_complete)
    message(FATAL_ERROR "Selecting a family completed a pointer-only invalid specialization")
endif()
foreach(_entropy_enum_case IN ITEMS "ConversionPositive|0|7" "ConversionNegative|-8|7" "ConversionFixed|0|255")
    string(REPLACE "|" ";" _entropy_enum_parts "${_entropy_enum_case}")
    list(GET _entropy_enum_parts 0 _entropy_enum_name)
    list(GET _entropy_enum_parts 1 _entropy_expected_min)
    list(GET _entropy_enum_parts 2 _entropy_expected_max)
    _entropy_fact_entry(_entropy_enum_entry "demand::${_entropy_enum_name}" enum)
    string(JSON _entropy_enum_min GET "${_entropy_enum_entry}" conversion_range min)
    string(JSON _entropy_enum_max GET "${_entropy_enum_entry}" conversion_range max)
    if(NOT _entropy_enum_min STREQUAL _entropy_expected_min OR NOT _entropy_enum_max STREQUAL _entropy_expected_max)
        message(FATAL_ERROR "${_entropy_enum_name}: compiler conversion range is ${_entropy_enum_min}..${_entropy_enum_max}")
    endif()
endforeach()
_entropy_fact_entry(_entropy_enum_entry "demand::ConversionIncomplete" enum)
string(JSON _entropy_incomplete_range TYPE "${_entropy_enum_entry}" conversion_range)
if(NOT _entropy_incomplete_range STREQUAL NULL)
    message(FATAL_ERROR "An incomplete enumeration acquired a conversion range")
endif()
_entropy_fact_entry(_entropy_default_effects "demand::defaultEffects" function)
string(JSON _entropy_safe_default GET "${_entropy_default_effects}" params 0 default_nothrow)
string(JSON _entropy_throwing_default GET "${_entropy_default_effects}" params 1 default_nothrow)
if(NOT _entropy_safe_default OR _entropy_throwing_default)
    message(FATAL_ERROR "Default evaluation effects were inferred from values instead of compiler effects")
endif()
set(_entropy_independent_full 0)
set(_entropy_swapped_ids)
set(_entropy_variable_primary "")
set(_entropy_variable_specializations)
set(_entropy_variable_kinds)
set(_entropy_variable_partial "")
set(_entropy_variable_selected_partial "")
set(_entropy_record_partial "")
set(_entropy_record_selected_partial "")
foreach(_entropy_index RANGE ${_entropy_fact_last})
    string(JSON _entropy_entry GET "${_entropy_facts}" declarations ${_entropy_index})
    string(JSON _entropy_name GET "${_entropy_entry}" qualified)
    string(JSON _entropy_id GET "${_entropy_entry}" id)
    string(JSON _entropy_kind GET "${_entropy_entry}" kind)
    string(JSON _entropy_level GET "${_entropy_entry}" described)
    if(_entropy_id STREQUAL _entropy_pointer_id AND NOT _entropy_level STREQUAL "name")
        message(FATAL_ERROR "Pointer-only demand completed an invalid optional specialization")
    endif()
    if(_entropy_name STREQUAL "demand::IndependentDemand" AND _entropy_kind STREQUAL "record" AND _entropy_level STREQUAL "full")
        math(EXPR _entropy_independent_full "${_entropy_independent_full} + 1")
    endif()
    if(_entropy_name STREQUAL "demand::Incidental" AND _entropy_kind STREQUAL "record")
        message(FATAL_ERROR "Selected primary admitted an incidental specialization")
    endif()
    if(_entropy_name STREQUAL "demand::swappedHeads")
        string(SHA256 _entropy_identity_hash "${_entropy_id}")
        list(APPEND _entropy_swapped_ids "${_entropy_identity_hash}")
        string(JSON _entropy_head_kind GET "${_entropy_entry}" params 0 type head kind)
        string(JSON _entropy_head_parameter GET "${_entropy_entry}" params 0 type head parameter_kind)
        if(NOT _entropy_head_kind STREQUAL "parameter" OR NOT _entropy_head_parameter STREQUAL "template")
            message(FATAL_ERROR "Dependent template head lost its bound parameter identity")
        endif()
    endif()
    if(_entropy_name STREQUAL "demand::variableRelationship")
        string(JSON _entropy_primary_type TYPE "${_entropy_entry}" template primary)
        if(_entropy_primary_type STREQUAL "NULL")
            set(_entropy_variable_primary "${_entropy_entry}")
        else()
            list(APPEND _entropy_variable_specializations "${_entropy_id}")
            string(JSON _entropy_specialization_kind GET "${_entropy_entry}" template specialization_kind)
            list(APPEND _entropy_variable_kinds "${_entropy_specialization_kind}")
            if(_entropy_specialization_kind STREQUAL "partial_specialization")
                set(_entropy_variable_partial "${_entropy_id}")
            elseif(_entropy_specialization_kind STREQUAL "implicit_instantiation")
                string(JSON _entropy_variable_selected_partial GET "${_entropy_entry}" template partial)
            endif()
        endif()
    endif()
    if(_entropy_name STREQUAL "demand::RecordRelationship" AND _entropy_kind STREQUAL "record")
        string(JSON _entropy_specialization_kind GET "${_entropy_entry}" template specialization_kind)
        if(_entropy_specialization_kind STREQUAL "partial_specialization")
            set(_entropy_record_partial "${_entropy_id}")
        elseif(_entropy_specialization_kind STREQUAL "implicit_instantiation")
            string(JSON _entropy_record_selected_partial GET "${_entropy_entry}" template partial)
        endif()
    endif()
endforeach()
list(REMOVE_DUPLICATES _entropy_swapped_ids)
list(LENGTH _entropy_swapped_ids _entropy_swapped_count)
if(NOT _entropy_independent_full EQUAL 2 OR NOT _entropy_swapped_count EQUAL 2)
    message(FATAL_ERROR "Demand union or template parameter identity was lost")
endif()
string(JSON _entropy_relationship_count LENGTH "${_entropy_variable_primary}" template specializations)
if(NOT _entropy_relationship_count EQUAL 3 OR
   NOT "partial_specialization" IN_LIST _entropy_variable_kinds OR
   NOT "explicit_specialization" IN_LIST _entropy_variable_kinds OR
   NOT "implicit_instantiation" IN_LIST _entropy_variable_kinds OR
   "${_entropy_variable_partial}" STREQUAL "" OR
   NOT "${_entropy_variable_partial}" STREQUAL "${_entropy_variable_selected_partial}" OR
   "${_entropy_record_partial}" STREQUAL "" OR
   NOT "${_entropy_record_partial}" STREQUAL "${_entropy_record_selected_partial}")
    message(FATAL_ERROR "Class or variable template primary/partial/explicit relationships are incomplete")
endif()
_entropy_fact_entry(_entropy_implicit "demand::ImplicitDefault" alias)
_entropy_fact_entry(_entropy_explicit "demand::ExplicitDefault" alias)
string(JSON _entropy_implicit_id GET "${_entropy_implicit}" target id)
string(JSON _entropy_explicit_id GET "${_entropy_explicit}" target id)
if(NOT _entropy_implicit_id STREQUAL _entropy_explicit_id)
    message(FATAL_ERROR "Default argument provenance split one semantic specialization")
endif()

# A late, equally strong reach changes the automatic recursion bound of an already described node and its
# descendants. Direct and transitive descendants must agree with the same independent root discovered early.
# By-value source members complete the eligible surfaces first; the pointer graph tests demand ancestry
# over definitions the compiler already owns, and leaves B<double> uninstantiated as the bounded control.
foreach(_entropy_union_depth IN ITEMS direct transitive)
    foreach(_entropy_union_order IN ITEMS late early naming)
        set(_entropy_union_dir "${WORK_DIR}/demand-union-${_entropy_union_depth}-${_entropy_union_order}")
        file(MAKE_DIRECTORY "${_entropy_union_dir}")
        set(_entropy_union_target "A<typename MakeDouble<T>::type>")
        if(_entropy_union_depth STREQUAL transitive)
            set(_entropy_union_target "C<T>")
        endif()
        set(_entropy_union_early "")
        if(_entropy_union_order STREQUAL early)
            set(_entropy_union_early "API() void earlyIndependent(B<int>* value);\n")
        endif()
        set(_entropy_union_long "API() void longPath(P1* value);")
        if(_entropy_union_order STREQUAL naming)
            set(_entropy_union_long "template<class T> struct Carrier;\nAPI() void namingOnly(Carrier<B<int>>* value);")
        endif()
        file(WRITE "${_entropy_union_dir}/Input.h" "#define API() [[clang::annotate(\"sample::api\")]]\nnamespace demand_union {\ntemplate<class T> struct B;\ntemplate<class T> struct C;\ntemplate<class T> struct API() A { B<T>* child; int value; };\ntemplate<class T> struct MakeDouble { using type = double; };\ntemplate<class T> struct API() B { ${_entropy_union_target}* child; int value; };\ntemplate<class T> struct API() C { A<typename MakeDouble<T>::type>* child; int value; };\nstruct AvailableSpecializations { A<int> shortSurface; B<int> independentSurface; C<int> transitiveSurface; A<double> descendantSurface; };\nstruct P4 { B<int>* child; };\nstruct P3 { P4* child; };\nstruct P2 { P3* child; };\nstruct P1 { P2* child; };\n${_entropy_union_early}API() void shortPath(A<int>* value);\n${_entropy_union_long}\n}\n")
        file(WRITE "${_entropy_union_dir}/headers.txt" "${_entropy_union_dir}/Input.h\n")
        execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
            --header-list "${_entropy_union_dir}/headers.txt" --source-root "${_entropy_union_dir}"
            --output-dir "${_entropy_union_dir}/generated" --name demand --select sample::api
            TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
        if(NOT "${_entropy_result}" STREQUAL "0")
            message(FATAL_ERROR "Demand ancestry ${_entropy_union_depth}/${_entropy_union_order} failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
        endif()
        file(READ "${_entropy_union_dir}/generated/demand.description.json" _entropy_union_description)
        string(JSON _entropy_union_count LENGTH "${_entropy_union_description}" declarations)
        math(EXPR _entropy_union_last "${_entropy_union_count} - 1")
        set(_entropy_union_checked 0)
        foreach(_entropy_union_index RANGE ${_entropy_union_last})
            string(JSON _entropy_union_entry GET "${_entropy_union_description}" declarations ${_entropy_union_index})
            string(JSON _entropy_union_id GET "${_entropy_union_entry}" id)
            if(_entropy_union_id STREQUAL "record:demand_union::A<double>")
                if(_entropy_union_order STREQUAL naming)
                    _entropy_fact_equal("${_entropy_union_entry}" name described)
                else()
                    _entropy_fact_equal("${_entropy_union_entry}" full described)
                endif()
                math(EXPR _entropy_union_checked "${_entropy_union_checked} + 1")
            elseif(_entropy_union_id STREQUAL "record:demand_union::B<double>")
                _entropy_fact_equal("${_entropy_union_entry}" name described)
                math(EXPR _entropy_union_checked "${_entropy_union_checked} + 1")
            endif()
        endforeach()
        if((_entropy_union_order STREQUAL naming AND NOT _entropy_union_checked EQUAL 1) OR
           (NOT _entropy_union_order STREQUAL naming AND NOT _entropy_union_checked EQUAL 2))
            message(FATAL_ERROR "Demand ancestry lost its required or bounded descendant")
        endif()
    endforeach()
endforeach()

# Bound parameter renaming changes presentation, never semantic declaration identities.
set(_entropy_identity_source [=[
template<class> struct One {};
template<class> struct Two {};
template<template<class> class First, template<class> class Second>
[[clang::annotate("sample::api")]] void choose(First<int>, Second<int>);
template<template<class> class First, template<class> class Second>
[[clang::annotate("sample::api")]] void choose(Second<int>, First<int>);
template<class Value, int Bound> requires (sizeof(Value) > Bound)
[[clang::annotate("sample::api")]] void constrained(Value);
template<class Value, int Bound> using ExtVector = Value __attribute__((ext_vector_type(Bound)));
template<class Value, int Bound> using Vector = Value __attribute__((vector_size(Bound)));
template<class Value, int Bound> using Address = Value __attribute__((address_space(Bound)));
template<class Value, int Bound> [[clang::annotate("sample::api")]] void extVector(ExtVector<Value, Bound>);
template<class Value, int Bound> [[clang::annotate("sample::api")]] void vectorType(Vector<Value, Bound>);
template<class Value, int Bound> [[clang::annotate("sample::api")]] void addressType(Address<Value, Bound>*);
template<int Bound> [[clang::annotate("sample::api")]] void bitInteger(_BitInt(Bound));
template<int Bound> [[clang::annotate("sample::api")]] void bitInteger(unsigned _BitInt(Bound));
template<class Value, int Bound> [[clang::annotate("sample::api")]] void expressionType(__typeof__(Value{} + Bound));
template<class Value> concept Sized = sizeof(Value) > 0;
template<Sized Value>
[[clang::annotate("sample::api")]] void conceptual(Value);
template<class Value>
[[clang::annotate("sample::api")]] void dependent(typename Value::template Rebind<int>*);
template<class Value> requires __is_trivially_copyable(Value)
[[clang::annotate("sample::api")]] void trait(Value);
template<class Value> requires requires(Value instance)
{
    typename Value::element_type;
    { instance.test() } noexcept -> Sized;
    requires sizeof(Value) > 0;
}
[[clang::annotate("sample::api")]] void requirements(Value);
template<class Value, int Bound>
[[clang::annotate("sample::api")]] void decltypeUse(decltype(static_cast<Value>(Bound)));
template<class Value>
struct [[clang::annotate("sample::api")]] IdentityBox
{
    IdentityBox(const IdentityBox&);
    IdentityBox& take(const IdentityBox&);
};
template<class... Value> requires (sizeof...(Value) > 0)
[[clang::annotate("sample::api")]] void packSize();
template<class Value> requires requires { Value{}; }
[[clang::annotate("sample::api")]] void construction();
template<class Value> void helper();
template<class Value> requires requires { helper<Value>(); }
[[clang::annotate("sample::api")]] void explicitCall();
namespace QualifiedTraits { template<class> constexpr bool enabled = true; }
template<class Value> requires QualifiedTraits::enabled<Value>
[[clang::annotate("sample::api")]] void qualifiedVariableConstraint();
template<class Value> requires ([](Value instance) { return true; }(Value{}))
[[clang::annotate("sample::api")]] void lambdaConstraint();
template<class Value> requires ([lambdaCapture = Value{}]() { return sizeof(decltype(lambdaCapture)) > 0; }())
[[clang::annotate("sample::api")]] void capturedLambdaConstraint();
template<class Value> requires ([]<class LambdaParameter>(LambdaParameter instance) requires (sizeof(LambdaParameter) > 0)
    { Value lambdaLocal{}; using LambdaAlias = Value; return sizeof(LambdaAlias) == sizeof(decltype(lambdaLocal)); }(Value{}))
[[clang::annotate("sample::api")]] void genericLambdaConstraint();
// Identical closures are distinct occurrences, including on one line and inside repeated macro expansions.
template<class Value> requires ([](Value instance) { return true; }(Value{})) [[clang::annotate("sample::api")]] void identicalLambdaChoice(); template<class Value> requires ([](Value instance) { return true; }(Value{})) [[clang::annotate("sample::api")]] void identicalLambdaChoice();
#define LAMBDA_IDENTITY_TWINS(Value) \
template<class Value> requires ([](Value instance) { return true; }(Value{})) [[clang::annotate("sample::api")]] void macroLambdaChoice(); \
template<class Value> requires ([](Value instance) { return true; }(Value{})) [[clang::annotate("sample::api")]] void macroLambdaChoice();
LAMBDA_IDENTITY_TWINS(Value) LAMBDA_IDENTITY_TWINS(Value)
#undef LAMBDA_IDENTITY_TWINS
template<class Value> requires requires(Value instance) { instance.template helper<Value>(); }
[[clang::annotate("sample::api")]] void explicitMemberCall();
void* operator new(decltype(sizeof(0)), void*) noexcept;
void* operator new[](decltype(sizeof(0)), void*) noexcept;
template<class Value, int Bound> requires requires(void* placementStorage)
{
    new Value;
    new Value();
    new Value{};
    new Value(Bound);
    new Value[Bound];
    new Value[Bound]{};
    new Value[Bound]{Value{}};
    new (placementStorage) Value;
    new (placementStorage) Value(Bound);
    new (placementStorage) Value[Bound]{};
    ::new Value;
}
[[clang::annotate("sample::api")]] void allocations();
template<class Value> requires requires { new Value; }
[[clang::annotate("sample::api")]] void allocationChoice();
template<class Value> requires requires { ::new Value; }
[[clang::annotate("sample::api")]] void allocationChoice();
template<class Value> requires requires { new Value[2]; }
[[clang::annotate("sample::api")]] void allocationChoice();
template<class Value> requires requires { new Value[3]; }
[[clang::annotate("sample::api")]] void allocationChoice();
template<class Value> requires requires { new Value(1); }
[[clang::annotate("sample::api")]] void allocationChoice();
template<class Value> requires requires { new Value(2); }
[[clang::annotate("sample::api")]] void allocationChoice();
namespace std { class type_info; }
template<class Value> requires requires(Value instance) { typeid(Value); typeid(instance); }
[[clang::annotate("sample::api")]] void runtimeType();
template<class Value> requires requires { typeid(Value); }
[[clang::annotate("sample::api")]] void typeidChoice();
template<class Value> requires requires { typeid(const Value&); }
[[clang::annotate("sample::api")]] void typeidChoice();
#if defined(_MSC_VER)
template<class Value> requires requires(Value instance) { __uuidof(Value); __uuidof(instance); }
[[clang::annotate("sample::api")]] void uuidType();
#endif
template<class Value> requires requires(Value* instance) { instance->~Value(); instance->Value::~Value(); }
[[clang::annotate("sample::api")]] void destruction();
struct KnownMember
{
    template<class> int helper();
    template<class> int helper(int);
};
template<class Value> requires requires(KnownMember instance) { instance.template helper<Value>(); }
[[clang::annotate("sample::api")]] void knownMemberCall();
template<class Value, int Bound> requires requires { __builtin_offsetof(Value, fields[Bound]); }
[[clang::annotate("sample::api")]] void dependentOffset();
template<class Value, int Bound> requires (__array_rank(Value) > 0 && __array_extent(Value, Bound) > 0)
[[clang::annotate("sample::api")]] void arrayTraits();
template<class Value> requires requires { (Value){}; }
[[clang::annotate("sample::api")]] void compoundLiteral();
template<class Value> requires requires(__builtin_va_list arguments) { __builtin_va_arg(arguments, Value); }
[[clang::annotate("sample::api")]] void variadicArgument();
]=])
file(WRITE "${WORK_DIR}/identity-headers.txt" "${WORK_DIR}/Identity.h\n")
foreach(_entropy_variant IN ITEMS original renamed)
    file(WRITE "${WORK_DIR}/Identity.h" "${_entropy_identity_source}")
    execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
        --header-list "${WORK_DIR}/identity-headers.txt" --source-root "${WORK_DIR}"
        --output-dir "${WORK_DIR}/identity-${_entropy_variant}" --name identity --select sample::api
        TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Structural identity generation failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()
    file(READ "${WORK_DIR}/identity-${_entropy_variant}/identity.description.json" _entropy_identity)
    string(JSON _entropy_count LENGTH "${_entropy_identity}" declarations)
    math(EXPR _entropy_last "${_entropy_count} - 1")
    set(_entropy_ids_${_entropy_variant})
    set(_entropy_allocation_choices 0)
    set(_entropy_typeid_choices 0)
    set(_entropy_identical_lambdas 0)
    set(_entropy_macro_lambdas 0)
    foreach(_entropy_index RANGE ${_entropy_last})
        string(JSON _entropy_id GET "${_entropy_identity}" declarations ${_entropy_index} id)
        string(JSON _entropy_identity_name GET "${_entropy_identity}" declarations ${_entropy_index} qualified)
        if(_entropy_identity_name STREQUAL allocationChoice)
            math(EXPR _entropy_allocation_choices "${_entropy_allocation_choices} + 1")
        elseif(_entropy_identity_name STREQUAL typeidChoice)
            math(EXPR _entropy_typeid_choices "${_entropy_typeid_choices} + 1")
        elseif(_entropy_identity_name STREQUAL identicalLambdaChoice)
            math(EXPR _entropy_identical_lambdas "${_entropy_identical_lambdas} + 1")
        elseif(_entropy_identity_name STREQUAL macroLambdaChoice)
            math(EXPR _entropy_macro_lambdas "${_entropy_macro_lambdas} + 1")
        endif()
        string(SHA256 _entropy_identity_hash "${_entropy_id}")
        list(APPEND _entropy_ids_${_entropy_variant} "${_entropy_identity_hash}")
        foreach(_entropy_members IN ITEMS constructors methods)
            string(JSON _entropy_member_count ERROR_VARIABLE _entropy_missing_members LENGTH
                "${_entropy_identity}" declarations ${_entropy_index} ${_entropy_members})
            if(NOT _entropy_missing_members AND _entropy_member_count GREATER 0)
                math(EXPR _entropy_member_last "${_entropy_member_count} - 1")
                foreach(_entropy_member RANGE ${_entropy_member_last})
                    string(JSON _entropy_member_id GET "${_entropy_identity}" declarations ${_entropy_index}
                        ${_entropy_members} ${_entropy_member} id)
                    string(SHA256 _entropy_identity_hash "${_entropy_member_id}")
        list(APPEND _entropy_ids_${_entropy_variant} "${_entropy_identity_hash}")
                endforeach()
            endif()
        endforeach()
    endforeach()
    if(NOT _entropy_allocation_choices EQUAL 6)
        message(FATAL_ERROR "Structural allocation identity merged distinct allocation operations")
    endif()
    if(NOT _entropy_typeid_choices EQUAL 2)
        message(FATAL_ERROR "Typeid identity discarded recorded operand type structure")
    endif()
    if(NOT _entropy_identical_lambdas EQUAL 2 OR NOT _entropy_macro_lambdas EQUAL 4)
        message(FATAL_ERROR "Lambda identity merged distinct anonymous occurrences")
    endif()
    string(REPLACE First RenamedLeft _entropy_identity_source "${_entropy_identity_source}")
    string(REPLACE Second RenamedRight _entropy_identity_source "${_entropy_identity_source}")
    string(REPLACE Value RenamedType _entropy_identity_source "${_entropy_identity_source}")
    string(REPLACE Bound RenamedCount _entropy_identity_source "${_entropy_identity_source}")
    string(REPLACE instance renamedInstance _entropy_identity_source "${_entropy_identity_source}")
    string(REPLACE placementStorage renamedStorage _entropy_identity_source "${_entropy_identity_source}")
    string(REPLACE arguments renamedArguments _entropy_identity_source "${_entropy_identity_source}")
    string(REPLACE lambdaCapture renamedCapture _entropy_identity_source "${_entropy_identity_source}")
    string(REPLACE lambdaLocal renamedLocal _entropy_identity_source "${_entropy_identity_source}")
    string(REPLACE LambdaAlias RenamedAlias _entropy_identity_source "${_entropy_identity_source}")
    string(REPLACE LambdaParameter RenamedParameter _entropy_identity_source "${_entropy_identity_source}")
endforeach()
if(NOT "${_entropy_ids_original}" STREQUAL "${_entropy_ids_renamed}")
    message(FATAL_ERROR "Template parameter renaming changed semantic identities\n${_entropy_ids_original}\n${_entropy_ids_renamed}")
endif()

# Named declarators anchor anonymous tags independently of whitespace, header paths and source roots.
# Distinct unnamed tags retain distinct IDs even when their members and layouts are identical.
set(_entropy_anonymous_source [=[
struct [[clang::annotate("sample::api")]] Outer
{
    struct { int value; } first;
    struct { int value; } second;
    struct { int value; } *pointer;
    struct { int value; } array[2];
    enum { Zero } enumeration;
    enum { Standalone };
    decltype(Standalone) incidental;
};
]=])
foreach(_entropy_variant IN ITEMS original renamed moved)
    file(MAKE_DIRECTORY "${WORK_DIR}/anonymous-${_entropy_variant}")
    file(WRITE "${WORK_DIR}/anonymous-${_entropy_variant}/Anonymous.h" "${_entropy_anonymous_source}")
    file(WRITE "${WORK_DIR}/anonymous-headers.txt" "${WORK_DIR}/anonymous-${_entropy_variant}/Anonymous.h\n")
    execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
        --header-list "${WORK_DIR}/anonymous-headers.txt" --source-root "${WORK_DIR}/anonymous-${_entropy_variant}"
        --output-dir "${WORK_DIR}/anonymous-${_entropy_variant}/generated" --name anonymous --select sample::api
        --describe-only TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Anonymous declarator description failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()
    file(READ "${WORK_DIR}/anonymous-${_entropy_variant}/generated/anonymous.description.json" _entropy_anonymous)
    string(JSON _entropy_count LENGTH "${_entropy_anonymous}" declarations)
    math(EXPR _entropy_last "${_entropy_count} - 1")
    set(_entropy_anonymous_ids_${_entropy_variant})
    set(_entropy_standalone_ids_${_entropy_variant})
    foreach(_entropy_index RANGE ${_entropy_last})
        string(JSON _entropy_id GET "${_entropy_anonymous}" declarations ${_entropy_index} id)
        if(_entropy_id MATCHES "\\(anonymous Field ")
            list(APPEND _entropy_anonymous_ids_${_entropy_variant} "${_entropy_id}")
        elseif(_entropy_id MATCHES "enum:Outer::\\(anonymous Enum Standalone")
            list(APPEND _entropy_standalone_ids_${_entropy_variant} "${_entropy_id}")
        endif()
    endforeach()
    list(LENGTH _entropy_anonymous_ids_${_entropy_variant} _entropy_count)
    if(NOT _entropy_count EQUAL 5)
        message(FATAL_ERROR "Anonymous declarator identities were merged or lost")
    endif()
    list(LENGTH _entropy_standalone_ids_${_entropy_variant} _entropy_count)
    if(NOT _entropy_count EQUAL 1)
        message(FATAL_ERROR "A standalone anonymous tag acquired an incidental declarator anchor")
    endif()
    list(SORT _entropy_anonymous_ids_${_entropy_variant})
    if(_entropy_variant STREQUAL original)
        string(REPLACE incidental renamedIncidental _entropy_anonymous_source "${_entropy_anonymous_source}")
    elseif(_entropy_variant STREQUAL renamed)
        string(PREPEND _entropy_anonymous_source "\n\n")
    endif()
endforeach()
if(NOT "${_entropy_anonymous_ids_original}" STREQUAL "${_entropy_anonymous_ids_moved}")
    message(FATAL_ERROR "Moving named anonymous declarations changed their semantic identity")
endif()
if(NOT "${_entropy_standalone_ids_original}" STREQUAL "${_entropy_standalone_ids_renamed}")
    message(FATAL_ERROR "Renaming an incidental declarator changed a standalone anonymous tag identity")
endif()

# Compiler builtin templates have identities without ordinary source declaration entries.
file(WRITE "${WORK_DIR}/BuiltinHeads.h" [=[
template<class Value, Value... Items> struct Sequence {};
template<class Value, Value Count> using Make = __make_integer_seq<Sequence, Value, Count>;
using Selected [[clang::annotate("sample::api")]] = Make<int, 3>;
]=])
file(WRITE "${WORK_DIR}/builtin-headers.txt" "${WORK_DIR}/BuiltinHeads.h\n")
execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
    --header-list "${WORK_DIR}/builtin-headers.txt" --source-root "${WORK_DIR}"
    --output-dir "${WORK_DIR}/builtin-heads" --name builtin --select sample::api --describe-only
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Builtin template description failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()
file(READ "${WORK_DIR}/builtin-heads/builtin.description.json" _entropy_builtin_description)
string(JSON _entropy_builtin_version GET "${_entropy_builtin_description}" format_version)
if(NOT _entropy_builtin_version EQUAL 6 OR NOT _entropy_builtin_description MATCHES "\"name\": \"__make_integer_seq\"")
    message(FATAL_ERROR "Compiler builtin head identity/version was not preserved")
endif()
file(WRITE "${WORK_DIR}/BuiltinHeads.h" "invalid source must not be parsed on replay;\n")
execute_process(COMMAND "${TOOL}" --description "${WORK_DIR}/builtin-heads/builtin.description.json"
    --output-dir "${WORK_DIR}/builtin-replay" --name builtin --prefix Builtin --generate Reflect
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Builtin template replay failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()

# Preventing optional completion must not hide a genuine required/source instantiation error.
file(WRITE "${WORK_DIR}/RequiredInvalid.h" [=[
template<class Value> struct Checked { static_assert(sizeof(Value) > 1); };
struct [[clang::annotate("sample::api")]] Required { Checked<char> value; };
]=])
file(WRITE "${WORK_DIR}/required-invalid-headers.txt" "${WORK_DIR}/RequiredInvalid.h\n")
execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
    --header-list "${WORK_DIR}/required-invalid-headers.txt" --source-root "${WORK_DIR}"
    --output-dir "${WORK_DIR}/required-invalid" --name invalid --select sample::api --describe-only
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if("${_entropy_result}" STREQUAL "0" OR EXISTS "${WORK_DIR}/required-invalid/invalid.description.json")
    message(FATAL_ERROR "Required invalid instantiation succeeded or published a description")
endif()

# Identity and exported structure must come from the same compiler facts, including dependent forms.
set(_entropy_structural_source [=[
namespace A { template<class T> concept Small = sizeof(T) < 4; }
namespace B { template<class T> concept Small = sizeof(T) < 8; }
template<class V> [[clang::annotate("sample::api")]] A::Small auto pick(V);
template<class V> [[clang::annotate("sample::api")]] B::Small auto pick(V);
template<class T, int N> struct [[clang::annotate("sample::api")]] Shapes
{
    int T::* member;
    using Vector = float __attribute__((ext_vector_type(N)));
    using Integer = unsigned _BitInt(N);
    using Expression = __typeof__(T::value);
    using Underlying = __underlying_type(T);
    using Nested = typename T::template Apply<int>;
};
]=])
foreach(_entropy_variant IN ITEMS original renamed)
    file(MAKE_DIRECTORY "${WORK_DIR}/structural-${_entropy_variant}")
    file(WRITE "${WORK_DIR}/structural-${_entropy_variant}/Structural.h" "${_entropy_structural_source}")
    file(WRITE "${WORK_DIR}/structural-headers.txt" "${WORK_DIR}/structural-${_entropy_variant}/Structural.h\n")
    execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
        --header-list "${WORK_DIR}/structural-headers.txt" --source-root "${WORK_DIR}/structural-${_entropy_variant}"
        --output-dir "${WORK_DIR}/structural-${_entropy_variant}/generated" --name structural --select sample::api
        --describe-only TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Structural type facts failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()
    file(READ "${WORK_DIR}/structural-${_entropy_variant}/generated/structural.description.json" _entropy_structural)
    if(NOT _entropy_structural MATCHES "Concept:A::Small" OR NOT _entropy_structural MATCHES "Concept:B::Small")
        message(FATAL_ERROR "Constrained auto lost its resolved concept declaration identity")
    endif()
    string(JSON _entropy_count LENGTH "${_entropy_structural}" declarations)
    math(EXPR _entropy_last "${_entropy_count} - 1")
    set(_entropy_structural_ids_${_entropy_variant})
    set(_entropy_structural_seen)
    foreach(_entropy_index RANGE ${_entropy_last})
        string(JSON _entropy_entry GET "${_entropy_structural}" declarations ${_entropy_index})
        string(JSON _entropy_id GET "${_entropy_entry}" id)
        string(SHA256 _entropy_identity_hash "${_entropy_id}")
        list(APPEND _entropy_structural_ids_${_entropy_variant} "${_entropy_identity_hash}")
        string(JSON _entropy_name GET "${_entropy_entry}" name)
        if(_entropy_name STREQUAL "Shapes")
            string(JSON _entropy_owner_kind GET "${_entropy_entry}" fields 0 type class kind)
            if(NOT _entropy_owner_kind STREQUAL template_parameter)
                message(FATAL_ERROR "Dependent member-pointer owner was not retained")
            endif()
        elseif(_entropy_name MATCHES "^(Vector|Integer|Expression|Underlying|Nested)$")
            string(JSON _entropy_kind GET "${_entropy_entry}" target kind)
            list(APPEND _entropy_structural_seen "${_entropy_name}:${_entropy_kind}")
            if(_entropy_kind STREQUAL other)
                message(FATAL_ERROR "${_entropy_name} still falls back to an opaque type")
            endif()
        endif()
    endforeach()
    foreach(_entropy_expected IN ITEMS "Vector:vector" "Integer:bit_int" "Expression:typeof" "Underlying:transform" "Nested:dependent_specialization")
        if(NOT _entropy_expected IN_LIST _entropy_structural_seen)
            message(FATAL_ERROR "Missing structural type case ${_entropy_expected}")
        endif()
    endforeach()
    list(SORT _entropy_structural_ids_${_entropy_variant})
    string(REPLACE "class V" "class RenamedValue" _entropy_structural_source "${_entropy_structural_source}")
    string(REPLACE "pick(V)" "pick(RenamedValue)" _entropy_structural_source "${_entropy_structural_source}")
    string(REPLACE "class T" "class Element" _entropy_structural_source "${_entropy_structural_source}")
    string(REPLACE "sizeof(T)" "sizeof(Element)" _entropy_structural_source "${_entropy_structural_source}")
    string(REPLACE "T::" "Element::" _entropy_structural_source "${_entropy_structural_source}")
    string(REPLACE "(T)" "(Element)" _entropy_structural_source "${_entropy_structural_source}")
    string(REPLACE "int N" "int Count" _entropy_structural_source "${_entropy_structural_source}")
    string(REPLACE "(N)" "(Count)" _entropy_structural_source "${_entropy_structural_source}")
endforeach()
if(NOT "${_entropy_structural_ids_original}" STREQUAL "${_entropy_structural_ids_renamed}")
    message(FATAL_ERROR "Renaming bound parameters changed structural identities")
endif()
message(STATUS "PASS structural type facts: constrained auto, member pointers, vectors, bit integers, typeof, transforms and dependent template heads")

# Named anonymous members, instantiated patterns and lambda signatures survive line/token shifts.
set(_entropy_anchor_source [=[
struct [[clang::annotate("sample::api")]] Anchor
{
    union { int i; float f; };
    enum { Flag };
    unsigned : 1;
};
template<class T> struct Base { struct { T x; } data; union { T hidden; }; };
using Root [[clang::annotate("sample::api")]] = Base<int>;
template<class T> [[clang::annotate("sample::api")]] auto lambdaType(T) -> decltype([](int value) { return value; });
template<class T> [[clang::annotate("sample::api")]] auto lambdaType(T) -> decltype([](int value) { return value; });
template<class A, class B> struct LambdaPair {};
template<class T> [[clang::annotate("sample::api")]] auto lambdaPair(T) -> LambdaPair<decltype([]{}), decltype([]{})>;
struct [[clang::annotate("sample::api")]] Derived : Anchor {};
]=])
foreach(_entropy_variant IN ITEMS original moved)
    file(MAKE_DIRECTORY "${WORK_DIR}/anchors-${_entropy_variant}")
    file(WRITE "${WORK_DIR}/anchors-${_entropy_variant}/Anchor.h" "${_entropy_anchor_source}")
    file(WRITE "${WORK_DIR}/anchor-headers.txt" "${WORK_DIR}/anchors-${_entropy_variant}/Anchor.h\n")
    execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
        --header-list "${WORK_DIR}/anchor-headers.txt" --source-root "${WORK_DIR}/anchors-${_entropy_variant}"
        --output-dir "${WORK_DIR}/anchors-${_entropy_variant}/generated" --name anchors --select sample::api
        --describe-only TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Semantic anonymous anchors failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()
    file(READ "${WORK_DIR}/anchors-${_entropy_variant}/generated/anchors.description.json" _entropy_anchors)
    string(JSON _entropy_count LENGTH "${_entropy_anchors}" declarations)
    math(EXPR _entropy_last "${_entropy_count} - 1")
    set(_entropy_anchor_ids_${_entropy_variant})
    set(_entropy_lookup_seen)
    foreach(_entropy_index RANGE ${_entropy_last})
        string(JSON _entropy_entry GET "${_entropy_anchors}" declarations ${_entropy_index})
        string(JSON _entropy_id GET "${_entropy_entry}" id)
        string(SHA256 _entropy_identity_hash "${_entropy_id}")
        list(APPEND _entropy_anchor_ids_${_entropy_variant} "${_entropy_identity_hash}")
        foreach(_entropy_members IN ITEMS fields enumerators)
            string(JSON _entropy_member_type ERROR_VARIABLE _entropy_missing TYPE "${_entropy_entry}" ${_entropy_members})
            if(NOT _entropy_missing AND _entropy_member_type STREQUAL ARRAY)
                string(JSON _entropy_size LENGTH "${_entropy_entry}" ${_entropy_members})
                if(_entropy_size GREATER 0)
                    math(EXPR _entropy_member_last "${_entropy_size} - 1")
                    foreach(_entropy_member RANGE ${_entropy_member_last})
                        string(JSON _entropy_member_id GET "${_entropy_entry}" ${_entropy_members} ${_entropy_member} id)
                        string(SHA256 _entropy_identity_hash "${_entropy_member_id}")
        list(APPEND _entropy_anchor_ids_${_entropy_variant} "${_entropy_identity_hash}")
                    endforeach()
                endif()
            endif()
        endforeach()
        string(JSON _entropy_name GET "${_entropy_entry}" name)
        if(_entropy_name STREQUAL lambdaPair)
            string(JSON _entropy_first_lambda GET "${_entropy_entry}" return args 0 type canonical_identity)
            string(JSON _entropy_second_lambda GET "${_entropy_entry}" return args 1 type canonical_identity)
            if(_entropy_first_lambda STREQUAL _entropy_second_lambda)
                message(FATAL_ERROR "Distinct closures in one signature share a type identity")
            endif()
        endif()
        if(_entropy_name STREQUAL Derived)
            string(JSON _entropy_size LENGTH "${_entropy_entry}" member_lookup)
            math(EXPR _entropy_lookup_last "${_entropy_size} - 1")
            foreach(_entropy_lookup RANGE ${_entropy_lookup_last})
                string(JSON _entropy_lookup_name GET "${_entropy_entry}" member_lookup ${_entropy_lookup} name)
                if(_entropy_lookup_name MATCHES "^(i|f|Flag)$")
                    string(JSON _entropy_members LENGTH "${_entropy_entry}" member_lookup ${_entropy_lookup} members)
                    if(NOT _entropy_members EQUAL 1)
                        message(FATAL_ERROR "Inherited ${_entropy_lookup_name} lookup lacks its actual declaration")
                    endif()
                    list(APPEND _entropy_lookup_seen "${_entropy_lookup_name}")
                endif()
            endforeach()
        endif()
    endforeach()
    list(LENGTH _entropy_lookup_seen _entropy_lookup_count)
    if(NOT _entropy_lookup_count EQUAL 3)
        message(FATAL_ERROR "Inherited anonymous fields or unscoped enum values were lost")
    endif()
    list(SORT _entropy_anchor_ids_${_entropy_variant})
    string(PREPEND _entropy_anchor_source "\nconstexpr int unrelated = 42;\ntemplate<class T> void lambdaType(T*);\n")
endforeach()
if(NOT "${_entropy_anchor_ids_original}" STREQUAL "${_entropy_anchor_ids_moved}")
    message(FATAL_ERROR "Anonymous declarations or lambdas still use source positions/tokens for identity")
endif()
message(STATUS "PASS semantic anchors: anonymous members, template instantiations, unnamed fields, lambdas and inherited member lookup")

# Optional completion retains unavailable declarations without poisoning independent valid surfaces.
file(WRITE "${WORK_DIR}/DeclarationDemand.h" [=[
template<class T> struct Checked { static_assert(sizeof(T) > 1); T value; };
template<class T> struct [[clang::annotate("sample::api")]] MarkedChecked { static_assert(sizeof(T) > 1); };
using Broken = Checked<char>;
struct [[clang::annotate("sample::api")]] Declarations
{
    void byValueParameter(Checked<char>);
    Checked<char> byValueReturn();
    void (*parameterCallback)(Checked<char>);
    Checked<char> (*returnCallback)();
    void aliasedParameter(Broken);
    Broken (*aliasedCallback)();
    void markedParameter(MarkedChecked<char>);
    MarkedChecked<char> (*markedCallback)();
    void validAfterFailure(Checked<int>);
};
template<class T> struct PointerHolder { T* pointer; };
template<class T> struct PointerOnlyChecked { static_assert(sizeof(T) > 1); T value; };
using PointerRoot [[clang::annotate("sample::api")]] = PointerHolder<PointerOnlyChecked<char>>;
static_assert(sizeof(PointerRoot) == sizeof(void*));
struct AvailableArgument { int value; };
template<class T> struct ForwardCarrier;
[[clang::annotate("sample::api")]] void available(ForwardCarrier<AvailableArgument>*);
using AvailableCallback [[clang::annotate("sample::api")]] = PointerHolder<void(AvailableArgument)>;
]=])
file(WRITE "${WORK_DIR}/demand-headers.txt" "${WORK_DIR}/DeclarationDemand.h\n")
execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
    --header-list "${WORK_DIR}/demand-headers.txt" --source-root "${WORK_DIR}"
    --output-dir "${WORK_DIR}/declaration-demand" --name demand --select sample::api --describe-only
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "A declaration-only callable demanded class completion (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()
file(READ "${WORK_DIR}/declaration-demand/demand.description.json" _entropy_demand)
if(NOT _entropy_demand MATCHES "record:Checked<char>")
    message(FATAL_ERROR "Non-instantiating traversal lost the declaration-only specialization")
endif()
string(JSON _entropy_count LENGTH "${_entropy_demand}" declarations)
math(EXPR _entropy_last "${_entropy_count} - 1")
set(_entropy_alias_seen OFF)
set(_entropy_valid_seen OFF)
set(_entropy_available_seen OFF)
foreach(_entropy_index RANGE ${_entropy_last})
    string(JSON _entropy_id GET "${_entropy_demand}" declarations ${_entropy_index} id)
    if(_entropy_id STREQUAL "alias:Broken")
        string(JSON _entropy_target GET "${_entropy_demand}" declarations ${_entropy_index} target id)
        if(NOT _entropy_target STREQUAL "record:Checked<char>")
            message(FATAL_ERROR "Non-instantiating traversal lost the alias target")
        endif()
        set(_entropy_alias_seen ON)
    endif()
    if(_entropy_id STREQUAL "record:Checked<int>")
        string(JSON _entropy_complete GET "${_entropy_demand}" declarations ${_entropy_index} complete)
        string(JSON _entropy_fields LENGTH "${_entropy_demand}" declarations ${_entropy_index} fields)
        if(NOT _entropy_complete OR NOT _entropy_fields EQUAL 1)
            message(FATAL_ERROR "Optional failure poisoned the following valid specialization")
        endif()
        set(_entropy_valid_seen ON)
    elseif(_entropy_id MATCHES "^record:(Checked|MarkedChecked)<char>$")
        string(JSON _entropy_complete GET "${_entropy_demand}" declarations ${_entropy_index} complete)
        string(JSON _entropy_layout TYPE "${_entropy_demand}" declarations ${_entropy_index} layout)
        if(_entropy_complete OR NOT _entropy_layout STREQUAL NULL)
            message(FATAL_ERROR "Failed optional completion exposed fabricated layout facts")
        endif()
    elseif(_entropy_id STREQUAL "record:PointerOnlyChecked<char>")
        string(JSON _entropy_level GET "${_entropy_demand}" declarations ${_entropy_index} described)
        if(NOT _entropy_level STREQUAL name)
            message(FATAL_ERROR "A pointer holder's template argument acquired completion demand")
        endif()
    elseif(_entropy_id STREQUAL "record:AvailableArgument")
        string(JSON _entropy_level GET "${_entropy_demand}" declarations ${_entropy_index} described)
        string(JSON _entropy_fields LENGTH "${_entropy_demand}" declarations ${_entropy_index} fields)
        if(NOT _entropy_level STREQUAL full OR NOT _entropy_fields EQUAL 1)
            message(FATAL_ERROR "An already complete container or callback argument lost available field facts")
        endif()
        set(_entropy_available_seen ON)
    endif()
endforeach()
if(NOT _entropy_alias_seen)
    message(FATAL_ERROR "Non-instantiating traversal lost its alias declaration")
endif()
if(NOT _entropy_valid_seen OR NOT _entropy_available_seen OR NOT _entropy_demand MATCHES "optional completion")
    message(FATAL_ERROR "Optional completion lost its diagnostic or valid independent declaration")
endif()
message(STATUS "PASS optional completion: by-value and callback failures isolated, valid following specialization retained")

# Real source requirements remain compiler errors before optional description starts.
foreach(_entropy_requirement IN ITEMS "static_assert(sizeof(Checked<char>) > 0);" "struct Required { Checked<char> value; };")
    file(WRITE "${WORK_DIR}/RequiredDemand.h" "template<class T> struct Checked { static_assert(sizeof(T) > 1); };\n${_entropy_requirement}\n")
    file(WRITE "${WORK_DIR}/required-headers.txt" "${WORK_DIR}/RequiredDemand.h\n")
    execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
        --header-list "${WORK_DIR}/required-headers.txt" --source-root "${WORK_DIR}"
        --output-dir "${WORK_DIR}/required-demand" --name required --select sample::api --describe-only
        TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if("${_entropy_result}" STREQUAL "0" OR NOT "${_entropy_output}${_entropy_error}" MATCHES "static assertion")
        message(FATAL_ERROR "Invalid source was admitted by optional completion (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()
endforeach()
message(STATUS "PASS required completion: invalid sizeof and stored fields remain fatal source errors")

# Member enums use the same optional completion boundary as records.
file(WRITE "${WORK_DIR}/OptionalEnums.h" [=[
template<class T> struct EnumOwner
{
    enum class Bad { Value = sizeof(typename T::missing) };
    enum class Good { Value = sizeof(T) };
};
using EnumRoot [[clang::annotate("sample::api")]] = EnumOwner<int>;
]=])
file(WRITE "${WORK_DIR}/enum-headers.txt" "${WORK_DIR}/OptionalEnums.h\n")
execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
    --header-list "${WORK_DIR}/enum-headers.txt" --source-root "${WORK_DIR}"
    --output-dir "${WORK_DIR}/optional-enums" --name enums --select sample::api --describe-only
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Optional member enum completion poisoned the run (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()
file(READ "${WORK_DIR}/optional-enums/enums.description.json" _entropy_enums)
string(JSON _entropy_count LENGTH "${_entropy_enums}" declarations)
math(EXPR _entropy_last "${_entropy_count} - 1")
set(_entropy_enums_seen 0)
foreach(_entropy_index RANGE ${_entropy_last})
    string(JSON _entropy_id GET "${_entropy_enums}" declarations ${_entropy_index} id)
    if(_entropy_id STREQUAL "enum:EnumOwner<int>::Bad")
        string(JSON _entropy_complete GET "${_entropy_enums}" declarations ${_entropy_index} complete)
        string(JSON _entropy_values TYPE "${_entropy_enums}" declarations ${_entropy_index} enumerators)
        if(_entropy_complete OR NOT _entropy_values STREQUAL NULL)
            message(FATAL_ERROR "Failed optional enum exposed fabricated enumerators")
        endif()
        math(EXPR _entropy_enums_seen "${_entropy_enums_seen} + 1")
    elseif(_entropy_id STREQUAL "enum:EnumOwner<int>::Good")
        string(JSON _entropy_complete GET "${_entropy_enums}" declarations ${_entropy_index} complete)
        string(JSON _entropy_value GET "${_entropy_enums}" declarations ${_entropy_index} enumerators 0 value value value)
        if(NOT _entropy_complete OR NOT _entropy_value EQUAL 4)
            message(FATAL_ERROR "Optional failure poisoned the following valid enum")
        endif()
        math(EXPR _entropy_enums_seen "${_entropy_enums_seen} + 1")
    endif()
endforeach()
if(NOT _entropy_enums_seen EQUAL 2 OR NOT _entropy_enums MATCHES "optional completion")
    message(FATAL_ERROR "Optional enum completion lost a declaration or diagnostic")
endif()
file(APPEND "${WORK_DIR}/OptionalEnums.h" "\nconstexpr auto requiredValue = EnumOwner<int>::Bad::Value;\n")
execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
    --header-list "${WORK_DIR}/enum-headers.txt" --source-root "${WORK_DIR}"
    --output-dir "${WORK_DIR}/required-enums" --name enums --select sample::api --describe-only
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if("${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "A source-required invalid enum was admitted")
endif()
message(STATUS "PASS optional enum completion: unavailable enumerators isolated, valid enum retained, required use rejected")

# A valid declaration-only by-value surface must still produce bindings, without artificial storage.
file(WRITE "${WORK_DIR}/BindingDemand.h" [=[
template<class T> struct [[clang::annotate("sample::api")]] Box { [[clang::annotate("sample::api")]] T value; };
using IntBox = Box<int>;
[[clang::annotate("sample::api")]] IntBox identity(IntBox);
]=])
file(WRITE "${WORK_DIR}/binding-demand-headers.txt" "${WORK_DIR}/BindingDemand.h\n")
execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
    --header-list "${WORK_DIR}/binding-demand-headers.txt" --source-root "${WORK_DIR}"
    --output-dir "${WORK_DIR}/binding-demand" --name binding --prefix Binding --select sample::api --generate Swig
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Valid declaration-only binding surface was lost (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()
message(STATUS "PASS valid completion: declaration-only specialization generates C bindings")

# Selected but unused exception specifications may be ill-formed only upon instantiation.
# Both direct substitution errors and nested static assertions must retain unresolved facts.
file(WRITE "${WORK_DIR}/LazyExceptions.h" [=[
template<class T> struct CheckedException { static_assert(sizeof(T) > 1); static constexpr bool value = true; };
template<class T> struct LazyExceptions
{
    [[clang::annotate("sample::api")]] void direct() noexcept(sizeof(typename T::Missing) > 0);
    [[clang::annotate("sample::api")]] void nested() noexcept(CheckedException<T>::value);
};
using LazyRoot [[clang::annotate("sample::api")]] = LazyExceptions<char>;
]=])
file(WRITE "${WORK_DIR}/lazy-headers.txt" "${WORK_DIR}/LazyExceptions.h\n")
execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
    --header-list "${WORK_DIR}/lazy-headers.txt" --source-root "${WORK_DIR}"
    --output-dir "${WORK_DIR}/lazy-exceptions" --name lazy --select sample::api --describe-only
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Reflection forced an unused exception specification (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()
file(READ "${WORK_DIR}/lazy-exceptions/lazy.description.json" _entropy_lazy)
string(JSON _entropy_count LENGTH "${_entropy_lazy}" declarations)
math(EXPR _entropy_last "${_entropy_count} - 1")
set(_entropy_lazy_count 0)
foreach(_entropy_index RANGE ${_entropy_last})
    string(JSON _entropy_entry GET "${_entropy_lazy}" declarations ${_entropy_index})
    string(JSON _entropy_kind GET "${_entropy_entry}" kind)
    string(JSON _entropy_name GET "${_entropy_entry}" name)
    if(_entropy_kind STREQUAL record AND _entropy_name STREQUAL LazyExceptions)
        string(JSON _entropy_size LENGTH "${_entropy_entry}" methods)
        math(EXPR _entropy_method_last "${_entropy_size} - 1")
        foreach(_entropy_method RANGE ${_entropy_method_last})
            string(JSON _entropy_method_name GET "${_entropy_entry}" methods ${_entropy_method} name)
            if(_entropy_method_name MATCHES "^(direct|nested)$")
                string(JSON _entropy_nothrow TYPE "${_entropy_entry}" methods ${_entropy_method} noexcept nothrow)
                if(NOT _entropy_nothrow STREQUAL NULL)
                    message(FATAL_ERROR "An unused invalid exception specification acquired a boolean result")
                endif()
                math(EXPR _entropy_lazy_count "${_entropy_lazy_count} + 1")
            endif()
        endforeach()
    endif()
endforeach()
if(NOT _entropy_lazy_count EQUAL 2)
    message(FATAL_ERROR "Unused exception declarations were dropped")
endif()
message(STATUS "PASS lazy exception facts: selected direct and nested invalid specifications retain unresolved facts")

# Anonymous declaration anchors belong to their defining declaration, never a later use or
# a shared ordinal spanning unrelated declaration kinds. Compare the same semantic entries
# after insertion, reordering and conversion-alias spelling changes.
set(_entropy_anchor_source [=[
namespace Left { struct Value {}; }
namespace Right { struct Value {}; }
using RightAlias = Right::Value;
typedef struct { int x; } *PointerA;
typedef struct { int x; } *PointerB;
PointerB later;
struct [[clang::annotate("sample::api")]] AnchorRoot
{
    PointerA a;
    PointerB b;
    unsigned : 1;
    union { int member; };
    operator Left::Value() const;
    operator RightAlias() const;
};
[[clang::annotate("sample::api")]] void reordered(decltype([](int) { return 11; }));
[[clang::annotate("sample::api")]] void reordered(decltype([](long) { return 22; }));
template<class A, class B> struct ClosurePair { A first; B second; };
template<class A, class B> ClosurePair(A, B) -> ClosurePair<A, B>;
[[clang::annotate("sample::api")]] inline auto inlinePair()
{
    return ClosurePair{[] { return 1; }, [] { return 1; }};
}
[[clang::annotate("sample::api")]] auto plainPair()
{
    return ClosurePair{[] { return 1; }, [] { return 1; }};
}
template<class T> auto templatePair()
{
    return ClosurePair {[] { return 1; }, [] { return 1; }};
}
[[clang::annotate("sample::api")]] auto instantiatedPair() { return templatePair<int>(); }
template<class T> auto genericPair()
{
    return ClosurePair {[]<class U>(U value) { return value; }, []<class U>(U value) { return value; }};
}
[[clang::annotate("sample::api")]] auto genericResult() { return genericPair<int>(); }
[[clang::annotate("sample::api")]] auto genericInvoker()
{
    return static_cast<int (*)(int)>(genericPair<int>().first);
}
template<class T> struct StaticPairs
{
    inline static auto value = ClosurePair{[] { return 1; }, [] { return 1; }};
};
[[clang::annotate("sample::api")]] auto staticPair() { return StaticPairs<int>::value; }
template<class T> auto nestedPair()
{
    return [](T) { return ClosurePair {[] { return 1; }, [] { return 1; }}; };
}
[[clang::annotate("sample::api")]] auto nestedResult() { return nestedPair<int>()(0); }
struct [[clang::annotate("sample::api")]] AutoConversion
{
    operator auto() const { return ClosurePair {[] { return 1; }, [] { return 1; }}; }
};
]=])
foreach(_entropy_variant IN ITEMS original changed)
    file(WRITE "${WORK_DIR}/AnchorFamilies.h" "${_entropy_anchor_source}")
    file(WRITE "${WORK_DIR}/anchor-family-headers.txt" "${WORK_DIR}/AnchorFamilies.h\n")
    execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
        --header-list "${WORK_DIR}/anchor-family-headers.txt" --source-root "${WORK_DIR}"
        --output-dir "${WORK_DIR}/anchor-families-${_entropy_variant}" --name anchors --select sample::api --describe-only
        TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Anonymous declaration families failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()
    file(READ "${WORK_DIR}/anchor-families-${_entropy_variant}/anchors.description.json" _entropy_description)
    string(JSON _entropy_count LENGTH "${_entropy_description}" declarations)
    math(EXPR _entropy_last "${_entropy_count} - 1")
    set(_entropy_facts "${_entropy_description}")
    set(_entropy_fact_last "${_entropy_last}")
    _entropy_index_facts()
    set(_entropy_family_ids_${_entropy_variant})
    set(_entropy_conversions 0)
    set(_entropy_pointer_records 0)
    set(_entropy_lambda_functions 0)
    set(_entropy_lambda_pairs 0)
    set(_entropy_generic_closures 0)
    foreach(_entropy_index RANGE ${_entropy_last})
        string(JSON _entropy_entry GET "${_entropy_description}" declarations ${_entropy_index})
        string(JSON _entropy_id GET "${_entropy_entry}" id)
        string(JSON _entropy_name GET "${_entropy_entry}" qualified)
        if(_entropy_name STREQUAL reordered)
            # Distinct closure declaration shapes retain identity after reordering. Body-only
            # differences are intentionally not a declaration discriminator; equal shapes use occurrence order.
            # Identity references are compact. Read the call signature from the referenced facts.
            string(JSON _entropy_closure_name GET "${_entropy_entry}" params 0 type underlying qualified)
            _entropy_fact_entry(_entropy_closure "${_entropy_closure_name}" record)
            string(JSON _entropy_method_count LENGTH "${_entropy_closure}" methods)
            math(EXPR _entropy_method_last "${_entropy_method_count} - 1")
            set(_entropy_parameter_type "")
            foreach(_entropy_method RANGE ${_entropy_method_last})
                string(JSON _entropy_method_name GET "${_entropy_closure}" methods ${_entropy_method} name)
                if(_entropy_method_name STREQUAL "operator()")
                    string(JSON _entropy_parameter_type GET "${_entropy_closure}" methods ${_entropy_method} params 0 type canonical_identity)
                endif()
            endforeach()
            if(_entropy_parameter_type STREQUAL "int")
                set(_entropy_lambda_11_${_entropy_variant} "${_entropy_id}")
            elseif(_entropy_parameter_type STREQUAL "long")
                set(_entropy_lambda_22_${_entropy_variant} "${_entropy_id}")
            else()
                message(FATAL_ERROR "Lambda overload omitted its declaration signature: ${_entropy_id}")
            endif()
            math(EXPR _entropy_lambda_functions "${_entropy_lambda_functions} + 1")
        elseif(_entropy_id MATCHES "^record:ClosurePair<")
            string(JSON _entropy_first_closure GET "${_entropy_entry}" fields 0 type id)
            string(JSON _entropy_second_closure GET "${_entropy_entry}" fields 1 type id)
            if(_entropy_first_closure STREQUAL _entropy_second_closure)
                message(FATAL_ERROR "Identical lambdas in one function body share an identity")
            endif()
            string(SHA256 _entropy_identity_hash "${_entropy_id}")
            list(APPEND _entropy_family_ids_${_entropy_variant} "${_entropy_identity_hash}")
            math(EXPR _entropy_lambda_pairs "${_entropy_lambda_pairs} + 1")
        elseif(_entropy_id MATCHES "^record:genericPair<.*::\\(lambda ")
            string(JSON _entropy_methods_count LENGTH "${_entropy_entry}" methods)
            math(EXPR _entropy_methods_last "${_entropy_methods_count} - 1")
            set(_entropy_invokers 0)
            set(_entropy_callable_conversions 0)
            foreach(_entropy_method RANGE ${_entropy_methods_last})
                string(JSON _entropy_method_entry GET "${_entropy_entry}" methods ${_entropy_method})
                string(JSON _entropy_method_name GET "${_entropy_method_entry}" name)
                string(JSON _entropy_method_kind GET "${_entropy_method_entry}" kind)
                if(_entropy_method_name STREQUAL __invoke)
                    string(JSON _entropy_method_id GET "${_entropy_method_entry}" id)
                    string(JSON _entropy_convention GET "${_entropy_method_entry}" calling_convention)
                    string(FIND "${_entropy_method_id}" "[${_entropy_convention}]" _entropy_convention_position)
                    if(_entropy_convention_position EQUAL -1)
                        message(FATAL_ERROR "A generic lambda invoker omitted its calling convention identity")
                    endif()
                    math(EXPR _entropy_invokers "${_entropy_invokers} + 1")
                elseif(_entropy_method_kind STREQUAL conversion)
                    math(EXPR _entropy_callable_conversions "${_entropy_callable_conversions} + 1")
                endif()
            endforeach()
            if(_entropy_invokers LESS 1 OR NOT _entropy_invokers EQUAL _entropy_callable_conversions)
                message(FATAL_ERROR "A generic lambda lost a synthesized calling-convention entry point")
            endif()
            math(EXPR _entropy_generic_closures "${_entropy_generic_closures} + 1")
        elseif(_entropy_id MATCHES "^record:.*Pointer[AB]\\)")
            list(APPEND _entropy_family_ids_${_entropy_variant} "${_entropy_id}")
            math(EXPR _entropy_pointer_records "${_entropy_pointer_records} + 1")
        elseif(_entropy_name STREQUAL AnchorRoot)
            foreach(_entropy_members IN ITEMS fields methods)
                string(JSON _entropy_members_count LENGTH "${_entropy_entry}" ${_entropy_members})
                math(EXPR _entropy_members_last "${_entropy_members_count} - 1")
                foreach(_entropy_member RANGE ${_entropy_members_last})
                    string(JSON _entropy_member_id GET "${_entropy_entry}" ${_entropy_members} ${_entropy_member} id)
                    if(_entropy_member_id MATCHES "^conversion:")
                        math(EXPR _entropy_conversions "${_entropy_conversions} + 1")
                        list(APPEND _entropy_family_ids_${_entropy_variant} "${_entropy_member_id}")
                    elseif(_entropy_member_id MATCHES "anonymous" AND NOT _entropy_member_id MATCHES "inserted")
                        list(APPEND _entropy_family_ids_${_entropy_variant} "${_entropy_member_id}")
                    endif()
                endforeach()
            endforeach()
        endif()
    endforeach()
    if(NOT _entropy_conversions EQUAL 2 OR NOT _entropy_pointer_records EQUAL 2 OR
       NOT _entropy_lambda_functions EQUAL 2 OR NOT _entropy_lambda_pairs EQUAL 7 OR
       NOT _entropy_generic_closures EQUAL 2)
        message(FATAL_ERROR "Anonymous declaration family lost a distinct candidate")
    endif()
    list(SORT _entropy_family_ids_${_entropy_variant})
    string(REPLACE "PointerB later;" "PointerB first; PointerB later;" _entropy_anchor_source "${_entropy_anchor_source}")
    string(REPLACE "unsigned : 1;" "union { long inserted; }; unsigned : 1;" _entropy_anchor_source "${_entropy_anchor_source}")
    string(REPLACE "operator RightAlias" "operator Right::Value" _entropy_anchor_source "${_entropy_anchor_source}")
    string(REPLACE "[](int) { return 11; }" "[](short) { return 99; }" _entropy_anchor_source "${_entropy_anchor_source}")
    string(REPLACE "[](long) { return 22; }" "[](int) { return 11; }" _entropy_anchor_source "${_entropy_anchor_source}")
    string(REPLACE "[](short) { return 99; }" "[](long) { return 22; }" _entropy_anchor_source "${_entropy_anchor_source}")
    string(REPLACE "return ClosurePair{" "auto unrelated = [] { return 73; }; return ClosurePair{"
        _entropy_anchor_source "${_entropy_anchor_source}")
endforeach()
if(NOT "${_entropy_family_ids_original}" STREQUAL "${_entropy_family_ids_changed}" OR
   NOT "${_entropy_lambda_11_original}" STREQUAL "${_entropy_lambda_11_changed}" OR
   NOT "${_entropy_lambda_22_original}" STREQUAL "${_entropy_lambda_22_changed}")
    message(FATAL_ERROR "Semantic declaration anchors changed after unrelated insertion, alias spelling or lambda reorder")
endif()
message(STATUS "PASS declaration anchor families: typedefs, conversions, unnamed fields, defining uses and reordered lambdas")

# Optional completion must recover useful exception facts and keep failures local. An unused
# invalid member's exception specification is not a source parse error; real required errors
# and a later independent declaration retain their original behavior.
file(WRITE "${WORK_DIR}/CompletionFacts.h" [=[
struct [[clang::annotate("sample::api")]] ImplicitNoThrow { int value; };
struct [[clang::annotate("sample::api")]] ExplicitNoThrow
{
    ExplicitNoThrow() = default;
    ExplicitNoThrow(const ExplicitNoThrow&) = default;
    ~ExplicitNoThrow() {}
};
struct MayThrow { ~MayThrow() noexcept(false); };
struct [[clang::annotate("sample::api")]] ThrowingMember { MayThrow value; };
template<class T> struct BadException { static_assert(sizeof(T) > 1); static constexpr bool value = true; };
template<class T> struct LazySpecial
{
    LazySpecial() noexcept(BadException<T>::value) = default;
    ~LazySpecial() noexcept(sizeof(typename T::Missing) > 0) {}
};
using LazySpecialRoot [[clang::annotate("sample::api")]] = LazySpecial<char>;
template<class T> struct LookupTrait { static_assert(sizeof(T) > 1); static constexpr bool value = true; };
template<class T> struct LazyLookup
{
    template<class U = T> LazyLookup() requires(LookupTrait<U>::value);
};
using LazyLookupRoot [[clang::annotate("sample::api")]] = LazyLookup<char>;
template<class T> struct InheritedException
{
    InheritedException(int) noexcept(BadException<T>::value);
};
struct [[clang::annotate("sample::api")]] InheritedRoot : InheritedException<char>
{
    using InheritedException<char>::InheritedException;
};
struct [[clang::annotate("sample::api")]] AfterFailure { int value; };
]=])
entropy_reflect_check_build(completion OBJECT SOURCES "${WORK_DIR}/CompletionFacts.h"
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Optional completion source is not valid C++ (${_entropy_result})\n${_entropy_output}")
endif()
file(WRITE "${WORK_DIR}/completion-headers.txt" "${WORK_DIR}/CompletionFacts.h\n")
execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
    --header-list "${WORK_DIR}/completion-headers.txt" --source-root "${WORK_DIR}"
    --output-dir "${WORK_DIR}/completion-facts" --name completion --select sample::api --describe-only
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Optional completion poisoned the run (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()
file(READ "${WORK_DIR}/completion-facts/completion.description.json" _entropy_description)
string(JSON _entropy_count LENGTH "${_entropy_description}" declarations)
math(EXPR _entropy_last "${_entropy_count} - 1")
set(_entropy_completed_records 0)
set(_entropy_failed_lookup FALSE)
foreach(_entropy_index RANGE ${_entropy_last})
    string(JSON _entropy_entry GET "${_entropy_description}" declarations ${_entropy_index})
    string(JSON _entropy_name GET "${_entropy_entry}" qualified)
    if(_entropy_name STREQUAL LazyLookup)
        string(JSON _entropy_kind GET "${_entropy_entry}" kind)
        if(_entropy_kind STREQUAL record)
            string(JSON _entropy_resolution GET "${_entropy_entry}" facts special_members default_constructor resolution)
            if(NOT _entropy_resolution STREQUAL failed)
                message(FATAL_ERROR "Failed optional constructor lookup acquired a valid availability fact")
            endif()
            set(_entropy_failed_lookup TRUE)
        endif()
    endif()
    if(_entropy_name MATCHES "^(ImplicitNoThrow|ExplicitNoThrow|ThrowingMember|AfterFailure)$")
        string(JSON _entropy_nothrow GET "${_entropy_entry}" facts special_members destructor noexcept)
        if((_entropy_name STREQUAL ThrowingMember AND _entropy_nothrow) OR
           (NOT _entropy_name STREQUAL ThrowingMember AND NOT _entropy_nothrow))
            message(FATAL_ERROR "Optional exception completion lost the known destructor effect of ${_entropy_name}")
        endif()
        if(_entropy_name STREQUAL ImplicitNoThrow OR _entropy_name STREQUAL AfterFailure)
            foreach(_entropy_member IN ITEMS default_constructor copy_constructor move_constructor copy_assignment move_assignment)
                string(JSON _entropy_nothrow GET "${_entropy_entry}" facts special_members ${_entropy_member} noexcept)
                if(NOT _entropy_nothrow)
                    message(FATAL_ERROR "Optional completion lost ${_entropy_name}::${_entropy_member} noexcept")
                endif()
            endforeach()
        endif()
        math(EXPR _entropy_completed_records "${_entropy_completed_records} + 1")
    endif()
endforeach()
if(NOT _entropy_completed_records EQUAL 4 OR NOT _entropy_failed_lookup)
    message(FATAL_ERROR "Completion-fact fixture lost an independent record or failed lookup")
endif()
message(STATUS "PASS optional Sema isolation: known implicit/defaulted/throwing destructor facts and independent declarations survive")

# Alias discovery order and repeated reachability must consume the same recorded completion.
# In particular, a failed optional overload query must not become a cached no-member result.
set(_entropy_query_source [=[
template<class T> struct QueryTrait
{
    static_assert(sizeof(T) > 1);
    static constexpr bool value = true;
    using Type = int;
};
template<class T> struct QueryOwner
{
    template<class U = T> QueryOwner() requires(QueryTrait<U>::value);
};
template<class T> struct QueryPrimer
{
    QueryPrimer() noexcept(QueryTrait<T>::value) = default;
};
using QueryPrimed [[clang::annotate("sample::api")]] = QueryPrimer<char>;
using QueryFirst [[clang::annotate("sample::api")]] = QueryOwner<char>;
using QueryAgain [[clang::annotate("sample::api")]] = QueryOwner<char>;
template<class T> struct QueryDefault
{
    template<class U = T, class = typename QueryTrait<U>::Type> QueryDefault();
};
using QueryDefaultRoot [[clang::annotate("sample::api")]] = QueryDefault<char>;
template<class T> struct QueryUnsatisfied
{
    template<class U = T> QueryUnsatisfied() requires(sizeof(U) > 1);
};
using QueryUnavailable [[clang::annotate("sample::api")]] = QueryUnsatisfied<char>;
template<class T> struct QueryRequirement
{
    template<class U = T> QueryRequirement() requires requires { typename U::Missing; };
};
using QueryRequirementRoot [[clang::annotate("sample::api")]] = QueryRequirement<char>;
template<class T> struct QuerySfinae
{
    QuerySfinae() = default;
    template<class U = T, class = typename U::Missing> QuerySfinae(int = 0);
};
using QuerySfinaeRoot [[clang::annotate("sample::api")]] = QuerySfinae<char>;
struct [[clang::annotate("sample::api")]] QueryHealthy { int value; };
]=])
foreach(_entropy_variant IN ITEMS original reordered)
    file(WRITE "${WORK_DIR}/QueryOrder.h" "${_entropy_query_source}")
    file(WRITE "${WORK_DIR}/query-headers.txt" "${WORK_DIR}/QueryOrder.h\n")
    execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
        --header-list "${WORK_DIR}/query-headers.txt" --source-root "${WORK_DIR}"
        --output-dir "${WORK_DIR}/queries-${_entropy_variant}" --name queries --select sample::api --describe-only
        TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Optional query order failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()
    file(READ "${WORK_DIR}/queries-${_entropy_variant}/queries.description.json" _entropy_description)
    string(JSON _entropy_count LENGTH "${_entropy_description}" declarations)
    math(EXPR _entropy_last "${_entropy_count} - 1")
    set(_entropy_query_facts_${_entropy_variant})
    foreach(_entropy_index RANGE ${_entropy_last})
        string(JSON _entropy_entry GET "${_entropy_description}" declarations ${_entropy_index})
        string(JSON _entropy_kind GET "${_entropy_entry}" kind)
        string(JSON _entropy_name GET "${_entropy_entry}" qualified)
        if(_entropy_kind STREQUAL record AND _entropy_name MATCHES "^Query(Owner|Default|Healthy|Unsatisfied|Requirement|Sfinae)$")
            string(JSON _entropy_facts GET "${_entropy_entry}" facts special_members)
            if(_entropy_name STREQUAL QueryOwner OR _entropy_name STREQUAL QueryDefault)
                string(JSON _entropy_resolution GET "${_entropy_facts}" default_constructor resolution)
                if(NOT _entropy_resolution STREQUAL failed)
                    message(FATAL_ERROR "Repeated extraction replaced ${_entropy_name}'s failed completion with ${_entropy_resolution}")
                endif()
            endif()
            if(_entropy_name STREQUAL QueryUnsatisfied OR _entropy_name STREQUAL QueryRequirement)
                string(JSON _entropy_resolution GET "${_entropy_facts}" default_constructor resolution)
                if(NOT _entropy_resolution STREQUAL missing_or_deleted)
                    message(FATAL_ERROR "A proven unsatisfied constraint became ${_entropy_resolution}")
                endif()
            endif()
            if(_entropy_name STREQUAL QuerySfinae)
                string(JSON _entropy_resolution GET "${_entropy_facts}" default_constructor resolution)
                if(NOT _entropy_resolution STREQUAL success)
                    message(FATAL_ERROR "A valid fallback constructor became ${_entropy_resolution}")
                endif()
            endif()
            string(SHA256 _entropy_identity_hash "${_entropy_name}:${_entropy_facts}")
            list(APPEND _entropy_query_facts_${_entropy_variant} "${_entropy_identity_hash}")
        endif()
    endforeach()
    list(LENGTH _entropy_query_facts_${_entropy_variant} _entropy_count)
    if(NOT _entropy_count EQUAL 6)
        message(FATAL_ERROR "Optional query order dropped an independent record")
    endif()
    list(SORT _entropy_query_facts_${_entropy_variant})
    string(REPLACE "using QueryFirst" "using QuerySwap" _entropy_query_source "${_entropy_query_source}")
    string(REPLACE "using QueryAgain" "using QueryFirst" _entropy_query_source "${_entropy_query_source}")
    string(REPLACE "using QuerySwap" "using QueryAgain" _entropy_query_source "${_entropy_query_source}")
    string(REPLACE "using QueryPrimed [[clang::annotate(\"sample::api\")]] = QueryPrimer<char>;" ""
        _entropy_query_source "${_entropy_query_source}")
    string(APPEND _entropy_query_source "using QueryPrimed [[clang::annotate(\"sample::api\")]] = QueryPrimer<char>;\n")
    string(REPLACE "struct [[clang::annotate(\"sample::api\")]] QueryHealthy { int value; };" ""
        _entropy_query_source "${_entropy_query_source}")
    string(PREPEND _entropy_query_source "struct [[clang::annotate(\"sample::api\")]] QueryHealthy { int value; };\n")
endforeach()
if(NOT "${_entropy_query_facts_original}" STREQUAL "${_entropy_query_facts_reordered}")
    message(FATAL_ERROR "Traversal order changed recorded completion facts")
endif()
message(STATUS "PASS durable completion: repeated aliases and traversal reordering preserve failed and successful query outcomes")

# Declaration identity is independent of body-statement coverage and parent-map construction time.
# Source facts and their projections must agree even when optional Sema work recovers from an error.
file(WRITE "${WORK_DIR}/DeclarationSnapshots.h" [=[
struct [[clang::annotate("sample::api")]] BodyShapes
{
    auto local() { return [] { struct Tag {}; return Tag{}; }; }
    auto range() { return [] { int values[2]{}; for (int value : values) { (void)value; } }; }
    auto predefined() { return [] { return __func__; }; }
    auto handled() { return [] { try { return 1; } catch (...) { return 0; } }; }
    auto located() { return [] { return __builtin_LINE(); }; }
    auto attributed() { return [] { [[likely]] if (true) return 1; return 0; }; }
};
template<class T, class F = decltype([] { return 1; })> struct DefaultClosure { T value; };
[[clang::annotate("sample::api")]] void defaultClosure(DefaultClosure<int>);
template<class T> struct ClosureHolder { decltype([] { return 1; }) value; };
using ClosureRoot [[clang::annotate("sample::api")]] = ClosureHolder<int>;
template<class T> struct FailedFact { static_assert(sizeof(T) == 0); using Type = int; static constexpr bool value = true; };
template<class T> struct FailedException { FailedException() noexcept(FailedFact<T>::value); };
using ExceptionRoot [[clang::annotate("sample::api")]] = FailedException<int>;
template<class T> struct FailedMember { template<class U=T, class=typename FailedFact<U>::Type> FailedMember(); };
struct [[clang::annotate("sample::api")]] FailedOwner { FailedMember<int> member; };
struct [[clang::annotate("sample::api")]] SnapshotHealthy { int value; };
[[clang::annotate("sample::api")]] void literalFacts(const char* bad="\xff", const char* text="\xc3\xa9",
    const char16_t* surrogate=u"\xd800", const char32_t* outside=U"\x110000", const char* embedded="a\0b");
]=])
file(WRITE "${WORK_DIR}/snapshot-headers.txt" "${WORK_DIR}/DeclarationSnapshots.h\n")
execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
    --header-list "${WORK_DIR}/snapshot-headers.txt" --source-root "${WORK_DIR}"
    --output-dir "${WORK_DIR}/snapshots" --name snapshots --select sample::api --describe-only
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Declaration snapshots failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()
file(READ "${WORK_DIR}/snapshots/snapshots.description.json" _entropy_description)
string(JSON _entropy_count LENGTH "${_entropy_description}" declarations)
math(EXPR _entropy_last "${_entropy_count} - 1")
set(_entropy_snapshot_checks 0)
foreach(_entropy_index RANGE ${_entropy_last})
    string(JSON _entropy_entry GET "${_entropy_description}" declarations ${_entropy_index})
    string(JSON _entropy_id GET "${_entropy_entry}" id)
    if(_entropy_id STREQUAL "record:FailedOwner")
        string(JSON _entropy_resolution GET "${_entropy_entry}" facts special_members default_constructor resolution)
        string(JSON _entropy_exists TYPE "${_entropy_entry}" facts special_members default_constructor exists)
        string(JSON _entropy_deleted TYPE "${_entropy_entry}" facts special_members default_constructor deleted)
        string(JSON _entropy_nothrow TYPE "${_entropy_entry}" facts special_members default_constructor noexcept)
        if(NOT _entropy_resolution STREQUAL failed OR NOT _entropy_exists STREQUAL NULL OR
           NOT _entropy_deleted STREQUAL NULL OR NOT _entropy_nothrow STREQUAL NULL)
            message(FATAL_ERROR "Recovered implicit-member flags were published as known facts")
        endif()
        foreach(_entropy_trait trivial trivially_copyable literal)
            string(JSON _entropy_trait_type TYPE "${_entropy_entry}" facts ${_entropy_trait})
            if(NOT _entropy_trait_type STREQUAL NULL)
                message(FATAL_ERROR "Failed completion published the derived ${_entropy_trait} trait")
            endif()
        endforeach()
        string(JSON _entropy_members LENGTH "${_entropy_entry}" constructors)
        if(_entropy_members GREATER 0)
            math(EXPR _entropy_member_last "${_entropy_members} - 1")
            foreach(_entropy_member RANGE ${_entropy_member_last})
                string(JSON _entropy_implicit GET "${_entropy_entry}" constructors ${_entropy_member} implicit)
                if(_entropy_implicit)
                    foreach(_entropy_trait deleted constexpr)
                        string(JSON _entropy_trait_type TYPE "${_entropy_entry}" constructors ${_entropy_member} ${_entropy_trait})
                        if(NOT _entropy_trait_type STREQUAL NULL)
                            message(FATAL_ERROR "Failed completion published an implicit constructor's ${_entropy_trait}")
                        endif()
                    endforeach()
                endif()
            endforeach()
        endif()
        math(EXPR _entropy_snapshot_checks "${_entropy_snapshot_checks} + 1")
    elseif(_entropy_id STREQUAL "record:FailedException<int>")
        string(JSON _entropy_constructor GET "${_entropy_entry}" constructors 0)
        string(JSON _entropy_dependent GET "${_entropy_constructor}" dependent)
        string(JSON _entropy_state GET "${_entropy_constructor}" semantic_state)
        string(JSON _entropy_nothrow TYPE "${_entropy_constructor}" noexcept nothrow)
        string(JSON _entropy_special TYPE "${_entropy_entry}" facts special_members default_constructor noexcept)
        if(_entropy_dependent OR NOT _entropy_state STREQUAL unavailable OR
           NOT _entropy_nothrow STREQUAL NULL OR NOT _entropy_special STREQUAL NULL)
            message(FATAL_ERROR "Callable and special-member projections disagreed after exception recovery")
        endif()
        math(EXPR _entropy_snapshot_checks "${_entropy_snapshot_checks} + 1")
    elseif(_entropy_id STREQUAL "record:SnapshotHealthy")
        string(JSON _entropy_resolution GET "${_entropy_entry}" facts special_members default_constructor resolution)
        if(NOT _entropy_resolution STREQUAL success)
            message(FATAL_ERROR "A failed optional query poisoned an independent declaration")
        endif()
        math(EXPR _entropy_snapshot_checks "${_entropy_snapshot_checks} + 1")
    elseif(_entropy_id MATCHES "^function:literalFacts")
        string(JSON _entropy_bad GET "${_entropy_entry}" params 0 default value code_units 0)
        string(JSON _entropy_bad_text TYPE "${_entropy_entry}" params 0 default value value)
        string(JSON _entropy_good GET "${_entropy_entry}" params 1 default value code_units 0)
        string(JSON _entropy_width GET "${_entropy_entry}" params 1 default value code_unit_width)
        if(NOT _entropy_bad EQUAL 255 OR NOT _entropy_bad_text STREQUAL NULL OR
           NOT _entropy_good EQUAL 195 OR NOT _entropy_width EQUAL 8)
            message(FATAL_ERROR "Literal code units were replaced by decoded presentation text")
        endif()
        string(JSON _entropy_surrogate GET "${_entropy_entry}" params 2 default value code_units 0)
        string(JSON _entropy_surrogate_text TYPE "${_entropy_entry}" params 2 default value value)
        string(JSON _entropy_outside GET "${_entropy_entry}" params 3 default value code_units 0)
        string(JSON _entropy_outside_text TYPE "${_entropy_entry}" params 3 default value value)
        string(JSON _entropy_embedded GET "${_entropy_entry}" params 4 default value code_units 1)
        string(JSON _entropy_embedded_count LENGTH "${_entropy_entry}" params 4 default value code_units)
        if(NOT _entropy_surrogate EQUAL 55296 OR NOT _entropy_surrogate_text STREQUAL NULL OR
           NOT _entropy_outside EQUAL 1114112 OR NOT _entropy_outside_text STREQUAL NULL OR
           NOT _entropy_embedded EQUAL 0 OR NOT _entropy_embedded_count EQUAL 3)
            message(FATAL_ERROR "Non-Unicode or embedded-NUL literal units were lost")
        endif()
        math(EXPR _entropy_snapshot_checks "${_entropy_snapshot_checks} + 1")
    endif()
endforeach()
if(NOT _entropy_snapshot_checks EQUAL 4)
    message(FATAL_ERROR "Declaration snapshot fixture lost an expected fact owner")
endif()
message(STATUS "PASS declaration snapshots: finite closure identities, durable failure outcomes and lossless literal units")

# Failed requirements retain their normalized declaration structure, never Clang's diagnostic prose.
foreach(_entropy_variant original renamed)
    if(_entropy_variant STREQUAL original)
        set(_entropy_type T)
        set(_entropy_parameter value)
    else()
        set(_entropy_type Renamed)
        set(_entropy_parameter renamed)
    endif()
    file(WRITE "${WORK_DIR}/RequirementIdentity.h"
        "template<class ${_entropy_type}> struct RequirementOwner {\n"
        "void type() noexcept(requires { typename ${_entropy_type}::Missing; });\n"
        "void expression() noexcept(requires(${_entropy_type} ${_entropy_parameter}) { ${_entropy_parameter}.missing(); });\n"
        "};\nusing RequirementRoot [[clang::annotate(\"sample::api\")]] = RequirementOwner<int>;\n")
    file(WRITE "${WORK_DIR}/requirement-headers.txt" "${WORK_DIR}/RequirementIdentity.h\n")
    execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
        --header-list "${WORK_DIR}/requirement-headers.txt" --source-root "${WORK_DIR}"
        --output-dir "${WORK_DIR}/requirement-${_entropy_variant}" --name requirement --select sample::api --describe-only
        TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Requirement identity failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()
    file(READ "${WORK_DIR}/requirement-${_entropy_variant}/requirement.description.json" _entropy_description)
    string(JSON _entropy_count LENGTH "${_entropy_description}" declarations)
    math(EXPR _entropy_last "${_entropy_count} - 1")
    set(_entropy_requirements_${_entropy_variant})
    foreach(_entropy_index RANGE ${_entropy_last})
        string(JSON _entropy_entry GET "${_entropy_description}" declarations ${_entropy_index})
        string(JSON _entropy_id GET "${_entropy_entry}" id)
        if(_entropy_id STREQUAL "record:RequirementOwner<int>")
            foreach(_entropy_method RANGE 1)
                string(JSON _entropy_identity GET "${_entropy_entry}" methods ${_entropy_method} noexcept identity)
                list(APPEND _entropy_requirements_${_entropy_variant} "${_entropy_identity}")
            endforeach()
        endif()
    endforeach()
    if("${_entropy_requirements_${_entropy_variant}}" STREQUAL "")
        message(FATAL_ERROR "Requirement identity fixture lost its concrete declaration")
    endif()
endforeach()
if(NOT "${_entropy_requirements_original}" STREQUAL "${_entropy_requirements_renamed}")
    message(FATAL_ERROR "Parameter renaming changed failed requirement identities")
endif()
message(STATUS "PASS requirement identities: type and expression substitution failures ignore parameter spelling")

# Initializer-list wrappers carry the declared type and ordered child expression for every constant site.
file(WRITE "${WORK_DIR}/InitializerIdentity.h" [=[
#include <initializer_list>
struct [[clang::annotate("sample::api")]] InitializerDefaults
{
    std::initializer_list<int> first = {1, 2};
    std::initializer_list<int> reversed = {2, 1};
};
[[clang::annotate("sample::api")]] void initializerArgument(std::initializer_list<int> values = {1, 2});
[[clang::annotate("sample::api")]] inline const std::initializer_list<int> initializerVariable = {1, 2};
]=])
file(WRITE "${WORK_DIR}/initializer-headers.txt" "${WORK_DIR}/InitializerIdentity.h\n")
execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
    --header-list "${WORK_DIR}/initializer-headers.txt" --source-root "${WORK_DIR}"
    --output-dir "${WORK_DIR}/initializer-identity" --name initializer --select sample::api --describe-only
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Initializer identity failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()
file(READ "${WORK_DIR}/initializer-identity/initializer.description.json" _entropy_description)
string(JSON _entropy_count LENGTH "${_entropy_description}" declarations)
math(EXPR _entropy_last "${_entropy_count} - 1")
set(_entropy_initializer_checks 0)
foreach(_entropy_index RANGE ${_entropy_last})
    string(JSON _entropy_entry GET "${_entropy_description}" declarations ${_entropy_index})
    string(JSON _entropy_id GET "${_entropy_entry}" id)
    unset(_entropy_initializer_identity)
    if(_entropy_id STREQUAL "record:InitializerDefaults")
        string(JSON _entropy_initializer_identity GET "${_entropy_entry}" fields 0 default identity)
        string(JSON _entropy_reversed_identity GET "${_entropy_entry}" fields 1 default identity)
        if(_entropy_initializer_identity STREQUAL _entropy_reversed_identity)
            message(FATAL_ERROR "Initializer identity lost element ordering")
        endif()
    elseif(_entropy_id MATCHES "^function:initializerArgument")
        string(JSON _entropy_initializer_identity GET "${_entropy_entry}" params 0 default identity)
    elseif(_entropy_id STREQUAL "variable:initializerVariable")
        string(JSON _entropy_initializer_identity GET "${_entropy_entry}" value identity)
    endif()
    if(DEFINED _entropy_initializer_identity)
        if(NOT _entropy_initializer_identity MATCHES "CXXStdInitializerListExpr")
            message(FATAL_ERROR "Initializer constant lost its typed structural wrapper")
        endif()
        math(EXPR _entropy_initializer_checks "${_entropy_initializer_checks} + 1")
    endif()
endforeach()
if(NOT _entropy_initializer_checks EQUAL 3)
    message(FATAL_ERROR "Initializer identity fixture lost a member, parameter or variable constant")
endif()
message(STATUS "PASS initializer identities: member, parameter and variable defaults retain ordered structural children")

# Every specialization is snapshotted before another record can query and recover its exception types.
foreach(_entropy_variant isolated reader_first reader_last)
    set(_entropy_reader "struct [[clang::annotate(\"sample::api\")]] ExceptionReader { RecoveredException<int> member; };\n")
    set(_entropy_root "using ExceptionRoot [[clang::annotate(\"sample::api\")]] = RecoveredException<int>;\n")
    if(_entropy_variant STREQUAL isolated)
        set(_entropy_reader "")
    elseif(_entropy_variant STREQUAL reader_last)
        string(PREPEND _entropy_reader "${_entropy_root}")
        set(_entropy_root "")
    endif()
    file(WRITE "${WORK_DIR}/RecoveredExceptions.h"
        "template<class T> struct RecoveredException { RecoveredException() noexcept(T::value); void touch() noexcept(T::value); int value; };\n"
        "${_entropy_reader}${_entropy_root}")
    file(WRITE "${WORK_DIR}/recovered-exceptions.txt" "${WORK_DIR}/RecoveredExceptions.h\n")
    execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
        --header-list "${WORK_DIR}/recovered-exceptions.txt" --source-root "${WORK_DIR}"
        --output-dir "${WORK_DIR}/recovered-${_entropy_variant}" --name recovered --select sample::api --describe-only
        TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Independent exception reader failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()
    file(READ "${WORK_DIR}/recovered-${_entropy_variant}/recovered.description.json" _entropy_description)
    string(JSON _entropy_count LENGTH "${_entropy_description}" declarations)
    math(EXPR _entropy_last "${_entropy_count} - 1")
    set(_entropy_recovered_checks 0)
    foreach(_entropy_index RANGE ${_entropy_last})
        string(JSON _entropy_entry GET "${_entropy_description}" declarations ${_entropy_index})
        string(JSON _entropy_id GET "${_entropy_entry}" id)
        if(NOT _entropy_id STREQUAL "record:RecoveredException<int>")
            continue()
        endif()
        foreach(_entropy_group constructors methods)
            string(JSON _entropy_members LENGTH "${_entropy_entry}" ${_entropy_group})
            math(EXPR _entropy_member_last "${_entropy_members} - 1")
            foreach(_entropy_member RANGE ${_entropy_member_last})
                string(JSON _entropy_callable GET "${_entropy_entry}" ${_entropy_group} ${_entropy_member})
                string(JSON _entropy_callable_id GET "${_entropy_callable}" id)
                if(_entropy_callable_id STREQUAL "constructor:RecoveredException<int>::RecoveredException()" OR
                   _entropy_callable_id STREQUAL "method:RecoveredException<int>::touch()")
                    string(JSON _entropy_state GET "${_entropy_callable}" semantic_state)
                    string(JSON _entropy_nothrow TYPE "${_entropy_callable}" noexcept nothrow)
                    if(NOT _entropy_state STREQUAL unavailable OR NOT _entropy_nothrow STREQUAL NULL)
                        message(FATAL_ERROR "${_entropy_variant} published recovered exception facts for ${_entropy_callable_id}")
                    endif()
                    math(EXPR _entropy_recovered_checks "${_entropy_recovered_checks} + 1")
                endif()
            endforeach()
        endforeach()
    endforeach()
    if(NOT _entropy_recovered_checks EQUAL 2)
        message(FATAL_ERROR "Independent exception reader lost its constructor or method")
    endif()
endforeach()
message(STATUS "PASS exception snapshots: independent readers and declaration order preserve unavailable facts")

# Closure occurrences belong to their defining declarations, including aliases and instantiated fields.
foreach(_entropy_variant original inserted)
    set(_entropy_other "")
    if(_entropy_variant STREQUAL inserted)
        set(_entropy_other "decltype([] { return 1.0; }) other;")
    endif()
    file(WRITE "${WORK_DIR}/ClosureOwners.h"
        "using AliasOne = decltype([] { return 1; });\n"
        "using AliasTwo = decltype([] { return 1; });\n"
        "typedef decltype([] { return 1; }) TypedefOne;\n"
        "typedef decltype([] { return 1; }) TypedefTwo;\n"
        "template<class T> using AliasFamily = decltype([] { return 1; });\n"
        "template<class T, class F=decltype([] { return 1; })> struct DefaultOne {};\n"
        "template<class T, class F=decltype([] { return 1; })> struct DefaultTwo {};\n"
        "template<class T, auto F=[] { return 1; }> struct ValueDefaultOne {};\n"
        "template<class T, auto F=[] { return 1; }> struct ValueDefaultTwo {};\n"
        "struct ClosureMemberOwner {};\n"
        "template<class T, class F=decltype([] { return 1; })> using MemberClosure = F ClosureMemberOwner::*;\n"
        "template<class T, class F=decltype([] { return 1; })> using MemberClassClosure = int F::*;\n"
        "template<class T, class F=decltype([] { return 1; })> using AtomicClosure = _Atomic(F);\n"
        "[[clang::annotate(\"sample::api\")]] void aliasClosures(AliasOne, AliasTwo, TypedefOne, TypedefTwo, AliasFamily<int>, AliasFamily<char>, AliasFamily<int>, DefaultOne<int>, DefaultTwo<int>, ValueDefaultOne<int>, ValueDefaultTwo<int>, MemberClosure<int>, MemberClosure<char>, MemberClosure<int>, MemberClassClosure<int>, MemberClassClosure<char>, AtomicClosure<int>*, AtomicClosure<char>*);\n"
        "template<class T> struct ClosureFields { ${_entropy_other} decltype([] { return 1; }) value; };\n"
        "using ClosureFieldsRoot [[clang::annotate(\"sample::api\")]] = ClosureFields<int>;\n"
        "template<class T, class U=T> using CopiedArgument = U*;\n"
        "[[clang::annotate(\"sample::api\")]] void ordinaryAliasDefault(CopiedArgument<int>);\n")
    file(WRITE "${WORK_DIR}/closure-owners.txt" "${WORK_DIR}/ClosureOwners.h\n")
    execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
        --header-list "${WORK_DIR}/closure-owners.txt" --source-root "${WORK_DIR}"
        --output-dir "${WORK_DIR}/closure-owners-${_entropy_variant}" --name owners --select sample::api --describe-only
        TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Closure owner indexing failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()
    file(READ "${WORK_DIR}/closure-owners-${_entropy_variant}/owners.description.json" _entropy_description)
    string(JSON _entropy_count LENGTH "${_entropy_description}" declarations)
    math(EXPR _entropy_last "${_entropy_count} - 1")
    set(_entropy_closure_checks 0)
    foreach(_entropy_index RANGE ${_entropy_last})
        string(JSON _entropy_entry GET "${_entropy_description}" declarations ${_entropy_index})
        string(JSON _entropy_id GET "${_entropy_entry}" id)
        if(_entropy_id STREQUAL "record:ClosureFields<int>")
            string(JSON _entropy_fields LENGTH "${_entropy_entry}" fields)
            math(EXPR _entropy_field_last "${_entropy_fields} - 1")
            foreach(_entropy_field RANGE ${_entropy_field_last})
                string(JSON _entropy_name GET "${_entropy_entry}" fields ${_entropy_field} name)
                if(_entropy_name STREQUAL value)
                    string(JSON _entropy_field_identity_${_entropy_variant} GET "${_entropy_entry}" fields ${_entropy_field} type canonical_identity)
                    math(EXPR _entropy_closure_checks "${_entropy_closure_checks} + 1")
                endif()
            endforeach()
        elseif(_entropy_id MATCHES "^function:aliasClosures")
            set(_entropy_alias_identity_${_entropy_variant} "${_entropy_id}")
            foreach(_entropy_parameter IN ITEMS 11 14)
                string(JSON _entropy_argument_state GET "${_entropy_entry}" params ${_entropy_parameter} type argument_state)
                if(NOT _entropy_argument_state STREQUAL known)
                    message(FATAL_ERROR "Alias completion lost the compiler's actual substituted type binding")
                endif()
                if(_entropy_argument_state STREQUAL known)
                    string(JSON _entropy_argument_kind GET "${_entropy_entry}" params ${_entropy_parameter} type args 1 kind)
                    string(JSON _entropy_argument_defaulted GET "${_entropy_entry}" params ${_entropy_parameter} type args 1 defaulted)
                    string(JSON _entropy_argument_identity GET "${_entropy_entry}" params ${_entropy_parameter} type args 1 type canonical_identity)
                    if(_entropy_parameter EQUAL 11)
                        string(JSON _entropy_target_identity GET "${_entropy_entry}" params ${_entropy_parameter} type target pointee canonical_identity)
                    else()
                        string(JSON _entropy_target_identity GET "${_entropy_entry}" params ${_entropy_parameter} type target class canonical_identity)
                    endif()
                    if(NOT _entropy_argument_kind STREQUAL type OR NOT _entropy_argument_defaulted OR
                       NOT _entropy_argument_identity STREQUAL _entropy_target_identity)
                        message(FATAL_ERROR "Optional alias completion invented a different default closure from its actual target")
                    endif()
                endif()
            endforeach()
            math(EXPR _entropy_closure_checks "${_entropy_closure_checks} + 1")
        elseif(_entropy_id MATCHES "^function:ordinaryAliasDefault")
            string(JSON _entropy_argument_kind GET "${_entropy_entry}" params 0 type args 1 kind)
            string(JSON _entropy_argument_defaulted GET "${_entropy_entry}" params 0 type args 1 defaulted)
            string(JSON _entropy_argument_identity GET "${_entropy_entry}" params 0 type args 1 type canonical_identity)
            if(NOT _entropy_argument_kind STREQUAL type OR NOT _entropy_argument_defaulted OR
               NOT _entropy_argument_identity STREQUAL int)
                message(FATAL_ERROR "An actual defaulted alias type argument became a null value")
            endif()
            math(EXPR _entropy_closure_checks "${_entropy_closure_checks} + 1")
        endif()
    endforeach()
    if(NOT _entropy_closure_checks EQUAL 3)
        message(FATAL_ERROR "Closure owner fixture lost an alias callable or instantiated field")
    endif()
endforeach()
if(NOT "${_entropy_field_identity_original}" STREQUAL "${_entropy_field_identity_inserted}" OR
   NOT "${_entropy_alias_identity_original}" STREQUAL "${_entropy_alias_identity_inserted}")
    message(FATAL_ERROR "A different closure shape renumbered an existing closure")
endif()
message(STATUS "PASS closure owners: aliases, typedefs and specialization fields retain structural occurrence identities")

file(WRITE "${WORK_DIR}/BlockClosures.h" [=[
template<class T, class F=decltype([] { return 1; })> using BlockClosure = F (^)(void);
[[clang::annotate("sample::api")]] void blockClosures(BlockClosure<int>, BlockClosure<char>, BlockClosure<int>);
]=])
file(WRITE "${WORK_DIR}/block-closures.txt" "${WORK_DIR}/BlockClosures.h\n")
file(WRITE "${WORK_DIR}/block-closures.rsp" "-std=c++20\n-fblocks\n")
execute_process(COMMAND "${TOOL}" --response-file "${WORK_DIR}/block-closures.rsp"
    --header-list "${WORK_DIR}/block-closures.txt" --source-root "${WORK_DIR}"
    --output-dir "${WORK_DIR}/block-closures" --name blocks --select sample::api --describe-only
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Block pointer closure owners failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()
message(STATUS "PASS closure type traversal: compiler type wrappers retain substituted closure owners")

file(WRITE "${WORK_DIR}/FunctionClosures.h" [=[
template<class T, auto Fn=+[] { return 1; }> using FunctionClosure = decltype(Fn);
template<class T, auto Fn=+[] { return 1; }> struct FunctionClosureValue {};
template<class T, auto Fn=[] { struct Local { static int f() { return 1; } }; return &Local::f; }()>
using LocalFunctionClosure = decltype(Fn);
template<class T, class F=decltype([] { struct Local {}; return Local{}; }())> using LocalTypeClosure = F*;
template<class T, class F=decltype([] { enum Local { One }; return Local{}; }())> using LocalEnumClosure = F*;
[[clang::annotate("sample::api")]] void functionClosures(FunctionClosure<int>, FunctionClosure<char>,
    FunctionClosureValue<int>, FunctionClosureValue<char>, LocalFunctionClosure<int>, LocalFunctionClosure<char>,
    LocalTypeClosure<int>, LocalTypeClosure<char>, LocalEnumClosure<int>, LocalEnumClosure<char>);
]=])
file(WRITE "${WORK_DIR}/function-closures.txt" "${WORK_DIR}/FunctionClosures.h\n")
execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
    --header-list "${WORK_DIR}/function-closures.txt" --source-root "${WORK_DIR}"
    --output-dir "${WORK_DIR}/function-closures" --name functions --select sample::api --describe-only
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Function-valued closure owners failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()
file(READ "${WORK_DIR}/function-closures/functions.description.json" _entropy_description)
string(JSON _entropy_count LENGTH "${_entropy_description}" declarations)
math(EXPR _entropy_last "${_entropy_count} - 1")
set(_entropy_function_checks 0)
foreach(_entropy_index RANGE ${_entropy_last})
    string(JSON _entropy_entry GET "${_entropy_description}" declarations ${_entropy_index})
    string(JSON _entropy_name GET "${_entropy_entry}" name)
    if(NOT _entropy_name STREQUAL functionClosures)
        continue()
    endif()
    foreach(_entropy_parameter IN ITEMS 0 1 4 5)
        string(JSON _entropy_state GET "${_entropy_entry}" params ${_entropy_parameter} type argument_state)
        string(JSON _entropy_arguments LENGTH "${_entropy_entry}" params ${_entropy_parameter} type args)
        if(NOT _entropy_state STREQUAL unavailable OR NOT _entropy_arguments EQUAL 1)
            message(FATAL_ERROR "Erased alias closure defaults must not publish unrelated reconstructed declarations")
        endif()
    endforeach()
    foreach(_entropy_parameter IN ITEMS 2 3)
        string(JSON _entropy_argument GET "${_entropy_entry}" params ${_entropy_parameter} type args 1)
        string(JSON _entropy_defaulted GET "${_entropy_argument}" defaulted)
        string(JSON _entropy_state GET "${_entropy_argument}" value_state)
        string(JSON _entropy_method_${_entropy_parameter} GET "${_entropy_argument}" value value id)
        if(NOT _entropy_defaulted OR NOT _entropy_state STREQUAL known OR
           NOT _entropy_method_${_entropy_parameter} MATCHES "^method:\\(lambda ")
            message(FATAL_ERROR "Class closure defaults lost their original declaration identity")
        endif()
    endforeach()
    if(_entropy_method_2 STREQUAL _entropy_method_3)
        message(FATAL_ERROR "Distinct class closure defaults share a cached structural skeleton identity")
    endif()
    math(EXPR _entropy_function_checks "${_entropy_function_checks} + 1")
endforeach()
if(NOT _entropy_function_checks EQUAL 1)
    message(FATAL_ERROR "Function-valued closure provenance fixture was not inspected")
endif()
message(STATUS "PASS closure value traversal: function-valued defaults retain declaration provenance")

# JSON presentation escapes undecodable source bytes without interpreting a legacy codepage.
# Literal facts remain Clang's exact code units; explicitly UTF-8 literals have their own encoding.
string(ASCII 233 _entropy_source_byte)
string(ASCII 195 169 _entropy_unicode)
file(WRITE "${WORK_DIR}/SourcePresentation.h"
    "/// valid=${_entropy_unicode} invalid=${_entropy_source_byte}\n"
    "[[clang::annotate(\"sample::api\")]] void rawSource(const char* value=\"${_entropy_source_byte}\");\n"
    "/// valid=${_entropy_unicode}\n"
    "[[clang::annotate(\"sample::api\")]] void unicodeSource(const char8_t* value=u8\"${_entropy_unicode}\");\n"
    "[[clang::annotate(\"sample::api\")]] void escapedSource(const char* value=\"\\xE9\");\n")
file(WRITE "${WORK_DIR}/source-presentation.txt" "${WORK_DIR}/SourcePresentation.h\n")
execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
    --header-list "${WORK_DIR}/source-presentation.txt" --source-root "${WORK_DIR}"
    --output-dir "${WORK_DIR}/source-presentation" --name presentation --select sample::api --describe-only
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Source presentation failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()
if(NOT "${_entropy_output}${_entropy_error}" MATCHES "displayed as hexadecimal byte escapes")
    message(FATAL_ERROR "Escaping undecodable presentation bytes lost its diagnostic")
endif()
file(READ "${WORK_DIR}/source-presentation/presentation.description.json" _entropy_description)
string(JSON _entropy_count LENGTH "${_entropy_description}" declarations)
math(EXPR _entropy_last "${_entropy_count} - 1")
set(_entropy_presentation_checks 0)
foreach(_entropy_index RANGE ${_entropy_last})
    string(JSON _entropy_entry GET "${_entropy_description}" declarations ${_entropy_index})
    string(JSON _entropy_name GET "${_entropy_entry}" name)
    if(_entropy_name STREQUAL rawSource)
        string(JSON _entropy_brief GET "${_entropy_entry}" doc brief)
        string(JSON _entropy_byte GET "${_entropy_entry}" params 0 default value code_units 0)
        string(JSON _entropy_encoding GET "${_entropy_entry}" params 0 default value encoding)
        string(JSON _entropy_value TYPE "${_entropy_entry}" params 0 default value value)
        string(JSON _entropy_raw_identity GET "${_entropy_entry}" params 0 default identity)
        if(NOT _entropy_brief STREQUAL "valid=${_entropy_unicode} invalid=\\xE9" OR
           NOT _entropy_byte EQUAL 233 OR NOT _entropy_encoding STREQUAL ordinary OR NOT _entropy_value STREQUAL NULL)
            message(FATAL_ERROR "Undecodable source presentation changed literal facts or inferred a codepage")
        endif()
        math(EXPR _entropy_presentation_checks "${_entropy_presentation_checks} + 1")
    elseif(_entropy_name STREQUAL unicodeSource)
        string(JSON _entropy_brief GET "${_entropy_entry}" doc brief)
        string(JSON _entropy_encoding GET "${_entropy_entry}" params 0 default value encoding)
        string(JSON _entropy_first GET "${_entropy_entry}" params 0 default value code_units 0)
        string(JSON _entropy_second GET "${_entropy_entry}" params 0 default value code_units 1)
        if(NOT _entropy_brief STREQUAL "valid=${_entropy_unicode}" OR NOT _entropy_encoding STREQUAL utf8 OR
           NOT _entropy_first EQUAL 195 OR NOT _entropy_second EQUAL 169)
            message(FATAL_ERROR "Valid Unicode presentation or explicitly UTF-8 literal units changed")
        endif()
        math(EXPR _entropy_presentation_checks "${_entropy_presentation_checks} + 1")
    elseif(_entropy_name STREQUAL escapedSource)
        string(JSON _entropy_escaped_identity GET "${_entropy_entry}" params 0 default identity)
        math(EXPR _entropy_presentation_checks "${_entropy_presentation_checks} + 1")
    endif()
endforeach()
if(NOT _entropy_presentation_checks EQUAL 3 OR
   NOT "${_entropy_raw_identity}" STREQUAL "${_entropy_escaped_identity}")
    message(FATAL_ERROR "Source byte presentation changed semantic identity or lost a declaration")
endif()
file(SHA256 "${WORK_DIR}/source-presentation/presentation.description.json" _entropy_presentation_before)
execute_process(COMMAND "${TOOL}" --description "${WORK_DIR}/source-presentation/presentation.description.json"
    --output-dir "${WORK_DIR}/source-presentation-replay" --name presentation
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
file(SHA256 "${WORK_DIR}/source-presentation/presentation.description.json" _entropy_presentation_after)
if(NOT "${_entropy_result}" STREQUAL "0" OR NOT _entropy_presentation_before STREQUAL _entropy_presentation_after)
    message(FATAL_ERROR "Source presentation failed description replay (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()
message(STATUS "PASS source presentation: byte escapes, valid Unicode and exact literal units survive description replay")

# The same declarations must not depend on whether parsing or an optional query completed them first.
file(WRITE "${WORK_DIR}/lifecycle-headers.txt" "${_entropy_fixture}/CompletionLifecycle.h\n")
foreach(_entropy_variant IN ITEMS cold warm reverse)
    set(_entropy_variant_flags "-std=c++20\n")
    if(_entropy_variant STREQUAL warm)
        string(APPEND _entropy_variant_flags "-DLIFECYCLE_WARM\n")
    elseif(_entropy_variant STREQUAL reverse)
        string(APPEND _entropy_variant_flags "-DLIFECYCLE_REVERSE\n")
    endif()
    file(WRITE "${WORK_DIR}/lifecycle-${_entropy_variant}.rsp" "${_entropy_variant_flags}")
    execute_process(COMMAND "${TOOL}" --response-file "${WORK_DIR}/lifecycle-${_entropy_variant}.rsp"
        --header-list "${WORK_DIR}/lifecycle-headers.txt" --source-root "${_entropy_fixture}"
        --output-dir "${WORK_DIR}/lifecycle-${_entropy_variant}" --name lifecycle --select sample::api --describe-only
        TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Completion lifecycle ${_entropy_variant} failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()
    file(READ "${WORK_DIR}/lifecycle-${_entropy_variant}/lifecycle.description.json" _entropy_description)
    string(JSON _entropy_count LENGTH "${_entropy_description}" declarations)
    math(EXPR _entropy_last "${_entropy_count} - 1")
    set(_entropy_lifecycle_checks 0)
    set(_entropy_friend_ids)
    foreach(_entropy_index RANGE ${_entropy_last})
        string(JSON _entropy_entry GET "${_entropy_description}" declarations ${_entropy_index})
        string(JSON _entropy_id GET "${_entropy_entry}" id)
        if(_entropy_id STREQUAL "record:lifecycle::Closures<int>")
            foreach(_entropy_field RANGE 0 1)
                string(JSON _entropy_identity GET "${_entropy_entry}" fields ${_entropy_field} type canonical_identity)
                set(_entropy_identity_${_entropy_variant}_${_entropy_field} "${_entropy_identity}")
            endforeach()
            if(_entropy_identity_${_entropy_variant}_0 STREQUAL _entropy_identity_${_entropy_variant}_1)
                message(FATAL_ERROR "Distinct closure fields share an identity in ${_entropy_variant}")
            endif()
            math(EXPR _entropy_lifecycle_checks "${_entropy_lifecycle_checks} + 1")
        elseif(_entropy_id STREQUAL "record:lifecycle::Defaults<long long>")
            string(JSON _entropy_methods LENGTH "${_entropy_entry}" methods)
            math(EXPR _entropy_method_last "${_entropy_methods} - 1")
            foreach(_entropy_method RANGE ${_entropy_method_last})
                string(JSON _entropy_name GET "${_entropy_entry}" methods ${_entropy_method} name)
                if(_entropy_name STREQUAL apply)
                    string(JSON _entropy_default_${_entropy_variant} GET "${_entropy_entry}" methods ${_entropy_method} params 0 default)
                    _entropy_fact_equal("${_entropy_default_${_entropy_variant}}" 8 value value)
                    _entropy_fact_equal("${_entropy_entry}" ON methods ${_entropy_method} params 0 default_nothrow)
                    math(EXPR _entropy_lifecycle_checks "${_entropy_lifecycle_checks} + 1")
                endif()
            endforeach()
        elseif(_entropy_id MATCHES "^function:lifecycle::use\\(")
            string(SHA256 _entropy_friend_identity "${_entropy_id}")
            list(APPEND _entropy_friend_ids "${_entropy_friend_identity}")
        elseif(_entropy_id MATCHES "^record:lifecycle::(First|Second|Derived|Nested|Array|InitializerDependency<int>|UnionInitialized)$")
            _entropy_fact_equal("${_entropy_entry}" failed facts special_members default_constructor resolution)
            string(JSON _entropy_noexcept TYPE "${_entropy_entry}" facts special_members default_constructor noexcept)
            if(NOT _entropy_noexcept STREQUAL NULL)
                message(FATAL_ERROR "Recovered ${_entropy_id} constructor was published as a known exception fact")
            endif()
            # An unavailable default operation must not poison independent copy operations.
            _entropy_fact_equal("${_entropy_entry}" success facts special_members copy_constructor resolution)
            _entropy_fact_equal("${_entropy_entry}" ON facts special_members copy_constructor noexcept)
            string(JSON _entropy_constructors LENGTH "${_entropy_entry}" constructors)
            math(EXPR _entropy_constructor_last "${_entropy_constructors} - 1")
            foreach(_entropy_constructor RANGE ${_entropy_constructor_last})
                string(JSON _entropy_parameters LENGTH "${_entropy_entry}" constructors ${_entropy_constructor} params)
                if(_entropy_parameters EQUAL 0)
                    _entropy_fact_equal("${_entropy_entry}" unavailable constructors ${_entropy_constructor} semantic_state)
                endif()
            endforeach()
            math(EXPR _entropy_lifecycle_checks "${_entropy_lifecycle_checks} + 1")
        elseif(_entropy_id MATCHES "^record:lifecycle::Initializer(Trigger|Noexcept|Noexcept2)<int>$")
            _entropy_fact_equal("${_entropy_entry}" failed facts special_members default_constructor resolution)
            string(JSON _entropy_default_type TYPE "${_entropy_entry}" fields 0 default value)
            string(JSON _entropy_default_identity ERROR_VARIABLE _entropy_default_identity_error
                GET "${_entropy_entry}" fields 0 default identity)
            if(NOT _entropy_default_type STREQUAL NULL OR NOT _entropy_default_identity_error)
                message(FATAL_ERROR "Recovered ${_entropy_id} initializer published a value or structural identity")
            endif()
            math(EXPR _entropy_lifecycle_checks "${_entropy_lifecycle_checks} + 1")
        elseif(_entropy_id MATCHES "^record:lifecycle::(Initialized|Explicit|UnionKnown)$")
            _entropy_fact_equal("${_entropy_entry}" success facts special_members default_constructor resolution)
            if(_entropy_id STREQUAL "record:lifecycle::Initialized")
                _entropy_fact_equal("${_entropy_entry}" ON facts special_members default_constructor noexcept)
            else()
                _entropy_fact_equal("${_entropy_entry}" OFF facts special_members default_constructor noexcept)
            endif()
            math(EXPR _entropy_lifecycle_checks "${_entropy_lifecycle_checks} + 1")
        elseif(_entropy_id MATCHES "^record:lifecycle::Comparison(First|Second)$")
            string(JSON _entropy_methods LENGTH "${_entropy_entry}" methods)
            math(EXPR _entropy_method_last "${_entropy_methods} - 1")
            foreach(_entropy_method RANGE ${_entropy_method_last})
                string(JSON _entropy_name GET "${_entropy_entry}" methods ${_entropy_method} name)
                if(_entropy_name STREQUAL "operator==")
                    _entropy_fact_equal("${_entropy_entry}" unavailable methods ${_entropy_method} semantic_state)
                    math(EXPR _entropy_lifecycle_checks "${_entropy_lifecycle_checks} + 1")
                endif()
            endforeach()
        endif()
    endforeach()
    list(LENGTH _entropy_friend_ids _entropy_friend_count)
    list(REMOVE_DUPLICATES _entropy_friend_ids)
    list(LENGTH _entropy_friend_ids _entropy_distinct_friend_count)
    if(NOT _entropy_friend_count EQUAL 3 OR NOT _entropy_distinct_friend_count EQUAL 3 OR
       NOT _entropy_lifecycle_checks EQUAL 17)
        message(FATAL_ERROR "Completion lifecycle coverage missing: friends=${_entropy_friend_count}, checks=${_entropy_lifecycle_checks}")
    endif()
    list(SORT _entropy_friend_ids)
    set(_entropy_friends_${_entropy_variant} "${_entropy_friend_ids}")
endforeach()
foreach(_entropy_variant IN ITEMS warm reverse)
    if(NOT "${_entropy_identity_cold_0}" STREQUAL "${_entropy_identity_${_entropy_variant}_0}" OR
       NOT "${_entropy_identity_cold_1}" STREQUAL "${_entropy_identity_${_entropy_variant}_1}" OR
       NOT "${_entropy_default_cold}" STREQUAL "${_entropy_default_${_entropy_variant}}" OR
       NOT "${_entropy_friends_cold}" STREQUAL "${_entropy_friends_${_entropy_variant}}")
        message(FATAL_ERROR "Compiler demand order changed a closure identity or concrete default (${_entropy_variant})")
    endif()
endforeach()
message(STATUS "PASS completion lifecycle: direct/indirect identities, hidden friends, concrete defaults and dependency availability are order independent")

file(WRITE "${WORK_DIR}/authority-headers.txt" "${_entropy_fixture}/CompletionAuthority.h\n")
foreach(_entropy_variant IN ITEMS cold warm reverse)
    set(_entropy_variant_flags "-std=c++20\n")
    if(_entropy_variant STREQUAL warm)
        string(APPEND _entropy_variant_flags "-DAUTHORITY_WARM\n")
    elseif(_entropy_variant STREQUAL reverse)
        string(APPEND _entropy_variant_flags "-DAUTHORITY_REVERSE\n")
    endif()
    file(WRITE "${WORK_DIR}/authority-${_entropy_variant}.rsp" "${_entropy_variant_flags}")
    execute_process(COMMAND "${TOOL}" --response-file "${WORK_DIR}/authority-${_entropy_variant}.rsp"
        --header-list "${WORK_DIR}/authority-headers.txt" --source-root "${_entropy_fixture}"
        --output-dir "${WORK_DIR}/authority-${_entropy_variant}" --name authority --select sample::api --describe-only
        TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "Compiler authority ${_entropy_variant} failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()
    file(READ "${WORK_DIR}/authority-${_entropy_variant}/authority.description.json" _entropy_description)
    string(JSON _entropy_declarations GET "${_entropy_description}" declarations)
    string(JSON _entropy_length LENGTH "${_entropy_declarations}")
    math(EXPR _entropy_end "${_entropy_length} - 1")
    set(_entropy_checks 0)
    set(_entropy_closures)
    set(_entropy_alias_closures)
    set(_entropy_function_closures)
    set(_entropy_body_closures)
    set(_entropy_return_closures)
    set(_entropy_nested_closures)
    foreach(_entropy_index RANGE ${_entropy_end})
        string(JSON _entropy_entry GET "${_entropy_declarations}" ${_entropy_index})
        string(JSON _entropy_id GET "${_entropy_entry}" id)
        if(_entropy_id MATCHES "^record:authority::(First|Second)$")
            string(JSON _entropy_closure GET "${_entropy_entry}" fields 0 type canonical_identity)
            string(SHA256 _entropy_closure "${_entropy_closure}")
            list(APPEND _entropy_closures "${_entropy_closure}")
            math(EXPR _entropy_checks "${_entropy_checks} + 1")
        elseif(_entropy_id MATCHES "^function:authority::alias(First|Second)\\(")
            string(JSON _entropy_closure GET "${_entropy_entry}" params 0 type canonical_identity)
            string(SHA256 _entropy_closure "${_entropy_closure}")
            list(APPEND _entropy_alias_closures "${_entropy_closure}")
            math(EXPR _entropy_checks "${_entropy_checks} + 1")
        elseif(_entropy_id MATCHES "^function:authority::function(First|Second)\\(")
            string(JSON _entropy_closure GET "${_entropy_entry}" params 0 type canonical_identity)
            string(SHA256 _entropy_closure "${_entropy_closure}")
            list(APPEND _entropy_function_closures "${_entropy_closure}")
            math(EXPR _entropy_checks "${_entropy_checks} + 1")
        elseif(_entropy_id MATCHES "^function:authority::body(First|Second)\\(")
            string(JSON _entropy_count LENGTH "${_entropy_entry}" params)
            math(EXPR _entropy_last "${_entropy_count} - 1")
            foreach(_entropy_parameter RANGE ${_entropy_last})
                string(JSON _entropy_closure GET "${_entropy_entry}" params ${_entropy_parameter} type canonical_identity)
                string(SHA256 _entropy_closure "${_entropy_closure}")
                list(APPEND _entropy_body_closures "${_entropy_closure}")
                math(EXPR _entropy_checks "${_entropy_checks} + 1")
            endforeach()
        elseif(_entropy_id MATCHES "^function:authority::return(First|Second)\\(")
            string(JSON _entropy_closure GET "${_entropy_entry}" params 0 type canonical_identity)
            string(SHA256 _entropy_closure "${_entropy_closure}")
            list(APPEND _entropy_return_closures "${_entropy_closure}")
            math(EXPR _entropy_checks "${_entropy_checks} + 1")
        elseif(_entropy_id MATCHES "^record:authority::NestedOwner<(int|long)>$")
            string(JSON _entropy_first GET "${_entropy_entry}" fields 0 type canonical_identity)
            string(JSON _entropy_second GET "${_entropy_entry}" fields 1 type canonical_identity)
            if(NOT _entropy_first STREQUAL _entropy_second)
                message(FATAL_ERROR "Clang's reused member-template default acquired two identities")
            endif()
            string(SHA256 _entropy_closure "${_entropy_first}")
            list(APPEND _entropy_nested_closures "${_entropy_closure}")
            math(EXPR _entropy_checks "${_entropy_checks} + 1")
        elseif(_entropy_id MATCHES "^record:authority::Failed(Inner|Outer)<short>$")
            _entropy_fact_equal("${_entropy_entry}" unavailable semantic_state)
            math(EXPR _entropy_checks "${_entropy_checks} + 1")
        elseif(_entropy_id MATCHES "^record:authority::Inherit2?$")
            string(JSON _entropy_count LENGTH "${_entropy_entry}" constructors)
            math(EXPR _entropy_last "${_entropy_count} - 1")
            foreach(_entropy_member RANGE ${_entropy_last})
                string(JSON _entropy_constructor GET "${_entropy_entry}" constructors ${_entropy_member})
                string(JSON _entropy_name GET "${_entropy_constructor}" id)
                if(_entropy_name MATCHES "\\(int\\)$")
                    _entropy_fact_equal("${_entropy_constructor}" unavailable semantic_state)
                    math(EXPR _entropy_checks "${_entropy_checks} + 1")
                endif()
            endforeach()
        elseif(_entropy_id MATCHES "^record:authority::((Trait|Requires|Cached)(First|Second)|Alternate)<")
            string(JSON _entropy_count LENGTH "${_entropy_entry}" methods)
            math(EXPR _entropy_last "${_entropy_count} - 1")
            foreach(_entropy_member RANGE ${_entropy_last})
                string(JSON _entropy_method GET "${_entropy_entry}" methods ${_entropy_member})
                string(JSON _entropy_name GET "${_entropy_method}" name)
                if(_entropy_name MATCHES "^(run|conceptValue|variableValue|construct|destroy)$")
                    if(_entropy_id MATCHES "Good|Alternate")
                        _entropy_fact_equal("${_entropy_method}" known semantic_state)
                        _entropy_fact_equal("${_entropy_method}" ON noexcept nothrow)
                    else()
                        _entropy_fact_equal("${_entropy_method}" unavailable semantic_state)
                    endif()
                    math(EXPR _entropy_checks "${_entropy_checks} + 1")
                endif()
            endforeach()
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _entropy_closures)
    list(REMOVE_DUPLICATES _entropy_alias_closures)
    list(REMOVE_DUPLICATES _entropy_function_closures)
    list(REMOVE_DUPLICATES _entropy_body_closures)
    list(REMOVE_DUPLICATES _entropy_return_closures)
    list(REMOVE_DUPLICATES _entropy_nested_closures)
    list(LENGTH _entropy_closures _entropy_distinct_closures)
    list(LENGTH _entropy_alias_closures _entropy_distinct_aliases)
    list(LENGTH _entropy_function_closures _entropy_distinct_functions)
    list(LENGTH _entropy_body_closures _entropy_distinct_bodies)
    list(LENGTH _entropy_return_closures _entropy_distinct_returns)
    list(LENGTH _entropy_nested_closures _entropy_distinct_nested)
    if(NOT _entropy_checks EQUAL 34 OR NOT _entropy_distinct_closures EQUAL 2 OR
       NOT _entropy_distinct_aliases EQUAL 2 OR NOT _entropy_distinct_functions EQUAL 2 OR
       NOT _entropy_distinct_bodies EQUAL 3 OR NOT _entropy_distinct_returns EQUAL 1 OR NOT _entropy_distinct_nested EQUAL 2)
        message(FATAL_ERROR "Compiler authority coverage missing: checks=${_entropy_checks}, closures=${_entropy_distinct_closures}, aliases=${_entropy_distinct_aliases}, functions=${_entropy_distinct_functions}, bodies=${_entropy_distinct_bodies}, returns=${_entropy_distinct_returns}, nested=${_entropy_distinct_nested}")
    endif()
endforeach()

message(STATUS "PASS compiler authority: closure creation, cached exception failures and nested completion facts in every demand order")

# A reference exposes its referee's specialization arguments as a value use does; a pointer still names them only.
file(WRITE "${WORK_DIR}/reach-headers.txt" "${_entropy_fixture}/ContainerReach.h\n")
execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
    --header-list "${WORK_DIR}/reach-headers.txt" --source-root "${_entropy_fixture}"
    --output-dir "${WORK_DIR}/reach" --name reach --select sample::api --describe-only
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)

if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Container reach generation failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()

file(READ "${WORK_DIR}/reach/reach.description.json" _entropy_facts)
string(JSON _entropy_fact_count LENGTH "${_entropy_facts}" declarations)
math(EXPR _entropy_fact_last "${_entropy_fact_count} - 1")
_entropy_index_facts()

foreach(_entropy_element IN ITEMS ReferencedElement MovedElement AliasedElement ValuedElement Holder HeldElement)
    _entropy_fact_entry(_entropy_element_entry "reach::${_entropy_element}" record)
    _entropy_fact_equal("${_entropy_element_entry}" full described)
endforeach()

_entropy_fact_entry(_entropy_element_entry "reach::PointedElement" record)
_entropy_fact_equal("${_entropy_element_entry}" name described)

message(STATUS "PASS container reach: reference and value arguments describe their elements, pointer arguments name them")

# Constant values nest like top-level ones, unrepresented kinds say so, and NaN payloads stay distinct.
file(WRITE "${WORK_DIR}/Constants.h" [=[
struct Pair { const char* name; int count; };
struct Pointers { const int* offsetPointer; const int* basePointer; };
inline constexpr int table[4] = {1, 2, 3, 4};
inline constexpr int single = 7;
typedef float Vec4 __attribute__((vector_size(16)));
struct [[clang::annotate("sample::api")]] Constants {
    [[clang::annotate("sample::api")]] Pair pairNull = {nullptr, 1};
    [[clang::annotate("sample::api")]] Pair pairString = {"hello", 2};
    [[clang::annotate("sample::api")]] Pointers pointerDecl = {&table[2], &single};
    [[clang::annotate("sample::api")]] const int* topOffset = &table[2];
    [[clang::annotate("sample::api")]] _Complex float complexValue = 1.0f;
    [[clang::annotate("sample::api")]] Vec4 vectorValue = {1.0f, 2.0f, 3.0f, 4.0f};
    [[clang::annotate("sample::api")]] double nanPayload = __builtin_nan("0x123");
    [[clang::annotate("sample::api")]] double nanPlain = __builtin_nan("");
    [[clang::annotate("sample::api")]] float nanNegative = -__builtin_nanf("0x7");
};
]=])
file(WRITE "${WORK_DIR}/constants-headers.txt" "${WORK_DIR}/Constants.h\n")
execute_process(COMMAND "${TOOL}" --response-file "${SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
    --header-list "${WORK_DIR}/constants-headers.txt" --source-root "${WORK_DIR}"
    --output-dir "${WORK_DIR}/constants" --name constants --select sample::api --describe-only
    TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)

if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "Constant value description failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()

string(REGEX MATCHALL "constant value of kind [^\n]*has no description representation, so its value is null"
    _entropy_value_notes "${_entropy_output}\n${_entropy_error}")
list(LENGTH _entropy_value_notes _entropy_value_note_count)

if(_entropy_value_note_count LESS 3)
    message(FATAL_ERROR "Unrepresented constant kinds were not reported: ${_entropy_value_note_count} notes\n${_entropy_output}\n${_entropy_error}")
endif()

file(READ "${WORK_DIR}/constants/constants.description.json" _entropy_constants)
string(JSON _entropy_constant_count LENGTH "${_entropy_constants}" declarations)
math(EXPR _entropy_constant_last "${_entropy_constant_count} - 1")

foreach(_entropy_index RANGE ${_entropy_constant_last})
    string(JSON _entropy_qualified GET "${_entropy_constants}" declarations ${_entropy_index} qualified)

    if(_entropy_qualified STREQUAL Constants)
        set(_entropy_constants_index "${_entropy_index}")
    endif()
endforeach()

string(JSON _entropy_field_count LENGTH "${_entropy_constants}" declarations ${_entropy_constants_index} fields)
math(EXPR _entropy_field_last "${_entropy_field_count} - 1")

foreach(_entropy_index RANGE ${_entropy_field_last})
    string(JSON _entropy_field_name GET "${_entropy_constants}" declarations ${_entropy_constants_index} fields ${_entropy_index} name)
    set(_entropy_constant_field_${_entropy_field_name} "${_entropy_index}")
endforeach()

string(JSON _entropy_nested_kind GET "${_entropy_constants}" declarations ${_entropy_constants_index}
    fields ${_entropy_constant_field_pairNull} default value values 0 kind)

if(NOT _entropy_nested_kind STREQUAL "null")
    message(FATAL_ERROR "A nested null pointer must describe as a null constant, got '${_entropy_nested_kind}'")
endif()

string(JSON _entropy_nested_kind GET "${_entropy_constants}" declarations ${_entropy_constants_index}
    fields ${_entropy_constant_field_pairString} default value values 0 kind)
string(JSON _entropy_nested_text GET "${_entropy_constants}" declarations ${_entropy_constants_index}
    fields ${_entropy_constant_field_pairString} default value values 0 value)

if(NOT _entropy_nested_kind STREQUAL "string" OR NOT _entropy_nested_text STREQUAL "hello")
    message(FATAL_ERROR "A nested string literal lost its value: '${_entropy_nested_kind}' '${_entropy_nested_text}'")
endif()

string(JSON _entropy_nested_kind GET "${_entropy_constants}" declarations ${_entropy_constants_index}
    fields ${_entropy_constant_field_pointerDecl} default value values 1 kind)

if(NOT _entropy_nested_kind STREQUAL "decl")
    message(FATAL_ERROR "A nested address of a variable must describe as a declaration, got '${_entropy_nested_kind}'")
endif()

foreach(_entropy_nan IN ITEMS nanPayload nanPlain nanNegative)
    string(JSON _entropy_nan_${_entropy_nan} GET "${_entropy_constants}" declarations ${_entropy_constants_index}
        fields ${_entropy_constant_field_${_entropy_nan}} default value value)
endforeach()

if(NOT _entropy_nan_nanPayload MATCHES "^nan\\(0x[0-9a-f]+\\)$" OR NOT _entropy_nan_nanPlain MATCHES "^nan\\(0x[0-9a-f]+\\)$" OR
   NOT _entropy_nan_nanNegative MATCHES "^-nan\\(0x[0-9a-f]+\\)$")
    message(FATAL_ERROR "NaN values must spell their significand: '${_entropy_nan_nanPayload}' '${_entropy_nan_nanPlain}' '${_entropy_nan_nanNegative}'")
endif()

if(_entropy_nan_nanPayload STREQUAL _entropy_nan_nanPlain)
    message(FATAL_ERROR "NaNs with different payloads described identically as '${_entropy_nan_nanPayload}'")
endif()

# A location the source root and include directories cannot spell must not leak the host path into a description.
# The parse decides from its flags alone, so an include directory reaches it from any response-file line.
file(MAKE_DIRECTORY "${WORK_DIR}/hostpath-root" "${WORK_DIR}/hostpath-unrelated")
file(WRITE "${WORK_DIR}/Located.h"
    "struct [[clang::annotate(\"sample::api\")]] Located { [[clang::annotate(\"sample::api\")]] int value = 1; };\n")
file(WRITE "${WORK_DIR}/hostpath-headers.txt" "${WORK_DIR}/Located.h\n")
set(_entropy_hostpath_none "")
set(_entropy_hostpath_own "-I${WORK_DIR}\n")
set(_entropy_hostpath_unrelated "-I${WORK_DIR}/hostpath-unrelated\n")
set(_entropy_hostpath_option_line "-Wall\n-I${WORK_DIR}\n")
set(_entropy_hostpath_expect_none FAIL)
set(_entropy_hostpath_expect_own PASS)
set(_entropy_hostpath_expect_unrelated FAIL)
set(_entropy_hostpath_expect_option_line PASS)

foreach(_entropy_hostpath_row IN ITEMS none own unrelated option_line)
    file(WRITE "${WORK_DIR}/hostpath-${_entropy_hostpath_row}.rsp"
        "-std=c++20\n-DENTROPY_REFLECT_PARSE\n${_entropy_hostpath_${_entropy_hostpath_row}}")
    execute_process(COMMAND "${TOOL}" --response-file "${WORK_DIR}/hostpath-${_entropy_hostpath_row}.rsp"
        --header-list "${WORK_DIR}/hostpath-headers.txt" --source-root "${WORK_DIR}/hostpath-root"
        --output-dir "${WORK_DIR}/hostpath-${_entropy_hostpath_row}" --name hostpath --select sample::api --describe-only
        TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    set(_entropy_hostpath_text "${_entropy_output}\n${_entropy_error}")

    if(_entropy_hostpath_expect_${_entropy_hostpath_row} STREQUAL "FAIL")
        if("${_entropy_result}" STREQUAL "0" OR NOT _entropy_hostpath_text MATCHES "descriptions must not carry host paths" OR
           NOT _entropy_hostpath_text MATCHES "set --source-root to a directory that contains it" OR
           NOT _entropy_hostpath_text MATCHES "add an include directory that contains it")
            message(FATAL_ERROR "A host path in a location was not rejected with both remedies (${_entropy_hostpath_row}: ${_entropy_result})\n${_entropy_hostpath_text}")
        endif()
    elseif(NOT "${_entropy_result}" STREQUAL "0" OR _entropy_hostpath_text MATCHES "host paths")
        message(FATAL_ERROR "A header an include directory spells was rejected (${_entropy_hostpath_row}: ${_entropy_result})\n${_entropy_hostpath_text}")
    endif()
endforeach()

message(STATUS "PASS constant values: nested values, unrepresented kinds, NaN payloads and host paths")
