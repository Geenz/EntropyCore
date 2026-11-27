cmake_minimum_required(VERSION 3.28)
project(SwigConsumers LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_COMPILE_WARNING_AS_ERROR ON)

if(MSVC)
    add_compile_options(/W4)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_executable(entropy-reflect IMPORTED GLOBAL)
set_target_properties(entropy-reflect PROPERTIES IMPORTED_LOCATION "${TOOL}"
    ENTROPY_REFLECT_MODULE_DIR "${SOURCE_DIR}/tools/entropy-reflect/modules")
include("${SOURCE_DIR}/cmake/EntropyReflect.cmake")

if(NOT CASE)
    set(CASE SwigComparison)
endif()

foreach(list_variable IN ITEMS HEADERS OWNER_SOURCES LANGUAGES SELECT)
    string(REPLACE "|" ";" ${list_variable} "${${list_variable}}")
endforeach()

if(NOT DEFINED HEADERS OR HEADERS STREQUAL "")
    set(HEADERS "${FIXTURE}/${CASE}.h")

    if(CASE STREQUAL "SwigSeams")
        set(HEADERS)

        foreach(stem IN ITEMS Base A B Pump CycleX CycleY Empty Other)
            list(APPEND HEADERS "${FIXTURE}/SwigSeams${stem}.h")
        endforeach()
    endif()
endif()

if(NOT DEFINED OWNER_SOURCES OR OWNER_SOURCES STREQUAL "")
    set(OWNER_SOURCES "${FIXTURE}/${CASE}.cpp")
endif()

if(NOT DEFINED DRIVER AND EXISTS "${FIXTURE}/${CASE}.c")
    set(DRIVER "${FIXTURE}/${CASE}.c")
endif()

if(NOT DEFINED LANGUAGES OR LANGUAGES STREQUAL "")
    set(LANGUAGES C)

    if(DOTNET)
        list(APPEND LANGUAGES CSharp)
    endif()

    if(PYTHON)
        list(APPEND LANGUAGES Python)
    endif()
endif()

if(NOT DEFINED SELECT OR SELECT STREQUAL "")
    set(SELECT "entropy::class;entropy::function;entropy::field")
endif()

set(owner_type STATIC)
if(CASE STREQUAL "SwigSeams")
    set(owner_type SHARED)
endif()

add_library(owner ${owner_type} ${OWNER_SOURCES})
target_include_directories(owner PUBLIC "${FIXTURE}" "${SOURCE_DIR}/src")
set_target_properties(owner PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(CASE STREQUAL "SwigSeams")
    # Every seam's Python extension and the C# library share this one native copy.
    target_compile_definitions(owner PUBLIC FIXTURE_SHARED_OWNER)
    set_target_properties(owner PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native" LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native")
endif()

add_library(FixtureC SHARED)
target_link_libraries(FixtureC PRIVATE owner)
set_target_properties(FixtureC PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native")

entropy_reflect(owner NAME fixture PREFIX Fx LIBRARY FixtureC
    HEADERS ${HEADERS} SELECT ${SELECT} PARSE_DEFINE ENTROPY_REFLECT_PARSE GENERATE ${LANGUAGES}
    SOURCE_ROOT "${FIXTURE}")

if(CASE STREQUAL "SwigSeams")
    # A second unit listing two of the same headers: each unit re-emits them under its own namespace.
    entropy_reflect(owner NAME fixture_other PREFIX Fx LIBRARY FixtureC
        HEADERS "${FIXTURE}/SwigSeamsBase.h" "${FIXTURE}/SwigSeamsOther.h" SELECT ${SELECT}
        PARSE_DEFINE ENTROPY_REFLECT_PARSE GENERATE C
        SOURCE_ROOT "${FIXTURE}")

    if(PYTHON)
        # A split unit without C has no seam headers, so its umbrella header must not be published.
        # The target name stays short: its per-seam object paths must fit MSBuild's 260-character limit.
        add_library(py_owner SHARED ${OWNER_SOURCES})
        target_include_directories(py_owner PUBLIC "${FIXTURE}" "${SOURCE_DIR}/src")
        target_compile_definitions(py_owner PUBLIC FIXTURE_SHARED_OWNER PRIVATE owner_EXPORTS)
        entropy_reflect(py_owner NAME fixture_python_only PREFIX Fx
            HEADERS "${FIXTURE}/SwigSeamsBase.h" "${FIXTURE}/SwigSeamsOther.h" SELECT ${SELECT}
            PARSE_DEFINE ENTROPY_REFLECT_PARSE GENERATE Python
            SOURCE_ROOT "${FIXTURE}")
    endif()
endif()

get_target_property(c_sources owner ENTROPY_REFLECT_SOURCE)

# Each source path names its configuration directly, so every configuration lists its own file.
foreach(source IN LISTS c_sources)
    target_sources(FixtureC PRIVATE "${source}")
endforeach()

list(GET c_sources 0 c_source)
get_filename_component(generated "${c_source}" DIRECTORY)
set(include_directories)

foreach(source IN LISTS c_sources)
    get_filename_component(source_directory "${source}" DIRECTORY)
    list(APPEND include_directories "${source_directory}")
endforeach()

list(REMOVE_DUPLICATES include_directories)

set(python_only_line "")
if(TARGET py_owner)
    set(python_only_line "set(python_only_headers [==[$<TARGET_PROPERTY:py_owner,_ENTROPY_REFLECT_HEADERS>]==])\n")
endif()

set(c_program_line "set(c_program [==[]==])\n")
if(DRIVER)
    add_executable(c_consumer "${DRIVER}")
    set_target_properties(c_consumer PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native")
    target_include_directories(c_consumer PRIVATE ${include_directories})
    target_link_libraries(c_consumer PRIVATE FixtureC)
    set(c_program_line "set(c_program [==[$<TARGET_FILE:c_consumer>]==])\n")
endif()

file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/run-$<CONFIG>.cmake" CONTENT
"set(native [==[$<TARGET_FILE:FixtureC>]==])
${c_program_line}set(generated [==[${generated}]==])
set(owner_native [==[$<TARGET_FILE:owner>]==])
set(cs [==[$<TARGET_GENEX_EVAL:owner,$<TARGET_PROPERTY:owner,ENTROPY_REFLECT_GENERATOR_CSharp_OUTPUTS>>]==])
set(py [==[$<TARGET_GENEX_EVAL:owner,$<TARGET_PROPERTY:owner,ENTROPY_REFLECT_GENERATOR_Python_OUTPUTS>>]==])
${python_only_line}")
