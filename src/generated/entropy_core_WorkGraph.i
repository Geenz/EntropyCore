#if defined(SWIGCSHARP)
%module EntropyCoreWorkGraph
%pragma(csharp) moduleclassmodifiers="internal static class"
#else
%module entropy_core_WorkGraph
#endif

#ifdef SWIGC
%begin %{
#define SWIG_CException entropy_core_CExceptionRuntime
#define SWIG_exit entropy_core_WorkGraph_exitRuntime
%}
#endif

#define VOLARY_SPAN_DELETE_IMPORTED
%include "entropy_core.i"
%import "entropy_core_runtime.i"
%import "entropy_core_RefObject.i"
%import "entropy_core_EntropyObject.i"
%import "entropy_core_AcyclicNodeHandle.i"
%import "entropy_core_INamed.i"
%import "entropy_core_WorkContractHandle.i"
%import "entropy_core_WorkGraphTypes.i"
%import "entropy_core_WorkContractGroup.i"
#ifdef SWIGC
#undef %mangle
#define %mangle(Type...) entropy_core_ ## #@Type
#define VOLARY_C_HEADER_IMPORTED
%insert("cheader") %{
#include "entropy_core_runtime.h"
#include "entropy_core_RefObject.h"
#include "entropy_core_EntropyObject.h"
#include "entropy_core_AcyclicNodeHandle.h"
#include "entropy_core_INamed.h"
#include "entropy_core_WorkContractHandle.h"
#include "entropy_core_WorkGraphTypes.h"
#include "entropy_core_WorkContractGroup.h"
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
VOLARY_C_CALLBACK_SLOT(2)
#endif
%feature("valuewrapper") EntropyEngine::Core::Concurrency::WorkGraph;
#ifdef SWIGC
%extend EntropyEngine::Core::Concurrency::WorkGraph {
    EntropyEngine::Core::Debug::Named *asNamed() { return $self; }
}
#endif
#ifdef SWIGC
%extend EntropyEngine::Core::Concurrency::WorkGraph {
    EntropyEngine::Core::Debug::INamed *asINamed() { return $self; }
}
#endif
%rename(WorkGraphWaitResult) EntropyEngine::Core::Concurrency::WorkGraph::WaitResult;
#if defined(SWIGCSHARP)
%extend EntropyEngine::Core::Concurrency::WorkGraph {
%proxycode %{
  internal global::System.Collections.Generic.Dictionary<global::System.IntPtr, global::System.IDisposable> swigKept = new global::System.Collections.Generic.Dictionary<global::System.IntPtr, global::System.IDisposable>();

  internal void SwigKeep(global::System.Runtime.InteropServices.HandleRef key, global::System.Func<global::System.IDisposable> keep) {
    if (key.Handle == global::System.IntPtr.Zero) {
      return;
    }

    lock (swigKept) {
      if (!swigKept.ContainsKey(key.Handle)) {
        swigKept.Add(key.Handle, keep());
      }
    }
  }
%}
}
%typemap(csdisposing_derived, methodname="Dispose", methodmodifiers="protected", parameters="bool disposing") EntropyEngine::Core::Concurrency::WorkGraph {
    lock(this) {
      if (swigCPtr.Handle != global::System.IntPtr.Zero) {
        if (swigCMemOwn) {
          swigCMemOwn = false;
          $imcall;
        }
        swigCPtr = new global::System.Runtime.InteropServices.HandleRef(null, global::System.IntPtr.Zero);
      }

      if (disposing) {
        lock (swigKept) {
          foreach (global::System.IDisposable kept in swigKept.Values) {
            kept.Dispose();
          }

          swigKept.Clear();
        }
      }

      base.Dispose(disposing);
    }
  }
#endif
#if defined(SWIGC)
%insert("cheader") %{
/* Lifetime: the object built by 'EntropyEngine::Core::Concurrency::WorkGraph::WorkGraph' keeps argument 'workContractGroup' alive; retain WorkContractGroup with its swigRetain function and release it with its delete function while the dependent lives. */
%}
#endif
#if defined(SWIGC)
%insert("cheader") %{
/* Lifetime: the result of 'EntropyEngine::Core::Concurrency::WorkGraph::addNode' keeps its receiver alive; WorkGraph has no native reference count, so the caller must keep it alive while the dependent lives. */
%}
#endif
namespace EntropyEngine {
namespace Core {
namespace Concurrency {
/**
 * @brief The atomic unit of work in a dependency graph with self-managing execution timing
 *
 * WorkGraphNode represents a single task within a dependency graph. Each node encapsulates a work function along with the necessary state management to ensure execution occurs precisely when all dependencies are satisfied. The node maintains complete awareness of its position within the execution hierarchy.
 *
 * The node tracks: - Its current state (pending, executing, completed, yielded, etc.) - How many parents need to finish before it can run - Whether any parent failed (so it should be cancelled) - Its work contract handle for execution - Reschedule count for yieldable nodes
 *
 * All state transitions use atomic operations to ensure thread-safe updates when multiple parent nodes complete concurrently. This design enables safe concurrent dependency count decrements without locks.
 *
 *  // Nodes are created internally by WorkGraph::addNode()
 *  // You interact with them through NodeHandle, not directly
 *  auto node = graph.addNode([]{
 *      processData();
 *  }, "data-processor");
 *
 *  // Or create a yieldable node
 *  auto yieldNode = graph.addYieldableNode([]() -\> WorkResultContext {
 *      if (!ready()) return WorkResultContext::yield();
 *      process();
 *      return WorkResultContext::complete();
 *  }, "yielder");
 */
struct WorkGraphNode {
public:
    ~WorkGraphNode();
};
}
}
}

#if defined(SWIGC)
%newobject EntropyEngine::Core::Concurrency::WorkGraph::addNode;
#endif
#if defined(SWIGC)
%newobject EntropyEngine::Core::Concurrency::WorkGraph::wait;
#endif
namespace EntropyEngine {
namespace Core {
namespace Concurrency {
/**
 * @brief Orchestrates complex parallel workflows with automatic dependency management
 *
 * WorkGraph provides high-level workflow management for parallel task execution. It accepts task definitions with dependency relationships and automatically determines optimal execution order. As tasks complete, the system triggers dependent tasks in cascade, ensuring correct execution flow through complex dependency chains.
 *
 * Bridges the gap between low-level work execution (WorkContractGroup) and high-level workflow requirements. While WorkContractGroup provides raw execution capabilities, WorkGraph adds intelligent scheduling based on dependency relationships.
 *
 * Key features: - Automatic dependency resolution without manual scheduling - Dynamic graph construction during execution - Failure propagation to cancel dependent tasks - Thread-safe operations for concurrent modifications - Zero-copy integration with existing WorkContractGroup - Main thread execution support for UI and render operations
 *
 * Common applications: - Build systems (compile → link → package) - Data pipelines (load → transform → analyze → save) - Game asset processing (texture → compress → pack) - Mixed UI/background workflows (process → update UI → save)
 *
 * Complexity characteristics: - Dependency tracking: O(1) atomic operations - Completion cascade: O(children) per completed node
 *
 *  // Mixed execution pipeline with UI updates
 *  WorkContractGroup group(1024);
 *  WorkService service(2);  // 2 worker threads
 *  service.addWorkContractGroup(&group);
 *
 *  WorkGraph graph(&group);
 *
 *  // Background data processing
 *  auto load = graph.addNode([]{
 *      auto data = loadFromDisk();
 *      processData(data);
 *  }, "loader");
 *
 *  // Main thread UI update
 *  auto updateUI = graph.addNode([]{
 *      progressBar.setValue(50);
 *      statusLabel.setText("Processing...");
 *  }, "ui-update", nullptr, ExecutionType::MainThread);
 *
 *  // More background work
 *  auto save = graph.addNode([]{
 *      auto data = getProcessedData();
 *      saveToDisk(data);
 *  }, "saver");
 *
 *  // Wire up dependencies - UI update after load, save after UI
 *  graph.addDependency(load, updateUI);
 *  graph.addDependency(updateUI, save);
 *
 *  // Start execution
 *  graph.execute();
 *  service.start();
 *
 *  // Main thread pump (in your event loop)
 *  while (!graph.isComplete()) {
 *      // Process main thread work
 *      group.executeMainThreadWork(5);  // Max 5 per frame
 *
 *      // Handle UI events
 *      processEvents();
 *      renderFrame();
 *  }
 */
class WorkGraph : public ::EntropyEngine::Core::Debug::Named {
public:
struct WaitResult {
public:
    WaitResult();
    ~WaitResult();
    /**
     * @brief True only if every single node succeeded
     */
    bool allCompleted;
    /**
     * @brief Nodes we couldn't schedule (queue overflow)
     */
    unsigned int droppedCount;
    /**
     * @brief Nodes that threw exceptions
     */
    unsigned int failedCount;
    /**
     * @brief Nodes that ran successfully
     */
    unsigned int completedCount;
};
#if defined(SWIGCSHARP)
%typemap(csconstruct, excode=SWIGEXCODE, directorconnect="\n    SwigDirectorConnect();") EntropyEngine::Core::Concurrency::WorkGraph %{: this($imcall, true) {$excode$directorconnect
    SwigKeep(WorkContractGroup.getCPtr(workContractGroup), () => workContractGroup.SwigRetain());
  }
%}
#elif defined(SWIGPYTHON)
%feature("pythonappend") WorkGraph %{
    if workContractGroup is not None:
        holds = self.__dict__.setdefault("_kept", {})
        key = int(workContractGroup.this)

        if key not in holds:
            holds[key] = workContractGroup.swigRetain()
%}
#endif
%apply Pointer NONNULL { ::EntropyEngine::Core::Concurrency::WorkContractGroup* workContractGroup };
    /**
     * @brief Creates a work graph backed by your thread pool
     *
     * The graph doesn't own the WorkContractGroup - just uses it to schedule work. Multiple graphs can share the same thread pool.
     *
     *  // Typical setup
     *  WorkContractGroup threadPool(1024);  // Shared thread pool
     *  WorkGraph pipeline1(&threadPool);    // Asset processing pipeline
     *  WorkGraph pipeline2(&threadPool);    // Data analysis pipeline
     *  // Both pipelines share the same threads!
     * @param workContractGroup Your thread pool for executing work (must outlive the graph)
     */
    WorkGraph(::EntropyEngine::Core::Concurrency::WorkContractGroup* workContractGroup);
%typemap(check) ::EntropyEngine::Core::Concurrency::WorkContractGroup* workContractGroup;
#if defined(SWIGCSHARP)
%typemap(csconstruct) EntropyEngine::Core::Concurrency::WorkGraph;
#elif defined(SWIGPYTHON)
%feature("pythonappend", "") WorkGraph;
#endif
    virtual ~WorkGraph();
#if defined(SWIGCSHARP)
%typemap(csout, excode=SWIGEXCODE) ::EntropyEngine::Core::Graph::AcyclicNodeHandle< EntropyEngine::Core::Concurrency::WorkGraphNode> addNode {
    $&csclassname ret = new $&csclassname($imcall, true);$excode
    ret.swigHeldOwner = this;
    return ret;
  }
#elif defined(SWIGPYTHON)
%feature("pythonappend") addNode %{
    val._owner = self
%}
#endif
%apply SWIGTYPE NONNULL { std::function<void()> VOLARY_C_ARGUMENT(work, 2) };
#if defined(SWIGC) || defined(SWIGCSHARP)
    /**
     * @brief Adds a task to your workflow - it won't run until its time comes
     *
     * Creates a node that waits for dependencies before running. Thread-safe - can add nodes while graph executes. Use ExecutionType::MainThread for UI updates or other main-thread-only operations.
     *
     *  // Simple task
     *  auto task = graph.addNode([]{
     *      doSomeWork();
     *  }, "worker-1");
     *
     *  // Main thread task
     *  auto uiUpdate = graph.addNode([]{
     *      updateUI();
     *  }, "ui-updater", nullptr, ExecutionType::MainThread);
     *
     *  // Task with captures
     *  std::string filename = "data.txt";
     *  auto loader = graph.addNode([filename]{
     *      loadFile(filename);
     *  }, "file-loader");
     *
     *  // Task with user data
     *  auto* context = new ProcessContext();
     *  auto processor = graph.addNode(
     *      [context]{ context-\>process(); },
     *      "processor",
     *      context  // Attach as user data
     *  );
     * @param work Your task - lambda, function, or any callable
     * @param name Human-readable name for debugging
     * @param userData Your own context pointer
     * @param executionType Where to run: AnyThread (worker pool) or MainThread
     * @return Handle to reference this node
     */
    ::EntropyEngine::Core::Graph::AcyclicNodeHandle< EntropyEngine::Core::Concurrency::WorkGraphNode> addNode(std::function<void()> VOLARY_C_ARGUMENT(work, 2), const std::string& name = "", void* userData = nullptr, EntropyEngine::Core::Concurrency::ExecutionType executionType = ::EntropyEngine::Core::Concurrency::ExecutionType::AnyThread, unsigned int pinnedLane = 0);
#endif
%typemap(check) std::function<void()> VOLARY_C_ARGUMENT(work, 2);
#if defined(SWIGCSHARP)
%typemap(csout) ::EntropyEngine::Core::Graph::AcyclicNodeHandle< EntropyEngine::Core::Concurrency::WorkGraphNode> addNode;
#elif defined(SWIGPYTHON)
%feature("pythonappend", "") addNode;
#endif
    /**
     * @brief Wire up your workflow - tell nodes who they're waiting for
     *
     * Defines execution order: "to" waits for "from" to finish. If "from" fails, "to" is cancelled. Prevents cycles. Thread-safe.
     *
     * \@throws if this would create a cycle
     *
     * \@throws if nodes invalid or completed
     *
     *  // Linear pipeline: A → B → C
     *  auto A = graph.addNode([]{ stepA(); }, "A");
     *  auto B = graph.addNode([]{ stepB(); }, "B");
     *  auto C = graph.addNode([]{ stepC(); }, "C");
     *  graph.addDependency(A, B);  // B waits for A
     *  graph.addDependency(B, C);  // C waits for B
     *
     *  // Fan-out: A → {B, C, D}
     *  auto A = graph.addNode([]{ generateData(); }, "generator");
     *  auto B = graph.addNode([]{ process1(); }, "proc1");
     *  auto C = graph.addNode([]{ process2(); }, "proc2");
     *  auto D = graph.addNode([]{ process3(); }, "proc3");
     *  graph.addDependency(A, B);  // All three process
     *  graph.addDependency(A, C);  // the same data
     *  graph.addDependency(A, D);  // in parallel
     *
     *  // Fan-in: {A, B, C} → D
     *  auto D = graph.addNode([]{ mergeResults(); }, "merger");
     *  graph.addDependency(A, D);  // D waits for
     *  graph.addDependency(B, D);  // all three
     *  graph.addDependency(C, D);  // to complete
     * @param from The prerequisite task
     * @param to The dependent task
     */
    void addDependency(::EntropyEngine::Core::Graph::AcyclicNodeHandle< EntropyEngine::Core::Concurrency::WorkGraphNode> from, const ::EntropyEngine::Core::Graph::AcyclicNodeHandle< EntropyEngine::Core::Concurrency::WorkGraphNode>& to);
    /**
     * @brief Resets execution state so the graph can be re-executed
     *
     * Keeps all nodes and dependencies intact, but resets: - Execution started flag - Pending/completed/failed/dropped counters - Node states back to Pending - Node completion processed flags - Pending dependency counts (restored from edge structure)
     *
     * After reset(), you can call execute() again to re-run the same workflow. This is much faster than destroying and recreating the graph.
     *
     * \@note Not thread-safe with concurrent execute()/wait() calls
     *
     *  // Reusable graph pattern
     *  WorkGraph graph(&threadPool);
     *  auto nodeA = graph.addNode([&data]{ process(data); }, "processor");
     *
     *  for (int frame = 0; frame \< 100; ++frame) {
     *      updateData(data);  // Update what the node operates on
     *      graph.reset();     // Reset execution state
     *      graph.execute();   // Re-run the workflow
     *      graph.wait();
     *  }
     */
    void reset();
    /**
     * @brief Removes all nodes and dependencies from the graph
     *
     * Clears the entire graph structure. After clear(), the graph is empty and ready for new nodes to be added. Use when the workflow structure changes (different number of nodes, different dependencies).
     *
     * \@note Not thread-safe with concurrent operations
     *
     *  // Dynamic workflow that changes structure
     *  if (configurationChanged) {
     *      graph.clear();  // Remove old structure
     *      // Add new nodes based on new configuration
     *      for (auto& task : newTasks) {
     *          graph.addNode(task.work, task.name);
     *      }
     *  } else {
     *      graph.reset();  // Just reset execution state
     *  }
     *  graph.execute();
     */
    void clear();
    /**
     * @brief Lights the fuse on your workflow - starts the cascade of execution
     *
     * Finds and schedules root nodes. Safe to call multiple times. Thread-safe with dynamic modifications.
     *
     *  // Fire and forget
     *  graph.execute();
     *  // Graph is now running in the background
     *
     *  // You can even add more work while it runs!
     *  auto newNode = graph.addNode([]{ lateWork(); });
     *  graph.addDependency(existingNode, newNode);
     *  // newNode will execute when existingNode completes
     */
    void execute();
    /**
     * @brief Suspends graph execution - no new nodes will be scheduled
     *
     * Currently executing nodes will complete, but no new nodes will be scheduled (including yielded nodes trying to reschedule). The graph remains suspended until resume() is called.
     *
     * Thread-safe. Can be called while graph is executing.
     *
     *  graph.execute();
     *  // ... some time later
     *  graph.suspend();  // Pause execution
     *  // ... do something else
     *  graph.resume();   // Continue where we left off
     */
    void suspend();
    /**
     * @brief Resumes graph execution after suspension
     *
     * Allows scheduling to continue. Any nodes that became ready while suspended will be scheduled. Yielded nodes waiting to reschedule will also continue.
     *
     * Thread-safe. Safe to call even if not suspended.
     *
     *  if (needToPause) {
     *      graph.suspend();
     *      handleHighPriorityWork();
     *      graph.resume();
     *  }
     */
    void resume();
    /**
     * @brief Checks if the graph is currently suspended
     * @return true if suspend() was called and resume() hasn't been called yet
     */
    bool isSuspended() const noexcept;
    /**
     * @brief Blocks until your entire workflow finishes - success or failure
     *
     * Synchronization point using condition variables. Returns execution summary. Thread-safe.
     *
     *  graph.execute();
     *  // Do other work while graph runs...
     *
     *  auto result = graph.wait();
     *  if (result.allCompleted) {
     *      LOG_INFO("Workflow completed successfully!");
     *  } else if (result.failedCount \> 0) {
     *      LOG_ERROR("Workflow had {} failures", result.failedCount);
     *      // Check which nodes failed for debugging
     *  } else if (result.droppedCount \> 0) {
     *      LOG_WARN("Dropped {} nodes due to capacity", result.droppedCount);
     *      // Maybe increase WorkContractGroup size?
     *  }
     * @return Execution summary with success/failure counts
     */
    ::EntropyEngine::Core::Concurrency::WorkGraph::WaitResult wait();
    /**
     * @brief Quick non-blocking check if your workflow is done
     *
     * Returns true when all nodes reached terminal state. Perfect for polling in game loops.
     *
     *  // In your game loop
     *  if (!graph.isComplete()) {
     *      renderLoadingScreen();
     *  } else {
     *      auto stats = graph.getStats();
     *      if (stats.failedNodes == 0) {
     *          proceedToNextLevel();
     *      } else {
     *          showErrorDialog();
     *      }
     *  }
     * @return true if all nodes are done, false if work remains
     */
    bool isComplete() const;
    /**
     * @brief Manually drain the deferred queue when capacity becomes available
     *
     * Schedules deferred nodes when capacity frees up. Usually automatic via callbacks.
     *
     *  // After manually cancelling some work
     *  workGroup.cancelSomeContracts();
     *  size_t scheduled = graph.processDeferredNodes();
     *  LOG_INFO("Scheduled {} previously deferred nodes", scheduled);
     * @return How many deferred nodes were successfully scheduled
     */
    unsigned long long processDeferredNodes();
    /**
     * @brief Re-arms yield-until nodes that waited for contract capacity
     *
     * Yield-until nodes wait as timed work contracts, which run once due on whatever pulls them. This re-arms nodes that found no contract slot when they yielded.
     *
     *  // Manual pump without a WorkService
     *  while (running) {
     *      graph.checkTimedDeferrals();
     *      workGroup.executeAllBackgroundWork();
     *  }
     * @return Number of nodes re-armed
     */
    unsigned long long checkTimedDeferrals();
    /**
     * @brief Get the total number of nodes in the graph
     * @return Total node count (useful for checking if graph needs rebuilding)
     */
    unsigned long long getNodeCount() const;
    /**
     * @brief Test if a node handle still points to a real node
     * @param handle The handle to validate
     * @return true if the handle points to a valid node
     */
    bool isHandleValid(const ::EntropyEngine::Core::Graph::AcyclicNodeHandle< EntropyEngine::Core::Concurrency::WorkGraphNode>& handle) const;
};
}
}
}

#if defined(SWIGCSHARP)
%extend EntropyEngine::Core::Graph::AcyclicNodeHandle< EntropyEngine::Core::Concurrency::WorkGraphNode> {
%proxycode %{
  internal object swigHeldOwner;
%}
}
%typemap(csdisposing, methodname="Dispose", methodmodifiers="protected", parameters="bool disposing") EntropyEngine::Core::Graph::AcyclicNodeHandle< EntropyEngine::Core::Concurrency::WorkGraphNode> {
    lock(this) {
      if (swigCPtr.Handle != global::System.IntPtr.Zero) {
        if (swigCMemOwn) {
          swigCMemOwn = false;
          $imcall;
        }
        swigCPtr = new global::System.Runtime.InteropServices.HandleRef(null, global::System.IntPtr.Zero);
      }

      if (disposing) {
        swigHeldOwner = null;
      }
    }
  }
#endif
%template(NodeHandle) EntropyEngine::Core::Graph::AcyclicNodeHandle< EntropyEngine::Core::Concurrency::WorkGraphNode>;
#if defined(SWIGPYTHON)
%feature("kwargs", "0");
#endif
#if defined(SWIGPYTHON)
%feature("kwargs");
#endif
