# Release 1.3.2, pinned to the commit behind its tag. The overlay replaces
# dependency discovery and packaging; all libraries are supplied by vcpkg.
# Source compatibility fixes qualify fmt calls, use its public argument store,
# and remove an obsolete MSVC inherited-constructor workaround.
vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO jinja2cpp/Jinja2Cpp
    REF e97a54e51336938470eacb4ce261bde903e22e54
    SHA512 a8b7aee9a1bc4dddf9f0f01d516abe2e7fec7489aea1f2e303124159cd7b262d73101bd8430fd42681fb821626961cc25dfcf39ab5dfc87a8525d103b3607ce5
    PATCHES
        packaging.patch
        source-compatibility.patch
)

file(COPY_FILE "${CMAKE_CURRENT_LIST_DIR}/dependencies.cmake"
    "${SOURCE_PATH}/thirdparty/thirdparty-external.cmake")
file(COPY_FILE "${CMAKE_CURRENT_LIST_DIR}/jinja2cpp-config.cmake.in"
    "${SOURCE_PATH}/cmake/public/jinja2cpp-config.cmake.in")

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DJINJA2CPP_DEPS_MODE=external
        -DJINJA2CPP_WITH_JSON_BINDINGS=nlohmann
        -DJINJA2CPP_USE_REGEX=boost
        -DJINJA2CPP_BUILD_TESTS=OFF
        -DJINJA2CPP_INSTALL=ON
        -DJINJA2CPP_STRICT_WARNINGS=OFF
        -DJINJA2CPP_CXX_STANDARD=20
        -DJINJA2CPP_PIC=ON
        -DFETCHCONTENT_FULLY_DISCONNECTED=ON
)

vcpkg_cmake_install()
vcpkg_cmake_config_fixup(CONFIG_PATH lib/jinja2cpp)
vcpkg_copy_pdbs()

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include" "${CURRENT_PACKAGES_DIR}/debug/share")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
file(INSTALL "${CMAKE_CURRENT_LIST_DIR}/usage" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}")
