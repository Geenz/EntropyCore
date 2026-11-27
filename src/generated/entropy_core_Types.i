#if defined(SWIGCSHARP)
%module EntropyCoreTypes
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_Types
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_Types_exitRuntime
%}
#endif

#define VOLARY_SPAN_DELETE_IMPORTED
%include "entropy_core.i"
%import "entropy_core_runtime.i"
%import "entropy_core_Operation.i"
#ifdef SWIGC
#undef %mangle
#define %mangle(Type...) entropy_core_ ## #@Type
#define VOLARY_C_HEADER_IMPORTED
%insert("cheader") %{
#include "entropy_core_runtime.h"
#include "entropy_core_Operation.h"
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
namespace FileSystem {
typedef std::chrono::system_clock::time_point TimePoint;
}
}
}

namespace EntropyEngine {
namespace Core {
namespace FileSystem {
enum class FileError : int {
    None = 0,
    FileNotFound = 1,
    AccessDenied = 2,
    DiskFull = 3,
    InvalidPath = 4,
    IOError = 5,
    NetworkError = 6,
    Timeout = 7,
    Conflict = 8,
    Unsupported = 9,
    Unknown = 10,
};
}
}
}

namespace EntropyEngine {
namespace Core {
namespace FileSystem {
enum class FileType : int {
    File = 0,
    Directory = 1,
};
}
}
}

%optional_proxy(EntropyEngine::Core::FileSystem::Metadata, entropy_core_EntropyEngineCoreFileSystemMetadataOptional)
%optional_value(std::chrono::system_clock::time_point, long long, long, entropy_core_StdChronoTimePointStdChronoSystemClockOptional, volaryNanoseconds, volaryTimePoint<std::chrono::system_clock::time_point>)
%newobject EntropyEngine::Core::FileSystem::BatchItem::data;
%attribute_custom(EntropyEngine::Core::FileSystem::BatchItem, %arg(::std::vector<uint8_t>), data, data, data, %arg(new ::std::vector<uint8_t>(self_->data)), %arg(self_->data = *val_))
namespace EntropyEngine {
namespace Core {
namespace FileSystem {
struct BatchItem {
public:
    BatchItem();
    ~BatchItem();
    std::string path;
%apply Pointer NONNULL { ::std::vector<uint8_t> *data };
};
}
}
}

%typemap(check) ::std::vector<uint8_t> *data;
%newobject EntropyEngine::Core::FileSystem::BatchResult::perFile;
%attribute_custom(EntropyEngine::Core::FileSystem::BatchResult, %arg(::std::vector< EntropyEngine::Core::FileSystem::FileErrorInfo>), perFile, perFile, perFile, %arg(new ::std::vector< EntropyEngine::Core::FileSystem::FileErrorInfo>(self_->perFile)), %arg(self_->perFile = *val_))
namespace EntropyEngine {
namespace Core {
namespace FileSystem {
/**
 * @brief One entry per item, in item order; code None means that item was committed.
 */
struct BatchResult {
public:
    BatchResult();
    ~BatchResult();
%apply Pointer NONNULL { ::std::vector< EntropyEngine::Core::FileSystem::FileErrorInfo> *perFile };
};
}
}
}

%typemap(check) ::std::vector< EntropyEngine::Core::FileSystem::FileErrorInfo> *perFile;
namespace EntropyEngine {
namespace Core {
namespace FileSystem {
/**
 * @brief Identity plus last change of an entry; equal stamps mean unchanged.
 */
struct ChangeStamp {
public:
    ChangeStamp();
    ~ChangeStamp();
    unsigned long long fileId;
    long long modifiedNs;
    unsigned long long size;
};
}
}
}

namespace EntropyEngine {
namespace Core {
namespace FileSystem {
struct DirectoryEntry {
public:
    DirectoryEntry();
    ~DirectoryEntry();
    std::string name;
    ::EntropyEngine::Core::FileSystem::FileType type;
    ::std::optional< EntropyEngine::Core::FileSystem::Metadata> details;
};
}
}
}

