/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "Concurrency/Operation.h"
#include "Concurrency/WorkContractGroup.h"
#include "Concurrency/WorkService.h"
#include "Core/RefObject.h"

using namespace EntropyEngine::Core;
using namespace EntropyEngine::Core::Concurrency;

namespace {

constexpr auto WAIT_TIMEOUT = std::chrono::seconds(10);

using TestState = OperationState<int, std::string>;
using TestOperation = Operation<int, std::string>;
using Counter = std::shared_ptr<std::atomic<int>>;

Counter makeCounter() {
    return std::make_shared<std::atomic<int>>(0);
}

bool waitForCount(const Counter& counter, int expected) {
    const auto deadline = std::chrono::steady_clock::now() + WAIT_TIMEOUT;

    while (counter->load() < expected) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    return true;
}

struct CallbackProbe {
    std::atomic<int> count{0};
    std::atomic<std::thread::id> thread{};
    std::atomic<OperationStatus> status{OperationStatus::Pending};
    std::atomic<size_t> lane{0};
};

bool waitForProbe(const std::shared_ptr<CallbackProbe>& probe) {
    const auto deadline = std::chrono::steady_clock::now() + WAIT_TIMEOUT;

    while (probe->count.load() < 1) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    return true;
}

}  // namespace

class OperationTest : public ::testing::Test {
protected:
    void SetUp() override {
        WorkService::Config config;
        config.threadCount = 2;
        _workService = makeRef<WorkService>(config);
        _group = makeRef<WorkContractGroup>(256, "OperationTests", _workService->getThreadCount());
        ASSERT_EQ(_workService->addWorkContractGroup(_group.get()), WorkService::GroupOperationStatus::Added);
        _workService->start();
    }

    void TearDown() override {
        _workService->removeWorkContractGroup(_group.get());
        _workService->stop();
    }

    OperationHooks makeHooks(std::function<void()> release = {}) {
        OperationHooks hooks;
        hooks.release = std::move(release);

        RefObject<WorkContractGroup> group = _group;
        hooks.post = [group](std::function<void()> delivery, ExecutionType where, uint32_t pinnedLane) {
            WorkContractHandle handle = group->createContract(std::move(delivery), where, pinnedLane);

            if (handle.valid()) {
                handle.schedule();
            }
        };
        hooks.pinnedLaneCount = _workService->getThreadCount();
        return hooks;
    }

    template <typename T>
    std::shared_ptr<OperationState<T, std::string>> makeState(std::function<void()> release = {}) {
        return std::make_shared<OperationState<T, std::string>>(makeHooks(std::move(release)));
    }

    std::function<void()> countingRelease(const Counter& counter) {
        return [counter]() {
            counter->fetch_add(1);
        };
    }

    RefObject<WorkService> _workService;
    RefObject<WorkContractGroup> _group;
};

TEST_F(OperationTest, StartsPendingAndCompletes) {
    auto state = makeState<int>();
    TestOperation operation(state);

    EXPECT_EQ(operation.status(), OperationStatus::Pending);
    EXPECT_TRUE(state->complete(42));
    EXPECT_EQ(operation.status(), OperationStatus::Complete);
    EXPECT_EQ(operation.value(), 42);
    EXPECT_TRUE(operation.error().empty());
}

TEST_F(OperationTest, FailStoresErrorAndLeavesValueDefault) {
    auto state = makeState<int>();
    TestOperation operation(state);

    EXPECT_TRUE(state->fail("boom"));
    EXPECT_EQ(operation.status(), OperationStatus::Failed);
    EXPECT_EQ(operation.error(), "boom");
    EXPECT_EQ(operation.value(), 0);
}

TEST_F(OperationTest, ClaimMovesToRunning) {
    auto state = makeState<int>();
    TestOperation operation(state);

    EXPECT_FALSE(state->claimed());
    EXPECT_TRUE(state->tryClaim());
    EXPECT_FALSE(state->tryClaim());
    EXPECT_EQ(operation.status(), OperationStatus::Running);
    EXPECT_TRUE(state->claimed());

    EXPECT_TRUE(state->complete(1));
    EXPECT_EQ(operation.status(), OperationStatus::Complete);
}

