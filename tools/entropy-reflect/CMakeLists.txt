# entropy-reflect: host tool that generates the C API from ENTROPY_CLASS()/ENTROPY_FUNCTION() markers.
# It never links EntropyCore (it generates part of it); it compiles EntropyCore's std-only Logging sources itself.
# A dependency may already have acquired the installed host provider. Keep its
# library, executable and resources together rather than replacing half of it.
if(TARGET EntropyCore::Reflect OR TARGET EntropyCore::ReflectTool)
    if(NOT TARGET EntropyCore::Reflect OR NOT TARGET EntropyCore::ReflectTool)
        message(FATAL_ERROR "EntropyReflect: an incomplete host provider already exists; acquire its Library and Tool before adding the source provider")
    endif()
    return()
endif()
find_package(Clang CONFIG QUIET)
if(NOT Clang_FOUND)
    message(STATUS "entropy-reflect: Clang not found (vcpkg feature \"reflect\"); the in-tree generated C API is used")
    return()
endif()

find_package(nlohmann_json CONFIG QUIET)
if(NOT nlohmann_json_FOUND)
    message(STATUS "entropy-reflect: nlohmann_json not found (vcpkg feature \"reflect\"); the in-tree generated C API is used")
    return()
endif()

find_package(inja CONFIG QUIET)
if(NOT inja_FOUND)
    message(STATUS "entropy-reflect: inja not found (vcpkg feature \"reflect\"); the in-tree generated C API is used")
    return()
endif()

# One host library owns reflection, generation and publication.
add_library(EntropyReflect STATIC
    bind/Annotations.cpp
    Generator.cpp
    CommandLine.cpp
    Describer.cpp
    ReflectAction.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../src/Logging/Logger.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/../../src/Logging/ConsoleSink.cpp
    bind/Binder.cpp
    bind/Description.cpp
    bind/Report.cpp
    bind/CodeText.cpp
    bind/Renderer.cpp
    bind/RulesDocument.cpp
    bind/CppTypeSpeller.cpp
    modules/Reflect/ReflectLanguageModule.cpp
    modules/Reflect/ReflectView.cpp
    modules/Swig/SwigLanguageModule.cpp
    modules/Swig/SwigContainers.cpp
    modules/Swig/SwigPolicy.cpp
    modules/Swig/SwigInterface.cpp
    modules/Swig/SwigSeams.cpp
    modules/Swig/SwigPlan.cpp
    modules/Swig/SwigHostNames.cpp
    modules/Swig/SwigLifetimes.cpp
)
target_compile_features(EntropyReflect PUBLIC cxx_std_20)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
# Build-tree consumers use the same qualified public includes as installed ones.
# configure_file tracks each source header and only updates changed copies.
set(_entropy_reflect_public_headers)
foreach(_entropy_reflect_header IN ITEMS
    Annotations Binder CodeText CppTypeSpeller Description IGeneratorModule
    OutputFile Renderer Report RulesDocument)
    list(APPEND _entropy_reflect_public_headers "${CMAKE_CURRENT_SOURCE_DIR}/bind/${_entropy_reflect_header}.h")
endforeach()
list(APPEND _entropy_reflect_public_headers
    "${CMAKE_CURRENT_SOURCE_DIR}/Generator.h" "${CMAKE_CURRENT_SOURCE_DIR}/IReflectionExtension.h")
foreach(_entropy_reflect_header IN LISTS _entropy_reflect_public_headers)
    get_filename_component(_entropy_reflect_header_name "${_entropy_reflect_header}" NAME)
    configure_file("${_entropy_reflect_header}"
        "${CMAKE_CURRENT_BINARY_DIR}/include/EntropyReflect/${_entropy_reflect_header_name}" COPYONLY)
