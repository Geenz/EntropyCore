# Fails when a file under PATHS holds a banned name, NAMES or else the project's; STD_LITERALS rejects "std::" literals, FOREIGN_INCLUDES clang/llvm includes
# usage: cmake -DPATHS=<path>[|<path>...] [-DOPTIONAL_PATHS=<path>[|...]] [-DNAMES=<name>[|...]] [-DSTD_LITERALS=ON] [-DFOREIGN_INCLUDES=ON] [-DPUBLIC_INCLUDES=<EntropyReflect/header.h>[|...]] [-DALLOWED=<exact text>[|...]] [-DTOOL_RESOURCE_MACROS=ENTROPY_CSHARP_TEMPLATE_DIR] -P CheckProjectNames.cmake
if(NOT PATHS)
    message(FATAL_ERROR "CheckProjectNames: PATHS is required")
endif()

set(_entropy_newline "\n")
set(_entropy_banned_names "Entropy" "ENTROPY" "entropy::")

if(NAMES)
    string(REPLACE "|" ";" _entropy_banned_names "${NAMES}")
endif()

set(_entropy_foreign_include "(^|${_entropy_newline})[ \t]*#[ \t]*include[ \t]*[<\"](clang|llvm)/")

# Comments and literals in source order, so a quote in a comment or a comment marker in a literal cannot mislead the scan
set(_entropy_line_comment "//[^${_entropy_newline}]*")
set(_entropy_block_comment "/[*]([^*]|[*]+[^*/])*[*]+/")
set(_entropy_string_literal [=["([^"\]|\\.)*"]=])
set(_entropy_character_literal [=['([^'\]|\\.)*']=])
set(_entropy_tokens "${_entropy_line_comment}|${_entropy_block_comment}|${_entropy_string_literal}|${_entropy_character_literal}")

# Sets out_variable to every regular file under path, or to path itself when it is a file
function(entropy_collect_files path out_variable)
    if(IS_DIRECTORY "${path}")
        file(GLOB_RECURSE _entropy_found LIST_DIRECTORIES false "${path}/*")
        list(SORT _entropy_found)
    else()
        set(_entropy_found "${path}")
    endif()

    # Dependency paths and saved compiler facts are inputs/provenance, not generated API
    # identifiers. Descriptions deliberately preserve qualified annotation identities.
    list(FILTER _entropy_found EXCLUDE REGEX "([.]d|[.]description[.]json)$")

    set(${out_variable} "${_entropy_found}" PARENT_SCOPE)
endfunction()

# Exempts exact input-vocabulary operations within one method, leaving all other
# literals in that method subject to the same generated-name policy.
function(entropy_exempt_source_operations text signature out_variable)
    string(FIND "${text}" "${signature}" _entropy_method_begin)
    if(_entropy_method_begin EQUAL -1)
        set(${out_variable} "${text}" PARENT_SCOPE)
        return()
    endif()
    string(SUBSTRING "${text}" ${_entropy_method_begin} -1 _entropy_method_tail)
    string(FIND "${_entropy_method_tail}" "${_entropy_newline}}${_entropy_newline}" _entropy_method_end)
    if(_entropy_method_end EQUAL -1)
        set(${out_variable} "${text}" PARENT_SCOPE)
        return()
    endif()
    math(EXPR _entropy_method_length "${_entropy_method_end} + 3")
    string(SUBSTRING "${_entropy_method_tail}" 0 ${_entropy_method_length} _entropy_method_body)
    string(SUBSTRING "${_entropy_method_tail}" ${_entropy_method_length} -1 _entropy_method_after)
    string(SUBSTRING "${text}" 0 ${_entropy_method_begin} _entropy_method_before)
    foreach(_entropy_operation IN LISTS ARGN)
        string(REPLACE "${_entropy_operation}" "source_vocabulary_operation" _entropy_method_body "${_entropy_method_body}")
    endforeach()
    set(${out_variable} "${_entropy_method_before}${_entropy_method_body}${_entropy_method_after}" PARENT_SCOPE)
endfunction()

string(REPLACE "|" ";" _entropy_paths "${PATHS}")

foreach(_entropy_path IN LISTS _entropy_paths)
    if(NOT EXISTS "${_entropy_path}")
        message(FATAL_ERROR "CheckProjectNames: '${_entropy_path}' does not exist")
    endif()
endforeach()

string(REPLACE "|" ";" _entropy_optional_paths "${OPTIONAL_PATHS}")

foreach(_entropy_path IN LISTS _entropy_optional_paths)
    if(EXISTS "${_entropy_path}")
        list(APPEND _entropy_paths "${_entropy_path}")
    endif()
endforeach()

set(_entropy_files "")

foreach(_entropy_path IN LISTS _entropy_paths)
    entropy_collect_files("${_entropy_path}" _entropy_found)
    list(APPEND _entropy_files ${_entropy_found})
endforeach()

list(LENGTH _entropy_files _entropy_file_total)
set(_entropy_literal_total 0)

foreach(_entropy_file IN LISTS _entropy_files)
    file(READ "${_entropy_file}" _entropy_text)
    string(REPLACE "\r\n" "\n" _entropy_text "${_entropy_text}")

    # Downstream modules may depend on qualified public generator interfaces. Restrict
    # exemptions to explicit include directives, so emitted strings retain the same policy.
    set(_entropy_name_text "${_entropy_text}")
    if(_entropy_file MATCHES "[.]bound[.]json$")
        string(JSON _entropy_views_type ERROR_VARIABLE _entropy_views_error TYPE "${_entropy_name_text}" views)
        string(JSON _entropy_products_type ERROR_VARIABLE _entropy_products_error TYPE "${_entropy_name_text}" products)
        if(NOT _entropy_views_error AND NOT _entropy_products_error AND
           _entropy_views_type STREQUAL "OBJECT" AND _entropy_products_type STREQUAL "OBJECT")
            # Completed products preserve compiler and annotation identities. The
            # same envelope's views contain the generated API checked by this policy.
            string(JSON _entropy_name_text REMOVE "${_entropy_name_text}" products)
        endif()
    endif()
    # Canonical annotation identities are shared input vocabulary, never emitted
    # runtime types. Keep these exemptions narrower than a namespace-wide allowlist.
    if(BUILTIN_ANNOTATIONS)
        if(_entropy_file MATCHES "[/\\]bind[/\\]Annotations[.]cpp$")
            entropy_exempt_source_operations("${_entropy_name_text}" "Annotations::Annotations(const Facts&" _entropy_name_text
                [=[marker == "entropy::class"]=]
                [=[marker == "entropy::field"]=]
                [=[marker == "entropy::function"]=])
            entropy_exempt_source_operations("${_entropy_name_text}" "bool Annotations::isDefinitionVehicle(" _entropy_name_text
                [=[name == "entropy::annotation"]=])
            entropy_exempt_source_operations("${_entropy_name_text}" "void Annotations::readDefinitions(" _entropy_name_text
                [=[owner->value("qualified", std::string()) != "EntropyEngine::Core::ReflectPurpose"]=]
                [=[owner->value("qualified", std::string()) != "EntropyEngine::Core::ReflectUseSite"]=])
        elseif(_entropy_file MATCHES "[/\\]bind[/\\]Description[.]cpp$")
            entropy_exempt_source_operations("${_entropy_name_text}" "bool Description::isSelectedField(" _entropy_name_text
                [=[hasMarker(record, "entropy::class")]=]
                [=[hasMarker(field, "entropy::field")]=])
        elseif(_entropy_file MATCHES "[/\\]modules[/\\]Reflect[/\\]ReflectLanguageModule[.]cpp$")
            entropy_exempt_source_operations("${_entropy_name_text}" "void ReflectLanguageModule::complete(" _entropy_name_text
                [=[source.hasMarker(*entry, "entropy::class")]=]
                [=[source.hasMarker(declaration, "entropy::class")]=]
                [=[source.hasMarker(field.json(), "entropy::field")]=])
        elseif(_entropy_file MATCHES "[/\\]Drawing[.]h$")
            foreach(_declaration IN ITEMS "namespace EntropyEngine::Core {"
                "using enum EntropyEngine::Core::ReflectPurpose;" "// namespace EntropyEngine::Core")
                string(REPLACE "${_declaration}" "" _entropy_name_text "${_entropy_name_text}")
            endforeach()
        endif()
    endif()
    string(REPLACE "|" ";" _entropy_public_includes "${PUBLIC_INCLUDES}")
    foreach(_entropy_include IN LISTS _entropy_public_includes)
        if(NOT _entropy_include MATCHES "^EntropyReflect/[A-Za-z0-9_]+[.]h$")
            message(FATAL_ERROR "CheckProjectNames: unsupported public include exemption '${_entropy_include}'")
        endif()
        string(REPLACE "." "[.]" _entropy_include_regex "${_entropy_include}")
        string(REGEX REPLACE
            "(^|${_entropy_newline})[ \t]*#[ \t]*include[ \t]*<${_entropy_include_regex}>[ \t]*(${_entropy_newline}|$)"
            "\\1\\2" _entropy_name_text "${_entropy_name_text}")
    endforeach()
    string(REPLACE "|" ";" _entropy_allowed_texts "${ALLOWED}")
    foreach(_entropy_allowed_text IN LISTS _entropy_allowed_texts)
        string(REPLACE "${_entropy_allowed_text}" "" _entropy_name_text "${_entropy_name_text}")
    endforeach()
    if(TOOL_RESOURCE_MACROS)
        if(NOT TOOL_RESOURCE_MACROS STREQUAL "ENTROPY_CSHARP_TEMPLATE_DIR")
            message(FATAL_ERROR "CheckProjectNames: unsupported tool resource macro exemption")
        endif()
        if(_entropy_file MATCHES "[/\\]CSharpLanguageModule[.]cpp$")
            string(REGEX REPLACE
                "(^|${_entropy_newline})[ \t]*_templateDirectory[ \t]*=[ \t]*ENTROPY_CSHARP_TEMPLATE_DIR;[ \t]*(${_entropy_newline}|$)"
                "\\1\\2" _entropy_name_text "${_entropy_name_text}")
        endif()
    endif()

    foreach(_entropy_name IN LISTS _entropy_banned_names)
        string(FIND "${_entropy_name_text}" "${_entropy_name}" _entropy_position)

        if(NOT _entropy_position EQUAL -1)
            string(SUBSTRING "${_entropy_name_text}" 0 ${_entropy_position} _entropy_before)
            string(REGEX MATCHALL "${_entropy_newline}" _entropy_newlines "${_entropy_before}")
            list(LENGTH _entropy_newlines _entropy_line)
            math(EXPR _entropy_line "${_entropy_line} + 1")
            message(SEND_ERROR "${_entropy_file}:${_entropy_line}: holds '${_entropy_name}'")
        endif()
    endforeach()

    if(NOT _entropy_file MATCHES "[.](h|hpp|cpp)$")
        continue()
    endif()

    # The existing C nothrow-fragment check uses the shared library's Clang lexer.
    # Admit only its three dependencies here; other modules and headers stay barred.
    set(_entropy_foreign_text "${_entropy_text}")
    if(_entropy_file MATCHES "[/\\]modules[/\\]C[/\\]CView[.]cpp$")
        foreach(_entropy_include IN ITEMS clang/Basic/LangOptions.h clang/Lex/Lexer.h llvm/TargetParser/Triple.h)
            string(REPLACE "." "[.]" _entropy_include_regex "${_entropy_include}")
            string(REGEX REPLACE
                "(^|${_entropy_newline})[ \t]*#[ \t]*include[ \t]*<${_entropy_include_regex}>[ \t]*(${_entropy_newline}|$)"
                "\\1\\2" _entropy_foreign_text "${_entropy_foreign_text}")
        endforeach()
    endif()
    if(FOREIGN_INCLUDES AND _entropy_foreign_text MATCHES "${_entropy_foreign_include}")
        message(SEND_ERROR "${_entropy_file} includes a clang or llvm header")
    endif()

    if(NOT STD_LITERALS)
        continue()
    endif()

    if(_entropy_text MATCHES "(^|[^A-Za-z0-9_])(u8|u|U|L)?R\"")
        message(SEND_ERROR "${_entropy_file} holds a raw string literal, which this check cannot read")
        continue()
    endif()

    # Canonical standard-library names register source declaration IDs once.
    # The existing span extent check reads source-shape facts directly; it does
    # not select a lowering by name. Neither allowance covers emitted strings.
    if(_entropy_file MATCHES "[/\\]modules[/\\]C[/\\]Resolver[.]cpp$")
        entropy_exempt_source_operations("${_entropy_text}" "Resolver::Resolver(" _entropy_text
            [=[declaration.qualifiedName() == "std::error_code"]=]
            [=[declaration.qualifiedName() == "std::function"]=]
            [=[{"std::chrono::duration", TimeRole::Duration}]=]
            [=[{"std::chrono::time_point", TimeRole::TimePoint}]=]
            [=[{"std::ratio", TimeRole::Ratio}]=]
            [=[{"std::chrono::system_clock", TimeRole::SystemClock}]=]
            [=[{"std::chrono::steady_clock", TimeRole::SteadyClock}]=])
        entropy_exempt_source_operations("${_entropy_text}" "void Resolver::completeNativeUse(" _entropy_text
            [=[core.value("qualified", std::string()) == "std::span"]=])
    endif()

    # Semicolons and brackets would split or group the matches when they are handled as a list
    string(REPLACE ";" "<semicolon>" _entropy_text "${_entropy_text}")
    string(REPLACE "[" "<left-bracket>" _entropy_text "${_entropy_text}")
    string(REPLACE "]" "<right-bracket>" _entropy_text "${_entropy_text}")
    string(REGEX MATCHALL "${_entropy_tokens}" _entropy_matches "${_entropy_text}")

    foreach(_entropy_token IN LISTS _entropy_matches)
        string(SUBSTRING "${_entropy_token}" 0 1 _entropy_first)

        if(NOT _entropy_first STREQUAL "\"")
            continue()
        endif()

        math(EXPR _entropy_literal_total "${_entropy_literal_total} + 1")

        if(_entropy_token MATCHES "std::")
            message(SEND_ERROR "${_entropy_file} holds a string literal containing std::: ${_entropy_token}")
        endif()
    endforeach()
endforeach()

# A scan that read nothing would pass for any source
if(_entropy_file_total EQUAL 0)
    message(SEND_ERROR "CheckProjectNames: no file was found under ${PATHS}, so the scan is broken")
endif()

if(STD_LITERALS AND _entropy_literal_total EQUAL 0)
    message(SEND_ERROR "CheckProjectNames: no string literal was found in the scanned sources, so the scan is broken")
endif()