namespace EntropyEngine {
namespace Core {
namespace FileSystem {
struct Done {
public:
    Done();
    ~Done();
};
}
}
}

namespace EntropyEngine {
namespace Core {
namespace FileSystem {
struct FileErrorInfo {
public:
    FileErrorInfo();
    ~FileErrorInfo();
    ::EntropyEngine::Core::FileSystem::FileError code;
    std::string message;
    ::std::optional< std::error_code> systemError;
    std::string path;
};
}
}
}

namespace EntropyEngine {
namespace Core {
namespace FileSystem {
/**
 * @brief pageSize 0 is treated as 1.
 */
struct ListOptions {
public:
    ListOptions();
    ~ListOptions();
    unsigned long long pageSize;
    bool withDetails;
    bool sortByName;
};
}
}
}

%newobject EntropyEngine::Core::FileSystem::ListPage::entries;
%attribute_custom(EntropyEngine::Core::FileSystem::ListPage, %arg(::std::vector< EntropyEngine::Core::FileSystem::DirectoryEntry>), entries, entries, entries, %arg(new ::std::vector< EntropyEngine::Core::FileSystem::DirectoryEntry>(self_->entries)), %arg(self_->entries = *val_))
%newobject EntropyEngine::Core::FileSystem::ListPage::token;
%attribute_custom(EntropyEngine::Core::FileSystem::ListPage, %arg(::EntropyEngine::Core::FileSystem::PageToken), token, token, token, %arg(new ::EntropyEngine::Core::FileSystem::PageToken(self_->token)), %arg(self_->token = *val_))
%newobject EntropyEngine::Core::FileSystem::ListPage::next;
%attribute_custom(EntropyEngine::Core::FileSystem::ListPage, %arg(::EntropyEngine::Core::FileSystem::PageToken), next, next, next, %arg(new ::EntropyEngine::Core::FileSystem::PageToken(self_->next)), %arg(self_->next = *val_))
namespace EntropyEngine {
namespace Core {
namespace FileSystem {
struct ListPage {
public:
    ListPage();
    ~ListPage();
    unsigned long long pageNumber;
    unsigned long long pageCount;
%apply Pointer NONNULL { ::std::vector< EntropyEngine::Core::FileSystem::DirectoryEntry> *entries };
%apply Pointer NONNULL { ::EntropyEngine::Core::FileSystem::PageToken *token };
%apply Pointer NONNULL { ::EntropyEngine::Core::FileSystem::PageToken *next };
};
}
}
}

%typemap(check) ::std::vector< EntropyEngine::Core::FileSystem::DirectoryEntry> *entries;
%typemap(check) ::EntropyEngine::Core::FileSystem::PageToken *token;
%typemap(check) ::EntropyEngine::Core::FileSystem::PageToken *next;
%newobject EntropyEngine::Core::FileSystem::Metadata::stamp;
%attribute_custom(EntropyEngine::Core::FileSystem::Metadata, %arg(::EntropyEngine::Core::FileSystem::ChangeStamp), stamp, stamp, stamp, %arg(new ::EntropyEngine::Core::FileSystem::ChangeStamp(self_->stamp)), %arg(self_->stamp = *val_))
namespace EntropyEngine {
namespace Core {
namespace FileSystem {
struct Metadata {
public:
    Metadata();
    ~Metadata();
    ::EntropyEngine::Core::FileSystem::FileType type;
    unsigned long long size;
    ::std::optional<EntropyEngine::Core::FileSystem::TimePoint> modified;
    ::std::optional<EntropyEngine::Core::FileSystem::TimePoint> accessed;
    bool readOnly;
%apply Pointer NONNULL { ::EntropyEngine::Core::FileSystem::ChangeStamp *stamp };
};
}
}
}

