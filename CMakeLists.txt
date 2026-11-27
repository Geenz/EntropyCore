cmake_minimum_required(VERSION 3.28)

project(EntropyCore
    VERSION 2.0.0
    DESCRIPTION "Core utilities and concurrency primitives for Entropy Engine"
    LANGUAGES C CXX
)

configure_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/EntropyCoreVersion.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/EntropyCoreVersion.h @ONLY)

# Options
# EntropyCore MUST ALWAYS be built as a static library - shared linking is not supported
set(BUILD_SHARED_LIBS OFF CACHE BOOL "EntropyCore only supports static linking" FORCE)
# New unified toggle for tests. Prefer this over ENTROPY_BUILD_TESTS.
option(ENTROPY_ENABLE_TESTS "Enable/build tests for EntropyCore" OFF)
# Make building examples optional (disabled by default, e.g., for CI/CD)
option(ENTROPY_BUILD_EXAMPLES "Build EntropyCore example executables" OFF)
# Entropy does not depend on C++ RTTI. You may optionally disable RTTI for these targets if desired.
option(ENTROPY_REQUIRE_NO_RTTI "Disable C++ RTTI for Entropy targets" OFF)
# Enable sanitizers for debugging and testing (OFF by default - enable explicitly in CI/testing)
option(ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(ENABLE_TSAN "Enable ThreadSanitizer (mutually exclusive with ASAN/UBSAN)" OFF)
# Build the host tool, unless an installed host generator is provided.
option(ENTROPY_ENABLE_REFLECT "Build entropy-reflect and generate reflection and bindings in the build tree" ON)
# EntropyCoreC is a separate opt-in wrapper; EntropyCore itself stays static
option(ENTROPY_BUILD_C_API_SHARED "Build EntropyCoreC, a shared library exporting the generated C API (for C#/P/Invoke)" OFF)

# Default behavior: on single-config generators, enable tests in Debug/RelWithDebInfo
# No build-dir heuristics; on multi-config generators we do not auto-enable by default.
if(NOT CMAKE_CONFIGURATION_TYPES AND NOT DEFINED CACHE{ENTROPY_ENABLE_TESTS})
    if(CMAKE_BUILD_TYPE STREQUAL "Debug" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
        set(ENTROPY_ENABLE_TESTS ON CACHE BOOL "Enable/build tests for EntropyCore" FORCE)
    endif()
endif()

# Back-compat shim: mirror to existing variable used throughout the file
set(ENTROPY_BUILD_TESTS ${ENTROPY_ENABLE_TESTS} CACHE BOOL "Build tests for EntropyCore (deprecated; use ENTROPY_ENABLE_TESTS)" FORCE)

# Set C++20 standard (modules not used)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Disable automatic C++20 module scanning - this project doesn't use modules
# and the auto-scanning generates Clang-specific flags that GCC doesn't support
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

# MSVC-specific: Enable conforming preprocessor for C++20 __VA_OPT__ support
if(MSVC)
    add_compile_options(/Zc:preprocessor)
endif()

# Configure sanitizers
# Configure sanitizers
# Always enable ASAN+UBSAN for Debug builds on minimal supported compilers
if(ENABLE_SANITIZERS OR (CMAKE_BUILD_TYPE MATCHES "Debug" AND CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU"))
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        # ThreadSanitizer is mutually exclusive with AddressSanitizer
        # To use TSAN instead: cmake -DENABLE_TSAN=ON
        if(ENABLE_TSAN)
            set(SANITIZER_FLAGS "-fsanitize=thread -fno-omit-frame-pointer -g")
            set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${SANITIZER_FLAGS}")
            set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} ${SANITIZER_FLAGS}")
            message(STATUS "ThreadSanitizer (TSAN) enabled")
        else()
            set(SANITIZER_FLAGS "-fsanitize=address -fsanitize=undefined -fno-omit-frame-pointer -g")
            set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${SANITIZER_FLAGS}")
            set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} ${SANITIZER_FLAGS}")
            message(STATUS "Sanitizers enabled: AddressSanitizer (ASAN) and UndefinedBehaviorSanitizer (UBSAN)")
        endif()
    else()
        message(WARNING "Sanitizers requested but not supported by ${CMAKE_CXX_COMPILER_ID}")
    endif()
elseif(ENABLE_SANITIZERS OR ENABLE_TSAN)
    message(WARNING "Sanitizers requested but not supported by ${CMAKE_CXX_COMPILER_ID}")
endif()

#
# # Configure vcpkg
if(DEFINED CMAKE_TOOLCHAIN_FILE)
    message(STATUS "Using vcpkg toolchain: ${CMAKE_TOOLCHAIN_FILE}")
endif()

# Find packages
find_package(Boost REQUIRED COMPONENTS type_index)
# efsw not available on iOS (no FSEvents access in sandboxed apps)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    find_package(efsw CONFIG REQUIRED)
endif()
find_package(Tracy CONFIG REQUIRED)
find_package(unofficial-sodium CONFIG REQUIRED)

# Only require GoogleTest when building tests
if(ENTROPY_BUILD_TESTS)
    find_package(GTest CONFIG REQUIRED)
endif()

# Core library source files
set(ENTROPY_CORE_SOURCES
        src/Logging/Logger.cpp
        src/Logging/ConsoleSink.cpp
        src/Logging/FileSink.cpp
        src/Concurrency/WorkContractHandle.cpp
        src/Concurrency/WorkContractGroup.cpp
        src/Concurrency/WorkGraph.cpp
        src/Concurrency/WorkService.cpp
        src/Concurrency/TimerResolution.cpp
        src/Concurrency/AdaptiveRankingScheduler.cpp
        src/Concurrency/RandomScheduler.cpp
        src/Concurrency/RoundRobinScheduler.cpp
        src/Concurrency/NodeStateManager.cpp
        src/Concurrency/NodeScheduler.cpp
        src/Core/EntropyObject.cpp
        src/Core/MemoryTracker.cpp
        src/Core/EntropyServiceRegistry.cpp
        src/Core/EntropyApplication.cpp
        src/Core/Timer.cpp
        src/Core/TimerService.cpp
        src/VirtualFileSystem/PlatformResourceUtils.cpp
        src/FileSystem/IBackend.cpp
        src/FileSystem/MemoryBackend.cpp
        src/FileSystem/LocalBackend.cpp
        src/FileSystem/FileSystemService.cpp
        src/FileSystem/LineEdit.cpp
        src/Crypto/SHA256.cpp
        src/Debug/CpuZoneProfiler.cpp
)

# Local disk backend: one native half per platform; the Windows half targets the Windows 10 API set
if(WIN32)
    list(APPEND ENTROPY_CORE_SOURCES
            src/FileSystem/LocalBackendWin32.cpp
    )
    set_source_files_properties(src/FileSystem/LocalBackendWin32.cpp
        PROPERTIES
            COMPILE_DEFINITIONS _WIN32_WINNT=0x0A00
    )
else()
    list(APPEND ENTROPY_CORE_SOURCES
            src/FileSystem/LocalBackendPosix.cpp
    )
endif()

# Local folder watching runs on efsw, which iOS builds lack (ENTROPY_NO_EFSW)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    list(APPEND ENTROPY_CORE_SOURCES
            src/FileSystem/LocalWatch.cpp
    )
endif()

# LocalBackendPosix.cpp needs macOS 10.13 (utimensat, clonefile): a lower target is raised; an unset target keeps
# the SDK default, which std::filesystem (10.15+) users need
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    if(CMAKE_OSX_DEPLOYMENT_TARGET AND CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS 10.13)
        set(CMAKE_OSX_DEPLOYMENT_TARGET 10.13)
    endif()
endif()

set(ENTROPY_CORE_HEADERS
        src/CoreCommon.h
        src/Core/EventBus.h
        src/Core/EntropyClass.h
        src/Core/EntropyObject.h
        src/Core/MemoryTracker.h
        src/Core/RefObject.h
        src/Core/WeakControlBlock.h
        src/Core/HandleSlot.h
        src/Core/SlotPool.h
        src/Core/EntropyInterop.h
        src/EntropyCore.h
        src/Core/EntropyService.h
        src/Core/EntropyServiceRegistry.h
        src/Core/EntropyApplication.h
        src/Core/Timer.h
        src/Core/TimerService.h
        src/VirtualFileSystem/PlatformResourceUtils.h
        src/TypeSystem/GenericHandle.h
        src/TypeSystem/TypeID.h
        src/TypeSystem/Annotations.h
        src/Graph/DirectedAcyclicGraph.h
        src/Graph/AcyclicNodeHandle.h
        src/Debug/INamed.h
        src/Debug/DebugUtilities.h
        src/Debug/CpuZoneProfiler.h
        src/Debug/Debug.h
        src/Logging/LogLevel.h
        src/Logging/LogEntry.h
        src/Logging/ILogSink.h
        src/Logging/ConsoleSink.h
        src/Logging/FileSink.h
        src/Logging/Logger.h
        src/Concurrency/WorkContractHandle.h
        src/Concurrency/WorkContractGroup.h
        src/Concurrency/WorkGraph.h
        src/Concurrency/WorkGraphTypes.h
        src/Concurrency/WorkGraphEvents.h
        src/Concurrency/NodeStateManager.h
        src/Concurrency/NodeScheduler.h
        src/Concurrency/WorkService.h
        src/Concurrency/TimerResolution.h
        src/Concurrency/SignalTree.h
        src/Concurrency/IConcurrencyProvider.h
        src/Concurrency/IWorkScheduler.h
        src/Concurrency/DirectScheduler.h
        src/Concurrency/SpinningDirectScheduler.h
        src/Concurrency/AdaptiveRankingScheduler.h
        src/Concurrency/RandomScheduler.h
        src/Concurrency/RoundRobinScheduler.h
        src/Concurrency/Operation.h
        src/FileSystem/Types.h
        src/FileSystem/IBackend.h
        src/FileSystem/MemoryBackend.h
        src/FileSystem/LocalBackend.h
        src/FileSystem/FileSystemService.h
        src/FileSystem/Streams.h
        src/FileSystem/Watch.h
        src/FileSystem/LineEdit.h
        src/Crypto/SHA256.h
)

# Create the core library (STATIC only - shared libs are not supported)
add_library(EntropyCore STATIC)
target_sources(EntropyCore
    PRIVATE
        ${ENTROPY_CORE_SOURCES}
    PUBLIC
        FILE_SET HEADERS
        BASE_DIRS src ${CMAKE_CURRENT_BINARY_DIR}/generated
        FILES ${ENTROPY_CORE_HEADERS} ${CMAKE_CURRENT_BINARY_DIR}/generated/EntropyCoreVersion.h
)

# Set target properties for C++20 module support
target_compile_features(EntropyCore PUBLIC cxx_std_20)

# Include directories
target_include_directories(EntropyCore
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<INSTALL_INTERFACE:include>
)

# Link dependencies
target_link_libraries(EntropyCore
    PUBLIC
        Boost::type_index
        Tracy::TracyClient
        unofficial-sodium::sodium
)

# efsw not available on iOS (no FSEvents access in sandboxed apps)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    target_link_libraries(EntropyCore PRIVATE efsw::efsw)
else()
    target_compile_definitions(EntropyCore PRIVATE ENTROPY_NO_EFSW)
endif()

# Platform-specific libraries
if(APPLE)
    target_link_libraries(EntropyCore
        PRIVATE
            "-framework CoreFoundation"
    )
endif()

if(WIN32)
    target_link_libraries(EntropyCore PRIVATE winmm)
endif()

if(ENTROPY_BUILD_EXAMPLES)
  add_executable(WorkContractExample Examples/WorkContractExample.cpp)
  target_link_libraries(WorkContractExample PRIVATE EntropyCore)

  add_executable(WorkGraphYieldableExample Examples/WorkGraphYieldableExample.cpp)
  target_link_libraries(WorkGraphYieldableExample PRIVATE EntropyCore)

  add_executable(EntropyObjectExample Examples/EntropyObjectExample.cpp)
  target_link_libraries(EntropyObjectExample PRIVATE EntropyCore)

  add_executable(EntropyObjectHandleExample Examples/EntropyObjectHandleExample.cpp)
  target_link_libraries(EntropyObjectHandleExample PRIVATE EntropyCore)

  # C++ EntropyApplication/Delegate example
  add_executable(EntropyCppAppExample Examples/EntropyCppAppExample.cpp)
  target_link_libraries(EntropyCppAppExample PRIVATE EntropyCore)

  # Custom AppDelegate example with main thread work pump
  add_executable(CustomAppDelegateExample Examples/CustomAppDelegateExample.cpp)
  target_link_libraries(CustomAppDelegateExample PRIVATE EntropyCore)

  # Generated C API examples (pure C)
  add_executable(CApiWorkContractExample Examples/CApiWorkContractExample.c)
  # Building the C examples explicitly requests the C API they exercise.
  set_property(TARGET EntropyCore PROPERTY ENTROPY_REFLECT_GENERATE_C ON)
  # Ensure C++ linker is used (C target linking against C++ library)
  set_property(TARGET CApiWorkContractExample PROPERTY LINKER_LANGUAGE CXX)
  target_link_libraries(CApiWorkContractExample PRIVATE EntropyCore)

  add_executable(CApiWorkGraphExample Examples/CApiWorkGraphExample.c)
  # Ensure C++ linker is used (C target linking against C++ library)
  set_property(TARGET CApiWorkGraphExample PROPERTY LINKER_LANGUAGE CXX)
  target_link_libraries(CApiWorkGraphExample PRIVATE EntropyCore)
endif()

# Platform and compiler-specific settings
if(WIN32)
    # Settings for Windows
    target_compile_definitions(EntropyCore PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX EntropyWindows)
    if(MSVC)
        target_compile_options(EntropyCore PRIVATE /W4)
        # Optionally disable RTTI if requested
        if(ENTROPY_REQUIRE_NO_RTTI)
            target_compile_options(EntropyCore PRIVATE /GR-)
            foreach(tgt IN ITEMS WorkContractExample WorkGraphYieldableExample EntropyObjectExample EntropyObjectHandleExample EntropyCppAppExample CustomAppDelegateExample)
                if(TARGET ${tgt})
                    target_compile_options(${tgt} PRIVATE /GR-)
                endif()
            endforeach()
        endif()
    endif()
else()
    # Settings for non-Windows platforms (macOS, Linux)
    target_compile_options(EntropyCore PRIVATE -Wall -Wextra -Wpedantic)
    # -fexperimental-library is only supported by Clang, not GCC
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(EntropyCore PUBLIC -fexperimental-library)
    endif()
    if(APPLE)
        if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
            target_compile_definitions(EntropyCore PUBLIC EntropyiOS EntropyDarwin)
        else()
            target_compile_definitions(EntropyCore PUBLIC EntropyDarwin)
        endif()
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(EntropyCore PUBLIC EntropyLinux)
    endif()
    # Optionally disable RTTI if requested
    if(ENTROPY_REQUIRE_NO_RTTI)
        target_compile_options(EntropyCore PRIVATE -fno-rtti)
        foreach(tgt IN ITEMS WorkContractExample WorkGraphYieldableExample EntropyObjectExample EntropyObjectHandleExample EntropyCppAppExample CustomAppDelegateExample)
            if(TARGET ${tgt})
                target_compile_options(${tgt} PRIVATE -fno-rtti)
            endif()
        endforeach()
    endif()
endif()

# Define preprocessor macros
# Add EntropyDebug macro for Debug and RelWithDebInfo builds via generator expression
target_compile_definitions(EntropyCore PUBLIC $<$<OR:$<CONFIG:Debug>,$<CONFIG:RelWithDebInfo>>:EntropyDebug>)

# Reflection and requested bindings regenerate in the build tree. Checked-in
# snapshots are only for explicit comparison and publication.
if(ENTROPY_ENABLE_REFLECT AND NOT CMAKE_CROSSCOMPILING)
    add_subdirectory(tools/entropy-reflect)
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/EntropyReflect.cmake")
set_target_properties(EntropyCore PROPERTIES
    ENTROPY_REFLECT ON
    ENTROPY_REFLECT_NAME entropy_core
    ENTROPY_REFLECT_PREFIX Entropy
    ENTROPY_REFLECT_LIBRARY EntropyCoreC
    ENTROPY_REFLECT_HEADERS "${ENTROPY_CORE_HEADERS}"
    ENTROPY_REFLECT_SELECT "entropy::class;entropy::function"
    ENTROPY_REFLECT_PARSE_DEFINE ENTROPY_REFLECT_PARSE
    ENTROPY_REFLECT_BASELINE_DIR src/generated
    ENTROPY_REFLECT_BASELINE_TRIPLE x86_64-pc-windows-msvc
    ENTROPY_REFLECT_COMPAT src/generated/entropy_core.compat.json)
entropy_reflect_install_artifacts(TARGET EntropyCore)

# The outputs besides the C header and source (the exports list) install under share
install(FILES "$<TARGET_GENEX_EVAL:EntropyCore,$<TARGET_PROPERTY:EntropyCore,ENTROPY_REFLECT_SHARE_FILES>>"
    DESTINATION share/${PROJECT_NAME})

# EntropyCoreC: shared library compiling the same generated C API source as EntropyCore, exported for P/Invoke
if(ENTROPY_BUILD_C_API_SHARED)
    set_property(TARGET EntropyCore PROPERTY ENTROPY_REFLECT_GENERATE_C ON)
    # The static EntropyCore is linked into a shared library, which ELF platforms require to be position-independent
    set_target_properties(EntropyCore PROPERTIES POSITION_INDEPENDENT_CODE ON)

    add_library(EntropyCoreC SHARED)
    target_sources(EntropyCoreC PRIVATE "$<TARGET_GENEX_EVAL:EntropyCore,$<TARGET_PROPERTY:EntropyCore,ENTROPY_REFLECT_SOURCE>>")
    target_link_libraries(EntropyCoreC PRIVATE EntropyCore)
    set_target_properties(EntropyCoreC PROPERTIES OUTPUT_NAME EntropyCoreC)

    if(WIN32)
        target_compile_definitions(EntropyCoreC PRIVATE "ENTROPY_API=__declspec(dllexport)")

        # The DLLs EntropyCoreC loads go next to it; cmake -E true stands in when there are none
        add_custom_command(TARGET EntropyCoreC POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E
                "$<IF:$<BOOL:$<TARGET_RUNTIME_DLLS:EntropyCoreC>>,copy_if_different;$<TARGET_RUNTIME_DLLS:EntropyCoreC>;$<TARGET_FILE_DIR:EntropyCoreC>,true>"
            COMMAND_EXPAND_LISTS
            COMMENT "Copying the runtime DLLs of EntropyCoreC"
        )
    else()
        target_compile_definitions(EntropyCoreC PRIVATE "ENTROPY_API=__attribute__((visibility(\"default\")))")
    endif()

    install(TARGETS EntropyCoreC RUNTIME DESTINATION bin LIBRARY DESTINATION lib ARCHIVE DESTINATION lib)

    # Shared libraries EntropyCore links are runtime dependencies of EntropyCoreC, so they install beside it
    get_target_property(_entropy_c_api_dependencies EntropyCore LINK_LIBRARIES)

    foreach(_entropy_c_api_dependency IN LISTS _entropy_c_api_dependencies)
        if(TARGET "${_entropy_c_api_dependency}")
            get_target_property(_entropy_c_api_dependency_imported "${_entropy_c_api_dependency}" IMPORTED)
            get_target_property(_entropy_c_api_dependency_type "${_entropy_c_api_dependency}" TYPE)

            if(_entropy_c_api_dependency_imported AND _entropy_c_api_dependency_type STREQUAL "SHARED_LIBRARY")
                install(IMPORTED_RUNTIME_ARTIFACTS "${_entropy_c_api_dependency}" RUNTIME DESTINATION bin LIBRARY DESTINATION lib)
            endif()
        endif()
    endforeach()

    unset(_entropy_c_api_dependencies)
    unset(_entropy_c_api_dependency)
    unset(_entropy_c_api_dependency_imported)
    unset(_entropy_c_api_dependency_type)

    # The C# example loads EntropyCoreC; the artifacts path keeps dotnet's bin and obj out of the source tree
    if(ENTROPY_BUILD_EXAMPLES)
        set_property(TARGET EntropyCore PROPERTY ENTROPY_REFLECT_GENERATE_CSHARP ON)
        install(DIRECTORY "$<TARGET_GENEX_EVAL:EntropyCore,$<TARGET_PROPERTY:EntropyCore,ENTROPY_REFLECT_GENERATOR_CSharp_OUTPUTS>>/"
            DESTINATION share/${PROJECT_NAME}/csharp)
        find_program(ENTROPY_DOTNET_EXECUTABLE dotnet)

        if(ENTROPY_DOTNET_EXECUTABLE)
            # Downstream providers may enable CSharp after this directory has
            # configured. Register only after reflection has finalized its outputs.
            function(_entropy_core_csharp_example)
                get_target_property(modules EntropyCore _ENTROPY_REFLECT_MODULES)
                if(NOT "CSharp" IN_LIST modules)
                    return()
                endif()
                get_target_property(source_directory EntropyCore SOURCE_DIR)
                get_target_property(binary_directory EntropyCore BINARY_DIR)
                get_target_property(bindings EntropyCore ENTROPY_REFLECT_GENERATOR_CSharp_OUTPUTS)
                if(NOT bindings)
                    message(FATAL_ERROR "EntropyCore.CSharpExample requires generated CSharp bindings")
                endif()
                add_test(NAME EntropyCore.CSharpExample
                    COMMAND "${ENTROPY_DOTNET_EXECUTABLE}" run
                        --project "${source_directory}/Examples/CSharp/EntropyCoreExample.csproj"
                        --artifacts-path "${binary_directory}/csharp-example"
                        "-p:EntropyCoreCDirectory=$<TARGET_FILE_DIR:EntropyCoreC>"
                        "-p:EntropyCoreBindingsSource=${bindings}")
                set_tests_properties(EntropyCore.CSharpExample PROPERTIES TIMEOUT 120 FIXTURES_REQUIRED entropy_core_bindings)
            endfunction()
            cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _entropy_core_csharp_example)
        else()
            message(WARNING "dotnet was not found: EntropyCore.CSharpExample is not registered")
        endif()
    endif()
