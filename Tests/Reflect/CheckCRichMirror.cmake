# Generate, compile and execute rich aggregate inputs against their generated C shims.
include("${CMAKE_CURRENT_LIST_DIR}/CheckCOverloads.cmake")
_entropy_run_c_fixture(RichMirror "Rich mirror" RichMirrorSwigCheck.cpp)
