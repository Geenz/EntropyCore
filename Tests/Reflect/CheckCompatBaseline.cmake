# Checks explicit complete-set publication, build isolation and preservation after rejected or failed updates.
# usage: cmake -DTOOL=<entropy-reflect> -DMODULE=<EntropyReflect.cmake> -DFIXTURE_DIR=<scratch project> -DWORK_DIR=<build tree> -DGENERATOR=<name> -DCONFIG=<config> [-DGENERATOR_PLATFORM=<arch> -DGENERATOR_TOOLSET=<toolset> -DMAKE_PROGRAM=<path> -DCXX_COMPILER=<path>] -P CheckCompatBaseline.cmake
foreach(_entropy_variable IN ITEMS TOOL MODULE FIXTURE_DIR WORK_DIR GENERATOR CONFIG TRIPLE)
    if("${${_entropy_variable}}" STREQUAL "")
        message(FATAL_ERROR "CheckCompatBaseline: ${_entropy_variable} is required")
    endif()
endforeach()

set(_entropy_optional_arguments "")
list(APPEND _entropy_optional_arguments "-DENTROPY_REFLECT_SWIG_EXECUTABLE=${SWIG}")

if(NOT "${GENERATOR_PLATFORM}" STREQUAL "")
    list(APPEND _entropy_optional_arguments -A "${GENERATOR_PLATFORM}")
endif()

if(NOT "${GENERATOR_TOOLSET}" STREQUAL "")
    list(APPEND _entropy_optional_arguments -T "${GENERATOR_TOOLSET}")
endif()

if(NOT "${MAKE_PROGRAM}" STREQUAL "")
    list(APPEND _entropy_optional_arguments "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}")
endif()

if(NOT "${CXX_COMPILER}" STREQUAL "")
    list(APPEND _entropy_optional_arguments "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}")
endif()

file(REMOVE_RECURSE "${WORK_DIR}")

execute_process(
    COMMAND ${CMAKE_COMMAND} -S "${FIXTURE_DIR}" -B "${WORK_DIR}" -G "${GENERATOR}" ${_entropy_optional_arguments}
        -DCMAKE_BUILD_TYPE=${CONFIG} "-DENTROPY_REFLECT_TOOL=${TOOL}" "-DENTROPY_REFLECT_MODULE=${MODULE}"
        "-DENTROPY_REFLECT_TRIPLE=${TRIPLE}" "-DENTROPY_REFLECT_BASELINE_CONFIG=${CONFIG}"
    RESULT_VARIABLE _entropy_result
    OUTPUT_VARIABLE _entropy_output
    ERROR_VARIABLE _entropy_output
    TIMEOUT 120
)

if(NOT _entropy_result EQUAL 0)
    message(FATAL_ERROR "CheckCompatBaseline: configuring the scratch project failed (${_entropy_result})\n${_entropy_output}")
endif()

# A normal consumer generates and compiles without any accepted baseline.
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}" --config "${CONFIG}" --target probe
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 120)
if(NOT _entropy_result EQUAL 0)
    message(FATAL_ERROR "CheckCompatBaseline: normal build required manual baseline acceptance\n${_entropy_output}")
endif()

execute_process(
    COMMAND ${CMAKE_COMMAND} --build "${WORK_DIR}" --config "${CONFIG}" --target probe_compat_check
    RESULT_VARIABLE _entropy_result
    OUTPUT_VARIABLE _entropy_output
    ERROR_VARIABLE _entropy_output
    TIMEOUT 120
)

if(_entropy_result EQUAL 0 OR NOT _entropy_output MATCHES "no compatibility baseline")
    message(FATAL_ERROR "CheckCompatBaseline: building the check without a baseline must fail with 'no compatibility baseline' (${_entropy_result})\n${_entropy_output}")
endif()

if(EXISTS "${WORK_DIR}/baseline/probe.h")
    message(FATAL_ERROR "CheckCompatBaseline: generation refreshed the header before a compatibility baseline was accepted")
endif()

