add_library(Local::GuardedProviderIncludes INTERFACE IMPORTED)
set_target_properties(Local::GuardedProviderIncludes PROPERTIES INTERFACE_INCLUDE_DIRECTORIES
    "$<$<COMPILE_LANGUAGE:CXX>:$<TARGET_PROPERTY:GuardedProvider,INTERFACE_INCLUDE_DIRECTORIES>>")
add_library(LocalGuardedAlias ALIAS Local::GuardedProviderIncludes)
add_library(Local::PlainProviderIncludes INTERFACE IMPORTED)
set_target_properties(Local::PlainProviderIncludes PROPERTIES INTERFACE_INCLUDE_DIRECTORIES
    "$<TARGET_PROPERTY:GuardedProvider,INTERFACE_INCLUDE_DIRECTORIES>")
add_subdirectory(consumer)
