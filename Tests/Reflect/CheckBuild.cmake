# Builds one executable or object library through CMake so a plain shell finds the toolchain; the including script
# supplies WORK_DIR, GENERATOR, GENERATOR_PLATFORM, GENERATOR_TOOLSET, CXX, CC and MAKE_PROGRAM.
set(_entropy_check_build_source "${CMAKE_CURRENT_LIST_DIR}/CheckBuild")
set(_entropy_swig_case_source "${CMAKE_CURRENT_LIST_DIR}/SwigComparison")
set(_entropy_swig_case_fixture "${CMAKE_CURRENT_LIST_DIR}/Bind")

function(entropy_reflect_check_build name kind)
    cmake_parse_arguments(PARSE_ARGV 2 check "" "RESULT_VARIABLE;OUTPUT_VARIABLE;PROGRAM_VARIABLE"
        "SOURCES;INCLUDES;OPTIONS")

    set(build_directory "${WORK_DIR}/${name}-build")
    file(REMOVE_RECURSE "${build_directory}")
    file(MAKE_DIRECTORY "${WORK_DIR}")

    set(build_sources)
    set(source_index 0)

    foreach(source IN LISTS check_SOURCES)
        if(source MATCHES "\\.h$")
            set(header_source "${WORK_DIR}/${name}-header-${source_index}.cpp")
            file(WRITE "${header_source}" "#include \"${source}\"\n")
            list(APPEND build_sources "${header_source}")
        else()
            list(APPEND build_sources "${source}")
        endif()

        math(EXPR source_index "${source_index} + 1")
    endforeach()

    set(generator_arguments -G "${GENERATOR}")

    if(NOT "${GENERATOR_PLATFORM}" STREQUAL "")
        list(APPEND generator_arguments -A "${GENERATOR_PLATFORM}")
    endif()

    if(NOT "${GENERATOR_TOOLSET}" STREQUAL "")
        list(APPEND generator_arguments -T "${GENERATOR_TOOLSET}")
    endif()

    set(compiler_arguments "-DCMAKE_CXX_COMPILER=${CXX}")

    if(NOT "${CC}" STREQUAL "")
        list(APPEND compiler_arguments "-DCMAKE_C_COMPILER=${CC}")
    endif()

    string(REPLACE ";" "|" check_options "${check_OPTIONS}")
    execute_process(COMMAND "${CMAKE_COMMAND}" ${generator_arguments}
        -S "${_entropy_check_build_source}" -B "${build_directory}"
        "-DCMAKE_BUILD_TYPE=Release" ${compiler_arguments} "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}"
        "-DCHECK_NAME=${name}" "-DCHECK_KIND=${kind}" "-DCHECK_SOURCES=${build_sources}"
        "-DCHECK_INCLUDES=${check_INCLUDES}" "-DCHECK_OPTIONS=${check_options}"
        WORKING_DIRECTORY "${WORK_DIR}" TIMEOUT 180
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    set(combined "${output}${error}")

    if(result STREQUAL "0")
        execute_process(COMMAND "${CMAKE_COMMAND}" --build "${build_directory}" --config Release --target "${name}"
            WORKING_DIRECTORY "${WORK_DIR}" TIMEOUT 300
            RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
        string(APPEND combined "${output}${error}")
    endif()

    if(DEFINED check_RESULT_VARIABLE)
        set(${check_RESULT_VARIABLE} "${result}" PARENT_SCOPE)
    endif()

    if(DEFINED check_OUTPUT_VARIABLE)
        set(${check_OUTPUT_VARIABLE} "${combined}" PARENT_SCOPE)
    endif()

    if(DEFINED check_PROGRAM_VARIABLE AND result STREQUAL "0" AND kind STREQUAL "EXECUTABLE")
        include("${build_directory}/program-Release.cmake")
        set(${check_PROGRAM_VARIABLE} "${program}" PARENT_SCOPE)
    endif()
endfunction()

# Configures and builds the SwigComparison project for one case into ${WORK_DIR}/<name>-swig, then exposes the
# variables of its run-Release.cmake to the caller. The including script supplies TOOL, SWIG, SOURCE_DIR, PYTHON,
# DOTNET and the variables of entropy_reflect_check_build; LINKER and RC are passed when set.
function(entropy_reflect_swig_case name)
    cmake_parse_arguments(PARSE_ARGV 1 swig "" "RESULT_VARIABLE;OUTPUT_VARIABLE;DRIVER"
        "HEADERS;OWNER_SOURCES;LANGUAGES;SELECT")

    set(build_directory "${WORK_DIR}/${name}-swig")
    file(REMOVE_RECURSE "${build_directory}")
    file(MAKE_DIRECTORY "${WORK_DIR}")

    set(generator_arguments -G "${GENERATOR}")

    if(NOT "${GENERATOR_PLATFORM}" STREQUAL "")
        list(APPEND generator_arguments -A "${GENERATOR_PLATFORM}")
    endif()

    if(NOT "${GENERATOR_TOOLSET}" STREQUAL "")
        list(APPEND generator_arguments -T "${GENERATOR_TOOLSET}")
    endif()

    set(compiler_arguments "-DCMAKE_CXX_COMPILER=${CXX}")

    if(NOT "${CC}" STREQUAL "")
        list(APPEND compiler_arguments "-DCMAKE_C_COMPILER=${CC}")
    endif()

    if(NOT "${LINKER}" STREQUAL "")
        list(APPEND compiler_arguments "-DCMAKE_LINKER=${LINKER}")
    endif()

    if(NOT "${RC}" STREQUAL "")
        list(APPEND compiler_arguments "-DCMAKE_RC_COMPILER=${RC}")
    endif()

    if(NOT "${MT}" STREQUAL "")
        list(APPEND compiler_arguments "-DCMAKE_MT=${MT}")
    endif()

    set(case_arguments)

    foreach(argument IN ITEMS HEADERS OWNER_SOURCES DRIVER LANGUAGES SELECT)
        if(DEFINED swig_${argument})
            string(REPLACE ";" "|" case_value "${swig_${argument}}")
            list(APPEND case_arguments "-D${argument}=${case_value}")
        endif()
    endforeach()

    execute_process(COMMAND "${CMAKE_COMMAND}" ${generator_arguments}
        -S "${_entropy_swig_case_source}" -B "${build_directory}"
        "-DFIXTURE=${_entropy_swig_case_fixture}" "-DCASE=${name}" "-DTOOL=${TOOL}" "-DSOURCE_DIR=${SOURCE_DIR}"
        "-DENTROPY_REFLECT_SWIG_EXECUTABLE=${SWIG}" "-DCMAKE_BUILD_TYPE=Release" ${compiler_arguments}
        "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}" "-DPython3_EXECUTABLE=${PYTHON}" "-DPYTHON=${PYTHON}"
        "-DDOTNET=${DOTNET}" ${case_arguments}
        WORKING_DIRECTORY "${WORK_DIR}" TIMEOUT 180
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    set(combined "${output}${error}")

    if(result STREQUAL "0")
        execute_process(COMMAND "${CMAKE_COMMAND}" --build "${build_directory}" --config Release
            WORKING_DIRECTORY "${WORK_DIR}" TIMEOUT 900
            RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
        string(APPEND combined "${output}${error}")
    endif()

    if(DEFINED swig_RESULT_VARIABLE)
        set(${swig_RESULT_VARIABLE} "${result}" PARENT_SCOPE)
    endif()

    if(DEFINED swig_OUTPUT_VARIABLE)
        set(${swig_OUTPUT_VARIABLE} "${combined}" PARENT_SCOPE)
    endif()

    if(result STREQUAL "0")
        include("${build_directory}/run-Release.cmake")

        foreach(exposed IN ITEMS native c_program generated owner_native cs py python_only_headers)
            if(DEFINED ${exposed})
                set(${exposed} "${${exposed}}" PARENT_SCOPE)
            endif()
        endforeach()
    endif()
endfunction()