execute_process(
    COMMAND ${CMAKE_COMMAND} --build "${WORK_DIR}" --config "${CONFIG}" --target probe_compat_update
    RESULT_VARIABLE _entropy_result
    OUTPUT_VARIABLE _entropy_output
    ERROR_VARIABLE _entropy_output
    TIMEOUT 120
)

if(NOT _entropy_result EQUAL 0)
    message(FATAL_ERROR "CheckCompatBaseline: building probe_compat_update failed (${_entropy_result})\n${_entropy_output}")
endif()

execute_process(
    COMMAND ${CMAKE_COMMAND} --build "${WORK_DIR}" --config "${CONFIG}" --target probe_compat_check
    RESULT_VARIABLE _entropy_result
    OUTPUT_VARIABLE _entropy_output
    ERROR_VARIABLE _entropy_output
    TIMEOUT 120
)

if(NOT _entropy_result EQUAL 0)
    message(FATAL_ERROR "CheckCompatBaseline: building the check against the baseline just created failed (${_entropy_result})\n${_entropy_output}")
endif()

# Snapshot the complete accepted set, including timestamps, before exercising ordinary and failed builds.
file(GLOB _entropy_accepted_files "${WORK_DIR}/baseline/*")
list(APPEND _entropy_accepted_files "${WORK_DIR}/probe.compat.json")
function(_entropy_snapshot)
    foreach(_entropy_file IN LISTS _entropy_accepted_files)
        string(SHA256 _entropy_key "${_entropy_file}")
        if(EXISTS "${_entropy_file}")
            file(SHA256 "${_entropy_file}" _entropy_hash)
            file(TIMESTAMP "${_entropy_file}" _entropy_timestamp "%Y-%m-%dT%H:%M:%S.%f" UTC)
            set(_entropy_saved_${_entropy_key} "${_entropy_hash}|${_entropy_timestamp}" PARENT_SCOPE)
        else()
            set(_entropy_saved_${_entropy_key} "missing" PARENT_SCOPE)
        endif()
    endforeach()
endfunction()
function(_entropy_expect_preserved)
    foreach(_entropy_file IN LISTS _entropy_accepted_files)
        string(SHA256 _entropy_key "${_entropy_file}")
        set(_entropy_current "missing")
        if(EXISTS "${_entropy_file}")
            file(SHA256 "${_entropy_file}" _entropy_hash)
            file(TIMESTAMP "${_entropy_file}" _entropy_timestamp "%Y-%m-%dT%H:%M:%S.%f" UTC)
            set(_entropy_current "${_entropy_hash}|${_entropy_timestamp}")
        endif()
        if(NOT _entropy_current STREQUAL "${_entropy_saved_${_entropy_key}}")
            message(FATAL_ERROR "CheckCompatBaseline: accepted file changed unexpectedly: ${_entropy_file}")
        endif()
    endforeach()
endfunction()
_entropy_snapshot()

# Renaming a parameter changes the generated interface without changing its compatibility contract. Ordinary builds
# must leave the accepted set unchanged even when the compatibility check passes.
set(_entropy_generated "${WORK_DIR}/entropy_reflect/probe/${CONFIG}/baseline")
file(SHA256 "${_entropy_generated}/probe.compat.json" _entropy_compat_before)
file(TIMESTAMP "${_entropy_generated}/probe.compat.json" _entropy_compat_time_before "%Y-%m-%dT%H:%M:%S.%f" UTC)
file(READ "${WORK_DIR}/ProbeInput.h" _entropy_input)
string(REPLACE "uint32_t number(uint32_t original);" "uint32_t number(uint32_t renamed);"
    _entropy_input "${_entropy_input}")
file(WRITE "${WORK_DIR}/ProbeInput.h" "${_entropy_input}")

execute_process(
    COMMAND ${CMAKE_COMMAND} --build "${WORK_DIR}" --config "${CONFIG}" --target probe_compat_check
    RESULT_VARIABLE _entropy_result
    OUTPUT_VARIABLE _entropy_output
    ERROR_VARIABLE _entropy_output
    TIMEOUT 120
)

