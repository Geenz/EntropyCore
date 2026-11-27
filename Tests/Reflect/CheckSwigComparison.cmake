foreach(required IN ITEMS TOOL SWIG SOURCE_DIR WORK_DIR)
    if("${${required}}" STREQUAL "")
        message(FATAL_ERROR "Missing test parameter ${required}")
    endif()
endforeach()

if(NOT CASE)
    set(CASE SwigComparison)
endif()

set(fixture "${SOURCE_DIR}/Tests/Reflect/Bind")
file(MAKE_DIRECTORY "${WORK_DIR}")

function(checked)
    execute_process(COMMAND ${ARGV} WORKING_DIRECTORY "${WORK_DIR}"
        TIMEOUT 180 RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)

    if(NOT "${result}" STREQUAL "0")
        message(FATAL_ERROR "Command failed (${result}): ${ARGV}\n${output}\n${error}")
    endif()
endfunction()

include("${CMAKE_CURRENT_LIST_DIR}/CheckBuild.cmake")

set(case_arguments)

if(CASE STREQUAL "HostNamesOverloads" OR CASE STREQUAL "HostNamesFunctionType")
    set(header_owner "${WORK_DIR}/${CASE}-owner.cpp")
    file(WRITE "${header_owner}" "#include \"${fixture}/${CASE}.h\"\n")
    set(case_arguments HEADERS "${fixture}/${CASE}.h" OWNER_SOURCES "${header_owner}")
endif()

entropy_reflect_swig_case("${CASE}" ${case_arguments} RESULT_VARIABLE swig_result OUTPUT_VARIABLE swig_output)

if(NOT "${swig_result}" STREQUAL "0")
    message(FATAL_ERROR "The ${CASE} SWIG project failed (${swig_result})\n${swig_output}")
endif()

set(swig_build "${WORK_DIR}/${CASE}-swig")
file(READ "${generated}/fixture.i" interface)

if(CASE STREQUAL "BindingMatrix")
    set(swig_source "${SOURCE_DIR}/tools/entropy-reflect/modules/Swig")
    checked("${INTERPRETER}" -I -B "${SOURCE_DIR}/Tests/Reflect/CheckBindingRows.py"
        --types "${swig_source}/Types.json" --header "${fixture}/BindingMatrix.h"
        --drivers "${fixture}/BindingMatrix.c" "${fixture}/BindingMatrix.cs" "${fixture}/BindingMatrix.py"
        --expected "${fixture}/BindingMatrix.expected.json" --compat "${generated}/fixture.compat.json")

    if(PYTHON)
        file(READ "${generated}/fixture.Python_wrap.cxx" python_wrapper)

        function(check_python_thread_release name expected)
            string(FIND "${python_wrapper}" "SWIGINTERN PyObject *_wrap_${name}(" start)

            if(start LESS 0)
                message(FATAL_ERROR "The generated Python wrapper has no ${name} entry point")
            endif()

            string(SUBSTRING "${python_wrapper}" ${start} -1 remaining)
            string(FIND "${remaining}" "\nSWIGINTERN PyObject *" next)

            if(next LESS 0)
                message(FATAL_ERROR "The generated Python wrapper has no function after ${name}")
            endif()

            string(SUBSTRING "${remaining}" 0 ${next} body)
            string(FIND "${body}" "SWIG_PYTHON_THREAD_BEGIN_ALLOW;" release)
            set(actual OFF)

            if(release GREATER_EQUAL 0)
                set(actual ON)
            endif()

            if(NOT actual STREQUAL expected)
                message(FATAL_ERROR "The ${name} Python wrapper has thread release ${actual}, expected ${expected}")
            endif()
        endfunction()

        check_python_thread_release(Rows_r15_parameter_bytespan OFF)
        check_python_thread_release(Rows_r01_parameter_int ON)
    endif()
endif()

