# Shared step for the C shim fixtures: the SwigComparison project generates and builds the wrapper and the driver.
include("${CMAKE_CURRENT_LIST_DIR}/CheckBuild.cmake")

function(_entropy_run_c_fixture fixture label driver)
    get_filename_component(_entropy_check "${CMAKE_SCRIPT_MODE_FILE}" NAME_WE)
    foreach(_entropy_variable IN ITEMS TOOL SWIG SOURCE_DIR WORK_DIR CXX GENERATOR)
        if("${${_entropy_variable}}" STREQUAL "")
            message(FATAL_ERROR "${_entropy_check}: ${_entropy_variable} is required")
        endif()
    endforeach()

    set(_entropy_fixture "${SOURCE_DIR}/Tests/Reflect/Bind")
    file(MAKE_DIRECTORY "${WORK_DIR}")
    set(_entropy_owner "${WORK_DIR}/${fixture}-owner.cpp")
    file(WRITE "${_entropy_owner}" "#include \"${_entropy_fixture}/${fixture}.h\"\n")
    entropy_reflect_swig_case(${fixture} HEADERS "${_entropy_fixture}/${fixture}.h"
        OWNER_SOURCES "${_entropy_owner}" DRIVER "${_entropy_fixture}/${driver}" LANGUAGES C
        RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "${label} SWIG project failed (${_entropy_result})\n${_entropy_output}")
    endif()

    execute_process(COMMAND "${c_program}" TIMEOUT 30
        RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)
    if(NOT "${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "${label} consumer failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
    endif()
endfunction()

# Preserve this script's standalone overload check when the other fixture scripts include the shared steps.
if(CMAKE_CURRENT_LIST_FILE STREQUAL CMAKE_SCRIPT_MODE_FILE)
    _entropy_run_c_fixture(OverloadDispatch "Overload" OverloadSwigCheck.cpp)
    message("Selected overloads, virtual dispatch, value receivers and omitted defaults passed.")
endif()