if(NOT _entropy_result EQUAL 0)
    message(FATAL_ERROR "CheckCompatBaseline: documentation-only generation failed (${_entropy_result})\n${_entropy_output}")
endif()

file(SHA256 "${_entropy_generated}/probe.compat.json" _entropy_compat_after)
file(TIMESTAMP "${_entropy_generated}/probe.compat.json" _entropy_compat_time_after "%Y-%m-%dT%H:%M:%S.%f" UTC)
file(READ "${_entropy_generated}/probe.i" _entropy_generated_header)
file(READ "${WORK_DIR}/baseline/probe.i" _entropy_published_header)
if(NOT _entropy_compat_before STREQUAL _entropy_compat_after OR
   NOT _entropy_compat_time_before STREQUAL _entropy_compat_time_after OR
   NOT _entropy_generated_header MATCHES "renamed")
    message(FATAL_ERROR "CheckCompatBaseline: parameter rename did not preserve compatibility and change the generated header")
endif()
if(_entropy_published_header STREQUAL _entropy_generated_header)
    message(FATAL_ERROR "CheckCompatBaseline: an ordinary build published its parameter-name change")
endif()
_entropy_expect_preserved()

execute_process(COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}" --config "${CONFIG}" --target probe_generated_check
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 120)
if(_entropy_result EQUAL 0 OR NOT _entropy_output MATCHES "differs from baseline")
    message(FATAL_ERROR "CheckCompatBaseline: full-set comparison did not detect the stale interface (${_entropy_result})\n${_entropy_output}")
endif()
_entropy_expect_preserved()

file(READ "${WORK_DIR}/probe.compat.json" _entropy_baseline)
set(_entropy_accepted_baseline "${_entropy_baseline}")
string(FIND "${_entropy_baseline}" "\"name\": \"probe\"" _entropy_position)

if(_entropy_position EQUAL -1)
    message(FATAL_ERROR "CheckCompatBaseline: ${WORK_DIR}/probe.compat.json lacks \"name\": \"probe\"")
endif()

string(REPLACE "\"name\": \"probe\"" "\"name\": \"changed\"" _entropy_baseline "${_entropy_baseline}")
file(WRITE "${WORK_DIR}/probe.compat.json" "${_entropy_baseline}")

execute_process(
    COMMAND ${CMAKE_COMMAND} --build "${WORK_DIR}" --config "${CONFIG}" --target probe_compat_check
    RESULT_VARIABLE _entropy_result
    OUTPUT_VARIABLE _entropy_output
    ERROR_VARIABLE _entropy_output
    TIMEOUT 120
)

if(_entropy_result EQUAL 0)
    message(FATAL_ERROR "CheckCompatBaseline: the build passed after only the baseline changed, so a baseline created after configuration is not a dependency of the check\n${_entropy_output}")
endif()

if(NOT _entropy_output MATCHES "differs from")
    message(FATAL_ERROR "CheckCompatBaseline: building the check against a changed baseline must fail with 'differs from' (${_entropy_result})\n${_entropy_output}")
endif()

# Restore the accepted baseline, then change the input so generation emits a different header before the check fails.
file(WRITE "${WORK_DIR}/probe.compat.json" "${_entropy_accepted_baseline}")
file(SHA256 "${WORK_DIR}/baseline/probe.h" _entropy_header_before)
file(SHA256 "${WORK_DIR}/baseline/probe.cpp" _entropy_source_before)
file(SHA256 "${WORK_DIR}/baseline/probe.exports.json" _entropy_exports_before)
file(APPEND "${WORK_DIR}/ProbeInput.h" "\nnamespace probe { ENTROPY_FUNCTION() uint32_t extra(); }\n")

# Building only the consumer must regenerate stale bindings and compile the new API,
# even when the explicit compatibility comparison will reject that API change.
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}" --config "${CONFIG}" --target probe
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 120)
if(NOT _entropy_result EQUAL 0)
    message(FATAL_ERROR "CheckCompatBaseline: stale consumer build required manual refresh\n${_entropy_output}")