TEST_F(OperationTest, WaitReturnsTheHandleAfterAnotherThreadCompletes) {
    auto state = makeState<int>();
    TestOperation operation(state);

    std::thread producer([state]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        state->complete(7);
    });

    const TestOperation& waited = operation.wait();
    EXPECT_EQ(&waited, &operation);
    EXPECT_EQ(operation.status(), OperationStatus::Complete);
    EXPECT_EQ(operation.value(), 7);

    producer.join();
}

TEST_F(OperationTest, TimedWaitTimesOutThenSucceeds) {
    auto state = makeState<int>();
    TestOperation operation(state);

    EXPECT_FALSE(operation.wait(std::chrono::milliseconds(20)));
    EXPECT_EQ(operation.status(), OperationStatus::Pending);

    EXPECT_TRUE(state->complete(3));
    EXPECT_TRUE(operation.wait(WAIT_TIMEOUT));
}

TEST_F(OperationTest, FirstFinisherWins) {
    Counter released = makeCounter();
    auto state = makeState<int>(countingRelease(released));
    TestOperation operation(state);
    int callbacks = 0;

    ASSERT_TRUE(operation.onComplete([&callbacks](const TestOperation& completed) {
        ++callbacks;
        EXPECT_EQ(completed.status(), OperationStatus::Complete);
        EXPECT_EQ(completed.value(), 5);
    }, ExecutionType::MainThread));

    EXPECT_TRUE(state->complete(5));
    EXPECT_FALSE(state->fail("late"));
    EXPECT_FALSE(state->finishCancelled("later"));
    _workService->executeMainThreadWork();
    EXPECT_EQ(operation.status(), OperationStatus::Complete);
    EXPECT_EQ(operation.value(), 5);
    EXPECT_TRUE(operation.error().empty());
    EXPECT_EQ(released->load(), 1);
    EXPECT_EQ(callbacks, 1);
}

TEST_F(OperationTest, ConcurrentFinishersExactlyOneWins) {
    constexpr int ROUNDS = 200;
    constexpr int THREAD_COUNT = 8;
    constexpr int WINNER_NONE = 0;
    constexpr int WINNER_COMPLETE = 1;
    constexpr int WINNER_FAIL = 2;
    constexpr int WINNER_CANCEL = 3;

    for (int round = 0; round < ROUNDS; ++round) {
        Counter released = makeCounter();
        auto state = makeState<int>(countingRelease(released));
        TestOperation operation(state);

        std::atomic<bool> go{false};
        std::atomic<int> directWins{0};
        std::atomic<int> winnerKind{WINNER_NONE};
        std::vector<std::thread> threads;

        for (int index = 0; index < THREAD_COUNT; ++index) {
            threads.emplace_back([&, index]() {
                while (!go.load(std::memory_order_acquire)) {
                    std::this_thread::yield();
                }

                const int kind = index % 4;

                if (kind == 0) {
                    if (state->complete(7)) {
                        directWins.fetch_add(1);
                        winnerKind.store(WINNER_COMPLETE);
                    }
                } else if (kind == 1) {
                    if (state->fail("failed")) {
                        directWins.fetch_add(1);
                        winnerKind.store(WINNER_FAIL);
                    }
                } else if (kind == 2) {
                    if (state->finishCancelled("cancelled")) {
                        directWins.fetch_add(1);
                        winnerKind.store(WINNER_CANCEL);
                    }
                } else {
                    state->requestCancel("requested");
                }
            });
        }

        go.store(true, std::memory_order_release);

        for (auto& thread : threads) {
            thread.join();
        }

        ASSERT_TRUE(operation.wait(WAIT_TIMEOUT));
        ASSERT_LE(directWins.load(), 1);
        EXPECT_EQ(released->load(), 1);

        const int kind = winnerKind.load();

        if (kind == WINNER_COMPLETE) {
            EXPECT_EQ(operation.status(), OperationStatus::Complete);
            EXPECT_EQ(operation.value(), 7);
            EXPECT_TRUE(operation.error().empty());
        } else if (kind == WINNER_FAIL) {
            EXPECT_EQ(operation.status(), OperationStatus::Failed);
            EXPECT_EQ(operation.error(), "failed");
            EXPECT_EQ(operation.value(), 0);
        } else if (kind == WINNER_CANCEL) {
            EXPECT_EQ(operation.status(), OperationStatus::Cancelled);
            EXPECT_EQ(operation.error(), "cancelled");
        } else {
            EXPECT_EQ(operation.status(), OperationStatus::Cancelled);
            EXPECT_EQ(operation.error(), "requested");
        }
    }
}

