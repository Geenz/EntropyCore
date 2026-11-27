# Checks that annotation selection reaches a variable template's underlying declaration.
# usage: cmake -DACTUAL=<generated description> -P CheckVariableTemplate.cmake
if(NOT EXISTS "${ACTUAL}")
    message(FATAL_ERROR "CheckVariableTemplate: description '${ACTUAL}' does not exist")
endif()

file(READ "${ACTUAL}" _entropy_description)
string(JSON _entropy_count LENGTH "${_entropy_description}" declarations)

if(NOT _entropy_count EQUAL 1)
    message(FATAL_ERROR "expected only the selected variable template, got ${_entropy_count} declarations")
endif()

string(JSON _entropy_declaration GET "${_entropy_description}" declarations 0)
string(JSON _entropy_id GET "${_entropy_declaration}" id)
string(JSON _entropy_kind GET "${_entropy_declaration}" kind)
string(JSON _entropy_level GET "${_entropy_declaration}" described)
string(JSON _entropy_selected_count LENGTH "${_entropy_declaration}" selected_by)
string(JSON _entropy_annotation_count LENGTH "${_entropy_declaration}" annotations)

if(NOT _entropy_id STREQUAL "variable:sample::selectedValue" OR NOT _entropy_kind STREQUAL "variable" OR
   NOT _entropy_level STREQUAL "full" OR NOT _entropy_selected_count EQUAL 1 OR
   NOT _entropy_annotation_count EQUAL 1)
    message(FATAL_ERROR "the selected variable template is missing its full declaration or annotation")
endif()

string(JSON _entropy_selector GET "${_entropy_declaration}" selected_by 0)
string(JSON _entropy_annotation GET "${_entropy_declaration}" annotations 0 name)
string(JSON _entropy_value GET "${_entropy_declaration}" value value value)

if(NOT _entropy_selector STREQUAL "sample::api" OR NOT _entropy_annotation STREQUAL "sample::api" OR
   NOT _entropy_value STREQUAL "7")
    message(FATAL_ERROR "the selected variable template has incorrect annotation or initializer metadata")
endif()