if(CASE STREQUAL "SwigComparison")
    string(FIND "${interface}" "internal global::System.IDisposable swigOwner;" owner_field)

    if(owner_field LESS 0)
        message(FATAL_ERROR "The shared SWIG interface does not emit the owner field for fixture::LifetimeContract")
    endif()
endif()

if(CASE STREQUAL "SwigConventional")
    foreach(expected IN ITEMS "%interface_impl(fixture::ConvProvider);" "VOLARY_REF(fixture::ConvRef, fixture::ConvWorker")
        string(FIND "${interface}" "${expected}" expected_position)

        if(expected_position LESS 0)
            message(FATAL_ERROR "The shared SWIG interface does not contain ${expected}")
        endif()
    endforeach()

    file(READ "${generated}/fixture.compat.json" compat)
    string(JSON omission_count LENGTH "${compat}" omissions)
    set(dropped_base FALSE)

    if(omission_count GREATER 0)
        math(EXPR omission_last "${omission_count} - 1")

        foreach(index RANGE 0 ${omission_last})
            string(JSON reason GET "${compat}" omissions ${index} reason)
            string(JSON target_count LENGTH "${compat}" omissions ${index} targets)
            set(targets "")
            math(EXPR target_last "${target_count} - 1")

            foreach(target_index RANGE 0 ${target_last})
                string(JSON target GET "${compat}" omissions ${index} targets ${target_index})
                list(APPEND targets "${target}")
            endforeach()

            list(JOIN targets "," joined_targets)

            if(reason MATCHES "base 'fixture::ConvTitled'" AND joined_targets STREQUAL "csharp")
                set(dropped_base TRUE)
            endif()
        endforeach()
    endif()

    if(NOT dropped_base)
        message(FATAL_ERROR "The compat omissions do not record the dropped base 'fixture::ConvTitled' for csharp")
    endif()
endif()

if(CASE STREQUAL "SwigComparison" OR CASE STREQUAL "SwigConventional")
    file(READ "${generated}/fixture.h" c_header)
    string(FIND "${c_header}" "/* Lifetime: " lifetime_comment)

    if(lifetime_comment LESS 0)
        message(FATAL_ERROR "The generated C header does not state its lifetime edges")
    endif()
endif()

# The seams of the SwigSeams unit, in seam order: a stub holds no wrappers of its own.
set(seam_names runtime SwigSeamsBase SwigSeamsA SwigSeamsB SwigSeamsPump SwigSeamsCycleX SwigSeamsCycleY SwigSeamsEmpty SwigSeamsOther functions)
set(stub_names SwigSeamsPump SwigSeamsCycleY SwigSeamsEmpty)
set(seam_classes Object Stats Service Worker Gadget Listener Hub Probe CycleX CycleY)

# Fails unless the generated directory holds exactly one file per seam with the given suffix.
function(assert_seam_files suffix)
    string(REPLACE "." "\\." suffix_pattern "${suffix}")
    file(GLOB found RELATIVE "${generated}" "${generated}/fixture_*${suffix}")
    list(FILTER found INCLUDE REGEX "^fixture_[A-Za-z]+${suffix_pattern}$")
    set(expected)

    foreach(seam IN LISTS seam_names)
        list(APPEND expected "fixture_${seam}${suffix}")
    endforeach()

    list(SORT found)
    list(SORT expected)

    if(NOT found STREQUAL expected)
        message(FATAL_ERROR "The seam files ending ${suffix} are\n${found}\nexpected\n${expected}")
    endif()
endfunction()

