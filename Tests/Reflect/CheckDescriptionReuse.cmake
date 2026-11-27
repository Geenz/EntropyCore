# A saved description is a stable input to later generation stages, including
# when those stages publish into the original description's directory.
file(MAKE_DIRECTORY "${WORK_DIR}")
file(WRITE "${WORK_DIR}/Input.h"
    "struct [[clang::annotate(\"entropy::class\")]] Value { [[clang::annotate(\"entropy::field\")]] int number = 7; };\n")
file(WRITE "${WORK_DIR}/headers.txt" "${WORK_DIR}/Input.h\n")
file(WRITE "${WORK_DIR}/flags.rsp" "-std=c++20\n")
execute_process(COMMAND "${TOOL}"
    --response-file "${WORK_DIR}/flags.rsp" --header-list "${WORK_DIR}/headers.txt"
    --output-dir "${WORK_DIR}/output" --source-root "${WORK_DIR}" --name sample
    --select entropy::class --describe-only
    RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE errors TIMEOUT 30)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Description failed: ${result}\n${log}\n${errors}")
endif()
foreach(extension IN ITEMS description.json d)
    file(SHA256 "${WORK_DIR}/output/sample.${extension}" original_hash_${extension})
    file(TIMESTAMP "${WORK_DIR}/output/sample.${extension}" original_time_${extension} "%s")
endforeach()

# Rendering must not consult the compiler input again.
file(WRITE "${WORK_DIR}/Input.h" "this is intentionally invalid C++;\n")
foreach(iteration IN ITEMS 1 2)
    execute_process(COMMAND "${TOOL}"
        --description "${WORK_DIR}/output/sample.description.json"
        --output-dir "${WORK_DIR}/output" --name sample --prefix Sample --generate Swig
        RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE errors TIMEOUT 30)
    if(NOT result EQUAL 0 OR NOT EXISTS "${WORK_DIR}/output/sample.i")
        message(FATAL_ERROR "Saved-description generation failed: ${result}\n${log}\n${errors}")
    endif()
    foreach(extension IN ITEMS description.json d)
        file(SHA256 "${WORK_DIR}/output/sample.${extension}" current_hash)
        file(TIMESTAMP "${WORK_DIR}/output/sample.${extension}" current_time "%s")
        if(NOT current_hash STREQUAL original_hash_${extension} OR
           NOT current_time STREQUAL original_time_${extension})
            message(FATAL_ERROR "Rendering changed its ${extension} input")
        endif()
    endforeach()
    file(SHA256 "${WORK_DIR}/output/sample.i" current_header)
    if(iteration EQUAL 1)
        set(original_header "${current_header}")
    elseif(NOT current_header STREQUAL original_header)
        message(FATAL_ERROR "Repeated generation changed output")
    endif()
endforeach()

file(SHA256 "${WORK_DIR}/output/.sample.outputs.json" original_inventory)
execute_process(COMMAND "${TOOL}"
    --description "${WORK_DIR}/output/sample.description.json"
    --output-dir "${WORK_DIR}/output" --name sample
    RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE errors TIMEOUT 30)
if(NOT result EQUAL 0 OR NOT EXISTS "${WORK_DIR}/output/sample.i")
    message(FATAL_ERROR "No-generation replay retired renderer output: ${result}\n${log}\n${errors}")
endif()
file(SHA256 "${WORK_DIR}/output/sample.i" current_header)
file(SHA256 "${WORK_DIR}/output/.sample.outputs.json" current_inventory)
if(NOT current_header STREQUAL original_header OR NOT current_inventory STREQUAL original_inventory)
    message(FATAL_ERROR "No-generation replay changed renderer output or inventory")
endif()

# The same admission gate protects saved inputs before any output is published.
file(READ "${WORK_DIR}/output/sample.description.json" _entropy_saved)
string(JSON _entropy_declaration_count LENGTH "${_entropy_saved}" declarations)
math(EXPR _entropy_declaration_last "${_entropy_declaration_count} - 1")
foreach(_entropy_index RANGE ${_entropy_declaration_last})
    string(JSON _entropy_qualified GET "${_entropy_saved}" declarations ${_entropy_index} qualified)
    if(_entropy_qualified STREQUAL Value)
        set(_entropy_value_index "${_entropy_index}")
    endif()
endforeach()
foreach(_entropy_mutation IN ITEMS field_name field_type fields selected_destructor)
    set(_entropy_malformed "${_entropy_saved}")
    if(_entropy_mutation STREQUAL field_name)
        string(JSON _entropy_malformed SET "${_entropy_malformed}" declarations ${_entropy_value_index} fields 0 name 42)
    elseif(_entropy_mutation STREQUAL field_type)
        string(JSON _entropy_malformed REMOVE "${_entropy_malformed}" declarations ${_entropy_value_index} fields 0 type)
    elseif(_entropy_mutation STREQUAL fields)
        string(JSON _entropy_malformed SET "${_entropy_malformed}" declarations ${_entropy_value_index} fields 42)
    else()
        string(JSON _entropy_malformed SET "${_entropy_malformed}" declarations ${_entropy_value_index}
            destructor id "\"destructor:Missing\"")
    endif()
    file(WRITE "${WORK_DIR}/${_entropy_mutation}.json" "${_entropy_malformed}")
    execute_process(COMMAND "${TOOL}" --description "${WORK_DIR}/${_entropy_mutation}.json"
        --output-dir "${WORK_DIR}/malformed-${_entropy_mutation}" --name invalid --prefix Invalid --generate Swig
        RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE errors TIMEOUT 30)
    if(result EQUAL 0 OR EXISTS "${WORK_DIR}/malformed-${_entropy_mutation}/invalid.i")
        message(FATAL_ERROR "Malformed ${_entropy_mutation} replay succeeded or published files: ${log}\n${errors}")
    endif()
