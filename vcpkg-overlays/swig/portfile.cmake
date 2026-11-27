set(VCPKG_POLICY_EMPTY_INCLUDE_FOLDER enabled)
set(VCPKG_BUILD_TYPE release)

if(VCPKG_TARGET_IS_WINDOWS)
    set(release "swigwin-${VERSION}")
    set(filename "${release}.zip")
    set(directory "swigwin")
    set(digest 377025c81b8c5d9fded946663370dd1ccb30b86cdce2df2cce1129ebfdc8b2b151cc4a685e13b5f8ab052f455c48134f47a21f997843bd867c6f14ebffc9df30)
else()
    set(release "swig-${VERSION}")
    set(filename "${release}.tar.gz")
    set(directory "swig")
    set(digest bf89652ddcfac38e42a52224ff79c5717e973779d174b822a03ad48866303779cadf9d5181bbceed4d5dd4a0ff5ed5dea4a0c7cf10c5bc4a59310cdba64f47dd)
endif()
vcpkg_download_distfile(archive
    URLS "https://netix.dl.sourceforge.net/project/swig/${directory}/${release}/${filename}"
         "https://downloads.sourceforge.net/project/swig/${directory}/${release}/${filename}"
    FILENAME "${filename}"
    SHA512 "${digest}")
vcpkg_extract_source_archive(source ARCHIVE "${archive}")

if(VCPKG_TARGET_IS_WINDOWS)
    file(INSTALL "${source}/swig.exe" "${source}/Lib" DESTINATION "${CURRENT_PACKAGES_DIR}/tools/swig")
else()
    vcpkg_make_configure(SOURCE_PATH "${source}" OPTIONS
        --disable-ccache
        "--bindir=\\\${prefix}/tools/swig"
        "--with-swiglibdir=\\\${prefix}/tools/swig/Lib")
    vcpkg_make_install()
endif()
vcpkg_install_copyright(FILE_LIST "${source}/COPYRIGHT" "${source}/LICENSE"
    "${source}/LICENSE-GPL" "${source}/LICENSE-UNIVERSITIES")
