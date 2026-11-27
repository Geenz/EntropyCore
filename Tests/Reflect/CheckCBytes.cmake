# Exercise actual std::byte scalar, span and vector values through the SWIG C API.
include("${CMAKE_CURRENT_LIST_DIR}/CheckCOverloads.cmake")
_entropy_run_c_fixture(Bytes "Byte" BytesSwigCheck.c)
