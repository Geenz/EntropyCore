foreach(required IN ITEMS CASE TOOL SWIG SOURCE_DIR FIXTURE_DIR WORK_DIR GENERATOR CXX)
    if("${${required}}" STREQUAL "")
        message(FATAL_ERROR "CheckFixturePipeline: ${required} is required")
    endif()
endforeach()

set(cases NonStandardLayout NonStandardLayoutBitFields NonStandardLayoutDeclarators
    ReflectShapes VolatileFields BoxConst BoxCast)
if(NOT CASE IN_LIST cases)
    message(FATAL_ERROR "CheckFixturePipeline: unknown case '${CASE}'")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/CheckBuild.cmake")

cmake_path(IS_ABSOLUTE WORK_DIR work_dir_is_absolute)
cmake_path(NORMAL_PATH WORK_DIR OUTPUT_VARIABLE normalized_work_dir)
cmake_path(GET normalized_work_dir FILENAME work_dir_leaf)
cmake_path(GET normalized_work_dir PARENT_PATH work_dir_parent)
cmake_path(GET work_dir_parent FILENAME work_dir_parent_leaf)
if(NOT work_dir_is_absolute OR normalized_work_dir STREQUAL ""
   OR NOT "${work_dir_leaf}" STREQUAL "${CASE}"
   OR NOT "${work_dir_parent_leaf}" STREQUAL "entropy_reflect_tests")
    message(FATAL_ERROR "CheckFixturePipeline ${CASE}: unsafe WORK_DIR '${WORK_DIR}'")
endif()

set(WORK_DIR "${normalized_work_dir}")
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")
file(WRITE "${WORK_DIR}/headers.txt" "${FIXTURE_DIR}/${CASE}.h\n")
file(READ "${FIXTURE_DIR}/flags.rsp" flags)
file(WRITE "${WORK_DIR}/flags.rsp" "${flags}\n-I${SOURCE_DIR}/src\n")

set(select_arguments --select entropy::class --select entropy::function --select entropy::field)
if(CASE STREQUAL "NonStandardLayout" OR CASE STREQUAL "BoxCast")
    set(library_arguments --library FixtureC)
endif()

