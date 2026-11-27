# Generated bindings: ordinary builds regenerate only in the build tree.
# The same private runner serves extraction, bindings and downstream generators.
# It checks content on each requested build; only changed inputs/outputs run a tool.
function(_entropy_reflect_fingerprint result)
    cmake_parse_arguments(PARSE_ARGV 1 fingerprint "" "" "LISTS;JSONS;SCALARS")
    set(path_count 0)
    foreach(source IN LISTS fingerprint_LISTS)
        foreach(path IN LISTS ${source})
            math(EXPR path_count "${path_count} + 1")
            set(fingerprint_path_${path_count} "${path}")
        endforeach()
    endforeach()
    foreach(source IN LISTS fingerprint_JSONS)
        string(JSON count LENGTH "${${source}}")
        if(count GREATER 0)
            math(EXPR last "${count} - 1")
            foreach(index RANGE ${last})
                string(JSON path GET "${${source}}" ${index})
                math(EXPR path_count "${path_count} + 1")
                set(fingerprint_path_${path_count} "${path}")
            endforeach()
        endif()
    endforeach()
    foreach(source IN LISTS fingerprint_SCALARS)
        math(EXPR path_count "${path_count} + 1")
        set(fingerprint_path_${path_count} "${${source}}")
    endforeach()
    set(records "")
    if(path_count GREATER 0)
        foreach(index RANGE 1 ${path_count})
            set(path "${fingerprint_path_${index}}")
            if(IS_DIRECTORY "${path}")
                set(path_kind D)
                # The selected parser host preserves native entry boundaries as JSON.
                # CMake hashes file contents and followed directory-link destinations.
                if(NOT _entropy_run_directory_tool)
                    message(FATAL_ERROR "entropy_reflect: directory content checks require the selected parser host")
                endif()
                execute_process(COMMAND "${_entropy_run_directory_tool}" --entropy-internal-directory-entries "${path}"
                    RESULT_VARIABLE enumeration_result OUTPUT_VARIABLE entries ERROR_VARIABLE error)
                if(NOT enumeration_result STREQUAL "0")
                    message(FATAL_ERROR "entropy_reflect: cannot enumerate directory '${path}': ${error}")
                endif()
                string(JSON count LENGTH "${entries}")
                set(tree_records "")
                if(count GREATER 0)
                    math(EXPR last "${count} - 1")
                    foreach(entry_index RANGE ${last})
                        string(JSON entry GET "${entries}" ${entry_index})
                        if(IS_SYMLINK "${path}/${entry}" AND IS_DIRECTORY "${path}/${entry}")
                            set(entry_kind L)
                            file(READ_SYMLINK "${path}/${entry}" destination)
                            string(SHA256 entry_hash "directory-link\n${destination}")
                        elseif(NOT IS_DIRECTORY "${path}/${entry}")
                            set(entry_kind F)
                            file(SHA256 "${path}/${entry}" entry_hash)
                        else()
                            continue()
                        endif()
                        string(SHA256 name_hash "${entry}")
                        list(APPEND tree_records "${entry_kind}${name_hash}${entry_hash}")
                    endforeach()
                endif()
                list(SORT tree_records)
                list(JOIN tree_records "" tree)
                string(SHA256 hash "${tree}")
            elseif(EXISTS "${path}")
                set(path_kind F)
                file(SHA256 "${path}" hash)
            else()
                set(path_kind M)
                set(hash missing)
            endif()
            string(SHA256 record "${path_kind}\n${path}\n${hash}\n")
            list(APPEND records "${record}")
        endforeach()
    endif()
    list(REMOVE_DUPLICATES records)
    list(SORT records)
    list(JOIN records "" contents)
    string(SHA256 hash "${contents}")
    set(${result} "${hash}" PARENT_SCOPE)
endfunction()

function(_entropy_reflect_parse_dependencies result)
    set(paths "[]")
    set(identities "")
    if(_entropy_run_depfile AND EXISTS "${_entropy_run_depfile}")
        file(READ "${_entropy_run_depfile}" contents)
        string(REGEX MATCH "(^|\n)# entropy-reflect-dependencies [^\r\n]*" line "${contents}")
        if(NOT line STREQUAL "")
            string(REGEX REPLACE "^[\n]?# entropy-reflect-dependencies " "" data "${line}")
            # The depfile is a generated output. Invalid metadata must make it
            # stale, not prevent the tool from regenerating a valid dependency set.
            string(JSON kind ERROR_VARIABLE parse_error TYPE "${data}")
            if(NOT parse_error AND kind STREQUAL "ARRAY")
                set(paths "${data}")
                string(JSON count LENGTH "${data}")
                if(count GREATER 0)
                    math(EXPR last "${count} - 1")
                    foreach(index RANGE ${last})
                        string(JSON kind TYPE "${data}" ${index})
                        if(NOT kind STREQUAL "STRING")
                            set(paths "[]")
                            set(identities "")
                            break()
                        endif()
                        string(JSON path GET "${data}" ${index})
                        string(SHA256 identity "${path}")
                        list(APPEND identities "${identity}")
                    endforeach()
                endif()
            endif()
        endif()
    endif()
    set(${result} "${paths}" PARENT_SCOPE)
    if(ARGC GREATER 1)
        set(${ARGV1} "${identities}" PARENT_SCOPE)
    endif()
endfunction()

# The publisher owns every active product in its inventory, including files
# emitted by downstream modules whose names are not known at configure time.
# Preserved, retired files are deliberately outside the generation contract.
function(_entropy_reflect_inventory_outputs result valid_result)
    set(paths "")
    set(valid TRUE)
    if(_entropy_run_inventory)
        set(valid FALSE)
        if(EXISTS "${_entropy_run_inventory}" AND NOT IS_DIRECTORY "${_entropy_run_inventory}")
            file(READ "${_entropy_run_inventory}" data)
            string(JSON version ERROR_VARIABLE parse_error GET "${data}" format_version)
            if(NOT parse_error AND version STREQUAL "1")
                string(JSON kind ERROR_VARIABLE parse_error TYPE "${data}" outputs)
                if(NOT parse_error AND kind STREQUAL "OBJECT")
                    set(valid TRUE)
                    cmake_path(GET _entropy_run_inventory PARENT_PATH directory)
                    string(JSON count LENGTH "${data}" outputs)
                    if(count GREATER 0)
                        math(EXPR last "${count} - 1")
                        foreach(index RANGE ${last})
                            string(JSON name MEMBER "${data}" outputs ${index})
                            string(JSON kind TYPE "${data}" outputs "${name}")
                            cmake_path(SET path NORMALIZE "${name}")
                            cmake_path(IS_ABSOLUTE path absolute)
                            if(NOT kind STREQUAL "STRING" OR absolute OR path STREQUAL "" OR path STREQUAL "."
                                    OR path MATCHES "(^|/)\\.\\.(/|$)")
                                set(valid FALSE)
                                break()
                            endif()
                            set(${result}_${index} "${directory}/${path}" PARENT_SCOPE)
                            list(APPEND paths "${result}_${index}")
                        endforeach()
                    endif()
                endif()
            endif()
        endif()
    endif()
    if(NOT valid)
        set(paths "")
    endif()
    set(${result} "${paths}" PARENT_SCOPE)
    set(${valid_result} "${valid}" PARENT_SCOPE)
endfunction()

function(_entropy_reflect_run)
    file(LOCK "${_entropy_run_state}.lock" GUARD FUNCTION TIMEOUT 180)
    if(_entropy_run_provider_check)
        include("${_entropy_run_provider_check}")
    endif()
    _entropy_reflect_parse_dependencies(dependencies dependency_ids)
    set(dependency_sources dependencies)
    set(inputs "${_entropy_run_inputs}")
    list(APPEND inputs "${CMAKE_SCRIPT_MODE_FILE}" "${CMAKE_CURRENT_FUNCTION_LIST_FILE}")
    foreach(input IN LISTS inputs)
        string(SHA256 identity "${input}")
        list(APPEND dependency_ids "${identity}")
    endforeach()
    _entropy_reflect_fingerprint(input_hash LISTS inputs JSONS ${dependency_sources})
    _entropy_reflect_inventory_outputs(inventory_outputs inventory_valid)
    _entropy_reflect_fingerprint(output_hash LISTS _entropy_run_outputs SCALARS ${inventory_outputs})
    set(previous "")
    if(EXISTS "${_entropy_run_state}")
        file(READ "${_entropy_run_state}" previous)
    endif()
    set(current "${input_hash}\n${output_hash}\n")
    if(current STREQUAL previous AND inventory_valid)
        return()
    endif()
    foreach(pass RANGE 0 1)
        execute_process(COMMAND ${_entropy_run_command} RESULT_VARIABLE result)
        if(NOT result STREQUAL "0")
            message(FATAL_ERROR "entropy_reflect: generation failed (${result}); previous content state retained")
        endif()
        _entropy_reflect_inventory_outputs(inventory_outputs inventory_valid)
        if(NOT inventory_valid)
            message(FATAL_ERROR "entropy_reflect: generator did not produce a valid output inventory '${_entropy_run_inventory}'")
        endif()
        foreach(output IN LISTS _entropy_run_outputs)
            if(NOT EXISTS "${output}")
                message(FATAL_ERROR "entropy_reflect: generator did not produce '${output}'")
            endif()
        endforeach()
        foreach(source IN LISTS inventory_outputs)
            if(NOT EXISTS "${${source}}")
                message(FATAL_ERROR "entropy_reflect: generator did not produce '${${source}}'")
            endif()
        endforeach()
        _entropy_reflect_fingerprint(completed_hash LISTS inputs JSONS ${dependency_sources})
        if(NOT completed_hash STREQUAL input_hash)
            message(FATAL_ERROR "entropy_reflect: inputs changed during generation; previous content state retained, rebuild to retry")
        endif()

        # Newly discovered headers have no pre-generation snapshot. Verify the
        # extraction once with those headers tracked before accepting its state.
        _entropy_reflect_parse_dependencies(completed_dependencies completed_dependency_ids)
        set(discovered FALSE)
        foreach(dependency IN LISTS completed_dependency_ids)
            if(NOT dependency IN_LIST dependency_ids)
                set(discovered TRUE)
            endif()
        endforeach()
        if(NOT discovered)
            break()
        endif()
        if(pass EQUAL 1)
            message(FATAL_ERROR "entropy_reflect: dependencies changed during verification; previous content state retained, rebuild to retry")
        endif()
        set(discovered_dependencies "${completed_dependencies}")
        list(APPEND dependency_sources discovered_dependencies)
        list(APPEND dependency_ids ${completed_dependency_ids})
        _entropy_reflect_fingerprint(input_hash LISTS inputs JSONS ${dependency_sources})
    endforeach()
    # Save the snapshot actually verified above, including any former dependencies.
    # A smaller depfile can settle on its next run; a later edit must remain stale.
    set(input_hash "${completed_hash}")
    _entropy_reflect_fingerprint(output_hash LISTS _entropy_run_outputs SCALARS ${inventory_outputs})
    file(WRITE "${_entropy_run_state}.pending" "${input_hash}\n${output_hash}\n")
    file(RENAME "${_entropy_run_state}.pending" "${_entropy_run_state}")
endfunction()

# The file names a unit manifest owns: its tool outputs and every host's outputs.
function(_entropy_reflect_manifest_names manifest_path result)
    set(names "")

    if(EXISTS "${manifest_path}")
        file(READ "${manifest_path}" manifest)
        string(JSON tool_count ERROR_VARIABLE parse_error LENGTH "${manifest}" tool)

        if(NOT parse_error AND tool_count GREATER 0)
            math(EXPR last_tool "${tool_count} - 1")

            foreach(index RANGE ${last_tool})
                string(JSON name GET "${manifest}" tool ${index})
                list(APPEND names "${name}")
            endforeach()
        endif()

        string(JSON host_count ERROR_VARIABLE parse_error LENGTH "${manifest}" hosts)

        if(NOT parse_error AND host_count GREATER 0)
            math(EXPR last_host "${host_count} - 1")

            foreach(host_index RANGE ${last_host})
                string(JSON host MEMBER "${manifest}" hosts ${host_index})
                string(JSON file_count LENGTH "${manifest}" hosts "${host}")

                if(file_count GREATER 0)
                    math(EXPR last_file "${file_count} - 1")

                    foreach(file_index RANGE ${last_file})
                        string(JSON name GET "${manifest}" hosts "${host}" ${file_index})
                        list(APPEND names "${name}")
                    endforeach()
                endif()
            endforeach()
        endif()
    endif()

    list(FILTER names EXCLUDE REGEX "[/\\\\]|^\\.?\\.?$")
    set(${result} "${names}" PARENT_SCOPE)
endfunction()

# Retires the files earlier manifests list and the current one does not; previous keeps every name, so a baseline
# published later still owns what it retires.
function(_entropy_reflect_prune)
    if(NOT EXISTS "${_entropy_prune_manifest}")
        message(FATAL_ERROR "entropy_reflect: unit manifest '${_entropy_prune_manifest}' is missing")
    endif()

    _entropy_reflect_manifest_names("${_entropy_prune_previous}" previous_names)
    _entropy_reflect_manifest_names("${_entropy_prune_manifest}" current_names)

    foreach(name IN LISTS previous_names)
        if(NOT name IN_LIST current_names)
            file(REMOVE "${_entropy_prune_directory}/${name}")
        endif()
    endforeach()

    list(APPEND previous_names ${current_names})
    list(REMOVE_DUPLICATES previous_names)
    list(JOIN previous_names "\", \"" joined)
    file(WRITE "${_entropy_prune_previous}" "{\"tool\": [\"${joined}\"], \"hosts\": {}}\n")
