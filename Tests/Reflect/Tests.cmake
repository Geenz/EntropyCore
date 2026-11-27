# Retain Core's native reflection checks without requiring the downstream managed provider.
function(_entropy_register_reflect_tests source binary)
    set(CMAKE_CURRENT_SOURCE_DIR "${source}")
    set(CMAKE_CURRENT_BINARY_DIR "${binary}")
    set(_entropy_test_tool "$<TARGET_FILE:entropy-reflect>")
    # Diagnostic assertions include the process result: CTest's PASS_REGULAR_EXPRESSION alone ignores it.
    function(_entropy_reflect_checked_test)
        cmake_parse_arguments(PARSE_ARGV 0 check "" "NAME;EXPECTED_EXIT;EXPECTED_REGEX" "COMMAND")
        set(command_file "${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/commands/${check_NAME}-$<CONFIG>.cmake")
        file(GENERATE OUTPUT "${command_file}" CONTENT
            "set(_entropy_command [==[${check_COMMAND}]==])\nset(_entropy_expected_exit [==[${check_EXPECTED_EXIT}]==])\nset(_entropy_expected_regex [==[${check_EXPECTED_REGEX}]==])\n")
        add_test(NAME "${check_NAME}" COMMAND "${CMAKE_COMMAND}"
            "-DCOMMAND_FILE=${command_file}" -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckUnsupportedShapes.cmake")
    endfunction()

    if(TARGET entropy-reflect)
        _entropy_reflect_find_swig()
        find_program(_entropy_swig_dotnet NAMES dotnet)
        find_package(Python3 3.10 COMPONENTS Interpreter Development.SABIModule QUIET)
        set(_entropy_swig_python "")
        if(Python3_Interpreter_FOUND AND Python3_Development.SABIModule_FOUND)
            set(_entropy_swig_python "${Python3_EXECUTABLE}")
        elseif(Python3_Interpreter_FOUND)
            message(WARNING "entropy-reflect host skipped: Python not found, Development.SABIModule is missing from ${Python3_EXECUTABLE}")
        endif()
        set(_entropy_check_build_arguments
            "-DGENERATOR=${CMAKE_GENERATOR}" "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
            "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}" "-DCXX=${CMAKE_CXX_COMPILER}"
            "-DCC=${CMAKE_C_COMPILER}" "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}")
        foreach(_entropy_case IN ITEMS Bindings Conventional Seams Repeated Managed BindingMatrix HostNamesOverloads HostNamesFunctionType)
            set(_entropy_script CheckSwigComparison)
            set(_entropy_swig_case SwigComparison)

            if(_entropy_case STREQUAL "BindingMatrix")
                set(_entropy_swig_case BindingMatrix)
            endif()

            if(_entropy_case STREQUAL "HostNamesOverloads")
                set(_entropy_swig_case HostNamesOverloads)
            endif()

            if(_entropy_case STREQUAL "HostNamesFunctionType")
                set(_entropy_swig_case HostNamesFunctionType)
            endif()

            if(_entropy_case STREQUAL "Conventional")
                set(_entropy_swig_case SwigConventional)
            endif()

            if(_entropy_case STREQUAL "Seams")
                set(_entropy_swig_case SwigSeams)
            endif()

            if(_entropy_case STREQUAL "Repeated")
                set(_entropy_script CheckSwigRepeated)
            endif()

            if(_entropy_case STREQUAL "Managed")
                set(_entropy_script CheckSwigManaged)
            endif()
            add_test(NAME "EntropyReflect.Swig${_entropy_case}"
                COMMAND "${CMAKE_COMMAND}"
                    "-DTOOL=$<TARGET_FILE:entropy-reflect>" "-DSWIG=${ENTROPY_REFLECT_SWIG_EXECUTABLE}"
                    "-DCASE=${_entropy_swig_case}"
                    "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                    "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/Swig${_entropy_case}"
                    "-DCXX=${CMAKE_CXX_COMPILER}" "-DGENERATOR=${CMAKE_GENERATOR}"
                    "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
                    "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}" "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
                    "-DPYTHON=${_entropy_swig_python}" "-DINTERPRETER=${Python3_EXECUTABLE}" "-DDOTNET=${_entropy_swig_dotnet}"
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/${_entropy_script}.cmake")
            set_tests_properties("EntropyReflect.Swig${_entropy_case}" PROPERTIES TIMEOUT 1200
                SKIP_REGULAR_EXPRESSION "entropy-reflect host skipped:")
        endforeach()

        # Visual Studio's LLVM tools sit beside its MSVC tools; clang-cl runs under Ninja because the ClangCL toolset is not installed.
        set(_entropy_vs_root "")
        if(CMAKE_CXX_COMPILER MATCHES "^(.*)/VC/Tools/MSVC/")
            set(_entropy_vs_root "${CMAKE_MATCH_1}")
        endif()

        if(_entropy_vs_root)
            find_program(_entropy_clang_cl NAMES clang-cl HINTS "${_entropy_vs_root}/VC/Tools/Llvm/x64/bin")
            find_program(_entropy_lld_link NAMES lld-link HINTS "${_entropy_vs_root}/VC/Tools/Llvm/x64/bin")
            find_program(_entropy_llvm_rc NAMES llvm-rc HINTS "${_entropy_vs_root}/VC/Tools/Llvm/x64/bin")
            find_program(_entropy_llvm_mt NAMES llvm-mt HINTS "${_entropy_vs_root}/VC/Tools/Llvm/x64/bin")
            find_program(_entropy_clang_tidy NAMES clang-tidy HINTS "${_entropy_vs_root}/VC/Tools/Llvm/x64/bin")
            find_program(_entropy_ninja NAMES ninja HINTS "${_entropy_vs_root}/Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja")
        endif()

        if(_entropy_clang_cl AND _entropy_lld_link AND _entropy_llvm_rc AND _entropy_llvm_mt AND _entropy_ninja)
            foreach(_entropy_case IN ITEMS Seams BindingMatrix)
                set(_entropy_swig_case SwigSeams)
                if(_entropy_case STREQUAL "BindingMatrix")
                    set(_entropy_swig_case BindingMatrix)
                endif()

                add_test(NAME EntropyReflect.Swig${_entropy_case}Clang
                    COMMAND "${CMAKE_COMMAND}"
                        "-DTOOL=$<TARGET_FILE:entropy-reflect>" "-DSWIG=${ENTROPY_REFLECT_SWIG_EXECUTABLE}"
                        "-DCASE=${_entropy_swig_case}"
                        "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/Swig${_entropy_case}Clang"
                        "-DCXX=${_entropy_clang_cl}" "-DCC=${_entropy_clang_cl}"
                        "-DLINKER=${_entropy_lld_link}" "-DRC=${_entropy_llvm_rc}" "-DMT=${_entropy_llvm_mt}"
                        "-DGENERATOR=Ninja" "-DGENERATOR_PLATFORM=" "-DGENERATOR_TOOLSET="
                        "-DMAKE_PROGRAM=${_entropy_ninja}"
                        "-DPYTHON=${_entropy_swig_python}" "-DINTERPRETER=${Python3_EXECUTABLE}" "-DDOTNET=${_entropy_swig_dotnet}"
                        -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckSwigComparison.cmake")
                set_tests_properties(EntropyReflect.Swig${_entropy_case}Clang PROPERTIES TIMEOUT 600
                    SKIP_REGULAR_EXPRESSION "entropy-reflect host skipped:")
            endforeach()
        else()
            message(WARNING "entropy-reflect: clang-cl, lld-link, llvm-rc or ninja not found beside ${CMAKE_CXX_COMPILER}, so EntropyReflect.SwigSeamsClang and EntropyReflect.SwigBindingMatrixClang are not registered")
        endif()

        if(_entropy_ninja AND _entropy_clang_tidy AND _entropy_clang_cl AND _entropy_lld_link AND _entropy_llvm_rc AND _entropy_llvm_mt)
            add_test(NAME EntropyReflect.UnitOutputs
                COMMAND ${CMAKE_COMMAND}
                    "-DTOOL=${_entropy_test_tool}"
                    "-DSWIG=${ENTROPY_REFLECT_SWIG_EXECUTABLE}"
                    "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                    "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/UnitOutputs"
                    ${_entropy_check_build_arguments}
                    "-DNINJA=${_entropy_ninja}" "-DCLANG_TIDY=${_entropy_clang_tidy}"
                    "-DNINJA_TOOLS=-DCMAKE_CXX_COMPILER=${_entropy_clang_cl}|-DCMAKE_LINKER=${_entropy_lld_link}|-DCMAKE_RC_COMPILER=${_entropy_llvm_rc}|-DCMAKE_MT=${_entropy_llvm_mt}"
                    "-DTRIPLE=$<TARGET_PROPERTY:entropy-reflect,ENTROPY_REFLECT_DEFAULT_TRIPLE>"
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckUnitOutputs.cmake")
            set_tests_properties(EntropyReflect.UnitOutputs PROPERTIES TIMEOUT 900)
        else()
            message(WARNING "entropy-reflect: ninja or clang-tidy not found beside ${CMAKE_CXX_COMPILER}, so EntropyReflect.UnitOutputs is not registered")
        endif()

        if(_entropy_swig_dotnet)
            add_test(NAME EntropyReflect.CSharpGlobGuard
                COMMAND "${CMAKE_COMMAND}" "-DDOTNET=${_entropy_swig_dotnet}"
                    "-DPROJECTS=${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/SwigComparison/SwigComparison.csproj;${CMAKE_CURRENT_SOURCE_DIR}/Examples/CSharp/EntropyCoreExample.csproj"
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckCSharpGlobGuard.cmake")
            set_tests_properties(EntropyReflect.CSharpGlobGuard PROPERTIES TIMEOUT 180)
        endif()

        # Two headers whose seams spell one C# module class would overwrite each other's managed files.
        set(_entropy_class_clash_dir "${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/SwigClassClash")
        set(_entropy_class_clash_fixture_dir "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/Bind")
        file(WRITE "${_entropy_class_clash_dir}/headers.txt"
            "${_entropy_class_clash_fixture_dir}/SwigClassClash.h\n${_entropy_class_clash_fixture_dir}/SwigClass_Clash.h\n")
        file(WRITE "${_entropy_class_clash_dir}/fixture.manifest.json"
            "{\"format_version\": 1, \"name\": \"fixture\", \"split\": true,\n"
            " \"seams\": [{\"name\": \"fixture_runtime\", \"headers\": []},\n"
            "  {\"name\": \"fixture_SwigClassClash\", \"headers\": [\"${_entropy_class_clash_fixture_dir}/SwigClassClash.h\"]},\n"
            "  {\"name\": \"fixture_SwigClass_Clash\", \"headers\": [\"${_entropy_class_clash_fixture_dir}/SwigClass_Clash.h\"]},\n"
            "  {\"name\": \"fixture_functions\", \"headers\": []}],\n"
            " \"tool\": [], \"hosts\": {\"C\": [], \"CSharp\": [], \"Python\": []}, \"wrappers\": []}\n")
        _entropy_reflect_checked_test(NAME EntropyReflect.SwigClassClash
            EXPECTED_EXIT 1
            EXPECTED_REGEX "SWIG C# name 'FixtureSwigClassClash' of a generated type conflicts with 'FixtureSwigClassClash' of a generated type"
            COMMAND "${_entropy_test_tool}"
                --response-file "${_entropy_class_clash_fixture_dir}/flags.rsp"
                --header-list "${_entropy_class_clash_dir}/headers.txt"
                --output-dir "${_entropy_class_clash_dir}/output"
                --source-root "${_entropy_class_clash_fixture_dir}"
                --manifest "${_entropy_class_clash_dir}/fixture.manifest.json"
                --name fixture
                --prefix Fx
                --select entropy::class --select entropy::function --select entropy::field
                --generate Swig
        )

        # One header per host-name clash class; each error names both declarations.
        set(_entropy_host_names_dir "${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/HostNames")
        set(_entropy_host_names_regex_TypeCase "(Probe.*PROBE|PROBE.*Probe)")
        set(_entropy_host_names_regex_ModuleClass "(Fixture.*FIXTURE|FIXTURE.*Fixture)")
        set(_entropy_host_names_regex_FieldMethod "(count.*Count|Count.*count)")
        set(_entropy_host_names_regex_MethodCase "(value.*Value|Value.*value)")
        set(_entropy_host_names_regex_EnumStruct "(Probe.*PROBE|PROBE.*Probe)")

        foreach(_entropy_clash IN ITEMS TypeCase ModuleClass FieldMethod MethodCase EnumStruct)
            file(WRITE "${_entropy_host_names_dir}/${_entropy_clash}/headers.txt"
                "${_entropy_class_clash_fixture_dir}/HostNames${_entropy_clash}.h\n")
            _entropy_reflect_checked_test(NAME EntropyReflect.HostNames${_entropy_clash}
                EXPECTED_EXIT 1
                EXPECTED_REGEX "${_entropy_host_names_regex_${_entropy_clash}}"
                COMMAND "${_entropy_test_tool}"
                    --response-file "${_entropy_class_clash_fixture_dir}/flags.rsp"
                    --header-list "${_entropy_host_names_dir}/${_entropy_clash}/headers.txt"
                    --output-dir "${_entropy_host_names_dir}/${_entropy_clash}/output"
                    --source-root "${_entropy_class_clash_fixture_dir}"
                    --name fixture
                    --prefix Fx
                    --select entropy::class --select entropy::function --select entropy::field
                    --generate Swig
            )
            unset(_entropy_host_names_regex_${_entropy_clash})
        endforeach()
        unset(_entropy_clash)
        unset(_entropy_host_names_dir)

        # A field of a class marked entropy::class is selected without entropy::field being a selector.
        set(_entropy_selected_field_dir "${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/SelectedField")
        file(WRITE "${_entropy_selected_field_dir}/headers.txt" "${_entropy_class_clash_fixture_dir}/SelectedField.h\n")
        add_test(NAME EntropyReflect.SelectedFieldGenerate
            COMMAND "${_entropy_test_tool}"
                --response-file "${_entropy_class_clash_fixture_dir}/flags.rsp"
                --header-list "${_entropy_selected_field_dir}/headers.txt"
                --output-dir "${_entropy_selected_field_dir}/output"
                --source-root "${_entropy_class_clash_fixture_dir}"
                --name fixture
                --prefix Fx
                --select entropy::class --select entropy::function
                --generate Swig
        )
        set_tests_properties(EntropyReflect.SelectedFieldGenerate PROPERTIES
            FIXTURES_SETUP EntropyReflectSelectedField
            FAIL_REGULAR_EXPRESSION "\\[ERROR\\]"
        )
        _entropy_reflect_checked_test(NAME EntropyReflect.SelectedField
            EXPECTED_EXIT 0
            EXPECTED_REGEX "int number"
            COMMAND ${CMAKE_COMMAND} -E cat "${_entropy_selected_field_dir}/output/fixture.i")
        set_tests_properties(EntropyReflect.SelectedField PROPERTIES FIXTURES_REQUIRED EntropyReflectSelectedField)
        unset(_entropy_selected_field_dir)

        _entropy_reflect_checked_test(NAME EntropyReflect.Help
            EXPECTED_EXIT 0
            EXPECTED_REGEX "usage: entropy-reflect"
            COMMAND "${_entropy_test_tool}" --help)

        # Description tests: Tests/Reflect/Describe/Sample.h is described with its own marker, then checked against the
        # schema and, on MSVC where the checked-in projection was produced, against that projection (the declarations
        # located in Sample.h). The generate test fails on any logged error.
        set(_entropy_describe_dir "${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/Describe")
        file(WRITE "${_entropy_describe_dir}/headers.txt" "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/Describe/Sample.h\n")
        add_test(NAME EntropyReflect.DescribeGenerate
            COMMAND "${_entropy_test_tool}"
                --response-file "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
                --header-list "${_entropy_describe_dir}/headers.txt"
                --output-dir "${_entropy_describe_dir}/output"
                --source-root "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/Describe"
                --name sample
                --select sample::api
        )
        set_tests_properties(EntropyReflect.DescribeGenerate PROPERTIES
            FIXTURES_SETUP EntropyReflectDescribe
            FAIL_REGULAR_EXPRESSION "\\[ERROR\\]"
        )

        if(MSVC)
            add_test(NAME EntropyReflect.DescribeGolden
                COMMAND ${CMAKE_COMMAND}
                    "-DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/Describe/sample.msvc.projection.json"
                    "-DACTUAL=${_entropy_describe_dir}/output/sample.description.json"
                    -DFIXTURE=Sample.h
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CompareGolden.cmake"
            )
            set_tests_properties(EntropyReflect.DescribeGolden PROPERTIES FIXTURES_REQUIRED EntropyReflectDescribe)
        endif()

        # Annotation selection must also visit a variable template's underlying VarDecl.
        set(_entropy_variable_template_dir "${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/VariableTemplate")
        file(WRITE "${_entropy_variable_template_dir}/headers.txt" "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/Describe/VariableTemplate.h\n")
        add_test(NAME EntropyReflect.VariableTemplateGenerate
            COMMAND "${_entropy_test_tool}"
                --response-file "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/Bind/flags.rsp"
                --header-list "${_entropy_variable_template_dir}/headers.txt"
                --output-dir "${_entropy_variable_template_dir}/output"
                --source-root "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/Describe"
                --name variable_template
                --select sample::api
        )
        set_tests_properties(EntropyReflect.VariableTemplateGenerate PROPERTIES
            FIXTURES_SETUP EntropyReflectVariableTemplate
            FAIL_REGULAR_EXPRESSION "\\[ERROR\\]"
        )
        add_test(NAME EntropyReflect.VariableTemplateSelection
            COMMAND ${CMAKE_COMMAND}
                "-DACTUAL=${_entropy_variable_template_dir}/output/variable_template.description.json"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckVariableTemplate.cmake"
        )
        set_tests_properties(EntropyReflect.VariableTemplateSelection PROPERTIES
            FIXTURES_REQUIRED EntropyReflectVariableTemplate
        )
        unset(_entropy_variable_template_dir)

        find_package(Python3 3.11 COMPONENTS Interpreter QUIET)

        if(Python3_Interpreter_FOUND)
            # Dependency installation is explicit: CMake never runs pip or changes the interpreter.
            execute_process(COMMAND "${Python3_EXECUTABLE}" -I -B -c
                "import importlib.metadata; assert importlib.metadata.version('jsonschema') == '4.25.1'"
                RESULT_VARIABLE _entropy_schema_dependency_result
                OUTPUT_QUIET ERROR_QUIET)
            if(NOT _entropy_schema_dependency_result EQUAL 0)
                message(FATAL_ERROR "entropy-reflect schema tests require jsonschema==4.25.1 in ${Python3_EXECUTABLE}; explicitly install Tests/Reflect/requirements.txt with that interpreter before configuring")
            endif()
            unset(_entropy_schema_dependency_result)
            add_test(NAME EntropyReflect.SchemaValidator
                COMMAND Python3::Interpreter -I -B "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/test_validate_description.py")
            add_test(NAME EntropyReflect.DescribeSchema
                COMMAND Python3::Interpreter -I -B "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/validate_description.py"
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/entropy-reflect/description.schema.json"
                    "${_entropy_describe_dir}/output/sample.description.json"
            )
            set_tests_properties(EntropyReflect.DescribeSchema PROPERTIES FIXTURES_REQUIRED EntropyReflectDescribe)
            file(GLOB _entropy_swig_sources "${CMAKE_CURRENT_SOURCE_DIR}/tools/entropy-reflect/modules/Swig/*.cpp")
            file(GLOB _entropy_swig_headers "${CMAKE_CURRENT_SOURCE_DIR}/tools/entropy-reflect/modules/Swig/*.h")
            file(GLOB _entropy_reflect_test_scripts "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/*.py")
            add_test(NAME EntropyReflect.SwigFunctionLength
                COMMAND Python3::Interpreter -I -B "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckFunctionLength.py"
                    ${_entropy_swig_sources}
            )
            add_test(NAME EntropyReflect.HouseStyle
                COMMAND Python3::Interpreter -I -B "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckHouseStyle.py"
                    ${_entropy_swig_sources} ${_entropy_swig_headers} ${_entropy_reflect_test_scripts}
            )
            add_test(NAME EntropyReflect.HouseStyleSwigInvocations
                COMMAND Python3::Interpreter -I -B "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckHouseStyle.py"
                    --swig-invocations "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect"
            )
            unset(_entropy_swig_sources)
            unset(_entropy_swig_headers)
            unset(_entropy_reflect_test_scripts)
            add_test(NAME EntropyReflect.GeneratedLength
                COMMAND Python3::Interpreter -I -B "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckGeneratedLength.py"
                    --limit 10000 --python-limit 17000
                    "${binary}/entropy_reflect/entropy_core/$<CONFIG>/generated"
            )
        else()
            message(WARNING "entropy-reflect: no Python 3.11+ interpreter, so EntropyReflect.DescribeSchema is not registered and the description is not validated against its schema")
        endif()

        unset(_entropy_describe_dir)

        # Compatibility check: the Reflect module writes fixture.compat.json from CompatWidget.h, which must match the
        # checked-in baseline, and the check must report a baseline with the two fields or the two virtuals swapped as different.
        set(_entropy_compat_dir "${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/Compat")
        set(_entropy_compat_fixture_dir "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/Bind")
        file(WRITE "${_entropy_compat_dir}/headers.txt" "${_entropy_compat_fixture_dir}/CompatWidget.h\n")
        add_test(NAME EntropyReflect.CompatGenerate
            COMMAND "${_entropy_test_tool}"
                --response-file "${_entropy_compat_fixture_dir}/flags.rsp"
                --header-list "${_entropy_compat_dir}/headers.txt"
                --output-dir "${_entropy_compat_dir}/output"
                --source-root "${_entropy_compat_fixture_dir}"
                --name fixture
                --prefix Fx
                --select entropy::class --select entropy::function --select entropy::field
                --generate Reflect
        )
        set_tests_properties(EntropyReflect.CompatGenerate PROPERTIES
            FIXTURES_SETUP EntropyReflectCompat
            FAIL_REGULAR_EXPRESSION "\\[ERROR\\]"
        )
        add_test(NAME EntropyReflect.CompatMatch
            COMMAND ${CMAKE_COMMAND}
                "-DEXPECTED=${_entropy_compat_fixture_dir}/CompatWidget.compat.json"
                "-DACTUAL=${_entropy_compat_dir}/output/fixture.compat.json"
                -DUPDATE_TARGET=fixture_compat_update
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EntropyReflectCompat.cmake"
        )
        set_tests_properties(EntropyReflect.CompatMatch PROPERTIES FIXTURES_REQUIRED EntropyReflectCompat)
        _entropy_reflect_checked_test(NAME EntropyReflect.CompatBreak
            EXPECTED_EXIT 1
            EXPECTED_REGEX "differs from"
            COMMAND ${CMAKE_COMMAND}
                "-DEXPECTED=${_entropy_compat_fixture_dir}/CompatWidget.break.compat.json"
                "-DACTUAL=${_entropy_compat_dir}/output/fixture.compat.json"
                -DUPDATE_TARGET=fixture_compat_update
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EntropyReflectCompat.cmake"
        )
        set_tests_properties(EntropyReflect.CompatBreak PROPERTIES
            FIXTURES_REQUIRED EntropyReflectCompat
        )
        _entropy_reflect_checked_test(NAME EntropyReflect.CompatBreakVirtuals
            EXPECTED_EXIT 1
            EXPECTED_REGEX "differs from .*expected '[ ]*\"signature_key\": \"stop\\(\\)\",', generated '[ ]*\"signature_key\": \"start\\(\\)\",'"
            COMMAND ${CMAKE_COMMAND}
                "-DEXPECTED=${_entropy_compat_fixture_dir}/CompatWidget.break-virtuals.compat.json"
                "-DACTUAL=${_entropy_compat_dir}/output/fixture.compat.json"
                -DUPDATE_TARGET=fixture_compat_update
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EntropyReflectCompat.cmake"
        )
        set_tests_properties(EntropyReflect.CompatBreakVirtuals PROPERTIES
            FIXTURES_REQUIRED EntropyReflectCompat
        )

        # A baseline the update target creates after configuration must become a dependency of the check, so changing
        # only that baseline fails the next build.
        add_test(NAME EntropyReflect.CompatBaselineAfterConfigure
            COMMAND ${CMAKE_COMMAND}
                "-DTOOL=${_entropy_test_tool}"
                "-DMODULE=${CMAKE_CURRENT_SOURCE_DIR}/cmake/EntropyReflect.cmake"
                "-DFIXTURE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CompatBaseline"
                "-DTRIPLE=$<TARGET_PROPERTY:entropy-reflect,ENTROPY_REFLECT_DEFAULT_TRIPLE>"
                "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/CompatBaseline"
                "-DGENERATOR=${CMAKE_GENERATOR}"
                "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
                "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
                "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
                "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
                "-DSWIG=${ENTROPY_REFLECT_SWIG_EXECUTABLE}"
                "-DCONFIG=$<CONFIG>"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckCompatBaseline.cmake"
        )
        set_tests_properties(EntropyReflect.CompatBaselineAfterConfigure PROPERTIES TIMEOUT 360)


        # Each phase builds its own clean fixture so one CTest invocation stays well under ten minutes.
        foreach(_entropy_target_phase IN ITEMS Snapshot Dependency Inventory Graph Repair Resources Install)
            string(TOLOWER "${_entropy_target_phase}" _entropy_target_phase_key)
            add_test(NAME EntropyReflect.TargetProperties${_entropy_target_phase}
                COMMAND ${CMAKE_COMMAND}
                    "-DCORE_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}"
                    "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/TargetProperties${_entropy_target_phase}"
                    "-DPHASE=${_entropy_target_phase_key}"
                    "-DGENERATOR=${CMAKE_GENERATOR}"
                    "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
                    "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
                    "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
                    "-DSWIG=${ENTROPY_REFLECT_SWIG_EXECUTABLE}"
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckTargetProperties.cmake")
            set_tests_properties(EntropyReflect.TargetProperties${_entropy_target_phase} PROPERTIES TIMEOUT 600)
        endforeach()
        unset(_entropy_target_phase)
        unset(_entropy_target_phase_key)

        add_test(NAME EntropyReflect.CompatAliases
            COMMAND ${CMAKE_COMMAND}
                "-DTOOL=${_entropy_test_tool}"
                "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/CompatAliases"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckReflectCompatAliases.cmake")
        set_tests_properties(EntropyReflect.CompatAliases PROPERTIES TIMEOUT 180)

        add_test(NAME EntropyReflect.CompatScope
            COMMAND ${CMAKE_COMMAND}
                "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/CompatScope"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckCompatScope.cmake")
        set_tests_properties(EntropyReflect.CompatScope PROPERTIES TIMEOUT 120)

        add_test(NAME EntropyReflect.ValueTypes
            COMMAND ${CMAKE_COMMAND}
                "-DTOOL=${_entropy_test_tool}"
                "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/ValueTypes"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckValueTypes.cmake")
        set_tests_properties(EntropyReflect.ValueTypes PROPERTIES TIMEOUT 120)

        add_test(NAME EntropyReflect.UnsupportedShapes
            COMMAND ${CMAKE_COMMAND}
                "-DTOOL=${_entropy_test_tool}"
                "-DSWIG=${ENTROPY_REFLECT_SWIG_EXECUTABLE}"
                "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/UnsupportedShapes"
                ${_entropy_check_build_arguments}
                "-DPYTHON=${_entropy_swig_python}" "-DDOTNET=${_entropy_swig_dotnet}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckUnsupportedShapes.cmake")
        set_tests_properties(EntropyReflect.UnsupportedShapes PROPERTIES TIMEOUT 900)

        add_test(NAME EntropyReflect.ReflectOwnership
            COMMAND ${CMAKE_COMMAND}
                "-DTOOL=${_entropy_test_tool}"
                "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/ReflectOwnership"
                ${_entropy_check_build_arguments}
                -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckReflectOwnership.cmake")
        set_tests_properties(EntropyReflect.ReflectOwnership PROPERTIES TIMEOUT 300)

        add_test(NAME EntropyReflect.RecordNames
            COMMAND ${CMAKE_COMMAND}
                "-DTOOL=${_entropy_test_tool}"
                "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/RecordNames"
                ${_entropy_check_build_arguments}
                -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckRecordNames.cmake")
        set_tests_properties(EntropyReflect.RecordNames PROPERTIES TIMEOUT 120)

        add_test(NAME EntropyReflect.DescriberTraversal
            COMMAND ${CMAKE_COMMAND}
                "-DTOOL=${_entropy_test_tool}"
                "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/DescriberTraversal"
                ${_entropy_check_build_arguments}
                -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckDescriberTraversal.cmake")
        # The consolidated family suite configures and builds a CMake project per compiler probe.
        set_tests_properties(EntropyReflect.DescriberTraversal PROPERTIES TIMEOUT 600)

        # Compatibility ABI check: each CompatAbi variant must differ from its base in fixture.compat.json, because a function
        # or virtual return, an aggregate mirror field or a lowering changes the declarations the file records.
        set(_entropy_compat_abi_dir "${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/CompatAbi")
        set(_entropy_compat_abi_header_ReflectBase CompatAbi)
        set(_entropy_compat_abi_header_CBase CompatAbi)
        set(_entropy_compat_abi_header_FunctionReturn CompatAbiFunctionReturn)
        set(_entropy_compat_abi_header_VirtualReturn CompatAbiVirtualReturn)
        set(_entropy_compat_abi_header_MirrorField CompatAbiMirrorField)
        set(_entropy_compat_abi_set_ReflectBase Reflect)
        set(_entropy_compat_abi_set_CBase Swig)
        set(_entropy_compat_abi_set_FunctionReturn Reflect)
        set(_entropy_compat_abi_set_VirtualReturn Reflect)
        set(_entropy_compat_abi_set_MirrorField Swig)
        set(_entropy_compat_abi_base_FunctionReturn ReflectBase)
        set(_entropy_compat_abi_base_VirtualReturn ReflectBase)
        set(_entropy_compat_abi_base_MirrorField CBase)

        foreach(_entropy_run IN ITEMS ReflectBase CBase FunctionReturn VirtualReturn MirrorField)
            set(_entropy_run_dir "${_entropy_compat_abi_dir}/${_entropy_run}")

            file(WRITE "${_entropy_run_dir}/headers.txt" "${_entropy_compat_fixture_dir}/${_entropy_compat_abi_header_${_entropy_run}}.h\n")
            add_test(NAME EntropyReflect.CompatAbi${_entropy_run}Generate
                COMMAND "${_entropy_test_tool}"
                    --response-file "${_entropy_compat_fixture_dir}/flags.rsp"
                    --header-list "${_entropy_run_dir}/headers.txt"
                    --output-dir "${_entropy_run_dir}/output"
                    --source-root "${_entropy_compat_fixture_dir}"
                    --name fixture
                    --prefix Fx
                    --select entropy::class --select entropy::function --select entropy::field
                    --generate ${_entropy_compat_abi_set_${_entropy_run}}
            )
            set_tests_properties(EntropyReflect.CompatAbi${_entropy_run}Generate PROPERTIES
                FIXTURES_SETUP EntropyReflectCompatAbi${_entropy_run}
                FAIL_REGULAR_EXPRESSION "\\[ERROR\\]"
            )
        endforeach()

        foreach(_entropy_run IN ITEMS FunctionReturn VirtualReturn)
            set(_entropy_run_base "${_entropy_compat_abi_base_${_entropy_run}}")
            _entropy_reflect_checked_test(NAME EntropyReflect.Compat${_entropy_run}
                EXPECTED_EXIT 1
                EXPECTED_REGEX "differs from"
                COMMAND ${CMAKE_COMMAND}
                    "-DEXPECTED=${_entropy_compat_abi_dir}/${_entropy_run_base}/output/fixture.compat.json"
                    "-DACTUAL=${_entropy_compat_abi_dir}/${_entropy_run}/output/fixture.compat.json"
                    -DUPDATE_TARGET=fixture_compat_update
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EntropyReflectCompat.cmake"
            )
            set_tests_properties(EntropyReflect.Compat${_entropy_run} PROPERTIES
                FIXTURES_REQUIRED "EntropyReflectCompatAbi${_entropy_run_base};EntropyReflectCompatAbi${_entropy_run}"
            )
        endforeach()

        # Unmarked reachable aggregate fields belong to the generated binding surface,
        # while the neutral reflection compatibility manifest covers selected declarations.
        foreach(_entropy_variant IN ITEMS CBase MirrorField)
            if(_entropy_variant STREQUAL CBase)
                set(_entropy_field_pattern "int left;")
            else()
                set(_entropy_field_pattern "double left;")
            endif()
            _entropy_reflect_checked_test(NAME EntropyReflect.Compat${_entropy_variant}Field
                EXPECTED_EXIT 0 EXPECTED_REGEX "${_entropy_field_pattern}"
                COMMAND ${CMAKE_COMMAND} -E cat "${_entropy_compat_abi_dir}/${_entropy_variant}/output/fixture.i")
            set_tests_properties(EntropyReflect.Compat${_entropy_variant}Field PROPERTIES
                FIXTURES_REQUIRED EntropyReflectCompatAbi${_entropy_variant})
        endforeach()
        _entropy_reflect_checked_test(NAME EntropyReflect.CompatMirrorField
            EXPECTED_EXIT 1 EXPECTED_REGEX ".*"
            COMMAND ${CMAKE_COMMAND} -E compare_files
                "${_entropy_compat_abi_dir}/CBase/output/fixture.i"
                "${_entropy_compat_abi_dir}/MirrorField/output/fixture.i")
        set_tests_properties(EntropyReflect.CompatMirrorField PROPERTIES
            FIXTURES_REQUIRED "EntropyReflectCompatAbiCBase;EntropyReflectCompatAbiMirrorField")

        # Specialization ids: both aliases of SpecializationIds.h must reflect under their own ids, in either declaration order,
        # and the ordinary record keeps the id of its qualified name.
        foreach(_entropy_run IN ITEMS SpecializationIds SpecializationIdsReordered)
            set(_entropy_run_dir "${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/${_entropy_run}")
            file(WRITE "${_entropy_run_dir}/headers.txt" "${_entropy_compat_fixture_dir}/${_entropy_run}.h\n")
            add_test(NAME EntropyReflect.${_entropy_run}Generate
                COMMAND "${_entropy_test_tool}"
                    --response-file "${_entropy_compat_fixture_dir}/flags.rsp"
                    --header-list "${_entropy_run_dir}/headers.txt"
                    --output-dir "${_entropy_run_dir}/output"
                    --source-root "${_entropy_compat_fixture_dir}"
                    --name fixture
                    --prefix Fx
                    --select entropy::class --select entropy::function --select entropy::field
                    --generate Reflect
            )
            set_tests_properties(EntropyReflect.${_entropy_run}Generate PROPERTIES
                FIXTURES_SETUP EntropyReflect${_entropy_run}
                FAIL_REGULAR_EXPRESSION "\\[ERROR\\]"
            )
            add_test(NAME EntropyReflect.${_entropy_run}Match
                COMMAND ${CMAKE_COMMAND}
                    "-DEXPECTED=${_entropy_compat_fixture_dir}/SpecializationIds.compat.json"
                    "-DACTUAL=${_entropy_run_dir}/output/fixture.compat.json"
                    -DUPDATE_TARGET=fixture_compat_update
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EntropyReflectCompat.cmake"
            )
            set_tests_properties(EntropyReflect.${_entropy_run}Match PROPERTIES FIXTURES_REQUIRED EntropyReflect${_entropy_run})
        endforeach()

        set(_entropy_specialization_table "${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/SpecializationIds/output/fixture.reflect.cpp")
        _entropy_reflect_checked_test(NAME EntropyReflect.SpecializationIdsReflect
            EXPECTED_EXIT 0
            EXPECTED_REGEX "FxFloatBoxReflectedType = [{]\"FloatBox\", 0xe7fe18c32fa3bde5ull.*FxIntBoxReflectedType = [{]\"IntBox\", 0x95ac2260942dca38ull"
            COMMAND ${CMAKE_COMMAND} -E cat "${_entropy_specialization_table}"
        )
        set_tests_properties(EntropyReflect.SpecializationIdsReflect PROPERTIES
            FIXTURES_REQUIRED EntropyReflectSpecializationIds
        )
        _entropy_reflect_checked_test(NAME EntropyReflect.SpecializationIdsOrdinary
            EXPECTED_EXIT 0
            EXPECTED_REGEX "FxPlainReflectedType = [{]\"Plain\", 0xd3ac25caeb8bdb72ull"
            COMMAND ${CMAKE_COMMAND} -E cat "${_entropy_specialization_table}"
        )
        set_tests_properties(EntropyReflect.SpecializationIdsOrdinary PROPERTIES
            FIXTURES_REQUIRED EntropyReflectSpecializationIds
        )

        foreach(_entropy_run IN ITEMS ReflectBase CBase FunctionReturn VirtualReturn MirrorField)
            unset(_entropy_compat_abi_header_${_entropy_run})
            unset(_entropy_compat_abi_set_${_entropy_run})
            unset(_entropy_compat_abi_base_${_entropy_run})
        endforeach()

        unset(_entropy_run)
        unset(_entropy_run_dir)
        unset(_entropy_run_base)
        unset(_entropy_compat_abi_dir)
        unset(_entropy_specialization_table)
        unset(_entropy_compat_dir)
        unset(_entropy_compat_fixture_dir)

        set(_entropy_layout_fixture_dir "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/Bind")
        if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
            set(_entropy_layout_pack_option /Zp1)
        else()
            set(_entropy_layout_pack_option -fpack-struct=1)
        endif()

        foreach(_entropy_fixture_case IN ITEMS NonStandardLayout NonStandardLayoutBitFields NonStandardLayoutDeclarators ReflectShapes VolatileFields BoxConst BoxCast)
            add_test(NAME EntropyReflect.${_entropy_fixture_case}
                COMMAND ${CMAKE_COMMAND}
                    "-DCASE=${_entropy_fixture_case}"
                    "-DTOOL=${_entropy_test_tool}"
                    "-DSWIG=${ENTROPY_REFLECT_SWIG_EXECUTABLE}"
                    "-DFIXTURE_DIR=${_entropy_layout_fixture_dir}"
                    "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                    "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/${_entropy_fixture_case}"
                    "-DPACK_OPTION=${_entropy_layout_pack_option}"
                    ${_entropy_check_build_arguments}
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckFixturePipeline.cmake")
            set_tests_properties(EntropyReflect.${_entropy_fixture_case} PROPERTIES TIMEOUT 600)
        endforeach()

        foreach(_entropy_run IN ITEMS COverloads CRichMirror)
            add_test(NAME EntropyReflect.${_entropy_run}
                COMMAND ${CMAKE_COMMAND}
                    "-DTOOL=${_entropy_test_tool}"
                    "-DSWIG=${ENTROPY_REFLECT_SWIG_EXECUTABLE}"
                    "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                    "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/${_entropy_run}"
                    ${_entropy_check_build_arguments}
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/Check${_entropy_run}.cmake")
            set_tests_properties(EntropyReflect.${_entropy_run} PROPERTIES TIMEOUT 300)
        endforeach()

        add_test(NAME EntropyReflect.StandaloneEnums COMMAND ${CMAKE_COMMAND}
            "-DTOOL=${_entropy_test_tool}" "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
            "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/StandaloneEnums"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckStandaloneEnums.cmake")
        add_test(NAME EntropyReflect.CBytes
            COMMAND ${CMAKE_COMMAND}
                "-DTOOL=${_entropy_test_tool}"
                "-DSWIG=${ENTROPY_REFLECT_SWIG_EXECUTABLE}"
                "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/CBytes"
                ${_entropy_check_build_arguments}
                -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckCBytes.cmake")
        set_tests_properties(EntropyReflect.CBytes PROPERTIES TIMEOUT 300)

        add_test(NAME EntropyReflect.DescriptionReuse
            COMMAND ${CMAKE_COMMAND}
                "-DTOOL=${_entropy_test_tool}"
                "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/DescriptionReuse"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckDescriptionReuse.cmake")
        set_tests_properties(EntropyReflect.DescriptionReuse PROPERTIES TIMEOUT 90)

        add_test(NAME EntropyReflect.ListedHeaders
            COMMAND ${CMAKE_COMMAND}
                "-DTOOL=${_entropy_test_tool}"
                "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
                "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/ListedHeaders"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Reflect/CheckListedHeaders.cmake")
        set_tests_properties(EntropyReflect.ListedHeaders PROPERTIES TIMEOUT 180)

        foreach(_entropy_run IN ITEMS EnumConstantDefault StringOffsetDefault)
            set(_entropy_run_dir "${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/${_entropy_run}")
            file(WRITE "${_entropy_run_dir}/headers.txt" "${_entropy_layout_fixture_dir}/${_entropy_run}.h\n")
            add_test(NAME EntropyReflect.${_entropy_run}Generate
                COMMAND "${_entropy_test_tool}"
                    --response-file "${_entropy_layout_fixture_dir}/flags.rsp"
                    --header-list "${_entropy_run_dir}/headers.txt"
                    --output-dir "${_entropy_run_dir}/output"
                    --source-root "${_entropy_layout_fixture_dir}"
                    --name fixture
                    --prefix Fx
                    --library FixtureC
                    --select entropy::class --select entropy::function --select entropy::field
                    --generate Swig
            )
            set_tests_properties(EntropyReflect.${_entropy_run}Generate PROPERTIES
                FIXTURES_SETUP EntropyReflect${_entropy_run}
                FAIL_REGULAR_EXPRESSION "\\[ERROR\\]"
            )
        endforeach()


        # A default the describer cannot resolve to a value is recorded with no value.
        _entropy_reflect_checked_test(NAME EntropyReflect.StringOffsetDefaultDescription
            EXPECTED_EXIT 0
            EXPECTED_REGEX "\"text\": \"STORED_TEXT \\+ 6\",[^}]*\"value\": null"
            COMMAND ${CMAKE_COMMAND} -E cat "${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect_tests/StringOffsetDefault/output/fixture.description.json"
        )
        set_tests_properties(EntropyReflect.StringOffsetDefaultDescription PROPERTIES
            FIXTURES_REQUIRED EntropyReflectStringOffsetDefault
        )

        unset(_entropy_run)
        unset(_entropy_run_dir)
        unset(_entropy_layout_fixture_dir)
        unset(_entropy_layout_pack_option)
        unset(_entropy_fixture_case)
    endif()

endfunction()
