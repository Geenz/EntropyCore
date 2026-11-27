foreach(required IN ITEMS DOTNET PROJECTS)
    if("${${required}}" STREQUAL "")
        message(FATAL_ERROR "CheckCSharpGlobGuard: ${required} is required")
    endif()
endforeach()

# With the bindings property unset, MSBuild must not expand a wildcard rooted at the drive.
set(ENV{MSBUILDFAILONDRIVEENUMERATINGWILDCARD} 1)

foreach(project IN LISTS PROJECTS)
    execute_process(COMMAND "${DOTNET}" msbuild "${project}" -getItem:Compile
        TIMEOUT 120 RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)

    if(NOT "${result}" STREQUAL "0" OR "${output}${error}" MATCHES "MSB5029")
        message(FATAL_ERROR "${project} enumerates the drive when its bindings property is empty (${result})\n${output}\n${error}")
    endif()
endforeach()
