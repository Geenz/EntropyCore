cmake_minimum_required(VERSION 3.28)
project(EntropyReflectTargetProperties LANGUAGES C CXX)

if(NOT CORE_SOURCE)
    message(FATAL_ERROR "CORE_SOURCE is required")
endif()

include("${CORE_SOURCE}/cmake/EntropyReflect.cmake")
# Runtime and host packages contain separate copies of the integration helper.
file(COPY "${CORE_SOURCE}/cmake/EntropyReflect.cmake" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/other-package")
include("${CMAKE_CURRENT_BINARY_DIR}/other-package/EntropyReflect.cmake")
add_executable(MockReflect MockTool.cpp)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/mock-tool-$<CONFIG>.path" CONTENT "$<TARGET_FILE:MockReflect>")
target_compile_features(MockReflect PRIVATE cxx_std_20)
add_executable(EntropyCore::ReflectTool ALIAS MockReflect)
if(IS_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/modules")
    set_property(TARGET MockReflect PROPERTY ENTROPY_REFLECT_MODULE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/modules")
else()
    set_property(TARGET MockReflect PROPERTY ENTROPY_REFLECT_MODULE_DIR "${CORE_SOURCE}/tools/entropy-reflect/modules")
endif()

# C# is downstream-owned. This fixture models its registration without requiring an SDK checkout.
set(mock_csharp_templates "${CMAKE_CURRENT_BINARY_DIR}/mock-csharp")
file(MAKE_DIRECTORY "${mock_csharp_templates}")
file(WRITE "${mock_csharp_templates}/set.jsonc"
    "{\"format_version\":1,\"view\":\"CSharp\",\"parent\":\"C\"}\n")
file(WRITE "${mock_csharp_templates}/cs.inja" "// Mock managed bindings.\n")
entropy_reflect_register_generator(NAME CSharp ENABLE_PROPERTY ENTROPY_REFLECT_GENERATE_CSHARP
    BINDING_MODULE TOOL_TARGET EntropyCore::ReflectTool TEMPLATE_DIR "${mock_csharp_templates}" REQUIRES C
    OUTPUTS bridge.cpp)

# A Tool-only SDK package exposes its host and registration without a CSharpModule library target.
add_executable(EntropyCanvasSDK::CSharpGen ALIAS MockReflect)
include("${CORE_SOURCE}/Tests/Reflect/Tests.cmake")
if(TARGET EntropyCanvasSDK::CSharpModule)
    message(FATAL_ERROR "The Tool-only registrar regression must not load the module library")
endif()
_entropy_register_reflect_tests("${CORE_SOURCE}" "${CMAKE_CURRENT_BINARY_DIR}/tool-only-tests")

# Registration is allowed before the SDK defines its in-tree host tool alias.
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/policy/nested")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/policy/nested/defaults.json" "{}\n")
entropy_reflect_register_generator(NAME FixtureSchema ENABLE_PROPERTY FIXTURE_SCHEMA
    TOOL_TARGET Fixture::SchemaGen TOOL_EXECUTABLE_VARIABLE FIXTURE_SCHEMA_EXECUTABLE OUTPUTS schema.usda
    PROFILE schema.jsonc PROFILE_PROPERTY FIXTURE_SCHEMA_PROFILE
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resource.txt" "${CMAKE_CURRENT_BINARY_DIR}/policy")
add_executable(MockSchema MockTool.cpp)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/mock-schema-$<CONFIG>.path" CONTENT "$<TARGET_FILE:MockSchema>")
target_compile_features(MockSchema PRIVATE cxx_std_20)
target_compile_definitions(MockSchema PRIVATE MOCK_NEUTRAL_GENERATOR)
add_executable(Fixture::SchemaGen ALIAS MockSchema)
entropy_reflect_register_generator(NAME FixtureSchema ENABLE_PROPERTY FIXTURE_SCHEMA
    TOOL_TARGET Fixture::SchemaGen TOOL_EXECUTABLE_VARIABLE FIXTURE_SCHEMA_EXECUTABLE OUTPUTS schema.usda
    PROFILE schema.jsonc PROFILE_PROPERTY FIXTURE_SCHEMA_PROFILE
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resource.txt" "${CMAKE_CURRENT_BINARY_DIR}/policy")

add_subdirectory(owner)

add_executable(consumer Consumer.cpp)
target_link_libraries(consumer PRIVATE Owner)

if(GUARDED_PROVIDER_CASE)
    add_library(GuardedProvider STATIC Empty.cpp)
    target_compile_features(GuardedProvider PRIVATE cxx_std_23)
    set_target_properties(GuardedProvider PROPERTIES ENTROPY_REFLECT ON
        ENTROPY_REFLECT_NAME guarded_provider ENTROPY_REFLECT_HEADERS owner/Api.h)

    set(provider_header "${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect/guarded_provider/Release/generated/guarded_provider.reflect.h")
    add_library(GuardedIncludes INTERFACE)
    target_include_directories(GuardedIncludes INTERFACE
        "$<$<COMPILE_LANGUAGE:CXX>:$<TARGET_PROPERTY:GuardedProvider,INTERFACE_INCLUDE_DIRECTORIES>>")
    add_library(GuardCycleA INTERFACE)
    add_library(GuardCycleB INTERFACE)
    target_link_libraries(GuardCycleA INTERFACE GuardCycleB)
    target_link_libraries(GuardCycleB INTERFACE GuardCycleA GuardedIncludes)
    _entropy_reflect_uses_language_guard(GuardCycleA fixture-cycle TRUE cycle_guarded)
    if(NOT cycle_guarded)
        message(FATAL_ERROR "Language guard behind a link cycle was missed")
    endif()
    add_library(PlainIncludes INTERFACE)

    foreach(guarded_name IN ITEMS Direct Transitive Plain)
        string(TOLOWER "${guarded_name}" guarded_lower)
        add_library(Guarded${guarded_name} STATIC Empty.cpp)
        target_compile_features(Guarded${guarded_name} PRIVATE cxx_std_23)
        set_target_properties(Guarded${guarded_name} PROPERTIES ENTROPY_REFLECT ON
            ENTROPY_REFLECT_NAME "guarded_${guarded_lower}" ENTROPY_REFLECT_HEADERS "owner/Api.h;${provider_header}")
    endforeach()

    target_include_directories(GuardedDirect PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:$<TARGET_PROPERTY:GuardedProvider,INTERFACE_INCLUDE_DIRECTORIES>>")
    add_library(GuardedNativeConsumer STATIC Empty.cpp)
    target_include_directories(GuardedNativeConsumer PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:$<TARGET_PROPERTY:GuardedProvider,INTERFACE_INCLUDE_DIRECTORIES>>")
    add_dependencies(GuardedNativeConsumer GuardedProvider)
    target_link_libraries(GuardedTransitive PRIVATE GuardedIncludes)
    target_include_directories(GuardedPlain PRIVATE
        "$<TARGET_PROPERTY:GuardedProvider,INTERFACE_INCLUDE_DIRECTORIES>")
    target_link_libraries(GuardedPlain PRIVATE
        "$<IF:$<TARGET_EXISTS:Fixture::Missing>,Fixture::Missing,PlainIncludes>")
    add_subdirectory(guarded-local)

    if(NOT GUARDED_PROVIDER_MISSING_EDGE)
        add_dependencies(GuardedDirect GuardedProvider)
        add_dependencies(GuardedTransitive GuardedProvider)
    endif()
endif()

foreach(bits RANGE 0 7)
    math(EXPR reflect "${bits} & 1")
    math(EXPR c "${bits} & 2")
    math(EXPR csharp "${bits} & 4")
    add_library(matrix${bits} STATIC Empty.cpp)
    target_sources(matrix${bits} PRIVATE owner/Api.h)
    target_compile_features(matrix${bits} PRIVATE cxx_std_23)
    set_target_properties(matrix${bits} PROPERTIES ENTROPY_REFLECT "${reflect}"
        ENTROPY_REFLECT_GENERATE_C "${c}" ENTROPY_REFLECT_GENERATE_CSHARP "${csharp}"
        ENTROPY_REFLECT_LIBRARY "matrix${bits}")
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/matrix${bits}-$<CONFIG>.requests"
        CONTENT "$<TARGET_PROPERTY:matrix${bits},ENTROPY_REFLECT>;$<TARGET_PROPERTY:matrix${bits},ENTROPY_REFLECT_GENERATE_C>;$<TARGET_PROPERTY:matrix${bits},ENTROPY_REFLECT_GENERATE_CSHARP>\n")
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/matrix${bits}-$<CONFIG>.sources"
        CONTENT "$<TARGET_GENEX_EVAL:matrix${bits},$<TARGET_PROPERTY:matrix${bits},SOURCES>>")
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/matrix${bits}-$<CONFIG>.c-outputs"
        CONTENT "$<TARGET_GENEX_EVAL:matrix${bits},$<TARGET_PROPERTY:matrix${bits},ENTROPY_REFLECT_GENERATOR_C_OUTPUTS>>")
endforeach()

# A schema-only owner supplies reflection facts without requesting native accessor tables.
add_library(SchemaOnly STATIC Empty.cpp)
target_sources(SchemaOnly PRIVATE owner/Api.h)
target_compile_features(SchemaOnly PRIVATE cxx_std_23)
set_property(TARGET SchemaOnly PROPERTY FIXTURE_SCHEMA ON)

# Eager integration consumes capability properties set before the call.
add_library(Eager STATIC Empty.cpp)
target_compile_features(Eager PRIVATE cxx_std_23)
set_property(TARGET Eager PROPERTY ENTROPY_REFLECT_GENERATE_C ON)
entropy_reflect(Eager NAME eager PREFIX Eager HEADERS owner/Api.h GENERATE C)
if(LATE_PARSE_INPUTS)
    set_property(TARGET Eager APPEND PROPERTY ENTROPY_REFLECT_HEADERS late.h)
    set_property(TARGET Eager APPEND PROPERTY ENTROPY_REFLECT_PARSE_DEFINE RC4_LATE_PARSE)
    set_property(TARGET Eager APPEND PROPERTY ENTROPY_REFLECT_DESCRIBE FixtureLate)
endif()
if(LATE_BINDING_REQUEST)
    set_property(TARGET Eager PROPERTY ENTROPY_REFLECT_GENERATE_CSHARP ON)
endif()

if(LATE_REFLECTION_REQUEST)
    add_library(LateReflection STATIC Empty.cpp)
    target_compile_features(LateReflection PRIVATE cxx_std_23)
    entropy_reflect(LateReflection NAME late_reflection PREFIX LateReflection HEADERS owner/Api.h GENERATE C)
    set_property(TARGET LateReflection PROPERTY ENTROPY_REFLECT_GENERATE_C ON)
endif()

# Separate APIs on one owner retain the capabilities supplied by earlier calls.
add_library(EagerMultiple STATIC Empty.cpp)
target_compile_features(EagerMultiple PRIVATE cxx_std_23)
entropy_reflect(EagerMultiple NAME eager_first PREFIX EagerFirst LIBRARY EagerMultiple HEADERS owner/Api.h GENERATE CSharp)
entropy_reflect(EagerMultiple NAME eager_second PREFIX EagerSecond HEADERS owner/Api.h GENERATE Reflect)
set_property(TARGET EagerMultiple PROPERTY ENTROPY_REFLECT_GENERATE_CSHARP ON)

add_library(TemplateFree STATIC Empty.cpp)
target_compile_features(TemplateFree PRIVATE cxx_std_23)
entropy_reflect(TemplateFree NAME template_free PREFIX TemplateFree HEADERS owner/Api.h GENERATE TemplateFree)

# The header lies outside the chosen source root and an include directory reaches it. Each target writes that
# directory in a different form, and only the build-time parse decides whether the header can be spelled.
if(OUTSIDE_SOURCE_ROOT)
    set(outside_directory "${CMAKE_CURRENT_SOURCE_DIR}/owner")
    add_library(OutsideInterface INTERFACE)
    target_include_directories(OutsideInterface INTERFACE "${outside_directory}")
    string(REPLACE "," "$<COMMA>" outside_literal "${outside_directory}")
    set(outside_names Plain BuildInterface ConfigNested TargetProperty ParentPath ConfigGuard)
    set(outside_entries
        "${outside_directory}"
        "$<BUILD_INTERFACE:${outside_literal}>"
        "${outside_directory}$<$<STREQUAL:$<CONFIG>,Release>:>"
        "$<TARGET_PROPERTY:OutsideInterface,INTERFACE_INCLUDE_DIRECTORIES>"
        "$<PATH:GET_PARENT_PATH,${outside_literal}/Api.h>"
        "$<$<CONFIG:Release>:${outside_literal}>")
    foreach(outside_name outside_entry IN ZIP_LISTS outside_names outside_entries)
        add_library(Outside${outside_name} STATIC Empty.cpp)
        target_compile_features(Outside${outside_name} PRIVATE cxx_std_23)
        target_include_directories(Outside${outside_name} PRIVATE "${outside_entry}")
        set_target_properties(Outside${outside_name} PROPERTIES ENTROPY_REFLECT ON ENTROPY_REFLECT_HEADERS owner/Api.h
            ENTROPY_REFLECT_SOURCE_ROOT installed)
    endforeach()
    add_library(OutsideOption STATIC Empty.cpp)
    target_compile_features(OutsideOption PRIVATE cxx_std_23)
    target_compile_options(OutsideOption PRIVATE "-I${outside_directory}")
    set_target_properties(OutsideOption PROPERTIES ENTROPY_REFLECT ON ENTROPY_REFLECT_HEADERS owner/Api.h
        ENTROPY_REFLECT_SOURCE_ROOT installed)
endif()

# A target that consumes the description's generated artifact without linking a runtime library.
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/schema-$<CONFIG>.path"
    CONTENT "$<TARGET_GENEX_EVAL:Owner,$<TARGET_PROPERTY:Owner,ENTROPY_REFLECT_GENERATOR_FixtureSchema_OUTPUTS>>")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/tracked-$<CONFIG>.paths"
    CONTENT "$<TARGET_GENEX_EVAL:Owner,$<TARGET_PROPERTY:Owner,_ENTROPY_REFLECT_ALL_OUTPUTS>>")
add_custom_target(package_schema
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_GENEX_EVAL:Owner,$<TARGET_PROPERTY:Owner,ENTROPY_REFLECT_GENERATOR_FixtureSchema_OUTPUTS>>"
        "${CMAKE_CURRENT_BINARY_DIR}/packaged-$<CONFIG>.usda"
    DEPENDS "$<TARGET_GENEX_EVAL:Owner,$<TARGET_PROPERTY:Owner,ENTROPY_REFLECT_GENERATOR_FixtureSchema_OUTPUTS>>")

install(EXPORT OwnerTargets NAMESPACE Fixture:: DESTINATION lib/cmake/Fixture)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/FixtureConfig.cmake"
    "include(\"\${CMAKE_CURRENT_LIST_DIR}/OwnerTargets.cmake\")\n"
    "include(\"\${CMAKE_CURRENT_LIST_DIR}/EntropyReflect.cmake\")\n"
    "get_filename_component(_fixture_prefix \"\${CMAKE_CURRENT_LIST_DIR}/../../..\" ABSOLUTE)\n"
    "entropy_reflect_import_artifacts(TARGET Fixture::Owner PREFIX \"\${_fixture_prefix}\")\n")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/FixtureConfig.cmake"
    "${CORE_SOURCE}/cmake/EntropyReflectArtifacts.cmake" DESTINATION lib/cmake/Fixture)
