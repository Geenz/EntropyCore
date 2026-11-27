/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

#include "NodeScheduler.h"

#include <algorithm>
#include <format>

#include "../Logging/Logger.h"
#include "WorkGraph.h"
#include "WorkGraphEvents.h"

// TEMP zone: remove after load attribution
#include <tracy/Tracy.hpp>

#ifdef EntropyDarwin
using std::max;
using std::min;
#endif

namespace EntropyEngine
{
namespace Core
{
namespace Concurrency
{

bool NodeScheduler::scheduleNode(const NodeHandle& node) {
    return scheduleNodeImpl(node, std::nullopt);
}

bool NodeScheduler::scheduleNodeImpl(const NodeHandle& node,
                                     std::optional<std::chrono::steady_clock::time_point> due) {
    if (_config.enableDebugLogging) {
        ENTROPY_LOG_DEBUG_CAT("NodeScheduler", due ? "deferNodeUntil() arming timed contract" : "scheduleNode() called");
    }

    // No lock: graph structure is frozen while a run is in flight (WorkGraph
    // mutators throw between execute() and reset()), so node storage is stable
    // and per-node state is atomic.
    auto* dag = node.handleOwnerAs<Graph::DirectedAcyclicGraph<WorkGraphNode>>();
    auto* nodeData = dag ? dag->getNodeData(node) : nullptr;
    if (!nodeData) {
        if (_config.enableDebugLogging) {
            ENTROPY_LOG_DEBUG_CAT("NodeScheduler", "scheduleNode() - no node data");
        }
        return false;
    }

    {
        // TEMP zone: remove after load attribution
        ZoneNamedN(nodeReadyZone, "WorkGraph::nodeReady", true);
        ZoneTextV(nodeReadyZone, nodeData->name.c_str(), nodeData->name.size());
    }

    RefObject<WorkContractGroup> group = _contractGroup.lock();

    if (!group) {
        ENTROPY_LOG_WARNING_CAT("NodeScheduler", "WorkContractGroup is gone; the node takes the no-capacity path");
    }

    // Check capacity
    if (!group || group->activeCount() >= group->capacity()) {
        if (due) {
            // Timed path: the caller parks the node on the timed capacity queue
            if (_config.enableDebugLogging) {
                ENTROPY_LOG_DEBUG_CAT("NodeScheduler", "No capacity for timed contract");
            }
            return false;
        }
        // Try to defer instead
        if (_config.enableDebugLogging) {
            ENTROPY_LOG_DEBUG_CAT("NodeScheduler", "No capacity, deferring node");
        }
        bool deferred = deferNode(node);
        if (_config.enableDebugLogging) {
            ENTROPY_LOG_DEBUG_CAT("NodeScheduler", "deferNode() returned " + std::to_string(deferred));
        }
        return deferred;
    }

    // Create work wrapper
    auto work = createWorkWrapper(node);

    // Create contract with the node's execution type and pinned lane
    auto handle = group->createContract(std::move(work), nodeData->executionType, nodeData->pinnedLane);
    if (!handle.valid()) {
        if (due) {
            if (_config.enableDebugLogging) {
                ENTROPY_LOG_DEBUG_CAT("NodeScheduler", "createContract failed for timed contract");
            }
            return false;
        }
        // Contract group refused - try to defer
        return deferNode(node);
    }

    // Store handle in node
    nodeData->handle = handle;

    // Schedule the contract; a timed contract becomes due at *due
    auto result = due ? handle.scheduleAt(*due) : handle.schedule();
    if (result != ScheduleResult::Scheduled) {
        // Failed to schedule - defer it
        nodeData->handle = WorkContractHandle();  // Clear invalid handle
        if (due) {
            if (_config.enableDebugLogging) {
                ENTROPY_LOG_DEBUG_CAT("NodeScheduler", "scheduleAt failed for timed contract");
            }
            handle.release();  // Return the fresh slot; the caller parks the node on the timed capacity queue
            return false;
        }
        return deferNode(node);
    }

    // Update statistics
    updateStats(true, false, false);

    // Publish event
    publishScheduledEvent(node);

    // Notify callback
    if (_callbacks.onNodeScheduled) {
        _callbacks.onNodeScheduled(node);
    }

    return true;
}

bool NodeScheduler::deferNode(const NodeHandle& node) {
    // Only the queue mutation happens under _deferredMutex. Stats, events, and
    // callbacks run after it is released: the drop callback cancels dependents
    // (which takes _graphMutex) and updateStats takes _statsMutex, so invoking
    // either under _deferredMutex creates lock-order inversions with getStats()
    // (statsMutex -> deferredMutex) and with any graph-locked caller.
    bool dropped = false;
    size_t queueSize = 0;
    {
        std::lock_guard<std::shared_mutex> lock(_deferredMutex);  // Exclusive lock for modifying queue

        if (_config.enableDebugLogging) {
            ENTROPY_LOG_DEBUG_CAT("NodeScheduler",
                                  "Deferring node, queue size: " + std::to_string(_deferredQueue.size()) +
                                      ", max: " + std::to_string(_config.maxDeferredNodes));
        }

        // Check queue capacity (0 = unlimited)
        if (_config.maxDeferredNodes > 0 && _deferredQueue.size() >= _config.maxDeferredNodes) {
            dropped = true;
        } else {
            _deferredQueue.push_back(node);
            queueSize = _deferredQueue.size();
        }
    }

    if (dropped) {
        auto msg = std::format("NodeScheduler dropping node - deferred queue full (max: {})", _config.maxDeferredNodes);
        ENTROPY_LOG_ERROR_CAT("NodeScheduler", msg);
        updateStats(false, false, true);

        // Notify callback about dropped node
        if (_callbacks.onNodeDropped) {
            _callbacks.onNodeDropped(node);
        }

        return false;
    }

    // Update statistics
    updateStats(false, true, false);

    // Track peak deferred count
    {
        std::lock_guard<std::mutex> statsLock(_statsMutex);
        _stats.peakDeferred = std::max(_stats.peakDeferred, queueSize);
    }

    // Publish event
    if (_eventBus) {
        _eventBus->publish(NodeDeferredEvent(_graph, node, queueSize));
    }

    // Notify callback
    if (_callbacks.onNodeDeferred) {
        _callbacks.onNodeDeferred(node);
    }

    if (_config.enableDebugLogging) {
        ENTROPY_LOG_DEBUG_CAT("NodeScheduler", "Node deferred successfully, queue size now: " + std::to_string(queueSize));
    }

    return true;
}

size_t NodeScheduler::processDeferredNodes(size_t maxToSchedule) {
    // Determine how many to process
    size_t toProcess = maxToSchedule;
    if (toProcess == 0) {
        toProcess = getAvailableCapacity();
    }

    if (toProcess == 0) {
        return 0;  // No capacity
    }

    // Extract nodes from deferred queue
    std::vector<NodeHandle> nodesToSchedule;
    {
        std::lock_guard<std::shared_mutex> lock(_deferredMutex);  // Exclusive lock for modifying queue

        size_t count = std::min(toProcess, _deferredQueue.size());
        nodesToSchedule.reserve(count);

        for (size_t i = 0; i < count; ++i) {
            nodesToSchedule.push_back(_deferredQueue.front());
            _deferredQueue.pop_front();
        }
    }

    // Schedule the nodes
    size_t scheduled = 0;
    for (size_t i = 0; i < nodesToSchedule.size(); ++i) {
        if (scheduleNode(nodesToSchedule[i])) {
            scheduled++;
        } else {
            // scheduleNode returning false means the node was dropped (it
            // re-defers internally on capacity failure). Push the remaining
            // extracted nodes BACK onto the deferred queue - abandoning them
            // here removes them from the scheduling system entirely and
            // strands WorkGraph::wait() forever. push_front in reverse to
            // preserve FIFO order; this may transiently exceed
            // maxDeferredNodes, which beats losing the nodes.
            std::lock_guard<std::shared_mutex> lock(_deferredMutex);
            for (size_t j = nodesToSchedule.size(); j > i + 1; --j) {
                _deferredQueue.push_front(nodesToSchedule[j - 1]);
            }
            break;
        }
    }

    return scheduled;
}

size_t NodeScheduler::scheduleReadyNodes(const std::vector<NodeHandle>& nodes) {
    size_t scheduled = 0;

    // Try batch scheduling if enabled
    if (_config.enableBatchScheduling && nodes.size() > 1) {
        // Schedule in batches for better efficiency
        for (size_t i = 0; i < nodes.size(); i += _config.batchSize) {
            size_t batchEnd = std::min(i + _config.batchSize, nodes.size());

            for (size_t j = i; j < batchEnd; ++j) {
                if (scheduleNode(nodes[j])) {
                    scheduled++;
                } else {
                    // Hit capacity - stop scheduling
                    return scheduled;
                }
            }

            // Check if we should continue
            if (!hasCapacity()) {
                break;
            }
        }
    } else {
        // Schedule one by one
        for (const auto& node : nodes) {
            if (scheduleNode(node)) {
                scheduled++;
            } else {
                // Hit capacity - stop scheduling
                break;
            }
        }
    }

    return scheduled;
}

std::function<void()> NodeScheduler::createWorkWrapper(const NodeHandle& node) {
    return [this, node]() {
        // Check if scheduler has been destroyed
        if (_destroyed.load(std::memory_order_acquire)) {
            return;  // Scheduler is gone, do nothing
        }

        // No graph lock: structure is frozen while a run is in flight
        // (WorkGraph mutators throw between execute() and reset()), so node
        // storage is stable and per-node state is atomic. Holding a shared
        // lock across the work + completion callbacks acquired _graphMutex
        // recursively in onNodeComplete/cancelDependents (UB on shared_mutex,
        // and a deterministic deadlock once a writer queued between the two
        // acquisitions), and self-deadlocked any node work that touched the
        // graph.
        auto* dag = node.handleOwnerAs<Graph::DirectedAcyclicGraph<WorkGraphNode>>();
        auto* nodeData = dag ? dag->getNodeData(node) : nullptr;
        if (!nodeData) {
            return;
        }

        // Cancelled while sitting scheduled or deferred (e.g. a parent failed):
        // skip the work entirely - the cancellation path already accounted for
        // this node in the graph's counters.
        if (nodeData->state.load(std::memory_order_acquire) == NodeState::Cancelled) {
            return;
        }

        // TEMP zone: remove after load attribution
        ZoneNamedN(nodeExecZone, "WorkGraph::nodeExec", true);
        ZoneTextV(nodeExecZone, nodeData->name.c_str(), nodeData->name.size());

        // Notify execution starting (check destroyed flag before each callback)
        if (!_destroyed.load(std::memory_order_acquire) && _callbacks.onNodeExecuting) {
            _callbacks.onNodeExecuting(node);
        }

        // Publish event
        if (!_destroyed.load(std::memory_order_acquire) && _eventBus) {
            _eventBus->publish(NodeExecutingEvent(_graph, node));
        }

        // Execute the work based on variant type
        bool failed = false;
        bool yielded = false;
        bool yieldedUntil = false;
        std::chrono::steady_clock::time_point wakeTime;
        std::exception_ptr exception;

        try {
            if (nodeData->isYieldable) {
                // Handle yieldable work function
                if (auto* yieldableWork = std::get_if<YieldableWorkFunction>(&nodeData->work)) {
                    WorkResultContext result = (*yieldableWork)();
                    if (result.result == WorkResult::Yield) {
                        yielded = true;
                    } else if (result.result == WorkResult::YieldUntil && result.wakeTime) {
                        // Validate that wake time is in the future or current
                        auto now = std::chrono::steady_clock::now();
                        if (*result.wakeTime >= now) {
                            // Future or current time - defer until then
                            yieldedUntil = true;
                            wakeTime = *result.wakeTime;
                        } else {
                            // Past time - treat as immediate yield
                            yielded = true;
                        }
                    }
                }
            } else {
                // Handle legacy void work function
                if (auto* voidWork = std::get_if<std::function<void()>>(&nodeData->work)) {
                    (*voidWork)();
                }
            }
        } catch (...) {
            failed = true;
            exception = std::current_exception();
        }

        // Check if destroyed before notifying completion
        if (_destroyed.load(std::memory_order_acquire)) {
            return;  // Scheduler is gone, skip cleanup
        }

        // Notify completion, failure, or yield
        if (failed) {
            if (_callbacks.onNodeFailed) {
                _callbacks.onNodeFailed(node, exception);
            }
        } else if (yieldedUntil) {
            // Notify timed yield via callback
            if (_callbacks.onNodeYieldedUntil) {
                _callbacks.onNodeYieldedUntil(node, wakeTime);
            }
        } else if (yielded) {
            // Notify immediate yield via callback
            if (_callbacks.onNodeYielded) {
                _callbacks.onNodeYielded(node);
            }
        } else {
            if (_callbacks.onNodeCompleted) {
                _callbacks.onNodeCompleted(node);
            }
        }

        // Note: We cannot process deferred nodes here because the contract
        // hasn't been freed yet. The WorkService will call completeExecution()
        // AFTER this wrapper returns, and only then will capacity be available.
    };
}

void NodeScheduler::updateStats(bool scheduled, bool deferred, bool dropped) {
    std::lock_guard<std::mutex> lock(_statsMutex);

    if (scheduled) {
        _stats.nodesScheduled++;
    }
    if (deferred) {
        _stats.nodesDeferred++;
    }
    if (dropped) {
        _stats.nodesDropped++;
    }
}

void NodeScheduler::publishScheduledEvent(const NodeHandle& node) {
    if (_eventBus) {
        _eventBus->publish(NodeScheduledEvent(_graph, node));
    }
}

bool NodeScheduler::deferNodeUntil(const NodeHandle& node, std::chrono::steady_clock::time_point wakeTime) {
    if (_config.enableDebugLogging) {
        auto now = std::chrono::steady_clock::now();
        auto delay = std::chrono::duration_cast<std::chrono::milliseconds>(wakeTime - now);
        ENTROPY_LOG_DEBUG_CAT("NodeScheduler",
                              "Deferring node until wake time (delay: " + std::to_string(delay.count()) + "ms)");
    }

    auto* dag = node.handleOwnerAs<Graph::DirectedAcyclicGraph<WorkGraphNode>>();
    if (!dag || !dag->getNodeData(node)) {
        if (_config.enableDebugLogging) {
            ENTROPY_LOG_DEBUG_CAT("NodeScheduler", "deferNodeUntil() - no node data");
        }
        return false;
    }

    // The node waits as a timed work contract and runs on the WorkService once due
    if (scheduleNodeImpl(node, wakeTime)) {
        return true;
    }

    // No slot for a timed contract: wait for capacity on the timed queue
    {
        std::lock_guard<std::shared_mutex> lock(_timedDeferredMutex);
        _timedDeferredQueue.push({node, wakeTime});
    }
    if (_config.enableDebugLogging) {
        ENTROPY_LOG_DEBUG_CAT("NodeScheduler", "Timed contract not armed, node waits for capacity");
    }

    return true;
}

size_t NodeScheduler::processTimedDeferredNodes(size_t maxToSchedule) {
    // Entries wait for capacity, not for time: pop them all and re-arm each
    // through the timed path with its original wake time
    std::vector<TimedNode> pending;
    {
        std::lock_guard<std::shared_mutex> lock(_timedDeferredMutex);

        while (!_timedDeferredQueue.empty()) {
            pending.push_back(_timedDeferredQueue.top());
            _timedDeferredQueue.pop();

            // Check if we've hit the limit (0 means no limit)
            if (maxToSchedule > 0 && pending.size() >= maxToSchedule) {
                break;
            }
        }
    }

    if (pending.empty()) {
        return 0;
    }

    if (_config.enableDebugLogging) {
        ENTROPY_LOG_DEBUG_CAT("NodeScheduler",
                              "Re-arming " + std::to_string(pending.size()) + " capacity-deferred timed nodes");
    }

    size_t scheduled = 0;
    for (size_t i = 0; i < pending.size(); ++i) {
        if (scheduleNodeImpl(pending[i].node, pending[i].wakeTime)) {
            scheduled++;
        } else {
            // Still no capacity: re-enqueue the rest with their original wake times
            std::lock_guard<std::shared_mutex> lock(_timedDeferredMutex);
            for (size_t j = i; j < pending.size(); ++j) {
                _timedDeferredQueue.push(pending[j]);
            }
            break;
        }
    }

    return scheduled;
}

}  // namespace Concurrency
}  // namespace Core
}  // namespace EntropyEngine
