#if defined(SWIGCSHARP)
%module EntropyCoreEntropyService
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_EntropyService
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_EntropyService_exitRuntime
%}
#endif

#define VOLARY_SPAN_DELETE_IMPORTED
%include "entropy_core.i"
%import "entropy_core_runtime.i"
%import "entropy_core_RefObject.i"
%import "entropy_core_EntropyObject.i"
#ifdef SWIGC
#undef %mangle
#define %mangle(Type...) entropy_core_ ## #@Type
#define VOLARY_C_HEADER_IMPORTED
%insert("cheader") %{
#include "entropy_core_runtime.h"
#include "entropy_core_RefObject.h"
#include "entropy_core_EntropyObject.h"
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
#ifdef SWIGC
%extend EntropyEngine::Core::EntropyService {
    EntropyEngine::Core::EntropyObject *asEntropyObject() { return $self; }
}
#endif
%unrefobject EntropyEngine::Core::EntropyService "static_cast<EntropyEngine::Core::EntropyObject*>($this)->release();";
VOLARY_COUNTED(EntropyEngine::Core::EntropyService, EntropyEngine::Core::EntropyObject, retain)
VOLARY_REF(EntropyEngine::Core::RefObject, EntropyEngine::Core::EntropyService, EntropyEngine::Core::EntropyObject, retain)
namespace EntropyEngine {
namespace Core {
/**
 * @brief Base interface for pluggable services within Entropy.
 *
 * Services encapsulate optional subsystems (e.g., Work execution, Scene, Renderer) and participate in the application lifecycle via load/start/stop/unload callbacks.
 *
 * Services inherit from EntropyObject, enabling: - Reference counting for safe shared ownership - Handle stamping for generation-based validation - WeakRef support for non-owning references across subsystems
 *
 * Implementations should be lightweight to construct; heavy initialization should happen in load()/start(). All lifecycle methods are expected to be called on the main thread by the orchestrator.
 */
class EntropyService : public virtual ::EntropyEngine::Core::EntropyObject {
public:
    virtual ~EntropyService();
};
}
}

#if defined(SWIGPYTHON)
%feature("kwargs", "0");
#endif
#if defined(SWIGPYTHON)
%feature("kwargs");
#endif
