# Alias targets must remain visible to the native-reflection-only compatibility gate.
# usage: cmake -DTOOL=<entropy-reflect> -DSOURCE_DIR=<EntropyCore> -DWORK_DIR=<build tree> -P CheckReflectCompatAliases.cmake
foreach(_entropy_variable IN ITEMS TOOL SOURCE_DIR WORK_DIR)
    if("${${_entropy_variable}}" STREQUAL "")
        message(FATAL_ERROR "CheckReflectCompatAliases: ${_entropy_variable} is required")
    endif()
endforeach()

file(MAKE_DIRECTORY "${WORK_DIR}")
file(WRITE "${WORK_DIR}/flags.rsp" "-std=c++20\n-DENTROPY_REFLECT_PARSE\n")
set(_entropy_annotations "#include \"${SOURCE_DIR}/src/TypeSystem/Annotations.h\"\n")
set(_entropy_header [=[
namespace fixture {
using Field = int;
using Return = int;
using Parameter = int;
using VirtualReturn = int;
using VirtualParameter = int;
using Underlying = unsigned int;
using Pointer = int;
using Reference = int;
using Argument = int;
using size_t = int;
using QualifiedPointer = int*;
using ArrayElement = int;
using ArrayRow = ArrayElement[3];
using ArrayAlias = ArrayRow[2];
using MemberResult = int;
struct FunctionOwner {};
using MemberFunction = MemberResult (FunctionOwner::*)() const noexcept;
template<class T> struct Holder { T value; };
template<class T, int N = 3> struct DefaultedHolder { T values[N]; };
using Defaulted = DefaultedHolder<int>;
enum class Mode : Underlying { First, Second };
enum class CallbackReturnMode { First, CallbackReturnValue = 2 };
enum class CallbackParameterMode { First, CallbackParameterValue = 2 };
enum class MemberReturnMode { First, MemberReturnValue = 2 };
enum class MemberParameterMode { First, MemberParameterValue = 2 };
enum class VirtualReturnMode { First, VirtualReturnValue = 2 };
enum class VirtualParameterMode { First, VirtualParameterValue = 2 };
enum class UnusedMode { First, UnusedValue = 2 };
using Callback = CallbackReturnMode (*)(CallbackParameterMode);
using MemberCallback = MemberReturnMode (FunctionOwner::*)(MemberParameterMode) const;
struct ENTROPY_CLASS() Box {
    ENTROPY_FIELD() Field value = 0;
    ENTROPY_FIELD() Field* pointer = nullptr;
    ENTROPY_FIELD() Pointer* nestedPointer = nullptr;
    ENTROPY_FIELD() Holder<Argument> nestedArgument{};
    ENTROPY_FIELD() const volatile QualifiedPointer qualifiedPointer = nullptr;
    ENTROPY_FIELD() Defaulted defaulted{};
    ENTROPY_FIELD() const volatile ArrayAlias array{};
    ENTROPY_FIELD() MemberFunction callback{};
    ENTROPY_FIELD() Callback enumCallback{};
    ENTROPY_FIELD() MemberCallback enumMemberCallback{};
};
class ENTROPY_CLASS() Interface {
public:
    virtual ~Interface() = default;
    virtual VirtualReturn read() = 0;
    virtual void write(VirtualParameter value) = 0;
    virtual VirtualReturnMode readMode() = 0;
    virtual void writeMode(VirtualParameterMode value) = 0;
};
template<class T> struct ENTROPY_CLASS() Owner {
    ENTROPY_FUNCTION() T read();
    virtual void assign(T value) = 0;
};
using PublicOwner ENTROPY_CLASS() = Owner<int>;
ENTROPY_FUNCTION() Return read();
ENTROPY_FUNCTION() void write(Parameter value);
ENTROPY_FUNCTION() void configure(Mode mode);
ENTROPY_FUNCTION() const Reference& reference();
ENTROPY_FUNCTION() size_t projectSize();
}
]=])

