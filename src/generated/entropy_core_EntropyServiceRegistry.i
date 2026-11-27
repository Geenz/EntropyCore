#if defined(SWIGCSHARP)
%module EntropyCoreEntropyServiceRegistry
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_EntropyServiceRegistry
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_EntropyServiceRegistry_exitRuntime
%}
#endif

#define VOLARY_SPAN_DELETE_IMPORTED
%include "entropy_core.i"
%import "entropy_core_runtime.i"
%import "entropy_core_RefObject.i"
%import "entropy_core_EntropyObject.i"
%import "entropy_core_EntropyService.i"
#ifdef SWIGC
#undef %mangle
#define %mangle(Type...) entropy_core_ ## #@Type
#define VOLARY_C_HEADER_IMPORTED
%insert("cheader") %{
#include "entropy_core_runtime.h"
#include "entropy_core_RefObject.h"
#include "entropy_core_EntropyObject.h"
#include "entropy_core_EntropyService.h"
%}
#endif
%optional_scalar(bool, bool, entropy_core_BoolOptional, [global::System.Runtime.InteropServices.MarshalAs(global::System.Runtime.InteropServices.UnmanagedType.U1)])
%optional_value(std::chrono::steady_clock::time_point, long long, long, entropy_core_StdChronoTimePointStdChronoSteadyClockOptional, volaryNanoseconds, volaryTimePoint<std::chrono::steady_clock::time_point>)
%optional_proxy(std::error_code, entropy_core_StdErrorCodeOptional)
%optional_scalar(size_t, ulong, entropy_core_UnsignedLongLongOptional)
#ifdef SWIGC
#undef VOLARY_C_HEADER_IMPORTED
#endif
%clear std::vector<uint8_t>, const std::vector<uint8_t>&;
%feature("flatnested");
namespace EntropyEngine {
namespace Core {
/**
 * @brief Registry and lifecycle orchestrator for EntropyService instances.
 *
 * Services are registered and looked up by static TypeID (RTTI-less). The registry can load/start/stop/unload all registered services honoring their declared type dependencies.
 *
 * Services are stamped with handle identity (owner/index/generation) on registration, enabling generation-based validation and WeakRef support for safe cross-subsystem references.
 */
class EntropyServiceRegistry {
public:
    EntropyServiceRegistry();
    ~EntropyServiceRegistry();
%apply EntropyEngine::Core::RefObject< EntropyEngine::Core::EntropyService> NONNULL { ::EntropyEngine::Core::RefObject< EntropyEngine::Core::EntropyService> service };
    bool registerService(::EntropyEngine::Core::RefObject< EntropyEngine::Core::EntropyService> service);
%typemap(check) ::EntropyEngine::Core::RefObject< EntropyEngine::Core::EntropyService> service;
    unsigned long long serviceCount() const noexcept;
    void loadAll();
    void startAll();
    void stopAll();
    void unloadAll();
};
}
}

#if defined(SWIGPYTHON)
%feature("kwargs", "0");
#endif
#if defined(SWIGPYTHON)
%feature("kwargs");
#endif
