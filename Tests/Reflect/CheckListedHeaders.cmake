# A header listed by absolute path outside the source root and reached through an include path stays a listed header.
# usage: cmake -DTOOL=<entropy-reflect> -DSOURCE_DIR=<EntropyCore> -DWORK_DIR=<dir> -P CheckListedHeaders.cmake
foreach(_entropy_variable IN ITEMS TOOL SOURCE_DIR WORK_DIR)
    if("${${_entropy_variable}}" STREQUAL "")
        message(FATAL_ERROR "CheckListedHeaders: ${_entropy_variable} is required")
    endif()
endforeach()

set(_entropy_fixture "${SOURCE_DIR}/Tests/Reflect/ListedHeaders")
set(_entropy_bind "${SOURCE_DIR}/Tests/Reflect/Bind")
file(MAKE_DIRECTORY "${WORK_DIR}/root")
file(WRITE "${WORK_DIR}/headers.txt" "${_entropy_fixture}/Outer.h\n${_entropy_fixture}/Include/Listed/Inner.h\n")
file(READ "${_entropy_bind}/flags.rsp" _entropy_flags)
string(STRIP "${_entropy_flags}" _entropy_flags)
file(WRITE "${WORK_DIR}/flags.rsp" "${_entropy_flags}\n-I${_entropy_fixture}\n-I${_entropy_fixture}/Include\n-I${_entropy_bind}\n")
execute_process(COMMAND "${TOOL}"
    --response-file "${WORK_DIR}/flags.rsp" --header-list "${WORK_DIR}/headers.txt"
    --output-dir "${WORK_DIR}/generated" --source-root "${WORK_DIR}/root"
    --name listed --prefix Lh --select entropy::class --select entropy::function --select entropy::field --generate Swig
    TIMEOUT 120 RESULT_VARIABLE _entropy_result OUTPUT_VARIABLE _entropy_output ERROR_VARIABLE _entropy_error)

if(NOT "${_entropy_result}" STREQUAL "0" OR "${_entropy_output}${_entropy_error}" MATCHES "which is not a listed header")
    message(FATAL_ERROR "Listed headers generation failed (${_entropy_result})\n${_entropy_output}\n${_entropy_error}")
endif()

message("PASS ListedHeaders: a header listed outside the source root and reached through an include path is listed")