function(_entropy_generate case header)
    file(MAKE_DIRECTORY "${WORK_DIR}/${case}")
    file(WRITE "${WORK_DIR}/${case}/Probe.h" "${_entropy_annotations}${header}")
    file(WRITE "${WORK_DIR}/${case}/headers.txt" "${WORK_DIR}/${case}/Probe.h\n")
    file(WRITE "${WORK_DIR}/${case}/flags.rsp" "-std=c++20\n-DENTROPY_REFLECT_PARSE\n${ARGN}")
    execute_process(
        COMMAND "${TOOL}" --response-file "${WORK_DIR}/${case}/flags.rsp"
            --header-list "${WORK_DIR}/${case}/headers.txt" --output-dir "${WORK_DIR}/${case}/output"
            --source-root "${WORK_DIR}/${case}" --name fixture --prefix Fx
            --select entropy::class --select entropy::function --select entropy::field
            --generate Reflect
        TIMEOUT 60 RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT "${result}" STREQUAL "0")
        message(FATAL_ERROR "CheckReflectCompatAliases: ${case} generation failed (${result})\n${output}\n${error}")
    endif()
    file(READ "${WORK_DIR}/${case}/output/fixture.compat.json" compat)
    string(JSON native ERROR_VARIABLE missing GET "${compat}" c_abi)
    if(NOT missing)
        message(FATAL_ERROR "CheckReflectCompatAliases: the fixture must not rely on the C ABI compatibility section")
    endif()
endfunction()

_entropy_generate(base "${_entropy_header}")

