#if defined(SWIGCSHARP)
%module EntropyCore
#else
%module entropy_core_functions
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_functions_exitRuntime
%}
#endif

#define VOLARY_SPAN_DELETE_IMPORTED
#define VOLARY_PENDING_OWNER
%include "entropy_core.i"
%import "entropy_core_runtime.i"
%import "entropy_core_CoreCommon.i"
%import "entropy_core_EventBus.i"
%import "entropy_core_EntropyClass.i"
%import "entropy_core_MemoryTracker.i"
%import "entropy_core_RefObject.i"
%import "entropy_core_EntropyObject.i"
%import "entropy_core_HandleSlot.i"
%import "entropy_core_SlotPool.i"
%import "entropy_core_EntropyInterop.i"
%import "entropy_core_EntropyCore.i"
%import "entropy_core_EntropyService.i"
%import "entropy_core_EntropyServiceRegistry.i"
%import "entropy_core_EntropyApplication.i"
%import "entropy_core_Timer.i"
%import "entropy_core_TimerService.i"
%import "entropy_core_PlatformResourceUtils.i"
%import "entropy_core_GenericHandle.i"
%import "entropy_core_TypeID.i"
%import "entropy_core_Annotations.i"
%import "entropy_core_DirectedAcyclicGraph.i"
%import "entropy_core_AcyclicNodeHandle.i"
%import "entropy_core_INamed.i"
%import "entropy_core_DebugUtilities.i"
%import "entropy_core_CpuZoneProfiler.i"
%import "entropy_core_Debug.i"
%import "entropy_core_LogLevel.i"
%import "entropy_core_LogEntry.i"
%import "entropy_core_ILogSink.i"
%import "entropy_core_ConsoleSink.i"
%import "entropy_core_FileSink.i"
%import "entropy_core_Logger.i"
%import "entropy_core_WorkContractHandle.i"
%import "entropy_core_WorkGraphTypes.i"
%import "entropy_core_WorkContractGroup.i"
%import "entropy_core_WorkGraph.i"
%import "entropy_core_WorkGraphEvents.i"
%import "entropy_core_NodeStateManager.i"
%import "entropy_core_NodeScheduler.i"
%import "entropy_core_TimerResolution.i"
%import "entropy_core_SignalTree.i"
%import "entropy_core_IConcurrencyProvider.i"
%import "entropy_core_IWorkScheduler.i"
%import "entropy_core_WorkService.i"
%import "entropy_core_DirectScheduler.i"
%import "entropy_core_SpinningDirectScheduler.i"
%import "entropy_core_AdaptiveRankingScheduler.i"
%import "entropy_core_RandomScheduler.i"
%import "entropy_core_RoundRobinScheduler.i"
%import "entropy_core_Operation.i"
%import "entropy_core_Types.i"
%import "entropy_core_IBackend.i"
%import "entropy_core_MemoryBackend.i"
%import "entropy_core_LocalBackend.i"
%import "entropy_core_FileSystemService.i"
%import "entropy_core_Streams.i"
%import "entropy_core_Watch.i"
%import "entropy_core_LineEdit.i"
%import "entropy_core_SHA256.i"
#ifdef SWIGC
#undef %mangle
#define %mangle(Type...) entropy_core_ ## #@Type
#define VOLARY_C_HEADER_IMPORTED
%insert("cheader") %{
#include "entropy_core_runtime.h"
#include "entropy_core_CoreCommon.h"
#include "entropy_core_EventBus.h"
#include "entropy_core_EntropyClass.h"
#include "entropy_core_MemoryTracker.h"
#include "entropy_core_RefObject.h"
#include "entropy_core_EntropyObject.h"
#include "entropy_core_HandleSlot.h"
#include "entropy_core_SlotPool.h"
#include "entropy_core_EntropyInterop.h"
#include "entropy_core_EntropyCore.h"
#include "entropy_core_EntropyService.h"
#include "entropy_core_EntropyServiceRegistry.h"
#include "entropy_core_EntropyApplication.h"
#include "entropy_core_Timer.h"
#include "entropy_core_TimerService.h"
#include "entropy_core_PlatformResourceUtils.h"
#include "entropy_core_GenericHandle.h"
#include "entropy_core_TypeID.h"
#include "entropy_core_Annotations.h"
#include "entropy_core_DirectedAcyclicGraph.h"
#include "entropy_core_AcyclicNodeHandle.h"
#include "entropy_core_INamed.h"
#include "entropy_core_DebugUtilities.h"
#include "entropy_core_CpuZoneProfiler.h"
#include "entropy_core_Debug.h"
#include "entropy_core_LogLevel.h"
#include "entropy_core_LogEntry.h"
#include "entropy_core_ILogSink.h"
#include "entropy_core_ConsoleSink.h"
#include "entropy_core_FileSink.h"
#include "entropy_core_Logger.h"
#include "entropy_core_WorkContractHandle.h"
#include "entropy_core_WorkGraphTypes.h"
#include "entropy_core_WorkContractGroup.h"
#include "entropy_core_WorkGraph.h"
#include "entropy_core_WorkGraphEvents.h"
#include "entropy_core_NodeStateManager.h"
#include "entropy_core_NodeScheduler.h"
#include "entropy_core_TimerResolution.h"
#include "entropy_core_SignalTree.h"
#include "entropy_core_IConcurrencyProvider.h"
#include "entropy_core_IWorkScheduler.h"
#include "entropy_core_WorkService.h"
#include "entropy_core_DirectScheduler.h"
#include "entropy_core_SpinningDirectScheduler.h"
#include "entropy_core_AdaptiveRankingScheduler.h"
#include "entropy_core_RandomScheduler.h"
#include "entropy_core_RoundRobinScheduler.h"
#include "entropy_core_Operation.h"
#include "entropy_core_Types.h"
#include "entropy_core_IBackend.h"
#include "entropy_core_MemoryBackend.h"
#include "entropy_core_LocalBackend.h"
#include "entropy_core_FileSystemService.h"
#include "entropy_core_Streams.h"
#include "entropy_core_Watch.h"
#include "entropy_core_LineEdit.h"
#include "entropy_core_SHA256.h"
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
#ifdef SWIGC
VOLARY_C_CALLBACK_SLOT(3)
#endif
%shared_ptr(EntropyEngine::Core::FileSystem::IReadStream)
#ifdef SWIGC
%typemap(out) std::shared_ptr<EntropyEngine::Core::FileSystem::IReadStream>, std::shared_ptr<const EntropyEngine::Core::FileSystem::IReadStream> %{
  const auto& owner = *(&$1);
  $result = (owner ? new $1_ltype(owner) : nullptr);
%}
%typemap(out) const std::shared_ptr<EntropyEngine::Core::FileSystem::IReadStream>& %{
  $result = (*$1 ? new std::shared_ptr<EntropyEngine::Core::FileSystem::IReadStream>(*$1) : nullptr);
%}
%typemap(out) const std::shared_ptr<const EntropyEngine::Core::FileSystem::IReadStream>& %{
  $result = (*$1 ? new std::shared_ptr<const EntropyEngine::Core::FileSystem::IReadStream>(*$1) : nullptr);
%}
#endif
#ifdef SWIGPYTHON
VOLARY_SHARED_ELEMENT(EntropyEngine::Core::FileSystem::IReadStream)
#endif
%shared_ptr(EntropyEngine::Core::FileSystem::IWatch)
#ifdef SWIGC
%typemap(out) std::shared_ptr<EntropyEngine::Core::FileSystem::IWatch>, std::shared_ptr<const EntropyEngine::Core::FileSystem::IWatch> %{
  const auto& owner = *(&$1);
  $result = (owner ? new $1_ltype(owner) : nullptr);
%}
%typemap(out) const std::shared_ptr<EntropyEngine::Core::FileSystem::IWatch>& %{
  $result = (*$1 ? new std::shared_ptr<EntropyEngine::Core::FileSystem::IWatch>(*$1) : nullptr);
%}
%typemap(out) const std::shared_ptr<const EntropyEngine::Core::FileSystem::IWatch>& %{
  $result = (*$1 ? new std::shared_ptr<const EntropyEngine::Core::FileSystem::IWatch>(*$1) : nullptr);
%}
#endif
#ifdef SWIGPYTHON
VOLARY_SHARED_ELEMENT(EntropyEngine::Core::FileSystem::IWatch)
#endif
%shared_ptr(EntropyEngine::Core::FileSystem::IWriteStream)
#ifdef SWIGC
%typemap(out) std::shared_ptr<EntropyEngine::Core::FileSystem::IWriteStream>, std::shared_ptr<const EntropyEngine::Core::FileSystem::IWriteStream> %{
  const auto& owner = *(&$1);
  $result = (owner ? new $1_ltype(owner) : nullptr);
%}
%typemap(out) const std::shared_ptr<EntropyEngine::Core::FileSystem::IWriteStream>& %{
  $result = (*$1 ? new std::shared_ptr<EntropyEngine::Core::FileSystem::IWriteStream>(*$1) : nullptr);
%}
%typemap(out) const std::shared_ptr<const EntropyEngine::Core::FileSystem::IWriteStream>& %{
  $result = (*$1 ? new std::shared_ptr<const EntropyEngine::Core::FileSystem::IWriteStream>(*$1) : nullptr);
%}
#endif
#ifdef SWIGPYTHON
VOLARY_SHARED_ELEMENT(EntropyEngine::Core::FileSystem::IWriteStream)
#endif
#if defined(SWIGCSHARP) || defined(SWIGPYTHON)
%feature("director") EntropyEngine::Core::FileSystem::IWatch;
#endif
#ifdef SWIGC
%extend EntropyEngine::Core::FileSystem::IBackend {
    EntropyEngine::Core::EntropyObject *asEntropyObject() { return $self; }
}
#endif
%unrefobject EntropyEngine::Core::FileSystem::IBackend "static_cast<EntropyEngine::Core::EntropyObject*>($this)->release();";
VOLARY_COUNTED(EntropyEngine::Core::FileSystem::IBackend, EntropyEngine::Core::EntropyObject, retain)
VOLARY_REF(EntropyEngine::Core::RefObject, EntropyEngine::Core::FileSystem::IBackend, EntropyEngine::Core::EntropyObject, retain)
#ifdef SWIGC
%extend EntropyEngine::Core::FileSystem::IBackendHandler {
    EntropyEngine::Core::EntropyObject *asEntropyObject() { return $self; }
}
#endif
#if defined(SWIGCSHARP) || defined(SWIGPYTHON)
%feature("director") EntropyEngine::Core::FileSystem::IBackendHandler;
#endif
#if defined(SWIGCSHARP)
VOLARY_DIRECTOR_VALUE(EntropyEngine::Core::FileSystem::BackendResolution)
#endif
%unrefobject EntropyEngine::Core::FileSystem::IBackendHandler "static_cast<EntropyEngine::Core::EntropyObject*>($this)->release();";
VOLARY_COUNTED(EntropyEngine::Core::FileSystem::IBackendHandler, EntropyEngine::Core::EntropyObject, retain)
VOLARY_REF(EntropyEngine::Core::RefObject, EntropyEngine::Core::FileSystem::IBackendHandler, EntropyEngine::Core::EntropyObject, retain)
#ifdef SWIGC
%extend EntropyEngine::Core::FileSystem::FileSystemService {
    EntropyEngine::Core::EntropyService *asEntropyService() { return $self; }
}
#endif
#ifdef SWIGC
%extend EntropyEngine::Core::FileSystem::FileSystemService {
    EntropyEngine::Core::EntropyObject *asEntropyObject() { return $self; }
}
#endif
%unrefobject EntropyEngine::Core::FileSystem::FileSystemService "static_cast<EntropyEngine::Core::EntropyObject*>($this)->release();";
VOLARY_COUNTED(EntropyEngine::Core::FileSystem::FileSystemService, EntropyEngine::Core::EntropyObject, retain)
VOLARY_REF(EntropyEngine::Core::RefObject, EntropyEngine::Core::FileSystem::FileSystemService, EntropyEngine::Core::EntropyObject, retain)
#ifdef SWIGC
%extend EntropyEngine::Core::FileSystem::LocalBackend {
    EntropyEngine::Core::FileSystem::IBackend *asIBackend() { return $self; }
}
#endif
#ifdef SWIGC
%extend EntropyEngine::Core::FileSystem::LocalBackend {
    EntropyEngine::Core::EntropyObject *asEntropyObject() { return $self; }
}
#endif
%unrefobject EntropyEngine::Core::FileSystem::LocalBackend "static_cast<EntropyEngine::Core::EntropyObject*>($this)->release();";
VOLARY_COUNTED(EntropyEngine::Core::FileSystem::LocalBackend, EntropyEngine::Core::EntropyObject, retain)
VOLARY_REF(EntropyEngine::Core::RefObject, EntropyEngine::Core::FileSystem::LocalBackend, EntropyEngine::Core::EntropyObject, retain)
#ifdef SWIGC
%extend EntropyEngine::Core::FileSystem::LocalBackendHandler {
    EntropyEngine::Core::FileSystem::IBackendHandler *asIBackendHandler() { return $self; }
}
#endif
#ifdef SWIGC
%extend EntropyEngine::Core::FileSystem::LocalBackendHandler {
    EntropyEngine::Core::EntropyObject *asEntropyObject() { return $self; }
}
#endif
%unrefobject EntropyEngine::Core::FileSystem::LocalBackendHandler "static_cast<EntropyEngine::Core::EntropyObject*>($this)->release();";
VOLARY_COUNTED(EntropyEngine::Core::FileSystem::LocalBackendHandler, EntropyEngine::Core::EntropyObject, retain)
VOLARY_REF(EntropyEngine::Core::RefObject, EntropyEngine::Core::FileSystem::LocalBackendHandler, EntropyEngine::Core::EntropyObject, retain)
#ifdef SWIGC
%extend EntropyEngine::Core::FileSystem::MemoryBackend {
    EntropyEngine::Core::FileSystem::IBackend *asIBackend() { return $self; }
}
#endif
#ifdef SWIGC
%extend EntropyEngine::Core::FileSystem::MemoryBackend {
    EntropyEngine::Core::EntropyObject *asEntropyObject() { return $self; }
}
#endif
%unrefobject EntropyEngine::Core::FileSystem::MemoryBackend "static_cast<EntropyEngine::Core::EntropyObject*>($this)->release();";
VOLARY_COUNTED(EntropyEngine::Core::FileSystem::MemoryBackend, EntropyEngine::Core::EntropyObject, retain)
VOLARY_REF(EntropyEngine::Core::RefObject, EntropyEngine::Core::FileSystem::MemoryBackend, EntropyEngine::Core::EntropyObject, retain)
#ifdef SWIGC
%extend EntropyEngine::Core::FileSystem::MemoryBackendHandler {
    EntropyEngine::Core::FileSystem::IBackendHandler *asIBackendHandler() { return $self; }
}
#endif
#ifdef SWIGC
%extend EntropyEngine::Core::FileSystem::MemoryBackendHandler {
    EntropyEngine::Core::EntropyObject *asEntropyObject() { return $self; }
}
#endif
%unrefobject EntropyEngine::Core::FileSystem::MemoryBackendHandler "static_cast<EntropyEngine::Core::EntropyObject*>($this)->release();";
VOLARY_COUNTED(EntropyEngine::Core::FileSystem::MemoryBackendHandler, EntropyEngine::Core::EntropyObject, retain)
VOLARY_REF(EntropyEngine::Core::RefObject, EntropyEngine::Core::FileSystem::MemoryBackendHandler, EntropyEngine::Core::EntropyObject, retain)
%rename(FileSystemServiceConfig) EntropyEngine::Core::FileSystem::FileSystemService::Config;
%rename(LocalBackendConfig) EntropyEngine::Core::FileSystem::LocalBackend::Config;
%naturalvar EntropyEngine::Core::FileSystem::BackendRequest::backend;
%newobject EntropyEngine::Core::FileSystem::BackendRequest::error;
%attribute_custom(EntropyEngine::Core::FileSystem::BackendRequest, %arg(::EntropyEngine::Core::FileSystem::FileErrorInfo), error, error, error, %arg(new ::EntropyEngine::Core::FileSystem::FileErrorInfo(self_->error)), %arg(self_->error = *val_))
namespace EntropyEngine {
namespace Core {
namespace FileSystem {
struct BackendRequest {
public:
    BackendRequest();
    ~BackendRequest();
%apply const EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::IBackend>& NONNULL { const ::EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::IBackend> &backend };
    ::EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::IBackend> backend;
%typemap(check) const ::EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::IBackend> &backend;
%apply Pointer NONNULL { ::EntropyEngine::Core::FileSystem::FileErrorInfo *error };
};
}
}
}

%typemap(check) ::EntropyEngine::Core::FileSystem::FileErrorInfo *error;
%naturalvar EntropyEngine::Core::FileSystem::BackendResolution::backend;
%newobject EntropyEngine::Core::FileSystem::BackendResolution::error;
%attribute_custom(EntropyEngine::Core::FileSystem::BackendResolution, %arg(::EntropyEngine::Core::FileSystem::FileErrorInfo), error, error, error, %arg(new ::EntropyEngine::Core::FileSystem::FileErrorInfo(self_->error)), %arg(self_->error = *val_))
namespace EntropyEngine {
namespace Core {
namespace FileSystem {
struct BackendResolution {
public:
    BackendResolution();
    ~BackendResolution();
%apply const EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::IBackend>& NONNULL { const ::EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::IBackend> &backend };
    ::EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::IBackend> backend;
%typemap(check) const ::EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::IBackend> &backend;
    std::string path;
%apply Pointer NONNULL { ::EntropyEngine::Core::FileSystem::FileErrorInfo *error };
};
}
}
}

%typemap(check) ::EntropyEngine::Core::FileSystem::FileErrorInfo *error;
namespace EntropyEngine {
namespace Core {
namespace FileSystem {
struct Capabilities {
public:
    Capabilities();
    ~Capabilities();
    bool read;
    bool write;
    bool atomicWrite;
    bool streams;
    bool list;
    bool metadata;
    bool setMetadata;
    bool remove;
    bool rename;
    bool createFolder;
    bool copy;
    bool watch;
};
}
}
}

namespace EntropyEngine {
namespace Core {
namespace FileSystem {
/**
 * @brief Reads from position 0 onward. The service keeps at most one call outstanding; destroying it closes the file.
 */
class IReadStream {
public:
    virtual ~IReadStream();
};
}
}
}

namespace EntropyEngine {
namespace Core {
namespace FileSystem {
/**
 * @brief Backend half of a watch. stop() is idempotent and ends sink calls (one already running may finish); the destructor stops. Never called from inside the sink.
 */
class IWatch {
public:
#if defined(SWIGCSHARP) || defined(SWIGPYTHON)
    IWatch() noexcept;
#endif
    virtual ~IWatch();
    virtual void stop() = 0;
};
}
}
}

namespace EntropyEngine {
namespace Core {
namespace FileSystem {
/**
 * @brief Writes go to a sibling temp. The service keeps at most one call outstanding; destroying it unfinished removes the temp.
 */
class IWriteStream {
public:
    virtual ~IWriteStream();
};
}
}
}

#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::IBackend::type;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::IBackend::capabilities;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::IBackend::normalizeKey;
#endif
namespace EntropyEngine {
namespace Core {
namespace FileSystem {
/**
 * @brief Paths arrive backend-relative. Calls may run concurrently on any thread and must not wait on other filesystem operations; the base implementations fail with FileError::Unsupported.
 */
class IBackend : public ::EntropyEngine::Core::EntropyObject {
public:
    virtual ~IBackend();
    virtual std::string_view type() const noexcept = 0;
    virtual ::EntropyEngine::Core::FileSystem::Capabilities capabilities() const noexcept = 0;
    /**
     * @brief Writer-table key for path; the base returns path unchanged.
     */
    virtual std::string normalizeKey(std::string_view path) const;
};
}
}
}

#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::IBackendHandler::resolve;
#endif
namespace EntropyEngine {
namespace Core {
namespace FileSystem {
/**
 * @brief Ref-counted base with optional handle stamping and basic introspection
 *
 * EntropyObject
 *
 * Designed for safe sharing across module/language boundaries. Reference count operations are thread-safe. When stamped with a handle identity, the object can participate in owner/index/generation validation without coupling to a specific handle type.
 */
class IBackendHandler : public ::EntropyEngine::Core::EntropyObject {
public:
#if defined(SWIGCSHARP) || defined(SWIGPYTHON)
    IBackendHandler() noexcept;
#endif
    virtual ~IBackendHandler();
    /**
     * @brief path is the text after "scheme://", or the whole path for scheme-less paths. Called from any thread.
     */
    virtual ::EntropyEngine::Core::FileSystem::BackendResolution resolve(std::string_view path) = 0;
};
}
}
}

#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::FileSystemService::readFile;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::FileSystemService::writeFile;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::FileSystemService::writeBatch;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::FileSystemService::editFile;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::FileSystemService::openRead;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::FileSystemService::openWrite;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::FileSystemService::list;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::FileSystemService::listPage;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::FileSystemService::getMetadata;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::FileSystemService::setMetadata;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::FileSystemService::removeFile;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::FileSystemService::rename;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::FileSystemService::createFolder;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::FileSystemService::copyFile;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::FileSystemService::registerHandler;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::FileSystemService::requestBackend;
#endif
namespace EntropyEngine {
namespace Core {
namespace FileSystem {
/**
 * @brief Operations take plain paths: "scheme://rest" goes to that scheme's handler, any other path to the "file" handler. load() registers the built-in handlers; registerHandler and requestBackend are advanced calls.
 */
class FileSystemService : public ::EntropyEngine::Core::EntropyService {
public:
struct Config {
public:
    Config();
    ~Config();
    unsigned long long maxInFlight;
};
    FileSystemService(const ::EntropyEngine::Core::FileSystem::FileSystemService::Config& config);
    virtual ~FileSystemService();
    virtual void load();
    virtual void start();
    /**
     * @brief Belongs to the lifecycle owner and must run outside the service's executing contracts; calling it from that work is unsupported.
     */
    virtual void stop();
    /**
     * @brief Belongs to the lifecycle owner and must run outside the service's executing contracts; calling it from that work is unsupported.
     */
    virtual void unload();
    ::EntropyEngine::Core::Concurrency::Operation< std::vector<uint8_t>, EntropyEngine::Core::FileSystem::FileErrorInfo> readFile(std::string path, EntropyEngine::Core::FileSystem::ReadOptions options = {});
    /**
     * @brief Plain overwrite; fails Conflict at once while another operation writes the same path.
     */
    ::EntropyEngine::Core::Concurrency::Operation<uint64_t, EntropyEngine::Core::FileSystem::FileErrorInfo> writeFile(std::string path, std::vector<uint8_t> data, EntropyEngine::Core::FileSystem::WriteOptions options = {});
    /**
     * @brief Each item replaced all-or-nothing, errors per item in BatchResult::perFile. Conflict at once when any item's path is being written; InvalidPath at once when two items name the same file.
     */
    ::EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::BatchResult, EntropyEngine::Core::FileSystem::FileErrorInfo> writeBatch(::std::vector< EntropyEngine::Core::FileSystem::BatchItem> items, EntropyEngine::Core::FileSystem::WriteOptions options = {});
%apply SWIGTYPE NONNULL { std::function<bool(std::vector<unsigned char>&)> VOLARY_C_ARGUMENT(edit, 3) };
#if defined(SWIGC)
    /**
     * @brief Reads path and its stamp, runs edit, then replaces path unless the stamp changed (Conflict). An edit that returns false finishes Cancelled with nothing written.
     */
    ::EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::ChangeStamp, EntropyEngine::Core::FileSystem::FileErrorInfo> editFile(std::string path, std::function<bool(std::vector<unsigned char>&)> VOLARY_C_ARGUMENT(edit, 3));
#endif
%typemap(check) std::function<bool(std::vector<unsigned char>&)> VOLARY_C_ARGUMENT(edit, 3);
    ::EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::ReadStream, EntropyEngine::Core::FileSystem::FileErrorInfo> openRead(std::string path);
    /**
     * @brief The stream holds path's writer key until finish() or abort() runs or its last copy drops.
     */
    ::EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::WriteStream, EntropyEngine::Core::FileSystem::FileErrorInfo> openWrite(std::string path, EntropyEngine::Core::FileSystem::WriteOptions options = {});
    /**
     * @brief One enumerate pass cut into pages; the returned page's token.atPage(n) jumps to page n.
     */
    ::EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::ListPage, EntropyEngine::Core::FileSystem::FileErrorInfo> list(std::string path, EntropyEngine::Core::FileSystem::ListOptions options = {});
    /**
     * @brief Completes at once without touching a backend; an invalid token fails with InvalidPath.
     */
    ::EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::ListPage, EntropyEngine::Core::FileSystem::FileErrorInfo> listPage(::EntropyEngine::Core::FileSystem::PageToken token);
    ::EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::Metadata, EntropyEngine::Core::FileSystem::FileErrorInfo> getMetadata(std::string path);
    ::EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::Done, EntropyEngine::Core::FileSystem::FileErrorInfo> setMetadata(std::string path, EntropyEngine::Core::FileSystem::MetadataUpdate update);
    /**
     * @brief Removes a file; a missing path completes.
     */
    ::EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::Done, EntropyEngine::Core::FileSystem::FileErrorInfo> removeFile(std::string path);
    /**
     * @brief Conflict when to exists; both paths must resolve to the same backend.
     */
    ::EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::Done, EntropyEngine::Core::FileSystem::FileErrorInfo> rename(std::string from, std::string to);
    /**
     * @brief Creates missing parents; an existing folder completes.
     */
    ::EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::Done, EntropyEngine::Core::FileSystem::FileErrorInfo> createFolder(std::string path);
    /**
     * @brief Conflict when to exists; both paths must resolve to the same backend.
     */
    ::EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::Done, EntropyEngine::Core::FileSystem::FileErrorInfo> copyFile(std::string from, std::string to);
%apply EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::IBackendHandler> NONNULL { ::EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::IBackendHandler> handler };
    /**
     * @brief Advanced: serve scheme with handler. Conflict when the scheme already has one.
     */
    ::EntropyEngine::Core::FileSystem::BackendRequest registerHandler(std::string scheme, EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::IBackendHandler> handler);
%typemap(check) ::EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::IBackendHandler> handler;
    /**
     * @brief Advanced: the backend serving path, or an empty backend and the error.
     */
    ::EntropyEngine::Core::FileSystem::BackendRequest requestBackend(std::string path);
#if defined(SWIGC)
    using ::EntropyEngine::Core::EntropyObject::handleOwner;
    using ::EntropyEngine::Core::EntropyObject::handleIndex;
    using ::EntropyEngine::Core::EntropyObject::handleGeneration;
#endif
};
}
}
}

#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::LocalBackend::creationError;
#endif
namespace EntropyEngine {
namespace Core {
namespace FileSystem {
/**
 * @brief Unrooted (empty root): paths are OS paths, absolute or relative to the working directory. Rooted: paths are relative to root and cannot leave it; a root that fails to open is held in creationError() and fails every call.
 */
class LocalBackend : public ::EntropyEngine::Core::FileSystem::IBackend {
public:
struct Config {
public:
    Config();
    ~Config();
    std::string root;
};
    LocalBackend(const ::EntropyEngine::Core::FileSystem::LocalBackend::Config& config);
    virtual ~LocalBackend();
    bool rooted() const noexcept;
    ::EntropyEngine::Core::FileSystem::FileErrorInfo creationError() const noexcept;
};
}
}
}

namespace EntropyEngine {
namespace Core {
namespace FileSystem {
/**
 * @brief Serves one LocalBackend for every path of its scheme; the default constructor makes an unrooted backend.
 */
class LocalBackendHandler : public ::EntropyEngine::Core::FileSystem::IBackendHandler {
public:
%apply EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::LocalBackend> NONNULL { ::EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::LocalBackend> backend };
    LocalBackendHandler(::EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::LocalBackend> backend);
%typemap(check) ::EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::LocalBackend> backend;
    virtual ~LocalBackendHandler();
};
}
}
}

namespace EntropyEngine {
namespace Core {
namespace FileSystem {
/**
 * @brief Paths arrive backend-relative. Calls may run concurrently on any thread and must not wait on other filesystem operations; the base implementations fail with FileError::Unsupported.
 */
class MemoryBackend : public ::EntropyEngine::Core::FileSystem::IBackend {
public:
    MemoryBackend();
    virtual ~MemoryBackend();
};
}
}
}

namespace EntropyEngine {
namespace Core {
namespace FileSystem {
/**
 * @brief Serves one MemoryBackend for every path of its scheme; the default constructor makes a fresh backend.
 */
class MemoryBackendHandler : public ::EntropyEngine::Core::FileSystem::IBackendHandler {
public:
%apply EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::MemoryBackend> NONNULL { ::EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::MemoryBackend> backend };
    MemoryBackendHandler(::EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::MemoryBackend> backend);
%typemap(check) ::EntropyEngine::Core::RefObject< EntropyEngine::Core::FileSystem::MemoryBackend> backend;
    virtual ~MemoryBackendHandler();
};
}
}
}

%template(FileOperationIReadStream) EntropyEngine::Core::Concurrency::Operation< std::shared_ptr< EntropyEngine::Core::FileSystem::IReadStream>, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationIWatch) EntropyEngine::Core::Concurrency::Operation< std::shared_ptr< EntropyEngine::Core::FileSystem::IWatch>, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationIWriteStream) EntropyEngine::Core::Concurrency::Operation< std::shared_ptr< EntropyEngine::Core::FileSystem::IWriteStream>, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationStateIReadStream) EntropyEngine::Core::Concurrency::OperationState< std::shared_ptr< EntropyEngine::Core::FileSystem::IReadStream>, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationStateIWatch) EntropyEngine::Core::Concurrency::OperationState< std::shared_ptr< EntropyEngine::Core::FileSystem::IWatch>, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationStateIWriteStream) EntropyEngine::Core::Concurrency::OperationState< std::shared_ptr< EntropyEngine::Core::FileSystem::IWriteStream>, EntropyEngine::Core::FileSystem::FileErrorInfo>;
#if defined(SWIGPYTHON)
%feature("kwargs", "0");
#endif
#if defined(SWIGPYTHON)
%feature("kwargs");
#endif