TEST_F(OperationTest, ReleaseHookRunsBeforeStatusIsPublished) {
    auto probeState = std::make_shared<std::atomic<TestState*>>(nullptr);
    auto hookRan = std::make_shared<std::atomic<bool>>(false);
    auto sawFinished = std::make_shared<std::atomic<bool>>(false);

    auto state = makeState<int>([probeState, hookRan, sawFinished]() {
        TestState* probe = probeState->load();

        if (probe != nullptr) {
            sawFinished->store(probe->finished());
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        hookRan->store(true);
    });
    probeState->store(state.get());
    TestOperation operation(state);

    std::atomic<bool> flagSeenByWaiter{false};
    std::thread waiter([&]() {
        operation.wait();
        flagSeenByWaiter.store(hookRan->load());
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    EXPECT_TRUE(state->complete(1));
    waiter.join();

    EXPECT_FALSE(sawFinished->load());
    EXPECT_TRUE(flagSeenByWaiter.load());
}

TEST_F(OperationTest, CancelBeforeClaimFinishesCancelled) {
    Counter released = makeCounter();
    auto state = makeState<int>(countingRelease(released));
    TestOperation operation(state);

    operation.cancel();

    EXPECT_EQ(operation.status(), OperationStatus::Cancelled);
    EXPECT_TRUE(operation.error().empty());
    EXPECT_FALSE(state->tryClaim());
    EXPECT_EQ(released->load(), 1);
}

TEST_F(OperationTest, CancelAfterClaimOnlyRequests) {
    auto state = makeState<int>();
    TestOperation operation(state);

    EXPECT_TRUE(state->tryClaim());
    operation.cancel();

    EXPECT_EQ(operation.status(), OperationStatus::Running);
    EXPECT_TRUE(state->cancelRequested());

    EXPECT_TRUE(state->finishCancelled("stopped"));
    EXPECT_EQ(operation.status(), OperationStatus::Cancelled);
    EXPECT_EQ(operation.error(), "stopped");
}

TEST_F(OperationTest, CancelWaitsForFinishWhenTheProducerAsks) {
    OperationHooks hooks = makeHooks();
    hooks.cancelWaitsForFinish = true;

    auto state = std::make_shared<TestState>(std::move(hooks));
    TestOperation operation(state);
    ASSERT_TRUE(state->tryClaim());

    auto cancelReturned = std::make_shared<std::atomic<bool>>(false);
    std::thread canceller([state, cancelReturned]() {
        state->requestCancel();
        cancelReturned->store(true);
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const bool returnedEarly = cancelReturned->load();
    const bool requested = state->cancelRequested();

    EXPECT_TRUE(state->complete(1));
    canceller.join();

    EXPECT_FALSE(returnedEarly);
    EXPECT_TRUE(requested);
    EXPECT_TRUE(cancelReturned->load());
    EXPECT_EQ(operation.status(), OperationStatus::Complete);
    EXPECT_EQ(operation.value(), 1);
}

TEST_F(OperationTest, CancelBeforeClaimDoesNotWaitEvenWhenAsked) {
    OperationHooks hooks = makeHooks();
    hooks.cancelWaitsForFinish = true;

    auto state = std::make_shared<TestState>(std::move(hooks));
    TestOperation operation(state);

    operation.cancel();

    EXPECT_EQ(operation.status(), OperationStatus::Cancelled);
    EXPECT_FALSE(state->tryClaim());
}

TEST_F(OperationTest, CancelAfterCompletionIsNoOp) {
    Counter released = makeCounter();
    auto state = makeState<int>(countingRelease(released));
    TestOperation operation(state);

    EXPECT_TRUE(state->complete(5));
    operation.cancel();

    EXPECT_EQ(operation.status(), OperationStatus::Complete);
    EXPECT_EQ(operation.value(), 5);
    EXPECT_TRUE(operation.error().empty());
    EXPECT_EQ(released->load(), 1);
}

TEST_F(OperationTest, CancelRequestedFollowsTheProducersCancelSource) {
    auto sourceFlag = std::make_shared<std::atomic<bool>>(false);
    OperationHooks hooks = makeHooks();
    hooks.cancelRequested = [sourceFlag]() {
        return sourceFlag->load();
    };

    auto state = std::make_shared<TestState>(std::move(hooks));
    EXPECT_TRUE(state->tryClaim());
    EXPECT_FALSE(state->cancelRequested());

    sourceFlag->store(true);
    EXPECT_TRUE(state->cancelRequested());

    auto plainState = makeState<int>();
    EXPECT_TRUE(plainState->tryClaim());
    EXPECT_FALSE(plainState->cancelRequested());

    TestOperation plainOperation(plainState);
    plainOperation.cancel();
    EXPECT_TRUE(plainState->cancelRequested());

    EXPECT_TRUE(state->complete(1));
    EXPECT_TRUE(plainState->complete(1));
}

TEST_F(OperationTest, AnyThreadCallbackRunsOnAWorker) {
    auto state = makeState<int>();
    TestOperation operation(state);
    auto probe = std::make_shared<CallbackProbe>();

    ASSERT_TRUE(operation.onComplete(
        [probe](const TestOperation& finished) {
            probe->thread.store(std::this_thread::get_id());
            probe->status.store(finished.status());
            probe->count.fetch_add(1);
        },
        ExecutionType::AnyThread));

    EXPECT_TRUE(state->complete(1));

    ASSERT_TRUE(waitForProbe(probe));
    EXPECT_NE(probe->thread.load(), std::this_thread::get_id());
    EXPECT_EQ(probe->status.load(), OperationStatus::Complete);
}

TEST_F(OperationTest, MainThreadCallbackRunsOnlyWhenPumped) {
    auto state = makeState<int>();
    TestOperation operation(state);
    auto probe = std::make_shared<CallbackProbe>();

    ASSERT_TRUE(operation.onComplete(
        [probe](const TestOperation& finished) {
            probe->thread.store(std::this_thread::get_id());
            probe->status.store(finished.status());
            probe->count.fetch_add(1);
        },
        ExecutionType::MainThread));

    EXPECT_TRUE(state->complete(1));

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_EQ(probe->count.load(), 0);

    const auto deadline = std::chrono::steady_clock::now() + WAIT_TIMEOUT;

    while (probe->count.load() < 1 && std::chrono::steady_clock::now() < deadline) {
        _workService->executeMainThreadWork();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    ASSERT_EQ(probe->count.load(), 1);
    EXPECT_EQ(probe->thread.load(), std::this_thread::get_id());
    EXPECT_EQ(probe->status.load(), OperationStatus::Complete);
}

TEST_F(OperationTest, PinnedCallbackRunsOnItsLane) {
    auto state = makeState<int>();
    TestOperation operation(state);
    auto probe = std::make_shared<CallbackProbe>();
    const uint32_t lane = static_cast<uint32_t>(_workService->getThreadCount() - 1);

    ASSERT_TRUE(operation.onComplete(
        [probe](const TestOperation&) {
            probe->lane.store(WorkService::getThreadId());
            probe->count.fetch_add(1);
        },
        ExecutionType::PinnedThread, lane));

    EXPECT_TRUE(state->complete(1));

    ASSERT_TRUE(waitForProbe(probe));
    EXPECT_EQ(probe->lane.load(), static_cast<size_t>(lane));
}

TEST_F(OperationTest, PinnedLaneOutOfRangeIsRefused) {
    auto state = makeState<int>();
    TestOperation operation(state);
    const uint32_t laneCount = static_cast<uint32_t>(_workService->getThreadCount());

    EXPECT_FALSE(operation.onComplete(
        [](const TestOperation&) {
        },
        ExecutionType::PinnedThread, laneCount));

    EXPECT_TRUE(state->complete(1));
}

TEST_F(OperationTest, CallbackAddedAfterCompletionStillRuns) {
    auto state = makeState<int>();
    TestOperation operation(state);
    Counter ran = makeCounter();

    EXPECT_TRUE(state->complete(9));

    ASSERT_TRUE(operation.onComplete(
        [ran](const TestOperation& finished) {
            if (finished.status() == OperationStatus::Complete && finished.value() == 9) {
                ran->fetch_add(1);
            }
        },
        ExecutionType::AnyThread));

    EXPECT_TRUE(waitForCount(ran, 1));
}

TEST_F(OperationTest, ThrowingCallbackIsContained) {
    auto state = makeState<int>();
    TestOperation operation(state);
    Counter threw = makeCounter();
    Counter ran = makeCounter();

    ASSERT_TRUE(operation.onComplete(
        [threw](const TestOperation&) {
            threw->fetch_add(1);
            throw std::runtime_error("callback failure");
        },
        ExecutionType::AnyThread));

    ASSERT_TRUE(operation.onComplete(
        [ran](const TestOperation&) {
            ran->fetch_add(1);
        },
        ExecutionType::AnyThread));

    EXPECT_TRUE(state->complete(1));

    EXPECT_TRUE(waitForCount(threw, 1));
    EXPECT_TRUE(waitForCount(ran, 1));
}

TEST_F(OperationTest, NoPostHookRefusesCallbacks) {
    auto state = std::make_shared<TestState>(OperationHooks{});
    TestOperation operation(state);

    EXPECT_FALSE(operation.onComplete(
        [](const TestOperation&) {
        },
        ExecutionType::AnyThread));

    EXPECT_TRUE(state->complete(1));
    EXPECT_EQ(operation.status(), OperationStatus::Complete);
}

TEST_F(OperationTest, DroppingHandlesDoesNotCancel) {
    Counter released = makeCounter();
    auto state = makeState<int>(countingRelease(released));

    {
        TestOperation first(state);
        TestOperation second(first);
    }

    EXPECT_EQ(state->status(), OperationStatus::Pending);
    EXPECT_EQ(released->load(), 0);

    EXPECT_TRUE(state->complete(11));
    EXPECT_EQ(state->status(), OperationStatus::Complete);
    EXPECT_EQ(released->load(), 1);
}

TEST_F(OperationTest, ValueWaitsForCompletion) {
    auto state = makeState<int>();
    TestOperation operation(state);

    std::chrono::steady_clock::time_point returnedAt;
    int observedValue = 0;
    std::thread reader([&]() {
        observedValue = operation.value();
        returnedAt = std::chrono::steady_clock::now();
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    const auto completingAt = std::chrono::steady_clock::now();
    EXPECT_TRUE(state->complete(13));
    reader.join();

    EXPECT_EQ(observedValue, 13);
    EXPECT_GE(returnedAt, completingAt);
}

TEST_F(OperationTest, ChainedAccessorsOnTemporaryHandleOutliveTheState) {
    using ListState = OperationState<std::vector<int>, std::string>;
    using ListOperation = Operation<std::vector<int>, std::string>;

    std::weak_ptr<ListState> weakState;
    auto makeFinished = [&]() {
        auto state = makeState<std::vector<int>>();
        weakState = state;
        state->complete(std::vector<int>{1, 2, 3});
        return ListOperation(std::move(state));
    };

    const std::vector<int>& values = makeFinished().wait().value();
    EXPECT_TRUE(weakState.expired());
    ASSERT_EQ(values.size(), 3u);
    EXPECT_EQ(values[2], 3);

    int sum = 0;

    for (int entry : makeFinished().wait().value()) {
        sum += entry;
    }

    EXPECT_EQ(sum, 6);

    auto makeFailed = [&]() {
        auto state = makeState<std::vector<int>>();
        weakState = state;
        state->fail("failure text");
        return ListOperation(std::move(state));
    };

    const std::string& message = makeFailed().wait().error();
    EXPECT_TRUE(weakState.expired());
    EXPECT_EQ(message, "failure text");
}
