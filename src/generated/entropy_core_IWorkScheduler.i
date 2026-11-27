#if defined(SWIGCSHARP)
%module EntropyCoreIWorkScheduler
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_IWorkScheduler
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_IWorkScheduler_exitRuntime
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
%rename(IWorkSchedulerConfig) EntropyEngine::Core::Concurrency::IWorkScheduler::Config;
namespace EntropyEngine {
namespace Core {
namespace Concurrency {
/**
 * @brief Abstract interface for work scheduling strategies in the WorkService.
 *
 * IWorkScheduler defines the decision-making component that determines work execution order. The WorkService manages threading and execution infrastructure while the scheduler provides the selection logic. This separation enables experimentation with different scheduling strategies without modifying the core thread management system.
 *
 * Implementation rationale: Custom schedulers enable optimizations for specific workload patterns such as round-robin fairness, priority-based scheduling, or adaptive strategies. While the default AdaptiveRankingScheduler handles most use cases effectively, specialized workloads may benefit from simpler implementations with lower overhead or more targeted scheduling algorithms.
 *
 * Thread Safety: Implementations MUST be thread-safe. Multiple worker threads will invoke selectNextGroup() concurrently, potentially with identical group sets. Utilize atomics, thread-local storage, or lock-free algorithms to ensure correctness.
 *
 * Design Requirements: selectNextGroup() executes within worker thread loops. Consider the frequency of calls when designing implementations.
 *
 *  // Example custom scheduler that always picks the group with most work
 *  class GreedyScheduler : public IWorkScheduler {
 *  public:
 *      ScheduleResult selectNextGroup(
 *          const std::vector\<WorkContractGroup*\>& groups,
 *          const SchedulingContext& context) override
 *      {
 *          WorkContractGroup* best = nullptr;
 *          size_t maxWork = 0;
 *
 *          for (auto* group : groups) {
 *              size_t work = group-\>scheduledCount();
 *              if (work \> maxWork) {
 *                  maxWork = work;
 *                  best = group;
 *              }
 *          }
 *
 *          return {best, best == nullptr};
 *      }
 *
 *      const char* getName() const override { return "Greedy"; }
 *  };
 */
class IWorkScheduler {
public:
struct Config {
public:
    Config();
    ~Config();
    unsigned long long maxConsecutiveExecutionCount;
    /**
     * @brief How often to refresh internal state (for adaptive schedulers)
     */
    unsigned long long updateCycleInterval;
    /**
     * @brief Nanoseconds to sleep when no work found (usually not needed)
     */
    unsigned long long failureSleepTime;
    /**
     * @brief Number of worker threads (0 = hardware_concurrency)
     */
    unsigned long long threadCount;
};
    virtual ~IWorkScheduler();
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
