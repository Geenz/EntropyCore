# A Reflect-only run reflects a record with no public destructor and its offset holds, while a C run still rejects it as an owned handle.
# usage: cmake -DTOOL=<entropy-reflect> -DSOURCE_DIR=<EntropyCore> -DWORK_DIR=<build tree> -DGENERATOR=<name> -DGENERATOR_PLATFORM=<platform> -DGENERATOR_TOOLSET=<toolset> -DCXX=<compiler> -DCC=<compiler> -DMAKE_PROGRAM=<program> -P CheckReflectOwnership.cmake
foreach(_entropy_variable IN ITEMS TOOL SOURCE_DIR WORK_DIR CXX GENERATOR)
    if("${${_entropy_variable}}" STREQUAL "")
        message(FATAL_ERROR "CheckReflectOwnership: ${_entropy_variable} is required")
    endif()
endforeach()

file(MAKE_DIRECTORY "${WORK_DIR}")
file(WRITE "${WORK_DIR}/Protocol.h" "#pragma once\n#include \"${SOURCE_DIR}/src/TypeSystem/Annotations.h\"\n")
file(APPEND "${WORK_DIR}/Protocol.h" [=[
#if defined(__clang__)
#define META(value) [[clang::annotate("fixture::meta", value)]]
#else
#define META(value)
#endif
namespace fixture {

struct ENTROPY_CLASS() Protocol {
    ENTROPY_FIELD() unsigned version;

protected:
    ~Protocol() = default;
};

struct Outer {
    struct ENTROPY_CLASS() Inner { ENTROPY_FIELD() int value = 1; };
};
struct ENTROPY_CLASS() OuterInner { ENTROPY_FIELD() int value = 2; };
// This legal name equals the identity suffix allocated for Outer::Inner.
struct ENTROPY_CLASS() OuterInner_004ece6f718061de { ENTROPY_FIELD() int value = 3; };

// Distinct record/field pairs previously formed the same helper identifiers.
#ifndef FIXTURE_NO_FLAT_NAME_CLASH
struct ENTROPY_CLASS() A { ENTROPY_FIELD() META("left") int x_foo = 1; };
struct ENTROPY_CLASS() A_x { ENTROPY_FIELD() META("right") int foo = 2; };
struct ENTROPY_CLASS() B { ENTROPY_FIELD() META("bits-left") unsigned x_foo : 3 = 1; };
struct ENTROPY_CLASS() B_x { ENTROPY_FIELD() META("bits-right") unsigned foo : 3 = 2; };
#endif

template<class T> struct ENTROPY_CLASS() Box { ENTROPY_FIELD() int count = 1; };
struct HiddenArgumentOwner {
private:
    struct Hidden {};
public:
    using PublicBox ENTROPY_CLASS() = Box<Hidden>;
};

}
]=])
file(WRITE "${WORK_DIR}/ProtocolCheck.cpp" [=[
#include <cstddef>
#include <cstdio>
#include <cstring>

#include "Protocol.h"
#include "fixture.reflect.h"

namespace {

struct Probe : fixture::Protocol {};

}  // namespace

int main() {
    Probe probe;
    probe.version = 7;

    if (FxProtocolReflectedType.fieldCount != 1) {
        std::printf("FAIL: fieldCount is %zu, expected 1\n", FxProtocolReflectedType.fieldCount);
        return 1;
    }

    const ReflectedField& field = FxProtocolReflectedType.fields[0];

    if (std::strcmp(field.name, "version") != 0) {
        std::printf("FAIL: the field is named %s, expected version\n", field.name);
        return 1;
    }

    const fixture::Protocol* protocol = static_cast<const fixture::Protocol*>(&probe);
    const std::size_t expectedOffset = static_cast<std::size_t>(
        reinterpret_cast<const char*>(&protocol->version) - reinterpret_cast<const char*>(protocol));
    int failures = 0;

    if (field.offset != expectedOffset) {
        std::printf("FAIL: offset is %zu, expected %zu\n", field.offset, expectedOffset);
        ++failures;
    }

    if (field.size != sizeof(protocol->version)) {
        std::printf("FAIL: size is %zu, expected %zu\n", field.size, sizeof(protocol->version));
        ++failures;
    }

    if (failures != 0) {
        return 1;
    }

    const auto annotationValue = [](const ReflectedType& type) -> const char* {
        const ReflectedField& field = type.fields[0];
        for (size_t index = 0; index < field.annotationCount; ++index) {
            if (std::strcmp(field.annotations[index].name, "fixture::meta") == 0 &&
                field.annotations[index].argumentCount == 1) {
                return field.annotations[index].arguments[0].text;
            }
        }
        return "";
    };
    if (std::strcmp(annotationValue(FxAReflectedType), "left") != 0 ||
        std::strcmp(annotationValue(FxA_xReflectedType), "right") != 0 ||
        std::strcmp(annotationValue(FxBReflectedType), "bits-left") != 0 ||
        std::strcmp(annotationValue(FxB_xReflectedType), "bits-right") != 0) {
        return 2;
    }
    fixture::B first;
    fixture::B_x second;
    const ReflectedField& firstBits = FxBReflectedType.fields[0];
    const ReflectedField& secondBits = FxB_xReflectedType.fields[0];
    unsigned value = 0;
    firstBits.read(&first, &value);
    if (value != 1) return 3;
    secondBits.read(&second, &value);
    if (value != 2) return 4;
    value = 5;
    firstBits.write(&first, &value);
    if (first.x_foo != 5 || second.foo != 2) return 5;
    value = 6;
    secondBits.write(&second, &value);
    if (first.x_foo != 5 || second.foo != 6) return 6;

    return 0;
}
]=])
file(WRITE "${WORK_DIR}/headers.txt" "${WORK_DIR}/Protocol.h\n")
file(WRITE "${WORK_DIR}/flags.rsp" "-std=c++20\n-DENTROPY_REFLECT_PARSE\n")
file(WRITE "${WORK_DIR}/flags-swig.rsp" "-std=c++20\n-DENTROPY_REFLECT_PARSE\n-DFIXTURE_NO_FLAT_NAME_CLASH\n")

