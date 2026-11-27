#if defined(SWIGCSHARP)
%module EntropyCoreINamed
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_INamed
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_INamed_exitRuntime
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
#ifdef SWIGC
%extend EntropyEngine::Core::Debug::Named {
    EntropyEngine::Core::Debug::INamed *asINamed() { return $self; }
}
#endif
namespace EntropyEngine {
namespace Core {
namespace Debug {
/**
 * @brief Interface for objects that support debug naming
 *
 * Standardizes debug naming across objects. Implement when objects appear in logs, debug output, or profiler traces.
 *
 *  class MyComponent : public INamed {
 *      std::string name;
 *  public:
 *      void setName(std::string_view n) override { name = n; }
 *      std::string_view getName() const override { return name; }
 *  };
 *
 *  // Meaningful log output
 *  LOG_INFO("Processing component: {}", component-\>getName());
 *  // Output: "Processing component: PlayerHealthUI"
 */
class INamed {
public:
    virtual ~INamed();
};
}
}
}

namespace EntropyEngine {
namespace Core {
namespace Debug {
/**
 * @brief Simple implementation of INamed that can be inherited
 *
 * Provides basic INamed implementation with string storage. Inherit to add naming functionality without implementing the interface yourself.
 *
 *  // Direct inheritance
 *  class MySystem : public Named {
 *  public:
 *      MySystem() : Named("MySystem") {}
 *  };
 *
 *  // Multiple inheritance
 *  class MyComponent : public Component, public Named {
 *  public:
 *      MyComponent(std::string_view name) : Named(name) {}
 *  };
 *
 *  // Virtual inheritance for diamond patterns
 *  class MyMultiBase : public virtual Named, public OtherBase {
 *      // Avoids naming conflicts through virtual inheritance
 *  };
 */
class Named : public virtual ::EntropyEngine::Core::Debug::INamed {
public:
    virtual ~Named();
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