if(CASE STREQUAL "SwigSeams")
    foreach(suffix IN ITEMS .i .h .cpp)
        assert_seam_files("${suffix}")
    endforeach()

    if(DOTNET)
        assert_seam_files(.CSharp_wrap.cxx)
    endif()

    if(PYTHON)
        assert_seam_files(.Python_wrap.cxx)
        assert_seam_files(.py)
    endif()

    foreach(prelude_file IN ITEMS fixture.i fixture.h)
        if(NOT EXISTS "${generated}/${prelude_file}")
            message(FATAL_ERROR "The split unit does not emit ${prelude_file}")
        endif()
    endforeach()

    foreach(seam IN LISTS stub_names)
        file(READ "${generated}/fixture_${seam}.cpp" stub_wrapper)

        foreach(class_name IN LISTS seam_classes)
            string(FIND "${stub_wrapper}" "fixture_${class_name}_" class_position)

            if(NOT class_position LESS 0)
                message(FATAL_ERROR "The stub fixture_${seam}.cpp holds a wrapper of ${class_name}")
            endif()
        endforeach()
    endforeach()

    foreach(seam IN LISTS seam_names)
        file(READ "${generated}/fixture_${seam}.cpp" seam_wrapper)
        string(FIND "${seam_wrapper}" "fixture_pump" pump_position)

        if(seam STREQUAL "functions" AND pump_position LESS 0)
            message(FATAL_ERROR "The pump wrapper is missing from fixture_functions.cpp")
        endif()

        if(NOT seam STREQUAL "functions" AND NOT pump_position LESS 0)
            message(FATAL_ERROR "The pump wrapper sits in fixture_${seam}.cpp, not in fixture_functions.cpp")
        endif()
    endforeach()

    if(PYTHON)
        foreach(published_header IN LISTS python_only_headers)
            if(published_header MATCHES "fixture_python_only\\.h$")
                message(FATAL_ERROR "The Python-only split unit publishes ${published_header}, which includes seam headers no host generates")
            endif()
        endforeach()
    endif()

    file(READ "${generated}/fixture_SwigSeamsCycleX.cpp" cycle_wrapper)
    string(FIND "${cycle_wrapper}" "fixture_CycleY_new" cycle_position)

    if(cycle_position LESS 0)
        message(FATAL_ERROR "The mutually dependent CycleY did not merge into the CycleX seam")
    endif()
endif()

get_filename_component(native_dir "${native}" DIRECTORY)

if(NOT "${c_program}" STREQUAL "")
    checked("${CMAKE_COMMAND}" -E env --modify "PATH=path_list_prepend:${native_dir}" "${c_program}")
endif()

# Every interface file of the unit: the single module, or the prelude and each seam.
function(hash_interfaces result)
    file(GLOB interface_files "${generated}/fixture*.i")
    list(SORT interface_files)
    set(hashes)

    foreach(interface_file IN LISTS interface_files)
        file(SHA256 "${interface_file}" interface_hash)
        list(APPEND hashes "${interface_file}=${interface_hash}")
    endforeach()

    set(${result} "${hashes}" PARENT_SCOPE)
endfunction()

hash_interfaces(first_hash)
checked("${CMAKE_COMMAND}" --build "${swig_build}" --config Release)
hash_interfaces(second_hash)

if(NOT first_hash STREQUAL second_hash)
    message(FATAL_ERROR "An unchanged rebuild changed the shared SWIG interface")
endif()

if(CASE STREQUAL "SwigSeams")
    # Outputs an earlier manifest listed (a retired single module or seam) stay behind unless the build prunes them.
    set(stale_names fixture.cpp fixture.CSharp_wrap.cxx fixture.cs fixture.py fixture_Gone.h fixture_Gone.cpp fixture_Gone.Python_wrap.cxx)
    file(READ "${generated}/fixture.manifest.previous.json" previous_manifest)

    foreach(stale_name IN LISTS stale_names)
        file(WRITE "${generated}/${stale_name}" "stale\n")
        string(JSON previous_manifest SET "${previous_manifest}" tool 1000000 "\"${stale_name}\"")
    endforeach()

    file(WRITE "${generated}/fixture.manifest.previous.json" "${previous_manifest}")
    file(REMOVE "${generated}/fixture.prune.stamp")
    checked("${CMAKE_COMMAND}" --build "${swig_build}" --config Release)

    foreach(stale_name IN LISTS stale_names)
        if(EXISTS "${generated}/${stale_name}")
            message(FATAL_ERROR "The build left the retired output ${stale_name} in the generated directory")
        endif()
    endforeach()

    foreach(suffix IN ITEMS .i .h .cpp)
        assert_seam_files("${suffix}")
    endforeach()

    set(length_python "${INTERPRETER}")

    if(NOT length_python)
        set(length_python "${PYTHON}")
    endif()

    if(NOT length_python)
        message(FATAL_ERROR "The generated length check needs a Python interpreter")
    endif()

    checked("${length_python}" -I -B "${SOURCE_DIR}/Tests/Reflect/CheckGeneratedLength.py"
        --limit 10000 --python-limit 17000 "${generated}")
