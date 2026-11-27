# No string literal in the Describer sources may hold std:: or the project name, except the tool's own name
# usage: cmake -DSOURCE_DIR=<tools/entropy-reflect> -P CheckDescriberNames.cmake
if(NOT SOURCE_DIR)
    message(FATAL_ERROR "CheckDescriberNames: SOURCE_DIR is required")
endif()

set(_entropy_tool_name "\"entropy-reflect\"")
set(_entropy_newline "\n")
set(_entropy_literal_total 0)

# Comments and literals in source order, so a quote in a comment or a comment marker in a literal cannot mislead the scan
set(_entropy_line_comment "//[^${_entropy_newline}]*")
set(_entropy_block_comment "/[*]([^*]|[*]+[^*/])*[*]+/")
set(_entropy_string_literal [=["([^"\]|\\.)*"]=])
set(_entropy_character_literal [=['([^'\]|\\.)*']=])
set(_entropy_tokens "${_entropy_line_comment}|${_entropy_block_comment}|${_entropy_string_literal}|${_entropy_character_literal}")

foreach(_entropy_source IN ITEMS Describer.h Describer.cpp)
    if(NOT EXISTS "${SOURCE_DIR}/${_entropy_source}")
        message(SEND_ERROR "${SOURCE_DIR}/${_entropy_source} does not exist")
        continue()
    endif()

    file(READ "${SOURCE_DIR}/${_entropy_source}" _entropy_text)

    if(_entropy_text MATCHES "(^|[^A-Za-z0-9_])(u8|u|U|L)?R\"")
        message(SEND_ERROR "${_entropy_source} holds a raw string literal, which this check cannot read")
        continue()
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
        string(TOLOWER "${_entropy_token}" _entropy_lowercase)

        if(_entropy_token MATCHES "std::" OR _entropy_token MATCHES "Entropy")
            message(SEND_ERROR "${_entropy_source} holds a string literal naming a std or Entropy type: ${_entropy_token}")
        elseif(_entropy_lowercase MATCHES "entropy" AND NOT _entropy_token STREQUAL _entropy_tool_name)
            message(SEND_ERROR "${_entropy_source} holds a string literal naming the project: ${_entropy_token}")
        endif()
    endforeach()
endforeach()

# A scan that read no literal would pass for any source
if(_entropy_literal_total EQUAL 0)
    message(SEND_ERROR "the Describer sources were scanned but no string literal was found, so the scan is broken")
endif()