endfunction()

if(DEFINED _entropy_run_command)
    _entropy_reflect_run()
    return()
endif()

if(DEFINED _entropy_prune_manifest)
    _entropy_reflect_prune()
    return()
endif()

# Internal implementation of the existing target-property generation path.
function(_entropy_reflect_build_step name config)
    cmake_parse_arguments(PARSE_ARGV 2 run "" "DEPFILE;INVENTORY;DIRECTORY_TOOL;PROVIDER_CHECK" "COMMAND;INPUTS;OUTPUTS;DEPENDS")
    if(run_INVENTORY)
        list(APPEND run_OUTPUTS "${run_INVENTORY}")
        list(REMOVE_DUPLICATES run_OUTPUTS)
    endif()
    list(GET run_COMMAND 0 executable)
    if(NOT run_DIRECTORY_TOOL)
        message(FATAL_ERROR "entropy_reflect: an internal reflection build step requires DIRECTORY_TOOL")
    endif()
    if(TARGET "${run_DIRECTORY_TOOL}")
        list(APPEND run_INPUTS "$<TARGET_FILE:${run_DIRECTORY_TOOL}>")
        list(APPEND run_DEPENDS "${run_DIRECTORY_TOOL}")
        set(directory_tool "$<TARGET_FILE:${run_DIRECTORY_TOOL}>")
    else()
        list(APPEND run_INPUTS "${run_DIRECTORY_TOOL}")
        set(directory_tool "${run_DIRECTORY_TOOL}")
    endif()
    if(TARGET "${executable}")
        list(REMOVE_AT run_COMMAND 0)
        list(PREPEND run_COMMAND "$<TARGET_FILE:${executable}>")
        list(APPEND run_INPUTS "$<TARGET_FILE:${executable}>")
    else()
        list(APPEND run_INPUTS "${executable}")
    endif()
    if(run_PROVIDER_CHECK)
        list(APPEND run_INPUTS "${run_PROVIDER_CHECK}")
    endif()
    foreach(dependency IN LISTS run_DEPENDS)
        if(TARGET "${dependency}")
            get_target_property(kind "${dependency}" TYPE)
            if(NOT kind STREQUAL "UTILITY" AND NOT kind STREQUAL "INTERFACE_LIBRARY")
                list(APPEND run_INPUTS "$<TARGET_FILE:${dependency}>")
            endif()
        else()
            list(APPEND run_INPUTS "${dependency}")
        endif()
    endforeach()
    file(GENERATE OUTPUT "${config}" CONTENT
"cmake_minimum_required(VERSION 3.28)
set(_entropy_run_command [==[${run_COMMAND}]==])
set(_entropy_run_directory_tool [==[${directory_tool}]==])
set(_entropy_run_inputs [==[${run_INPUTS}]==])
set(_entropy_run_outputs [==[${run_OUTPUTS}]==])
set(_entropy_run_depfile [==[${run_DEPFILE}]==])
set(_entropy_run_inventory [==[${run_INVENTORY}]==])
set(_entropy_run_provider_check [==[${run_PROVIDER_CHECK}]==])
set(_entropy_run_state [==[${config}.fingerprint]==])
include([==[${CMAKE_CURRENT_FUNCTION_LIST_FILE}]==])
")
    add_custom_target("${name}"
        COMMAND "${CMAKE_COMMAND}" -P "${config}"
        BYPRODUCTS ${run_OUTPUTS}
        DEPENDS ${run_DEPENDS}
        VERBATIM)
endfunction()

include_guard(GLOBAL)
# Runtime and host-tool packages both ship this lightweight integration. A
# project can load both physical copies; they must share one finalizer/registry.
get_property(_entropy_reflect_loaded GLOBAL PROPERTY _ENTROPY_REFLECT_LOADED)
if(_entropy_reflect_loaded)
    unset(_entropy_reflect_loaded)
    return()
endif()
set_property(GLOBAL PROPERTY _ENTROPY_REFLECT_LOADED TRUE)
unset(_entropy_reflect_loaded)
set(ENTROPY_REFLECT_EXECUTABLE "" CACHE FILEPATH "Host entropy-reflect executable, required to regenerate when cross-compiling")

function(_entropy_reflect_find_swig)
    get_property(checked GLOBAL PROPERTY _ENTROPY_REFLECT_SWIG_CHECKED)
    if(NOT checked)
        # A host port places its executable and typemaps together. This also works
        # when the installed vcpkg tree has been relocated from a binary cache.
        find_program(ENTROPY_REFLECT_SWIG_EXECUTABLE NAMES swig swig4.0 NO_CMAKE_FIND_ROOT_PATH
            REQUIRED DOC "Host SWIG executable used by entropy-reflect")
        set(SWIG_EXECUTABLE "${ENTROPY_REFLECT_SWIG_EXECUTABLE}")
        get_filename_component(tool_dir "${SWIG_EXECUTABLE}" DIRECTORY)
        if(EXISTS "${tool_dir}/Lib/swig.swg")
            set(SWIG_DIR "${tool_dir}/Lib")
        endif()
        if(NOT ENTROPY_REFLECT_LAST_SWIG STREQUAL SWIG_EXECUTABLE)
            unset(SWIG_VERSION CACHE)
            unset(SWIG_DIR CACHE)
        endif()
        find_package(SWIG 4.5.1 EXACT MODULE REQUIRED COMPONENTS c csharp python)
        set(ENTROPY_REFLECT_LAST_SWIG "${SWIG_EXECUTABLE}" CACHE INTERNAL "Last checked SWIG host")
        set_property(GLOBAL PROPERTY _ENTROPY_REFLECT_SWIG_LIB "${SWIG_DIR}")
        set_property(GLOBAL PROPERTY _ENTROPY_REFLECT_SWIG_CHECKED TRUE)
    endif()
    get_property(lib GLOBAL PROPERTY _ENTROPY_REFLECT_SWIG_LIB)
    set(_entropy_swig_lib "${lib}" PARENT_SCOPE)
endfunction()

function(_entropy_reflect_json_string result text)
    string(REPLACE "\\" "\\\\" text "${text}")
    string(REPLACE "\"" "\\\"" text "${text}")
    set(${result} "\"${text}\"" PARENT_SCOPE)
endfunction()

function(_entropy_reflect_json_array result)
    set(array "")

    foreach(item IN LISTS ARGN)
        _entropy_reflect_json_string(quoted "${item}")

        if(NOT array STREQUAL "")
            string(APPEND array ", ")
        endif()

        string(APPEND array "${quoted}")
    endforeach()

    set(${result} "[${array}]" PARENT_SCOPE)
endfunction()

# The one attach point for generated compiled sources, set in every directory whose targets compile them.
function(_entropy_reflect_attach_generated)
    cmake_parse_arguments(PARSE_ARGV 0 attach "" "" "DIRECTORIES;SOURCES")
    list(REMOVE_DUPLICATES attach_DIRECTORIES)
    _entropy_reflect_configurations(configurations)
    set(options "")

    if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        # C4101, C4456 and C4702 come from SWIG's stock std_vector.i, overload dispatch and director pure-virtual raise.
        list(APPEND options /wd4101 /wd4456 /wd4702)
    endif()

    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        list(APPEND options /Zc:preprocessor)
    endif()

    # SWIG's stock text: Python directors leave result unset past a pure-virtual raise; the C# runtime never reads
    # SWIG_csharp_string_callback.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        list(APPEND options -Wno-sometimes-uninitialized)
    endif()

    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 22)
        list(APPEND options -Wno-unused-but-set-global)
    endif()

    foreach(source IN LISTS attach_SOURCES)
        foreach(configuration IN LISTS configurations)
            set(config_value "${configuration}")

            if(configuration STREQUAL "NoConfig")
                set(config_value "")
            endif()

            string(REPLACE "$<CONFIG>" "${config_value}" concrete "${source}")
            cmake_path(NORMAL_PATH concrete)
            set_property(SOURCE "${concrete}" DIRECTORY ${attach_DIRECTORIES} PROPERTY SKIP_LINTING ON)
            set_property(SOURCE "${concrete}" DIRECTORY ${attach_DIRECTORIES} APPEND PROPERTY COMPILE_DEFINITIONS _CRT_NONSTDC_NO_DEPRECATE)

            if(options)
                set_property(SOURCE "${concrete}" DIRECTORY ${attach_DIRECTORIES} APPEND PROPERTY COMPILE_OPTIONS ${options})
            endif()
        endforeach()
    endforeach()
endfunction()

include("${CMAKE_CURRENT_LIST_DIR}/EntropyReflectProperties.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/EntropyReflectArtifacts.cmake")

# The parser uses the target's effective compile include directories. CMake resolves their transitive
# usage requirements, including scoped imports, aliases, conditional links and library features. A provider's
# unique generated include root therefore selects its header dependencies without a second link-graph traversal.
# Mutual visibility does not establish an ordering: inferring both directions would break valid static-library
# cycles with independent API headers. Generated-header ordering inside such cycles remains the caller's
# explicit CMake dependency responsibility; acyclic provider chains are inferred automatically.
function(_entropy_reflect_uses_language_guard target_name pass interface_only result)
    string(MD5 identity "${target_name}|${interface_only}")
    get_property(seen GLOBAL PROPERTY "_ENTROPY_REFLECT_GUARD_SEEN_${identity}")
    if("${seen}" STREQUAL "${pass}")
        set(${result} FALSE PARENT_SCOPE)
        return()
    endif()
    set_property(GLOBAL PROPERTY "_ENTROPY_REFLECT_GUARD_SEEN_${identity}" "${pass}")
    if(interface_only)
        set(include_properties INTERFACE_INCLUDE_DIRECTORIES)
        set(link_properties INTERFACE_LINK_LIBRARIES)
    else()
        set(include_properties INCLUDE_DIRECTORIES)
        set(link_properties LINK_LIBRARIES)
    endif()
    foreach(property IN LISTS include_properties)
        get_target_property(entries "${target_name}" "${property}")
        if(entries MATCHES "\\$<COMPILE_LANGUAGE[:>]" OR entries MATCHES "\\$<COMPILE_LANG_AND_ID:")
            set(${result} TRUE PARENT_SCOPE)
            return()
        endif()
        string(REGEX MATCHALL "\\$<TARGET_PROPERTY:[A-Za-z0-9_.:+-]+,[A-Za-z0-9_]+>" references "${entries}")
        foreach(reference IN LISTS references)
            set(nested_guard FALSE)
            string(REGEX REPLACE "^\\$<TARGET_PROPERTY:([^,]+),.*$" "\\1" referenced_target "${reference}")
            string(REGEX REPLACE "^\\$<TARGET_PROPERTY:[^,]+,([^>]+)>$" "\\1" referenced_property "${reference}")
            if(TARGET "${referenced_target}")
                if(referenced_property STREQUAL "INCLUDE_DIRECTORIES")
                    _entropy_reflect_uses_language_guard("${referenced_target}" "${pass}" FALSE nested_guard)
                elseif(referenced_property STREQUAL "INTERFACE_INCLUDE_DIRECTORIES")
                    _entropy_reflect_uses_language_guard("${referenced_target}" "${pass}" TRUE nested_guard)
                else()
                    get_target_property(referenced_value "${referenced_target}" "${referenced_property}")
                    if(referenced_value MATCHES "\\$<COMPILE_LANGUAGE[:>]" OR referenced_value MATCHES "\\$<COMPILE_LANG_AND_ID:")
                        set(nested_guard TRUE)
                    endif()
                endif()
                if(nested_guard)
                    set(${result} TRUE PARENT_SCOPE)
                    return()
                endif()
            endif()
        endforeach()
    endforeach()
    foreach(property IN LISTS link_properties)
        get_target_property(entries "${target_name}" "${property}")
        foreach(entry IN LISTS entries)
            if(entry MATCHES "^\\$<LINK_ONLY:")
                continue()
            endif()
            string(REGEX MATCHALL "[A-Za-z_][A-Za-z0-9_.:+-]*" candidates "${entry}")
            foreach(candidate IN LISTS candidates)
                if(TARGET "${candidate}")
                    _entropy_reflect_uses_language_guard("${candidate}" "${pass}" TRUE nested_guard)
                    if(nested_guard)
                        set(${result} TRUE PARENT_SCOPE)
                        return()
                    endif()
                endif()
            endforeach()
        endforeach()
    endforeach()
    set(${result} FALSE PARENT_SCOPE)
endfunction()