endif()

if(PYTHON AND EXISTS "${fixture}/${CASE}.py")
    list(GET py 0 first_python_file)
    get_filename_component(python_dir "${first_python_file}" DIRECTORY)
    checked("${CMAKE_COMMAND}" -E env "PYTHONPATH=${python_dir}" "SWIG_NATIVE_DIR=${native_dir}" "${PYTHON}" "${fixture}/${CASE}.py")
endif()

if(DOTNET AND EXISTS "${fixture}/${CASE}.cs")
    set(wrapper_directory "${cs}")
    set(native_dependency "")

    if(CASE STREQUAL "SwigSeams")
        set(native_dependency "${owner_native}")
    endif()

    execute_process(COMMAND "${DOTNET}" --version OUTPUT_VARIABLE dotnet_version
        RESULT_VARIABLE dotnet_result OUTPUT_STRIP_TRAILING_WHITESPACE TIMEOUT 30)

    if(NOT dotnet_result STREQUAL "0" OR NOT dotnet_version MATCHES "^([0-9]+)\\.")
        message(FATAL_ERROR "Could not determine the .NET SDK version: ${dotnet_version}")
    endif()

    set(dotnet_framework "net${CMAKE_MATCH_1}.0")
    set(managed_project "${SOURCE_DIR}/Tests/Reflect/SwigComparison/SwigComparison.csproj")
    file(WRITE "${WORK_DIR}/NuGet.Config" "<configuration><packageSources><clear /></packageSources></configuration>\n")
    set(managed_properties "-p:GeneratedDirectory=${wrapper_directory}" "-p:FixtureDirectory=${fixture}" "-p:CaseName=${CASE}"
        "-p:NativeLibrary=${native}" "-p:NativeDependency=${native_dependency}" "-p:ComparisonTargetFramework=${dotnet_framework}")
    checked("${CMAKE_COMMAND}" -E env "DOTNET_CLI_HOME=${WORK_DIR}/dotnet-home" "APPDATA=${WORK_DIR}/appdata"
        "DOTNET_SKIP_FIRST_TIME_EXPERIENCE=1" "DOTNET_CLI_TELEMETRY_OPTOUT=1"
        "${DOTNET}" restore "${managed_project}" --configfile "${WORK_DIR}/NuGet.Config"
        --artifacts-path "${WORK_DIR}/dotnet" ${managed_properties})
    checked("${CMAKE_COMMAND}" -E env "DOTNET_CLI_HOME=${WORK_DIR}/dotnet-home" "APPDATA=${WORK_DIR}/appdata"
        "DOTNET_SKIP_FIRST_TIME_EXPERIENCE=1" "DOTNET_CLI_TELEMETRY_OPTOUT=1"
        "${DOTNET}" run --no-restore --project "${managed_project}"
        --artifacts-path "${WORK_DIR}/dotnet" --configuration Release
        ${managed_properties})
endif()

set(skipped_hosts)

if(NOT PYTHON)
    list(APPEND skipped_hosts "Python")
endif()

if(NOT DOTNET)
    list(APPEND skipped_hosts "C#")
endif()

if(skipped_hosts)
    list(JOIN skipped_hosts " and " skipped_text)
    message("entropy-reflect host skipped: ${skipped_text} not found")
endif()
