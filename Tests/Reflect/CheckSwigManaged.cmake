foreach(required IN ITEMS TOOL SWIG SOURCE_DIR WORK_DIR CXX GENERATOR)
    if("${${required}}" STREQUAL "")
        message(FATAL_ERROR "CheckSwigManaged: ${required} is required")
    endif()
endforeach()

if("${DOTNET}" STREQUAL "")
    message(FATAL_ERROR "entropy-reflect host skipped: dotnet not found")
endif()

set(fixture "${SOURCE_DIR}/Tests/Reflect/Bind")
file(MAKE_DIRECTORY "${WORK_DIR}")

function(checked)
    execute_process(COMMAND ${ARGV} WORKING_DIRECTORY "${WORK_DIR}"
        TIMEOUT 180 RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)

    if(NOT "${result}" STREQUAL "0")
        message(FATAL_ERROR "Command failed (${result}): ${ARGV}\n${output}\n${error}")
    endif()
endfunction()

function(build_owner)
    execute_process(COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}/build" --config Release --target owner --verbose
        WORKING_DIRECTORY "${WORK_DIR}" TIMEOUT 180 RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)

    if(NOT "${result}" STREQUAL "0")
        message(FATAL_ERROR "Build of owner failed (${result})\n${output}\n${error}")
    endif()

    string(REPLACE "\\" "/" build_output "${output}${error}")
    set(build_output "${build_output}" PARENT_SCOPE)
endfunction()

function(managed_files result_variable directory)
    file(GLOB found LIST_DIRECTORIES false RELATIVE "${directory}" "${directory}/*.cs")
    list(SORT found)
    set(${result_variable} "${found}" PARENT_SCOPE)
endfunction()

set(generator_arguments -G "${GENERATOR}")

if(NOT GENERATOR_PLATFORM STREQUAL "")
    list(APPEND generator_arguments -A "${GENERATOR_PLATFORM}")
endif()

if(NOT GENERATOR_TOOLSET STREQUAL "")
    list(APPEND generator_arguments -T "${GENERATOR_TOOLSET}")
endif()

checked("${CMAKE_COMMAND}" ${generator_arguments} -S "${SOURCE_DIR}/Tests/Reflect/SwigComparison" -B "${WORK_DIR}/build"
    "-DFIXTURE=${fixture}" "-DCASE=SwigComparison" "-DTOOL=${TOOL}" "-DSOURCE_DIR=${SOURCE_DIR}"
    "-DENTROPY_REFLECT_SWIG_EXECUTABLE=${SWIG}" "-DCMAKE_BUILD_TYPE=Release" "-DCMAKE_CXX_COMPILER=${CXX}"
    "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}" "-DDOTNET=${DOTNET}")
include("${WORK_DIR}/build/run-Release.cmake")
set(managed_directory "${generated}/csharp")
build_owner()
managed_files(expected "${managed_directory}")
list(LENGTH expected expected_count)

if(expected_count LESS 2)
    message(FATAL_ERROR "SWIG produced too few managed files in ${managed_directory}: ${expected}")
endif()

# A build with nothing changed leaves the directory alone and does not invoke SWIG
string(REPLACE "\\" "/" swig_path "${SWIG}")
build_owner()
string(FIND "${build_output}" "${swig_path}" swig_invocation)

if(NOT swig_invocation EQUAL -1)
    message(FATAL_ERROR "Unchanged build invoked SWIG\n${build_output}")
endif()

list(GET expected 0 victim)
file(REMOVE "${managed_directory}/${victim}")
build_owner()
managed_files(actual "${managed_directory}")

if(NOT "${actual}" STREQUAL "${expected}")
    message(FATAL_ERROR "A deleted managed file was not regenerated: expected ${expected}, found ${actual}")
endif()

file(REMOVE_RECURSE "${managed_directory}")
build_owner()
managed_files(actual "${managed_directory}")

if(NOT "${actual}" STREQUAL "${expected}")
    message(FATAL_ERROR "A deleted managed directory was not regenerated: expected ${expected}, found ${actual}")
endif()

file(WRITE "${managed_directory}/Stale.cs" "// not a generated file\n")
build_owner()
managed_files(actual "${managed_directory}")

if(NOT "${actual}" STREQUAL "${expected}")
    message(FATAL_ERROR "A stale managed file was not cleared: expected ${expected}, found ${actual}")
endif()
