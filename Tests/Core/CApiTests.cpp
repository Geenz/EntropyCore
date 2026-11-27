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
#include <thread>
#include <vector>

#include "Concurrency/IWorkScheduler.h"
#include "Concurrency/WorkGraph.h"
#include "Concurrency/WorkService.h"
#include "generated/entropy_core.h"

namespace Native = EntropyEngine::Core::Concurrency;

extern "C" int cApiCompileCheck(void);

namespace {

template <typename T, void (*Delete)(T*)>
struct CApiDeleter {
    void operator()(T* item) const { Delete(item); }
};

template <typename T, void (*Delete)(T*)>
using CApiOwner = std::unique_ptr<T, CApiDeleter<T, Delete>>;

using ServiceOwner = CApiOwner<entropy_core_WorkService, entropy_core_WorkService_delete>;
using GroupOwner = CApiOwner<entropy_core_WorkContractGroup, entropy_core_WorkContractGroup_delete>;
using HandleOwner = CApiOwner<entropy_core_WorkContractHandle, entropy_core_WorkContractHandle_delete>;
using GraphOwner = CApiOwner<entropy_core_WorkGraph, entropy_core_WorkGraph_delete>;
using NodeOwner = CApiOwner<entropy_core_NodeHandle, entropy_core_NodeHandle_delete>;
using WaitOwner = CApiOwner<entropy_core_WorkGraphWaitResult, entropy_core_WorkGraphWaitResult_delete>;
using ConfigOwner = CApiOwner<entropy_core_WorkServiceConfig, entropy_core_WorkServiceConfig_delete>;

struct ReleaseProbe {
    std::atomic<int> invocations{0};
    std::atomic<int> releases{0};
};

void countInvocation(void* context) {
    static_cast<ReleaseProbe*>(context)->invocations.fetch_add(1);
}

void countRelease(void* context) {
    static_cast<ReleaseProbe*>(context)->releases.fetch_add(1);
}

VolarySwigTask trackedTask(ReleaseProbe& probe) {
    return {countInvocation, &probe, countRelease};
}

struct NodeProbe {
    std::atomic<int>& sequence;
    int position = -1;
};

void stampProbe(void* context) {
    auto& probe = *static_cast<NodeProbe*>(context);
    probe.position = probe.sequence.fetch_add(1);
}

class CApiServiceTest : public ::testing::Test {
protected:
    void SetUp() override {
        ConfigOwner config(entropy_core_WorkServiceConfig_new());
        ASSERT_TRUE(config);
        entropy_core_WorkServiceConfig_threadCount_set(config.get(), 2);
        service.reset(entropy_core_WorkService_new(config.get()));
        group.reset(entropy_core_WorkContractGroup_new(256, "CApiServiceTest", 0));
        ASSERT_TRUE(service);
        ASSERT_TRUE(group);
        EXPECT_EQ(entropy_core_WorkService_addWorkContractGroup(service.get(), group.get()),
                  entropy_core_WorkService_WorkServiceGroupOperationStatus_Added);
        entropy_core_WorkService_start(service.get());
        ASSERT_EQ(entropy_core_SWIG_CException_get_pending(), nullptr);
    }

    void TearDown() override {
        if (service) {
            entropy_core_WorkService_stop(service.get());
            if (group) {
                EXPECT_EQ(entropy_core_WorkService_removeWorkContractGroup(service.get(), group.get()),
                          entropy_core_WorkService_WorkServiceGroupOperationStatus_Removed);
            }
        }
        entropy_core_SWIG_CException_reset_pending();
    }

