# Unit output cases: shared baseline folders, retired outputs, clang-tidy edges and the manifest's tool set
# usage: cmake -DTOOL=<entropy-reflect> -DSWIG=<swig> -DSOURCE_DIR=<EntropyCore> -DWORK_DIR=<scratch> -DGENERATOR=<name> -DCXX=<compiler> -DNINJA=<ninja> -DCLANG_TIDY=<clang-tidy> -DTRIPLE=<parse triple> -P CheckUnitOutputs.cmake
foreach(required IN ITEMS TOOL SWIG SOURCE_DIR WORK_DIR GENERATOR CXX NINJA CLANG_TIDY)
    if("${${required}}" STREQUAL "")
        message(FATAL_ERROR "Missing test parameter ${required}")
    endif()
endforeach()

# The baseline compares the parse triple with the published one, so the caller supplies the tool's own.
if("${TRIPLE}" STREQUAL "")
    message(FATAL_ERROR "Missing test parameter TRIPLE")
endif()

set(project "${WORK_DIR}/project")
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${project}/headers" "${project}/extra")

foreach(stem IN ITEMS Alpha Beta Gamma More)
    string(TOLOWER "${stem}" lower_stem)
    file(WRITE "${project}/headers/${stem}.h"
"#pragma once

#include \"TypeSystem/Annotations.h\"

namespace unit_${lower_stem} {

struct ENTROPY_CLASS() ${stem} {
    ENTROPY_FIELD() int value = 0;

    ENTROPY_FUNCTION() int twice() const;
};

}  // namespace unit_${lower_stem}
")
endforeach()

file(WRITE "${project}/Owner.cpp" "int unitOutputsOwner() {\n    return 0;\n}\n")
file(WRITE "${project}/extra/set.jsonc" "{\"format_version\":1,\"view\":\"Reflect\"}")
file(WRITE "${project}/extra/note.h.inja" "// note\n")

file(WRITE "${project}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.28)
project(UnitOutputs LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
add_executable(entropy-reflect IMPORTED GLOBAL)
set_target_properties(entropy-reflect PROPERTIES IMPORTED_LOCATION "${TOOL}"
    ENTROPY_REFLECT_MODULE_DIR "${SOURCE_DIR}/tools/entropy-reflect/modules")
include("${SOURCE_DIR}/cmake/EntropyReflect.cmake")

add_library(owner STATIC Owner.cpp)
target_include_directories(owner PRIVATE "${SOURCE_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}/headers")

set(fx_headers)

string(REPLACE "," ";" fx_stems "${FX_HEADERS}")

foreach(stem IN LISTS fx_stems)
    list(APPEND fx_headers "${CMAKE_CURRENT_SOURCE_DIR}/headers/${stem}.h")
endforeach()

set(fx_templates)

if(WITH_NOTE)
    set(fx_templates TEMPLATES extra)
endif()

entropy_reflect(owner NAME fx PREFIX Fx HEADERS ${fx_headers}
    SELECT entropy::class entropy::function entropy::field GENERATE C ${fx_templates}
    PARSE_DEFINE ENTROPY_REFLECT_PARSE SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/headers"
    BASELINE_DIR "${BASELINE_DIR}" BASELINE_TRIPLE "${TRIPLE}" TRIPLE "${TRIPLE}"
    COMPAT "${CMAKE_CURRENT_BINARY_DIR}/fx.compat.json")
entropy_reflect(owner NAME fx_more PREFIX FxMore HEADERS "${CMAKE_CURRENT_SOURCE_DIR}/headers/More.h"
    SELECT entropy::class entropy::function entropy::field GENERATE C
    PARSE_DEFINE ENTROPY_REFLECT_PARSE SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/headers"
    BASELINE_DIR "${BASELINE_DIR}" BASELINE_TRIPLE "${TRIPLE}" TRIPLE "${TRIPLE}"
    COMPAT "${CMAKE_CURRENT_BINARY_DIR}/fx_more.compat.json")
]=])