# Runs the tool for one case; the caller reads _entropy_result and _entropy_log
function(_entropy_generate case)
    file(REMOVE_RECURSE "${WORK_DIR}/${case}")
    execute_process(
        COMMAND "${TOOL}" --response-file "${_entropy_flags}"
            --header-list "${WORK_DIR}/headers.txt" --output-dir "${WORK_DIR}/${case}/output"
            --source-root "${WORK_DIR}" --name fixture --prefix Fx --select entropy::class --select entropy::function --select entropy::field ${ARGN}
        TIMEOUT 60 RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    set(_entropy_result "${result}" PARENT_SCOPE)
    set(_entropy_log "${output}\n${error}" PARENT_SCOPE)
endfunction()

set(_entropy_flags "${WORK_DIR}/flags.rsp")
_entropy_generate(reflect --generate Reflect)

if(NOT "${_entropy_result}" STREQUAL "0")
    message(SEND_ERROR "CheckReflectOwnership: the Reflect case failed (${_entropy_result})\n${_entropy_log}")
elseif(_entropy_log MATCHES "\\[ERROR\\]")
    message(SEND_ERROR "CheckReflectOwnership: the Reflect case reported an error\n${_entropy_log}")
elseif(NOT EXISTS "${WORK_DIR}/reflect/output/fixture.reflect.cpp")
    message(SEND_ERROR "CheckReflectOwnership: the Reflect case wrote no fixture.reflect.cpp\n${_entropy_log}")
else()
    file(READ "${WORK_DIR}/reflect/output/fixture.reflect.h" _entropy_header)
    string(REGEX MATCHALL "FxOuterInner_[0-9a-f_]+ReflectedType" _entropy_collision_symbols "${_entropy_header}")
    list(REMOVE_DUPLICATES _entropy_collision_symbols)
    list(LENGTH _entropy_collision_symbols _entropy_collision_count)
    if(NOT _entropy_collision_count EQUAL 3)
        message(FATAL_ERROR "Distinct source records require distinct reflection table symbols")
    endif()
    include("${CMAKE_CURRENT_LIST_DIR}/CheckBuild.cmake")
    entropy_reflect_check_build(Check EXECUTABLE
        SOURCES "${WORK_DIR}/ProtocolCheck.cpp" "${WORK_DIR}/reflect/output/fixture.reflect.cpp"
        INCLUDES "${WORK_DIR}" "${WORK_DIR}/reflect/output"
        RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output PROGRAM_VARIABLE _entropy_program)

    if(NOT "${_entropy_result}" STREQUAL "0")
        message(SEND_ERROR "CheckReflectOwnership: the Reflect case's table did not compile (${_entropy_result})\n${_entropy_output}")
    else()
        execute_process(COMMAND "${_entropy_program}"
            TIMEOUT 30 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)

        if(NOT "${_entropy_result}" STREQUAL "0")
            message(SEND_ERROR "CheckReflectOwnership: the Reflect case's offset check failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
        endif()
    endif()
endif()

set(_entropy_flags "${WORK_DIR}/flags-swig.rsp")
_entropy_generate(swig --generate Swig)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "CheckReflectOwnership: SWIG interface generation failed\n${_entropy_log}")
endif()
file(READ "${WORK_DIR}/swig/output/fixture.i" _entropy_interface)
if(NOT _entropy_interface MATCHES "struct Protocol" OR _entropy_interface MATCHES "~Protocol\\(")
    message(FATAL_ERROR "CheckReflectOwnership: inaccessible destructor was exposed")
endif()
