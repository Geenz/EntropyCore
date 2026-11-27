# Explicit compatibility scope preserves complete selected API sections while
# optional provider sections remain in the single checked-in baseline.
cmake_minimum_required(VERSION 3.28)
foreach(required IN ITEMS SOURCE_DIR WORK_DIR)
    if(NOT DEFINED ${required})
        message(FATAL_ERROR "${required} is required")
    endif()
endforeach()
file(MAKE_DIRECTORY "${WORK_DIR}")
set(checker "${SOURCE_DIR}/cmake/EntropyReflectCompat.cmake")
set(expected "${WORK_DIR}/expected.json")
set(actual "${WORK_DIR}/actual.json")
set(scope format_version records c_abi)
file(WRITE "${expected}" [=[{
  "format_version": 1,
  "records": [{"name":"Item","fields":[{"name":"value","type":"int"}]}],
  "c_abi": ["int GetValue(Item*)"],
  "optional_api": ["OptionalBinding.GetValue()"]
}]=])
file(SHA256 "${expected}" original_hash)

function(check label text succeeds diagnostic)
    file(WRITE "${actual}" "${text}")
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DEXPECTED=${expected}" "-DACTUAL=${actual}"
        "-DCOMPAT_KEYS=${scope}" -DUPDATE_TARGET=scope_update -P "${checker}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 30)
    if(succeeds)
        if(NOT result EQUAL 0)
            message(FATAL_ERROR "${label} failed: ${output}${error}")
        endif()
    elseif(result EQUAL 0 OR NOT "${output}${error}" MATCHES "${diagnostic}")
        message(FATAL_ERROR "${label} did not reject the defect: ${result}\n${output}${error}")
    endif()
endfunction()

set(valid [=[{
  "format_version": 1,
  "records": [{"name":"Item","fields":[{"name":"value","type":"int"}]}],
  "c_abi": ["int GetValue(Item*)"]
}]=])
check("Unselected optional baseline contribution" "${valid}" TRUE "")
string(JSON missing REMOVE "${valid}" c_abi)
check("Missing required contribution" "${missing}" FALSE "differ from declared scope")
string(JSON removed REMOVE "${valid}" records 0 fields 0)
check("Removed reflected field" "${removed}" FALSE "selected key 'records'")
string(JSON changed SET "${valid}" c_abi "[\"long GetValue(Item*)\"]")
check("Changed ABI" "${changed}" FALSE "selected key 'c_abi'")
string(JSON unknown SET "${valid}" unknown_api "[]")
check("Unknown actual contribution" "${unknown}" FALSE "differ from declared scope")

foreach(mode IN ITEMS PUBLISH VERIFY)
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DMODE=${mode}" "-DCOMPAT_KEYS=${scope}"
        "-DEXPECTED=${expected}" -P "${checker}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 30)
    if(result EQUAL 0 OR NOT "${output}${error}" MATCHES "cannot operate on a scoped compatibility set")
        message(FATAL_ERROR "${mode} accepted partial publication: ${result}\n${output}${error}")
    endif()
endforeach()
file(SHA256 "${expected}" final_hash)
if(NOT original_hash STREQUAL final_hash)
    message(FATAL_ERROR "Scoped checks modified the baseline")
endif()
message(STATUS "Scoped compatibility preserves required contributions and rejects partial publication")
