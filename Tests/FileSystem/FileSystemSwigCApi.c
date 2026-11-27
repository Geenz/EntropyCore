/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#include <stddef.h>
#include <stdio.h>

#include "generated/entropy_core.h"

void fileSystemCApiSetRegistry(entropy_core_FileSystemService* fileSystem, entropy_core_EntropyServiceRegistry* registry);

static const unsigned char original[] = {0, 0xff, 0x20, 0x7f};
static const unsigned char replacement[] = {0xff, 0, 0x01, 0x05, 0x06};
static const long long waitMilliseconds = 10000;

typedef struct EditProbe {
    int calls;
    int releases;
    bool sawOriginal;
} EditProbe;

static bool matchesBytes(entropy_core_UnsignedCharVector* content, const unsigned char* bytes, size_t count) {
    if (!content || entropy_core_UnsignedCharVector_size(content) != count) {
        return false;
    }

    for (size_t index = 0; index < count; ++index) {
        if (entropy_core_UnsignedCharVector_get(content, (int)index) != bytes[index]) {
            return false;
        }
    }
    return true;
}

static bool editBytes(void* context, void* borrowedContent) {
    EditProbe* probe = context;
    entropy_core_UnsignedCharVector* content = borrowedContent;
    ++probe->calls;
    probe->sawOriginal = matchesBytes(content, original, sizeof(original));
    entropy_core_UnsignedCharVector_clear(content);
    for (size_t index = 0; index < sizeof(replacement); ++index) {
        entropy_core_UnsignedCharVector_push_back(content, replacement[index]);
    }
    return probe->sawOriginal;
}

static void releaseEdit(void* context) {
    EditProbe* probe = context;
    ++probe->releases;
}

static bool readBytes(entropy_core_FileSystemService* fileSystem, const char* path, entropy_core_ReadOptions* options,
                      const unsigned char* bytes, size_t count) {
    entropy_core_FileOperationBytes* read = entropy_core_FileSystemService_readFile(fileSystem, path, options);
    if (!read) {
        return false;
    }

    bool matches = entropy_core_FileOperationBytes_wait(read, waitMilliseconds) &&
        entropy_core_FileOperationBytes_status(read) == entropy_core_OperationStatus_Complete &&
        matchesBytes(entropy_core_FileOperationBytes_value(read), bytes, count);
    entropy_core_FileOperationBytes_delete(read);
    return matches;
}

static bool checkMissingFile(entropy_core_FileSystemService* fileSystem, const char* path, entropy_core_ReadOptions* options) {
    entropy_core_FileOperationBytes* read = entropy_core_FileSystemService_readFile(fileSystem, path, options);
    if (!read) {
        return false;
    }

    bool missing = false;
    if (entropy_core_FileOperationBytes_wait(read, waitMilliseconds) && entropy_core_FileOperationBytes_status(read) == entropy_core_OperationStatus_Failed) {
        entropy_core_FileErrorInfo* error = entropy_core_FileOperationBytes_error(read);
        missing = error && entropy_core_FileErrorInfo_code_get(error) == entropy_core_FileError_FileNotFound;
    }
    entropy_core_FileOperationBytes_delete(read);
    return missing;
}

