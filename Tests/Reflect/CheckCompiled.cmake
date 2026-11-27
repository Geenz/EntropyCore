# Builds one check through CheckBuild.cmake for an add_test site; SOURCES, INCLUDES and OPTIONS are |-separated.
# usage: cmake -DNAME=<target> -DKIND=<EXECUTABLE|OBJECT> -DSOURCES=<a|b> [-DINCLUDES=<a|b>] [-DOPTIONS=<a|b>]
#   [-DPROGRAM=<copy of the built program>] [-DEXPECT_FAILURE_REGEX=<regex>] -DWORK_DIR=<build tree> -DGENERATOR=<name>
#   -DGENERATOR_PLATFORM=<platform> -DGENERATOR_TOOLSET=<toolset> -DCXX=<compiler> -DCC=<compiler> -DMAKE_PROGRAM=<program> -P CheckCompiled.cmake
foreach(_entropy_variable IN ITEMS NAME KIND SOURCES WORK_DIR GENERATOR CXX)
    if("${${_entropy_variable}}" STREQUAL "")
        message(FATAL_ERROR "CheckCompiled: ${_entropy_variable} is required")
    endif()
endforeach()

include("${CMAKE_CURRENT_LIST_DIR}/CheckBuild.cmake")

string(REPLACE "|" ";" _entropy_sources "${SOURCES}")
string(REPLACE "|" ";" _entropy_includes "${INCLUDES}")
string(REPLACE "|" ";" _entropy_options "${OPTIONS}")
entropy_reflect_check_build("${NAME}" "${KIND}"
    SOURCES ${_entropy_sources} INCLUDES ${_entropy_includes} OPTIONS ${_entropy_options}
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output PROGRAM_VARIABLE _entropy_program)

if(NOT "${EXPECT_FAILURE_REGEX}" STREQUAL "")
    if("${_entropy_result}" STREQUAL "0")
        message(FATAL_ERROR "CheckCompiled: ${NAME} built but was expected to fail")
    endif()

    if(NOT "${_entropy_output}" MATCHES "${EXPECT_FAILURE_REGEX}")
        message(FATAL_ERROR "CheckCompiled: ${NAME} failed without matching '${EXPECT_FAILURE_REGEX}'\n${_entropy_output}")
    endif()

    return()
endif()

if(NOT "${_entropy_result}" STREQUAL "0")
    message(FATAL_ERROR "CheckCompiled: ${NAME} did not build (${_entropy_result})\n${_entropy_output}")
endif()

if(NOT "${PROGRAM}" STREQUAL "")
    get_filename_component(_entropy_program_directory "${PROGRAM}" DIRECTORY)
    file(MAKE_DIRECTORY "${_entropy_program_directory}")
    file(COPY_FILE "${_entropy_program}" "${PROGRAM}")
endif()