endif()
file(READ "${_entropy_generated}/probe.h" _entropy_refreshed_header)
if(NOT _entropy_refreshed_header MATCHES "probe_extra")
    message(FATAL_ERROR "CheckCompatBaseline: consumer compiled without refreshing the changed API")
endif()
file(TIMESTAMP "${_entropy_generated}/probe.h" _entropy_refreshed_time "%Y-%m-%dT%H:%M:%S.%f" UTC)
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}" --config "${CONFIG}" --target probe
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 120)
file(TIMESTAMP "${_entropy_generated}/probe.h" _entropy_unchanged_time "%Y-%m-%dT%H:%M:%S.%f" UTC)
if(NOT _entropy_result EQUAL 0 OR NOT _entropy_refreshed_time STREQUAL _entropy_unchanged_time OR
   _entropy_output MATCHES "Describing the|Generating the .* bindings|Building CXX object")
    message(FATAL_ERROR "CheckCompatBaseline: immediate consumer rebuild was not a no-op\n${_entropy_output}")
endif()

execute_process(
    COMMAND ${CMAKE_COMMAND} --build "${WORK_DIR}" --config "${CONFIG}" --target probe_compat_check
    RESULT_VARIABLE _entropy_result
    OUTPUT_VARIABLE _entropy_output
    ERROR_VARIABLE _entropy_output
    TIMEOUT 120
)

if(_entropy_result EQUAL 0 OR NOT _entropy_output MATCHES "differs from")
    message(FATAL_ERROR "CheckCompatBaseline: the added function must fail compatibility (${_entropy_result})\n${_entropy_output}")
endif()

file(SHA256 "${WORK_DIR}/baseline/probe.h" _entropy_header_after)
file(SHA256 "${WORK_DIR}/baseline/probe.cpp" _entropy_source_after)
file(SHA256 "${WORK_DIR}/baseline/probe.exports.json" _entropy_exports_after)

if(NOT _entropy_header_before STREQUAL _entropy_header_after OR
   NOT _entropy_source_before STREQUAL _entropy_source_after OR
   NOT _entropy_exports_before STREQUAL _entropy_exports_after)
    message(FATAL_ERROR "CheckCompatBaseline: a failed compatibility check refreshed accepted generated outputs")
endif()

# The explicit target validates every input before touching accepted files. Invoke its generated command
# directly so a missing generated file cannot be silently repaired by the build's generation dependency.
_entropy_snapshot()
set(_entropy_publication "${WORK_DIR}/entropy_reflect/probe/${CONFIG}/publication.cmake")
file(RENAME "${_entropy_generated}/probe.exports.json" "${_entropy_generated}/probe.exports.saved")
execute_process(COMMAND "${CMAKE_COMMAND}" -DMODE=PUBLISH -P "${_entropy_publication}"
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 60)
file(RENAME "${_entropy_generated}/probe.exports.saved" "${_entropy_generated}/probe.exports.json")
if(_entropy_result EQUAL 0 OR NOT _entropy_output MATCHES "incomplete generated set")
    message(FATAL_ERROR "CheckCompatBaseline: incomplete publication was not rejected (${_entropy_result})\n${_entropy_output}")
endif()
_entropy_expect_preserved()

