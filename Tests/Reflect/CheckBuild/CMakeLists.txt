cmake_minimum_required(VERSION 3.28)
project(EntropyReflectCheckBuild LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS OFF)

if(MSVC)
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/EHsc>")
endif()

string(REPLACE "|" ";" check_options "${CHECK_OPTIONS}")

if(CHECK_KIND STREQUAL "EXECUTABLE")
    add_executable(${CHECK_NAME} ${CHECK_SOURCES})
elseif(CHECK_KIND STREQUAL "OBJECT")
    add_library(${CHECK_NAME} OBJECT ${CHECK_SOURCES})
else()
    message(FATAL_ERROR "CHECK_KIND must be EXECUTABLE or OBJECT, got '${CHECK_KIND}'")
endif()

target_include_directories(${CHECK_NAME} PRIVATE ${CHECK_INCLUDES})
target_compile_options(${CHECK_NAME} PRIVATE ${check_options})

if(CHECK_KIND STREQUAL "EXECUTABLE")
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/program-$<CONFIG>.cmake" CONTENT
"set(program [==[$<TARGET_FILE:${CHECK_NAME}>]==])
")
endif()
