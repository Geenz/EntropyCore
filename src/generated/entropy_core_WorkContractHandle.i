#if defined(SWIGCSHARP)
%module EntropyCoreWorkContractHandle
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_WorkContractHandle
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_WorkContractHandle_exitRuntime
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
%extend EntropyEngine::Core::Concurrency::WorkContractHandle {
    EntropyEngine::Core::EntropyObject *asEntropyObject() { return $self; }
}
#endif
%unrefobject EntropyEngine::Core::Concurrency::WorkContractHandle "static_cast<EntropyEngine::Core::EntropyObject*>($this)->release();";
VOLARY_COUNTED(EntropyEngine::Core::Concurrency::WorkContractHandle, EntropyEngine::Core::EntropyObject, retain)
VOLARY_REF(EntropyEngine::Core::RefObject, EntropyEngine::Core::Concurrency::WorkContractHandle, EntropyEngine::Core::EntropyObject, retain)
namespace EntropyEngine {
namespace Core {
namespace Concurrency {
enum class ScheduleResult : int {
    Scheduled = 0,
    AlreadyScheduled = 1,
    NotScheduled = 2,
    Executing = 3,
    Invalid = 4,
    TryAgainLater = 5,
};
}
}
}

#if defined(SWIGCSHARP)
%extend EntropyEngine::Core::Concurrency::WorkContractHandle {
%proxycode %{
  internal global::System.IDisposable swigOwner;
%}
}
%typemap(csdisposing_derived, methodname="Dispose", methodmodifiers="protected", parameters="bool disposing") EntropyEngine::Core::Concurrency::WorkContractHandle {
    lock(this) {
      if (swigCPtr.Handle != global::System.IntPtr.Zero) {
        if (swigCMemOwn) {
          swigCMemOwn = false;
          $imcall;
        }
        swigCPtr = new global::System.Runtime.InteropServices.HandleRef(null, global::System.IntPtr.Zero);
      }

      if (disposing && swigOwner != null) {
        swigOwner.Dispose();
        swigOwner = null;
      }

      base.Dispose(disposing);
    }
  }
#endif
namespace EntropyEngine {
namespace Core {
namespace Concurrency {
/**
 * @brief EntropyObject-stamped handle for work contracts
 *
 * WorkContractHandle
 *
 * This handle derives from EntropyObject and carries a stamped identity: owner (WorkContractGroup*), slot index, and generation. The group is the source of truth; validation compares the stamp against the group's slot.
 *
 * Copy semantics: - Copying a handle copies only its stamped identity (no ownership transfer). - The group owns lifetime; when a slot is freed, the handle becomes invalid.
 *
 * Typical workflow: 1. Create via WorkContractGroup::createContract() 2. Call schedule(), optionally unschedule() 3. After execution starts or release(), valid() becomes false
 *
 *  WorkContractGroup group(1024);
 *  auto h = group.createContract([]{ doWork(); });
 *  if (h.schedule() == ScheduleResult::Scheduled) { // queued }
 *  if (h.valid()) { // still schedulable }
 */
class WorkContractHandle : public ::EntropyEngine::Core::EntropyObject {
public:
    virtual ~WorkContractHandle();
    /**
     * @brief Schedules this contract for execution
     *
     * Transitions Allocated -\> Scheduled. No-op if already scheduled.
     *
     *  auto h = group.createContract([]{});
     *  if (h.schedule() == ScheduleResult::Scheduled) { // scheduled }
     * @return Scheduled, AlreadyScheduled, Executing, Invalid, or TryAgainLater right after an unschedule() that raced a worker's peek
     */
    ::EntropyEngine::Core::Concurrency::ScheduleResult schedule();
    /**
     * @brief Schedules this contract to become due after delay
     *
     * Same as scheduleAt(now + delay); saturates at time_point::max().
     * @param delay Minimum time before the contract may run
     * @return As schedule()
     */
    ::EntropyEngine::Core::Concurrency::ScheduleResult scheduleAfter(std::chrono::steady_clock::duration delay);
    /**
     * @brief Attempts to remove this contract from the ready set
     *
     * Succeeds only when in Scheduled state; cannot cancel while Executing.
     * @return NotScheduled on success, Executing if too late, or Invalid
     */
    ::EntropyEngine::Core::Concurrency::ScheduleResult unschedule();
    /**
     * @brief Checks whether this handle still refers to a live slot
     * @return true if owner, index, and generation match a live slot
     */
    bool valid() const;
    /**
     * @brief Immediately frees this contract's slot
     *
     * Clears scheduling state and returns the slot to the free list. After this, valid() is false.
     */
    void release();
    /**
     * @brief Reports whether the contract is currently Scheduled
     * @return true if scheduled and waiting for execution, including while a worker peeks it
     */
    bool isScheduled() const;
    /**
     * @brief Reports whether the contract is currently Executing
     * @return true if actively running
     */
    bool isExecuting() const;
};
}
}
}

#if defined(SWIGPYTHON)
%feature("kwargs", "0");
#endif
#if defined(SWIGPYTHON)
%feature("kwargs");
#endif
