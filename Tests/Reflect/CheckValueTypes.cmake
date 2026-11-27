# A project template sees the unmarked aggregates that marked fields reach, in first-reach depth-first order.
# usage: cmake -DTOOL=<entropy-reflect> -DSOURCE_DIR=<EntropyCore> -DWORK_DIR=<build tree> -P CheckValueTypes.cmake
foreach(_entropy_variable IN ITEMS TOOL SOURCE_DIR WORK_DIR)
    if("${${_entropy_variable}}" STREQUAL "")
        message(FATAL_ERROR "CheckValueTypes: ${_entropy_variable} is required")
    endif()
endforeach()

set(_entropy_fixture "${SOURCE_DIR}/Tests/Reflect/ValueTypes")
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")
file(WRITE "${WORK_DIR}/headers.txt" "${_entropy_fixture}/ValueTypes.h\n")
file(WRITE "${WORK_DIR}/flags.rsp" "-std=c++20\n-DENTROPY_REFLECT_PARSE\n")

execute_process(
    COMMAND "${TOOL}" --response-file "${WORK_DIR}/flags.rsp"
        --header-list "${WORK_DIR}/headers.txt" --output-dir "${WORK_DIR}/output"
        --source-root "${_entropy_fixture}" --name fixture --prefix Fx --select entropy::class --select entropy::function --select entropy::field
        --generate Reflect --template-set "${_entropy_fixture}/templates"
    TIMEOUT 60 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)

if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "CheckValueTypes: generation failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()

if(NOT EXISTS "${WORK_DIR}/output/fixture.values.txt")
    message(FATAL_ERROR "CheckValueTypes: the project template wrote no fixture.values.txt\n${_entropy_output}\n${_entropy_error}")
endif()

# Blank lines are template block residue, not output
function(_entropy_lines path out_variable)
    file(READ "${path}" _entropy_text)
    string(REPLACE "\r" "" _entropy_text "${_entropy_text}")
    string(REPLACE ";" "\\;" _entropy_text "${_entropy_text}")
    string(REPLACE "\n" ";" _entropy_lines "${_entropy_text}")
    set(_entropy_kept)
    foreach(_entropy_line IN LISTS _entropy_lines)
        string(STRIP "${_entropy_line}" _entropy_line)
        if(NOT "${_entropy_line}" STREQUAL "")
            list(APPEND _entropy_kept "${_entropy_line}")
        endif()
    endforeach()
    set(${out_variable} "${_entropy_kept}" PARENT_SCOPE)
endfunction()

_entropy_lines("${WORK_DIR}/output/fixture.values.txt" _entropy_actual)
_entropy_lines("${_entropy_fixture}/values.expected" _entropy_expected)

if(NOT "${_entropy_actual}" STREQUAL "${_entropy_expected}")
    message(FATAL_ERROR "CheckValueTypes: the template output differs from values.expected\nexpected:\n${_entropy_expected}\nactual:\n${_entropy_actual}")
endif()

file(READ "${WORK_DIR}/output/fixture.bound.json" _entropy_bound)
string(JSON _entropy_type_count LENGTH "${_entropy_bound}" views Reflect types)
string(JSON _entropy_value_count LENGTH "${_entropy_bound}" views Reflect value_types)

if(NOT _entropy_type_count EQUAL 2 OR NOT _entropy_value_count EQUAL 4)
    message(FATAL_ERROR "CheckValueTypes: expected 2 types and 4 value_types, got ${_entropy_type_count} and ${_entropy_value_count}")
endif()

string(JSON _entropy_has_source ERROR_VARIABLE _entropy_no_source TYPE "${_entropy_bound}" views Reflect value_types 0 source_id)

if(NOT _entropy_no_source)
    message(FATAL_ERROR "CheckValueTypes: a value type carries a source_id")
endif()