set(helper_files
    "${CORE_SOURCE}/cmake/EntropyReflect.cmake"
    "${CORE_SOURCE}/cmake/EntropyReflectProperties.cmake"
    "${CORE_SOURCE}/cmake/EntropyReflectCompat.cmake"
    "${CORE_SOURCE}/cmake/EntropyReflectArtifacts.cmake")
install(FILES ${helper_files} DESTINATION lib/cmake/Fixture)
install(DIRECTORY "${CORE_SOURCE}/tools/entropy-reflect/modules/" DESTINATION lib/cmake/Fixture/modules
    FILES_MATCHING PATTERN "*.inja" PATTERN "*.jsonc")

# A small host package proves lazy discovery and cross-compilation ordering
# without making the build-graph fixture depend on LLVM.
install(TARGETS MockReflect RUNTIME DESTINATION bin)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/EntropyReflectConfig.cmake"
    "get_filename_component(_host_prefix \"\${CMAKE_CURRENT_LIST_DIR}/../../..\" ABSOLUTE)\n"
    "add_executable(EntropyCore::ReflectTool IMPORTED GLOBAL)\n"
    "set_target_properties(EntropyCore::ReflectTool PROPERTIES IMPORTED_LOCATION \"\${_host_prefix}/bin/MockReflect${CMAKE_EXECUTABLE_SUFFIX}\" ENTROPY_REFLECT_MODULE_DIR \"\${_host_prefix}/share/entropy-reflect/modules\")\n"
    "include(\"\${CMAKE_CURRENT_LIST_DIR}/EntropyReflect.cmake\")\n")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/EntropyReflectConfig.cmake" ${helper_files} DESTINATION lib/cmake/EntropyReflect)
