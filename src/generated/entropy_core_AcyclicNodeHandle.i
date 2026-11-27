#if defined(SWIGCSHARP)
%module EntropyCoreAcyclicNodeHandle
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_AcyclicNodeHandle
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_AcyclicNodeHandle_exitRuntime
%}
#endif

#define VOLARY_SPAN_DELETE_IMPORTED
%include "entropy_core.i"
%import "entropy_core_runtime.i"
%import "entropy_core_RefObject.i"
%import "entropy_core_EntropyObject.i"
#ifdef SWIGC
#undef %mangle
#define %mangle(Type...) entropy_core_ ## #@Type
#define VOLARY_C_HEADER_IMPORTED
%insert("cheader") %{
#include "entropy_core_runtime.h"
#include "entropy_core_RefObject.h"
#include "entropy_core_EntropyObject.h"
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
%feature("valuewrapper") EntropyEngine::Core::Graph::AcyclicNodeHandle;
namespace EntropyEngine {
namespace Core {
namespace Graph {
/**
 * @brief Lightweight, stamped handle to a node in a DirectedAcyclicGraph\<T\>
 *
 * AcyclicNodeHandle
 *
 * AcyclicNodeHandle\<T\> is an EntropyObject that carries an owner+index+generation identity stamped by DirectedAcyclicGraph\<T\>. The generation prevents stale-handle reuse after node removal. Handles are cheap to copy and compare.
 *
 *  using namespace EntropyEngine::Core::Graph;
 *  DirectedAcyclicGraph\<int\> dag;
 *  auto a = dag.addNode(1);
 *  auto b = dag.addNode(2);
 *  dag.addEdge(a, b);           // b depends on a
 *
 *  // Validate and access data
 *  if (dag.isHandleValid(a)) {
 *      int* data = dag.getNodeData(a);
 *      if (data) { *data = 42; }
 *  }
 *
 *  // Equality compares owner and stamped id (index:generation)
 *  bool same = (a == a);
 *  bool different = (a != b);
 */
template <typename U>
class AcyclicNodeHandle : public ::EntropyEngine::Core::EntropyObject {
public:
    ~AcyclicNodeHandle();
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
