# Scratch project of EntropyReflect.CompatBaselineAfterConfigure, never added to the main build
# Every output, the compatibility baseline included, lives under its build tree
cmake_minimum_required(VERSION 3.28)
project(CompatBaselineProbe LANGUAGES CXX)

add_executable(entropy-reflect IMPORTED GLOBAL)
set_target_properties(entropy-reflect PROPERTIES IMPORTED_LOCATION "${ENTROPY_REFLECT_TOOL}")

add_library(probe STATIC)
set_target_properties(probe PROPERTIES CXX_STANDARD 20 CXX_EXTENSIONS OFF)

# The test changes the input without modifying its source fixture. Reconfiguration must preserve those edits.
get_filename_component(ANNOTATIONS_HEADER "${ENTROPY_REFLECT_MODULE}/../../src/TypeSystem/Annotations.h" ABSOLUTE)
if(NOT EXISTS "${CMAKE_CURRENT_BINARY_DIR}/ProbeInput.h")
    configure_file(Probe.h "${CMAKE_CURRENT_BINARY_DIR}/ProbeInput.h" @ONLY)
endif()
target_include_directories(probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")

# Reflection must use the same global/configuration flags, grouped target options, include paths and packing
# as the compiler. The spaces in the forced include's path must remain inside one argument.
set(_probe_define "-D")
set(_probe_force_include "-include")
set(_probe_packing "-fpack-struct=1")
if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set(_probe_define "/D")
    set(_probe_force_include "/FI")
    set(_probe_packing "/Zp1")
    set_property(TARGET probe PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
    target_compile_definitions(probe PRIVATE PROBE_DLL_RUNTIME "$<$<CONFIG:Debug>:PROBE_DEBUG_RUNTIME>")
endif()
string(APPEND CMAKE_CXX_FLAGS " ${_probe_define}PROBE_GLOBAL=11")
get_property(_probe_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_probe_multi_config)
    set(_probe_configs ${CMAKE_CONFIGURATION_TYPES})
else()
    set(_probe_configs ${CMAKE_BUILD_TYPE})
endif()
foreach(_probe_config IN LISTS _probe_configs)
    string(TOUPPER "${_probe_config}" _probe_upper_config)
    string(APPEND CMAKE_CXX_FLAGS_${_probe_upper_config} " ${_probe_define}PROBE_CONFIG=22")
endforeach()
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/forced include")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/forced include/Settings.h" "#define PROBE_FORCED 55\n")
target_compile_definitions(probe PRIVATE "PROBE_TEXT=\"target definitions\"")
target_compile_options(probe PRIVATE
    "SHELL:${_probe_define}PROBE_OPTION=33 ${_probe_define}PROBE_GROUPED=44"
    "SHELL:${_probe_force_include} \"${CMAKE_CURRENT_BINARY_DIR}/forced include/Settings.h\""
    "${_probe_packing}")

include("${ENTROPY_REFLECT_MODULE}")

if(NOT ENTROPY_REFLECT_BASELINE_TRIPLE)
    set(ENTROPY_REFLECT_BASELINE_TRIPLE "${ENTROPY_REFLECT_TRIPLE}")
endif()

entropy_reflect(probe
    NAME probe
    PREFIX Probe
    HEADERS "${CMAKE_CURRENT_BINARY_DIR}/ProbeInput.h"
    PARSE_DEFINE ENTROPY_REFLECT_PARSE
    SELECT entropy::class entropy::function entropy::field
    GENERATE C
    BASELINE_DIR "${CMAKE_CURRENT_BINARY_DIR}/baseline"
    BASELINE_TRIPLE "${ENTROPY_REFLECT_BASELINE_TRIPLE}"
    BASELINE_CONFIG "${ENTROPY_REFLECT_BASELINE_CONFIG}"
    TRIPLE "${ENTROPY_REFLECT_TRIPLE}"
    COMPAT "${CMAKE_CURRENT_BINARY_DIR}/probe.compat.json"
)

# Additional generation-only control; the integration provides probe_compat_check.
add_custom_target(probe_generate DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect/probe/$<CONFIG>/baseline/probe.h")