function(run_cmake result_variable output_variable)
    execute_process(COMMAND "${CMAKE_COMMAND}" ${ARGN} WORKING_DIRECTORY "${WORK_DIR}"
        TIMEOUT 240 RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    set(${result_variable} "${result}" PARENT_SCOPE)
    set(${output_variable} "${output}\n${error}" PARENT_SCOPE)
endfunction()

function(configure case_name build_type)
    set(generator_arguments -G "${GENERATOR}")

    if(NOT GENERATOR_PLATFORM STREQUAL "")
        list(APPEND generator_arguments -A "${GENERATOR_PLATFORM}")
    endif()

    if(NOT GENERATOR_TOOLSET STREQUAL "")
        list(APPEND generator_arguments -T "${GENERATOR_TOOLSET}")
    endif()

    run_cmake(result output ${generator_arguments} -S "${project}" -B "${WORK_DIR}/${case_name}/build"
        "-DTOOL=${TOOL}" "-DSOURCE_DIR=${SOURCE_DIR}" "-DTRIPLE=${TRIPLE}" "-DCMAKE_CXX_COMPILER=${CXX}"
        "-DENTROPY_REFLECT_SWIG_EXECUTABLE=${SWIG}" "-DCMAKE_BUILD_TYPE=${build_type}"
        "-DBASELINE_DIR=${WORK_DIR}/${case_name}/baseline" ${ARGN})

    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${case_name}: configure failed (${result})\n${output}")
    endif()
endfunction()

function(build_target case_name target result_variable output_variable)
    run_cmake(result output --build "${WORK_DIR}/${case_name}/build" --config Release --target ${target})
    set(${result_variable} "${result}" PARENT_SCOPE)
    set(${output_variable} "${output}" PARENT_SCOPE)
endfunction()

function(build_passes case_name target)
    build_target("${case_name}" "${target}" result output)

    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${case_name}: building ${target} failed (${result})\n${output}")
    endif()
endfunction()

function(build_reports case_name target expected_regex)
    build_target("${case_name}" "${target}" result output)

    if(result EQUAL 0 OR NOT output MATCHES "${expected_regex}")
        message(FATAL_ERROR "${case_name}: ${target} must fail naming '${expected_regex}' (${result})\n${output}")
    endif()
endfunction()

function(expect_file case_name path should_exist)
    if(should_exist AND NOT EXISTS "${path}")
        message(FATAL_ERROR "${case_name}: expected ${path}")
    endif()

    if(NOT should_exist AND EXISTS "${path}")
        message(FATAL_ERROR "${case_name}: ${path} must not exist")
    endif()
endfunction()

# One baseline folder holds both units; each unit's VERIFY and PUBLISH touch only the files it lists.
function(case_shared_baseline)
    set(case_name SharedBaseline)
    set(baseline "${WORK_DIR}/${case_name}/baseline")
    configure("${case_name}" Release -DFX_HEADERS=Alpha,Beta -DWITH_NOTE=OFF)

    build_passes("${case_name}" fx_compat_update)
    build_passes("${case_name}" fx_generated_check)
    expect_file("${case_name}" "${baseline}/fx.h" TRUE)

    build_passes("${case_name}" fx_more_compat_update)
    build_passes("${case_name}" fx_more_generated_check)
    build_passes("${case_name}" fx_generated_check)
    expect_file("${case_name}" "${baseline}/fx.h" TRUE)
    expect_file("${case_name}" "${baseline}/fx_more.h" TRUE)
endfunction()

# A removed template set leaves its baseline file behind; VERIFY reports it and PUBLISH removes it.
function(case_removed_template_set)
    set(case_name RemovedTemplateSet)
    set(baseline "${WORK_DIR}/${case_name}/baseline")
    configure("${case_name}" Release -DFX_HEADERS=Alpha,Beta -DWITH_NOTE=ON)

    build_passes("${case_name}" fx_compat_update)
    expect_file("${case_name}" "${baseline}/fx.note.h" TRUE)

    configure("${case_name}" Release -DFX_HEADERS=Alpha,Beta -DWITH_NOTE=OFF)
    build_passes("${case_name}" owner)
    build_reports("${case_name}" fx_generated_check "fx[.]note[.]h")

    build_passes("${case_name}" fx_compat_update)
    expect_file("${case_name}" "${baseline}/fx.note.h" FALSE)
    build_passes("${case_name}" fx_generated_check)
endfunction()

# A seam of the previous build that the current header list no longer has is removed by the next build.
function(case_stale_seam)
    set(case_name StaleSeam)
    set(output_directory "${WORK_DIR}/${case_name}/build/entropy_reflect/fx/Release/baseline")
    configure("${case_name}" Release -DFX_HEADERS=Alpha,Beta,Gamma -DWITH_NOTE=OFF)

    build_passes("${case_name}" owner)
    expect_file("${case_name}" "${output_directory}/fx_Gamma.cpp" TRUE)

    configure("${case_name}" Release -DFX_HEADERS=Alpha,Beta -DWITH_NOTE=OFF)
    build_passes("${case_name}" owner)

    foreach(extension IN ITEMS h cpp i)
        expect_file("${case_name}" "${output_directory}/fx_Gamma.${extension}" FALSE)
    endforeach()
endfunction()

# Generated compiled sources never carry the clang-tidy command, at Release and with an empty build type.
function(case_clang_tidy build_type case_name)
    string(REPLACE "|" ";" ninja_tools "${NINJA_TOOLS}")
    run_cmake(result output -G Ninja -S "${project}" -B "${WORK_DIR}/${case_name}/build"
        "-DCMAKE_MAKE_PROGRAM=${NINJA}" "-DTOOL=${TOOL}" "-DSOURCE_DIR=${SOURCE_DIR}" "-DTRIPLE=${TRIPLE}"
        ${ninja_tools} "-DCMAKE_CXX_CLANG_TIDY=${CLANG_TIDY}" "-DCMAKE_BUILD_TYPE=${build_type}"
        "-DENTROPY_REFLECT_SWIG_EXECUTABLE=${SWIG}" "-DBASELINE_DIR=${WORK_DIR}/${case_name}/baseline"
        -DFX_HEADERS=Alpha,Beta -DWITH_NOTE=ON)

    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${case_name}: configure failed (${result})\n${output}")
    endif()

    file(READ "${WORK_DIR}/${case_name}/build/build.ninja" ninja_text)
    string(REPLACE "\\" "/" ninja_text "${ninja_text}")
    string(REPLACE ";" "<semicolon>" ninja_text "${ninja_text}")
    string(REPLACE "[" "<open>" ninja_text "${ninja_text}")
    string(REPLACE "]" "<close>" ninja_text "${ninja_text}")
    string(REGEX MATCHALL "\nbuild [^\n]*[.]cpp[.]obj?:[^\n]*(\n  [^\n]*)*" edges "${ninja_text}")
    set(generated_count 0)
    set(owner_tidy FALSE)

    foreach(edge IN LISTS edges)
        string(REGEX MATCH "^\nbuild [^:]*" edge_output "${edge}")

        if(edge_output MATCHES "/entropy_reflect/")
            math(EXPR generated_count "${generated_count} + 1")

            if(edge MATCHES "--tidy=")
                message(FATAL_ERROR "${case_name}: a generated source edge carries --tidy=\n${edge}")
            endif()
        elseif(edge MATCHES "Owner[.]cpp" AND edge MATCHES "--tidy=")
            set(owner_tidy TRUE)
        endif()
    endforeach()

    if(generated_count EQUAL 0)
        message(FATAL_ERROR "${case_name}: build.ninja has no generated compiled-source edge")
    endif()

    if(NOT owner_tidy)
        message(FATAL_ERROR "${case_name}: the ordinary Owner.cpp edge must carry --tidy=, or the case proves nothing")
    endif()
endfunction()

# The tool writes exactly the files its unit's manifest lists as tool outputs.
function(case_manifest_matches_tool)
    set(case_name ManifestSet)
    set(output_directory "${WORK_DIR}/${case_name}/build/entropy_reflect/fx/Release/baseline")
    configure("${case_name}" Release -DFX_HEADERS=Alpha,Beta -DWITH_NOTE=ON)
    build_passes("${case_name}" owner)

    file(READ "${output_directory}/fx.manifest.json" manifest)
    set(listed "fx.manifest.json" "fx.manifest.previous.json" "fx.compat.json")
    string(JSON tool_count LENGTH "${manifest}" tool)
    math(EXPR last_tool "${tool_count} - 1")

    foreach(index RANGE ${last_tool})
        string(JSON tool_name GET "${manifest}" tool ${index})
        expect_file("${case_name}" "${output_directory}/${tool_name}" TRUE)
        list(APPEND listed "${tool_name}")
    endforeach()

    string(JSON host_count LENGTH "${manifest}" hosts)
    math(EXPR last_host "${host_count} - 1")

    foreach(host_index RANGE ${last_host})
        string(JSON host_name MEMBER "${manifest}" hosts ${host_index})
        string(JSON file_count LENGTH "${manifest}" hosts ${host_name})

        if(file_count GREATER 0)
            math(EXPR last_file "${file_count} - 1")

            foreach(file_index RANGE ${last_file})
                string(JSON host_file GET "${manifest}" hosts ${host_name} ${file_index})
                list(APPEND listed "${host_file}")
            endforeach()
        endif()
    endforeach()

    file(GLOB present RELATIVE "${output_directory}" "${output_directory}/*")

    foreach(name IN LISTS present)
        if(name MATCHES "[.](i|json|h|cpp)$" AND NOT name IN_LIST listed)
            message(FATAL_ERROR "${case_name}: ${name} is written but not listed by fx.manifest.json")
        endif()
    endforeach()
endfunction()

case_shared_baseline()
case_removed_template_set()
case_stale_seam()
case_clang_tidy(Release TidyRelease)
case_clang_tidy("" TidyEmptyType)
case_manifest_matches_tool()