execute_process(COMMAND "${TOOL}"
    --response-file "${WORK_DIR}/flags.rsp"
    --header-list "${WORK_DIR}/headers.txt"
    --output-dir "${WORK_DIR}/output"
    --source-root "${FIXTURE_DIR}"
    --name fixture --prefix Fx ${library_arguments} ${select_arguments}
    --generate Reflect
    TIMEOUT 120 RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
set(log "${output}${error}")
if(NOT "${result}" STREQUAL "0" OR log MATCHES "\\[ERROR\\]")
    message(FATAL_ERROR "CheckFixturePipeline ${CASE} Generate failed (${result})\n${log}")
endif()

if(CASE STREQUAL "NonStandardLayout" OR CASE STREQUAL "NonStandardLayoutBitFields"
   OR CASE STREQUAL "NonStandardLayoutDeclarators" OR CASE STREQUAL "ReflectShapes")
    entropy_reflect_check_build(Program EXECUTABLE
        SOURCES "${FIXTURE_DIR}/${CASE}Check.cpp" "${WORK_DIR}/output/fixture.reflect.cpp"
        INCLUDES "${FIXTURE_DIR}" "${WORK_DIR}/output"
        RESULT_VARIABLE result OUTPUT_VARIABLE output PROGRAM_VARIABLE program)
    if(NOT "${result}" STREQUAL "0")
        message(FATAL_ERROR "CheckFixturePipeline ${CASE} Program build failed (${result})\n${output}")
    endif()

    execute_process(COMMAND "${program}" TIMEOUT 30
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT "${result}" STREQUAL "0")
        message(FATAL_ERROR "CheckFixturePipeline ${CASE} Program run failed (${result})\n${output}${error}")
    endif()
endif()

if(CASE STREQUAL "NonStandardLayout")
    entropy_reflect_check_build(Packing OBJECT
        SOURCES "${WORK_DIR}/output/fixture.reflect.cpp"
        INCLUDES "${FIXTURE_DIR}" "${WORK_DIR}/output"
        OPTIONS "${PACK_OPTION}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output)
    if("${result}" STREQUAL "0" OR NOT output MATCHES "must keep its reflected (size|alignment|offset)")
        message(FATAL_ERROR "CheckFixturePipeline ${CASE} Packing check failed (${result})\n${output}")
    endif()
endif()

if(CASE STREQUAL "NonStandardLayoutBitFields" OR CASE STREQUAL "NonStandardLayoutDeclarators")
    execute_process(COMMAND "${TOOL}"
        --response-file "${WORK_DIR}/flags.rsp"
        --header-list "${WORK_DIR}/headers.txt"
        --output-dir "${WORK_DIR}/c-output"
        --source-root "${FIXTURE_DIR}"
        --name fixture --prefix Fx ${select_arguments} --generate Swig
        TIMEOUT 120 RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    set(log "${output}${error}")
    if(NOT "${result}" STREQUAL "0" OR log MATCHES "\\[ERROR\\]")
        message(FATAL_ERROR "CheckFixturePipeline ${CASE} Swig generation failed (${result})\n${log}")
    endif()

    if(CASE STREQUAL "NonStandardLayoutBitFields")
        set(expected "NonStandardLayoutBitFields\\.h:[0-9]+: warning: fixture omits 'fixture::Bits::signedBits'")
    else()
        set(expected "NonStandardLayoutDeclarators\\.h:[0-9]+: warning: fixture omits 'fixture::Declarators::callback'.*fixture::Declarators::nothrowCallback.*fixture::Declarators::method.*fixture::Declarators::factory.*fixture::Declarators::recordMember.*fixture::Declarators::aliasMember")
    endif()
    if(NOT log MATCHES "${expected}")
        message(FATAL_ERROR "CheckFixturePipeline ${CASE} Swig warning check failed\n${log}")
    endif()
endif()

if(CASE STREQUAL "VolatileFields" OR CASE STREQUAL "BoxConst")
    entropy_reflect_check_build(Compile OBJECT
        SOURCES "${WORK_DIR}/output/fixture.reflect.cpp"
        INCLUDES "${FIXTURE_DIR}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output)
    if(NOT "${result}" STREQUAL "0")
        message(FATAL_ERROR "CheckFixturePipeline ${CASE} Compile failed (${result})\n${output}")
    endif()
endif()

if(CASE STREQUAL "BoxConst" OR CASE STREQUAL "BoxCast")
    if(CASE STREQUAL "BoxConst")
        if(NOT EXISTS "${WORK_DIR}/output/fixture.reflect.cpp")
            message(FATAL_ERROR "CheckFixturePipeline ${CASE} reflection text check failed: output missing")
        endif()
        file(READ "${WORK_DIR}/output/fixture.reflect.cpp" reflection)
        if(NOT reflection MATCHES "FxSnapshotReflectedType = [{]\"Snapshot\"")
            message(FATAL_ERROR "CheckFixturePipeline ${CASE} reflection text check failed")
        endif()
    else()
        if(NOT EXISTS "${WORK_DIR}/output/fixture.reflect.h")
            message(FATAL_ERROR "CheckFixturePipeline ${CASE} reflection text check failed: output missing")
        endif()
        file(READ "${WORK_DIR}/output/fixture.reflect.h" reflection)
        if(NOT reflection MATCHES "extern const ReflectedType FxPlainReflectedType;")
            message(FATAL_ERROR "CheckFixturePipeline ${CASE} reflection text check failed")
        endif()
    endif()

    file(WRITE "${WORK_DIR}/${CASE}-owner.cpp" "#include \"${FIXTURE_DIR}/${CASE}.h\"\n")
    entropy_reflect_swig_case(${CASE} HEADERS "${FIXTURE_DIR}/${CASE}.h"
        OWNER_SOURCES "${WORK_DIR}/${CASE}-owner.cpp" DRIVER "${FIXTURE_DIR}/${CASE}SwigCheck.cpp" LANGUAGES C
        RESULT_VARIABLE result OUTPUT_VARIABLE output)
    if(NOT "${result}" STREQUAL "0")
        message(FATAL_ERROR "CheckFixturePipeline ${CASE} Wrap failed (${result})\n${output}")
    endif()

    execute_process(COMMAND "${c_program}" TIMEOUT 30
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT "${result}" STREQUAL "0")
        message(FATAL_ERROR "CheckFixturePipeline ${CASE} Ownership run failed (${result})\n${output}${error}")
    endif()
endif()
