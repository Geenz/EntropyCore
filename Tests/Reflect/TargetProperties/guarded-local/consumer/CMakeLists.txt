add_library(GuardedLocal STATIC "${CMAKE_SOURCE_DIR}/Empty.cpp")
target_compile_features(GuardedLocal PRIVATE cxx_std_23)
target_link_libraries(GuardedLocal PRIVATE LocalGuardedAlias)
set_target_properties(GuardedLocal PROPERTIES ENTROPY_REFLECT ON
    ENTROPY_REFLECT_NAME guarded_local
    ENTROPY_REFLECT_GUARDED_INCLUDES ON
    ENTROPY_REFLECT_HEADERS "${CMAKE_SOURCE_DIR}/owner/Api.h;${provider_header}")
if(NOT GUARDED_PROVIDER_MISSING_EDGE)
    add_dependencies(GuardedLocal GuardedProvider)
endif()

add_library(GuardedScopedPlain STATIC "${CMAKE_SOURCE_DIR}/Empty.cpp")
target_compile_features(GuardedScopedPlain PRIVATE cxx_std_23)
target_link_libraries(GuardedScopedPlain PRIVATE Local::PlainProviderIncludes)
set_target_properties(GuardedScopedPlain PROPERTIES ENTROPY_REFLECT ON
    ENTROPY_REFLECT_NAME guarded_scoped_plain
    ENTROPY_REFLECT_HEADERS "${CMAKE_SOURCE_DIR}/owner/Api.h;${provider_header}")
