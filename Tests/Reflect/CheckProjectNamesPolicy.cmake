# Verify the source-vocabulary exception without exempting generated output.
cmake_minimum_required(VERSION 3.28)
if(NOT WORK_DIR)
    message(FATAL_ERROR "WORK_DIR is required")
endif()

function(check_case name filename source expected)
    file(MAKE_DIRECTORY "${WORK_DIR}")
    file(REAL_PATH "${WORK_DIR}" root)
    set(directory "${root}/${name}")
    if(EXISTS "${directory}" OR IS_SYMLINK "${directory}")
        file(REAL_PATH "${directory}" directory)
    else()
        cmake_path(NORMAL_PATH directory)
    endif()
    cmake_path(IS_PREFIX root "${directory}" NORMALIZE contained)
    if(NOT contained OR directory STREQUAL root)
        message(FATAL_ERROR "CheckProjectNamesPolicy: case directory must remain below WORK_DIR")
    endif()
    # A case owns its fixture directory; renamed producer files from prior runs must not be scanned.
    file(REMOVE_RECURSE "${directory}")
    get_filename_component(parent "${directory}/${filename}" DIRECTORY)
    file(MAKE_DIRECTORY "${parent}")
    file(WRITE "${directory}/fixture.h" "struct Sample {};\n")
    file(WRITE "${directory}/${filename}" "${source}")
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DPATHS=${directory}" ${ARGN}
        -P "${CMAKE_CURRENT_LIST_DIR}/CheckProjectNames.cmake"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 30)
    if(expected STREQUAL "")
        if(NOT result EQUAL 0)
            message(FATAL_ERROR "${name} unexpectedly failed: ${output}\n${error}")
        endif()
    elseif(result EQUAL 0 OR NOT "${output}\n${error}" MATCHES "${expected}")
        message(FATAL_ERROR "${name} did not reject with '${expected}': ${output}\n${error}")
    endif()
    message(STATUS "CheckProjectNamesPolicy: ${name} passed")
endfunction()

set(registrations [=[
declaration.qualifiedName() == "std::error_code";
declaration.qualifiedName() == "std::function";
{"std::chrono::duration", TimeRole::Duration};
{"std::chrono::time_point", TimeRole::TimePoint};
{"std::ratio", TimeRole::Ratio};
{"std::chrono::system_clock", TimeRole::SystemClock};
{"std::chrono::steady_clock", TimeRole::SteadyClock};
const char* diagnostic = "source shape";
]=])
set(signature "Resolver::Resolver(const Description& index)")
check_case(vocabulary "modules/C/Resolver.cpp" "${signature}\n{\n${registrations}}\n" "" -DSTD_LITERALS=ON)
check_case(emitted "modules/C/Resolver.cpp"
    "${signature}\n{\n${registrations}const char* emitted = \"std::chrono::duration\";\n}\n"
    "string literal containing std" -DSTD_LITERALS=ON)
check_case(other-method "modules/C/Resolver.cpp" "void render()\n{\n${registrations}}\n"
    "string literal containing std" -DSTD_LITERALS=ON)
check_case(callback-emitted "modules/C/Model.cpp" "const char* emitted = \"std::function<int()>\";\n"
    "string literal containing std" -DSTD_LITERALS=ON)
check_case(other-type "modules/C/Resolver.cpp"
    "${signature}\n{\nconst char* emitted = \"std::vector\";\n}\n"
    "string literal containing std" -DSTD_LITERALS=ON)
check_case(other-producer "Other.cpp" "${signature}\n{\n${registrations}}\n"
    "string literal containing std" -DSTD_LITERALS=ON)
check_case(former-spelling-comparison "modules/C/Resolver.cpp"
    "bool Resolver::resolveTime(Use& use)\n{\ntime.clock == \"std::chrono::system_clock\";\n}\n"
    "string literal containing std" -DSTD_LITERALS=ON)

set(span [=[core.value("qualified", std::string()) == "std::span";]=])
check_case(span-source-fact "modules/C/Resolver.cpp"
    "void Resolver::completeNativeUse(Use& use)\n{\n${span}\nconst char* diagnostic = \"extent\";\n}\n"
    "" -DSTD_LITERALS=ON)
check_case(span-emitted "modules/C/Resolver.cpp"
    "void Resolver::completeNativeUse(Use& use)\n{\n${span}\nconst char* emitted = \"std::span\";\n}\n"
    "string literal containing std" -DSTD_LITERALS=ON)
check_case(span-other-method "modules/C/Resolver.cpp" "void render()\n{\n${span}\n}\n"
    "string literal containing std" -DSTD_LITERALS=ON)

set(annotation_roles [=[
owner->value("qualified", std::string()) != "EntropyEngine::Core::ReflectPurpose";
owner->value("qualified", std::string()) != "EntropyEngine::Core::ReflectUseSite";
]=])
check_case(annotation-roles "bind/Annotations.cpp" "void Annotations::readDefinitions()\n{\n${annotation_roles}}\n"
    "" -DBUILTIN_ANNOTATIONS=ON)
check_case(annotation-roles-disabled "bind/Annotations.cpp" "void Annotations::readDefinitions()\n{\n${annotation_roles}}\n"
    "holds 'Entropy'")
check_case(annotation-emitted "bind/Annotations.cpp"
    "void Annotations::readDefinitions()\n{\n${annotation_roles}const char* emitted = \"EntropyEngine::Core::ReflectPurpose\";\n}\n"
    "holds 'Entropy'" -DBUILTIN_ANNOTATIONS=ON)
