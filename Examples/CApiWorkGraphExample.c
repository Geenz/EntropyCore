/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file CApiWorkGraphExample.c
 * @brief A dependency graph through the generated C API
 *
 * Builds load -> (sum low half, sum high half) -> merge on a WorkGraph, executes it on a running WorkService,
 * reads the wait result, and shows the error code a second execute returns.
 */

#include <stdio.h>

#include "generated/entropy_core.h"

#define VALUE_COUNT 1000

typedef struct Pipeline {
    int values[VALUE_COUNT];
    long long lowSum;
    long long highSum;
    long long total;
} Pipeline;

/// Fills the values 1..VALUE_COUNT.
static void loadStage(void* userData) {
    Pipeline* pipeline = (Pipeline*)userData;

    for (int index = 0; index < VALUE_COUNT; ++index) {
        pipeline->values[index] = index + 1;
    }
}

/// Sums the first half; runs in parallel with sumHighStage.
static void sumLowStage(void* userData) {
    Pipeline* pipeline = (Pipeline*)userData;
    long long sum = 0;

    for (int index = 0; index < VALUE_COUNT / 2; ++index) {
        sum += pipeline->values[index];
    }

    pipeline->lowSum = sum;
}

/// Sums the second half; runs in parallel with sumLowStage.
static void sumHighStage(void* userData) {
    Pipeline* pipeline = (Pipeline*)userData;
    long long sum = 0;

    for (int index = VALUE_COUNT / 2; index < VALUE_COUNT; ++index) {
        sum += pipeline->values[index];
    }

    pipeline->highSum = sum;
}

/// Combines both halves once they are done.
static void mergeStage(void* userData) {
    Pipeline* pipeline = (Pipeline*)userData;
    pipeline->total = pipeline->lowSum + pipeline->highSum;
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

/// Adds one any-thread node running @p work on @p pipeline.
static entropy_core_NodeHandle* addStage(entropy_core_WorkGraph* graph, void (*work)(void*), Pipeline* pipeline, const char* name) {
    VolarySwigTask task = {work, pipeline, NULL};
    return entropy_core_WorkGraph_addNode(graph, task, name, NULL, entropy_core_ExecutionType_AnyThread, 0);
}

int main(void) {
    entropy_core_WorkServiceConfig* config = entropy_core_WorkServiceConfig_new();
    entropy_core_WorkService* service = NULL;
    entropy_core_WorkContractGroup* group = NULL;
    entropy_core_WorkGraph* graph = NULL;
    entropy_core_WorkGraphWaitResult* waitResult = NULL;
    entropy_core_NodeHandle* nodes[4] = {0};
    Pipeline pipeline = {0};
    int result = 1;

    if (failed("WorkServiceConfig_new") || !config) {
        goto cleanup;
    }
    service = entropy_core_WorkService_new(config);
    if (failed("WorkService_new") || !service) {
        goto cleanup;
    }
    group = entropy_core_WorkContractGroup_new(64, "CApiWorkGraphExample", 0);
    if (failed("WorkContractGroup_new") || !group) {
        goto cleanup;
    }
    entropy_core_WorkService_addWorkContractGroup(service, group);
    entropy_core_WorkService_start(service);
    if (failed("WorkService_start")) {
        goto cleanup;
    }
    graph = entropy_core_WorkGraph_new(group);
    if (failed("WorkGraph_new") || !graph) {
        goto cleanup;
    }

    nodes[0] = addStage(graph, loadStage, &pipeline, "load");
    nodes[1] = addStage(graph, sumLowStage, &pipeline, "sum-low");
    nodes[2] = addStage(graph, sumHighStage, &pipeline, "sum-high");
    nodes[3] = addStage(graph, mergeStage, &pipeline, "merge");
    if (failed("WorkGraph_addNode") || !nodes[0] || !nodes[1] || !nodes[2] || !nodes[3]) {
        goto cleanup;
    }
    entropy_core_WorkGraph_addDependency(graph, nodes[0], nodes[1]);
    entropy_core_WorkGraph_addDependency(graph, nodes[0], nodes[2]);
    entropy_core_WorkGraph_addDependency(graph, nodes[1], nodes[3]);
    entropy_core_WorkGraph_addDependency(graph, nodes[2], nodes[3]);
    if (failed("WorkGraph_addDependency")) {
        goto cleanup;
    }

    entropy_core_WorkGraph_execute(graph);
    if (failed("WorkGraph_execute")) {
        goto cleanup;
    }
    waitResult = entropy_core_WorkGraph_wait(graph);
    if (failed("WorkGraph_wait") || !waitResult) {
        goto cleanup;
    }

    printf("completed %u, failed %u, dropped %u, all completed: %d\n",
           entropy_core_WorkGraphWaitResult_completedCount_get(waitResult), entropy_core_WorkGraphWaitResult_failedCount_get(waitResult),
           entropy_core_WorkGraphWaitResult_droppedCount_get(waitResult), (int)entropy_core_WorkGraphWaitResult_allCompleted_get(waitResult));
    printf("sum of 1..%d = %lld (low %lld + high %lld)\n", VALUE_COUNT, pipeline.total, pipeline.lowSum,
           pipeline.highSum);

    entropy_core_WorkGraph_execute(graph);
    entropy_core_SWIG_CException* error = entropy_core_SWIG_CException_get_pending();
    if (error) {
        printf("second execute failed: %s\n", entropy_core_SWIG_CException_msg_get(error));
        entropy_core_SWIG_CException_reset_pending();
    }
    result = !error || pipeline.total != (long long)VALUE_COUNT * (VALUE_COUNT + 1) / 2;

cleanup:
    for (int index = 0; index < 4; ++index) {
        if (nodes[index]) {
            entropy_core_NodeHandle_delete(nodes[index]);
        }
    }
    if (waitResult) {
        entropy_core_WorkGraphWaitResult_delete(waitResult);
    }
    if (graph) {
        entropy_core_WorkGraph_delete(graph);
    }
    if (service) {
        entropy_core_WorkService_stop(service);
        if (group) {
            entropy_core_WorkService_removeWorkContractGroup(service, group);
        }
        entropy_core_WorkService_delete(service);
    }
    if (group) {
        entropy_core_WorkContractGroup_delete(group);
    }
    if (config) {
        entropy_core_WorkServiceConfig_delete(config);
    }
    return result;
}