function(_entropy_reflect_collect_dependencies target_name)
    get_property(_entropy_reflect_providers GLOBAL PROPERTY _ENTROPY_REFLECT_PROVIDERS)
    list(REMOVE_DUPLICATES _entropy_reflect_providers)
    get_target_property(_entropy_reflect_guarded "${target_name}" ENTROPY_REFLECT_GUARDED_INCLUDES)
    if(NOT _entropy_reflect_guarded)
        get_property(_entropy_reflect_guard_pass GLOBAL PROPERTY _ENTROPY_REFLECT_GUARD_PASS)
        if(NOT _entropy_reflect_guard_pass)
            set(_entropy_reflect_guard_pass 0)
        endif()
        math(EXPR _entropy_reflect_guard_pass "${_entropy_reflect_guard_pass} + 1")
        set_property(GLOBAL PROPERTY _ENTROPY_REFLECT_GUARD_PASS "${_entropy_reflect_guard_pass}")
        _entropy_reflect_uses_language_guard("${target_name}" "${_entropy_reflect_guard_pass}" FALSE _entropy_reflect_guarded)
    endif()
    set_property(TARGET "${target_name}" PROPERTY _ENTROPY_REFLECT_GUARDED_INCLUDES "${_entropy_reflect_guarded}")
    if(_entropy_reflect_guarded)
        get_target_property(_entropy_reflect_manual "${target_name}" MANUALLY_ADDED_DEPENDENCIES)
        get_target_property(_entropy_reflect_parse_targets "${target_name}" _ENTROPY_REFLECT_PARSE_TARGETS)
        set(_entropy_reflect_check "cmake_minimum_required(VERSION 3.28)\n")
    endif()
    set(_entropy_reflect_dependencies "")
    set(_entropy_reflect_own_roots "")
    foreach(_entropy_reflect_provider IN LISTS _entropy_reflect_providers)
        get_property(_entropy_reflect_owner GLOBAL PROPERTY "${_entropy_reflect_provider}_TARGET")
        if(_entropy_reflect_owner STREQUAL target_name)
            get_property(_entropy_reflect_root GLOBAL PROPERTY "${_entropy_reflect_provider}_ROOT")
            list(APPEND _entropy_reflect_own_roots "${_entropy_reflect_root}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _entropy_reflect_own_roots)
    foreach(_entropy_reflect_provider IN LISTS _entropy_reflect_providers)
        get_property(_entropy_reflect_owner GLOBAL PROPERTY "${_entropy_reflect_provider}_TARGET")
        if(_entropy_reflect_owner STREQUAL target_name)
            continue()
        endif()
        get_property(_entropy_reflect_root GLOBAL PROPERTY "${_entropy_reflect_provider}_ROOT")
        get_property(_entropy_reflect_headers GLOBAL PROPERTY "${_entropy_reflect_provider}_HEADERS")
        string(REPLACE "," "$<COMMA>" _entropy_reflect_root_literal "${_entropy_reflect_root}")
        set(_entropy_reflect_condition "$<IN_LIST:${_entropy_reflect_root_literal},$<TARGET_PROPERTY:${target_name},INCLUDE_DIRECTORIES>>")
        foreach(_entropy_reflect_own_root IN LISTS _entropy_reflect_own_roots)
            string(REPLACE "," "$<COMMA>" _entropy_reflect_own_root_literal "${_entropy_reflect_own_root}")
            set(_entropy_reflect_condition
                "$<AND:${_entropy_reflect_condition},$<NOT:$<IN_LIST:${_entropy_reflect_own_root_literal},$<TARGET_PROPERTY:${_entropy_reflect_owner},INCLUDE_DIRECTORIES>>>>")
        endforeach()
        foreach(_entropy_reflect_header IN LISTS _entropy_reflect_headers)
            if(NOT _entropy_reflect_guarded)
                list(APPEND _entropy_reflect_dependencies
                    "$<${_entropy_reflect_condition}:${_entropy_reflect_header}>")
            endif()
        endforeach()
        if(_entropy_reflect_guarded)
            if(_entropy_reflect_owner IN_LIST _entropy_reflect_manual)
                get_target_property(_entropy_reflect_provider_readiness "${_entropy_reflect_owner}" _ENTROPY_REFLECT_READINESS_TARGETS)
                if(_entropy_reflect_parse_targets)
                    foreach(_entropy_reflect_parse_target IN LISTS _entropy_reflect_parse_targets)
                        if(_entropy_reflect_provider_readiness)
                            add_dependencies("${_entropy_reflect_parse_target}" ${_entropy_reflect_provider_readiness})
                        else()
                            add_dependencies("${_entropy_reflect_parse_target}" "${_entropy_reflect_owner}")
                        endif()
                    endforeach()
                endif()
            else()
                string(APPEND _entropy_reflect_check
                    "if(${_entropy_reflect_condition})\n"
                    "    message(FATAL_ERROR [==[entropy_reflect: '${target_name}' uses generated headers from '${_entropy_reflect_owner}' through C++ include directories; add_dependencies(${target_name} ${_entropy_reflect_owner}) before reflection finalization]==])\n"
                    "endif()\n")
            endif()
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _entropy_reflect_dependencies)
    set_property(TARGET ${target_name} PROPERTY _ENTROPY_REFLECT_DEPENDENCY_HEADERS "${_entropy_reflect_dependencies}")
    if(_entropy_reflect_guarded)
        string(MD5 _entropy_reflect_check_id "${target_name}")
        file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/entropy_reflect/provider-check-${_entropy_reflect_check_id}-$<CONFIG>.cmake"
            CONTENT "${_entropy_reflect_check}" CONDITION "$<COMPILE_LANGUAGE:CXX>" TARGET "${target_name}")
    endif()
endfunction()
# BASELINE_DIR holds comparison snapshots, every set output and <NAME>.exports.json. Source builds require
# the host generator. Only <NAME>_compat_update publishes the complete generated set, from
# BASELINE_TRIPLE and BASELINE_CONFIG (Release by default). <NAME>_generated_check compares that set without writing.
# An output's last extension decides its role: .cpp is compiled, .h is a public header, anything else a share file.

# GENERATE names tool modules (C, CSharp, Reflect, ...) to render. Required parents complete
# their facts first; C# also renders its C ABI. Reflect renders the optional native accessor tables.
# TEMPLATES lists project set directories relative to the source directory. PARSE_DEFINE lists parse-only definitions,
# entropy_reflect_parse_defines() of the owner by default.

# SOURCE_ROOT is the parse's --source-root, the parent of BASELINE_DIR by default.

# COMPAT is the checked-in <NAME>.compat.json. Ordinary builds regenerate stale outputs and consume them
# directly. <NAME>_compat_check explicitly compares this baseline, and <NAME>_compat_update publishes it
# together with the generated files. Neither operation is required to build a consumer.
# COMPAT_KEYS explicitly scopes requested compatibility checks to these complete
# top-level sections. The generated key set must match exactly. Scoped runs cannot
# publish or verify the combined baseline; enable every provider for those targets.

# STANDARD defaults to the target's CXX_STANDARD, TRIPLE to CMAKE_CXX_COMPILER_TARGET, then the tool's own triple.
# ENTROPY_REFLECT_SOURCE holds the compiled <NAME>.cpp path, if any, so that another target can compile it too.