if(WIN32)
    # A read lock denies renaming the compatibility file, the final destination. Earlier replacements must
    # roll back to their original bytes and timestamps after this real I/O failure.
    file(REMOVE "${WORK_DIR}/baseline/probe.reflect.h")
    file(WRITE "${WORK_DIR}/baseline/probe_Retired.h" "retired\n")
    _entropy_snapshot()
    find_program(_entropy_powershell NAMES powershell REQUIRED)
    file(WRITE "${WORK_DIR}/LockedPublication.ps1" [=[
param([string]$CMake, [string]$Publication, [string]$Baseline)
$locked = [IO.File]::Open($Baseline, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read)
try {
    & $CMake -DMODE=PUBLISH -P $Publication
    $result = $LASTEXITCODE
} finally {
    $locked.Dispose()
}
exit $result
]=])
    execute_process(COMMAND "${_entropy_powershell}" -NoProfile -ExecutionPolicy Bypass -File "${WORK_DIR}/LockedPublication.ps1"
        -CMake "${CMAKE_COMMAND}" -Publication "${_entropy_publication}" -Baseline "${WORK_DIR}/probe.compat.json"
        RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 60)
    if(_entropy_result EQUAL 0 OR NOT _entropy_output MATCHES "cannot publish '[^']*probe.compat.json'")
        message(FATAL_ERROR "CheckCompatBaseline: late publication failure was not exercised (${_entropy_result})\n${_entropy_output}")
    endif()
    _entropy_expect_preserved()

    if(NOT EXISTS "${WORK_DIR}/baseline/probe_Retired.h")
        message(FATAL_ERROR "CheckCompatBaseline: a failed publication did not restore the retired baseline file it had removed")
    endif()

    file(REMOVE "${WORK_DIR}/baseline/probe_Retired.h")
endif()

file(WRITE "${WORK_DIR}/baseline/unrelated.txt" "not a generated artifact\n")

execute_process(
    COMMAND ${CMAKE_COMMAND} --build "${WORK_DIR}" --config "${CONFIG}" --target probe_compat_update
    RESULT_VARIABLE _entropy_result
    OUTPUT_VARIABLE _entropy_output
    ERROR_VARIABLE _entropy_output
    TIMEOUT 120
)

if(NOT _entropy_result EQUAL 0)
    message(FATAL_ERROR "CheckCompatBaseline: accepting the added function failed (${_entropy_result})\n${_entropy_output}")
endif()

file(READ "${WORK_DIR}/baseline/probe.h" _entropy_header)
if(NOT _entropy_header MATCHES "probe_extra")
    message(FATAL_ERROR "CheckCompatBaseline: accepting the change did not refresh the header")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}" --config "${CONFIG}" --target probe_generated_check
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 120)
if(NOT _entropy_result EQUAL 0)
    message(FATAL_ERROR "CheckCompatBaseline: explicit update did not publish the complete set (${_entropy_result})\n${_entropy_output}")
endif()

# A baseline file an earlier manifest listed and the build no longer produces fails the comparison; the update removes it.
file(WRITE "${WORK_DIR}/baseline/probe_Retired.h" "retired\n")
file(READ "${_entropy_generated}/probe.manifest.previous.json" _entropy_previous)
string(JSON _entropy_previous SET "${_entropy_previous}" tool 1000000 "\"probe_Retired.h\"")
file(WRITE "${_entropy_generated}/probe.manifest.previous.json" "${_entropy_previous}")
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}" --config "${CONFIG}" --target probe_generated_check
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 120)
if(_entropy_result EQUAL 0 OR NOT _entropy_output MATCHES "not produced by the build")
    message(FATAL_ERROR "CheckCompatBaseline: full-set comparison did not detect a retired baseline file (${_entropy_result})\n${_entropy_output}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}" --config "${CONFIG}" --target probe_compat_update
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 120)
if(NOT _entropy_result EQUAL 0 OR EXISTS "${WORK_DIR}/baseline/probe_Retired.h")
    message(FATAL_ERROR "CheckCompatBaseline: explicit update did not remove a retired baseline file (${_entropy_result})\n${_entropy_output}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}" --config "${CONFIG}" --target probe_generated_check
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 120)
if(NOT _entropy_result EQUAL 0)
    message(FATAL_ERROR "CheckCompatBaseline: the set is not complete after removing a retired baseline file (${_entropy_result})\n${_entropy_output}")
endif()

file(READ "${WORK_DIR}/baseline/unrelated.txt" _entropy_unrelated)
if(NOT _entropy_unrelated STREQUAL "not a generated artifact\n")
    message(FATAL_ERROR "CheckCompatBaseline: publication changed an unrelated baseline file")
endif()