check_case(annotation-other-method "bind/Annotations.cpp" "void render()\n{\n${annotation_roles}}\n"
    "holds 'Entropy'" -DBUILTIN_ANNOTATIONS=ON)
check_case(annotation-other-producer "Other.cpp" "void Annotations::readDefinitions()\n{\n${annotation_roles}}\n"
    "holds 'Entropy'" -DBUILTIN_ANNOTATIONS=ON)
check_case(former-selector-registry "modules/C/Selector.cpp"
    "Selector::Selector(const Description& index)\n{\n${annotation_roles}}\n"
    "holds 'Entropy'" -DBUILTIN_ANNOTATIONS=ON)

set(marker_targets [=[
marker == "entropy::class";
marker == "entropy::field";
marker == "entropy::function";
]=])
check_case(marker-targets "bind/Annotations.cpp"
    "Annotations::Annotations(const Facts& facts, Report& report)\n{\n${marker_targets}}\n"
    "" -DBUILTIN_ANNOTATIONS=ON)
check_case(marker-targets-emitted "bind/Annotations.cpp"
    "Annotations::Annotations(const Facts& facts, Report& report)\n{\n${marker_targets}const char* emitted = \"entropy::field\";\n}\n"
    "holds 'entropy::'" -DBUILTIN_ANNOTATIONS=ON)
check_case(marker-targets-other-method "bind/Annotations.cpp" "void render()\n{\n${marker_targets}}\n"
    "holds 'entropy::'" -DBUILTIN_ANNOTATIONS=ON)

set(vehicle_signature "bool Annotations::isDefinitionVehicle(std::string_view name)")
set(vehicle [=[return name == "entropy::annotation";]=])
check_case(definition-vehicle "bind/Annotations.cpp" "${vehicle_signature}\n{\n${vehicle}\n}\n"
    "" -DBUILTIN_ANNOTATIONS=ON)
check_case(definition-vehicle-emitted "bind/Annotations.cpp"
    "${vehicle_signature}\n{\n${vehicle}\nconst char* emitted = \"entropy::annotation\";\n}\n"
    "holds 'entropy::'" -DBUILTIN_ANNOTATIONS=ON)
check_case(definition-vehicle-other-method "bind/Annotations.cpp"
    "void Annotations::readDefinitions()\n{\n${vehicle}\n}\n"
    "holds 'entropy::'" -DBUILTIN_ANNOTATIONS=ON)
check_case(definition-vehicle-marker-comparison "bind/Annotations.cpp"
    "Annotations::Annotations(const Facts& facts, Report& report)\n{\nmarker == \"entropy::annotation\";\n}\n"
    "holds 'entropy::'" -DBUILTIN_ANNOTATIONS=ON)

check_case(former-provider-registry "modules/C/CLanguageModule.cpp"
    "void CLanguageModule::registerAnnotations(Annotations& annotations) const\n{\n${annotation_roles}}\n"
    "holds 'Entropy'" -DBUILTIN_ANNOTATIONS=ON)

set(membership_markers [=[
source.hasMarker(*entry, "entropy::class");
source.hasMarker(declaration, "entropy::class");
source.hasMarker(field.json(), "entropy::field");
]=])
check_case(membership-markers "modules/Reflect/ReflectLanguageModule.cpp"
    "void ReflectLanguageModule::complete(const Description& input)\n{\n${membership_markers}}\n"
    "" -DBUILTIN_ANNOTATIONS=ON)
check_case(membership-markers-emitted "modules/Reflect/ReflectLanguageModule.cpp"
    "void ReflectLanguageModule::complete(const Description& input)\n{\n${membership_markers}const char* emitted = \"entropy::class\";\n}\n"
    "holds 'entropy::'" -DBUILTIN_ANNOTATIONS=ON)
check_case(membership-markers-other-method "modules/Reflect/ReflectLanguageModule.cpp"
    "void render()\n{\n${membership_markers}}\n"
    "holds 'entropy::'" -DBUILTIN_ANNOTATIONS=ON)

set(lexer_includes "#include <clang/Basic/LangOptions.h>\n#include <clang/Lex/Lexer.h>\n#include <llvm/TargetParser/Triple.h>\n")
check_case(lexer-dependencies "modules/C/CView.cpp" "${lexer_includes}" "" -DFOREIGN_INCLUDES=ON)
check_case(lexer-other-header "modules/C/CView.cpp" "${lexer_includes}#include <clang/AST/Decl.h>\n"
    "includes a clang or llvm header" -DFOREIGN_INCLUDES=ON)
check_case(lexer-other-producer "Other.cpp" "${lexer_includes}"
    "includes a clang or llvm header" -DFOREIGN_INCLUDES=ON)

check_case(source-facts "example.description.json"
    "{\"id\":\"enumerator:EntropyEngine::Core::ReflectPurpose::Adopt\"}\n" "")
check_case(generated-symbol "example.h" "struct EntropyVisible {};\n" "holds 'Entropy'")
check_case(generated-report "example.bound.json" "{\"c_name\":\"EntropyVisible\"}\n" "holds 'Entropy'")
check_case(completed-facts "example.bound.json"
    [=[{"products":{"Reflect":{"id":"enumerator:EntropyEngine::Core::ReflectPurpose::Adopt"}},"views":{"C":{"c_name":"Sample"}}}]=]
    "")
check_case(completed-view-symbol "example.bound.json"
    [=[{"products":{"Reflect":{"id":"enumerator:EntropyEngine::Core::ReflectPurpose::Adopt"}},"views":{"C":{"c_name":"EntropyVisible"}}}]=]
    "holds 'Entropy'")
