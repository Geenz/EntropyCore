#pragma SWIG nowarn=524

%{
#include "CoreCommon.h"
#include "Core/EventBus.h"
#include "Core/EntropyClass.h"
#include "Core/EntropyObject.h"
#include "Core/MemoryTracker.h"
#include "Core/RefObject.h"
#include "Core/HandleSlot.h"
#include "Core/SlotPool.h"
#include "Core/EntropyInterop.h"
#include "EntropyCore.h"
#include "Core/EntropyService.h"
#include "Core/EntropyServiceRegistry.h"
#include "Core/EntropyApplication.h"
#include "Core/Timer.h"
#include "Core/TimerService.h"
#include "VirtualFileSystem/PlatformResourceUtils.h"
#include "TypeSystem/GenericHandle.h"
#include "TypeSystem/TypeID.h"
#include "TypeSystem/Annotations.h"
#include "Graph/DirectedAcyclicGraph.h"
#include "Graph/AcyclicNodeHandle.h"
#include "Debug/INamed.h"
#include "Debug/DebugUtilities.h"
#include "Debug/CpuZoneProfiler.h"
#include "Debug/Debug.h"
#include "Logging/LogLevel.h"
#include "Logging/LogEntry.h"
#include "Logging/ILogSink.h"
#include "Logging/ConsoleSink.h"
#include "Logging/FileSink.h"
#include "Logging/Logger.h"
#include "Concurrency/WorkContractHandle.h"
#include "Concurrency/WorkContractGroup.h"
#include "Concurrency/WorkGraph.h"
#include "Concurrency/WorkGraphTypes.h"
#include "Concurrency/WorkGraphEvents.h"
#include "Concurrency/NodeStateManager.h"
#include "Concurrency/NodeScheduler.h"
#include "Concurrency/WorkService.h"
#include "Concurrency/TimerResolution.h"
#include "Concurrency/SignalTree.h"
#include "Concurrency/IConcurrencyProvider.h"
#include "Concurrency/IWorkScheduler.h"
#include "Concurrency/DirectScheduler.h"
#include "Concurrency/SpinningDirectScheduler.h"
#include "Concurrency/AdaptiveRankingScheduler.h"
#include "Concurrency/RandomScheduler.h"
#include "Concurrency/RoundRobinScheduler.h"
#include "Concurrency/Operation.h"
#include "FileSystem/Types.h"
#include "FileSystem/IBackend.h"
#include "FileSystem/MemoryBackend.h"
#include "FileSystem/LocalBackend.h"
#include "FileSystem/FileSystemService.h"
#include "FileSystem/Streams.h"
#include "FileSystem/Watch.h"
#include "FileSystem/LineEdit.h"
#include "Crypto/SHA256.h"
%}

#define VOLARY_PENDING_HOME EntropyCorePINVOKE
%{
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <exception>
#include <functional>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>
%}

%nodefaultctor;
%nodefaultdtor;
%allowexception;
#ifndef %arg
#define %arg(Arg...) Arg
#endif
#if defined(SWIGC)
#define VOLARY_C_ARGUMENT(name, slot) entropy_callback_##slot
#else
#define VOLARY_C_ARGUMENT(name, slot) name
#endif
#if defined(SWIGCSHARP) || defined(SWIGPYTHON)
%nodirector;
#endif

%include <exception.i>
%include <stdint.i>
%include <std_string.i>
%include <std_vector.i>
%include <std_shared_ptr.i>
%include <attribute.i>
%include <constraints.i>
#if defined(SWIGCSHARP)
%include <swiginterface.i>
#endif
#if defined(SWIGCSHARP) || defined(SWIGPYTHON)
%include <std_string_view.i>
%include <std_array.i>
#endif

#if defined(SWIGC)
// Lib/c ships no std_array.i, no std_string_view.i, and its SWIG_exception and NONNULL check do not leave the wrapper.
#undef SWIG_exception
#define SWIG_exception(code, msg) { SWIG_CException_Raise(code, msg); return $null; }
%{
#include <type_traits>
%}
namespace std {
    template<class T, size_t N> class array {
    public:
        array();
        ~array();
        size_t size() const;
        %extend {
            T get(size_t index) const {
                return $self->at(index);
            }

            void set(size_t index, const T& value) {
                $self->at(index) = value;
            }
        }
    };
}
%typemap(throws) std::out_of_range {
    throw;
}
%typemap(ctype) enum SWIGTYPE &, const enum SWIGTYPE & "$*resolved_type"
%typemap(in) const enum SWIGTYPE & ($*1_ltype nativeValue) {
    nativeValue = static_cast<$*1_ltype>($input);
    $1 = &nativeValue;
}
%typemap(out) enum SWIGTYPE &, const enum SWIGTYPE & {
    $result = static_cast<std::underlying_type_t<$*1_ltype>>(*$1);
}
%typemap(ctype) std::string_view "const char *"
%typemap(in) std::string_view {
    if ($input) {
        $1 = std::string_view($input);
    }
}
%typemap(out) std::string_view {
    $result = strdup(std::string($1).c_str());
}
%typemap(cxxintype, fragment="include_string") std::string_view "const std::string &"
%typemap(cxxin) std::string_view "$1.c_str()"
%typemap(cxxouttype, fragment="include_string") std::string_view "std::string"
%typemap(cxxout, noblock="1") std::string_view %{
    $result = std::string($cresult);
    free(const_cast<char*>($cresult));
%}
%typemap(check) Pointer NONNULL, SWIGTYPE &, SWIGTYPE &&, SWIGTYPE *self {
    if (!$1) {
        SWIG_exception(SWIG_NullReferenceError, "Received a NULL pointer.");
    }
}
#endif

// Durations cross as their own count; time points as signed nanoseconds since their clock's epoch, saturated.
%{
template <typename TimePoint>
long long volaryNanoseconds(const TimePoint& point) {
    using Duration = typename TimePoint::duration;
    const Duration lowest = std::chrono::duration_cast<Duration>((std::chrono::nanoseconds::min)());
    const Duration highest = std::chrono::duration_cast<Duration>((std::chrono::nanoseconds::max)());
    const Duration sinceEpoch = point.time_since_epoch();

    if (sinceEpoch < lowest) {
        return (std::numeric_limits<long long>::min)();
    }

    if (sinceEpoch > highest) {
        return (std::numeric_limits<long long>::max)();
    }

    return std::chrono::duration_cast<std::chrono::nanoseconds>(sinceEpoch).count();
}

template <typename TimePoint>
TimePoint volaryTimePoint(long long nanoseconds) {
    return TimePoint(std::chrono::duration_cast<typename TimePoint::duration>(std::chrono::nanoseconds(nanoseconds)));
}
%}

%define CHRONO_DURATION(TYPE)
%apply long long { TYPE };
%apply const long long & { const TYPE & };
#if defined(SWIGPYTHON)
%typemap(out) TYPE "$result = PyLong_FromLongLong($1.count());"
%typemap(out) const TYPE & "$result = PyLong_FromLongLong($1->count());"
#else
%typemap(out) TYPE "$result = $1.count();"
%typemap(out) const TYPE & "$result = $1->count();"
#endif
#if defined(SWIGC)
%typemap(in) const TYPE & ($*1_ltype nativeValue) {
    nativeValue = $*1_ltype($input);
    $1 = &nativeValue;
}
#endif
%enddef

%define CHRONO_TIME_POINT(TYPE)
%apply long long { TYPE };
%apply const long long & { const TYPE & };
#if defined(SWIGPYTHON)
%typemap(in) TYPE (long long count) {
    count = PyLong_AsLongLong($input);

    if (PyErr_Occurred()) {
        SWIG_fail;
    }

    $1 = volaryTimePoint<$1_ltype>(count);
}
%typemap(in) const TYPE & ($*1_ltype nativeValue, long long count) {
    count = PyLong_AsLongLong($input);

    if (PyErr_Occurred()) {
        SWIG_fail;
    }

    nativeValue = volaryTimePoint<$*1_ltype>(count);
    $1 = &nativeValue;
}
%typemap(out) TYPE "$result = PyLong_FromLongLong(volaryNanoseconds($1));"
%typemap(out) const TYPE & "$result = PyLong_FromLongLong(volaryNanoseconds(*$1));"
#else
%typemap(in) TYPE "$1 = volaryTimePoint<$1_ltype>($input);"
%typemap(in) const TYPE & ($*1_ltype nativeValue) {
    nativeValue = volaryTimePoint<$*1_ltype>($input);
    $1 = &nativeValue;
}
%typemap(out) TYPE "$result = volaryNanoseconds($1);"
%typemap(out) const TYPE & "$result = volaryNanoseconds(*$1);"
#endif
%enddef

CHRONO_DURATION(std::chrono::milliseconds)
CHRONO_DURATION(std::chrono::steady_clock::duration)
CHRONO_TIME_POINT(std::chrono::system_clock::time_point)
CHRONO_TIME_POINT(std::chrono::steady_clock::time_point)

// A byte enum crosses as unsigned char: C unsigned char, C# byte, Python int.
%define BYTE_ENUM(TYPE)
%apply unsigned char { TYPE };
%apply const unsigned char & { const TYPE & };
#if !defined(SWIGPYTHON)
%typemap(out) TYPE "$result = static_cast<unsigned char>($1);"
%typemap(out) const TYPE & "$result = static_cast<unsigned char>(*$1);"
#endif
#if defined(SWIGC)
%typemap(in) const TYPE & ($*1_ltype nativeValue) {
    nativeValue = static_cast<$*1_ltype>($input);
    $1 = &nativeValue;
}
#endif
#if defined(SWIGPYTHON)
VOLARY_BYTE_TRAITS(TYPE, TYPE)
VOLARY_BYTE_TRAITS(::TYPE, TYPE)
#endif
%enddef

// Container element traits under the name %template's own %traits_swigtype uses, so the stock pointer traits stay out.
#if defined(SWIGPYTHON)
%define VOLARY_BYTE_TRAITS(SPELLING, TYPE)
%fragment(SWIG_Traits_frag(SPELLING), "header", fragment="StdTraits", fragment=SWIG_AsVal_frag(unsigned char),
          fragment=SWIG_From_frag(unsigned char)) {
namespace swig {
template <> struct traits<TYPE> {
    typedef value_category category;

    static const char* type_name() {
        return #TYPE;
    }
};

template <> struct traits_asval<TYPE> {
    static int asval(PyObject* obj, TYPE* val) {
        unsigned char raw = 0;
        int res = SWIG_AsVal(unsigned char)(obj, &raw);

        if (SWIG_IsOK(res) && val) {
            *val = static_cast<TYPE>(raw);
        }

        return res;
    }
};

template <> struct traits_from<TYPE> {
    static PyObject* from(const TYPE& val) {
        return SWIG_From(unsigned char)(static_cast<unsigned char>(val));
    }
};
}
}
%enddef
#endif