endforeach()
# Host frontends use the logger already compiled into EntropyReflect to display
# run() diagnostics. Stage only its std-only public headers, without the runtime.
set(_entropy_reflect_logging_headers Logger.h ConsoleSink.h ILogSink.h LogEntry.h LogLevel.h)
foreach(_header IN LISTS _entropy_reflect_logging_headers)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/../../src/Logging/${_header}"
        "${CMAKE_CURRENT_BINARY_DIR}/include/Logging/${_header}" COPYONLY)
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../../src/Logging/${_header}"
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/Logging)
endforeach()
target_include_directories(EntropyReflect PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/bind
        ${CMAKE_CURRENT_SOURCE_DIR}/modules ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
target_link_libraries(EntropyReflect PUBLIC nlohmann_json::nlohmann_json PRIVATE pantor::inja)

# /wd4702: inja's parser.hpp raises C4702 at code generation, past the reach of /external:W0
if(MSVC)
    target_compile_options(EntropyReflect PRIVATE /W4 /wd4702 /Zc:preprocessor)
else()
    target_compile_options(EntropyReflect PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(entropy-reflect main.cpp)
add_library(EntropyCore::Reflect ALIAS EntropyReflect)
add_executable(EntropyCore::ReflectTool ALIAS entropy-reflect)
set_target_properties(EntropyReflect PROPERTIES EXPORT_NAME Reflect)
set_target_properties(entropy-reflect PROPERTIES EXPORT_NAME ReflectTool)
set_property(TARGET EntropyReflect entropy-reflect PROPERTY
    _ENTROPY_REFLECT_PROVIDER "${CMAKE_CURRENT_SOURCE_DIR}")

target_compile_features(entropy-reflect PRIVATE cxx_std_20)
target_include_directories(entropy-reflect PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
target_include_directories(entropy-reflect PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/bind)

if(WIN32)
    find_package(LLVM CONFIG REQUIRED)
    target_include_directories(entropy-reflect SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
endif()

# Reference verification uses the same schema published for description consumers.
# Embed it in the host tool so generation never depends on a source-tree schema path.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/description.schema.json"
    "${CMAKE_CURRENT_SOURCE_DIR}/modules/Reflect/templates/set.jsonc")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/description.schema.json" _entropy_description_schema)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/modules/Reflect/templates/set.jsonc" _entropy_reflect_policy)
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/DescriptionSchema.h" CONTENT
"#pragma once\n#include <string_view>\nnamespace Volary::Core::Bind\n{\ninline constexpr std::string_view DESCRIPTION_SCHEMA = R\"entropy_schema(@_entropy_description_schema@)entropy_schema\";\ninline constexpr std::string_view REFLECT_DEFAULT_POLICY = R\"entropy_policy(@_entropy_reflect_policy@)entropy_policy\";\n}\n"
    @ONLY)
target_include_directories(EntropyReflect PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
unset(_entropy_description_schema)
unset(_entropy_reflect_policy)

set(_entropy_swig_policy_path "${CMAKE_CURRENT_SOURCE_DIR}/modules/Swig/Policy.i")
set(_entropy_swig_types_path "${CMAKE_CURRENT_SOURCE_DIR}/modules/Swig/Types.json")
set(_entropy_swig_optional_path "${CMAKE_CURRENT_SOURCE_DIR}/modules/Swig/std_optional.i")
set(_entropy_swig_span_path "${CMAKE_CURRENT_SOURCE_DIR}/modules/Swig/std_span.i")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_entropy_swig_policy_path}" "${_entropy_swig_types_path}" "${_entropy_swig_optional_path}" "${_entropy_swig_span_path}")
file(READ "${_entropy_swig_policy_path}" _entropy_swig_policy)
file(READ "${_entropy_swig_types_path}" _entropy_swig_types)
file(READ "${_entropy_swig_optional_path}" _entropy_swig_optional)
file(READ "${_entropy_swig_span_path}" _entropy_swig_span)
string(REPLACE "\r\n" "\n" _entropy_swig_policy "${_entropy_swig_policy}")
string(REPLACE "\r\n" "\n" _entropy_swig_optional "${_entropy_swig_optional}")
string(REPLACE "\r\n" "\n" _entropy_swig_span "${_entropy_swig_span}")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/SwigResources.h" CONTENT
"#pragma once\n#include <string_view>\nnamespace Volary::Core::Bind::SwigResources {\ninline constexpr std::string_view POLICY = R\"swig_policy(@_entropy_swig_policy@)swig_policy\";\ninline constexpr std::string_view TYPES = R\"swig_types(@_entropy_swig_types@)swig_types\";\ninline constexpr std::string_view STD_OPTIONAL = R\"swig_optional(@_entropy_swig_optional@)swig_optional\";\ninline constexpr std::string_view STD_SPAN = R\"swig_span(@_entropy_swig_span@)swig_span\";\n}\n" @ONLY)
unset(_entropy_swig_policy)
unset(_entropy_swig_policy_path)
unset(_entropy_swig_types)
unset(_entropy_swig_types_path)
unset(_entropy_swig_optional)
unset(_entropy_swig_optional_path)
unset(_entropy_swig_span)
unset(_entropy_swig_span_path)

