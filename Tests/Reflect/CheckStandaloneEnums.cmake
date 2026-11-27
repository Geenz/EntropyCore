# Selected enums are roots even when no selected callable mentions them.
file(MAKE_DIRECTORY "${WORK_DIR}")
file(WRITE "${WORK_DIR}/Enums.h" [=[
#define FIXTURE_ENUM(...) [[clang::annotate("fixture::api" __VA_OPT__(, ) __VA_ARGS__)]]
namespace fixture {
enum class FIXTURE_ENUM() Small : signed char { Low = -128, High = 127 };
enum class FIXTURE_ENUM() Medium : unsigned short { High = 65535 };
enum class FIXTURE_ENUM() Wide : unsigned long long { High = 18446744073709551615ULL };
}
]=])
file(WRITE "${WORK_DIR}/headers.txt" "${WORK_DIR}/Enums.h\n")
file(WRITE "${WORK_DIR}/flags.rsp" "-std=c++20\n-I${SOURCE_DIR}/Tests/Reflect/Bind\n")
execute_process(COMMAND "${TOOL}" --response-file "${WORK_DIR}/flags.rsp"
    --header-list "${WORK_DIR}/headers.txt" --source-root "${WORK_DIR}"
    --output-dir "${WORK_DIR}/direct" --name fixture --prefix Fx --select fixture::api --generate Swig
    TIMEOUT 60 RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Standalone enum generation failed (${result})\n${output}\n${error}")
endif()
file(READ "${WORK_DIR}/direct/fixture.compat.json" compat)
string(JSON count LENGTH "${compat}" enums)
if(NOT count EQUAL 3)
    message(FATAL_ERROR "Expected three selected enum roots, got ${count}")
endif()
file(READ "${WORK_DIR}/direct/fixture.i" interface)
foreach(type IN ITEMS Small Medium)
    if(NOT interface MATCHES "enum class ${type}[^\n]*")
        message(FATAL_ERROR "Selected enum ${type} is absent from the SWIG interface\n${output}\n${error}")
    endif()
endforeach()
# SWIG's portable C enum representation does not carry the full uint64 range.
# Keep the compiler fact in the neutral manifest and require an actionable omission.
string(JSON wide_value GET "${compat}" enums 2 enumerators 0 value)
if(NOT wide_value STREQUAL "18446744073709551615" OR interface MATCHES "enum class Wide" OR
   NOT "${output}${error}" MATCHES "fixture omits 'fixture::Wide': enum value needs an explicit SWIG integer representation policy")
    message(FATAL_ERROR "Wide enum must retain its value and report its unsupported binding\n${output}\n${error}")
endif()
execute_process(COMMAND "${TOOL}" --description "${WORK_DIR}/direct/fixture.description.json"
    --source-root "${WORK_DIR}" --output-dir "${WORK_DIR}/replay" --name fixture --prefix Fx --generate Swig
    TIMEOUT 60 RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Standalone enum replay failed (${result})\n${output}\n${error}")
endif()
foreach(file IN ITEMS fixture.i fixture.compat.json fixture.exports.json fixture.bound.json)
    file(READ "${WORK_DIR}/direct/${file}" direct)
    file(READ "${WORK_DIR}/replay/${file}" replay)
    if(NOT direct STREQUAL replay)
        message(FATAL_ERROR "Standalone enum replay differs: ${file}")
    endif()
endforeach()
