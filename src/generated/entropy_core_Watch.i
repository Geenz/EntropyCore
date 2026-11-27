#if defined(SWIGCSHARP)
%module EntropyCoreWatch
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_Watch
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_Watch_exitRuntime
%}
#endif

#define VOLARY_SPAN_DELETE_IMPORTED
%include "entropy_core.i"
%import "entropy_core_runtime.i"
%import "entropy_core_Operation.i"
%import "entropy_core_Types.i"
#ifdef SWIGC
#undef %mangle
#define %mangle(Type...) entropy_core_ ## #@Type
#define VOLARY_C_HEADER_IMPORTED
%insert("cheader") %{
#include "entropy_core_runtime.h"
#include "entropy_core_Operation.h"
#include "entropy_core_Types.h"
%}
#endif
%optional_scalar(bool, bool, entropy_core_BoolOptional, [global::System.Runtime.InteropServices.MarshalAs(global::System.Runtime.InteropServices.UnmanagedType.U1)])
%optional_proxy(EntropyEngine::Core::FileSystem::Metadata, entropy_core_EntropyEngineCoreFileSystemMetadataOptional)
%optional_value(std::chrono::steady_clock::time_point, long long, long, entropy_core_StdChronoTimePointStdChronoSteadyClockOptional, volaryNanoseconds, volaryTimePoint<std::chrono::steady_clock::time_point>)
%optional_value(std::chrono::system_clock::time_point, long long, long, entropy_core_StdChronoTimePointStdChronoSystemClockOptional, volaryNanoseconds, volaryTimePoint<std::chrono::system_clock::time_point>)
%optional_proxy(std::error_code, entropy_core_StdErrorCodeOptional)
%optional_scalar(size_t, ulong, entropy_core_UnsignedLongLongOptional)
#ifdef SWIGC
#undef VOLARY_C_HEADER_IMPORTED
#endif
%clear std::vector< EntropyEngine::Core::FileSystem::BatchItem>, const std::vector< EntropyEngine::Core::FileSystem::BatchItem>&;
%clear std::vector< EntropyEngine::Core::FileSystem::DirectoryEntry>, const std::vector< EntropyEngine::Core::FileSystem::DirectoryEntry>&;
%clear std::vector< EntropyEngine::Core::FileSystem::FileErrorInfo>, const std::vector< EntropyEngine::Core::FileSystem::FileErrorInfo>&;
%clear std::vector<uint8_t>, const std::vector<uint8_t>&;
%feature("flatnested");
namespace EntropyEngine {
namespace Core {
namespace FileSystem {
/**
 * @brief From FileSystemService::watchDirectory; copies share one watch. It ends at stop(), at the service's stop(), or when the last copy, the operation's own included, drops.
 */
class Watch {
public:
    ~Watch();
    /**
     * @brief Idempotent. No callback starts afterwards, except one already past its check on another thread.
     */
    void stop() const;
};
}
}
}

%template(FileOperationWatch) EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::Watch, EntropyEngine::Core::FileSystem::FileErrorInfo>;
#if defined(SWIGPYTHON)
%feature("kwargs", "0");
#endif
#if defined(SWIGPYTHON)
%feature("kwargs");
#endif
