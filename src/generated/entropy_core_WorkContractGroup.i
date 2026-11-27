#if defined(SWIGCSHARP)
%module EntropyCoreWorkContractGroup
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_WorkContractGroup
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_WorkContractGroup_exitRuntime
%}
#endif

#define VOLARY_SPAN_DELETE_IMPORTED
%include "entropy_core.i"
%import "entropy_core_runtime.i"
%import "entropy_core_RefObject.i"
%import "entropy_core_EntropyObject.i"
%import "entropy_core_WorkContractHandle.i"
%import "entropy_core_WorkGraphTypes.i"
#ifdef SWIGC
#undef %mangle
#define %mangle(Type...) entropy_core_ ## #@Type
#define VOLARY_C_HEADER_IMPORTED
%insert("cheader") %{
#include "entropy_core_runtime.h"
#include "entropy_core_RefObject.h"
#include "entropy_core_EntropyObject.h"
#include "entropy_core_WorkContractHandle.h"
#include "entropy_core_WorkGraphTypes.h"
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
VOLARY_C_CALLBACK_SLOT(2)
#endif
%feature("valuewrapper") EntropyEngine::Core::Concurrency::WorkContractGroup;
#ifdef SWIGC
%extend EntropyEngine::Core::Concurrency::WorkContractGroup {
    EntropyEngine::Core::EntropyObject *asEntropyObject() { return $self; }
}
#endif
%unrefobject EntropyEngine::Core::Concurrency::WorkContractGroup "static_cast<EntropyEngine::Core::EntropyObject*>($this)->release();";
VOLARY_COUNTED(EntropyEngine::Core::Concurrency::WorkContractGroup, EntropyEngine::Core::EntropyObject, retain)
VOLARY_REF(EntropyEngine::Core::RefObject, EntropyEngine::Core::Concurrency::WorkContractGroup, EntropyEngine::Core::EntropyObject, retain)
%newobject EntropyEngine::Core::Concurrency::WorkContractGroup::swigRetain;
#if defined(SWIGCSHARP)
%csmethodmodifiers EntropyEngine::Core::Concurrency::WorkContractGroup::swigRetain "internal";
#endif
%extend EntropyEngine::Core::Concurrency::WorkContractGroup {
    EntropyEngine::Core::Concurrency::WorkContractGroup* swigRetain() {
        static_cast<EntropyEngine::Core::EntropyObject*>($self)->retain();
        return $self;
    }
}
#if defined(SWIGC)
%insert("cheader") %{
/* Lifetime: the result of 'EntropyEngine::Core::Concurrency::WorkContractGroup::createContract' keeps its receiver alive; retain WorkContractGroup with its swigRetain function and release it with its delete function while the dependent lives. */
%}
#endif
namespace EntropyEngine {
namespace Core {
namespace Concurrency {
/**
 * @brief Factory and manager for work contracts with lock-free scheduling
 *
 * WorkContractGroup implements a work dispatcher capable of managing thousands of tasks without locks or blocking operations. It provides a comprehensive pool of work contracts with allocation, scheduling, and execution primitives suitable for job systems, task graphs, and high-throughput work management scenarios.
 *
 * The implementation uses SignalTree-based lock-free operations, enabling multiple threads to schedule and select work concurrently without contention. This design is optimized for game engines, parallel processing systems, and applications requiring management of numerous small work units.
 *
 * Key features: - Lock-free contract scheduling and selection - Generation-based handles prevent use-after-free bugs - Immediate resource cleanup on completion - Statistical monitoring (active/scheduled counts) - Wait functionality for synchronization points
 *
 * Important: This class provides scheduling primitives without handling parallel execution directly. External executors such as WorkService are required for concurrent work processing. The class functions as a centralized work registry where tasks are posted and claimed by worker threads.
 *
 * Handle semantics: - WorkContractHandle derives from EntropyObject and is stamped with (owner + index + generation) - Copying a handle copies the stamped identity; validation is performed against this group's slots - The group owns the lifetime; when a slot is released, the object's identity is cleared and the generation is incremented to invalidate stale handles
 *
 *  // Complete workflow: mixed execution with worker service
 *  WorkContractGroup group(1024);
 *  WorkService service(4);  // 4 worker threads
 *  service.addWorkContractGroup(&group);
 *  service.start();
 *
 *  // Submit background work
 *  std::vector\<WorkContractHandle\> handles;
 *  for (int i = 0; i \< 10; ++i) {
 *      auto handle = group.createContract([i]() {
 *          processData(i);
 *      });
 *      handle.schedule();
 *      handles.push_back(handle);
 *  }
 *
 *  // Submit main thread work
 *  auto uiHandle = group.createContract([]() {
 *      updateProgressBar();
 *  }, ExecutionType::MainThread);
 *  uiHandle.schedule();
 *
 *  // Main thread pumps its work
 *  while (group.hasMainThreadWork()) {
 *      group.executeMainThreadWork(5);  // Process up to 5 per frame
 *      renderFrame();
 *  }
 *
 *  // Wait for all background work to complete
 *  group.wait();
 *  service.stop();
 */
class WorkContractGroup : public ::EntropyEngine::Core::EntropyObject {
public:
    /**
     * @brief Constructs a work contract group with specified capacity
     *
     * Pre-allocates all data structures for lock-free operation. Choose capacity based on peak concurrent load.
     *
     *  // For a game engine handling frame tasks
     *  WorkContractGroup frameWork(2048);
     *
     *  // For background processing
     *  WorkContractGroup backgroundTasks(512);
     * @param capacity Maximum number of contracts (typically 1024-8192)
     */
    WorkContractGroup(unsigned long long capacity, std::string name = "WorkContractGroup", unsigned long long maxPinnedThreads = 0);
    virtual ~WorkContractGroup();
#if defined(SWIGCSHARP)
%typemap(csout, excode=SWIGEXCODE) ::EntropyEngine::Core::Concurrency::WorkContractHandle createContract {
    $&csclassname ret = new $&csclassname($imcall, true);$excode
    ret.swigOwner = this.SwigRetain();
    return ret;
  }
#elif defined(SWIGPYTHON)
%feature("pythonappend") createContract %{
    val._owner = self
%}
#endif
%apply SWIGTYPE NONNULL { std::function<void()> VOLARY_C_ARGUMENT(work, 2) };
#if defined(SWIGC) || defined(SWIGCSHARP)
    /**
     * @brief Creates a new work contract with the given work function
     *
     *  // Simple work for any thread
     *  auto handle = group.createContract([]() {
     *      std::cout \<\< "Hello from work thread!\\n";
     *  });
     *
     *  // Main thread targeted work
     *  auto mainHandle = group.createContract([]() {
     *      updateUI();
     *  }, ExecutionType::MainThread);
     *
     *  // Check if creation succeeded
     *  if (!handle.valid()) {
     *      std::cerr \<\< "Group is full - can't create more work\\n";
     *  }
     *
     * \@brief Creates a new work contract
     *
     * For ExecutionType::PinnedThread the contract executes only on the given lane: a WorkService worker whose id equals the lane, or whatever external thread pumps that lane via executePinnedWork(). Use pinning for work bound to thread-affine data (non-thread-safe structures that must stay on their owning thread). Pinning to a lane nothing pumps is a wait() hang, so an out-of-range lane fails loudly (invalid handle + error log).
     *
     *  // From inside work running on the owning worker thread:
     *  auto h = group.createContract([&]{ touchThreadBoundStructure(); },
     *                                ExecutionType::PinnedThread,
     *                                WorkService::getThreadId());
     *  h.schedule();
     * @param work Function to execute
     * @param executionType Where this contract may run
     * @param pinnedLane Target lane for PinnedThread (ignored otherwise); must be \< maxPinnedLanes(). For WorkService-executed work the lane is the worker id (WorkService::getThreadId()).
     * @return Handle, or invalid handle if the group is full or the lane invalid
     */
    ::EntropyEngine::Core::Concurrency::WorkContractHandle createContract(std::function<void()> VOLARY_C_ARGUMENT(work, 2), EntropyEngine::Core::Concurrency::ExecutionType executionType = ::EntropyEngine::Core::Concurrency::ExecutionType::AnyThread, unsigned int pinnedLane = 0);
#endif
%typemap(check) std::function<void()> VOLARY_C_ARGUMENT(work, 2);
#if defined(SWIGCSHARP)
%typemap(csout) ::EntropyEngine::Core::Concurrency::WorkContractHandle createContract;
#elif defined(SWIGPYTHON)
%feature("pythonappend", "") createContract;
#endif
    /**
     * @brief Number of pinned lanes this group was constructed with
     */
    unsigned long long maxPinnedLanes() const noexcept;
    /**
     * @brief Executes contracts scheduled on the given pinned lane
     *
     * The pump for external (non-WorkService) threads that own a lane, mirroring executeMainThreadWork(). Call from the owning thread.
     * @param lane The lane to drain
     * @param maxContracts Maximum number to execute
     * @return Number of contracts executed
     */
    unsigned long long executePinnedWork(unsigned long long lane, unsigned long long maxContracts = 18446744073709551615);
    /**
     * @brief True if work is queued on the given pinned lane
     *
     * Lock-free single atomic read; safe to poll from the lane's owner or the WorkService worker loop.
     */
    bool hasPinnedWork(unsigned long long lane) const noexcept;
    /**
     * @brief Waits for all scheduled and executing contracts to complete
     *
     * Blocks until all work finishes. Includes scheduled and executing contracts; a contract scheduled with scheduleAt() completes no earlier than its due time. While stop() is in effect, waits only for executing and selecting threads.
     *
     * Never returns while work keeps rescheduling itself: a repeating timer, a repeating yield-until node, or a contract scheduled at time_point::max(). Unschedule or stop() such work first. Deadlocks if called from a contract running on this group, since that contract counts as executing.
     *
     *  // Submit a batch of work
     *  for (int i = 0; i \< 100; ++i) {
     *      auto handle = group.createContract([i]() { processItem(i); });
     *      handle.schedule();
     *  }
     *
     *  // Wait for all work to complete
     *  group.wait();
     *  std::cout \<\< "All work finished!\\n";
     */
    void wait();
    /**
     * @brief Stops the group from accepting new work selections
     *
     * Prevents new work selection. Executing work continues. Stops nest: each stop() must be balanced by a resume(), and selection stays stopped until every stop has been resumed - so independent owners (e.g. two WorkGraph destructors draining over one shared group) cannot reopen each other's critical windows. Thread-safe.
     */
    void stop();
    /**
     * @brief Balances one stop(); selection resumes when all stops are balanced
     *
     * Does NOT automatically notify waiting threads. Unbalanced resume() calls are clamped and logged.
     *
     * Thread-safe.
     */
    void resume();
    /**
     * @brief Checks if the group is in the process of stopping
     * @return true if there are unbalanced stop() calls
     */
    bool isStopping() const noexcept;
    /**
     * @brief Executes all background (non-main-thread) contracts sequentially in the calling thread
     *
     * Grabs every scheduled background contract and executes them one by one in the current thread. Uses bias rotation to prevent starvation. Does NOT execute main thread targeted contracts.
     *
     *  // Schedule several background tasks
     *  for (int i = 0; i \< 10; ++i) {
     *      auto handle = group.createContract([i]() {
     *          std::cout \<\< "Task " \<\< i \<\< "\\n";
     *      }); // Default is ExecutionType::AnyThread
     *      handle.schedule();
     *  }
     *
     *  // Execute all background contracts
     *  group.executeAllBackgroundWork();
     *  // All background tasks are now complete
     */
    void executeAllBackgroundWork();
    /**
     * @brief Gets the maximum capacity of this group
     * @return Maximum number of contracts this group can handle
     */
    unsigned long long capacity() const noexcept;
    /**
     * @brief Gets the number of currently allocated contracts
     *
     *  std::cout \<\< "Using " \<\< group.activeCount() \<\< " of "
     *            \<\< group.capacity() \<\< " available slots\\n";
     * @return Number of contracts that have been created but not yet released
     */
    unsigned long long activeCount() const noexcept;
    /**
     * @brief Gets the number of contracts currently scheduled for execution
     *
     *  if (group.scheduledCount() \> 100) {
     *      std::cout \<\< "Work load is getting full - might want to throttle\\n";
     *  }
     * @return Number of contracts currently scheduled and waiting for execution
     */
    unsigned long long scheduledCount() const noexcept;
    /**
     * @brief Gets the number of main thread contracts currently scheduled
     * @return Number of main thread contracts waiting for execution
     */
    unsigned long long mainThreadScheduledCount() const noexcept;
    /**
     * @brief Checks if there are any main thread contracts ready to execute
     *
     * Contracts scheduled with scheduleAt() count once their due time has passed.
     * @return true if a main thread contract is scheduled and due
     */
    bool hasMainThreadWork() const noexcept;
    /**
     * @brief Gets the count of scheduled contracts with a due time
     * @return Number of contracts scheduled with scheduleAt() and not yet claimed, unscheduled or released
     */
    unsigned long long timedCount() const noexcept;
    /**
     * @brief Executes all main thread targeted work contracts
     *
     * Convenience method that handles the full pump cycle internally. Use this when you want to drain all main thread work at once. Must be called from the main thread.
     *
     *  // In your game loop or UI thread
     *  void updateMainThread() {
     *      size_t executed = group.executeAllMainThreadWork();
     *      if (executed \> 0) {
     *          LOG_DEBUG("Processed {} main thread tasks", executed);
     *      }
     *  }
     * @return Number of contracts actually executed
     */
    unsigned long long executeAllMainThreadWork();
    /**
     * @brief Executes main thread targeted work contracts with a limit
     *
     * Use when you need to bound main thread work per frame/iteration. Prevents blocking the main thread for too long. Must be called from the main thread.
     *
     *  // Limit main thread work to maintain 60 FPS
     *  void gameLoop() {
     *      // Execute at most 5 tasks per frame
     *      size_t executed = group.executeMainThreadWork(5);
     *      renderFrame();
     *  }
     * @param maxContracts Maximum number of contracts to execute
     * @return Number of contracts actually executed
     */
    unsigned long long executeMainThreadWork(unsigned long long maxContracts);
    /**
     * @brief Returns the current number of contracts being actively executed
     *
     * Useful for thread scheduling and load balancing decisions.
     * @return The number of currently executing contracts
     */
    unsigned long long executingCount() const noexcept;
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
