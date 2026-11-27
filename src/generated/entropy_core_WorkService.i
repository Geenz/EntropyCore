#if defined(SWIGCSHARP)
%module EntropyCoreWorkService
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_WorkService
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_WorkService_exitRuntime
%}
#endif

#define VOLARY_SPAN_DELETE_IMPORTED
%include "entropy_core.i"
%import "entropy_core_runtime.i"
%import "entropy_core_RefObject.i"
%import "entropy_core_EntropyObject.i"
%import "entropy_core_EntropyService.i"
%import "entropy_core_WorkContractHandle.i"
%import "entropy_core_WorkGraphTypes.i"
%import "entropy_core_WorkContractGroup.i"
%import "entropy_core_IConcurrencyProvider.i"
%import "entropy_core_IWorkScheduler.i"
#ifdef SWIGC
#undef %mangle
#define %mangle(Type...) entropy_core_ ## #@Type
#define VOLARY_C_HEADER_IMPORTED
%insert("cheader") %{
#include "entropy_core_runtime.h"
#include "entropy_core_RefObject.h"
#include "entropy_core_EntropyObject.h"
#include "entropy_core_EntropyService.h"
#include "entropy_core_WorkContractHandle.h"
#include "entropy_core_WorkGraphTypes.h"
#include "entropy_core_WorkContractGroup.h"
#include "entropy_core_IConcurrencyProvider.h"
#include "entropy_core_IWorkScheduler.h"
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
%feature("valuewrapper") EntropyEngine::Core::Concurrency::WorkService;
#ifdef SWIGC
%extend EntropyEngine::Core::Concurrency::WorkService {
    EntropyEngine::Core::Concurrency::IConcurrencyProvider *asIConcurrencyProvider() { return $self; }
}
#endif
#ifdef SWIGC
%extend EntropyEngine::Core::Concurrency::WorkService {
    EntropyEngine::Core::EntropyService *asEntropyService() { return $self; }
}
#endif
#ifdef SWIGC
%extend EntropyEngine::Core::Concurrency::WorkService {
    EntropyEngine::Core::EntropyObject *asEntropyObject() { return $self; }
}
#endif
%unrefobject EntropyEngine::Core::Concurrency::WorkService "static_cast<EntropyEngine::Core::EntropyObject*>($this)->release();";
VOLARY_COUNTED(EntropyEngine::Core::Concurrency::WorkService, EntropyEngine::Core::EntropyObject, retain)
VOLARY_REF(EntropyEngine::Core::RefObject, EntropyEngine::Core::Concurrency::WorkService, EntropyEngine::Core::EntropyObject, retain)
%rename(WorkServiceGroupOperationStatus) EntropyEngine::Core::Concurrency::WorkService::GroupOperationStatus;
%rename(WorkServiceConfig) EntropyEngine::Core::Concurrency::WorkService::Config;
%rename(WorkServiceMainThreadWorkResult) EntropyEngine::Core::Concurrency::WorkService::MainThreadWorkResult;
%newobject EntropyEngine::Core::Concurrency::WorkService::Config::schedulerConfig;
%attribute_custom(EntropyEngine::Core::Concurrency::WorkService::Config, %arg(::EntropyEngine::Core::Concurrency::IWorkScheduler::Config), schedulerConfig, schedulerConfig, schedulerConfig, %arg(new ::EntropyEngine::Core::Concurrency::IWorkScheduler::Config(self_->schedulerConfig)), %arg(self_->schedulerConfig = *val_))
#if defined(SWIGC)
%newobject EntropyEngine::Core::Concurrency::WorkService::executeMainThreadWork;
#endif
namespace EntropyEngine {
namespace Core {
namespace Concurrency {
/**
 * @brief Thread pool service that executes work contracts from multiple groups.
 *
 * Think of WorkService as a team of workers (threads) that grab tasks from different departments (WorkContractGroups). Each department has its own queue of work, and the workers use a pluggable scheduler to decide which department needs help most.
 *
 * The service delegates all scheduling decisions to an IWorkScheduler implementation, allowing you to experiment with different scheduling strategies without modifying the core thread management logic.
 *
 * Perfect for: - Game engines that need to balance rendering, physics, AI, and audio work - Servers that handle different types of requests with varying priorities - Any system with multiple independent work producers that need fair execution
 *
 * Key features: - Lock-free work execution (groups handle their own synchronization) - Pluggable scheduling strategies via IWorkScheduler interface - Thread pool management independent of scheduling logic - No work stealing between groups (intentional for data isolation)
 *
 *  // Create service with adaptive ranking scheduler (default)
 *  WorkService::Config config;
 *  config.threadCount = 8;
 *  WorkService service(config);
 *
 *  // Or use a custom scheduler
 *  auto scheduler = std::make_unique\<RoundRobinScheduler\>(schedulerConfig);
 *  WorkService service(config, std::move(scheduler));
 *
 *  // Add work groups from different systems
 *  service.addWorkContractGroup(&renderingGroup);
 *  service.addWorkContractGroup(&physicsGroup);
 *  service.addWorkContractGroup(&audioGroup);
 *
 *  // Start the workers
 *  service.start();
 *
 *  // Systems submit work through their groups, service handles distribution
 *  // ...
 *
 *  // Shutdown when done
 *  service.stop();
 */
class WorkService : public ::EntropyEngine::Core::Concurrency::IConcurrencyProvider, public ::EntropyEngine::Core::EntropyService {
public:
struct MainThreadWorkResult {
public:
    MainThreadWorkResult();
    ~MainThreadWorkResult();
    /**
     * @brief Number of contracts actually executed
     */
    unsigned long long contractsExecuted;
    /**
     * @brief Number of groups that had work available
     */
    unsigned long long groupsWithWork;
    /**
     * @brief Whether there's more work that could be executed
     */
    bool moreWorkAvailable;
    /**
     * @brief Earliest due time among main-thread contracts not yet due
     */
    ::std::optional<std::chrono::steady_clock::time_point> nextDue;
};
struct Config {
public:
    Config();
    ~Config();
    /**
     * @brief Worker thread count - 0 means use all CPU cores
     */
    unsigned int threadCount;
    unsigned long long maxSoftFailureCount;
    /**
     * @brief Sleep duration in nanoseconds when no work found - prevents CPU spinning
     */
    unsigned long long failureSleepTime;
    /**
     * @brief Requested timed-wait accuracy in nanoseconds, held while a timed wait is pending
     */
    unsigned long long timerResolution;
%apply Pointer NONNULL { ::EntropyEngine::Core::Concurrency::IWorkScheduler::Config *schedulerConfig };
};
enum class GroupOperationStatus : int {
    Added = 0,
    Removed = 1,
    OutOfSpace = 2,
    Exists = 3,
    NotFound = 4,
};
    /**
     * @brief Creates a work service with the specified configuration.
     *
     * The service is created in a stopped state. You must call start() to begin executing work. Thread count is clamped to hardware concurrency, so asking for 1000 threads on an 8-core machine gets you 8 threads.
     *
     * Uses AdaptiveRankingScheduler by default if no scheduler is provided.
     *
     *  // Use default adaptive ranking scheduler
     *  WorkService::Config config;
     *  config.threadCount = 0;  // Use all CPU cores
     *  WorkService service(config);
     *
     *  // Or provide a custom scheduler
     *  auto scheduler = std::make_unique\<RoundRobinScheduler\>(schedulerConfig);
     *  WorkService service(config, std::move(scheduler));
     * @param config Service configuration - see Config struct for tuning options
     * @param scheduler Optional custom scheduler (uses AdaptiveRankingScheduler if nullptr)
     */
    WorkService(::EntropyEngine::Core::Concurrency::WorkService::Config config);
    virtual ~WorkService();
    /**
     * @brief Starts the worker threads and begins executing work.
     *
     * Spawns the configured number of worker threads, each running the adaptive scheduling algorithm. Safe to call multiple times - if already running, does nothing.
     *
     *  service.start();  // Workers now actively looking for work
     */
    virtual void start();
    /**
     * @brief Signals all worker threads to stop (non-blocking).
     *
     * Requests workers to stop without waiting. Returns immediately while workers complete their current contract before stopping.
     *
     *  service.requestStop();  // Signal workers to stop (non-blocking)
     */
    void requestStop();
    /**
     * @brief Waits for all worker threads to finish (blocking).
     *
     * Blocks the calling thread until all worker threads have completed execution. Should be called after requestStop() if you need to ensure all threads have finished before proceeding.
     *
     *  service.waitForStop();  // Wait for all threads to finish
     */
    void waitForStop();
    /**
     * @brief Stops all worker threads and waits for them to finish.
     *
     * Convenience method that calls requestStop() followed by waitForStop(). This is a blocking call that ensures all threads have completed before returning.
     *
     *  service.stop();  // Stop and wait for all threads (blocking)
     */
    virtual void stop();
    /**
     * @brief Removes all registered work groups (only when stopped).
     *
     * Nuclear option that unregisters all groups at once. Only works when the service is stopped to prevent race conditions. Mainly useful for testing or complete system resets. Releases the native reference acquired for each registered group.
     *
     *  service.stop();
     *  service.clear();  // All groups unregistered
     *  // Re-add groups and restart...
     */
    void clear();
%apply Pointer NONNULL { ::EntropyEngine::Core::Concurrency::WorkContractGroup* contractGroup };
    /**
     * @brief Registers a work group with the service so it can be scheduled.
     *
     * Think of this as adding a new department to your worker pool. Once registered, the group will be included in the ranking algorithm and its work will be executed by the service's threads. The service retains the group until removeWorkContractGroup() or clear() releases it.
     *
     * Important: This takes a lock and might block briefly. Best practice is to register all your groups during initialization, not during active execution. The service pre-allocates space for maxWorkGroups to avoid resizing.
     *
     *  // Register groups during startup
     *  if (service.addWorkContractGroup(&physicsGroup) != GroupOperationStatus::Added) {
     *      LOG_ERROR("Failed to register physics work group");
     *  }
     * @param contractGroup Group to add; registration acquires a native reference
     * @return Added if successful, OutOfSpace if at capacity, Exists if already registered
     */
    ::EntropyEngine::Core::Concurrency::WorkService::GroupOperationStatus addWorkContractGroup(::EntropyEngine::Core::Concurrency::WorkContractGroup* contractGroup);
%typemap(check) ::EntropyEngine::Core::Concurrency::WorkContractGroup* contractGroup;
%apply Pointer NONNULL { ::EntropyEngine::Core::Concurrency::WorkContractGroup* contractGroup };
    /**
     * @brief Unregisters a work group from the service.
     *
     * Removes a group from the scheduling rotation. Any work already in the group remains there - this just stops the service from checking it for new work. Waits for in-flight work before releasing the service's native reference to the group.
     *
     * Important: This takes a lock and might block. Best practice is to remove groups during shutdown or when a system is being disabled, not during active execution.
     *
     *  // Clean up during system shutdown
     *  service.removeWorkContractGroup(&physicsGroup);
     * @param contractGroup The group to remove - must be currently registered
     * @return Removed if successful, NotFound if group wasn't registered
     */
    ::EntropyEngine::Core::Concurrency::WorkService::GroupOperationStatus removeWorkContractGroup(::EntropyEngine::Core::Concurrency::WorkContractGroup* contractGroup);
%typemap(check) ::EntropyEngine::Core::Concurrency::WorkContractGroup* contractGroup;
    /**
     * @brief Gets the current work contract group count.
     *
     * This will return however many work gcontract groups that are currently registered in the work service. You should use this to check to make sure that there is room to actually register your work contract group, as the work service does not dynamically reallocate its pool of work contract groups.
     *
     * This is intentional to better force right sizing of the group.
     *
     *  auto currentWorkGroupCount = workService.getWorkContractGroupCount();
     *  if (currentWorkGroupCount \< workService.getMaxWorkGroups() -1)
     *      workService.addWorkContractGroup(&contractGroup);
     * @return How many work contract groups that are currently registered in the work service.
     */
    unsigned long long getWorkContractGroupCount() const;
    /**
     * @brief The current thread count. Ranges from 1 to max concurrency.
     * @return The thread count.
     */
    unsigned long long getThreadCount() const;
    bool isRunning() const;
    /**
     * @brief Execute main thread targeted work from all registered groups
     *
     * Call from your main thread to process UI, rendering, or other main-thread-only work. Distributes execution fairly across groups. Use maxContracts to limit work per frame and maintain responsiveness.
     *
     *  // Game loop with frame budget
     *  void gameUpdate() {
     *      // Process up to 10 main thread tasks per frame
     *      auto result = service.executeMainThreadWork(10);
     *
     *      if (result.moreWorkAvailable) {
     *          // More work pending - will process next frame
     *          needsUpdate = true;
     *      }
     *
     *      // Continue with rendering
     *      render();
     *  }
     * @param maxContracts Maximum number of contracts to execute (default: unlimited)
     * @return MainThreadWorkResult with execution statistics
     */
    ::EntropyEngine::Core::Concurrency::WorkService::MainThreadWorkResult executeMainThreadWork(unsigned long long maxContracts = 18446744073709551615);
%apply Pointer NONNULL { ::EntropyEngine::Core::Concurrency::WorkContractGroup* group };
    /**
     * @brief Execute main thread work from a specific group
     *
     * Use when you need fine-grained control over which group's work executes. Useful for prioritizing certain subsystems over others.
     *
     *  // Prioritize UI work over other main thread tasks
     *  size_t uiWork = service.executeMainThreadWork(&uiGroup, 5);
     *  size_t otherWork = service.executeMainThreadWork(&miscGroup, 2);
     * @param group The group to execute work from
     * @param maxContracts Maximum number of contracts to execute
     * @return Number of contracts executed
     */
    unsigned long long executeMainThreadWork(::EntropyEngine::Core::Concurrency::WorkContractGroup* group, unsigned long long maxContracts = 18446744073709551615);
%typemap(check) ::EntropyEngine::Core::Concurrency::WorkContractGroup* group;
    /**
     * @brief Check if any registered group has main thread work available
     *
     * Quick non-blocking check to determine if you need to pump main thread work. Use this to avoid unnecessary calls to executeMainThreadWork().
     *
     *  // Only pump if there's work to do
     *  if (service.hasMainThreadWork()) {
     *      service.executeMainThreadWork(frameWorkBudget);
     *  }
     * @return true if at least one group has main thread work scheduled
     */
    bool hasMainThreadWork() const;
#if defined(SWIGC)
    using ::EntropyEngine::Core::EntropyObject::handleOwner;
    using ::EntropyEngine::Core::EntropyObject::handleIndex;
    using ::EntropyEngine::Core::EntropyObject::handleGeneration;
#endif
};
}
}
}

%typemap(check) ::EntropyEngine::Core::Concurrency::IWorkScheduler::Config *schedulerConfig;
#if defined(SWIGPYTHON)
%feature("kwargs", "0");
#endif
#if defined(SWIGPYTHON)
%feature("kwargs");
#endif