# ENTROPY_REFLECT_SHARE_FILES lists every build output but the .h and .cpp for the caller to install.
function(entropy_reflect target_name)
    cmake_parse_arguments(_entropy_reflect "" "NAME;PREFIX;LIBRARY;BASELINE_DIR;BASELINE_TRIPLE;BASELINE_CONFIG;STANDARD;TRIPLE;SOURCE_ROOT;COMPAT" "HEADERS;SELECT;DESCRIBE;GENERATE;TEMPLATES;COMPAT_KEYS;PARSE_DEFINE" ${ARGN})
    if(_entropy_reflect_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "entropy_reflect: unknown arguments ${_entropy_reflect_UNPARSED_ARGUMENTS}")
    endif()
    foreach(_entropy_reflect_required IN ITEMS NAME PREFIX HEADERS)
        if("${_entropy_reflect_${_entropy_reflect_required}}" STREQUAL "")
            message(FATAL_ERROR "entropy_reflect: ${_entropy_reflect_required} is required")
        endif()
    endforeach()

    if(NOT TARGET "${target_name}")
        message(FATAL_ERROR "entropy_reflect: target '${target_name}' does not exist")
    endif()
    get_target_property(_entropy_reflect_automatic "${target_name}" _ENTROPY_REFLECT_AUTOMATIC)
    get_target_property(_entropy_reflect_description_only "${target_name}" _ENTROPY_REFLECT_DESCRIPTION_ONLY)
    if(NOT _entropy_reflect_automatic)
        set_property(TARGET "${target_name}" PROPERTY _ENTROPY_REFLECT_EXPLICIT TRUE)
    endif()
    # An eager call consumes capability requests already set on the owner.
    set(_entropy_reflect_property_tables FALSE)
    set(_entropy_reflect_explicit_tables FALSE)
    foreach(_entropy_reflect_pair IN ITEMS "ENTROPY_REFLECT|Reflect" "ENTROPY_REFLECT_GENERATE_C|C" "ENTROPY_REFLECT_GENERATE_CSHARP|CSharp" "ENTROPY_REFLECT_GENERATE_PYTHON|Python")
        string(REPLACE "|" ";" _entropy_reflect_pair "${_entropy_reflect_pair}")
        list(GET _entropy_reflect_pair 0 _entropy_reflect_property)
        list(GET _entropy_reflect_pair 1 _entropy_reflect_module)
        entropy_reflect_requested("${target_name}" "${_entropy_reflect_property}" _entropy_reflect_enabled)
        if(_entropy_reflect_enabled)
            set(_entropy_reflect_property_tables TRUE)
            if(_entropy_reflect_module STREQUAL "Reflect")
                set(_entropy_reflect_explicit_tables TRUE)
            else()
                list(APPEND _entropy_reflect_GENERATE "${_entropy_reflect_module}")
            endif()
        endif()
    endforeach()
    get_property(_entropy_reflect_generators GLOBAL PROPERTY _ENTROPY_REFLECT_GENERATORS)
    foreach(_entropy_reflect_generator IN LISTS _entropy_reflect_generators)
        get_property(_entropy_reflect_binding GLOBAL PROPERTY "_ENTROPY_REFLECT_GENERATOR_${_entropy_reflect_generator}_BINDING_MODULE")
        get_property(_entropy_reflect_property GLOBAL PROPERTY "_ENTROPY_REFLECT_GENERATOR_${_entropy_reflect_generator}_ENABLE_PROPERTY")
        if(NOT _entropy_reflect_property)
            continue()
        endif()
        entropy_reflect_requested("${target_name}" "${_entropy_reflect_property}" _entropy_reflect_enabled)
        if(_entropy_reflect_binding AND _entropy_reflect_enabled)
            list(APPEND _entropy_reflect_GENERATE "${_entropy_reflect_generator}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _entropy_reflect_GENERATE)
    get_target_property(CMAKE_CURRENT_SOURCE_DIR "${target_name}" SOURCE_DIR)
    get_target_property(CMAKE_CURRENT_BINARY_DIR "${target_name}" BINARY_DIR)
    _entropy_reflect_directory_context("${CMAKE_CURRENT_SOURCE_DIR}")

    if("${_entropy_reflect_GENERATE}${_entropy_reflect_TEMPLATES}" STREQUAL "" AND
       NOT _entropy_reflect_description_only AND NOT _entropy_reflect_property_tables)
        message(FATAL_ERROR "entropy_reflect: GENERATE or TEMPLATES is required")
    endif()
    if(NOT _entropy_reflect_BASELINE_CONFIG)
        set(_entropy_reflect_BASELINE_CONFIG Release)
    endif()
    if(NOT _entropy_reflect_PARSE_DEFINE)
        entropy_reflect_parse_defines("${target_name}" _entropy_reflect_PARSE_DEFINE)
    endif()
    # The finalizer rejects owner properties that an eager call did not consume.
    if(NOT _entropy_reflect_automatic)
        get_property(_entropy_reflect_fields GLOBAL PROPERTY _ENTROPY_REFLECT_FIELDS)
        foreach(_entropy_reflect_field IN ITEMS NAME PREFIX HEADERS ${_entropy_reflect_fields})
            _entropy_reflect_field_values("${target_name}" "${_entropy_reflect_field}" _entropy_reflect_consumed
                ${_entropy_reflect_${_entropy_reflect_field}})
            set_property(TARGET "${target_name}" APPEND PROPERTY "_ENTROPY_REFLECT_CONSUMED_${_entropy_reflect_field}" ${_entropy_reflect_consumed})
        endforeach()
    endif()

    # The tool's language modules; editing any of their template or set files regenerates
    # Taken from the function's own directory: a file-scope variable is invisible to the other modules' directories
    cmake_path(SET _entropy_reflect_compat_script NORMALIZE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/EntropyReflectCompat.cmake")

    set(_entropy_reflect_baseline "")
    set(_entropy_reflect_baseline_parent "${CMAKE_CURRENT_SOURCE_DIR}")
    set(_entropy_reflect_folder generated)
    if(_entropy_reflect_BASELINE_DIR)
        if(NOT _entropy_reflect_BASELINE_TRIPLE)
            message(FATAL_ERROR "entropy_reflect: BASELINE_TRIPLE is required with BASELINE_DIR")
        endif()
        cmake_path(ABSOLUTE_PATH _entropy_reflect_BASELINE_DIR BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE OUTPUT_VARIABLE _entropy_reflect_baseline)
        cmake_path(GET _entropy_reflect_baseline PARENT_PATH _entropy_reflect_baseline_parent)
        cmake_path(GET _entropy_reflect_baseline FILENAME _entropy_reflect_folder)
    endif()

    set(_entropy_reflect_source_root "${_entropy_reflect_baseline_parent}")

    if(_entropy_reflect_SOURCE_ROOT)
        cmake_path(ABSOLUTE_PATH _entropy_reflect_SOURCE_ROOT BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE OUTPUT_VARIABLE _entropy_reflect_source_root)
    endif()

    set(_entropy_reflect_compat "")

    if(_entropy_reflect_COMPAT)
        cmake_path(ABSOLUTE_PATH _entropy_reflect_COMPAT BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE OUTPUT_VARIABLE _entropy_reflect_compat)
    endif()

    set(_entropy_reflect_set_values "")
    set(_entropy_reflect_set_paths "")
    set(_entropy_reflect_project_set_paths "")
    set(_entropy_reflect_policy_files "")
    set(_entropy_reflect_set_arguments "")
    set(_entropy_reflect_modules "")
    set(_entropy_reflect_active_modules "")
    set(_entropy_reflect_project_views "")

    # Lists the default sets the binder adds: each GENERATE module, then each ancestor of a GENERATE module or of a
    # project set's view, unless a project set stands in for that module
    foreach(_entropy_reflect_template_set IN LISTS _entropy_reflect_TEMPLATES)
        cmake_path(ABSOLUTE_PATH _entropy_reflect_template_set BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE OUTPUT_VARIABLE _entropy_reflect_set_path)
        set(_entropy_reflect_set_file "${_entropy_reflect_set_path}/set.jsonc")

        if(EXISTS "${_entropy_reflect_set_file}")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_entropy_reflect_set_file}")
            file(READ "${_entropy_reflect_set_file}" _entropy_reflect_set_text)
            string(JSON _entropy_reflect_view ERROR_VARIABLE _entropy_reflect_json_error GET "${_entropy_reflect_set_text}" view)

            if("${_entropy_reflect_json_error}" STREQUAL "NOTFOUND")
                list(APPEND _entropy_reflect_project_views "${_entropy_reflect_view}")
            endif()
        endif()
    endforeach()

    # Capability properties enable native reflection. A project Reflect set already
    # supplies that projection; do not also inject the default set over its outputs.
    # Explicit Reflect properties and GENERATE calls retain additive semantics.
    if(_entropy_reflect_property_tables)
        if(_entropy_reflect_explicit_tables)
            if(NOT "Reflect" IN_LIST _entropy_reflect_GENERATE)
                list(APPEND _entropy_reflect_GENERATE Reflect)
            endif()
        elseif("Reflect" IN_LIST _entropy_reflect_project_views)
            if(_entropy_reflect_automatic)
                list(REMOVE_ITEM _entropy_reflect_GENERATE Reflect)
            endif()
        elseif(NOT "Reflect" IN_LIST _entropy_reflect_GENERATE)
            list(APPEND _entropy_reflect_GENERATE Reflect)
        endif()
    endif()

    set(_entropy_reflect_languages "")
    foreach(_entropy_reflect_language IN ITEMS C CSharp Python)
        if(_entropy_reflect_language IN_LIST _entropy_reflect_GENERATE)
            list(APPEND _entropy_reflect_languages "${_entropy_reflect_language}")
            list(REMOVE_ITEM _entropy_reflect_GENERATE "${_entropy_reflect_language}")
        endif()
    endforeach()
    if("CSharp" IN_LIST _entropy_reflect_languages AND NOT "C" IN_LIST _entropy_reflect_languages)
        list(APPEND _entropy_reflect_languages C)
    endif()
    if(_entropy_reflect_languages AND NOT "Swig" IN_LIST _entropy_reflect_GENERATE)
        list(APPEND _entropy_reflect_GENERATE Swig)
    endif()
    set(_entropy_reflect_requested_modules ${_entropy_reflect_GENERATE} ${_entropy_reflect_project_views})
    _entropy_reflect_tool(_entropy_reflect_command _entropy_reflect_tool_depends _entropy_reflect_tool_target ${_entropy_reflect_requested_modules})
    _entropy_reflect_modules("${_entropy_reflect_tool_target}" _entropy_reflect_module_dir)
    # Binding requirements join the same replay rather than invoking a second
    # stock renderer. Every stage therefore sees the complete annotation set.
    set(_entropy_reflect_requirements ${_entropy_reflect_requested_modules})
    while(_entropy_reflect_requirements)
        list(POP_FRONT _entropy_reflect_requirements _entropy_reflect_requirement)
        get_property(_entropy_reflect_required_modules GLOBAL PROPERTY "_ENTROPY_REFLECT_GENERATOR_${_entropy_reflect_requirement}_REQUIRES")
        foreach(_entropy_reflect_required_module IN LISTS _entropy_reflect_required_modules)
            if(NOT _entropy_reflect_required_module IN_LIST _entropy_reflect_requested_modules)
                list(APPEND _entropy_reflect_requested_modules "${_entropy_reflect_required_module}")
                list(APPEND _entropy_reflect_requirements "${_entropy_reflect_required_module}")
                list(APPEND _entropy_reflect_GENERATE "${_entropy_reflect_required_module}")
            endif()
        endforeach()
    endwhile()
    _entropy_reflect_tool(_entropy_reflect_command _entropy_reflect_tool_depends _entropy_reflect_tool_target ${_entropy_reflect_requested_modules})
    foreach(_entropy_reflect_root IN LISTS _entropy_reflect_GENERATE _entropy_reflect_project_views)
        set(_entropy_reflect_chain "")
        set(_entropy_reflect_ancestor "${_entropy_reflect_root}")

        while(NOT "${_entropy_reflect_ancestor}" STREQUAL "")
            if("${_entropy_reflect_ancestor}" IN_LIST _entropy_reflect_chain)
                message(FATAL_ERROR "entropy_reflect: module '${_entropy_reflect_ancestor}' is its own ancestor")
            endif()

            list(PREPEND _entropy_reflect_chain "${_entropy_reflect_ancestor}")
            _entropy_reflect_module_templates("${_entropy_reflect_ancestor}" "${_entropy_reflect_module_dir}" _entropy_reflect_default_templates)
            set(_entropy_reflect_set_file "${_entropy_reflect_default_templates}/set.jsonc")
            set(_entropy_reflect_module_key "${_entropy_reflect_ancestor}")
            set(_entropy_reflect_ancestor "")

            if(EXISTS "${_entropy_reflect_set_file}")
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_entropy_reflect_set_file}")
                file(READ "${_entropy_reflect_set_file}" _entropy_reflect_set_text)
                string(JSON _entropy_reflect_parent ERROR_VARIABLE _entropy_reflect_json_error GET "${_entropy_reflect_set_text}" parent)

                if("${_entropy_reflect_json_error}" STREQUAL "NOTFOUND")
                    set(_entropy_reflect_ancestor "${_entropy_reflect_parent}")
                endif()
            else()
                get_property(_entropy_reflect_ancestor GLOBAL PROPERTY "_ENTROPY_REFLECT_GENERATOR_${_entropy_reflect_module_key}_PARENT")
            endif()
        endwhile()

        foreach(_entropy_reflect_module IN LISTS _entropy_reflect_chain)
            if(_entropy_reflect_module STREQUAL "Reflect" AND
               NOT "Reflect" IN_LIST _entropy_reflect_requested_modules)
                # The parent still supplies report policy without rendering its
                # templates. Fingerprint that exact input independently of outputs.
                _entropy_reflect_module_templates("Reflect" "${_entropy_reflect_module_dir}" _entropy_reflect_policy_templates)
                file(GLOB _entropy_reflect_policy_file CONFIGURE_DEPENDS "${_entropy_reflect_policy_templates}/set.jsonc")
                list(APPEND _entropy_reflect_policy_files ${_entropy_reflect_policy_file})
                continue()
            endif()
            list(APPEND _entropy_reflect_active_modules "${_entropy_reflect_module}")
            if(NOT "${_entropy_reflect_module}" IN_LIST _entropy_reflect_modules AND ("${_entropy_reflect_module}" IN_LIST _entropy_reflect_GENERATE OR NOT "${_entropy_reflect_module}" IN_LIST _entropy_reflect_project_views))
                list(APPEND _entropy_reflect_modules "${_entropy_reflect_module}")
            endif()
        endforeach()
    endforeach()
    # Multiple eager calls can describe separate APIs owned by the same target.
    # Deferred capability checks must account for every call, not only the last.
    set(_entropy_reflect_current_modules ${_entropy_reflect_active_modules})
    list(REMOVE_DUPLICATES _entropy_reflect_current_modules)
    get_property(_entropy_reflect_previous_modules TARGET "${target_name}" PROPERTY _ENTROPY_REFLECT_MODULES)
    list(APPEND _entropy_reflect_active_modules ${_entropy_reflect_previous_modules})
    list(APPEND _entropy_reflect_active_modules ${_entropy_reflect_languages})
    list(REMOVE_DUPLICATES _entropy_reflect_active_modules)
    set_property(TARGET "${target_name}" PROPERTY _ENTROPY_REFLECT_MODULES "${_entropy_reflect_active_modules}")

    foreach(_entropy_reflect_generated IN LISTS _entropy_reflect_GENERATE)
        list(APPEND _entropy_reflect_set_arguments --generate "${_entropy_reflect_generated}")
    endforeach()

    foreach(_entropy_reflect_module IN LISTS _entropy_reflect_modules)
        _entropy_reflect_module_templates("${_entropy_reflect_module}" "${_entropy_reflect_module_dir}" _entropy_reflect_default_templates)
        # Template-free host modules still receive --generate, with no set outputs.
        # The host diagnoses a missing default for a module which requires templates.
        if(EXISTS "${_entropy_reflect_default_templates}/set.jsonc")
            list(APPEND _entropy_reflect_set_values "${_entropy_reflect_module}")
            list(APPEND _entropy_reflect_set_paths "${_entropy_reflect_default_templates}")
        endif()
    endforeach()

    foreach(_entropy_reflect_template_set IN LISTS _entropy_reflect_TEMPLATES)
        cmake_path(ABSOLUTE_PATH _entropy_reflect_template_set BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE OUTPUT_VARIABLE _entropy_reflect_set_path)
        list(APPEND _entropy_reflect_set_values "${_entropy_reflect_template_set}")
        list(APPEND _entropy_reflect_set_paths "${_entropy_reflect_set_path}")
        list(APPEND _entropy_reflect_project_set_paths "${_entropy_reflect_set_path}")
        list(APPEND _entropy_reflect_set_arguments --template-set "${_entropy_reflect_set_path}")
    endforeach()

    set(_entropy_reflect_set_outputs "")
    set(_entropy_reflect_sources "")
    if(NOT _entropy_reflect_command)
        message(FATAL_ERROR "entropy_reflect: '${target_name}' requires a host entropy-reflect tool; provide EntropyCore::ReflectTool or ENTROPY_REFLECT_EXECUTABLE. Checked-in snapshots cannot replace build-time generation.")
    else()
        set(_entropy_reflect_header_paths "")
        foreach(_entropy_reflect_header IN LISTS _entropy_reflect_HEADERS)
            if(_entropy_reflect_header MATCHES "\\$<")
                string(REPLACE "," "$<COMMA>" _entropy_reflect_header_base_literal "${CMAKE_CURRENT_SOURCE_DIR}")
                set(_entropy_reflect_header_path
                    "$<$<BOOL:${_entropy_reflect_header}>:$<PATH:ABSOLUTE_PATH,NORMALIZE,${_entropy_reflect_header},${_entropy_reflect_header_base_literal}>>")
            else()
                cmake_path(ABSOLUTE_PATH _entropy_reflect_header BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE OUTPUT_VARIABLE _entropy_reflect_header_path)
            endif()
            list(APPEND _entropy_reflect_header_paths "${_entropy_reflect_header_path}")
        endforeach()
        list(JOIN _entropy_reflect_header_paths "\n" _entropy_reflect_header_text)

        set(_entropy_reflect_standard "${_entropy_reflect_STANDARD}")
        if(NOT _entropy_reflect_standard)
            get_target_property(_entropy_reflect_standard ${target_name} CXX_STANDARD)
        endif()
        _entropy_reflect_standard("${target_name}" "${_entropy_reflect_standard}" _entropy_reflect_standard)

        set(_entropy_reflect_triple "${_entropy_reflect_TRIPLE}")
        if(NOT _entropy_reflect_triple AND CMAKE_CXX_COMPILER_TARGET)
            set(_entropy_reflect_triple "${CMAKE_CXX_COMPILER_TARGET}")
        endif()

        # Without an explicit triple the parse uses the tool's own, which is the one the baseline is compared with
        set(_entropy_reflect_parse_triple "${_entropy_reflect_triple}")
        if(NOT _entropy_reflect_parse_triple AND _entropy_reflect_tool_target)
            get_target_property(_entropy_reflect_default_triple "${_entropy_reflect_tool_target}" ENTROPY_REFLECT_DEFAULT_TRIPLE)
            if(_entropy_reflect_default_triple)
                set(_entropy_reflect_parse_triple "${_entropy_reflect_default_triple}")
            endif()
        endif()

        set(_entropy_reflect_sysroot "${CMAKE_SYSROOT_COMPILE}")
        if(NOT _entropy_reflect_sysroot)
            set(_entropy_reflect_sysroot "${CMAKE_SYSROOT}")
        endif()
        if(NOT _entropy_reflect_sysroot AND CMAKE_OSX_SYSROOT)
            set(_entropy_reflect_sysroot "${CMAKE_OSX_SYSROOT}")
        endif()

        # Each binding set keeps its target's parse inputs, even when targets share one CMake directory.
        set(_entropy_reflect_dir "${CMAKE_CURRENT_BINARY_DIR}/entropy_reflect/${_entropy_reflect_NAME}")
        set(_entropy_reflect_config_dir "${_entropy_reflect_dir}/$<CONFIG>")
        set(_entropy_reflect_output_dir "${_entropy_reflect_config_dir}/${_entropy_reflect_folder}")
        set(_entropy_reflect_header_base "${_entropy_reflect_config_dir}")
        file(GENERATE OUTPUT "${_entropy_reflect_config_dir}/headers.txt" CONTENT "${_entropy_reflect_header_text}\n"
            CONDITION "$<COMPILE_LANGUAGE:CXX>" TARGET "${target_name}")
        set(_entropy_reflect_includes "$<FILTER:$<TARGET_PROPERTY:${target_name},INCLUDE_DIRECTORIES>,EXCLUDE,^$>")
        set(_entropy_reflect_definitions "$<FILTER:$<TARGET_PROPERTY:${target_name},COMPILE_DEFINITIONS>,EXCLUDE,^$>")
        # GNU-style compilers compile with -std=gnu++N unless the target turns CXX_EXTENSIONS off, so the parse does too
        set(_entropy_reflect_dialect "c++")
        if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
            get_target_property(_entropy_reflect_extensions ${target_name} CXX_EXTENSIONS)
            if(_entropy_reflect_extensions MATCHES "-NOTFOUND$" OR _entropy_reflect_extensions)
                set(_entropy_reflect_dialect "gnu++")
            endif()
        endif()
        set(_entropy_reflect_flags "")
        if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
            # Clang's cl driver understands /D, /FI, /Zp, /Zc and the other target options. Do not interpret
            # MSVC syntax as GNU arguments or maintain a second, incomplete translation of those options.
            string(APPEND _entropy_reflect_flags "--driver-mode=cl\n")
        endif()
        if(_entropy_reflect_triple)
            string(APPEND _entropy_reflect_flags "--target=${_entropy_reflect_triple}\n")
        endif()
        if(_entropy_reflect_sysroot)
            string(APPEND _entropy_reflect_flags "--sysroot=${_entropy_reflect_sysroot}\n")
        endif()
        string(APPEND _entropy_reflect_flags "$<$<BOOL:${_entropy_reflect_includes}>:-I$<JOIN:${_entropy_reflect_includes},\n-I>\n>$<$<BOOL:${_entropy_reflect_definitions}>:-D$<JOIN:${_entropy_reflect_definitions},\n-D>\n>")
        # CMake's global flags are command-line strings, whereas target options are already argument lists.
        # Preserve that distinction, including quoted macro values and paths containing spaces.
        separate_arguments(_entropy_reflect_global_options NATIVE_COMMAND "${CMAKE_CXX_FLAGS}")
        if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
            # MSVC analysis changes diagnostics only; clang-cl treats /analyze as an input file.
            list(FILTER _entropy_reflect_global_options EXCLUDE REGEX "^/[aA][nN][aA][lL][yY][zZ][eE](:.*)?$")
        endif()
        list(JOIN _entropy_reflect_global_options "\n" _entropy_reflect_global_text)
        string(APPEND _entropy_reflect_flags "${_entropy_reflect_global_text}\n")
        _entropy_reflect_configurations(_entropy_reflect_configs)

        foreach(_entropy_reflect_config IN LISTS _entropy_reflect_configs)
            if(_entropy_reflect_config STREQUAL "NoConfig")
                continue()
            endif()

            string(TOUPPER "${_entropy_reflect_config}" _entropy_reflect_upper_config)
            separate_arguments(_entropy_reflect_config_options NATIVE_COMMAND "${CMAKE_CXX_FLAGS_${_entropy_reflect_upper_config}}")
            if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
                list(FILTER _entropy_reflect_config_options EXCLUDE REGEX "^/[aA][nN][aA][lL][yY][zZ][eE](:.*)?$")
            endif()
            list(JOIN _entropy_reflect_config_options "\n" _entropy_reflect_config_text)
            string(APPEND _entropy_reflect_flags "$<$<CONFIG:${_entropy_reflect_config}>:${_entropy_reflect_config_text}\n>")
        endforeach()
        if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
            string(APPEND _entropy_reflect_flags "/clang:-std=${_entropy_reflect_dialect}${_entropy_reflect_standard}\n")
        else()
            string(APPEND _entropy_reflect_flags "-std=${_entropy_reflect_dialect}${_entropy_reflect_standard}\n")
        endif()
        if(CMAKE_MSVC_RUNTIME_LIBRARY_DEFAULT)
            # Since CMP0091, runtime selection is a target property rather than part of CMAKE_CXX_FLAGS.
            # Reuse CMake's compiler-specific options so _MT, _DLL and _DEBUG match the native compilation.
            get_property(_entropy_reflect_runtime_set TARGET ${target_name} PROPERTY MSVC_RUNTIME_LIBRARY SET)
            if(_entropy_reflect_runtime_set)
                set(_entropy_reflect_runtime "$<TARGET_GENEX_EVAL:${target_name},$<TARGET_PROPERTY:${target_name},MSVC_RUNTIME_LIBRARY>>")
            else()
                set(_entropy_reflect_runtime "${CMAKE_MSVC_RUNTIME_LIBRARY_DEFAULT}")
            endif()
            foreach(_entropy_reflect_runtime_kind IN ITEMS MultiThreaded MultiThreadedDLL MultiThreadedDebug MultiThreadedDebugDLL)
                list(JOIN CMAKE_CXX_COMPILE_OPTIONS_MSVC_RUNTIME_LIBRARY_${_entropy_reflect_runtime_kind} "\n" _entropy_reflect_runtime_options)
                string(APPEND _entropy_reflect_flags "$<$<STREQUAL:${_entropy_reflect_runtime},${_entropy_reflect_runtime_kind}>:${_entropy_reflect_runtime_options}\n>")
            endforeach()
        endif()
        set(_entropy_reflect_options "$<FILTER:$<TARGET_PROPERTY:${target_name},COMPILE_OPTIONS>,EXCLUDE,^$>")
        if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
            set(_entropy_reflect_options "$<FILTER:${_entropy_reflect_options},EXCLUDE,^/[aA][nN][aA][lL][yY][zZ][eE](:.*)?$>")
        endif()
        string(APPEND _entropy_reflect_flags "$<$<BOOL:${_entropy_reflect_options}>:$<JOIN:${_entropy_reflect_options},\n>\n>")
        foreach(_entropy_reflect_parse_define IN LISTS _entropy_reflect_PARSE_DEFINE)
            string(APPEND _entropy_reflect_flags "-D${_entropy_reflect_parse_define}\n")
        endforeach()
        file(GENERATE
            OUTPUT "${_entropy_reflect_config_dir}/flags.rsp"
            CONTENT "${_entropy_reflect_flags}"
            # Target usage requirements can vary by language. The description
            # always parses C++, even when the project also enables C or ASM.
            CONDITION "$<COMPILE_LANGUAGE:CXX>"
            TARGET ${target_name}
        )

        # Only resources selected for this replay can invalidate its outputs.
        set(_entropy_reflect_template_files ${_entropy_reflect_policy_files})
        foreach(_entropy_reflect_set_path IN LISTS _entropy_reflect_set_paths)
            file(GLOB_RECURSE _entropy_reflect_set_files CONFIGURE_DEPENDS "${_entropy_reflect_set_path}/*.inja" "${_entropy_reflect_set_path}/*.jsonc")
            list(APPEND _entropy_reflect_template_files ${_entropy_reflect_set_files})
        endforeach()
        foreach(_entropy_reflect_project_set_path IN LISTS _entropy_reflect_project_set_paths)
            file(GLOB_RECURSE _entropy_reflect_set_files CONFIGURE_DEPENDS "${_entropy_reflect_project_set_path}/*.inja" "${_entropy_reflect_project_set_path}/*.jsonc")
            list(APPEND _entropy_reflect_template_files ${_entropy_reflect_set_files})
        endforeach()

        foreach(_entropy_reflect_set_value _entropy_reflect_set_path IN ZIP_LISTS _entropy_reflect_set_values _entropy_reflect_set_paths)
            if(NOT IS_DIRECTORY "${_entropy_reflect_set_path}")
                message(FATAL_ERROR "entropy_reflect: template set '${_entropy_reflect_set_value}' is not a directory: ${_entropy_reflect_set_path}")
            endif()

            file(GLOB _entropy_reflect_set_templates CONFIGURE_DEPENDS "${_entropy_reflect_set_path}/*.inja")
            if(NOT _entropy_reflect_set_templates)
                message(FATAL_ERROR "entropy_reflect: template set '${_entropy_reflect_set_value}' has no top-level .inja template")
            endif()

            foreach(_entropy_reflect_set_template IN LISTS _entropy_reflect_set_templates)
                cmake_path(GET _entropy_reflect_set_template STEM LAST_ONLY _entropy_reflect_stem)
                list(APPEND _entropy_reflect_set_outputs "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.${_entropy_reflect_stem}")
            endforeach()
        endforeach()

        set(_entropy_reflect_seams "${_entropy_reflect_NAME}")
        list(LENGTH _entropy_reflect_HEADERS _entropy_reflect_header_count)

        if(_entropy_reflect_languages AND _entropy_reflect_header_count GREATER 1)
            set(_entropy_reflect_seams "${_entropy_reflect_NAME}_runtime")
            set(_entropy_reflect_seam_keys runtime functions)

            foreach(_entropy_reflect_header IN LISTS _entropy_reflect_HEADERS)
                if(_entropy_reflect_header MATCHES "\\$<")
                    message(FATAL_ERROR "entropy_reflect: '${target_name}' lists several headers, so every seam name must be known at configure time; '${_entropy_reflect_header}' is a generator expression")
                endif()

                cmake_path(GET _entropy_reflect_header STEM LAST_ONLY _entropy_reflect_seam_stem)
                string(REGEX REPLACE "[^A-Za-z0-9_]" "_" _entropy_reflect_seam_stem "${_entropy_reflect_seam_stem}")
                string(TOLOWER "${_entropy_reflect_seam_stem}" _entropy_reflect_seam_key)

                if(_entropy_reflect_seam_key IN_LIST _entropy_reflect_seam_keys)
                    message(FATAL_ERROR "entropy_reflect: '${target_name}' seam '${_entropy_reflect_NAME}_${_entropy_reflect_seam_stem}' from '${_entropy_reflect_header}' matches another seam case-insensitively")
                endif()

                list(APPEND _entropy_reflect_seam_keys "${_entropy_reflect_seam_key}")
                list(APPEND _entropy_reflect_seams "${_entropy_reflect_NAME}_${_entropy_reflect_seam_stem}")
                # The tool matches these against declaration locations, which are relative to the source root.
                cmake_path(ABSOLUTE_PATH _entropy_reflect_header BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE OUTPUT_VARIABLE _entropy_reflect_seam_header)
                cmake_path(RELATIVE_PATH _entropy_reflect_seam_header BASE_DIRECTORY "${_entropy_reflect_source_root}")
                set("_entropy_reflect_seam_headers_${_entropy_reflect_NAME}_${_entropy_reflect_seam_stem}" "${_entropy_reflect_seam_header}")
            endforeach()

            list(APPEND _entropy_reflect_seams "${_entropy_reflect_NAME}_functions")

            foreach(_entropy_reflect_seam IN LISTS _entropy_reflect_seams)
                list(APPEND _entropy_reflect_set_outputs "${_entropy_reflect_output_dir}/${_entropy_reflect_seam}.i")
            endforeach()

            list(APPEND _entropy_reflect_set_outputs "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.h")
        endif()

        foreach(_entropy_reflect_module IN LISTS _entropy_reflect_current_modules)
            get_property(_entropy_reflect_emitted GLOBAL PROPERTY "_ENTROPY_REFLECT_GENERATOR_${_entropy_reflect_module}_OUTPUTS")
            foreach(_entropy_reflect_stem IN LISTS _entropy_reflect_emitted)
                list(APPEND _entropy_reflect_set_outputs "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.${_entropy_reflect_stem}")
            endforeach()
        endforeach()
        list(REMOVE_DUPLICATES _entropy_reflect_set_outputs)
        list(REMOVE_DUPLICATES _entropy_reflect_template_files)

        set(_entropy_reflect_library_arguments "")
        if(_entropy_reflect_LIBRARY)
            set(_entropy_reflect_library_arguments --library "${_entropy_reflect_LIBRARY}")
        endif()

        set(_entropy_reflect_selection "")
        foreach(_entropy_reflect_annotation IN LISTS _entropy_reflect_SELECT)
            list(APPEND _entropy_reflect_selection --select "${_entropy_reflect_annotation}")
        endforeach()
        foreach(_entropy_reflect_described IN LISTS _entropy_reflect_DESCRIBE)
            list(APPEND _entropy_reflect_selection --describe "${_entropy_reflect_described}")
        endforeach()

        set(_entropy_reflect_publish_outputs ${_entropy_reflect_set_outputs}
            "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.exports.json")
        set(_entropy_reflect_publish_depends "")
        set(_entropy_reflect_manifest "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.manifest.json")
        set(_entropy_reflect_previous_manifest "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.manifest.previous.json")
        set(_entropy_reflect_host_json "")

        foreach(_entropy_reflect_language IN LISTS _entropy_reflect_languages)
            set(_entropy_reflect_host_files "")

            foreach(_entropy_reflect_seam IN LISTS _entropy_reflect_seams)
                if(_entropy_reflect_language STREQUAL "C")
                    list(APPEND _entropy_reflect_publish_outputs
                        "${_entropy_reflect_output_dir}/${_entropy_reflect_seam}.h"
                        "${_entropy_reflect_output_dir}/${_entropy_reflect_seam}.cpp")
                    list(APPEND _entropy_reflect_host_files "${_entropy_reflect_seam}.h" "${_entropy_reflect_seam}.cpp")
                elseif(_entropy_reflect_language STREQUAL "CSharp")
                    list(APPEND _entropy_reflect_host_files "${_entropy_reflect_seam}.CSharp_wrap.cxx")
                elseif(_entropy_reflect_language STREQUAL "Python")
                    list(APPEND _entropy_reflect_publish_outputs "${_entropy_reflect_output_dir}/${_entropy_reflect_seam}.py")
                    list(APPEND _entropy_reflect_host_files "${_entropy_reflect_seam}.Python_wrap.cxx" "${_entropy_reflect_seam}.py")
                endif()
            endforeach()

            if(_entropy_reflect_language STREQUAL "CSharp")
                list(APPEND _entropy_reflect_host_files
                    "${_entropy_reflect_NAME}.csharp.manifest"
                    "${_entropy_reflect_NAME}.csharp.fingerprint")
                list(APPEND _entropy_reflect_publish_depends "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.csharp.manifest")
            endif()

            _entropy_reflect_json_array(_entropy_reflect_host_array ${_entropy_reflect_host_files})

            if(NOT _entropy_reflect_host_json STREQUAL "")
                string(APPEND _entropy_reflect_host_json ", ")
            endif()

            string(APPEND _entropy_reflect_host_json "\"${_entropy_reflect_language}\": ${_entropy_reflect_host_array}")
        endforeach()
        set(_entropy_reflect_compat_output "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.compat.json")

        set(_entropy_reflect_description "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.description.json")
        set(_entropy_reflect_resource_arguments "")
        if(_entropy_reflect_tool_target)
            get_target_property(_entropy_reflect_resource "${_entropy_reflect_tool_target}" ENTROPY_REFLECT_RESOURCE_DIR)
            if(_entropy_reflect_resource)
                set(_entropy_reflect_resource_arguments --resource-dir "${_entropy_reflect_resource}")
            endif()
        endif()

        # One parse owns the description and depfile. Renderers consume that file
        # independently, so template or downstream-generator edits do not reparse C++.
        string(MD5 _entropy_reflect_step_id "${target_name}|${_entropy_reflect_output_dir}")
        set(_entropy_reflect_parse_step "_entropy_reflect_parse_${_entropy_reflect_step_id}")
        set_property(TARGET "${target_name}" APPEND PROPERTY _ENTROPY_REFLECT_PARSE_TARGETS "${_entropy_reflect_parse_step}")
        string(MD5 _entropy_reflect_provider_check_id "${target_name}")
        set(_entropy_reflect_provider_check
            "$<$<BOOL:$<TARGET_PROPERTY:${target_name},_ENTROPY_REFLECT_GUARDED_INCLUDES>>:${CMAKE_BINARY_DIR}/entropy_reflect/provider-check-${_entropy_reflect_provider_check_id}-$<CONFIG>.cmake>")
        set(_entropy_reflect_parse_inventory "")
        if(_entropy_reflect_description_only)
            set(_entropy_reflect_parse_inventory INVENTORY "${_entropy_reflect_output_dir}/.${_entropy_reflect_NAME}.outputs.json")
        endif()
        _entropy_reflect_build_step("${_entropy_reflect_parse_step}" "${_entropy_reflect_config_dir}/describe.cmake"
            DIRECTORY_TOOL "${_entropy_reflect_command}"
            OUTPUTS "${_entropy_reflect_description}" "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.d"
            COMMAND ${_entropy_reflect_command}
                --describe-only
                --response-file "${_entropy_reflect_config_dir}/flags.rsp"
                --header-list "${_entropy_reflect_config_dir}/headers.txt"
                --output-dir "${_entropy_reflect_output_dir}"
                --source-root "${_entropy_reflect_source_root}"
                --name ${_entropy_reflect_NAME}
                ${_entropy_reflect_resource_arguments}
                ${_entropy_reflect_selection}
            DEPENDS ${_entropy_reflect_tool_depends} ${_entropy_reflect_header_paths}
                "${_entropy_reflect_config_dir}/flags.rsp" "${_entropy_reflect_config_dir}/headers.txt"
                "$<TARGET_GENEX_EVAL:${target_name},$<TARGET_PROPERTY:${target_name},_ENTROPY_REFLECT_DEPENDENCY_HEADERS>>"
            PROVIDER_CHECK "${_entropy_reflect_provider_check}"
            DEPFILE "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.d"
            ${_entropy_reflect_parse_inventory}
        )
        if(NOT _entropy_reflect_description_only)
            _entropy_reflect_build_step("_entropy_reflect_render_${_entropy_reflect_step_id}" "${_entropy_reflect_config_dir}/render.cmake"
                DIRECTORY_TOOL "${_entropy_reflect_command}"
                OUTPUTS ${_entropy_reflect_set_outputs}
                       "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.exports.json"
                       "${_entropy_reflect_compat_output}"
                       "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.bound.json"
                       "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.render.d"
                       "${_entropy_reflect_output_dir}/.${_entropy_reflect_NAME}.outputs.json"
                COMMAND ${_entropy_reflect_command}
                    --description "${_entropy_reflect_description}"
                    --module-dir "${_entropy_reflect_module_dir}"
                    --output-dir "${_entropy_reflect_output_dir}"
                    --name ${_entropy_reflect_NAME}
                    --prefix ${_entropy_reflect_PREFIX}
                    --manifest "${_entropy_reflect_manifest}"
                    ${_entropy_reflect_library_arguments}
                    ${_entropy_reflect_set_arguments}
                DEPENDS "${_entropy_reflect_parse_step}" "${_entropy_reflect_description}" ${_entropy_reflect_tool_depends}
                    ${_entropy_reflect_template_files} "${_entropy_reflect_manifest}"
                INVENTORY "${_entropy_reflect_output_dir}/.${_entropy_reflect_NAME}.outputs.json"
                DEPFILE "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.render.d"
            )
        endif()
        set_property(TARGET "${target_name}" PROPERTY ENTROPY_REFLECT_DESCRIPTION "${_entropy_reflect_description}")
        set_property(TARGET "${target_name}" PROPERTY _ENTROPY_REFLECT_CONFIG_DIRECTORY "${_entropy_reflect_config_dir}")
        set_property(TARGET "${target_name}" PROPERTY _ENTROPY_REFLECT_API_NAME "${_entropy_reflect_NAME}")
        set_property(TARGET "${target_name}" PROPERTY _ENTROPY_REFLECT_DIRECTORY_TOOL "${_entropy_reflect_command}")
        set(_entropy_reflect_all_outputs "${_entropy_reflect_description}" ${_entropy_reflect_set_outputs}
            "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.exports.json"
            "${_entropy_reflect_compat_output}" "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.bound.json"
            "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.render.d"
            "${_entropy_reflect_output_dir}/.${_entropy_reflect_NAME}.outputs.json")
        if(_entropy_reflect_description_only)
            set(_entropy_reflect_all_outputs "${_entropy_reflect_description}")
        endif()

        # Compatibility is an explicit comparison, not a prerequisite of regenerated build artifacts.
        if(_entropy_reflect_compat AND NOT _entropy_reflect_description_only)
            set(_entropy_reflect_compat_stamp "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.compat.stamp")
            set(_entropy_reflect_compat_depends "")

            if(EXISTS "${_entropy_reflect_compat}")
                set(_entropy_reflect_compat_depends "${_entropy_reflect_compat}")
            else()
                # A baseline created after configuration changes this glob, which reconfigures the build to depend on it
                file(GLOB _entropy_reflect_compat_found CONFIGURE_DEPENDS "${_entropy_reflect_compat}")
            endif()

            add_custom_command(
                OUTPUT "${_entropy_reflect_compat_stamp}"
                COMMAND ${CMAKE_COMMAND}
                    -DEXPECTED=${_entropy_reflect_compat}
                    -DACTUAL=${_entropy_reflect_compat_output}
                    -DUPDATE_TARGET=${_entropy_reflect_NAME}_compat_update
                    "-DCOMPAT_KEYS=${_entropy_reflect_COMPAT_KEYS}"
                    -P "${_entropy_reflect_compat_script}"
                COMMAND ${CMAKE_COMMAND} -E touch "${_entropy_reflect_compat_stamp}"
                DEPENDS "${_entropy_reflect_compat_output}" "${_entropy_reflect_compat_script}" ${_entropy_reflect_compat_depends}
                    ${_entropy_reflect_publish_outputs}
                COMMENT "Checking the ${_entropy_reflect_NAME} compatibility baseline"
                VERBATIM
            )

            add_custom_target(${_entropy_reflect_NAME}_compat_check DEPENDS "${_entropy_reflect_compat_stamp}")
        endif()

        # Record the complete publication set per configuration. Compatibility is replaced last, after its
        # generated artifacts, and unrelated files in BASELINE_DIR are never part of the transaction.
        if(_entropy_reflect_baseline AND NOT _entropy_reflect_description_only)
            list(REMOVE_DUPLICATES _entropy_reflect_publish_outputs)
            set(_entropy_reflect_publish_destinations "")
            foreach(_entropy_reflect_output IN LISTS _entropy_reflect_publish_outputs)
                cmake_path(GET _entropy_reflect_output FILENAME _entropy_reflect_filename)
                list(APPEND _entropy_reflect_publish_destinations "${_entropy_reflect_baseline}/${_entropy_reflect_filename}")
            endforeach()

            # The publication script owns and retires baseline files by the unit manifests
            set(_entropy_reflect_publish_tail "")
            string(APPEND _entropy_reflect_publish_tail
                "set(MANIFEST [==[${_entropy_reflect_manifest}]==])\n"
                "set(PREVIOUS_MANIFEST [==[${_entropy_reflect_previous_manifest}]==])\n")

            if(_entropy_reflect_compat)
                list(APPEND _entropy_reflect_publish_depends "${_entropy_reflect_compat_output}")
                string(APPEND _entropy_reflect_publish_tail
                    "set(COMPAT_SOURCE [==[${_entropy_reflect_compat_output}]==])\n"
                    "set(COMPAT_DESTINATION [==[${_entropy_reflect_compat}]==])\n")
            endif()

            set(_entropy_reflect_publication "${_entropy_reflect_config_dir}/publication.cmake")
            file(GENERATE OUTPUT "${_entropy_reflect_publication}" CONTENT
"set(SOURCES [==[${_entropy_reflect_publish_outputs}]==])
set(DESTINATIONS [==[${_entropy_reflect_publish_destinations}]==])
${_entropy_reflect_publish_tail}set(PARSE_TRIPLE [==[${_entropy_reflect_parse_triple}]==])
set(BASELINE_TRIPLE [==[${_entropy_reflect_BASELINE_TRIPLE}]==])
set(PARSE_CONFIG [==[$<CONFIG>]==])
set(BASELINE_CONFIG [==[${_entropy_reflect_BASELINE_CONFIG}]==])
set(UPDATE_TARGET [==[${_entropy_reflect_NAME}_compat_update]==])
set(PUBLICATION_KEY [==[${_entropy_reflect_baseline}/${_entropy_reflect_NAME}]==])
set(COMPAT_KEYS [==[${_entropy_reflect_COMPAT_KEYS}]==])
include([==[${_entropy_reflect_compat_script}]==])
")
            add_custom_target(${_entropy_reflect_NAME}_compat_update
                COMMAND ${CMAKE_COMMAND} -DMODE=PUBLISH -P "${_entropy_reflect_publication}"
                DEPENDS ${_entropy_reflect_publish_outputs} ${_entropy_reflect_publish_depends}
                COMMENT "Publishing the complete ${_entropy_reflect_NAME} generated baseline"
                VERBATIM)
            add_custom_target(${_entropy_reflect_NAME}_generated_check
                COMMAND ${CMAKE_COMMAND} -DMODE=VERIFY -P "${_entropy_reflect_publication}"
                DEPENDS ${_entropy_reflect_publish_outputs} ${_entropy_reflect_publish_depends}
                COMMENT "Comparing the complete ${_entropy_reflect_NAME} generated baseline"
                VERBATIM)
        endif()

        string(MD5 _entropy_reflect_readiness_id "${target_name}|${_entropy_reflect_output_dir}")
        set(_entropy_reflect_readiness "_entropy_reflect_ready_${_entropy_reflect_readiness_id}")
        add_custom_target("${_entropy_reflect_readiness}" DEPENDS ${_entropy_reflect_all_outputs})
        add_dependencies("${target_name}" "${_entropy_reflect_readiness}")
        set_property(TARGET "${target_name}" APPEND PROPERTY _ENTROPY_REFLECT_ALL_OUTPUTS ${_entropy_reflect_all_outputs})
        set_property(TARGET "${target_name}" APPEND PROPERTY _ENTROPY_REFLECT_READINESS_TARGETS "${_entropy_reflect_readiness}")
    endif()

    set(_entropy_reflect_header_outputs "")
    set(_entropy_reflect_share_files "")
    set(_entropy_reflect_umbrella "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.h")
    # The native library compiles the owner's generated sources too (ENTROPY_REFLECT_SOURCE) and the C# wrappers.
    set(_entropy_reflect_compile_directories "${CMAKE_CURRENT_SOURCE_DIR}")

    if(TARGET "${_entropy_reflect_LIBRARY}")
        get_target_property(_entropy_reflect_library_directory "${_entropy_reflect_LIBRARY}" SOURCE_DIR)
        list(APPEND _entropy_reflect_compile_directories "${_entropy_reflect_library_directory}")
    endif()

    foreach(_entropy_reflect_output IN LISTS _entropy_reflect_set_outputs)
        if(_entropy_reflect_output MATCHES "\\.cpp$")
            list(APPEND _entropy_reflect_sources "${_entropy_reflect_output}")
            _entropy_reflect_attach_generated(DIRECTORIES ${_entropy_reflect_compile_directories} SOURCES "${_entropy_reflect_output}")
        elseif(_entropy_reflect_output MATCHES "\\.h$" AND NOT (_entropy_reflect_output STREQUAL _entropy_reflect_umbrella
                AND NOT "C" IN_LIST _entropy_reflect_languages))
            list(APPEND _entropy_reflect_header_outputs "${_entropy_reflect_output}")
        else()
            list(APPEND _entropy_reflect_share_files "${_entropy_reflect_output}")
        endif()
    endforeach()

    # Only generated share files are sources, so that a set without .cpp outputs still runs the tool
    if(_entropy_reflect_command)
        list(APPEND _entropy_reflect_sources ${_entropy_reflect_share_files})
    endif()

    if(_entropy_reflect_sources)
        target_sources(${target_name} PRIVATE ${_entropy_reflect_sources})
    endif()

    if(_entropy_reflect_header_outputs)
        get_target_property(_entropy_reflect_header_sets "${target_name}" INTERFACE_HEADER_SETS)
        if(NOT _entropy_reflect_automatic OR "HEADERS" IN_LIST _entropy_reflect_header_sets)
            target_sources(${target_name}
                PUBLIC
                    FILE_SET HEADERS
                    BASE_DIRS "${_entropy_reflect_header_base}"
                    FILES ${_entropy_reflect_header_outputs}
            )
        else()
            target_sources("${target_name}" PRIVATE ${_entropy_reflect_header_outputs})
        endif()

        if(_entropy_reflect_command)
            target_include_directories(${target_name} BEFORE PUBLIC "$<BUILD_INTERFACE:${_entropy_reflect_config_dir}>")
            set_property(TARGET ${target_name} APPEND PROPERTY _ENTROPY_REFLECT_HEADERS ${_entropy_reflect_header_outputs})
            string(MD5 _entropy_reflect_provider_key "${_entropy_reflect_output_dir}")
            set(_entropy_reflect_provider "_ENTROPY_REFLECT_PROVIDER_${_entropy_reflect_provider_key}")
            set_property(GLOBAL APPEND PROPERTY _ENTROPY_REFLECT_PROVIDERS "${_entropy_reflect_provider}")
            set_property(GLOBAL PROPERTY "${_entropy_reflect_provider}_TARGET" "${target_name}")
            set_property(GLOBAL PROPERTY "${_entropy_reflect_provider}_ROOT" "${_entropy_reflect_config_dir}")
            set_property(GLOBAL PROPERTY "${_entropy_reflect_provider}_HEADERS" "${_entropy_reflect_header_outputs}")
        endif()
    endif()

    if("${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.cpp" IN_LIST _entropy_reflect_set_outputs)
        set_property(TARGET ${target_name} APPEND PROPERTY ENTROPY_REFLECT_SOURCE "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.cpp")
    endif()

    if((_entropy_reflect_command AND NOT _entropy_reflect_description_only) OR EXISTS "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.exports.json")
        list(APPEND _entropy_reflect_share_files "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.exports.json")
    endif()

    set_property(TARGET ${target_name} APPEND PROPERTY ENTROPY_REFLECT_SHARE_FILES ${_entropy_reflect_share_files})
    foreach(_entropy_reflect_module IN LISTS _entropy_reflect_current_modules)
        get_property(_entropy_reflect_binding GLOBAL PROPERTY "_ENTROPY_REFLECT_GENERATOR_${_entropy_reflect_module}_BINDING_MODULE")
        get_property(_entropy_reflect_emitted GLOBAL PROPERTY "_ENTROPY_REFLECT_GENERATOR_${_entropy_reflect_module}_OUTPUTS")
        if(_entropy_reflect_binding OR _entropy_reflect_emitted)
            _entropy_reflect_module_templates("${_entropy_reflect_module}" "${_entropy_reflect_module_dir}" _entropy_reflect_default_templates)
            file(GLOB _entropy_reflect_module_templates CONFIGURE_DEPENDS "${_entropy_reflect_default_templates}/*.inja")
            set(_entropy_reflect_binding_outputs "")
            foreach(_entropy_reflect_template IN LISTS _entropy_reflect_module_templates)
                cmake_path(GET _entropy_reflect_template STEM LAST_ONLY _entropy_reflect_stem)
                list(APPEND _entropy_reflect_binding_outputs "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.${_entropy_reflect_stem}")
            endforeach()
            foreach(_entropy_reflect_stem IN LISTS _entropy_reflect_emitted)
                list(APPEND _entropy_reflect_binding_outputs "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.${_entropy_reflect_stem}")
            endforeach()
            list(REMOVE_DUPLICATES _entropy_reflect_binding_outputs)
            set_property(TARGET "${target_name}" PROPERTY "ENTROPY_REFLECT_GENERATOR_${_entropy_reflect_module}_OUTPUTS" "${_entropy_reflect_binding_outputs}")
            if(_entropy_reflect_command)
                set_property(TARGET "${target_name}" PROPERTY "ENTROPY_REFLECT_GENERATOR_${_entropy_reflect_module}_TARGET" "${_entropy_reflect_readiness}")
            endif()
        endif()
    endforeach()

    set(_entropy_reflect_wrapper_json "")

    if(NOT _entropy_reflect_description_only)
        set(_entropy_reflect_prune_stamp "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.prune.stamp")
        set(_entropy_reflect_prune_script "${_entropy_reflect_config_dir}/prune.cmake")
        file(GENERATE OUTPUT "${_entropy_reflect_prune_script}" CONTENT
"set(_entropy_prune_manifest [==[${_entropy_reflect_manifest}]==])
set(_entropy_prune_previous [==[${_entropy_reflect_previous_manifest}]==])
set(_entropy_prune_directory [==[${_entropy_reflect_output_dir}]==])
include([==[${CMAKE_CURRENT_FUNCTION_LIST_FILE}]==])
")

        # Outputs of a retired module, template set or seam are in no command's OUTPUT, so the build removes them
        add_custom_command(OUTPUT "${_entropy_reflect_prune_stamp}"
            COMMAND "${CMAKE_COMMAND}" -P "${_entropy_reflect_prune_script}"
            COMMAND "${CMAKE_COMMAND}" -E touch "${_entropy_reflect_prune_stamp}"
            DEPENDS "${_entropy_reflect_readiness}" "${_entropy_reflect_manifest}" "${_entropy_reflect_prune_script}"
            VERBATIM)
        string(MD5 _entropy_reflect_prune_id "${target_name}|${_entropy_reflect_output_dir}|prune")
        set(_entropy_reflect_prune_target "_entropy_reflect_prune_${_entropy_reflect_prune_id}")
        add_custom_target("${_entropy_reflect_prune_target}" DEPENDS "${_entropy_reflect_prune_stamp}")
        add_dependencies("${target_name}" "${_entropy_reflect_prune_target}")

        if(TARGET "${_entropy_reflect_NAME}_compat_update")
            add_dependencies("${_entropy_reflect_NAME}_compat_update" "${_entropy_reflect_prune_target}")
            add_dependencies("${_entropy_reflect_NAME}_generated_check" "${_entropy_reflect_prune_target}")
        endif()
    endif()

    if(_entropy_reflect_languages)
        _entropy_reflect_find_swig()
        set(_entropy_swig_interfaces "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.i")

        foreach(_entropy_swig_seam IN LISTS _entropy_reflect_seams)
            list(APPEND _entropy_swig_interfaces "${_entropy_reflect_output_dir}/${_entropy_swig_seam}.i")
        endforeach()

        list(REMOVE_DUPLICATES _entropy_swig_interfaces)
        set(_entropy_swig_managed_directory "${_entropy_reflect_output_dir}/csharp")
        set(_entropy_swig_managed_manifest "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.csharp.manifest")
        set(_entropy_swig_managed_fingerprint "${_entropy_reflect_output_dir}/${_entropy_reflect_NAME}.csharp.fingerprint")
        set(_entropy_swig_managed_script "${_entropy_reflect_config_dir}/managed.cmake")
        set(_entropy_swig_managed_sources "")
        set(_entropy_swig_managed_target "")

        # SWIG writes one managed file per class, so the managed target checks their inventory on every build.
        if("CSharp" IN_LIST _entropy_reflect_languages)
            if(NOT _entropy_reflect_LIBRARY)
                message(FATAL_ERROR "entropy_reflect: CSharp requires LIBRARY naming its native producer target")
            endif()

            foreach(_entropy_swig_seam IN LISTS _entropy_reflect_seams)
                list(APPEND _entropy_swig_managed_sources
                    "${_entropy_reflect_output_dir}/${_entropy_swig_seam}.CSharp_wrap.cxx")
            endforeach()

            string(MD5 _entropy_swig_managed_id "${target_name}|${_entropy_swig_managed_directory}|managed")
            set(_entropy_swig_managed_target "_entropy_swig_${_entropy_swig_managed_id}")
            add_custom_target("${_entropy_swig_managed_target}"
                COMMAND "${CMAKE_COMMAND}" -P "${_entropy_swig_managed_script}"
                BYPRODUCTS ${_entropy_swig_managed_sources} "${_entropy_swig_managed_manifest}"
                    "${_entropy_swig_managed_fingerprint}"
                DEPENDS "${_entropy_reflect_readiness}" ${_entropy_swig_interfaces}
                    "${_entropy_reflect_prune_stamp}" "${ENTROPY_REFLECT_SWIG_EXECUTABLE}"
                    "${_entropy_swig_managed_script}"
                VERBATIM)
            add_dependencies("${_entropy_swig_managed_target}" "${_entropy_reflect_prune_target}")
            add_dependencies("${target_name}" "${_entropy_swig_managed_target}")
            set_property(TARGET "${target_name}" APPEND PROPERTY ENTROPY_REFLECT_GENERATOR_CSharp_OUTPUTS "${_entropy_swig_managed_directory}")
            set_property(TARGET "${target_name}" APPEND PROPERTY _ENTROPY_REFLECT_DIRECTORY_OUTPUTS "${_entropy_swig_managed_directory}")
        endif()

        foreach(_entropy_swig_module IN LISTS _entropy_reflect_languages)
            string(TOLOWER "${_entropy_swig_module}" _entropy_swig_language)

            if(_entropy_swig_module STREQUAL "C")
                get_target_property(_entropy_owner_type "${target_name}" TYPE)

                if(WIN32 AND _entropy_owner_type STREQUAL "STATIC_LIBRARY")
                    # Consumers of the archive call its C functions directly. Keep
                    # SWIGEXPORT available when a consumer also builds a shared wrapper.
                    target_compile_definitions("${target_name}" INTERFACE SWIGIMPORT=extern)
                endif()

                target_include_directories("${target_name}" BEFORE PUBLIC "$<BUILD_INTERFACE:${_entropy_reflect_config_dir}>")
            endif()

            foreach(_entropy_swig_seam IN LISTS _entropy_reflect_seams)
                set(_entropy_swig_options "")
                set(_entropy_swig_outdir "${_entropy_reflect_output_dir}")
                set(_entropy_swig_depends "${_entropy_reflect_prune_stamp}")

                if(_entropy_swig_module STREQUAL "C")
                    set(_entropy_swig_source "${_entropy_reflect_output_dir}/${_entropy_swig_seam}.cpp")
                    set(_entropy_swig_header "${_entropy_reflect_output_dir}/${_entropy_swig_seam}.h")
                    set(_entropy_swig_outputs "${_entropy_swig_source}" "${_entropy_swig_header}")
                    list(APPEND _entropy_swig_options -nocxx -namespace "${_entropy_reflect_NAME}" -oh "${_entropy_swig_header}")
                    set_property(TARGET "${target_name}" APPEND PROPERTY ENTROPY_REFLECT_SOURCE "${_entropy_swig_source}")
                    target_sources("${target_name}" PRIVATE "${_entropy_swig_source}")
                    _entropy_reflect_attach_generated(DIRECTORIES ${_entropy_reflect_compile_directories} SOURCES "${_entropy_swig_source}")
                    target_sources("${target_name}" PUBLIC FILE_SET HEADERS BASE_DIRS "${_entropy_reflect_config_dir}" FILES "${_entropy_swig_header}")
                    set_property(TARGET "${target_name}" APPEND PROPERTY ENTROPY_REFLECT_GENERATOR_C_OUTPUTS ${_entropy_swig_outputs})
                elseif(_entropy_swig_module STREQUAL "CSharp")
                    set(_entropy_swig_source "${_entropy_reflect_output_dir}/${_entropy_swig_seam}.CSharp_wrap.cxx")
                    _entropy_reflect_attach_generated(DIRECTORIES ${_entropy_reflect_compile_directories} SOURCES "${_entropy_swig_source}")
                else()
                    set(_entropy_swig_source "${_entropy_reflect_output_dir}/${_entropy_swig_seam}.${_entropy_swig_module}_wrap.cxx")
                    set(_entropy_swig_managed "${_entropy_reflect_output_dir}/${_entropy_swig_seam}.py")
                    set(_entropy_swig_outputs "${_entropy_swig_source}" "${_entropy_swig_managed}")
                    list(APPEND _entropy_swig_options -directors -doxygen -threads)
                    # The deferred finalizer creates the Python extension targets in the top-level directory.
                    _entropy_reflect_attach_generated(DIRECTORIES "${CMAKE_SOURCE_DIR}" SOURCES "${_entropy_swig_source}")
                    set_property(TARGET "${target_name}" APPEND PROPERTY "ENTROPY_REFLECT_GENERATOR_${_entropy_swig_module}_OUTPUTS" "${_entropy_swig_managed}")
                    set_property(TARGET "${target_name}" APPEND PROPERTY ENTROPY_REFLECT_SHARE_FILES "${_entropy_swig_managed}")
                endif()

                if(_entropy_swig_module STREQUAL "CSharp")
                    set(_entropy_swig_target "${_entropy_swig_managed_target}")
                else()
                    add_custom_command(OUTPUT ${_entropy_swig_outputs}
                        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_entropy_reflect_output_dir}"
                        COMMAND "${CMAKE_COMMAND}" -E env "SWIG_LIB=${_entropy_swig_lib}"
                            "${ENTROPY_REFLECT_SWIG_EXECUTABLE}" -c++ -Werror "-${_entropy_swig_language}"
                            -outdir "${_entropy_swig_outdir}" -o "${_entropy_swig_source}"
                            ${_entropy_swig_options} "${_entropy_swig_seam}.i"
                        WORKING_DIRECTORY "${_entropy_reflect_output_dir}"
                        DEPENDS "${_entropy_reflect_readiness}" ${_entropy_swig_interfaces} ${_entropy_swig_depends}
                            "${ENTROPY_REFLECT_SWIG_EXECUTABLE}"
                        VERBATIM COMMAND_EXPAND_LISTS)
                    string(MD5 _entropy_swig_id "${target_name}|${_entropy_reflect_output_dir}/${_entropy_swig_seam}.i|${_entropy_swig_module}")
                    set(_entropy_swig_target "_entropy_swig_${_entropy_swig_id}")
                    add_custom_target("${_entropy_swig_target}" DEPENDS ${_entropy_swig_outputs})
                    add_dependencies("${target_name}" "${_entropy_swig_target}")
                    add_dependencies("${_entropy_swig_target}" "${_entropy_reflect_prune_target}")
                endif()

                set_property(TARGET "${target_name}" APPEND PROPERTY "ENTROPY_REFLECT_GENERATOR_${_entropy_swig_module}_WRAPPER_SOURCE" "${_entropy_swig_source}")
                set_property(TARGET "${target_name}" APPEND PROPERTY "ENTROPY_REFLECT_GENERATOR_${_entropy_swig_module}_WRAPPER_DIRECTORY" "${_entropy_reflect_output_dir}")
                set_property(TARGET "${target_name}" APPEND PROPERTY "ENTROPY_REFLECT_GENERATOR_${_entropy_swig_module}_WRAPPER_TARGET" "${_entropy_swig_target}")

                if(NOT _entropy_swig_module STREQUAL "C")
                    _entropy_reflect_json_string(_entropy_swig_language_text "${_entropy_swig_module}")
                    _entropy_reflect_json_string(_entropy_swig_seam_text "${_entropy_swig_seam}")
                    _entropy_reflect_json_string(_entropy_swig_source_text "${_entropy_swig_source}")
                    _entropy_reflect_json_string(_entropy_swig_library_text "${_entropy_reflect_LIBRARY}")
                    _entropy_reflect_json_string(_entropy_swig_target_text "${_entropy_swig_target}")

                    if(NOT _entropy_reflect_wrapper_json STREQUAL "")
                        string(APPEND _entropy_reflect_wrapper_json ", ")
                    endif()

                    string(APPEND _entropy_reflect_wrapper_json "{\"language\": ${_entropy_swig_language_text}, \"seam\": ${_entropy_swig_seam_text}, "
                        "\"source\": ${_entropy_swig_source_text}, \"library\": ${_entropy_swig_library_text}, \"target\": ${_entropy_swig_target_text}}")
                endif()
            endforeach()
        endforeach()

        if("CSharp" IN_LIST _entropy_reflect_languages)
            set(_entropy_swig_managed_content
"set(DIRECTORY [==[${_entropy_swig_managed_directory}]==])
set(MANIFEST [==[${_entropy_swig_managed_manifest}]==])
set(FINGERPRINT [==[${_entropy_swig_managed_fingerprint}]==])
set(OUTPUT_DIR [==[${_entropy_reflect_output_dir}]==])
set(SWIG_EXECUTABLE [==[${ENTROPY_REFLECT_SWIG_EXECUTABLE}]==])
set(SWIG_LIB [==[${_entropy_swig_lib}]==])
set(MODULE [==[${_entropy_reflect_NAME}]==])
set(LIBRARY [==[${_entropy_reflect_LIBRARY}]==])
set(INTERFACES [==[${_entropy_swig_interfaces}]==])
set(SEAMS [==[${_entropy_reflect_seams}]==])
set(WRAPPERS [==[${_entropy_swig_managed_sources}]==])
")
            string(APPEND _entropy_swig_managed_content [=[
set(signature "${MODULE}|${LIBRARY}|${SWIG_LIB}")
file(SHA256 "${CMAKE_CURRENT_LIST_FILE}" script_hash)
string(APPEND signature "|${script_hash}")

foreach(input IN LISTS INTERFACES SWIG_EXECUTABLE)
    if(NOT EXISTS "${input}")
        message(FATAL_ERROR "entropy-reflect: missing C# SWIG input '${input}'")
    endif()

    file(SHA256 "${input}" input_hash)
    string(APPEND signature "|${input}|${input_hash}")
endforeach()

string(SHA256 current_fingerprint "${signature}")
file(GLOB listed LIST_DIRECTORIES false RELATIVE "${DIRECTORY}" "${DIRECTORY}/*.cs")
list(SORT listed)
set(regenerate false)

if(NOT EXISTS "${MANIFEST}" OR NOT EXISTS "${FINGERPRINT}")
    set(regenerate true)
else()
    file(READ "${MANIFEST}" recorded)
    file(READ "${FINGERPRINT}" previous_fingerprint)

    if(NOT recorded STREQUAL "${listed}" OR NOT previous_fingerprint STREQUAL current_fingerprint)
        set(regenerate true)
    endif()
endif()

foreach(wrapper IN LISTS WRAPPERS)
    if(NOT EXISTS "${wrapper}")
        set(regenerate true)
    endif()
endforeach()

if(NOT regenerate)
    return()
endif()

file(REMOVE "${MANIFEST}" "${FINGERPRINT}")
file(REMOVE_RECURSE "${DIRECTORY}")
file(MAKE_DIRECTORY "${DIRECTORY}")

foreach(seam IN LISTS SEAMS)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env "SWIG_LIB=${SWIG_LIB}"
        "${SWIG_EXECUTABLE}" -c++ -Werror -csharp -outdir "${DIRECTORY}"
        -o "${OUTPUT_DIR}/${seam}.CSharp_wrap.cxx" -directors -doxygen
        -DSWIG_CSHARP_NO_EXCEPTION_HELPER -namespace "${MODULE}" -dllimport "${LIBRARY}" "${seam}.i"
        WORKING_DIRECTORY "${OUTPUT_DIR}" RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)

    if(NOT "${result}" STREQUAL "0")
        message(FATAL_ERROR "entropy-reflect: C# SWIG failed for '${seam}' (${result})\n${output}\n${error}")
    endif()
endforeach()

file(GLOB listed LIST_DIRECTORIES false RELATIVE "${DIRECTORY}" "${DIRECTORY}/*.cs")
list(SORT listed)

if(NOT listed)
    message(FATAL_ERROR "entropy-reflect: SWIG wrote no managed files to '${DIRECTORY}'")
endif()

file(WRITE "${MANIFEST}" "${listed}")
file(WRITE "${FINGERPRINT}" "${current_fingerprint}")
]=])
            file(GENERATE OUTPUT "${_entropy_swig_managed_script}" CONTENT "${_entropy_swig_managed_content}")
        endif()
    endif()

    if(NOT _entropy_reflect_description_only)
        set(_entropy_reflect_tool_names "${_entropy_reflect_NAME}.d")

        foreach(_entropy_reflect_output IN LISTS _entropy_reflect_all_outputs)
            cmake_path(GET _entropy_reflect_output FILENAME _entropy_reflect_output_name)
            list(APPEND _entropy_reflect_tool_names "${_entropy_reflect_output_name}")
        endforeach()

        list(REMOVE_DUPLICATES _entropy_reflect_tool_names)
        _entropy_reflect_json_array(_entropy_reflect_tool_json ${_entropy_reflect_tool_names})
        set(_entropy_reflect_seam_json "")

        foreach(_entropy_reflect_seam IN LISTS _entropy_reflect_seams)
            _entropy_reflect_json_string(_entropy_reflect_seam_text "${_entropy_reflect_seam}")
            _entropy_reflect_json_array(_entropy_reflect_seam_header_json ${_entropy_reflect_seam_headers_${_entropy_reflect_seam}})

            if(NOT _entropy_reflect_seam_json STREQUAL "")
                string(APPEND _entropy_reflect_seam_json ", ")
            endif()

            string(APPEND _entropy_reflect_seam_json "{\"name\": ${_entropy_reflect_seam_text}, \"headers\": ${_entropy_reflect_seam_header_json}}")
        endforeach()

        set(_entropy_reflect_split false)
        list(LENGTH _entropy_reflect_seams _entropy_reflect_seam_count)

        if(_entropy_reflect_seam_count GREATER 1)
            set(_entropy_reflect_split true)
        endif()

        _entropy_reflect_json_string(_entropy_reflect_name_text "${_entropy_reflect_NAME}")
        set(_entropy_reflect_manifest_json "{\"format_version\": 1, \"name\": ${_entropy_reflect_name_text}, \"split\": ${_entropy_reflect_split}, ")
        string(APPEND _entropy_reflect_manifest_json "\"seams\": [${_entropy_reflect_seam_json}], \"tool\": ${_entropy_reflect_tool_json}, "
            "\"hosts\": {${_entropy_reflect_host_json}}, \"wrappers\": [${_entropy_reflect_wrapper_json}]}")
        file(GENERATE OUTPUT "${_entropy_reflect_manifest}" CONTENT "${_entropy_reflect_manifest_json}\n")

        # Configure-time readers take the owner's manifest from this property; it holds one unit with wrappers.
        get_target_property(_entropy_reflect_owner_manifest "${target_name}" _ENTROPY_REFLECT_MANIFEST)

        if(NOT _entropy_reflect_owner_manifest)
            set_property(TARGET "${target_name}" PROPERTY _ENTROPY_REFLECT_MANIFEST "${_entropy_reflect_manifest_json}")
            set_property(GLOBAL APPEND PROPERTY _ENTROPY_REFLECT_MANIFEST_OWNERS "${target_name}")
        elseif(NOT _entropy_reflect_wrapper_json STREQUAL "")
            string(JSON _entropy_reflect_owner_wrappers LENGTH "${_entropy_reflect_owner_manifest}" wrappers)

            if(_entropy_reflect_owner_wrappers GREATER 0)
                string(JSON _entropy_reflect_owner_unit GET "${_entropy_reflect_owner_manifest}" name)
                message(FATAL_ERROR "entropy_reflect: '${target_name}' already owns host wrappers of unit '${_entropy_reflect_owner_unit}'; unit '${_entropy_reflect_NAME}' needs its own owner target for C# or Python")
            endif()

            set_property(TARGET "${target_name}" PROPERTY _ENTROPY_REFLECT_MANIFEST "${_entropy_reflect_manifest_json}")
        endif()

        set(_entropy_reflect_bindings_targets "${target_name}")

        if(_entropy_reflect_LIBRARY)
            list(APPEND _entropy_reflect_bindings_targets "${_entropy_reflect_LIBRARY}")
        endif()

        add_test(NAME "${_entropy_reflect_NAME}.BindingsBuild"
            COMMAND "${CMAKE_COMMAND}" --build "${CMAKE_BINARY_DIR}" --config "$<CONFIG>" --target ${_entropy_reflect_bindings_targets})
        set_tests_properties("${_entropy_reflect_NAME}.BindingsBuild" PROPERTIES
            FIXTURES_SETUP "${_entropy_reflect_NAME}_bindings" RESOURCE_LOCK entropy_reflect_bindings_build)

        if(_entropy_reflect_baseline)
            add_test(NAME "${_entropy_reflect_NAME}.GeneratedCheck"
                COMMAND "${CMAKE_COMMAND}" --build "${CMAKE_BINARY_DIR}" --config "$<CONFIG>" --target "${_entropy_reflect_NAME}_generated_check")
            set_tests_properties("${_entropy_reflect_NAME}.GeneratedCheck" PROPERTIES
                FIXTURES_REQUIRED "${_entropy_reflect_NAME}_bindings" RESOURCE_LOCK entropy_reflect_bindings_build)
        endif()
    endif()
endfunction()