BYTE_ENUM(std::byte)

// Native exceptions reach the caller as the host's matching exception; a Python override's exception keeps its class.
#if defined(SWIGPYTHON)
%define VOLARY_CATCH_HOST
    catch (Swig::DirectorException&) {
        SWIG_fail;
    }
%enddef
#else
%define VOLARY_CATCH_HOST
%enddef
#endif
// One shared out-of-line translator maps the in-flight exception exactly as SWIG_CATCH_STDEXCEPT does.
%{
static int SWIGUNUSED volaryTranslateException(std::string& message) {
    try {
        throw;
    } catch (const std::invalid_argument& e) {
        message = e.what();
        return SWIG_ValueError;
    } catch (const std::domain_error& e) {
        message = e.what();
        return SWIG_ValueError;
    } catch (const std::overflow_error& e) {
        message = e.what();
        return SWIG_OverflowError;
    } catch (const std::out_of_range& e) {
        message = e.what();
        return SWIG_IndexError;
    } catch (const std::length_error& e) {
        message = e.what();
        return SWIG_IndexError;
    } catch (const std::runtime_error& e) {
        message = e.what();
        return SWIG_RuntimeError;
    } catch (const std::bad_cast& e) {
        message = e.what();
        return SWIG_TypeError;
    } catch (const std::exception& e) {
        message = e.what();
        return SWIG_SystemError;
    } catch (...) {
        message = "unknown native exception";
        return SWIG_UnknownError;
    }
}
%}

%exception {
    try {
        $action
    }
    VOLARY_CATCH_HOST
    catch (...) {
        std::string volaryMessage;
        int volaryCode = volaryTranslateException(volaryMessage);
        SWIG_exception(volaryCode, volaryMessage.c_str());
    }
}

#undef SWIG_CATCH_STDEXCEPT
%define SWIG_CATCH_STDEXCEPT
    catch (const std::exception&) {
        std::string volaryMessage;
        int volaryCode = volaryTranslateException(volaryMessage);
        SWIG_exception(volaryCode, volaryMessage.c_str());
    }
%enddef

