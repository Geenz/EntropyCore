#if defined(SWIGCSHARP)
%module EntropyCoreIConcurrencyProvider
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_IConcurrencyProvider
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_IConcurrencyProvider_exitRuntime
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
#if defined(SWIGCSHARP)
%interface_impl(EntropyEngine::Core::Concurrency::IConcurrencyProvider);
#endif
namespace EntropyEngine {
namespace Core {
namespace Concurrency {
/**
 * @brief Interface for concurrency providers that execute work from WorkContractGroups
 *
 * This interface allows WorkContractGroups to notify their associated concurrency provider (like WorkService) when work becomes available, enabling efficient wake-up of waiting threads without creating direct dependencies.
 *
 * Implementers of this interface are responsible for executing work from the groups they manage, and groups will call these methods to provide hints about work availability.
 *
 * The key insight here is the inversion of control: instead of providers polling groups for work (inefficient), groups push notifications when work arrives. This enables sleeping threads to wake immediately when work is available, rather than spinning or using fixed sleep intervals.
 *
 * Common implementations: - WorkService: The main thread pool that manages multiple groups - SingleThreadedProvider: Executes work on a dedicated thread (testing) - ImmediateProvider: Executes work synchronously (debugging)
 *
 * Thread safety: All methods must be thread-safe as they may be called concurrently from multiple WorkContractGroups.
 *
 *  // Implementing a custom provider
 *  class MyProvider : public IConcurrencyProvider {
 *      std::condition_variable cv;
 *      std::mutex mutex;
 *
 *      void notifyWorkAvailable(WorkContractGroup* group) override {
 *          std::lock_guard\<std::mutex\> lock(mutex);
 *          cv.notify_one(); // Wake a thread to check for work
 *      }
 *
 *      void notifyGroupDestroyed(WorkContractGroup* group) override {
 *          // Remove from internal group list
 *          removeGroup(group);
 *      }
 *  };
 */
class IConcurrencyProvider {
public:
    virtual ~IConcurrencyProvider();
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