execute_process(
    COMMAND ${CMAKE_COMMAND} --build "${WORK_DIR}" --config "${CONFIG}" --target probe_compat_check
    RESULT_VARIABLE _entropy_result
    OUTPUT_VARIABLE _entropy_output
    ERROR_VARIABLE _entropy_output
    TIMEOUT 120
)

if(NOT _entropy_result EQUAL 0)
    message(FATAL_ERROR "CheckCompatBaseline: the accepted change must pass compatibility (${_entropy_result})\n${_entropy_output}")
endif()

# The same header must compile as part of the real target, not just under the reflection invocation.
execute_process(
    COMMAND ${CMAKE_COMMAND} --build "${WORK_DIR}" --config "${CONFIG}" --target probe
    RESULT_VARIABLE _entropy_result
    OUTPUT_VARIABLE _entropy_output
    ERROR_VARIABLE _entropy_output
    TIMEOUT 120
)

if(NOT _entropy_result EQUAL 0)
    message(FATAL_ERROR "CheckCompatBaseline: the target and reflection must accept the same compiler configuration (${_entropy_result})\n${_entropy_output}")
endif()

# The publication target refuses a noncanonical triple without changing its accepted files.
_entropy_snapshot()
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${FIXTURE_DIR}" -B "${WORK_DIR}"
    -DENTROPY_REFLECT_BASELINE_TRIPLE=not-the-parse-triple
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 120)
if(NOT _entropy_result EQUAL 0)
    message(FATAL_ERROR "CheckCompatBaseline: reconfiguration for the triple guard failed\n${_entropy_output}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}" --config "${CONFIG}" --target probe_compat_update
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 120)
if(_entropy_result EQUAL 0 OR NOT _entropy_output MATCHES "requires canonical triple")
    message(FATAL_ERROR "CheckCompatBaseline: the publication target accepted a noncanonical triple\n${_entropy_output}")
endif()
_entropy_expect_preserved()

# Both configurations retain their generated sets. Only the configured canonical one may publish.
if(CONFIG STREQUAL "Debug")
    set(_entropy_other_config Release)
else()
    set(_entropy_other_config Debug)
endif()
file(SHA256 "${_entropy_generated}/probe.h" _entropy_original_config_hash)
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${FIXTURE_DIR}" -B "${WORK_DIR}"
    "-DENTROPY_REFLECT_BASELINE_TRIPLE=${TRIPLE}" "-DCMAKE_BUILD_TYPE=${_entropy_other_config}"
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 120)
if(NOT _entropy_result EQUAL 0)
    message(FATAL_ERROR "CheckCompatBaseline: alternate configuration failed\n${_entropy_output}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}" --config "${_entropy_other_config}" --target probe_generate
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 120)
if(NOT _entropy_result EQUAL 0)
    message(FATAL_ERROR "CheckCompatBaseline: alternate configuration generation failed\n${_entropy_output}")
endif()
if(NOT EXISTS "${WORK_DIR}/entropy_reflect/probe/${_entropy_other_config}/baseline/probe.h")
    message(FATAL_ERROR "CheckCompatBaseline: alternate configuration has no isolated output")
endif()
file(SHA256 "${_entropy_generated}/probe.h" _entropy_original_config_after)
if(NOT _entropy_original_config_hash STREQUAL _entropy_original_config_after)
    message(FATAL_ERROR "CheckCompatBaseline: alternate configuration changed the original generated set")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${WORK_DIR}" --config "${_entropy_other_config}" --target probe_compat_update
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 120)
if(_entropy_result EQUAL 0 OR NOT _entropy_output MATCHES "requires canonical triple")
    message(FATAL_ERROR "CheckCompatBaseline: the publication target accepted a noncanonical configuration\n${_entropy_output}")
endif()
_entropy_expect_preserved()
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${FIXTURE_DIR}" -B "${WORK_DIR}" "-DCMAKE_BUILD_TYPE=${CONFIG}"
    RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 120)
if(NOT _entropy_result EQUAL 0)
    message(FATAL_ERROR "CheckCompatBaseline: restoring the canonical configuration failed\n${_entropy_output}")