// By-value copies run outside $action, so the copy is caught here the way %exception catches the call.
#if defined(SWIGC)
%typemap(in) SWIGTYPE {
    if (!$input) {
        SWIG_exception(SWIG_NullReferenceError, "Received a NULL pointer.");
    }

    try {
        $1 = *($1_ltype *)$input;
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
        SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
}
%typemap(out) SWIGTYPE {
    try {
        $result = (SwigObj*)new $1_ltype($1);
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
        SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
}
#elif defined(SWIGCSHARP)
%typemap(in, canthrow=1) SWIGTYPE ($&1_type argp) {
    argp = ($&1_ltype)$input;

    if (!argp) {
        SWIG_CSharpSetPendingExceptionArgument(SWIG_CSharpArgumentNullException, "Attempt to dereference null $1_type", 0);
        return $null;
    }

    try {
        $1 = *argp;
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
        SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
}
%typemap(out, canthrow=1) SWIGTYPE {
    try {
        $result = new $1_ltype($1);
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
        SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
}
#elif defined(SWIGPYTHON)
%typemap(in) SWIGTYPE (void *argp = 0, int res = 0) {
    res = SWIG_ConvertPtr($input, &argp, $&descriptor, %convertptr_flags);

    if (!SWIG_IsOK(res)) {
        %argument_fail(res, "$type", $symname, $argnum);
    }

    if (!argp) {
        %argument_nullref("$type", $symname, $argnum);
    }

    try {
        $1 = *(%reinterpret_cast(argp, $&ltype));
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
        SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
}
%typemap(out, noblock=1) SWIGTYPE {
    try {
        %set_output(SWIG_NewPointerObj((new $1_ltype($1)), $&descriptor, SWIG_POINTER_OWN | %newpointer_flags));
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
        SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
}
#endif

// SWIG's helper (Lib/csharp/csharphead.swg) is dropped with SWIG_CSHARP_NO_EXCEPTION_HELPER and restated here with one
// pending state per unit: a managed callback fails in the seam that made it, and the call that ran it can be another seam's.
#if defined(SWIGCSHARP)
%insert(runtime) %{
typedef enum {
  SWIG_CSharpApplicationException,
  SWIG_CSharpArithmeticException,
  SWIG_CSharpDivideByZeroException,
  SWIG_CSharpIndexOutOfRangeException,
  SWIG_CSharpInvalidCastException,
  SWIG_CSharpInvalidOperationException,
  SWIG_CSharpIOException,
  SWIG_CSharpNullReferenceException,
  SWIG_CSharpOutOfMemoryException,
  SWIG_CSharpOverflowException,
  SWIG_CSharpSystemException
} SWIG_CSharpExceptionCodes;

typedef enum {
  SWIG_CSharpArgumentException,
  SWIG_CSharpArgumentNullException,
  SWIG_CSharpArgumentOutOfRangeException
} SWIG_CSharpExceptionArgumentCodes;

typedef void (SWIGSTDCALL* SWIG_CSharpExceptionCallback_t)(const char *);
typedef void (SWIGSTDCALL* SWIG_CSharpExceptionArgumentCallback_t)(const char *, const char *);

typedef struct {
  SWIG_CSharpExceptionCodes code;
  SWIG_CSharpExceptionCallback_t callback;
} SWIG_CSharpException_t;

typedef struct {
  SWIG_CSharpExceptionArgumentCodes code;
  SWIG_CSharpExceptionArgumentCallback_t callback;
} SWIG_CSharpExceptionArgument_t;

static SWIG_CSharpException_t SWIG_csharp_exceptions[] = {
  { SWIG_CSharpApplicationException, NULL },
  { SWIG_CSharpArithmeticException, NULL },
  { SWIG_CSharpDivideByZeroException, NULL },
  { SWIG_CSharpIndexOutOfRangeException, NULL },
  { SWIG_CSharpInvalidCastException, NULL },
  { SWIG_CSharpInvalidOperationException, NULL },
  { SWIG_CSharpIOException, NULL },
  { SWIG_CSharpNullReferenceException, NULL },
  { SWIG_CSharpOutOfMemoryException, NULL },
  { SWIG_CSharpOverflowException, NULL },
  { SWIG_CSharpSystemException, NULL }
};

static SWIG_CSharpExceptionArgument_t SWIG_csharp_exceptions_argument[] = {
  { SWIG_CSharpArgumentException, NULL },
  { SWIG_CSharpArgumentNullException, NULL },
  { SWIG_CSharpArgumentOutOfRangeException, NULL }
};

static void SWIGUNUSED SWIG_CSharpSetPendingException(SWIG_CSharpExceptionCodes code, const char *msg) {
  SWIG_CSharpExceptionCallback_t callback = SWIG_csharp_exceptions[SWIG_CSharpApplicationException].callback;
  if ((size_t)code < sizeof(SWIG_csharp_exceptions)/sizeof(SWIG_CSharpException_t)) {
    callback = SWIG_csharp_exceptions[code].callback;
  }
  callback(msg);
}

static void SWIGUNUSED SWIG_CSharpSetPendingExceptionArgument(SWIG_CSharpExceptionArgumentCodes code, const char *msg, const char *param_name) {
  SWIG_CSharpExceptionArgumentCallback_t callback = SWIG_csharp_exceptions_argument[SWIG_CSharpArgumentException].callback;
  if ((size_t)code < sizeof(SWIG_csharp_exceptions_argument)/sizeof(SWIG_CSharpExceptionArgument_t)) {
    callback = SWIG_csharp_exceptions_argument[code].callback;
  }
  callback(msg, param_name);
}
%}

%insert(runtime) %{
#ifdef __cplusplus
extern "C"
#endif
SWIGEXPORT void SWIGSTDCALL SWIGRegisterExceptionCallbacks_$module(
                                                SWIG_CSharpExceptionCallback_t applicationCallback,
                                                SWIG_CSharpExceptionCallback_t arithmeticCallback,
                                                SWIG_CSharpExceptionCallback_t divideByZeroCallback,
                                                SWIG_CSharpExceptionCallback_t indexOutOfRangeCallback,
                                                SWIG_CSharpExceptionCallback_t invalidCastCallback,
                                                SWIG_CSharpExceptionCallback_t invalidOperationCallback,
                                                SWIG_CSharpExceptionCallback_t ioCallback,
                                                SWIG_CSharpExceptionCallback_t nullReferenceCallback,
                                                SWIG_CSharpExceptionCallback_t outOfMemoryCallback,
                                                SWIG_CSharpExceptionCallback_t overflowCallback,
                                                SWIG_CSharpExceptionCallback_t systemCallback) {
  SWIG_csharp_exceptions[SWIG_CSharpApplicationException].callback = applicationCallback;
  SWIG_csharp_exceptions[SWIG_CSharpArithmeticException].callback = arithmeticCallback;
  SWIG_csharp_exceptions[SWIG_CSharpDivideByZeroException].callback = divideByZeroCallback;
  SWIG_csharp_exceptions[SWIG_CSharpIndexOutOfRangeException].callback = indexOutOfRangeCallback;
  SWIG_csharp_exceptions[SWIG_CSharpInvalidCastException].callback = invalidCastCallback;
  SWIG_csharp_exceptions[SWIG_CSharpInvalidOperationException].callback = invalidOperationCallback;
  SWIG_csharp_exceptions[SWIG_CSharpIOException].callback = ioCallback;
  SWIG_csharp_exceptions[SWIG_CSharpNullReferenceException].callback = nullReferenceCallback;
  SWIG_csharp_exceptions[SWIG_CSharpOutOfMemoryException].callback = outOfMemoryCallback;
  SWIG_csharp_exceptions[SWIG_CSharpOverflowException].callback = overflowCallback;
  SWIG_csharp_exceptions[SWIG_CSharpSystemException].callback = systemCallback;
}

#ifdef __cplusplus
extern "C"
#endif
SWIGEXPORT void SWIGSTDCALL SWIGRegisterExceptionArgumentCallbacks_$module(
                                                SWIG_CSharpExceptionArgumentCallback_t argumentCallback,
                                                SWIG_CSharpExceptionArgumentCallback_t argumentNullCallback,
                                                SWIG_CSharpExceptionArgumentCallback_t argumentOutOfRangeCallback) {
  SWIG_csharp_exceptions_argument[SWIG_CSharpArgumentException].callback = argumentCallback;
  SWIG_csharp_exceptions_argument[SWIG_CSharpArgumentNullException].callback = argumentNullCallback;
  SWIG_csharp_exceptions_argument[SWIG_CSharpArgumentOutOfRangeException].callback = argumentOutOfRangeCallback;
}
%}

%pragma(csharp) imclasscode=%{
  protected class SWIGExceptionHelper {

    public delegate void ExceptionDelegate(string message);
    public delegate void ExceptionArgumentDelegate(string message, string paramName);

    static ExceptionDelegate applicationDelegate = new ExceptionDelegate(SetPendingApplicationException);
    static ExceptionDelegate arithmeticDelegate = new ExceptionDelegate(SetPendingArithmeticException);
    static ExceptionDelegate divideByZeroDelegate = new ExceptionDelegate(SetPendingDivideByZeroException);
    static ExceptionDelegate indexOutOfRangeDelegate = new ExceptionDelegate(SetPendingIndexOutOfRangeException);
    static ExceptionDelegate invalidCastDelegate = new ExceptionDelegate(SetPendingInvalidCastException);
    static ExceptionDelegate invalidOperationDelegate = new ExceptionDelegate(SetPendingInvalidOperationException);
    static ExceptionDelegate ioDelegate = new ExceptionDelegate(SetPendingIOException);
    static ExceptionDelegate nullReferenceDelegate = new ExceptionDelegate(SetPendingNullReferenceException);
    static ExceptionDelegate outOfMemoryDelegate = new ExceptionDelegate(SetPendingOutOfMemoryException);
    static ExceptionDelegate overflowDelegate = new ExceptionDelegate(SetPendingOverflowException);
    static ExceptionDelegate systemDelegate = new ExceptionDelegate(SetPendingSystemException);

    static ExceptionArgumentDelegate argumentDelegate = new ExceptionArgumentDelegate(SetPendingArgumentException);
    static ExceptionArgumentDelegate argumentNullDelegate = new ExceptionArgumentDelegate(SetPendingArgumentNullException);
    static ExceptionArgumentDelegate argumentOutOfRangeDelegate = new ExceptionArgumentDelegate(SetPendingArgumentOutOfRangeException);

    [global::System.Runtime.InteropServices.DllImport("$dllimport", EntryPoint="SWIGRegisterExceptionCallbacks_$module")]
    public static extern void SWIGRegisterExceptionCallbacks_$module(
                                ExceptionDelegate applicationDelegate,
                                ExceptionDelegate arithmeticDelegate,
                                ExceptionDelegate divideByZeroDelegate,
                                ExceptionDelegate indexOutOfRangeDelegate,
                                ExceptionDelegate invalidCastDelegate,
                                ExceptionDelegate invalidOperationDelegate,
                                ExceptionDelegate ioDelegate,
                                ExceptionDelegate nullReferenceDelegate,
                                ExceptionDelegate outOfMemoryDelegate,
                                ExceptionDelegate overflowDelegate,
                                ExceptionDelegate systemExceptionDelegate);

    [global::System.Runtime.InteropServices.DllImport("$dllimport", EntryPoint="SWIGRegisterExceptionArgumentCallbacks_$module")]
    public static extern void SWIGRegisterExceptionCallbacksArgument_$module(
                                ExceptionArgumentDelegate argumentDelegate,
                                ExceptionArgumentDelegate argumentNullDelegate,
                                ExceptionArgumentDelegate argumentOutOfRangeDelegate);

    static void SetPendingApplicationException(string message) {
      SWIGPendingException.Set(new global::System.ApplicationException(message, SWIGPendingException.Retrieve()));
    }
    static void SetPendingArithmeticException(string message) {
      SWIGPendingException.Set(new global::System.ArithmeticException(message, SWIGPendingException.Retrieve()));
    }
    static void SetPendingDivideByZeroException(string message) {
      SWIGPendingException.Set(new global::System.DivideByZeroException(message, SWIGPendingException.Retrieve()));
    }
    static void SetPendingIndexOutOfRangeException(string message) {
      SWIGPendingException.Set(new global::System.IndexOutOfRangeException(message, SWIGPendingException.Retrieve()));
    }
    static void SetPendingInvalidCastException(string message) {
      SWIGPendingException.Set(new global::System.InvalidCastException(message, SWIGPendingException.Retrieve()));
    }
    static void SetPendingInvalidOperationException(string message) {
      SWIGPendingException.Set(new global::System.InvalidOperationException(message, SWIGPendingException.Retrieve()));
    }
    static void SetPendingIOException(string message) {
      SWIGPendingException.Set(new global::System.IO.IOException(message, SWIGPendingException.Retrieve()));
    }
    static void SetPendingNullReferenceException(string message) {
      SWIGPendingException.Set(new global::System.NullReferenceException(message, SWIGPendingException.Retrieve()));
    }
    static void SetPendingOutOfMemoryException(string message) {
      SWIGPendingException.Set(new global::System.OutOfMemoryException(message, SWIGPendingException.Retrieve()));
    }
    static void SetPendingOverflowException(string message) {
      SWIGPendingException.Set(new global::System.OverflowException(message, SWIGPendingException.Retrieve()));
    }
    static void SetPendingSystemException(string message) {
      SWIGPendingException.Set(new global::System.SystemException(message, SWIGPendingException.Retrieve()));
    }

    static void SetPendingArgumentException(string message, string paramName) {
      SWIGPendingException.Set(new global::System.ArgumentException(message, paramName, SWIGPendingException.Retrieve()));
    }
    static void SetPendingArgumentNullException(string message, string paramName) {
      global::System.Exception e = SWIGPendingException.Retrieve();
      if (e != null) message = message + " Inner Exception: " + e.Message;
      SWIGPendingException.Set(new global::System.ArgumentNullException(paramName, message));
    }
    static void SetPendingArgumentOutOfRangeException(string message, string paramName) {
      global::System.Exception e = SWIGPendingException.Retrieve();
      if (e != null) message = message + " Inner Exception: " + e.Message;
      SWIGPendingException.Set(new global::System.ArgumentOutOfRangeException(paramName, message));
    }

    static SWIGExceptionHelper() {
      SWIGRegisterExceptionCallbacks_$module(
                                applicationDelegate,
                                arithmeticDelegate,
                                divideByZeroDelegate,
                                indexOutOfRangeDelegate,
                                invalidCastDelegate,
                                invalidOperationDelegate,
                                ioDelegate,
                                nullReferenceDelegate,
                                outOfMemoryDelegate,
                                overflowDelegate,
                                systemDelegate);

      SWIGRegisterExceptionCallbacksArgument_$module(
                                argumentDelegate,
                                argumentNullDelegate,
                                argumentOutOfRangeDelegate);
    }
  }

  protected static SWIGExceptionHelper swigExceptionHelper = new SWIGExceptionHelper();
%}

#ifdef VOLARY_PENDING_OWNER
%pragma(csharp) imclasscode=%{
  public class SWIGSharedPendingException {
    [global::System.ThreadStatic]
    private static global::System.Exception pendingException = null;
    private static int numExceptionsPending = 0;
    private static global::System.Object exceptionsLock = null;

    public static bool Pending {
      get {
        bool pending = false;
        if (numExceptionsPending > 0)
          if (pendingException != null)
            pending = true;
        return pending;
      }
    }

    public static void Set(global::System.Exception e) {
      if (pendingException != null)
        throw new global::System.ApplicationException("FATAL: An earlier pending exception from unmanaged code was missed and thus not thrown (" + pendingException.ToString() + ")", e);
      pendingException = e;
      lock(exceptionsLock) {
        numExceptionsPending++;
      }
    }

    public static global::System.Exception Retrieve() {
      global::System.Exception e = null;
      if (numExceptionsPending > 0) {
        if (pendingException != null) {
          e = pendingException;
          pendingException = null;
          lock(exceptionsLock) {
            numExceptionsPending--;
          }
        }
      }
      return e;
    }

    static SWIGSharedPendingException() {
      exceptionsLock = new global::System.Object();
    }
  }
%}
#endif

%define VOLARY_PENDING_FORWARDER(HOME)
%pragma(csharp) imclasscode=%{
  public class SWIGPendingException {
    public static bool Pending {
      get { return HOME.SWIGSharedPendingException.Pending; }
    }

    public static void Set(global::System.Exception e) {
      HOME.SWIGSharedPendingException.Set(e);
    }

    public static global::System.Exception Retrieve() {
      return HOME.SWIGSharedPendingException.Retrieve();
    }
  }
%}
%enddef
VOLARY_PENDING_FORWARDER(VOLARY_PENDING_HOME)
#endif

// A C# override's exception must not unwind native frames; SWIGPendingException carries it to the outer call.
#if defined(SWIGCSHARP)
%pragma(csharp) imclasscode=%{
  internal static T DirectorCall<T>(global::System.Func<T> call) {
    try {
      return call();
    } catch (global::System.Exception error) {
      if (!SWIGPendingException.Pending) {
        SWIGPendingException.Set(error);
      }

      return default(T);
    }
  }
%}
%typemap(csdirectorout) void "$imclassname.DirectorCall<object>(() => { $cscall; return null; })"
%define VOLARY_DIRECTOR_SCALAR(TYPE)
%typemap(csdirectorout) TYPE "$imclassname.DirectorCall(() => $cscall)"
%enddef
// The override's result is copied inside a call that holds its proxy, so a collected proxy is never read.
%define VOLARY_DIRECTOR_VALUE(TYPE)
%rename(SwigDirectorCopy) TYPE::swigDirectorCopy;
%csmethodmodifiers TYPE::swigDirectorCopy "internal";
%extend TYPE {
    TYPE* swigDirectorCopy() const {
        return new TYPE(*$self);
    }
}
%typemap(csdirectorout) TYPE %{$imclassname.DirectorCall(() => {
      var volaryResult = $cscall ?? throw new global::System.ArgumentNullException("result", "an override returned null");
      return $&csclassname.getCPtr(volaryResult.SwigDirectorCopy()).Handle;
    })%}
%typemap(directorout) TYPE %{
  if (!$input) {
    return $null;
  }

  std::unique_ptr<$1_ltype> volaryCopy(($&1_ltype)$input);
  $result = *volaryCopy;
%}
%enddef
#endif

// REF<TYPE> crosses as the TYPE proxy and the proxy owns one reference (the %shared_ptr shape for intrusive counts).
// Borrowed TYPE* and TYPE& results take a reference; %newobject results already carry the one they hand over.
#if defined(SWIGPYTHON)
%define VOLARY_REF(REF, TYPE, OWNER, RETAIN)
%naturalvar REF<TYPE>;
%template() REF<TYPE>;
%typemap(in) REF<TYPE> (void* argp = 0, int res = 0) {
    res = SWIG_ConvertPtr($input, &argp, $descriptor(TYPE*), 0);

    if (!SWIG_IsOK(res)) {
        %argument_fail(res, "TYPE", $symname, $argnum);
    }

    TYPE* object = %reinterpret_cast(argp, TYPE*);

    if (object) {
        static_cast<const OWNER*>(object)->RETAIN();
    }

    $1 = REF<TYPE>(object);
}
%typemap(in) const REF<TYPE>& (void* argp = 0, int res = 0, REF<TYPE> temp) {
    res = SWIG_ConvertPtr($input, &argp, $descriptor(TYPE*), 0);

    if (!SWIG_IsOK(res)) {
        %argument_fail(res, "TYPE", $symname, $argnum);
    }

    TYPE* object = %reinterpret_cast(argp, TYPE*);

    if (object) {
        static_cast<const OWNER*>(object)->RETAIN();
    }

    temp = REF<TYPE>(object);
    $1 = &temp;
}
%typemap(check) REF<TYPE> NONNULL {
    if (!$1.get()) {
        SWIG_exception(SWIG_NullReferenceError, "Received a NULL pointer.");
    }
}
%typemap(check) const REF<TYPE>& NONNULL {
    if (!$1->get()) {
        SWIG_exception(SWIG_NullReferenceError, "Received a NULL pointer.");
    }
}
%fragment("VolaryRefTraits_" #TYPE, "header", fragment="StdTraits") {
namespace swig {
template <> struct traits_from<REF<TYPE> > {
    static PyObject* from(const REF<TYPE>& value) {
        TYPE* object = value.get();

        if (object) {
            static_cast<const OWNER*>(object)->RETAIN();
        }

        return SWIG_NewPointerObj(object, $descriptor(TYPE*), SWIG_POINTER_OWN);
    }
};

template <> struct traits_asptr<REF<TYPE> > {
    static int asptr(PyObject* obj, REF<TYPE>** val) {
        void* argp = 0;
        int res = SWIG_ConvertPtr(obj, &argp, $descriptor(TYPE*), 0);

        if (SWIG_IsOK(res) && val) {
            TYPE* object = reinterpret_cast<TYPE*>(argp);

            if (object) {
                static_cast<const OWNER*>(object)->RETAIN();
            }

            *val = new REF<TYPE>(object);
            res = SWIG_AddNewMask(res);
        }

        return res;
    }
};
}
}
%fragment("VolaryRefTraits_" #TYPE);
%typemap(typecheck, precedence=SWIG_TYPECHECK_POINTER) REF<TYPE>, const REF<TYPE>& {
    void* vptr = 0;
    $1 = SWIG_CheckState(SWIG_ConvertPtr($input, &vptr, $descriptor(TYPE*), 0));
}
%typemap(out) REF<TYPE> {
    TYPE* object = $1.get();

    if (object) {
        static_cast<const OWNER*>(object)->RETAIN();
    }

    %set_output(SWIG_NewPointerObj(%as_voidptr(object), $descriptor(TYPE*), SWIG_POINTER_OWN | %newpointer_flags));
}
%typemap(out) const REF<TYPE>& {
    TYPE* object = $1->get();

    if (object) {
        static_cast<const OWNER*>(object)->RETAIN();
    }

    %set_output(SWIG_NewPointerObj(%as_voidptr(object), $descriptor(TYPE*), SWIG_POINTER_OWN | %newpointer_flags));
}
%enddef
%define VOLARY_COUNTED(TYPE, OWNER, RETAIN)
%typemap(out) TYPE*, TYPE&, const TYPE*, const TYPE& {
    if ($1 && !$owner) {
        static_cast<const OWNER*>($1)->RETAIN();
    }

    // $owner carries SWIG_POINTER_NEW for a constructor, which must not build a shadow proxy.
    %set_output(SWIG_NewPointerObj(%as_voidptr($1), $descriptor(TYPE*), SWIG_POINTER_OWN | $owner | %newpointer_flags));
}
%enddef
// A std::shared_ptr<TYPE> container element converts through the %shared_ptr proxy, as REF elements do above.
%define VOLARY_SHARED_ELEMENT(TYPE)
%fragment("VolarySharedTraits_" #TYPE, "header", fragment="StdTraits") {
namespace swig {
template <> struct traits_from<std::shared_ptr<TYPE> > {
    static PyObject* from(const std::shared_ptr<TYPE>& value) {
        return SWIG_NewPointerObj(new std::shared_ptr<TYPE>(value), $descriptor(std::shared_ptr<TYPE>*), SWIG_POINTER_OWN);
    }
};

template <> struct traits_asptr<std::shared_ptr<TYPE> > {
    static int asptr(PyObject* obj, std::shared_ptr<TYPE>** val) {
        void* argp = 0;
        int res = SWIG_ConvertPtr(obj, &argp, $descriptor(std::shared_ptr<TYPE>*), 0);

        if (SWIG_IsOK(res) && val) {
            *val = new std::shared_ptr<TYPE>();

            if (argp) {
                **val = *reinterpret_cast<std::shared_ptr<TYPE>*>(argp);
            }

            res = SWIG_AddNewMask(res);
        }

        return res;
    }
};
}
}
%fragment("VolarySharedTraits_" #TYPE);
%enddef
#elif defined(SWIGCSHARP)
%define VOLARY_REF(REF, TYPE, OWNER, RETAIN)
%naturalvar REF<TYPE>;
%template() REF<TYPE>;
%typemap(ctype) REF<TYPE>, const REF<TYPE>& "void *"
%typemap(imtype, out="global::System.IntPtr") REF<TYPE>, const REF<TYPE>& "global::System.Runtime.InteropServices.HandleRef"
%typemap(cstype) REF<TYPE>, const REF<TYPE>& "$typemap(cstype, TYPE*)"
%typemap(csin) REF<TYPE>, const REF<TYPE>& "$typemap(cstype, TYPE*).getCPtr($csinput)"
%typemap(in) REF<TYPE> %{
    if ($input) {
        static_cast<const OWNER*>((TYPE*)$input)->RETAIN();
    }

    $1 = REF<TYPE>((TYPE*)$input);
%}
%typemap(in) const REF<TYPE>& (REF<TYPE> temp) %{
    if ($input) {
        static_cast<const OWNER*>((TYPE*)$input)->RETAIN();
    }

    temp = REF<TYPE>((TYPE*)$input);
    $1 = &temp;
%}
%typemap(check, canthrow=1) REF<TYPE> NONNULL {
    if (!$1.get()) {
        SWIG_exception(SWIG_NullReferenceError, "Received a NULL pointer.");
    }
}
%typemap(check, canthrow=1) const REF<TYPE>& NONNULL {
    if (!$1->get()) {
        SWIG_exception(SWIG_NullReferenceError, "Received a NULL pointer.");
    }
}
%typemap(out) REF<TYPE> %{
    if ($1.get()) {
        static_cast<const OWNER*>($1.get())->RETAIN();
    }

    $result = (void*)$1.get();
%}
%typemap(out) const REF<TYPE>& %{
    if ($1->get()) {
        static_cast<const OWNER*>($1->get())->RETAIN();
    }

    $result = (void*)$1->get();
%}
%typemap(csout, excode=SWIGEXCODE) REF<TYPE>, const REF<TYPE>& {
    global::System.IntPtr cPtr = $imcall;$excode
    $typemap(cstype, TYPE*) ret = null;

    if (cPtr != global::System.IntPtr.Zero) {
      ret = new $typemap(cstype, TYPE*)(cPtr, true);
    }

    return ret;
  }
%typemap(csvarout, excode=SWIGEXCODE2) REF<TYPE>, const REF<TYPE>& %{
    get {
      global::System.IntPtr cPtr = $imcall;$excode
      $typemap(cstype, TYPE*) ret = null;

      if (cPtr != global::System.IntPtr.Zero) {
        ret = new $typemap(cstype, TYPE*)(cPtr, true);
      }

      return ret;
    } %}
%enddef
%define VOLARY_COUNTED(TYPE, OWNER, RETAIN)
%typemap(out) TYPE*, TYPE&, const TYPE*, const TYPE& %{
    if ($1 && !$owner) {
        static_cast<const OWNER*>($1)->RETAIN();
    }

    $result = (void*)$1;
%}
%typemap(csout, excode=SWIGEXCODE) TYPE*, TYPE&, const TYPE*, const TYPE& {
    global::System.IntPtr cPtr = $imcall;$excode
    $typemap(cstype, TYPE*) ret = null;

    if (cPtr != global::System.IntPtr.Zero) {
      ret = new $typemap(cstype, TYPE*)(cPtr, true);
    }

    return ret;
  }
%enddef
#elif defined(SWIGC)
%define VOLARY_REF(REF, TYPE, OWNER, RETAIN)
%naturalvar REF<TYPE>;
%template() REF<TYPE>;
%typemap(ctype) REF<TYPE>, const REF<TYPE>& "$typemap(ctype, TYPE*)"
%typemap(in) REF<TYPE> %{
    if ($input) {
        static_cast<const OWNER*>((TYPE*)$input)->RETAIN();
    }

    $1 = REF<TYPE>((TYPE*)$input);
%}
%typemap(in) const REF<TYPE>& (REF<TYPE> temp) %{
    if ($input) {
        static_cast<const OWNER*>((TYPE*)$input)->RETAIN();
    }

    temp = REF<TYPE>((TYPE*)$input);
    $1 = &temp;
%}
%typemap(check) REF<TYPE> NONNULL {
    if (!$1.get()) {
        SWIG_exception(SWIG_NullReferenceError, "Received a NULL pointer.");
    }
}
%typemap(check) const REF<TYPE>& NONNULL {
    if (!$1->get()) {
        SWIG_exception(SWIG_NullReferenceError, "Received a NULL pointer.");
    }
}
%typemap(out) REF<TYPE> %{
    if ($1.get()) {
        static_cast<const OWNER*>($1.get())->RETAIN();
    }

    $result = (SwigObj*)$1.get();
%}
%typemap(out) const REF<TYPE>& %{
    if ($1->get()) {
        static_cast<const OWNER*>($1->get())->RETAIN();
    }

    $result = (SwigObj*)$1->get();
%}
%enddef
%define VOLARY_COUNTED(TYPE, OWNER, RETAIN)
%typemap(out) TYPE*, TYPE&, const TYPE*, const TYPE& %{
    if ($1 && !$owner) {
        static_cast<const OWNER*>($1)->RETAIN();
    }

    $result = (SwigObj*)$1;
%}
%enddef
#endif

// Host callables cross into std::function; SWIG ships no host-to-std::function typemaps (Lib/std_function.i wraps the
// other direction). The receiving call owns the callback context and releases it on every path.
#if defined(SWIGC) || defined(SWIGCSHARP)
%{
static std::shared_ptr<void> SWIGUNUSED volaryCallbackContext(void* context, void (*release)(void*)) {
    return std::shared_ptr<void>(context, [release](void* object) {
        if (release) {
            release(object);
        }
    });
}
%}
#endif

#if defined(SWIGC)
%insert("cheader") %{
#include <stdbool.h>
%}
%define VOLARY_C_CALLBACK_TYPES
/* The receiving call takes ownership of context. Invoke and release may run on native worker threads. */
typedef struct VolarySwigTask {
    void (*invoke)(void* context);
    void* context;
    void (*release)(void* context);
} VolarySwigTask;

/* The receiving call owns context under the same contract as VolarySwigTask. */
typedef struct VolarySwigEdit {
    /* content borrows the native unsigned byte vector for this call. */
    bool (*invoke)(void* context, void* content);
    void* context;
    void (*release)(void* context);
} VolarySwigEdit;

typedef void (*VolarySwigBoolCallback)(bool);
%enddef
%insert("cheader") {
%#ifndef VOLARY_SWIG_C_CALLBACKS_DEFINED
%#define VOLARY_SWIG_C_CALLBACKS_DEFINED
VOLARY_C_CALLBACK_TYPES
%#endif
}
%insert("header") {
VOLARY_C_CALLBACK_TYPES

struct VolarySwigCallbackGuard {
    void* context;
    void (*release)(void*);

    template<typename Callback>
    VolarySwigCallbackGuard(Callback callback) noexcept : context(callback.context), release(callback.release) {}

    VolarySwigCallbackGuard(const VolarySwigCallbackGuard&) = delete;

    ~VolarySwigCallbackGuard() {
        if (release) {
            release(context);
        }
    }

    std::shared_ptr<void> take() {
        auto savedRelease = release;
        release = nullptr;
        return volaryCallbackContext(context, savedRelease);
    }
};
}
%typemap(ctype) std::function<void()> "VolarySwigTask"
%typemap(cxxintype) std::function<void()> "VolarySwigTask"
%typemap(cxxin) std::function<void()> "$1"
%typemap(ctype) std::function<bool(std::vector<unsigned char>&)> "VolarySwigEdit"
%typemap(cxxintype) std::function<bool(std::vector<unsigned char>&)> "VolarySwigEdit"
%typemap(cxxin) std::function<bool(std::vector<unsigned char>&)> "$1"
// The C wrapper returns before freearg runs, so the guard local names its C argument through the slot's parameter name.
%define VOLARY_C_CALLBACK_SLOT(N)
%typemap(in) std::function<void()> entropy_callback_##N (VolarySwigCallbackGuard guard = carg##N) {
    if ($input.invoke) {
        try {
            auto context = guard.take();
            $1 = [context, invoke = $input.invoke] {
                invoke(context.get());
            };
        } catch (const std::bad_alloc&) {
            SWIG_exception(SWIG_MemoryError, "unable to retain callback");
        }
    }
}
%typemap(in) std::function<bool(std::vector<unsigned char>&)> entropy_callback_##N (VolarySwigCallbackGuard guard = carg##N) {
    if ($input.invoke) {
        try {
            auto context = guard.take();
            $1 = [context, invoke = $input.invoke](std::vector<unsigned char>& content) {
                return invoke(context.get(), &content);
            };
        } catch (const std::bad_alloc&) {
            SWIG_exception(SWIG_MemoryError, "unable to retain callback");
        }
    }
}
%enddef
%typemap(ctype) std::function<void(bool)> "VolarySwigBoolCallback"
%typemap(in) std::function<void(bool)> {
    if ($input) {
        $1 = $input;
    }
}
#elif defined(SWIGCSHARP)
%{
struct VolarySwigManagedCallback {
    void* context;
    void* invoke;
    void (*claim)(void*);
    void (*release)(void*);
};
%}
%pragma(csharp) imclasscode=%{
  internal static void CallbackFailed(global::System.Exception error) {
    try {
      global::System.Console.Error.WriteLine("Managed callback threw: " + error);
    } catch (global::System.Exception) {
      // A closed diagnostic stream must not let an exception cross native code.
    }

    if (!SWIGPendingException.Pending) {
      SWIGPendingException.Set(error);
    }
  }

  [global::System.Runtime.InteropServices.StructLayout(global::System.Runtime.InteropServices.LayoutKind.Sequential)]
  public struct ManagedCallback {
    internal global::System.IntPtr context, invoke, claim, release;
  }

  internal sealed class ManagedCallbackLease : global::System.IDisposable {
    [global::System.Runtime.InteropServices.UnmanagedFunctionPointer(global::System.Runtime.InteropServices.CallingConvention.Cdecl)]
    private delegate void TaskDelegate(global::System.IntPtr context);
    [global::System.Runtime.InteropServices.UnmanagedFunctionPointer(global::System.Runtime.InteropServices.CallingConvention.Cdecl)]
    private delegate void BoolDelegate(global::System.IntPtr context, int value);
    [global::System.Runtime.InteropServices.UnmanagedFunctionPointer(global::System.Runtime.InteropServices.CallingConvention.Cdecl)]
    private delegate void ContextDelegate(global::System.IntPtr context);

    private static readonly TaskDelegate runTask = InvokeTask;
    private static readonly BoolDelegate runBool = InvokeBool;
    private static readonly ContextDelegate claimLease = Claim;
    private static readonly ContextDelegate releaseLease = Release;
    private static readonly global::System.IntPtr taskPointer = global::System.Runtime.InteropServices.Marshal.GetFunctionPointerForDelegate(runTask);
    private static readonly global::System.IntPtr boolPointer = global::System.Runtime.InteropServices.Marshal.GetFunctionPointerForDelegate(runBool);
    private static readonly global::System.IntPtr claimPointer = global::System.Runtime.InteropServices.Marshal.GetFunctionPointerForDelegate(claimLease);
    private static readonly global::System.IntPtr releasePointer = global::System.Runtime.InteropServices.Marshal.GetFunctionPointerForDelegate(releaseLease);

    private readonly global::System.Delegate action;
    private global::System.Runtime.InteropServices.GCHandle handle;
    private bool claimed;
    internal ManagedCallback Native { get; }

    internal ManagedCallbackLease(global::System.Action action) : this(action, taskPointer) {}

    internal ManagedCallbackLease(global::System.Action<bool> action) : this(action, boolPointer) {}

    private ManagedCallbackLease(global::System.Delegate action, global::System.IntPtr invoke) {
      this.action = action;

      if (action == null) {
        return;
      }

      handle = global::System.Runtime.InteropServices.GCHandle.Alloc(this);
      Native = new ManagedCallback {
        context = global::System.Runtime.InteropServices.GCHandle.ToIntPtr(handle),
        invoke = invoke, claim = claimPointer, release = releasePointer
      };
    }

    public void Dispose() {
      if (!claimed && handle.IsAllocated) {
        handle.Free();
      }
    }

    private static ManagedCallbackLease FromContext(global::System.IntPtr context) {
      return (ManagedCallbackLease)global::System.Runtime.InteropServices.GCHandle.FromIntPtr(context).Target;
    }

    private static void InvokeTask(global::System.IntPtr context) {
      try {
        ((global::System.Action)FromContext(context).action)();
      } catch (global::System.Exception error) {
        CallbackFailed(error);
      }
    }

    private static void InvokeBool(global::System.IntPtr context, int value) {
      try {
        ((global::System.Action<bool>)FromContext(context).action)(value != 0);
      } catch (global::System.Exception error) {
        CallbackFailed(error);
      }
    }

    private static void Claim(global::System.IntPtr context) {
      FromContext(context).claimed = true;
    }

    private static void Release(global::System.IntPtr context) {
      global::System.Runtime.InteropServices.GCHandle.FromIntPtr(context).Free();
    }
  }
%}
%define VOLARY_CSHARP_CALLBACK(SIGNATURE, CSTYPE)
%typemap(ctype) SIGNATURE "VolarySwigManagedCallback"
%typemap(imtype) SIGNATURE "ManagedCallback"
%typemap(cstype) SIGNATURE "CSTYPE"
%typemap(csin, pre="    using var lease_$csinput = new $imclassname.ManagedCallbackLease($csinput);") SIGNATURE "lease_$csinput.Native"
%enddef
VOLARY_CSHARP_CALLBACK(std::function<void()>, global::System.Action)
VOLARY_CSHARP_CALLBACK(std::function<void(bool)>, global::System.Action<bool>)
// ManagedCallbackLease sets every field or none.
%typemap(in, canthrow=1) std::function<void()> {
    if ($input.invoke) {
        $input.claim($input.context);

        try {
            auto context = volaryCallbackContext($input.context, $input.release);
            auto invoke = reinterpret_cast<void (*)(void*)>($input.invoke);
            $1 = [context, invoke] {
                invoke(context.get());
            };
        } catch (const std::bad_alloc&) {
            SWIG_CSharpSetPendingException(SWIG_CSharpOutOfMemoryException, "unable to retain callback");
            return $null;
        }
    }
}
%typemap(in, canthrow=1) std::function<void(bool)> {
    if ($input.invoke) {
        $input.claim($input.context);

        try {
            auto context = volaryCallbackContext($input.context, $input.release);
            auto invoke = reinterpret_cast<void (*)(void*, int)>($input.invoke);
            $1 = [context, invoke](bool value) {
                int argument = 0;

                if (value) {
                    argument = 1;
                }

                invoke(context.get(), argument);
            };
        } catch (const std::bad_alloc&) {
            SWIG_CSharpSetPendingException(SWIG_CSharpOutOfMemoryException, "unable to retain callback");
            return $null;
        }
    }
}
#elif defined(SWIGPYTHON)
%{
static std::function<void(bool)> SWIGUNUSED volaryPythonBoolCallback(PyObject* callable) {
    Py_INCREF(callable);
    std::shared_ptr<PyObject> owner(callable, [](PyObject* value) {
        // A finalized interpreter owns no objects and accepts no thread state; the reference is gone with it.
        if (!Py_IsInitialized()) {
            return;
        }

        PyGILState_STATE gil = PyGILState_Ensure();
        Py_DECREF(value);
        PyGILState_Release(gil);
    });

    return [owner](bool value) {
        if (!Py_IsInitialized()) {
            return;
        }

        PyGILState_STATE gil = PyGILState_Ensure();
        PyObject* argument = Py_False;

        if (value) {
            argument = Py_True;
        }

        PyObject* result = PyObject_CallFunction(owner.get(), "O", argument);

        if (result != nullptr) {
            Py_DECREF(result);
        } else {
            PyErr_WriteUnraisable(owner.get());
        }

        PyGILState_Release(gil);
    };
}
%}
%typemap(in) std::function<void(bool)> {
    if ($input != Py_None) {
        if (!PyCallable_Check($input)) {
            SWIG_exception_fail(SWIG_TypeError, "callback must be callable");
        }

        try {
            $1 = volaryPythonBoolCallback($input);
        } catch (const std::bad_alloc&) {
            SWIG_exception_fail(SWIG_MemoryError, "unable to retain callback");
        }
    }
}
#endif

// A null host callable or shared pointer converts to an empty value; NONNULL rejects it like a null pointer.
// &$1 reaches the value through SwigValueWrapper too.
%typemap(check SWIGCSHARPCANTHROW) SWIGTYPE NONNULL {
    if (!*(&$1)) {
        SWIG_exception(SWIG_NullReferenceError, "Received a NULL pointer.");
    }
}
%typemap(check SWIGCSHARPCANTHROW) const SWIGTYPE& NONNULL {
    if (!$1 || !*$1) {
        SWIG_exception(SWIG_NullReferenceError, "Received a NULL pointer.");
    }
}

// C# names follow .NET casing; Python takes keyword arguments and C type annotations; C has one full-arity function.
#if defined(SWIGPYTHON)
%feature("kwargs");
%feature("python:annotations", "c");
#elif defined(SWIGC)
%feature("compactdefaultargs");
#endif

// Bulk copy for C# numeric vectors: stock std_vector copies one element per P/Invoke.
#ifdef SWIGCSHARP
%include <typemaps.i>
%apply unsigned char *INOUT { unsigned char *volaryElementStorage };
%define VOLARY_BULK_VECTOR(TYPE...)
%csmethodmodifiers TYPE::writeElements "private"
%csmethodmodifiers TYPE::readElements "private"
%typemap(cscode) TYPE %{
  public void CopyFrom<T>(global::System.ReadOnlySpan<T> elements) where T : unmanaged {
    var bytes = global::System.Runtime.InteropServices.MemoryMarshal.AsBytes(elements);
    writeElements(ref global::System.Runtime.InteropServices.MemoryMarshal.GetReference(bytes), bytes.Length, elements.Length);
  }
  public void CopyTo<T>(global::System.Span<T> elements) where T : unmanaged {
    var destination = global::System.Runtime.InteropServices.MemoryMarshal.AsBytes(elements);
    readElements(ref global::System.Runtime.InteropServices.MemoryMarshal.GetReference(destination), destination.Length, elements.Length);
  }
%}
%extend TYPE {
    void writeElements(unsigned char *volaryElementStorage, int byteCount, int count) {
        using Element = typename TYPE::value_type;
        static_assert(std::is_trivially_copyable_v<Element>);

        if (count < 0 || byteCount < 0 ||
            static_cast<unsigned long long>(count) * sizeof(Element) != static_cast<unsigned long long>(byteCount)) {
            throw std::invalid_argument("managed element size differs from native element size");
        }

        $self->resize(count);

        if (byteCount) {
            std::memcpy($self->data(), volaryElementStorage, byteCount);
        }
    }
    void readElements(unsigned char *volaryElementStorage, int byteCount, int count) const {
        using Element = typename TYPE::value_type;

        if (count < 0 || byteCount < 0 || static_cast<size_t>(count) != $self->size() ||
            static_cast<unsigned long long>(count) * sizeof(Element) != static_cast<unsigned long long>(byteCount)) {
            throw std::invalid_argument("destination must match native vector size and element size");
        }

        if (byteCount) {
            std::memcpy(volaryElementStorage, $self->data(), byteCount);
        }
    }
}
%enddef
#endif

/* std_optional.i: std::optional<T> as a nullable / None value, in the style of SWIG's std_*.i files.
 *
 *   %optional_value(TYPE, CTYPE, CSTYPE, NAME, TO_C, FROM_C [, VALATTR])  a value carried as CTYPE
 *   %optional_scalar(TYPE, CSTYPE, NAME [, VALATTR])                     int, double, bool, size_t ...
 *   %optional_string()                                                   std::string
 *   %optional_proxy(TYPE, NAME)                                          a wrapped class (copied in and out)
 *
 * C#     CSTYPE? / string / proxy (null = empty)
 * Python value / str / proxy (None = empty)
 * C      value: pointer to struct NAME { unsigned char has; CTYPE value; } (NULL = empty), string: const char*
 *        (NULL = empty), class: object pointer (NULL = empty).
 * Results: C# is copied into a per-thread slot during the call and converted before return; C is caller-owned (free, the
 * class's delete function, or VolarySpanView_delete); Python converts inside the call.
 * TO_C and FROM_C convert one value; leave both empty when TYPE and CTYPE are the same.
 * Each form covers by value, const T& and T* (the last is what a data member getter and setter use).
 * %optional_proxy copies guard against a throwing copy with SWIG_CATCH_STDEXCEPT, so exception.i must be included first.
 */

%{
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
%}

#if defined(SWIGPYTHON)
%define %volary_py_value_in(PAT, TYPE, CTYPE, FROM_C, ASSIGN)
%typemap(in, fragment=SWIG_AsVal_frag(CTYPE)) PAT (std::optional<TYPE> tmp) {
  if ($input != Py_None) {
    CTYPE value;
    int ecode = SWIG_AsVal(CTYPE)($input, &value);

    if (!SWIG_IsOK(ecode)) {
      %argument_fail(ecode, "std::optional<TYPE>", $symname, $argnum);
    }

    tmp = FROM_C(value);
  }

  ASSIGN
}
%enddef

%define %volary_py_string_in(PAT, ASSIGN)
%typemap(in, fragment=SWIG_AsPtr_frag(std::string)) PAT (std::optional<std::string> tmp) {
  if ($input != Py_None) {
    std::string* value = 0;
    int ecode = SWIG_AsPtr(std::string)($input, &value);

    if (!SWIG_IsOK(ecode) || !value) {
      %argument_fail(ecode, "std::optional<std::string>", $symname, $argnum);
    }

    tmp = *value;

    if (SWIG_IsNewObj(ecode)) {
      delete value;
    }
  }

  ASSIGN
}
%enddef

%define %volary_py_proxy_in(PAT, TYPE, ASSIGN)
%typemap(in) PAT (std::optional<TYPE> tmp) {
  if ($input != Py_None) {
    void* argp = 0;
    int res = SWIG_ConvertPtr($input, &argp, $descriptor(TYPE*), 0);

    if (!SWIG_IsOK(res) || !argp) {
      %argument_fail(res, "std::optional<TYPE>", $symname, $argnum);
    }

    try {
      tmp = *%reinterpret_cast(argp, TYPE*);
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }

  ASSIGN
}
%enddef
#endif

/* ---------------- value ---------------- */

%define %optional_value(TYPE, CTYPE, CSTYPE, NAME, TO_C, FROM_C, VALATTR...)

#if defined(SWIGC) && !defined(VOLARY_C_HEADER_IMPORTED)
%insert("cheader") %{
typedef struct NAME {
  unsigned char has;
  CTYPE value;
} NAME;
%}
#endif
%{
struct NAME {
  unsigned char has;
  CTYPE value;
};
%}

#if defined(SWIGCSHARP)
%{
static NAME* SWIGUNUSED NAME##_slot(const std::optional<TYPE>& source) {
  static thread_local NAME slot;
  slot.has = 0;
  slot.value = {};

  if (source.has_value()) {
    slot.has = 1;
    slot.value = TO_C(*source);
  }

  return &slot;
}
%}
#endif

#if defined(SWIGC)
%{
static NAME* SWIGUNUSED NAME##_copy(const std::optional<TYPE>& source) {
  NAME* copy = static_cast<NAME*>(malloc(sizeof(NAME)));

  if (copy) {
    copy->has = 0;
    copy->value = {};

    if (source.has_value()) {
      copy->has = 1;
      copy->value = TO_C(*source);
    }
  }

  return copy;
}
%}
#endif

#if defined(SWIGCSHARP) || defined(SWIGC)
%{
static std::optional<TYPE> SWIGUNUSED NAME##_value(const NAME* source) {
  std::optional<TYPE> value;

  if (source && source->has) {
    value = FROM_C(source->value);
  }

  return value;
}
%}
#endif

#if defined(SWIGCSHARP)

%pragma(csharp) imclasscode=%{
  [global::System.Runtime.InteropServices.StructLayout(global::System.Runtime.InteropServices.LayoutKind.Sequential)]
  public struct NAME {
    public byte has;
    VALATTR
    public CSTYPE value;

    internal static NAME Of(CSTYPE? source) {
      NAME slot = new NAME();

      if (source.HasValue) {
        slot.has = 1;
        slot.value = source.Value;
      }

      return slot;
    }

    internal static CSTYPE? From(global::System.IntPtr source) {
      NAME slot = global::System.Runtime.InteropServices.Marshal.PtrToStructure<NAME>(source);
      CSTYPE? result = null;

      if (slot.has != 0) {
        result = slot.value;
      }

      return result;
    }
  }
%}

// The struct travels by pointer both ways: SWIG's "= 0" return local rules out a by-value struct return.
%typemap(ctype) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* %{ NAME * %}
%typemap(imtype, out="global::System.IntPtr") std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* %{ ref $imclassname.NAME %}
%typemap(cstype) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* %{ CSTYPE? %}
%typemap(in) std::optional<TYPE> %{
  $1 = NAME##_value($input);
%}
%typemap(in) const std::optional<TYPE>& (std::optional<TYPE> tmp), std::optional<TYPE>* (std::optional<TYPE> tmp) %{
  tmp = NAME##_value($input);
  $1 = &tmp;
%}
%typemap(out) std::optional<TYPE> %{
  $result = NAME##_slot($1);
%}
%typemap(out) const std::optional<TYPE>&, std::optional<TYPE>* %{
  $result = NAME##_slot(*$1);
%}
%typemap(csin, pre="    $imclassname.NAME swig_opt_$csinput = $imclassname.NAME.Of($csinput);")
  std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* "ref swig_opt_$csinput"
%typemap(csout, excode=SWIGEXCODE) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* {
    global::System.IntPtr cPtr = $imcall;$excode
    return $imclassname.NAME.From(cPtr);
  }
%typemap(csvarin, excode=SWIGEXCODE2) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* %{
    set {
      $imclassname.NAME swig_opt_value = $imclassname.NAME.Of(value);
      $imcall;$excode
    } %}
%typemap(csvarout, excode=SWIGEXCODE2) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* %{
    get {
      global::System.IntPtr cPtr = $imcall;$excode
      return $imclassname.NAME.From(cPtr);
    } %}

#elif defined(SWIGPYTHON)

%volary_py_value_in(std::optional<TYPE>, TYPE, CTYPE, FROM_C, $1 = tmp;)
%volary_py_value_in(const std::optional<TYPE>&, TYPE, CTYPE, FROM_C, $1 = &tmp;)
%volary_py_value_in(std::optional<TYPE>*, TYPE, CTYPE, FROM_C, $1 = &tmp;)
%typemap(out, fragment=SWIG_From_frag(CTYPE)) std::optional<TYPE> {
  const std::optional<TYPE>& source = $1;
  $result = SWIG_Py_Void();

  if (source.has_value()) {
    $result = SWIG_From(CTYPE)(TO_C(*source));
  }
}
%typemap(out, fragment=SWIG_From_frag(CTYPE)) const std::optional<TYPE>&, std::optional<TYPE>* {
  $result = SWIG_Py_Void();

  if ($1->has_value()) {
    $result = SWIG_From(CTYPE)(TO_C(**$1));
  }
}
%typemap(typecheck, precedence=SWIG_TYPECHECK_POINTER, fragment=SWIG_AsVal_frag(CTYPE)) std::optional<TYPE>, const std::optional<TYPE>& {
  $1 = ($input == Py_None) || SWIG_IsOK(SWIG_AsVal(CTYPE)($input, (CTYPE*)0));
}

#elif defined(SWIGC)

// A NULL argument is an empty optional; a result is a new struct the caller releases with free.
%typemap(ctype) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* %{ NAME * %}
%typemap(in) std::optional<TYPE> %{
  $1 = NAME##_value($input);
%}
%typemap(in) const std::optional<TYPE>& (std::optional<TYPE> tmp), std::optional<TYPE>* (std::optional<TYPE> tmp) %{
  tmp = NAME##_value($input);
  $1 = &tmp;
%}
%typemap(out) std::optional<TYPE> %{
  $result = NAME##_copy($1);

  if (!$result) {
    SWIG_exception(SWIG_MemoryError, "out of memory");
  }
%}
%typemap(out) const std::optional<TYPE>&, std::optional<TYPE>* %{
  $result = NAME##_copy(*$1);

  if (!$result) {
    SWIG_exception(SWIG_MemoryError, "out of memory");
  }
%}

#endif
%enddef

%define %optional_scalar(TYPE, CSTYPE, NAME, VALATTR...)
%optional_value(TYPE, TYPE, CSTYPE, NAME, , , VALATTR)
%enddef

/* ---------------- string ---------------- */

%define %optional_string()

#if defined(SWIGCSHARP)

%typemap(ctype) std::optional<std::string>, const std::optional<std::string>&, std::optional<std::string>* "char *"
%typemap(imtype) std::optional<std::string>, const std::optional<std::string>&, std::optional<std::string>* "string"
%typemap(cstype) std::optional<std::string>, const std::optional<std::string>&, std::optional<std::string>* "string"
%typemap(in) std::optional<std::string> %{
  $1 = std::optional<std::string>();

  if ($input) {
    $1 = std::string($input);
  }
%}
%typemap(in) const std::optional<std::string>& (std::optional<std::string> tmp), std::optional<std::string>* (std::optional<std::string> tmp) %{
  if ($input) {
    tmp = std::string($input);
  }

  $1 = &tmp;
%}
%typemap(out) std::optional<std::string> %{
  const std::optional<std::string>& source = $1;
  $result = 0;

  if (source.has_value()) {
    $result = SWIG_csharp_string_callback(source->c_str());
  }
%}
%typemap(out) const std::optional<std::string>&, std::optional<std::string>* %{
  $result = 0;

  if ($1->has_value()) {
    $result = SWIG_csharp_string_callback((*$1)->c_str());
  }
%}
%typemap(csin) std::optional<std::string>, const std::optional<std::string>&, std::optional<std::string>* "$csinput"
%typemap(csout, excode=SWIGEXCODE) std::optional<std::string>, const std::optional<std::string>&, std::optional<std::string>* {
    string ret = $imcall;$excode
    return ret;
  }
%typemap(csvarout, excode=SWIGEXCODE2) std::optional<std::string>, const std::optional<std::string>&, std::optional<std::string>* %{
    get {
      string ret = $imcall;$excode
      return ret;
    } %}

#elif defined(SWIGPYTHON)

%volary_py_string_in(std::optional<std::string>, $1 = tmp;)
%volary_py_string_in(const std::optional<std::string>&, $1 = &tmp;)
%volary_py_string_in(std::optional<std::string>*, $1 = &tmp;)
%typemap(out, fragment=SWIG_From_frag(std::string)) std::optional<std::string> {
  const std::optional<std::string>& source = $1;
  $result = SWIG_Py_Void();

  if (source.has_value()) {
    $result = SWIG_From(std::string)(*source);
  }
}
%typemap(out, fragment=SWIG_From_frag(std::string)) const std::optional<std::string>&, std::optional<std::string>* {
  $result = SWIG_Py_Void();

  if ($1->has_value()) {
    $result = SWIG_From(std::string)(**$1);
  }
}

#elif defined(SWIGC)

%typemap(ctype) std::optional<std::string>, const std::optional<std::string>&, std::optional<std::string>* "const char *"
%typemap(in) std::optional<std::string> %{
  $1 = std::optional<std::string>();

  if ($input) {
    $1 = std::string($input);
  }
%}
%typemap(in) const std::optional<std::string>& (std::optional<std::string> tmp), std::optional<std::string>* (std::optional<std::string> tmp) %{
  if ($input) {
    tmp = std::string($input);
  }

  $1 = &tmp;
%}
// The returned text is a new copy the caller releases with free.
%typemap(out) std::optional<std::string> %{
  const std::optional<std::string>& source = $1;
  $result = 0;

  if (source.has_value()) {
    $result = strdup(source->c_str());

    if (!$result) {
      SWIG_exception(SWIG_MemoryError, "out of memory");
    }
  }
%}
%typemap(out) const std::optional<std::string>&, std::optional<std::string>* %{
  $result = 0;

  if ($1->has_value()) {
    $result = strdup((*$1)->c_str());

    if (!$result) {
      SWIG_exception(SWIG_MemoryError, "out of memory");
    }
  }
%}

#endif
%enddef

/* ---------------- wrapped class ---------------- */

%define %optional_proxy(TYPE, NAME)

#if defined(SWIGCSHARP)

%typemap(ctype) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* "void *"
%typemap(imtype, out="global::System.IntPtr") std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* "global::System.Runtime.InteropServices.HandleRef"
%typemap(cstype) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* "$typemap(cstype, TYPE)"
// Every copy of TYPE runs outside %exception, so each is guarded here the way the by-value typemaps in Policy.i are.
%typemap(in, canthrow=1) std::optional<TYPE> %{
  $1 = std::optional<TYPE>();

  if ($input) {
    try {
      $1 = *(TYPE*)$input;
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }
%}
%typemap(in, canthrow=1) const std::optional<TYPE>& (std::optional<TYPE> tmp), std::optional<TYPE>* (std::optional<TYPE> tmp) %{
  if ($input) {
    try {
      tmp = *(TYPE*)$input;
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }

  $1 = &tmp;
%}
%typemap(out, canthrow=1) std::optional<TYPE> %{
  const std::optional<TYPE>& source = $1;
  $result = 0;

  if (source.has_value()) {
    try {
      $result = new TYPE(*source);
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }
%}
%typemap(out, canthrow=1) const std::optional<TYPE>&, std::optional<TYPE>* %{
  $result = 0;

  if ($1->has_value()) {
    try {
      $result = new TYPE(**$1);
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }
%}
%typemap(csin) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* "$typemap(cstype, TYPE).getCPtr($csinput)"
%typemap(csout, excode=SWIGEXCODE) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* {
    global::System.IntPtr cPtr = $imcall;
    $typemap(cstype, TYPE) ret = null;

    if (cPtr != global::System.IntPtr.Zero) {
      ret = new $typemap(cstype, TYPE)(cPtr, true);
    }

    $excode
    return ret;
  }
%typemap(csvarout, excode=SWIGEXCODE2) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* %{
    get {
      global::System.IntPtr cPtr = $imcall;
      $typemap(cstype, TYPE) ret = null;

      if (cPtr != global::System.IntPtr.Zero) {
        ret = new $typemap(cstype, TYPE)(cPtr, true);
      }

      $excode
      return ret;
    } %}

#elif defined(SWIGPYTHON)

%volary_py_proxy_in(std::optional<TYPE>, TYPE, $1 = tmp;)
%volary_py_proxy_in(const std::optional<TYPE>&, TYPE, $1 = &tmp;)
%volary_py_proxy_in(std::optional<TYPE>*, TYPE, $1 = &tmp;)
%typemap(out) std::optional<TYPE> {
  const std::optional<TYPE>& source = $1;
  $result = SWIG_Py_Void();

  if (source.has_value()) {
    try {
      $result = SWIG_NewPointerObj(new TYPE(*source), $descriptor(TYPE*), SWIG_POINTER_OWN);
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }
}
%typemap(out) const std::optional<TYPE>&, std::optional<TYPE>* {
  $result = SWIG_Py_Void();

  if ($1->has_value()) {
    try {
      $result = SWIG_NewPointerObj(new TYPE(**$1), $descriptor(TYPE*), SWIG_POINTER_OWN);
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }
}

#elif defined(SWIGC)

%typemap(ctype) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* "$typemap(ctype, TYPE*)"
%typemap(in) std::optional<TYPE> %{
  $1 = std::optional<TYPE>();

  if ($input) {
    try {
      $1 = *(TYPE*)$input;
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }
%}
%typemap(in) const std::optional<TYPE>& (std::optional<TYPE> tmp), std::optional<TYPE>* (std::optional<TYPE> tmp) %{
  if ($input) {
    try {
      tmp = *(TYPE*)$input;
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }

  $1 = &tmp;
%}
%typemap(out) std::optional<TYPE> %{
  const std::optional<TYPE>& source = $1;
  $result = 0;

  if (source.has_value()) {
    try {
      $result = (SwigObj*)new TYPE(*source);
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }
%}
%typemap(out) const std::optional<TYPE>&, std::optional<TYPE>* %{
  $result = 0;

  if ($1->has_value()) {
    try {
      $result = (SwigObj*)new TYPE(**$1);
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }
%}

#endif
%enddef

/* std_span.i: std::span<T> and std::span<const T> of scalars, in the style of SWIG's std_*.i files.
 *
 *   %span_scalar(TYPE, CSTYPE)   sequence out as a C# array / Python list
 *   %span_bytes(TYPE, CSTYPE)    one-byte TYPE (signed char, unsigned char, char, std::byte): C# byte[] or sbyte[] /
 *                                Python bytes. CSTYPE is byte or sbyte and also picks the Python element conversion.
 *
 * Argument (span<const T> and span<T>)
 *   C#      T[]; the array is pinned for the call, so a mutable span writes straight into it
 *   Python  the std::vector<T> proxy or, for one-byte T, a bytearray: zero copy, writable for span<T>;
 *           span<const T> also takes bytes (zero copy, one-byte T) or any sequence (copied).
 *   C       pointer to struct VolarySpanView { void* data; size_t size; } (NULL = empty), no copy
 * Results: C# is copied into a per-thread buffer during the call and converted before return (T[] for CSTYPE byte, sbyte,
 * short, ushort, int, uint, long, ulong, float, double); C is caller-owned (VolarySpanView_delete); Python converts inside the call.
 */

%{
#include <cstddef>
#include <cstring>
#include <span>
#include <vector>
%}

#if defined(SWIGC)
%insert("cheader") %{
#ifndef VOLARY_SPAN_VIEW_DEFINED
#define VOLARY_SPAN_VIEW_DEFINED
#include <stddef.h>
typedef struct VolarySpanView {
  void* data;
  size_t size;
} VolarySpanView;
#endif
%}
#endif
%{
struct VolarySpanView {
  void* data;
  size_t size;
};
%}

#if defined(SWIGC)
%typemap(ctype) VolarySpanView * "VolarySpanView *"
#ifndef VOLARY_SPAN_DELETE_IMPORTED
%inline %{
inline void VolarySpanView_delete(VolarySpanView* view) {
  delete view;
}
%}
#endif
#endif

#if defined(SWIGCSHARP)
%pragma(csharp) imclasscode=%{
  [global::System.Runtime.InteropServices.StructLayout(global::System.Runtime.InteropServices.LayoutKind.Sequential)]
  public struct SpanView {
    public global::System.IntPtr data;
    public ulong size;
  }

  // Marshal.Copy has no sbyte, ushort, uint or ulong overload; those copy through the same-size signed array.
  internal static void SpanCopy(global::System.IntPtr source, byte[] target) {
    global::System.Runtime.InteropServices.Marshal.Copy(source, target, 0, target.Length);
  }

  internal static void SpanCopy(global::System.IntPtr source, short[] target) {
    global::System.Runtime.InteropServices.Marshal.Copy(source, target, 0, target.Length);
  }

  internal static void SpanCopy(global::System.IntPtr source, int[] target) {
    global::System.Runtime.InteropServices.Marshal.Copy(source, target, 0, target.Length);
  }

  internal static void SpanCopy(global::System.IntPtr source, long[] target) {
    global::System.Runtime.InteropServices.Marshal.Copy(source, target, 0, target.Length);
  }

  internal static void SpanCopy(global::System.IntPtr source, float[] target) {
    global::System.Runtime.InteropServices.Marshal.Copy(source, target, 0, target.Length);
  }

  internal static void SpanCopy(global::System.IntPtr source, double[] target) {
    global::System.Runtime.InteropServices.Marshal.Copy(source, target, 0, target.Length);
  }

  internal static void SpanCopy(global::System.IntPtr source, sbyte[] target) {
    byte[] raw = new byte[target.Length];
    SpanCopy(source, raw);
    global::System.Buffer.BlockCopy(raw, 0, target, 0, raw.Length);
  }

  internal static void SpanCopy(global::System.IntPtr source, ushort[] target) {
    short[] raw = new short[target.Length];
    SpanCopy(source, raw);
    global::System.Buffer.BlockCopy(raw, 0, target, 0, raw.Length * 2);
  }

  internal static void SpanCopy(global::System.IntPtr source, uint[] target) {
    int[] raw = new int[target.Length];
    SpanCopy(source, raw);
    global::System.Buffer.BlockCopy(raw, 0, target, 0, raw.Length * 4);
  }

  internal static void SpanCopy(global::System.IntPtr source, ulong[] target) {
    long[] raw = new long[target.Length];
    SpanCopy(source, raw);
    global::System.Buffer.BlockCopy(raw, 0, target, 0, raw.Length * 8);
  }
%}
#endif

#if defined(SWIGPYTHON)
// VALUE is the type one sequence element converts through; TYPE is cast from it (std::byte has no SWIG conversion).
%define %volary_py_span_in(PAT, TYPE, SEQUENCE, VALUE)
%typemap(in, fragment=SWIG_AsVal_frag(VALUE)) PAT (std::vector<TYPE> tmp) {
  void* argp = 0;
  char* bytes = 0;
  Py_ssize_t byteCount = 0;

  if (SWIG_IsOK(SWIG_ConvertPtr($input, &argp, $descriptor(std::vector<TYPE>*), 0)) && argp) {
    std::vector<TYPE>* vec = static_cast<std::vector<TYPE>*>(argp);
    $1 = $1_ltype(vec->data(), vec->size());
  } else if (sizeof(TYPE) == 1 && PyByteArray_Check($input)) {
    $1 = $1_ltype(reinterpret_cast<TYPE*>(PyByteArray_AsString($input)), static_cast<size_t>(PyByteArray_Size($input)));
  } else if (SEQUENCE && sizeof(TYPE) == 1 && PyBytes_Check($input) && PyBytes_AsStringAndSize($input, &bytes, &byteCount) == 0) {
    $1 = $1_ltype(reinterpret_cast<TYPE*>(bytes), static_cast<size_t>(byteCount));
  } else {
    PyErr_Clear();

    if (!SEQUENCE || !PySequence_Check($input) || PyUnicode_Check($input)) {
      PyErr_SetString(PyExc_TypeError, "expected a vector, bytearray or (for a const span) a sequence for std::span<TYPE>");
      SWIG_fail;
    }

    Py_ssize_t count = PySequence_Size($input);

    if (count < 0) {
      SWIG_fail;
    }

    try {
      tmp.reserve(static_cast<size_t>(count));
    } catch (const std::exception&) {
      PyErr_NoMemory();
      SWIG_fail;
    }

    for (Py_ssize_t index = 0; index < count; ++index) {
      PyObject* element = PySequence_GetItem($input, index);

      if (!element) {
        SWIG_fail;
      }

      VALUE value;
      int ecode = SWIG_AsVal(VALUE)(element, &value);
      Py_DECREF(element);

      if (!SWIG_IsOK(ecode)) {
        %argument_fail(ecode, "std::span<TYPE>", $symname, $argnum);
      }

      tmp.push_back(static_cast<TYPE>(value));
    }

    $1 = $1_ltype(tmp.data(), tmp.size());
  }
}
%enddef
#endif

%define %volary_span_common(TYPE, CSTYPE, VALUE)

#if defined(SWIGCSHARP)

// The view travels by pointer: in as "ref", out as a pointer to a per-thread slot over a per-thread copy of the bytes.
%typemap(ctype) std::span<TYPE>, std::span<const TYPE> "VolarySpanView *"
%typemap(imtype, out="global::System.IntPtr") std::span<TYPE>, std::span<const TYPE> "ref SpanView"
%typemap(cstype) std::span<TYPE>, std::span<const TYPE> "CSTYPE[]"
%typemap(in) std::span<TYPE>, std::span<const TYPE> %{
  $1 = $1_ltype(static_cast<TYPE*>($input->data), static_cast<size_t>($input->size));
%}
%typemap(out) std::span<TYPE>, std::span<const TYPE> %{
  static thread_local std::vector<unsigned char> $1_bytes;
  static thread_local VolarySpanView $1_slot;
  $1_bytes.resize($1.size() * sizeof(TYPE));

  if (!$1_bytes.empty()) {
    std::memcpy($1_bytes.data(), $1.data(), $1_bytes.size());
  }

  $1_slot.data = $1_bytes.data();
  $1_slot.size = $1.size();
  $result = &$1_slot;
%}
%typemap(csin, pre="    var swig_pin_$csinput = global::System.Runtime.InteropServices.GCHandle.Alloc($csinput, global::System.Runtime.InteropServices.GCHandleType.Pinned);\n    try {\n    $imclassname.SpanView swig_view_$csinput = new $imclassname.SpanView { data = swig_pin_$csinput.AddrOfPinnedObject(), size = (ulong)$csinput.Length };",
  terminator="    } finally {\n      swig_pin_$csinput.Free();\n    }") std::span<TYPE>, std::span<const TYPE>
  "ref swig_view_$csinput"
%typemap(csout, excode=SWIGEXCODE) std::span<TYPE>, std::span<const TYPE> {
    global::System.IntPtr cPtr = $imcall;$excode
    $imclassname.SpanView ret = global::System.Runtime.InteropServices.Marshal.PtrToStructure<$imclassname.SpanView>(cPtr);
    CSTYPE[] array = new CSTYPE[(int)ret.size];

    if (array.Length > 0) {
      $imclassname.SpanCopy(ret.data, array);
    }

    return array;
  }

#elif defined(SWIGPYTHON)

%volary_py_span_in(std::span<const TYPE>, TYPE, 1, VALUE)
%volary_py_span_in(std::span<TYPE>, TYPE, 0, VALUE)

#elif defined(SWIGC)

// NULL is an empty span; a result is a new view the caller releases with VolarySpanView_delete.
%typemap(ctype) std::span<TYPE>, std::span<const TYPE> "VolarySpanView *"
%typemap(in) std::span<TYPE>, std::span<const TYPE> %{
  if ($input) {
    $1 = $1_ltype(static_cast<TYPE*>($input->data), static_cast<size_t>($input->size));
  }
%}
%typemap(out) std::span<TYPE>, std::span<const TYPE> %{
  $result = 0;

  try {
    $result = new VolarySpanView{const_cast<void*>(static_cast<const void*>($1.data())), $1.size()};
  }
  SWIG_CATCH_STDEXCEPT
  catch (...) {
    SWIG_exception(SWIG_UnknownError, "unknown native exception");
  }
%}

#endif
%enddef

%define %span_scalar(TYPE, CSTYPE)
%volary_span_common(TYPE, CSTYPE, TYPE)
#if defined(SWIGPYTHON)
%typemap(out, fragment=SWIG_From_frag(TYPE)) std::span<TYPE>, std::span<const TYPE> {
  $result = PyList_New(static_cast<Py_ssize_t>($1.size()));

  for (size_t index = 0; index < $1.size(); ++index) {
    PyList_SetItem($result, static_cast<Py_ssize_t>(index), SWIG_From(TYPE)($1[index]));
  }
}
#endif
%enddef

%define %span_bytes(TYPE, CSTYPE)
#if #CSTYPE == "sbyte"
%volary_span_common(TYPE, CSTYPE, signed char)
#else
%volary_span_common(TYPE, CSTYPE, unsigned char)
#endif
#if defined(SWIGPYTHON)
%typemap(out) std::span<TYPE>, std::span<const TYPE> {
  $result = PyBytes_FromStringAndSize(reinterpret_cast<const char*>($1.data()), static_cast<Py_ssize_t>($1.size()));
}
#endif
%enddef

#if defined(SWIGPYTHON)
%rename("_None") EntropyEngine::Core::FileSystem::FileError::None;
#endif
#if defined(SWIGCSHARP)
%rename("%(regex:/^(.*::)?(.)(.*)$/\\u\\2\\3/)s", %$isfunction, regextarget=1, fullname=1) "^EntropyEngine::";
%rename("%(regex:/^(.*::)?(.)(.*)$/\\u\\2\\3/)s", %$isvariable, regextarget=1, fullname=1) "^EntropyEngine::";
#endif
#if defined(SWIGPYTHON)
%feature("kwargs", "0") EntropyEngine::Core::Concurrency::WorkService::executeMainThreadWork;
#endif
