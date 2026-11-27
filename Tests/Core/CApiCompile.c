/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file CApiCompile.c
 * @brief Compiles the generated C API header as C and calls one function per class
 *
 * CApiTests.cpp links cApiCompileCheck(), so a header that stops being valid C
 * fails the build of EntropyCoreTests.
 */

#include <stddef.h>

#include "generated/entropy_core.h"

static void runContract(void* context) {
    bool* ran = (bool*)context;
    *ran = true;
}

int cApiCompileCheck(void) {
    entropy_core_WorkServiceConfig* config = entropy_core_WorkServiceConfig_new();
    entropy_core_WorkContractGroup* group = entropy_core_WorkContractGroup_new(4, "cApiCompileCheck", 0);
    entropy_core_WorkGraph* graph = group ? entropy_core_WorkGraph_new(group) : NULL;
    entropy_core_WorkGraphWaitResult* wait = NULL;
    entropy_core_WorkContractHandle* handle = NULL;
    bool ran = false;
    bool passed = false;

    if (config && graph && entropy_core_WorkContractGroup_capacity(group) == 4) {
        VolarySwigTask callback = {runContract, &ran, NULL};
        handle = entropy_core_WorkContractGroup_createContract(group, callback, entropy_core_ExecutionType_AnyThread, 0);
        if (handle && entropy_core_WorkContractHandle_schedule(handle) == entropy_core_ScheduleResult_Scheduled) {
            entropy_core_WorkContractGroup_executeAllBackgroundWork(group);
            entropy_core_WorkContractGroup_wait(group);
            entropy_core_WorkGraph_execute(graph);
            wait = entropy_core_WorkGraph_wait(graph);
            passed = ran && wait && !entropy_core_SWIG_CException_get_pending();
        }
    }

    if (wait) {
        entropy_core_WorkGraphWaitResult_delete(wait);
    }
    if (handle) {
        entropy_core_WorkContractHandle_release(handle);
        entropy_core_WorkContractHandle_delete(handle);
    }
    if (graph) {
        entropy_core_WorkGraph_delete(graph);
    }
    if (group) {
        entropy_core_WorkContractGroup_delete(group);
    }
    if (config) {
        entropy_core_WorkServiceConfig_delete(config);
    }
    entropy_core_SWIG_CException_reset_pending();
    return passed;
}
