#if defined(SWIGCSHARP)
%module EntropyCoreRuntime
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_runtime
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_runtime_exitRuntime
%}
#endif

%include "entropy_core.i"
#ifdef SWIGC
#undef %mangle
#define %mangle(Type...) entropy_core_ ## #@Type
#endif
%feature("flatnested");
%optional_scalar(bool, bool, entropy_core_BoolOptional, [global::System.Runtime.InteropServices.MarshalAs(global::System.Runtime.InteropServices.UnmanagedType.U1)])
%optional_value(std::chrono::steady_clock::time_point, long long, long, entropy_core_StdChronoTimePointStdChronoSteadyClockOptional, volaryNanoseconds, volaryTimePoint<std::chrono::steady_clock::time_point>)
%optional_proxy(std::error_code, entropy_core_StdErrorCodeOptional)
%optional_scalar(size_t, ulong, entropy_core_UnsignedLongLongOptional)
namespace std {
class error_code {
public:
    ~error_code();
};
}

#if defined(SWIGPYTHON)
%feature("kwargs", "0");
#endif
#ifdef SWIGCSHARP
VOLARY_BULK_VECTOR(std::vector<uint8_t>)
#endif
%defaultdtor std::vector<uint8_t>;
%template(UnsignedCharVector) std::vector<uint8_t>;
#if defined(SWIGPYTHON)
%feature("kwargs");
#endif