endif()

# Managed C# files are named per class when the build runs, so the baseline set must match them exactly.
cmake_path(GET MODULE PARENT_PATH _entropy_module_directory)
set(_entropy_managed_root "${WORK_DIR}/managed")
file(REMOVE_RECURSE "${_entropy_managed_root}")
file(MAKE_DIRECTORY "${_entropy_managed_root}/generated/csharp" "${_entropy_managed_root}/baseline/csharp")
file(WRITE "${_entropy_managed_root}/generated/m.h" "header\n")
file(WRITE "${_entropy_managed_root}/baseline/m.h" "header\n")
file(WRITE "${_entropy_managed_root}/generated/csharp/Kept.cs" "class Kept {}\n")
file(WRITE "${_entropy_managed_root}/baseline/csharp/Kept.cs" "class Kept {}\n")
file(WRITE "${_entropy_managed_root}/baseline/unrelated.txt" "not a generated artifact\n")
file(WRITE "${_entropy_managed_root}/generated/m.csharp.manifest" "Kept.cs")
file(WRITE "${_entropy_managed_root}/generated/m.manifest.json" [=[{"tool": ["m.h"], "hosts": {"CSharp": ["m.csharp.manifest"]}}]=])
file(WRITE "${_entropy_managed_root}/generated/m.manifest.previous.json" [=[{"tool": ["m.h", "m_Gone.h"], "hosts": {}}]=])
file(WRITE "${_entropy_managed_root}/verify.cmake" "set(SOURCES [==[${_entropy_managed_root}/generated/m.h]==])
set(DESTINATIONS [==[${_entropy_managed_root}/baseline/m.h]==])
set(MANIFEST [==[${_entropy_managed_root}/generated/m.manifest.json]==])
set(PREVIOUS_MANIFEST [==[${_entropy_managed_root}/generated/m.manifest.previous.json]==])
set(PARSE_TRIPLE [==[${TRIPLE}]==])
set(BASELINE_TRIPLE [==[${TRIPLE}]==])
set(PARSE_CONFIG [==[${CONFIG}]==])
set(BASELINE_CONFIG [==[${CONFIG}]==])
set(UPDATE_TARGET [==[m_compat_update]==])
set(PUBLICATION_KEY [==[${_entropy_managed_root}/baseline/m]==])
include([==[${_entropy_module_directory}/EntropyReflectCompat.cmake]==])
")

function(_entropy_verify_managed expected_pattern description)
    execute_process(COMMAND "${CMAKE_COMMAND}" -DMODE=VERIFY -P "${_entropy_managed_root}/verify.cmake"
        RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_output TIMEOUT 60)
    if("${expected_pattern}" STREQUAL "")
        if(NOT _entropy_result EQUAL 0)
            message(FATAL_ERROR "CheckCompatBaseline: ${description} (${_entropy_result})\n${_entropy_output}")
        endif()
    elseif(_entropy_result EQUAL 0 OR NOT _entropy_output MATCHES "${expected_pattern}")
        message(FATAL_ERROR "CheckCompatBaseline: ${description} (${_entropy_result})\n${_entropy_output}")
    endif()
endfunction()

_entropy_verify_managed("" "a baseline matching the generated managed set was rejected")

file(WRITE "${_entropy_managed_root}/baseline/csharp/Gone.cs" "class Gone {}\n")
_entropy_verify_managed("not produced by the build" "a retired managed baseline file was not detected")
file(REMOVE "${_entropy_managed_root}/baseline/csharp/Gone.cs")

file(WRITE "${_entropy_managed_root}/baseline/m_Gone.h" "retired\n")
_entropy_verify_managed("not produced by the build" "a retired seam baseline file was not detected")
file(REMOVE "${_entropy_managed_root}/baseline/m_Gone.h")

file(REMOVE "${_entropy_managed_root}/generated/csharp/Kept.cs")
_entropy_verify_managed("incomplete generated set" "an empty generated managed directory was not rejected")