target_include_directories(EntropyReflect SYSTEM PRIVATE ${CLANG_INCLUDE_DIRS} ${LLVM_INCLUDE_DIRS})
target_link_libraries(EntropyReflect PRIVATE clangTooling clangASTMatchers clangAST clangFrontend clangSerialization clangSema clangLex clangBasic)
target_link_libraries(entropy-reflect PRIVATE nlohmann_json::nlohmann_json EntropyReflect)
set_property(TARGET entropy-reflect PROPERTY ENTROPY_REFLECT_DEFAULT_TRIPLE "${LLVM_TARGET_TRIPLE}")

# LLVM's definitions (UNICODE, _CRT_SECURE_NO_WARNINGS, ...) apply to this target only
separate_arguments(_entropy_llvm_definitions NATIVE_COMMAND "${LLVM_DEFINITIONS}")
target_compile_definitions(EntropyReflect PRIVATE ${_entropy_llvm_definitions})
unset(_entropy_llvm_definitions)

get_filename_component(_entropy_reflect_root "${Clang_DIR}/../.." ABSOLUTE)
set(_entropy_reflect_resource_dir "${_entropy_reflect_root}/tools/llvm/lib/clang/${LLVM_VERSION_MAJOR}")
if(NOT EXISTS "${_entropy_reflect_resource_dir}/include")
    message(FATAL_ERROR "entropy-reflect: clang resource directory not found at ${_entropy_reflect_resource_dir}")
endif()
target_compile_definitions(entropy-reflect PRIVATE "ENTROPY_REFLECT_RESOURCE_DIR=u8\"${_entropy_reflect_resource_dir}\"")
target_compile_definitions(entropy-reflect PRIVATE "ENTROPY_REFLECT_MODULE_DIR=u8\"${CMAKE_CURRENT_SOURCE_DIR}/modules\"")
set_target_properties(entropy-reflect PROPERTIES
    ENTROPY_REFLECT_MODULE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/modules"
    ENTROPY_REFLECT_RESOURCE_DIR "${_entropy_reflect_resource_dir}")
set(_entropy_reflect_install_modules "${CMAKE_INSTALL_DATADIR}/entropy-reflect/modules")
set(_entropy_reflect_install_resources "${CMAKE_INSTALL_DATADIR}/entropy-reflect/clang/${LLVM_VERSION_MAJOR}")
file(RELATIVE_PATH _entropy_reflect_relative_modules "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}"
    "${CMAKE_INSTALL_PREFIX}/${_entropy_reflect_install_modules}")
file(RELATIVE_PATH _entropy_reflect_relative_resources "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}"
    "${CMAKE_INSTALL_PREFIX}/${_entropy_reflect_install_resources}")
target_compile_definitions(entropy-reflect PRIVATE
    "ENTROPY_REFLECT_INSTALL_MODULE_DIR=u8\"${_entropy_reflect_relative_modules}\""
    "ENTROPY_REFLECT_INSTALL_RESOURCE_DIR=u8\"${_entropy_reflect_relative_resources}\"")

# Clang is built without RTTI; /bigobj and /wd4244 /wd4267 /wd4702 as LLVM's own HandleLLVMOptions.cmake:712,758,759,768
if(MSVC)
    target_compile_options(EntropyReflect PRIVATE /W4 /bigobj /wd4244 /wd4267 /wd4702)
    set_source_files_properties(Generator.cpp Describer.cpp ReflectAction.cpp PROPERTIES COMPILE_OPTIONS /GR-)
    target_compile_options(entropy-reflect PRIVATE /W4 /Zc:preprocessor)
else()
    target_compile_options(entropy-reflect PRIVATE -Wall -Wextra -Wpedantic)
    set_source_files_properties(Generator.cpp Describer.cpp ReflectAction.cpp PROPERTIES COMPILE_OPTIONS -fno-rtti)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    # The host tool disables sanitizer runtime linkage, so its binder must also be uninstrumented.
    target_compile_options(EntropyReflect PRIVATE -fno-sanitize=all)
    target_compile_options(entropy-reflect PRIVATE -fno-sanitize=all)
    target_link_options(entropy-reflect PRIVATE -fno-sanitize=all)
endif()

