# Reflection disambiguates equal short names and compiles both tables together.
# usage: cmake -DTOOL=<entropy-reflect> -DSOURCE_DIR=<EntropyCore> -DWORK_DIR=<build tree> -DGENERATOR=<name> -DGENERATOR_PLATFORM=<platform> -DGENERATOR_TOOLSET=<toolset> -DCXX=<compiler> -DCC=<compiler> -DMAKE_PROGRAM=<program> -P CheckRecordNames.cmake
foreach(_entropy_variable IN ITEMS TOOL SOURCE_DIR WORK_DIR CXX GENERATOR)
    if("${${_entropy_variable}}" STREQUAL "")
        message(FATAL_ERROR "CheckRecordNames: ${_entropy_variable} is required")
    endif()
endforeach()

file(MAKE_DIRECTORY "${WORK_DIR}")
file(WRITE "${WORK_DIR}/Items.h" "#pragma once\n#include \"${SOURCE_DIR}/src/TypeSystem/Annotations.h\"\n")
file(APPEND "${WORK_DIR}/Items.h" [=[

namespace first {

struct ENTROPY_CLASS() Item {
    ENTROPY_FIELD() int value;
};

}  // namespace first

namespace second {

struct ENTROPY_CLASS() Item {
    ENTROPY_FIELD() int value;
};

}  // namespace second
]=])
file(WRITE "${WORK_DIR}/headers.txt" "${WORK_DIR}/Items.h\n")
file(WRITE "${WORK_DIR}/flags.rsp" "-std=c++20\n-DENTROPY_REFLECT_PARSE\n")

# Runs the tool for one case; the caller reads _entropy_result and _entropy_log
function(_entropy_generate case)
    file(REMOVE_RECURSE "${WORK_DIR}/${case}")
    execute_process(
        COMMAND "${TOOL}" --response-file "${WORK_DIR}/flags.rsp"
            --header-list "${WORK_DIR}/headers.txt" --output-dir "${WORK_DIR}/${case}/output"
            --source-root "${WORK_DIR}" --name fixture --prefix Fx --select entropy::class --select entropy::function --select entropy::field ${ARGN}
        TIMEOUT 60 RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    set(_entropy_result "${result}" PARENT_SCOPE)
    set(_entropy_log "${output}\n${error}" PARENT_SCOPE)
endfunction()

_entropy_generate(reflect --generate Reflect)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "CheckRecordNames: reflection failed to disambiguate the records\n${_entropy_log}")
endif()
file(READ "${WORK_DIR}/reflect/output/fixture.bound.json" _entropy_bound)
string(JSON _entropy_count LENGTH "${_entropy_bound}" views Reflect types)
if(NOT _entropy_count EQUAL 2)
    message(FATAL_ERROR "CheckRecordNames: reflection did not preserve both records")
endif()
foreach(_entropy_index RANGE 0 1)
    string(JSON _entropy_qualified_${_entropy_index} GET "${_entropy_bound}" views Reflect types ${_entropy_index} qualified)
    string(JSON _entropy_id_${_entropy_index} GET "${_entropy_bound}" views Reflect types ${_entropy_index} id)
    string(JSON _entropy_symbol_${_entropy_index} GET "${_entropy_bound}" views Reflect types ${_entropy_index} symbol)
endforeach()
if(NOT _entropy_qualified_0 STREQUAL "first::Item" OR NOT _entropy_qualified_1 STREQUAL "second::Item"
   OR _entropy_id_0 STREQUAL _entropy_id_1 OR _entropy_symbol_0 STREQUAL _entropy_symbol_1)
    message(FATAL_ERROR "CheckRecordNames: reflection merged the records' names, identities or table symbols")
endif()

# The disambiguated declarations must coexist in a real translation unit.
include("${CMAKE_CURRENT_LIST_DIR}/CheckBuild.cmake")
entropy_reflect_check_build(records OBJECT SOURCES "${WORK_DIR}/reflect/output/fixture.reflect.cpp"
    INCLUDES "${WORK_DIR}" RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output)
if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "CheckRecordNames: disambiguated reflection did not compile\n${_entropy_output}")
endif()

