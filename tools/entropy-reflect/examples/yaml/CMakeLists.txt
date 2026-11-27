cmake_minimum_required(VERSION 3.28)
project(EntropyReflectYamlExample LANGUAGES CXX)

find_package(EntropyReflect CONFIG REQUIRED)
find_package(yaml-cpp CONFIG REQUIRED)

get_target_property(_yaml_reflect_modules EntropyCore::ReflectTool ENTROPY_REFLECT_MODULE_DIR)
if(NOT _yaml_reflect_modules)
    message(FATAL_ERROR "EntropyReflect must provide its host module directory")
endif()

add_library(ComponentYaml STATIC ComponentYaml.cpp)
target_link_libraries(ComponentYaml PUBLIC EntropyCore::Reflect PRIVATE yaml-cpp::yaml-cpp)
target_include_directories(ComponentYaml PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(component-yaml main.cpp)
target_link_libraries(component-yaml PRIVATE ComponentYaml)
if(WIN32)
    find_package(LLVM CONFIG REQUIRED)
    target_include_directories(component-yaml SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
endif()

target_compile_definitions(component-yaml PRIVATE "ENTROPY_REFLECT_MODULE_DIR=u8\"${_yaml_reflect_modules}\"")

include(CTest)
if(BUILD_TESTING)
    add_executable(component-yaml-tests Tests.cpp)
    target_link_libraries(component-yaml-tests PRIVATE ComponentYaml yaml-cpp::yaml-cpp)
    target_compile_definitions(component-yaml-tests PRIVATE "ENTROPY_REFLECT_MODULE_DIR=u8\"${_yaml_reflect_modules}\"")
    add_test(NAME EntropyReflect.ComponentYaml COMMAND component-yaml-tests
        "${EntropyReflect_RESOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/test-output")
    set_tests_properties(EntropyReflect.ComponentYaml PROPERTIES TIMEOUT 120)
    add_test(NAME EntropyReflect.ComponentYamlUnicode COMMAND component-yaml-tests
        "${EntropyReflect_RESOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/test-output/组件")
    add_test(NAME EntropyReflect.ComponentYamlCommandLine COMMAND component-yaml
        "${CMAKE_CURRENT_BINARY_DIR}/test-output/组件/saved.description.json"
        MovementComponent "${CMAKE_CURRENT_BINARY_DIR}/test-output/组件/generated")
    set_tests_properties(EntropyReflect.ComponentYamlUnicode PROPERTIES
        FIXTURES_SETUP EntropyComponentYamlDescription TIMEOUT 120)
    set_tests_properties(EntropyReflect.ComponentYamlCommandLine PROPERTIES
        FIXTURES_REQUIRED EntropyComponentYamlDescription TIMEOUT 120)
endif()
