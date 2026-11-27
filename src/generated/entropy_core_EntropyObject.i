#if defined(SWIGCSHARP)
%module EntropyCoreEntropyObject
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_EntropyObject
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_EntropyObject_exitRuntime
%}
#endif

#define VOLARY_SPAN_DELETE_IMPORTED
%include "entropy_core.i"
%import "entropy_core_runtime.i"
%import "entropy_core_RefObject.i"
#ifdef SWIGC
#undef %mangle
#define %mangle(Type...) entropy_core_ ## #@Type
#define VOLARY_C_HEADER_IMPORTED
%insert("cheader") %{
#include "entropy_core_runtime.h"
#include "entropy_core_RefObject.h"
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
%unrefobject EntropyEngine::Core::EntropyObject "static_cast<EntropyEngine::Core::EntropyObject*>($this)->release();";
VOLARY_COUNTED(EntropyEngine::Core::EntropyObject, EntropyEngine::Core::EntropyObject, retain)
VOLARY_REF(EntropyEngine::Core::RefObject, EntropyEngine::Core::EntropyObject, EntropyEngine::Core::EntropyObject, retain)
namespace EntropyEngine {
namespace Core {
/**
 * @brief Ref-counted base with optional handle stamping and basic introspection
 *
 * EntropyObject
 *
 * Designed for safe sharing across module/language boundaries. Reference count operations are thread-safe. When stamped with a handle identity, the object can participate in owner/index/generation validation without coupling to a specific handle type.
 */
class EntropyObject {
public:
    virtual ~EntropyObject();
    /**
     * @return Owner pointer that stamped this object, or null if none
     */
    const void* handleOwner() const noexcept;
    /**
     * @return Index value stamped by the owner (undefined if !hasHandle())
     */
    unsigned int handleIndex() const noexcept;
    /**
     * @return Generation value stamped by the owner (undefined if !hasHandle())
     */
    unsigned int handleGeneration() const noexcept;
};
}
}

#if defined(SWIGPYTHON)
%feature("kwargs", "0");
#endif
#if defined(SWIGPYTHON)
%feature("kwargs");
#endif
