#if defined(SWIGCSHARP)
%module EntropyCoreRefObject
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_RefObject
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_RefObject_exitRuntime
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
template <typename T> class RefObject {};
}
}

#if defined(SWIGCSHARP)
%rename("Expired") EntropyEngine::Core::WeakRef::expired;
#endif
#if defined(SWIGCSHARP)
%rename("Reset") EntropyEngine::Core::WeakRef::reset;
#endif
%feature("valuewrapper") EntropyEngine::Core::WeakRef;
namespace EntropyEngine {
namespace Core {
/**
 * @brief Non-owning weak reference to an EntropyObject, guarded by a control block
 *
 * The first WeakRef to an object moves its strong count into a WeakControlBlock shared by every WeakRef to it. lock() takes a strong reference only while that count is nonzero, so it never returns a destroyed object, and a new object at a reused address never revives an old WeakRef.
 *
 * Bindings expose construction, copying, lock(), expired() and reset() as ordinary methods. Name each exported specialization with an annotated alias. The binding owns the WeakRef value; only a successful lock owns a strong reference to the target. tryLock() remains a native diagnostic API.
 *
 * A WeakRef also works for stack, member, unique_ptr and static objects: once their destructor has run, expired() is true and lock() is empty. Calling lock() while such an object's destructor is running is undefined.
 *
 *  RefObject\<Mesh\> mesh = meshService-\>createMesh();
 *  WeakRef\<Mesh\> weak = mesh;
 *
 *  // Later, safely try to use:
 *  if (auto locked = weak.lock()) {
 *      locked-\>render();  // Safe: locked holds a strong reference
 *  } // else: mesh was destroyed
 *  WeakRef\<Mesh\>::LockResult result = weak.tryLock();  // result.status: Locked, Empty or Expired
 */
template <typename T>
class WeakRef {
public:
    ~WeakRef();
    bool expired() const noexcept;
    void reset() noexcept;
};
}
}

#if defined(SWIGPYTHON)
%feature("kwargs", "0");
#endif
#if defined(SWIGPYTHON)
%feature("kwargs");
#endif