%typemap(check) ::EntropyEngine::Core::FileSystem::ChangeStamp *stamp;
namespace EntropyEngine {
namespace Core {
namespace FileSystem {
struct MetadataUpdate {
public:
    MetadataUpdate();
    ~MetadataUpdate();
    ::std::optional<EntropyEngine::Core::FileSystem::TimePoint> modified;
    ::std::optional<EntropyEngine::Core::FileSystem::TimePoint> accessed;
    ::std::optional<bool> readOnly;
};
}
}
}

#if defined(SWIGC)
%newobject EntropyEngine::Core::FileSystem::PageToken::atPage;
#endif
namespace EntropyEngine {
namespace Core {
namespace FileSystem {
class PageToken {
public:
    ~PageToken();
    bool valid() const noexcept;
    unsigned long long page() const noexcept;
    unsigned long long pageCount() const noexcept;
    /**
     * @brief Jumps to page n of the same listing in O(1); the result is invalid when n is out of range.
     */
    ::EntropyEngine::Core::FileSystem::PageToken atPage(unsigned long long page) const;
};
}
}
}

namespace EntropyEngine {
namespace Core {
namespace FileSystem {
struct ReadOptions {
public:
    ReadOptions();
    ~ReadOptions();
    unsigned long long offset;
    ::std::optional<size_t> length;
};
}
}
}

namespace EntropyEngine {
namespace Core {
namespace FileSystem {
struct WriteOptions {
public:
    WriteOptions();
    ~WriteOptions();
    bool createParents;
};
}
}
}

%template(FileOperationBatchResult) EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::BatchResult, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationChangeStamp) EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::ChangeStamp, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationDone) EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::Done, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationListPage) EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::ListPage, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationMetadata) EntropyEngine::Core::Concurrency::Operation< EntropyEngine::Core::FileSystem::Metadata, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationDirectoryEntries) EntropyEngine::Core::Concurrency::Operation< std::vector< EntropyEngine::Core::FileSystem::DirectoryEntry>, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationBytes) EntropyEngine::Core::Concurrency::Operation< std::vector<uint8_t>, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationCount) EntropyEngine::Core::Concurrency::Operation<uint64_t, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationStateChangeStamp) EntropyEngine::Core::Concurrency::OperationState< EntropyEngine::Core::FileSystem::ChangeStamp, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationStateDone) EntropyEngine::Core::Concurrency::OperationState< EntropyEngine::Core::FileSystem::Done, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationStateMetadata) EntropyEngine::Core::Concurrency::OperationState< EntropyEngine::Core::FileSystem::Metadata, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationStateDirectoryEntries) EntropyEngine::Core::Concurrency::OperationState< std::vector< EntropyEngine::Core::FileSystem::DirectoryEntry>, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationStateBytes) EntropyEngine::Core::Concurrency::OperationState< std::vector<uint8_t>, EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(FileOperationStateCount) EntropyEngine::Core::Concurrency::OperationState<uint64_t, EntropyEngine::Core::FileSystem::FileErrorInfo>;
#if defined(SWIGPYTHON)
%feature("kwargs", "0");
#endif
%defaultdtor std::vector< EntropyEngine::Core::FileSystem::BatchItem>;
%template(EntropyEngineCoreFileSystemBatchItemVector) std::vector< EntropyEngine::Core::FileSystem::BatchItem>;
%defaultdtor std::vector< EntropyEngine::Core::FileSystem::DirectoryEntry>;
%template(EntropyEngineCoreFileSystemDirectoryEntryVector) std::vector< EntropyEngine::Core::FileSystem::DirectoryEntry>;
%defaultdtor std::vector< EntropyEngine::Core::FileSystem::FileErrorInfo>;
%template(EntropyEngineCoreFileSystemFileErrorInfoVector) std::vector< EntropyEngine::Core::FileSystem::FileErrorInfo>;
#if defined(SWIGPYTHON)
%feature("kwargs");
#endif