# Change just one alias target at a time. Written field types, overload keys, returns, and enum values stay the same.
foreach(_entropy_case IN ITEMS Field Return Parameter VirtualReturn VirtualParameter Underlying Pointer Reference Argument size_t QualifiedPointer DefaultArgument ArrayElement MemberResult MemberNoexcept)
    if(_entropy_case STREQUAL "Underlying")
        string(REPLACE "using Underlying = unsigned int;" "using Underlying = unsigned long long;"
            _entropy_changed "${_entropy_header}")
    elseif(_entropy_case STREQUAL "DefaultArgument")
        string(REPLACE "int N = 3" "int N = 7" _entropy_changed "${_entropy_header}")
    elseif(_entropy_case STREQUAL "QualifiedPointer")
        string(REPLACE "using QualifiedPointer = int*;" "using QualifiedPointer = double*;"
            _entropy_changed "${_entropy_header}")
    elseif(_entropy_case STREQUAL "MemberNoexcept")
        string(REPLACE "(FunctionOwner::*)() const noexcept" "(FunctionOwner::*)() const"
            _entropy_changed "${_entropy_header}")
    else()
        string(REPLACE "using ${_entropy_case} = int;" "using ${_entropy_case} = double;"
            _entropy_changed "${_entropy_header}")
    endif()
    _entropy_generate("${_entropy_case}" "${_entropy_changed}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DEXPECTED=${WORK_DIR}/base/output/fixture.compat.json"
            "-DACTUAL=${WORK_DIR}/${_entropy_case}/output/fixture.compat.json" -DUPDATE_TARGET=fixture_compat_update
            -P "${SOURCE_DIR}/cmake/EntropyReflectCompat.cmake"
        TIMEOUT 10 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if("${_entropy_result}" STREQUAL "0" OR NOT "${_entropy_output}${_entropy_error}" MATCHES "differs from")
        message(FATAL_ERROR "CheckReflectCompatAliases: the compatibility gate accepted ${_entropy_case}\n${_entropy_output}\n${_entropy_error}")
    endif()
endforeach()

# Enums referenced only by callback fields or unannotated virtuals are still part of the reflected contract.
# Distinct enums for each position prevent another signature from masking a missing traversal edge.
foreach(_entropy_case IN ITEMS CallbackReturn CallbackParameter MemberReturn MemberParameter VirtualReturn VirtualParameter)
    string(REPLACE "${_entropy_case}Value = 2" "${_entropy_case}Value = 8" _entropy_changed "${_entropy_header}")
    _entropy_generate("${_entropy_case}Enum" "${_entropy_changed}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DEXPECTED=${WORK_DIR}/base/output/fixture.compat.json"
            "-DACTUAL=${WORK_DIR}/${_entropy_case}Enum/output/fixture.compat.json" -DUPDATE_TARGET=fixture_compat_update
            -P "${SOURCE_DIR}/cmake/EntropyReflectCompat.cmake"
        TIMEOUT 10 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if("${_entropy_result}" STREQUAL "0" OR NOT "${_entropy_output}${_entropy_error}" MATCHES "differs from")
        message(FATAL_ERROR "CheckReflectCompatAliases: the compatibility gate accepted ${_entropy_case}Enum\n${_entropy_output}\n${_entropy_error}")
    endif()
endforeach()

file(READ "${WORK_DIR}/base/output/fixture.compat.json" _entropy_base)
string(FIND "${_entropy_base}" "\"qualified\": \"fixture::PublicOwner::read\"" _entropy_public_method)
string(FIND "${_entropy_base}" "\"signature_key\": \"assign(int)\"" _entropy_source_virtual)
if(_entropy_public_method EQUAL -1 OR _entropy_source_virtual EQUAL -1)
    message(FATAL_ERROR "Compatibility must retain public alias method names and compiler virtual signatures")
endif()
string(JSON _entropy_enum_count LENGTH "${_entropy_base}" enums)
if(NOT _entropy_enum_count EQUAL 7)
    message(FATAL_ERROR "CheckReflectCompatAliases: expected the seven referenced enums, got ${_entropy_enum_count}")
endif()
string(JSON _entropy_qualified GET "${_entropy_base}" records 0 fields 4 canonical_type)
if(NOT _entropy_qualified STREQUAL "int* const volatile")
    message(FATAL_ERROR "CheckReflectCompatAliases: alias cv must qualify the pointer itself, got '${_entropy_qualified}'")
endif()
string(JSON _entropy_array GET "${_entropy_base}" records 0 fields 6 canonical_type)
if(NOT _entropy_array STREQUAL "const volatile int[2][3]")
    message(FATAL_ERROR "CheckReflectCompatAliases: array alias lost its qualifiers or extent order: '${_entropy_array}'")
endif()

# Source locations, comments and enums outside the reflected contract are not compatibility changes.
foreach(_entropy_case IN ITEMS comment unused)
    if(_entropy_case STREQUAL "comment")
        set(_entropy_changed "// Documentation change.\n${_entropy_header}")
    else()
        string(REPLACE "UnusedValue = 2" "UnusedValue = 8" _entropy_changed "${_entropy_header}")
    endif()
    _entropy_generate("${_entropy_case}" "${_entropy_changed}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DEXPECTED=${WORK_DIR}/base/output/fixture.compat.json"
            "-DACTUAL=${WORK_DIR}/${_entropy_case}/output/fixture.compat.json" -DUPDATE_TARGET=fixture_compat_update
            -P "${SOURCE_DIR}/cmake/EntropyReflectCompat.cmake"
        TIMEOUT 10 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "CheckReflectCompatAliases: ${_entropy_case} changed type compatibility\n${_entropy_output}\n${_entropy_error}")
    endif()
endforeach()

# Parse the real Clang standard header for three targets. Public aliases survive arrays and instantiated fields,
# and an unscoped enum's compiler-selected signedness is not an API change.
set(_entropy_portable_header [=[
#include <stddef.h>
namespace std { using ::size_t; }
namespace fixture {
using Count = ::size_t;
using CountsArray = Count[2];
struct Container { Count value; };
using CountMember = Count Container::*;
using CountFunction = Count (Container::*)() const noexcept;
using DeducedCount = decltype(Count{});
template<class T> struct Holder { T value; };
template<class T> struct ENTROPY_CLASS() Portable {
    using Member = T Container::*;
    ENTROPY_FIELD() T value;
    ENTROPY_FIELD() const T* pointer;
    ENTROPY_FIELD() Member member;
};
using PortableCount ENTROPY_CLASS() = Portable<Count>;
enum Mode { First, Second };
enum CallbackMode { CallbackFirst, CallbackSecond };
enum VirtualMode { VirtualFirst, VirtualSecond };
using ModeCallback = CallbackMode (*)(CallbackMode);
struct ENTROPY_CLASS() Counts {
    ENTROPY_FIELD() Count count = 0;
    ENTROPY_FIELD() Count* pointer = nullptr;
    ENTROPY_FIELD() Holder<Count> nested{};
    ENTROPY_FIELD() CountsArray array{};
    ENTROPY_FIELD() CountMember member{};
    ENTROPY_FIELD() CountFunction callback{};
    ENTROPY_FIELD() DeducedCount deduced{};
    ENTROPY_FIELD() ModeCallback modeCallback{};
};
class ENTROPY_CLASS() Interface {
public:
    virtual ~Interface() = default;
    virtual VirtualMode mode(VirtualMode value) = 0;
};
ENTROPY_FUNCTION() void setMode(Mode mode);
ENTROPY_FUNCTION() void resize(Count count);
ENTROPY_FUNCTION() inline size_t count() { return 1; }
ENTROPY_FUNCTION() inline std::size_t standardCount() { return 1; }
ENTROPY_FUNCTION() const Count& reference();
}
]=])
foreach(_entropy_triple IN ITEMS x86_64-pc-windows-msvc x86_64-unknown-linux-gnu x86_64-apple-darwin)
    _entropy_generate("${_entropy_triple}" "${_entropy_portable_header}" "--target=${_entropy_triple}\n")
endforeach()
foreach(_entropy_triple IN ITEMS x86_64-unknown-linux-gnu x86_64-apple-darwin)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DEXPECTED=${WORK_DIR}/x86_64-pc-windows-msvc/output/fixture.compat.json"
            "-DACTUAL=${WORK_DIR}/${_entropy_triple}/output/fixture.compat.json" -DUPDATE_TARGET=fixture_compat_update
            -P "${SOURCE_DIR}/cmake/EntropyReflectCompat.cmake"
        TIMEOUT 10 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "CheckReflectCompatAliases: ${_entropy_triple} changed compatibility\n${_entropy_output}\n${_entropy_error}")
    endif()
endforeach()

# Set policy uses the existing string-list validation instead of silently ignoring malformed data.
file(MAKE_DIRECTORY "${WORK_DIR}/invalid-set")
foreach(_entropy_aliases IN ITEMS "7" "[7]")
    file(WRITE "${WORK_DIR}/invalid-set/set.jsonc"
        "{\"format_version\":1,\"view\":\"Reflect\",\"compat_aliases\":${_entropy_aliases}}\n")
    execute_process(
        COMMAND "${TOOL}" --response-file "${WORK_DIR}/base/flags.rsp"
            --header-list "${WORK_DIR}/base/headers.txt" --output-dir "${WORK_DIR}/invalid-output"
            --source-root "${WORK_DIR}/base" --name fixture --prefix Fx
            --select entropy::class --select entropy::function --select entropy::field
            --template-set "${WORK_DIR}/invalid-set"
        TIMEOUT 60 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if("${_entropy_result}" STREQUAL "0" OR
            NOT "${_entropy_output}${_entropy_error}" MATCHES "'compat_aliases' in the top level must be an array of strings")
        message(FATAL_ERROR "CheckReflectCompatAliases: malformed compat_aliases was not diagnosed\n${_entropy_output}\n${_entropy_error}")
    endif()
endforeach()
