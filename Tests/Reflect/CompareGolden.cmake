# Fails when the declarations and diagnostics of ACTUAL located in FIXTURE differ from those of the checked-in EXPECTED
# usage: cmake -DEXPECTED=<checked-in file> -DACTUAL=<generated file> -DFIXTURE=<file name> -P CompareGolden.cmake
foreach(_entropy_variable IN ITEMS EXPECTED ACTUAL)
    if(NOT EXISTS "${${_entropy_variable}}")
        message(FATAL_ERROR "CompareGolden: ${_entropy_variable} '${${_entropy_variable}}' does not exist")
    endif()
endforeach()

if(NOT FIXTURE)
    message(FATAL_ERROR "CompareGolden: FIXTURE is required")
endif()

# Sets out_variable to the elements of the array at member of text that are located in FIXTURE
function(entropy_project_array text member out_variable)
    string(JSON _entropy_count LENGTH "${text}" ${member})
    set(_entropy_kept "[]")
    set(_entropy_kept_count 0)

    if(_entropy_count GREATER 0)
        math(EXPR _entropy_last "${_entropy_count} - 1")

        foreach(_entropy_index RANGE ${_entropy_last})
            string(JSON _entropy_file ERROR_VARIABLE _entropy_error GET "${text}" ${member} ${_entropy_index} location file)

            if(_entropy_error STREQUAL "NOTFOUND" AND _entropy_file STREQUAL FIXTURE)
                string(JSON _entropy_element GET "${text}" ${member} ${_entropy_index})
                string(JSON _entropy_kept SET "${_entropy_kept}" ${_entropy_kept_count} "${_entropy_element}")
                math(EXPR _entropy_kept_count "${_entropy_kept_count} + 1")
            endif()
        endforeach()
    endif()

    set(${out_variable} "${_entropy_kept}" PARENT_SCOPE)
endfunction()

function(entropy_project_description path out_variable)
    file(READ "${path}" _entropy_text)
    entropy_project_array("${_entropy_text}" declarations _entropy_declarations)
    entropy_project_array("${_entropy_text}" diagnostics _entropy_diagnostics)
    string(JSON _entropy_projection REMOVE "${_entropy_text}" producer)
    string(JSON _entropy_projection REMOVE "${_entropy_projection}" target)
    string(JSON _entropy_projection SET "${_entropy_projection}" declarations "${_entropy_declarations}")
    string(JSON _entropy_projection SET "${_entropy_projection}" diagnostics "${_entropy_diagnostics}")
    set(${out_variable} "${_entropy_projection}" PARENT_SCOPE)
endfunction()

entropy_project_description("${EXPECTED}" _entropy_expected_projection)
entropy_project_description("${ACTUAL}" _entropy_actual_projection)

if(NOT _entropy_expected_projection STREQUAL _entropy_actual_projection)
    file(WRITE "${ACTUAL}.projection.json" "${_entropy_actual_projection}\n")
    message(FATAL_ERROR "the fixture part of ${ACTUAL} differs from ${EXPECTED}; if the change is intended, copy ${ACTUAL}.projection.json over ${EXPECTED}")
endif()
