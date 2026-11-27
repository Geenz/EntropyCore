#if defined(SWIGCSHARP)
%module EntropyCoreOperation
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_Operation
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_Operation_exitRuntime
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
%rename("Status") EntropyEngine::Core::Concurrency::Operation::status;
#endif
#if defined(SWIGCSHARP)
%rename("Wait") EntropyEngine::Core::Concurrency::Operation::wait;
#endif
#if defined(SWIGCSHARP)
%rename("Cancel") EntropyEngine::Core::Concurrency::Operation::cancel;
#endif
#if defined(SWIGCSHARP)
%rename("Value") EntropyEngine::Core::Concurrency::Operation::value;
#endif
#if defined(SWIGCSHARP)
%rename("Error") EntropyEngine::Core::Concurrency::Operation::error;
#endif
%feature("valuewrapper") EntropyEngine::Core::Concurrency::Operation;
#if defined(SWIGCSHARP)
%rename("Complete") EntropyEngine::Core::Concurrency::OperationState::complete;
#endif
#if defined(SWIGCSHARP)
%rename("Fail") EntropyEngine::Core::Concurrency::OperationState::fail;
#endif
#if defined(SWIGCSHARP)
%rename("FinishCancelled") EntropyEngine::Core::Concurrency::OperationState::finishCancelled;
#endif
%feature("valuewrapper") EntropyEngine::Core::Concurrency::OperationState;
namespace EntropyEngine {
namespace Core {
namespace Concurrency {
enum class OperationStatus : int {
    Pending = 0,
    Running = 1,
    Complete = 2,
    Failed = 3,
    Cancelled = 4,
};
}
}
}

namespace EntropyEngine {
namespace Core {
namespace Concurrency {
template <typename T, typename Error>
class Operation {
public:
    ~Operation();
    ::EntropyEngine::Core::Concurrency::OperationStatus status() const noexcept;
    /**
     * @brief True when the operation finished within timeout.
     */
    bool wait(std::chrono::milliseconds timeout) const;
    void cancel() const;
    /**
     * @brief Waits for completion; value-initialized unless status() is Complete.
     */
    T value() const;
    /**
     * @brief Waits for completion; value-initialized when status() is Complete.
     */
    Error error() const;
};
}
}
}

namespace EntropyEngine {
namespace Core {
namespace Concurrency {
template <typename T, typename Error>
class OperationState {
public:
    ~OperationState();
    bool complete(T value);
    bool fail(Error error);
    bool finishCancelled(Error error);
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