    GroupOwner group;
    ServiceOwner service;
};

TEST(CApi, WorkContractGroup_CreateScheduleWaitRelease) {
    ReleaseProbe probe;
    GroupOwner group(entropy_core_WorkContractGroup_new(64, "CApiContract", 0));
    ASSERT_TRUE(group);
    EXPECT_EQ(entropy_core_WorkContractGroup_capacity(group.get()), 64u);
    HandleOwner handle(entropy_core_WorkContractGroup_createContract(group.get(), trackedTask(probe), entropy_core_ExecutionType_AnyThread, 0));
    ASSERT_TRUE(handle);
    ASSERT_TRUE(entropy_core_WorkContractHandle_valid(handle.get()));
    EXPECT_EQ(entropy_core_WorkContractGroup_activeCount(group.get()), 1u);
    ASSERT_EQ(entropy_core_WorkContractHandle_schedule(handle.get()), entropy_core_ScheduleResult_Scheduled);
    EXPECT_EQ(entropy_core_WorkContractGroup_scheduledCount(group.get()), 1u);

    entropy_core_WorkContractGroup_executeAllBackgroundWork(group.get());
    entropy_core_WorkContractGroup_wait(group.get());
    EXPECT_EQ(entropy_core_WorkContractGroup_scheduledCount(group.get()), 0u);
    EXPECT_EQ(probe.invocations.load(), 1);

    entropy_core_WorkContractHandle_release(handle.get());
    EXPECT_FALSE(entropy_core_WorkContractHandle_valid(handle.get()));
    EXPECT_EQ(probe.releases.load(), 1);
    handle.reset();
    group.reset();
    EXPECT_EQ(probe.releases.load(), 1);
}

TEST(CApi, WorkContractGroup_RetainReleaseBalance) {
    GroupOwner original(entropy_core_WorkContractGroup_new(64, "CApiRetain", 0));
    ASSERT_TRUE(original);
    GroupOwner retained(entropy_core_WorkContractGroup_swigRetain(original.get()));
    EXPECT_EQ(original.get(), retained.get());
    original.reset();
    ASSERT_TRUE(retained);
    EXPECT_EQ(entropy_core_WorkContractGroup_capacity(retained.get()), 64u);
}

TEST(CApi, WorkContractHandle_ScheduleAfterRunsWhenDue) {
    ReleaseProbe probe;
    GroupOwner group(entropy_core_WorkContractGroup_new(64, "CApiDelayed", 0));
    ASSERT_TRUE(group);
    HandleOwner handle(entropy_core_WorkContractGroup_createContract(group.get(), trackedTask(probe), entropy_core_ExecutionType_AnyThread, 0));
    ASSERT_TRUE(handle);
    constexpr long long delayNanoseconds = 20'000'000;
    ASSERT_EQ(entropy_core_WorkContractHandle_scheduleAfter(handle.get(), delayNanoseconds), entropy_core_ScheduleResult_Scheduled);
    EXPECT_EQ(entropy_core_WorkContractGroup_timedCount(group.get()), 1u);
    EXPECT_EQ(probe.invocations.load(), 0);

    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    entropy_core_WorkContractGroup_executeAllBackgroundWork(group.get());
    entropy_core_WorkContractGroup_wait(group.get());
    EXPECT_EQ(probe.invocations.load(), 1);
    entropy_core_WorkContractHandle_release(handle.get());
    EXPECT_EQ(probe.releases.load(), 1);
}

TEST_F(CApiServiceTest, WorkService_RunsScheduledContracts) {
    ASSERT_TRUE(entropy_core_WorkService_isRunning(service.get()));
    EXPECT_GT(entropy_core_WorkService_getThreadCount(service.get()), 0u);
    ReleaseProbe probe;
    std::vector<HandleOwner> handles;

    for (int index = 0; index < 32; ++index) {
        handles.emplace_back(entropy_core_WorkContractGroup_createContract(group.get(), trackedTask(probe), entropy_core_ExecutionType_AnyThread, 0));
        ASSERT_TRUE(handles.back());
        EXPECT_EQ(entropy_core_WorkContractHandle_schedule(handles.back().get()), entropy_core_ScheduleResult_Scheduled);
    }
    entropy_core_WorkContractGroup_wait(group.get());
    EXPECT_EQ(probe.invocations.load(), 32);
    for (const HandleOwner& handle : handles) {
        entropy_core_WorkContractHandle_release(handle.get());
    }
    EXPECT_EQ(probe.releases.load(), 32);
}

TEST_F(CApiServiceTest, WorkService_ExecutesMainThreadWork) {
    ReleaseProbe probe;
    HandleOwner handle(entropy_core_WorkContractGroup_createContract(group.get(), trackedTask(probe), entropy_core_ExecutionType_MainThread, 0));
    ASSERT_TRUE(handle);
    ASSERT_EQ(entropy_core_WorkContractHandle_schedule(handle.get()), entropy_core_ScheduleResult_Scheduled);
    EXPECT_TRUE(entropy_core_WorkService_hasMainThreadWork(service.get()));
    EXPECT_EQ(entropy_core_WorkContractGroup_executeMainThreadWork(group.get(), 10), 1u);
    EXPECT_EQ(probe.invocations.load(), 1);
    entropy_core_WorkContractHandle_release(handle.get());
}

TEST_F(CApiServiceTest, WorkGraph_DependencyOrderAndWaitResult) {
    std::atomic<int> sequence{0};
    NodeProbe first{sequence};
    NodeProbe second{sequence};
    NodeProbe third{sequence};
    GraphOwner graph(entropy_core_WorkGraph_new(group.get()));
    ASSERT_TRUE(graph);
    NodeOwner a(entropy_core_WorkGraph_addNode(graph.get(), {stampProbe, &first, nullptr}, "first", nullptr, entropy_core_ExecutionType_AnyThread, 0));
    NodeOwner b(entropy_core_WorkGraph_addNode(graph.get(), {stampProbe, &second, nullptr}, "second", nullptr, entropy_core_ExecutionType_AnyThread, 0));
    NodeOwner c(entropy_core_WorkGraph_addNode(graph.get(), {stampProbe, &third, nullptr}, "third", nullptr, entropy_core_ExecutionType_AnyThread, 0));
    ASSERT_TRUE(a && b && c);
    EXPECT_TRUE(entropy_core_WorkGraph_isHandleValid(graph.get(), a.get()));
    EXPECT_EQ(entropy_core_WorkGraph_getNodeCount(graph.get()), 3u);
    entropy_core_WorkGraph_addDependency(graph.get(), a.get(), b.get());
    entropy_core_WorkGraph_addDependency(graph.get(), b.get(), c.get());
    ASSERT_EQ(entropy_core_SWIG_CException_get_pending(), nullptr);
    entropy_core_WorkGraph_execute(graph.get());
    WaitOwner result(entropy_core_WorkGraph_wait(graph.get()));
    ASSERT_TRUE(result);
    EXPECT_TRUE(entropy_core_WorkGraphWaitResult_allCompleted_get(result.get()));
    EXPECT_EQ(entropy_core_WorkGraphWaitResult_completedCount_get(result.get()), 3u);
    EXPECT_EQ(entropy_core_WorkGraphWaitResult_failedCount_get(result.get()), 0u);
    EXPECT_EQ(entropy_core_WorkGraphWaitResult_droppedCount_get(result.get()), 0u);
    EXPECT_EQ(first.position, 0);
    EXPECT_EQ(second.position, 1);
    EXPECT_EQ(third.position, 2);
}

TEST_F(CApiServiceTest, WorkGraph_ReportsNativeErrorsOnCallingThread) {
    ReleaseProbe probe;
    GraphOwner graph(entropy_core_WorkGraph_new(group.get()));
    ASSERT_TRUE(graph);
    NodeOwner node(entropy_core_WorkGraph_addNode(graph.get(), trackedTask(probe), "first", nullptr, entropy_core_ExecutionType_AnyThread, 0));
    ASSERT_TRUE(node);
    entropy_core_WorkGraph_execute(graph.get());
    WaitOwner result(entropy_core_WorkGraph_wait(graph.get()));
    ASSERT_TRUE(result);

    NodeOwner rejected(entropy_core_WorkGraph_addNode(graph.get(), trackedTask(probe), "late", nullptr, entropy_core_ExecutionType_AnyThread, 0));
    EXPECT_FALSE(rejected);
    EXPECT_NE(entropy_core_SWIG_CException_get_pending(), nullptr);
    entropy_core_SWIG_CException_reset_pending();

    entropy_core_WorkGraph_execute(graph.get());
    entropy_core_SWIG_CException* error = entropy_core_SWIG_CException_get_pending();
    ASSERT_NE(error, nullptr);
    EXPECT_STREQ(entropy_core_SWIG_CException_msg_get(error), "WorkGraph execution already started");
    bool otherThreadHadError = true;
    std::thread reader([&] { otherThreadHadError = entropy_core_SWIG_CException_get_pending() != nullptr; });
    reader.join();
    EXPECT_FALSE(otherThreadHadError);
    entropy_core_SWIG_CException_reset_pending();
}

TEST_F(CApiServiceTest, WorkGraph_ReleasesNodeUserDataOnceWhenDestroyed) {
    ReleaseProbe probe;
    GraphOwner graph(entropy_core_WorkGraph_new(group.get()));
    ASSERT_TRUE(graph);
    NodeOwner node(entropy_core_WorkGraph_addNode(graph.get(), trackedTask(probe), "owned", nullptr, entropy_core_ExecutionType_AnyThread, 0));
    ASSERT_TRUE(node);
    entropy_core_WorkGraph_execute(graph.get());
    WaitOwner result(entropy_core_WorkGraph_wait(graph.get()));
    ASSERT_TRUE(result);
    EXPECT_EQ(probe.invocations.load(), 1);
    EXPECT_EQ(probe.releases.load(), 0);
    node.reset();
    graph.reset();
    EXPECT_EQ(probe.releases.load(), 1);
}

TEST(CApi, Callback_ReleasesOnRejectedRegistration) {
    ReleaseProbe probe;
    GroupOwner group(entropy_core_WorkContractGroup_new(64, "CApiInvalidCallback", 0));
    ASSERT_TRUE(group);
    HandleOwner invalid(entropy_core_WorkContractGroup_createContract(
        group.get(), {nullptr, &probe, countRelease}, entropy_core_ExecutionType_AnyThread, 0));
    EXPECT_FALSE(invalid);
    EXPECT_NE(entropy_core_SWIG_CException_get_pending(), nullptr);
    entropy_core_SWIG_CException_reset_pending();
    EXPECT_EQ(probe.releases.load(), 1);
    EXPECT_EQ(probe.invocations.load(), 0);
}

TEST(CApi, ConfigDefaults_MatchCppDefaults) {
    const Native::WorkService::Config expectedService{};
    ConfigOwner config(entropy_core_WorkServiceConfig_new());
    ASSERT_TRUE(config);
    EXPECT_EQ(entropy_core_WorkServiceConfig_threadCount_get(config.get()), expectedService.threadCount);
    EXPECT_EQ(entropy_core_WorkServiceConfig_maxSoftFailureCount_get(config.get()), expectedService.maxSoftFailureCount);
    EXPECT_EQ(entropy_core_WorkServiceConfig_failureSleepTime_get(config.get()), expectedService.failureSleepTime);
    entropy_core_IWorkSchedulerConfig* scheduler = entropy_core_WorkServiceConfig_schedulerConfig_get(config.get());
    ASSERT_NE(scheduler, nullptr);
    EXPECT_EQ(entropy_core_IWorkSchedulerConfig_maxConsecutiveExecutionCount_get(scheduler),
              expectedService.schedulerConfig.maxConsecutiveExecutionCount);
    EXPECT_EQ(entropy_core_IWorkSchedulerConfig_updateCycleInterval_get(scheduler), expectedService.schedulerConfig.updateCycleInterval);
    EXPECT_EQ(entropy_core_IWorkSchedulerConfig_failureSleepTime_get(scheduler), expectedService.schedulerConfig.failureSleepTime);
    EXPECT_EQ(entropy_core_IWorkSchedulerConfig_threadCount_get(scheduler), expectedService.schedulerConfig.threadCount);

    const Native::WorkGraph::WaitResult expectedWait{};
    WaitOwner result(entropy_core_WorkGraphWaitResult_new());
    ASSERT_TRUE(result);
    EXPECT_EQ(entropy_core_WorkGraphWaitResult_allCompleted_get(result.get()), expectedWait.allCompleted);
    EXPECT_EQ(entropy_core_WorkGraphWaitResult_droppedCount_get(result.get()), expectedWait.droppedCount);
    EXPECT_EQ(entropy_core_WorkGraphWaitResult_failedCount_get(result.get()), expectedWait.failedCount);
    EXPECT_EQ(entropy_core_WorkGraphWaitResult_completedCount_get(result.get()), expectedWait.completedCount);
}

TEST(CApi, Enums_MatchCppValues) {
    EXPECT_EQ(entropy_core_ScheduleResult_Scheduled, static_cast<int>(Native::ScheduleResult::Scheduled));
    EXPECT_EQ(entropy_core_ScheduleResult_AlreadyScheduled, static_cast<int>(Native::ScheduleResult::AlreadyScheduled));
    EXPECT_EQ(entropy_core_ScheduleResult_NotScheduled, static_cast<int>(Native::ScheduleResult::NotScheduled));
    EXPECT_EQ(entropy_core_ScheduleResult_Executing, static_cast<int>(Native::ScheduleResult::Executing));
    EXPECT_EQ(entropy_core_ScheduleResult_Invalid, static_cast<int>(Native::ScheduleResult::Invalid));
    EXPECT_EQ(entropy_core_ScheduleResult_TryAgainLater, static_cast<int>(Native::ScheduleResult::TryAgainLater));
    EXPECT_EQ(entropy_core_ExecutionType_AnyThread, static_cast<int>(Native::ExecutionType::AnyThread));
    EXPECT_EQ(entropy_core_ExecutionType_MainThread, static_cast<int>(Native::ExecutionType::MainThread));
    EXPECT_EQ(entropy_core_ExecutionType_PinnedThread, static_cast<int>(Native::ExecutionType::PinnedThread));
    EXPECT_EQ(entropy_core_WorkService_WorkServiceGroupOperationStatus_Added,
              static_cast<int>(Native::WorkService::GroupOperationStatus::Added));
    EXPECT_EQ(entropy_core_WorkService_WorkServiceGroupOperationStatus_Removed,
              static_cast<int>(Native::WorkService::GroupOperationStatus::Removed));
    EXPECT_EQ(entropy_core_WorkService_WorkServiceGroupOperationStatus_OutOfSpace,
              static_cast<int>(Native::WorkService::GroupOperationStatus::OutOfSpace));
    EXPECT_EQ(entropy_core_WorkService_WorkServiceGroupOperationStatus_Exists,
              static_cast<int>(Native::WorkService::GroupOperationStatus::Exists));
    EXPECT_EQ(entropy_core_WorkService_WorkServiceGroupOperationStatus_NotFound,
              static_cast<int>(Native::WorkService::GroupOperationStatus::NotFound));
}

TEST(CApi, CHeader_CompilesAsCAndLinks) {
    EXPECT_EQ(cApiCompileCheck(), 1);
}

}  // namespace
