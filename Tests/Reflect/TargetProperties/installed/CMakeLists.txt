cmake_minimum_required(VERSION 3.28)
project(EntropyReflectInstalledArtifacts LANGUAGES CXX)

if(REFLECT_PACKAGE_DIR)
    if(REFLECT_DEPENDENCY_PREFIX)
        list(PREPEND CMAKE_PREFIX_PATH "${REFLECT_DEPENDENCY_PREFIX}")
    endif()
    if(EXISTING_REFLECT_ALIAS)
        add_executable(existing_reflect_tool EXCLUDE_FROM_ALL ../MockTool.cpp)
        add_executable(EntropyCore::ReflectTool ALIAS existing_reflect_tool)
        set_target_properties(existing_reflect_tool PROPERTIES
            ENTROPY_REFLECT_MODULE_DIR existing-modules
            ENTROPY_REFLECT_RESOURCE_DIR existing-resources
            ENTROPY_REFLECT_DEFAULT_TRIPLE existing-triple)
    endif()

    # A host-tool consumer must not discover compiler development dependencies.
    foreach(dependency IN ITEMS Clang inja nlohmann_json)
        set(CMAKE_DISABLE_FIND_PACKAGE_${dependency} TRUE)
    endforeach()
    find_package(EntropyReflect CONFIG REQUIRED COMPONENTS Tool
        PATHS "${REFLECT_PACKAGE_DIR}" NO_DEFAULT_PATH)
    if(NOT TARGET EntropyCore::ReflectTool OR TARGET EntropyCore::Reflect OR
        TARGET clangTooling OR TARGET pantor::inja OR TARGET nlohmann_json::nlohmann_json)
        message(FATAL_ERROR "Tool-only discovery loaded library development dependencies")
    endif()
    foreach(dependency IN ITEMS Clang inja nlohmann_json)
        unset(CMAKE_DISABLE_FIND_PACKAGE_${dependency})
    endforeach()

    # Loading the matching library export retains its tool. A standalone external
    # tool alias has no matching provider identity and must not be mixed with it.
    find_package(EntropyReflect CONFIG REQUIRED COMPONENTS Library
        PATHS "${REFLECT_PACKAGE_DIR}" NO_DEFAULT_PATH)
    find_package(EntropyReflect CONFIG REQUIRED
        PATHS "${REFLECT_PACKAGE_DIR}" NO_DEFAULT_PATH)
    if(NOT TARGET EntropyCore::Reflect OR NOT TARGET EntropyCore::ReflectTool)
        message(FATAL_ERROR "Library discovery did not expose both targets")
    endif()
    return()
endif()

find_package(Fixture CONFIG REQUIRED)
add_executable(installed_consumer ../Consumer.cpp)
target_link_libraries(installed_consumer PRIVATE Fixture::Owner)
if(GENERATE_EXTERNAL)
    find_package(FixtureSchema CONFIG REQUIRED)
    add_library(External STATIC ../Empty.cpp)
    target_sources(External PRIVATE Component.h)
    target_link_libraries(External PRIVATE Fixture::Owner)
    set_target_properties(External PROPERTIES ENTROPY_REFLECT_GENERATE_CSHARP ON ENTROPY_REFLECT_LIBRARY External)
    set_property(TARGET External PROPERTY FIXTURE_SCHEMA ON)
endif()
if(BASELINE_ONLY)
    add_library(Baseline STATIC ../Empty.cpp)
    target_compile_features(Baseline PRIVATE cxx_std_20)
    target_sources(Baseline PRIVATE Component.h)
    set(baseline "${CMAKE_CURRENT_BINARY_DIR}/baseline")
    file(MAKE_DIRECTORY "${baseline}")
    foreach(output IN ITEMS baseline.cpp baseline.h baseline.reflect.cpp baseline.reflect.h)
        file(WRITE "${baseline}/${output}" "// Existing generated baseline.\n")
    endforeach()
    set_target_properties(Baseline PROPERTIES ENTROPY_REFLECT_GENERATE_C ON
        ENTROPY_REFLECT_BASELINE_DIR "${baseline}" ENTROPY_REFLECT_BASELINE_TRIPLE fixture)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/baseline-sources.txt"
        CONTENT "$<TARGET_PROPERTY:Baseline,SOURCES>")
endif()
if(REQUIRE_CROSS AND NOT CMAKE_CROSSCOMPILING)
    message(FATAL_ERROR "Cross-compilation fixture did not enter cross mode")
endif()
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/host-discovery-$<CONFIG>.txt"
    CONTENT "$<TARGET_EXISTS:EntropyCore::ReflectTool>")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/description-$<CONFIG>.path"
    CONTENT "$<TARGET_GENEX_EVAL:Fixture::Owner,$<TARGET_PROPERTY:Fixture::Owner,ENTROPY_REFLECT_DESCRIPTION>>")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/schema-$<CONFIG>.path"
    CONTENT "$<TARGET_GENEX_EVAL:Fixture::Owner,$<TARGET_PROPERTY:Fixture::Owner,ENTROPY_REFLECT_GENERATOR_FixtureSchema_OUTPUTS>>")