if(WIN32)
    target_compile_definitions(EntropyReflect PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_compile_definitions(entropy-reflect PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

# Install the same library and CLI used in-tree, without a source-checkout dependency.
install(TARGETS EntropyReflect EXPORT EntropyReflectTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS entropy-reflect EXPORT EntropyReflectToolTargets
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES ${_entropy_reflect_public_headers} DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/EntropyReflect)
install(DIRECTORY modules/ DESTINATION ${_entropy_reflect_install_modules}
    FILES_MATCHING PATTERN "*.inja" PATTERN "*.jsonc" PATTERN "C" EXCLUDE)
install(DIRECTORY "${_entropy_reflect_resource_dir}/include" DESTINATION ${_entropy_reflect_install_resources})
install(FILES description.schema.json DESTINATION ${CMAKE_INSTALL_DATADIR}/entropy-reflect)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../../vcpkg-overlays/swig"
    DESTINATION ${CMAKE_INSTALL_DATADIR}/entropy-reflect/vcpkg-overlays)
install(EXPORT EntropyReflectTargets NAMESPACE EntropyCore:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/EntropyReflect)
install(EXPORT EntropyReflectToolTargets NAMESPACE EntropyCore:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/EntropyReflect)
configure_package_config_file("${CMAKE_CURRENT_SOURCE_DIR}/EntropyReflectConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/EntropyReflectConfig.cmake"
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/EntropyReflect
    PATH_VARS _entropy_reflect_install_modules _entropy_reflect_install_resources)
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/EntropyReflectConfigVersion.cmake"
    VERSION 1.0.0 COMPATIBILITY SameMajorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/EntropyReflectConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/EntropyReflectConfigVersion.cmake"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/EntropyReflect.cmake"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/EntropyReflectCompat.cmake"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/EntropyReflectArtifacts.cmake"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/EntropyReflectProperties.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/EntropyReflect)

# Host-library coverage also runs without building the runtime whose API it generates.
option(ENTROPY_REFLECT_BUILD_TESTS "Build standalone reflection and generator tests" OFF)
if(ENTROPY_REFLECT_BUILD_TESTS)
    find_package(GTest CONFIG REQUIRED)
    enable_testing()
    add_executable(EntropyReflectTests
        ../../Tests/Reflect/RulesDocumentTests.cpp
        ../../Tests/Reflect/SpellingSelectionTests.cpp
        ../../Tests/Reflect/PublicationTests.cpp
        ../../Tests/Reflect/GeneratorExtensionTests.cpp)
    target_link_libraries(EntropyReflectTests PRIVATE EntropyCore::Reflect GTest::gtest GTest::gtest_main)
    target_include_directories(EntropyReflectTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/bind"
        "${CMAKE_CURRENT_SOURCE_DIR}/modules")
    target_compile_definitions(EntropyReflectTests PRIVATE
        "REFLECT_DESCRIPTION_SCHEMA=u8\"${CMAKE_CURRENT_SOURCE_DIR}/description.schema.json\""
        "REFLECT_EXTENSION_FIXTURE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/../../Tests/Reflect/Extensions/Component.h\""
        "REFLECT_EXTENSION_RESOURCES=u8\"${_entropy_reflect_resource_dir}\"")
    if(MSVC)
        target_compile_options(EntropyReflectTests PRIVATE /Zc:preprocessor /bigobj)
    endif()
    include(GoogleTest)
    if(WIN32)
        add_custom_command(TARGET EntropyReflectTests POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E
                "$<IF:$<BOOL:$<TARGET_RUNTIME_DLLS:EntropyReflectTests>>,copy_if_different,true>"
                $<TARGET_RUNTIME_DLLS:EntropyReflectTests>
                $<TARGET_FILE_DIR:EntropyReflectTests>
            COMMAND_EXPAND_LISTS)
    endif()
    gtest_discover_tests(EntropyReflectTests DISCOVERY_MODE PRE_TEST DISCOVERY_TIMEOUT 60 PROPERTIES TIMEOUT 180)
    add_test(NAME EntropyReflect.DescriptionReuse
        COMMAND ${CMAKE_COMMAND}
            "-DTOOL=$<TARGET_FILE:entropy-reflect>"
            "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/description-reuse"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/../../Tests/Reflect/CheckDescriptionReuse.cmake")
    set_tests_properties(EntropyReflect.DescriptionReuse PROPERTIES TIMEOUT 90)
endif()