int fileSystemCApiEndToEnd(const char* root, char* failure, size_t failureSize) {
    char path[4096];
    char missingPath[4096];
    const int pathSize = snprintf(path, sizeof(path), "%s/binary", root);
    const int missingSize = snprintf(missingPath, sizeof(missingPath), "%s/missing", root);
    const char* failedStep = "path construction";
    if (pathSize < 0 || missingSize < 0 || (size_t)pathSize >= sizeof(path) || (size_t)missingSize >= sizeof(missingPath)) {
        snprintf(failure, failureSize, "%s", failedStep);
        return 0;
    }

    entropy_core_WorkServiceConfig* workConfig = entropy_core_WorkServiceConfig_new();
    entropy_core_FileSystemServiceConfig* fileConfig = entropy_core_FileSystemServiceConfig_new();
    entropy_core_ReadOptions* readOptions = entropy_core_ReadOptions_new();
    entropy_core_WriteOptions* writeOptions = entropy_core_WriteOptions_new();
    entropy_core_UnsignedCharVector* input = entropy_core_UnsignedCharVector_new();
    entropy_core_EntropyServiceRegistry* registry = entropy_core_EntropyServiceRegistry_new();
    entropy_core_WorkService* work = NULL;
    entropy_core_FileSystemService* fileSystem = NULL;
    entropy_core_EntropyService* workService = NULL;
    entropy_core_EntropyService* fileService = NULL;
    entropy_core_FileOperationCount* write = NULL;
    entropy_core_FileOperationChangeStamp* edit = NULL;
    EditProbe probe = {0};
    bool loaded = false;
    bool passed = false;

    failedStep = "allocating services and options";
    if (!workConfig || !fileConfig || !readOptions || !writeOptions || !input || !registry) {
        goto cleanup;
    }
    entropy_core_WorkServiceConfig_threadCount_set(workConfig, 2);
    work = entropy_core_WorkService_new(workConfig);
    fileSystem = entropy_core_FileSystemService_new(fileConfig);
    if (!work || !fileSystem) {
        goto cleanup;
    }
    fileSystemCApiSetRegistry(fileSystem, registry);

    failedStep = "initializing the service registry";
    workService = entropy_core_WorkService_asEntropyService(work);
    fileService = entropy_core_FileSystemService_asEntropyService(fileSystem);
    if (!workService || !fileService || !entropy_core_EntropyServiceRegistry_registerService(registry, workService) ||
        !entropy_core_EntropyServiceRegistry_registerService(registry, fileService) || entropy_core_EntropyServiceRegistry_serviceCount(registry) != 2) {
        goto cleanup;
    }
    entropy_core_EntropyServiceRegistry_loadAll(registry);
    loaded = true;
    entropy_core_EntropyServiceRegistry_startAll(registry);
    if (entropy_core_SWIG_CException_get_pending()) {
        goto cleanup;
    }

    failedStep = "writing and waiting for binary bytes";
    for (size_t index = 0; index < sizeof(original); ++index) {
        entropy_core_UnsignedCharVector_push_back(input, original[index]);
    }
    write = entropy_core_FileSystemService_writeFile(fileSystem, path, input, writeOptions);
    if (!write || !entropy_core_FileOperationCount_wait(write, waitMilliseconds) ||
        entropy_core_FileOperationCount_status(write) != entropy_core_OperationStatus_Complete ||
        entropy_core_FileOperationCount_value(write) != sizeof(original)) {
        goto cleanup;
    }
    entropy_core_FileOperationCount_delete(write);
    write = NULL;

    failedStep = "reading the original binary bytes";
    if (!readBytes(fileSystem, path, readOptions, original, sizeof(original))) {
        goto cleanup;
    }

    failedStep = "editing the borrowed byte vector";
    VolarySwigEdit callback = {editBytes, &probe, releaseEdit};
    edit = entropy_core_FileSystemService_editFile(fileSystem, path, callback);
    if (!edit || !entropy_core_FileOperationChangeStamp_wait(edit, waitMilliseconds) ||
        entropy_core_FileOperationChangeStamp_status(edit) != entropy_core_OperationStatus_Complete || probe.calls != 1 || !probe.sawOriginal) {
        goto cleanup;
    }
    entropy_core_FileOperationChangeStamp_delete(edit);
    edit = NULL;

    failedStep = "reading resized edited bytes";
    if (!readBytes(fileSystem, path, readOptions, replacement, sizeof(replacement))) {
        goto cleanup;
    }

    failedStep = "checking the asynchronous missing-file error";
    if (!checkMissingFile(fileSystem, missingPath, readOptions) || entropy_core_SWIG_CException_get_pending()) {
        goto cleanup;
    }
    passed = true;

cleanup:
    if (edit) entropy_core_FileOperationChangeStamp_delete(edit);
    if (write) entropy_core_FileOperationCount_delete(write);
    if (loaded) {
        entropy_core_EntropyServiceRegistry_stopAll(registry);
        entropy_core_EntropyServiceRegistry_unloadAll(registry);
    }
    if (fileService) entropy_core_EntropyService_delete(fileService);
    if (workService) entropy_core_EntropyService_delete(workService);
    if (fileSystem) entropy_core_FileSystemService_delete(fileSystem);
    if (work) entropy_core_WorkService_delete(work);
    if (registry) entropy_core_EntropyServiceRegistry_delete(registry);
    if (input) entropy_core_UnsignedCharVector_delete(input);
    if (writeOptions) entropy_core_WriteOptions_delete(writeOptions);
    if (readOptions) entropy_core_ReadOptions_delete(readOptions);
    if (fileConfig) entropy_core_FileSystemServiceConfig_delete(fileConfig);
    if (workConfig) entropy_core_WorkServiceConfig_delete(workConfig);

    if (passed && probe.releases != 1) {
        failedStep = "releasing retained edit callback once";
        passed = false;
    }
    entropy_core_SWIG_CException* error = entropy_core_SWIG_CException_get_pending();
    if (error) {
        snprintf(failure, failureSize, "%s: %s", failedStep, entropy_core_SWIG_CException_msg_get(error));
        entropy_core_SWIG_CException_reset_pending();
        return 0;
    }
    if (!passed) {
        snprintf(failure, failureSize, "%s", failedStep);
    }
    return passed;
}
