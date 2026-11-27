#if defined(SWIGCSHARP)
%module EntropyCoreAdaptiveRankingScheduler
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_AdaptiveRankingScheduler
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_AdaptiveRankingScheduler_exitRuntime
%}
#endif

#define VOLARY_SPAN_DELETE_IMPORTED
%include "entropy_core.i"
%import "entropy_core_runtime.i"
#ifdef SWIGC
#undef %mangle
#define %mangle(Type...) entropy_core_ ## #@Type
#define VOLARY_C_HEADER_IMPORTED
%insert("cheader") %{
#include "entropy_core_runtime.h"
%}
#endif
#ifdef SWIGC
#undef VOLARY_C_HEADER_IMPORTED
#endif