install(DIRECTORY "${CORE_SOURCE}/tools/entropy-reflect/modules/" DESTINATION share/entropy-reflect/modules
    FILES_MATCHING PATTERN "*.inja" PATTERN "*.jsonc")

file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/EntropyCanvasCSharpGenConfig.cmake"
    "find_package(EntropyReflect CONFIG REQUIRED COMPONENTS Tool)\n"
    "get_filename_component(_csharp_prefix \"\${CMAKE_CURRENT_LIST_DIR}/../../..\" ABSOLUTE)\n"
    "entropy_reflect_register_generator(NAME CSharp ENABLE_PROPERTY ENTROPY_REFLECT_GENERATE_CSHARP BINDING_MODULE TOOL_TARGET EntropyCore::ReflectTool TEMPLATE_DIR \"\${_csharp_prefix}/share/mock-csharp\" REQUIRES C OUTPUTS bridge.cpp)\n")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/EntropyCanvasCSharpGenConfig.cmake"
    DESTINATION lib/cmake/EntropyCanvasCSharpGen)
install(DIRECTORY "${mock_csharp_templates}/" DESTINATION share/mock-csharp)

file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/FixtureSchemaConfig.cmake"
    "find_package(EntropyReflect CONFIG REQUIRED COMPONENTS Tool)\n"
    "entropy_reflect_register_generator(NAME FixtureSchema ENABLE_PROPERTY FIXTURE_SCHEMA TOOL_TARGET EntropyCore::ReflectTool OUTPUTS schema.usda PROFILE \"\${CMAKE_CURRENT_LIST_DIR}/schema.jsonc\" PROFILE_PROPERTY FIXTURE_SCHEMA_PROFILE)\n")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/FixtureSchemaConfig.cmake"
    "${CMAKE_CURRENT_SOURCE_DIR}/schema.jsonc" DESTINATION lib/cmake/FixtureSchema)