endif()

# Export include directories for dependent projects
set_target_properties(EntropyCore PROPERTIES
    VERSION ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR}
    EXPORT_NAME Core
)

# Testing
if(ENTROPY_BUILD_TESTS)
    enable_testing()

    # Test executable
    # Core utility tests
    set(CORE_TESTS
            Tests/Core/LoggingTests.cpp
            Tests/Core/DebugInterfaceTests.cpp
            Tests/Core/GraphTests.cpp
            Tests/Core/TypeSystemTests.cpp
            Tests/Core/SignalTreeTests.cpp
            Tests/Core/EntropyObjectTests.cpp
            Tests/Core/WeakRefSafetyTest.cpp
            Tests/Core/RefCountTortureTests.cpp
            Tests/Core/TimerTests.cpp
    )

    # Concurrency tests
    set(CONCURRENCY_TESTS
            Tests/Concurrency/WorkContractGroupTests.cpp
            Tests/Concurrency/WorkContractGroupAccountingTests.cpp
            Tests/Concurrency/WorkContractGroupLifetimeTests.cpp
            Tests/Concurrency/WorkContractGroupReentranceTests.cpp
            Tests/Concurrency/WorkContractHighContentionTests.cpp
            Tests/Concurrency/ThreadPinningTests.cpp
            Tests/Concurrency/MainThreadWorkTests.cpp
            Tests/Concurrency/WorkServiceTests.cpp
            Tests/Concurrency/WorkServiceBenchmarks.cpp
            Tests/Concurrency/FileSystemBenchmarks.cpp
            Tests/Concurrency/RefCountBenchmarks.cpp
            Tests/Concurrency/OperationTests.cpp
    )

    # WorkGraph tests
    set(WORKGRAPH_TESTS
            Tests/Concurrency/WorkGraph/WorkGraphTests.cpp
            Tests/Concurrency/WorkGraph/WorkGraphArchitectureTests.cpp
            Tests/Concurrency/WorkGraph/WorkGraphServiceIntegrationTests.cpp
            Tests/Concurrency/WorkGraph/WorkGraphRegressionTests.cpp
            Tests/Concurrency/WorkGraph/WorkGraphSpecializedTests.cpp
    )

    # FileSystem tests
    set(FILESYSTEM_TESTS
            Tests/TestHelpers/FileSystemConformance.cpp
            Tests/FileSystem/MemoryConformanceTests.cpp
            Tests/FileSystem/LocalConformanceTests.cpp
            Tests/FileSystem/LocalBackendTests.cpp
            Tests/FileSystem/FileSystemServiceTests.cpp
            Tests/FileSystem/LineEditTests.cpp
            Tests/FileSystem/LocalWatchTests.cpp
    )

    # Minimal GTest test without gtest_main to diagnose hanging
    add_executable(MinimalGTestNoMain Tests/MinimalGTestNoMain.cpp)
    target_include_directories(MinimalGTestNoMain PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(MinimalGTestNoMain PRIVATE EntropyCore GTest::gtest GTest::gtest_main)
    target_compile_features(MinimalGTestNoMain PRIVATE cxx_std_20)

    # Create single test executable with all test sources (like EntropyNetworking)
    add_executable(EntropyCoreTests
            ${CORE_TESTS}
            ${CONCURRENCY_TESTS}
            ${WORKGRAPH_TESTS}
            ${FILESYSTEM_TESTS}
    )
    target_sources(EntropyCoreTests PRIVATE
        "$<$<OR:$<BOOL:$<TARGET_PROPERTY:EntropyCore,ENTROPY_REFLECT_GENERATE_C>>,$<BOOL:$<TARGET_PROPERTY:EntropyCore,ENTROPY_REFLECT_GENERATE_CSHARP>>>:${CMAKE_CURRENT_SOURCE_DIR}/Tests/Core/CApiTests.cpp;${CMAKE_CURRENT_SOURCE_DIR}/Tests/Core/CApiCompile.c;${CMAKE_CURRENT_SOURCE_DIR}/Tests/FileSystem/FileSystemSwigCApi.c;${CMAKE_CURRENT_SOURCE_DIR}/Tests/FileSystem/FileSystemCApiTests.cpp>")

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # Inject a competing destination at the commit syscall to exercise non-replacing rename/copy, and a leaf
        # swapped for a link after descriptor stat or at chmod to exercise rooted setMetadata.
        target_sources(EntropyCoreTests PRIVATE Tests/FileSystem/LocalBackendPosixRenameTests.cpp)
        target_link_options(EntropyCoreTests PRIVATE -Wl,--wrap=renameat -Wl,--wrap=renameat2 -Wl,--wrap=fchmodat
                            -Wl,--wrap=fchmod -Wl,--wrap=statx)
    endif()

    target_include_directories(EntropyCoreTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Tests/TestHelpers
    )

    target_link_libraries(EntropyCoreTests PRIVATE
        EntropyCore
        GTest::gtest
        GTest::gtest_main
    )

    # =============================================================================
    # Linting
    # =============================================================================
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EntropyLinting.cmake")
        include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/EntropyLinting.cmake")
        entropy_enable_linting(EntropyCore)
    endif()

    if(TARGET EntropyReflect)
        target_sources(EntropyCoreTests PRIVATE
            Tests/Reflect/RulesDocumentTests.cpp
            Tests/Reflect/SpellingSelectionTests.cpp
            Tests/Reflect/PublicationTests.cpp
            Tests/Reflect/GeneratorExtensionTests.cpp)
        target_link_libraries(EntropyCoreTests PRIVATE EntropyCore::Reflect)
        target_include_directories(EntropyCoreTests PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/entropy-reflect
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/entropy-reflect/bind
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/entropy-reflect/modules)
        target_compile_definitions(EntropyCoreTests PRIVATE
            "REFLECT_DESCRIPTION_SCHEMA=u8\"${CMAKE_CURRENT_SOURCE_DIR}/tools/entropy-reflect/description.schema.json\""
            "REFLECT_EXTENSION_FIXTURE=u8\"${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/Extensions/Component.h\""
            "REFLECT_EXTENSION_RESOURCES=u8\"$<TARGET_PROPERTY:EntropyCore::ReflectTool,ENTROPY_REFLECT_RESOURCE_DIR>\"")
    endif()

    target_compile_features(EntropyCoreTests PRIVATE cxx_std_20)

    # Enable testing and discover tests automatically
    include(GoogleTest)

    # Discover tests with sane defaults for hang detection
    gtest_discover_tests(EntropyCoreTests
        DISCOVERY_MODE PRE_TEST
        PROPERTIES TIMEOUT 90
    )

    # Register reflection tests after the top-level project has configured its targets.
    include("${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/Tests.cmake")
    cmake_language(EVAL CODE
        "cmake_language(DEFER DIRECTORY \"${CMAKE_SOURCE_DIR}\" CALL enable_testing)\n"
        "cmake_language(DEFER DIRECTORY \"${CMAKE_SOURCE_DIR}\" CALL _entropy_register_reflect_tests \"${CMAKE_CURRENT_SOURCE_DIR}\" \"${CMAKE_CURRENT_BINARY_DIR}\")")

    # The Describer sources must not name std or Entropy types; the check reads sources only, so it needs no tool
    add_test(NAME EntropyReflect.DescriberNames
        COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/tools/entropy-reflect
            -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckDescriberNames.cmake"
    )

    # The binder, its language modules and their template sets name no project type; the checks read sources only, so they need no tool
    add_test(NAME EntropyReflect.BinderNames
        COMMAND ${CMAKE_COMMAND} "-DPATHS=${CMAKE_CURRENT_SOURCE_DIR}/tools/entropy-reflect/bind|${CMAKE_CURRENT_SOURCE_DIR}/tools/entropy-reflect/modules" -DSTD_LITERALS=ON -DFOREIGN_INCLUDES=ON -DBUILTIN_ANNOTATIONS=ON
            -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckProjectNames.cmake"
    )
    add_test(NAME EntropyReflect.NameCheckPolicy
        COMMAND ${CMAKE_COMMAND} "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/reflect-name-policy"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckProjectNamesPolicy.cmake"
    )
    add_test(NAME EntropyReflect.TemplateNames
        COMMAND ${CMAKE_COMMAND} "-DPATHS=${CMAKE_CURRENT_SOURCE_DIR}/tools/entropy-reflect/modules/Reflect/templates"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckProjectNames.cmake"
    )

    # The generated Core code uses no RTTI: no dynamic_cast and no typeid
    add_test(NAME EntropyReflect.GeneratedNoRtti
        COMMAND ${CMAKE_COMMAND}
            "-DPATHS=${CMAKE_CURRENT_SOURCE_DIR}/src/generated"
            "-DOPTIONAL_PATHS=$<JOIN:$<TARGET_GENEX_EVAL:EntropyCore,$<TARGET_PROPERTY:EntropyCore,ENTROPY_REFLECT_GENERATOR_C_OUTPUTS>>,|>|${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect/entropy_core/$<CONFIG>/generated/csharp"
            "-DNAMES=dynamic_cast|typeid" -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckProjectNames.cmake"
    )

    # The generated C# declares no opaque pointer class except the one for void*
    add_test(NAME EntropyReflect.GeneratedHostTypes
        COMMAND ${CMAKE_COMMAND}
            "-DPATHS=${CMAKE_CURRENT_SOURCE_DIR}/src/generated"
            "-DOPTIONAL_PATHS=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect/entropy_core/$<CONFIG>/generated/csharp"
            "-DNAMES=class SWIGTYPE_p_" "-DALLOWED=class SWIGTYPE_p_void {"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckProjectNames.cmake"
    )
endif()

# Installation
include(GNUInstallDirs)

install(TARGETS EntropyCore
    EXPORT EntropyCoreTargets
    FILE_SET HEADERS DESTINATION include
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(EXPORT EntropyCoreTargets
    FILE EntropyCoreTargets.cmake
    NAMESPACE EntropyCore::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/EntropyCore
)

# Create config file
include(CMakePackageConfigHelpers)

configure_package_config_file(
    "cmake/EntropyCoreConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/EntropyCoreConfig.cmake"
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/EntropyCore
)

write_basic_package_version_file(
    EntropyCoreConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)

install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/EntropyCoreConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/EntropyCoreConfigVersion.cmake"
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EntropyReflect.cmake"
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EntropyReflectProperties.cmake"
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EntropyReflectCompat.cmake"
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EntropyReflectArtifacts.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/EntropyCore
)

# Runtime-only consumers still need module output definitions to attach their
# checked-in baseline without loading the host compiler package.
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tools/entropy-reflect/modules/"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/EntropyCore/modules
    FILES_MATCHING PATTERN "*.inja" PATTERN "*.jsonc"
)
