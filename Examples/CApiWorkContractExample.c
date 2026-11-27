/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file CApiWorkContractExample.c
 * @brief Work contracts through the generated C API
 *
 * Starts a WorkService, runs a batch of background contracts on a WorkContractGroup, then runs one
 * main-thread contract by pumping main-thread work, and tears everything down in order.
 */

#include <stdint.h>
#include <stdio.h>

#include "generated/entropy_core.h"

#define CONTRACT_COUNT 8

typedef struct SquareTask {
    int input;
    int output;
} SquareTask;

/// Background work: squares the task's input.
static void squareTask(void* userData) {
    SquareTask* task = (SquareTask*)userData;
    task->output = task->input * task->input;
}

/// Main-thread work: records that it ran.
static void mainThreadTask(void* userData) {
    int* ranOnMainThread = (int*)userData;
    *ranOnMainThread = 1;
}

/// Prints and clears a pending native exception.
static int failed(const char* call) {
    entropy_core_SWIG_CException* error = entropy_core_SWIG_CException_get_pending();
    if (!error) {
        return 0;
    }

    fprintf(stderr, "%s failed: %s\n", call, entropy_core_SWIG_CException_msg_get(error));
    entropy_core_SWIG_CException_reset_pending();
    return 1;
}

int main(void) {
    entropy_core_WorkServiceConfig* config = entropy_core_WorkServiceConfig_new();
    entropy_core_WorkService* service = NULL;
    entropy_core_WorkContractGroup* group = NULL;
    entropy_core_WorkContractHandle* handles[CONTRACT_COUNT] = {0};
    entropy_core_WorkContractHandle* mainThreadHandle = NULL;
    SquareTask tasks[CONTRACT_COUNT];
    int ranOnMainThread = 0;
    int result = 1;

    if (failed("WorkServiceConfig_new") || !config) {
        goto cleanup;
    }
    entropy_core_WorkServiceConfig_threadCount_set(config, 4);
    service = entropy_core_WorkService_new(config);
    if (failed("WorkService_new") || !service) {
        goto cleanup;
    }
    group = entropy_core_WorkContractGroup_new(64, "CApiWorkContractExample", 0);
    if (failed("WorkContractGroup_new") || !group) {
        goto cleanup;
    }
    entropy_core_WorkService_addWorkContractGroup(service, group);
    entropy_core_WorkService_start(service);
    if (failed("WorkService_start")) {
        goto cleanup;
    }

    for (int index = 0; index < CONTRACT_COUNT; ++index) {
        tasks[index].input = index + 1;
        tasks[index].output = 0;

        VolarySwigTask callback = {squareTask, &tasks[index], NULL};
        handles[index] = entropy_core_WorkContractGroup_createContract(group, callback, entropy_core_ExecutionType_AnyThread, 0);
        if (failed("WorkContractGroup_createContract") || !handles[index]) {
            goto cleanup;
        }

        enum entropy_core_ScheduleResult scheduleResult = entropy_core_WorkContractHandle_schedule(handles[index]);
        if (failed("WorkContractHandle_schedule") || scheduleResult != entropy_core_ScheduleResult_Scheduled) {
            goto cleanup;
        }
    }

    entropy_core_WorkContractGroup_wait(group);
    if (failed("WorkContractGroup_wait")) {
        goto cleanup;
    }

    for (int index = 0; index < CONTRACT_COUNT; ++index) {
        printf("square(%d) = %d\n", tasks[index].input, tasks[index].output);
    }

    VolarySwigTask mainCallback = {mainThreadTask, &ranOnMainThread, NULL};
    mainThreadHandle = entropy_core_WorkContractGroup_createContract(group, mainCallback, entropy_core_ExecutionType_MainThread, 0);
    if (failed("WorkContractGroup_createContract") || !mainThreadHandle) {
        goto cleanup;
    }
    enum entropy_core_ScheduleResult scheduleResult = entropy_core_WorkContractHandle_schedule(mainThreadHandle);
    if (failed("WorkContractHandle_schedule") || scheduleResult != entropy_core_ScheduleResult_Scheduled) {
        goto cleanup;
    }
    size_t executedCount = entropy_core_WorkContractGroup_executeMainThreadWork(group, SIZE_MAX);
    if (failed("WorkContractGroup_executeMainThreadWork")) {
        goto cleanup;
    }

    printf("main-thread contracts executed: %zu (ran: %d)\n", executedCount, ranOnMainThread);

    result = !ranOnMainThread;

cleanup:
    if (service) {
        entropy_core_WorkService_stop(service);
        if (group) {
            entropy_core_WorkService_removeWorkContractGroup(service, group);
        }
    }
    for (int index = 0; index < CONTRACT_COUNT; ++index) {
        if (handles[index]) {
            entropy_core_WorkContractHandle_delete(handles[index]);
        }
    }
    if (mainThreadHandle) {
        entropy_core_WorkContractHandle_delete(mainThreadHandle);
    }
    if (group) {
        entropy_core_WorkContractGroup_delete(group);
    }
    if (service) {
        entropy_core_WorkService_delete(service);
    }
    if (config) {
        entropy_core_WorkServiceConfig_delete(config);
    }
    return result;
}