endforeach()

# A failed parse must leave previously published bindings intact.
execute_process(COMMAND "${TOOL}"
    --response-file "${WORK_DIR}/flags.rsp" --header-list "${WORK_DIR}/headers.txt"
    --output-dir "${WORK_DIR}/output" --source-root "${WORK_DIR}" --name sample
    --select entropy::class --prefix Sample --generate Swig
    RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE errors TIMEOUT 30)
file(SHA256 "${WORK_DIR}/output/sample.i" current_header)
if(result EQUAL 0 OR NOT current_header STREQUAL original_header)
    message(FATAL_ERROR "Failed parse succeeded or replaced published bindings: ${log}\n${errors}")
endif()

# Replay enforces the schema's value keywords, so a value out of range or missing its encoding is rejected before output.
file(WRITE "${WORK_DIR}/Mutants.h"
    "enum Mode { One = 1 };\n"
    "struct [[clang::annotate(\"entropy::class\")]] Text {\n"
    "    [[clang::annotate(\"entropy::field\")]] const char* label = \"hello\";\n"
    "    [[clang::annotate(\"entropy::field\")]] Mode mode = One;\n"
    "};\n")
file(WRITE "${WORK_DIR}/mutant-headers.txt" "${WORK_DIR}/Mutants.h\n")
execute_process(COMMAND "${TOOL}"
    --response-file "${WORK_DIR}/flags.rsp" --header-list "${WORK_DIR}/mutant-headers.txt"
    --output-dir "${WORK_DIR}/mutants" --source-root "${WORK_DIR}" --name sample
    --select entropy::class --describe-only
    RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE errors TIMEOUT 30)

if(NOT result EQUAL 0)
    message(FATAL_ERROR "Mutant description failed: ${result}\n${log}\n${errors}")
endif()

file(READ "${WORK_DIR}/mutants/sample.description.json" _entropy_mutants)
string(JSON _entropy_declaration_count LENGTH "${_entropy_mutants}" declarations)
math(EXPR _entropy_declaration_last "${_entropy_declaration_count} - 1")
foreach(_entropy_index RANGE ${_entropy_declaration_last})
    string(JSON _entropy_qualified GET "${_entropy_mutants}" declarations ${_entropy_index} qualified)

    if(_entropy_qualified STREQUAL Text)
        set(_entropy_text_index "${_entropy_index}")
    elseif(_entropy_qualified STREQUAL Mode)
        set(_entropy_mode_index "${_entropy_index}")
    endif()
endforeach()

foreach(_entropy_mutation IN ITEMS control code_units_maximum code_units_minimum conversion_range_minimum encoding_missing)
    set(_entropy_malformed "${_entropy_mutants}")

    if(_entropy_mutation STREQUAL code_units_maximum)
        string(JSON _entropy_malformed SET "${_entropy_malformed}"
            declarations ${_entropy_text_index} fields 0 default value code_units 0 300)
    elseif(_entropy_mutation STREQUAL code_units_minimum)
        string(JSON _entropy_malformed SET "${_entropy_malformed}"
            declarations ${_entropy_text_index} fields 0 default value code_units 0 -1)
    elseif(_entropy_mutation STREQUAL conversion_range_minimum)
        string(JSON _entropy_malformed SET "${_entropy_malformed}"
            declarations ${_entropy_mode_index} conversion_range min "\"not-a-number\"")
    elseif(_entropy_mutation STREQUAL encoding_missing)
        string(JSON _entropy_malformed REMOVE "${_entropy_malformed}"
            declarations ${_entropy_text_index} fields 0 default value encoding)
    endif()

    file(WRITE "${WORK_DIR}/mutant-${_entropy_mutation}.json" "${_entropy_malformed}")
    execute_process(COMMAND "${TOOL}" --description "${WORK_DIR}/mutant-${_entropy_mutation}.json"
        --output-dir "${WORK_DIR}/mutant-${_entropy_mutation}" --name mutant --prefix Mutant --generate Swig
        RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE errors TIMEOUT 30)

    if(_entropy_mutation STREQUAL control)
        if(NOT result EQUAL 0 OR NOT EXISTS "${WORK_DIR}/mutant-control/mutant.i")
            message(FATAL_ERROR "The unmutated description was rejected: ${result}\n${log}\n${errors}")
        endif()
    elseif(result EQUAL 0 OR EXISTS "${WORK_DIR}/mutant-${_entropy_mutation}/mutant.i")
        message(FATAL_ERROR "Mutation ${_entropy_mutation} was accepted or published files: ${log}\n${errors}")
    endif()
endforeach()
