/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file FileSystemCApi.c
 * @brief Drives the generated C API of the FileSystem end to end, from service setup to teardown
 *
 * FileSystemCApiTests.cpp calls fileSystemCApiEndToEnd() on a temporary folder. Only generated/entropy_core.h is
 * used, so a declaration or ownership rule that stops working from C fails the test.
 */

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "generated/entropy_core.h"

#define PATH_CAPACITY 1024
#define PATTERN_SIZE 300
#define WAIT_TIMEOUT_NANOSECONDS 10000000000LL
#define PUMP_TIMEOUT_SECONDS 10
#define HOLD_TIMEOUT_SECONDS 10
#define DESTROY_TIMEOUT_SECONDS 5
#define WORKER_THREADS 2
#define CUSTOM_INFO_SIZE 7

static const char ORIGINAL_TEXT[] = "original";
static const char EDITED_TEXT[] = "edited by C";
static const char LINE_TEXT[] = "zero\none\ntwo\nthree\n";
static const char LINE_EDITED_TEXT[] = "ZERO\nnew\ntwo\nthree\nend\n";
static const char WATCHED_FOLDER[] = "memory://c-api-watch";
static const char WATCHED_FILE[] = "memory://c-api-watch/seen.txt";
static const char UNWATCHED_FILE[] = "memory://c-api-watch/after-stop.txt";
static const char CUSTOM_MISSING_MESSAGE[] = "custom backend has no such file";

/* Defined by FileSystemCApiTests.cpp, which has the portable sleep. */
void fileSystemCApiSleepMilliseconds(unsigned int milliseconds);

/* Defined by FileSystemCApiTests.cpp; FileSystemService::setRegistry is C++-only. */
void fileSystemCApiSetRegistry(EntropyFileSystemService* fileSystem, EntropyEntropyServiceRegistry* registry);

typedef struct Harness {
    const char* rootDirectory;
    char* failure;
    size_t failureSize;
    const char* stepName;
    EntropyWorkService* workService;
    EntropyEntropyServiceRegistry* registry;
    EntropyFileSystemService* fileSystem;
    int customBackendLive;
} Harness;

typedef int (*StepFunction)(Harness* harness);

typedef bool (*EditCallback)(void* userData, uint8_t** buffer, size_t* count);

typedef struct Step {
    const char* name;
    StepFunction run;
} Step;

typedef struct OperationReport {
    EntropyResult waitResult;
    bool finished;
    EntropyResult statusResult;
    EntropyOperationStatus status;
    EntropyResult errorResult;
    EntropyFileErrorInfo info;
} OperationReport;

typedef struct WatchProbe {
    char expectedPath[PATH_CAPACITY];
    char stoppedPath[PATH_CAPACITY];
    int calls;
    int matches;
    int afterStopMatches;
} WatchProbe;

typedef struct CompleteProbe {
    int calls;
    int releaseCalls;
    EntropyOperationStatus status;
    size_t valueCount;
} CompleteProbe;

typedef struct EditProbe {
    int calls;
    int sawOriginal;
    EntropyEditFunction* lineEdit;
} EditProbe;

typedef struct CustomBackendState {
    int readFileCalls;
    int getMetadataCalls;
    volatile int destroyCalls;
} CustomBackendState;

typedef struct CustomHandlerState {
    EntropyIBackend* backend;
    volatile int destroyCalls;
} CustomHandlerState;

/* Callbacks can outlive a step, so their state is static rather than on the stack. */
static WatchProbe sWatchProbe;
static CompleteProbe sCompleteProbe;
static EditProbe sEditProbe;
static CustomBackendState sCustomBackend;
static CustomHandlerState sCustomHandler;

#define CHECK_OK(harness, expression)                                  \
    do {                                                               \
        const EntropyResult checkStatus = (expression);                \
                                                                       \
        if (checkStatus != EntropyResult_Ok) {                         \
            failStatus((harness), #expression, checkStatus);           \
            goto cleanup;                                              \
        }                                                              \
    } while (0)

#define CHECK(harness, condition, ...)                                 \
    do {                                                               \
        if (!(condition)) {                                            \
            failWith((harness), __VA_ARGS__);                          \
            goto cleanup;                                              \
        }                                                              \
    } while (0)

#define REQUIRE(expression)                                            \
    do {                                                               \
        if (!(expression)) {                                           \
            goto cleanup;                                              \
        }                                                              \
    } while (0)

#define RELEASE_OPERATION(Suffix, operation)                           \
    do {                                                               \
        if ((operation) != NULL) {                                     \
            EntropyFileOperation##Suffix##_destroy(operation);         \
            (operation) = NULL;                                        \
        }                                                              \
    } while (0)

static const char* textOrEmpty(const char* text) {
    if (text == NULL) {
        return "";
    }

    return text;
}

static const char* firstEntryName(const EntropyListPage* page) {
    if (page->entries == NULL || page->entries_count == 0) {
        return "";
    }

    return textOrEmpty(page->entries[0].name);
}

static void failWith(Harness* harness, const char* format, ...) {
    va_list arguments;
    size_t prefixLength = 0;

    if (harness->failure == NULL || harness->failureSize == 0 || harness->failure[0] != '\0') {
        return;
    }

    snprintf(harness->failure, harness->failureSize, "[%s] ", harness->stepName);
    prefixLength = strlen(harness->failure);

    if (prefixLength + 1 >= harness->failureSize) {
        return;
    }

    va_start(arguments, format);
    vsnprintf(harness->failure + prefixLength, harness->failureSize - prefixLength, format, arguments);
    va_end(arguments);
}

static void failStatus(Harness* harness, const char* expression, EntropyResult status) {
    const char* lastError = "";

    EntropyLastErrorMessage(&lastError);
    failWith(harness, "%s returned status %d (%s)", expression, (int)status, textOrEmpty(lastError));
}

static EntropyResult duplicateBytes(const void* source, size_t length, void** result) {
    void* memory = NULL;
    const EntropyResult status = EntropyAlloc(1, length + 1, NULL, &memory);

    if (status != EntropyResult_Ok) {
        return status;
    }

    memcpy(memory, source, length);
    *result = memory;
    return EntropyResult_Ok;
}

static EntropyResult replaceText(char** field, size_t* fieldSize, const char* text) {
    void* copy = NULL;
    const EntropyResult status = duplicateBytes(text, strlen(text), &copy);

    if (status != EntropyResult_Ok) {
        return status;
    }

    EntropyFree(*field);
    *field = (char*)copy;
    *fieldSize = strlen(text);
    return EntropyResult_Ok;
}

static EntropyResult replaceBytes(uint8_t** field, size_t* fieldCount, const uint8_t* source, size_t sourceCount) {
    void* copy = NULL;
    const EntropyResult status = duplicateBytes(source, sourceCount, &copy);

    if (status != EntropyResult_Ok) {
        return status;
    }

    EntropyFree(*field);
    *field = (uint8_t*)copy;
    *fieldCount = sourceCount;
    return EntropyResult_Ok;
}

static EntropyResult fillError(EntropyFileErrorInfo* info, EntropyFileError code, const char* message,
                               const char* path) {
    EntropyResult status = EntropyResult_Ok;

    memset(info, 0, sizeof(*info));
    info->code = code;
    status = replaceText(&info->message, &info->message_size, message);

    if (status != EntropyResult_Ok) {
        return status;
    }

    return replaceText(&info->path, &info->path_size, path);
}

static void fillPattern(uint8_t* buffer, size_t count, unsigned int seed) {
    for (size_t index = 0; index < count; ++index) {
        buffer[index] = (uint8_t)((index * 7u + seed) % 251u);
    }
}

static int makePath(Harness* harness, char* buffer, const char* name) {
    const int written = snprintf(buffer, PATH_CAPACITY, "%s/%s", harness->rootDirectory, name);

    if (written < 0 || written >= PATH_CAPACITY) {
        failWith(harness, "the path for '%s' does not fit in %d bytes", name, PATH_CAPACITY);
        return 0;
    }

    return 1;
}

static void ignoreRelease(void* userData) {
    (void)userData;
}

static int pumpMainThread(Harness* harness) {
    EntropyWorkServiceMainThreadWorkResult result = {0};
    const EntropyResult status = EntropyWorkService_executeAllMainThreadWork(harness->workService, SIZE_MAX, &result);

    if (status != EntropyResult_Ok) {
        failStatus(harness, "EntropyWorkService_executeAllMainThreadWork", status);
        return 0;
    }

    EntropyWorkServiceMainThreadWorkResult_dispose(&result);
    return 1;
}

static int pumpUntil(Harness* harness, const char* label, const int* counter, int target) {
    const time_t deadline = time(NULL) + PUMP_TIMEOUT_SECONDS;

    while (*counter < target && time(NULL) <= deadline) {
        if (!pumpMainThread(harness)) {
            return 0;
        }

        if (*counter < target) {
            fileSystemCApiSleepMilliseconds(1);
        }
    }

    if (*counter < target) {
        failWith(harness, "%s: the callback was not delivered on the main thread in time", label);
        return 0;
    }

    return 1;
}

static int evaluateReport(Harness* harness, const char* label, OperationReport* report,
                          EntropyOperationStatus expected, EntropyFileErrorInfo* errorOut) {
    int matched = 0;

    if (report->waitResult != EntropyResult_Ok) {
        failWith(harness, "%s: wait returned status %d", label, (int)report->waitResult);
    } else if (!report->finished) {
        failWith(harness, "%s: did not finish in time", label);
    } else if (report->statusResult != EntropyResult_Ok || report->errorResult != EntropyResult_Ok) {
        failWith(harness, "%s: status or error query returned %d and %d", label, (int)report->statusResult,
                 (int)report->errorResult);
    } else if (report->status != expected) {
        failWith(harness, "%s: status %d, expected %d (error code %d: %s)", label, (int)report->status,
                 (int)expected, (int)report->info.code, textOrEmpty(report->info.message));
    } else {
        matched = 1;
    }

    if (errorOut != NULL) {
        EntropyFileErrorInfo_dispose(errorOut);
        *errorOut = report->info;
        memset(&report->info, 0, sizeof(report->info));
    } else {
        EntropyFileErrorInfo_dispose(&report->info);
    }

    return matched;
}

#define DEFINE_AWAIT(Suffix)                                                                              \
    static int await##Suffix(Harness* harness, const char* label, EntropyFileOperation##Suffix* operation, \
                             EntropyOperationStatus expected, EntropyFileErrorInfo* errorOut) {           \
        OperationReport report;                                                                           \
                                                                                                          \
        memset(&report, 0, sizeof(report));                                                               \
        report.waitResult =                                                                               \
            EntropyFileOperation##Suffix##_wait(operation, WAIT_TIMEOUT_NANOSECONDS, &report.finished);  \
                                                                                                          \
        if (report.waitResult == EntropyResult_Ok && report.finished) {                                   \
            report.statusResult = EntropyFileOperation##Suffix##_status(operation, &report.status);      \
            report.errorResult = EntropyFileOperation##Suffix##_error(operation, &report.info);          \
        }                                                                                                 \
                                                                                                          \
        return evaluateReport(harness, label, &report, expected, errorOut);                               \
    }

DEFINE_AWAIT(Bytes)
DEFINE_AWAIT(Count)
DEFINE_AWAIT(BatchResult)
DEFINE_AWAIT(ChangeStamp)
DEFINE_AWAIT(ListPage)
DEFINE_AWAIT(Metadata)
DEFINE_AWAIT(Done)
DEFINE_AWAIT(ReadStream)
DEFINE_AWAIT(WriteStream)
DEFINE_AWAIT(Watch)

static int writeFileAt(Harness* harness, const char* path, const uint8_t* data, size_t count) {
    EntropyWriteOptions options = {0};
    EntropyFileOperationCount* operation = NULL;
    uint64_t written = 0;
    int passed = 0;

    CHECK_OK(harness, EntropyWriteOptions_defaults(&options));
    CHECK_OK(harness, EntropyFileSystemService_writeFile(harness->fileSystem, path, strlen(path), data, count,
                                                         &options, &operation));
    REQUIRE(awaitCount(harness, "writeFile", operation, EntropyOperationStatus_Complete, NULL));
    CHECK_OK(harness, EntropyFileOperationCount_value(operation, &written));
    CHECK(harness, written == count, "writeFile of '%s' reported %llu bytes, expected %llu", path,
          (unsigned long long)written, (unsigned long long)count);
    passed = 1;

cleanup:
    RELEASE_OPERATION(Count, operation);
    return passed;
}

static int expectFileAt(Harness* harness, const char* path, const uint8_t* expected, size_t count) {
    EntropyReadOptions options = {0};
    EntropyFileOperationBytes* operation = NULL;
    uint8_t* bytes = NULL;
    size_t byteCount = 0;
    int passed = 0;

    CHECK_OK(harness, EntropyReadOptions_defaults(&options));
    CHECK_OK(harness,
             EntropyFileSystemService_readFile(harness->fileSystem, path, strlen(path), &options, &operation));
    REQUIRE(awaitBytes(harness, "readFile", operation, EntropyOperationStatus_Complete, NULL));
    CHECK_OK(harness, EntropyFileOperationBytes_value(operation, &bytes, &byteCount));
    CHECK(harness, byteCount == count && (count == 0 || memcmp(bytes, expected, count) == 0),
          "'%s' holds %llu bytes that differ from the expected %llu", path, (unsigned long long)byteCount,
          (unsigned long long)count);
    passed = 1;

cleanup:
    EntropyFree(bytes);
    RELEASE_OPERATION(Bytes, operation);
    EntropyReadOptions_dispose(&options);
    return passed;
}

static int makeFolderAt(Harness* harness, const char* path) {
    EntropyFileOperationDone* operation = NULL;
    int passed = 0;

    CHECK_OK(harness, EntropyFileSystemService_createFolder(harness->fileSystem, path, strlen(path), &operation));
    REQUIRE(awaitDone(harness, "createFolder", operation, EntropyOperationStatus_Complete, NULL));
    CHECK_OK(harness, EntropyFileOperationDone_value(operation));
    passed = 1;

cleanup:
    RELEASE_OPERATION(Done, operation);
    return passed;
}

static int getMetadataAt(Harness* harness, const char* path, EntropyMetadata* metadata) {
    EntropyFileOperationMetadata* operation = NULL;
    int passed = 0;

    CHECK_OK(harness, EntropyFileSystemService_getMetadata(harness->fileSystem, path, strlen(path), &operation));
    REQUIRE(awaitMetadata(harness, "getMetadata", operation, EntropyOperationStatus_Complete, NULL));
    CHECK_OK(harness, EntropyFileOperationMetadata_value(operation, metadata));
    passed = 1;

cleanup:
    RELEASE_OPERATION(Metadata, operation);
    return passed;
}

static int startServices(Harness* harness) {
    EntropyWorkServiceConfig workConfig = {0};
    EntropyFileSystemServiceConfig fileSystemConfig = {0};
    EntropyEntropyService* workBase = NULL;
    EntropyEntropyService* fileSystemBase = NULL;
    bool registered = false;
    size_t serviceCount = 0;
    int passed = 0;

    CHECK_OK(harness, EntropyWorkServiceConfig_defaults(&workConfig));
    workConfig.threadCount = WORKER_THREADS;
    CHECK_OK(harness, EntropyWorkService_create(&workConfig, &harness->workService));
    CHECK_OK(harness, EntropyEntropyServiceRegistry_create(&harness->registry));
    CHECK_OK(harness, EntropyFileSystemServiceConfig_defaults(&fileSystemConfig));
    CHECK_OK(harness, EntropyFileSystemService_create(&fileSystemConfig, &harness->fileSystem));
    fileSystemCApiSetRegistry(harness->fileSystem, harness->registry);

    CHECK_OK(harness, EntropyWorkService_asEntropyService(harness->workService, &workBase));
    CHECK_OK(harness, EntropyFileSystemService_asEntropyService(harness->fileSystem, &fileSystemBase));
    CHECK_OK(harness, EntropyEntropyServiceRegistry_registerService(harness->registry, workBase, &registered));
    CHECK(harness, registered, "the registry did not take the WorkService as a new service");
    CHECK_OK(harness,
             EntropyEntropyServiceRegistry_registerService(harness->registry, fileSystemBase, &registered));
    CHECK(harness, registered, "the registry did not take the FileSystemService as a new service");
    CHECK_OK(harness, EntropyEntropyServiceRegistry_serviceCount(harness->registry, &serviceCount));
    CHECK(harness, serviceCount == 2, "the registry holds %llu services, expected 2",
          (unsigned long long)serviceCount);

    CHECK_OK(harness, EntropyEntropyServiceRegistry_loadAll(harness->registry));
    CHECK_OK(harness, EntropyEntropyServiceRegistry_startAll(harness->registry));
    passed = 1;

cleanup:
    if (workBase != NULL) {
        EntropyEntropyService_release(workBase);
    }

    if (fileSystemBase != NULL) {
        EntropyEntropyService_release(fileSystemBase);
    }

    return passed;
}

static int verifyCustomBackendDestroyed(Harness* harness) {
    const time_t deadline = time(NULL) + DESTROY_TIMEOUT_SECONDS;

    while ((sCustomHandler.destroyCalls < 1 || sCustomBackend.destroyCalls < 1) && time(NULL) <= deadline) {
        fileSystemCApiSleepMilliseconds(1);
    }

    if (sCustomHandler.destroyCalls != 1 || sCustomBackend.destroyCalls != 1) {
        failWith(harness, "the custom handler was destroyed %d times and the custom backend %d times, expected once",
                 (int)sCustomHandler.destroyCalls, (int)sCustomBackend.destroyCalls);
        return 0;
    }

    return 1;
}

static int stopServices(Harness* harness) {
    EntropyResult status = EntropyResult_Ok;
    int passed = 1;

    if (harness->registry != NULL) {
        status = EntropyEntropyServiceRegistry_stopAll(harness->registry);

        if (status != EntropyResult_Ok) {
            failStatus(harness, "EntropyEntropyServiceRegistry_stopAll", status);
            passed = 0;
        }

        status = EntropyEntropyServiceRegistry_unloadAll(harness->registry);

        if (status != EntropyResult_Ok) {
            failStatus(harness, "EntropyEntropyServiceRegistry_unloadAll", status);
            passed = 0;
        }
    }

    if (harness->fileSystem != NULL) {
        EntropyFileSystemService_release(harness->fileSystem);
        harness->fileSystem = NULL;
    }

    if (harness->workService != NULL) {
        EntropyWorkService_release(harness->workService);
        harness->workService = NULL;
    }

    if (harness->registry != NULL) {
        EntropyEntropyServiceRegistry_destroy(harness->registry);
        harness->registry = NULL;
    }

    if (harness->customBackendLive && !verifyCustomBackendDestroyed(harness)) {
        passed = 0;
    }

    return passed;
}

static int stepWriteAndRead(Harness* harness) {
    char path[PATH_CAPACITY];
    char missingPath[PATH_CAPACITY];
    uint8_t pattern[PATTERN_SIZE];
    EntropyWriteOptions writeOptions = {0};
    EntropyReadOptions readOptions = {0};
    EntropyFileOperationCount* writeOperation = NULL;
    EntropyFileOperationBytes* readOperation = NULL;
    EntropyFileErrorInfo error = {0};
    uint8_t* bytes = NULL;
    size_t byteCount = 0;
    uint64_t written = 0;
    int passed = 0;

    REQUIRE(makePath(harness, path, "c-api-data.bin"));
    REQUIRE(makePath(harness, missingPath, "c-api-missing.bin"));
    fillPattern(pattern, PATTERN_SIZE, 3u);

    CHECK_OK(harness, EntropyWriteOptions_defaults(&writeOptions));
    CHECK_OK(harness, EntropyReadOptions_defaults(&readOptions));
    CHECK_OK(harness, EntropyFileSystemService_writeFile(harness->fileSystem, path, strlen(path), pattern,
                                                         PATTERN_SIZE, &writeOptions, &writeOperation));
    REQUIRE(awaitCount(harness, "writeFile", writeOperation, EntropyOperationStatus_Complete, NULL));
    CHECK_OK(harness, EntropyFileOperationCount_value(writeOperation, &written));
    CHECK(harness, written == PATTERN_SIZE, "writeFile reported %llu bytes", (unsigned long long)written);

    CHECK_OK(harness, EntropyFileSystemService_readFile(harness->fileSystem, path, strlen(path), &readOptions,
                                                        &readOperation));
    REQUIRE(awaitBytes(harness, "readFile", readOperation, EntropyOperationStatus_Complete, NULL));
    CHECK_OK(harness, EntropyFileOperationBytes_value(readOperation, &bytes, &byteCount));
    CHECK(harness, byteCount == PATTERN_SIZE && memcmp(bytes, pattern, PATTERN_SIZE) == 0,
          "readFile returned %llu bytes that differ from the written ones", (unsigned long long)byteCount);
    EntropyFree(bytes);
    bytes = NULL;
    RELEASE_OPERATION(Bytes, readOperation);

    readOptions.offset = 7;
    readOptions.length = 5;
    readOptions.length_has_value = true;
    CHECK_OK(harness, EntropyFileSystemService_readFile(harness->fileSystem, path, strlen(path), &readOptions,
                                                        &readOperation));
    REQUIRE(awaitBytes(harness, "ranged readFile", readOperation, EntropyOperationStatus_Complete, NULL));
    CHECK_OK(harness, EntropyFileOperationBytes_value(readOperation, &bytes, &byteCount));
    CHECK(harness, byteCount == 5 && memcmp(bytes, pattern + 7, 5) == 0,
          "the ranged readFile returned %llu bytes that differ from the written range",
          (unsigned long long)byteCount);
    EntropyFree(bytes);
    bytes = NULL;
    RELEASE_OPERATION(Bytes, readOperation);

    CHECK_OK(harness, EntropyFileSystemService_readFile(harness->fileSystem, missingPath, strlen(missingPath),
                                                        &readOptions, &readOperation));
    REQUIRE(awaitBytes(harness, "readFile of a missing file", readOperation, EntropyOperationStatus_Failed, &error));
    CHECK(harness, error.code == EntropyFileError_FileNotFound, "a missing file failed with error code %d",
          (int)error.code);
    passed = 1;

cleanup:
    EntropyFree(bytes);
    RELEASE_OPERATION(Count, writeOperation);
    RELEASE_OPERATION(Bytes, readOperation);
    EntropyFileErrorInfo_dispose(&error);
    EntropyReadOptions_dispose(&readOptions);
    return passed;
}

static int stepFolderAndListing(Harness* harness) {
    static const char* const FILE_NAMES[] = {"a.txt", "b.txt", "c.txt"};
    char folderPath[PATH_CAPACITY];
    char filePath[PATH_CAPACITY];
    char relativeName[PATH_CAPACITY];
    uint8_t content[8];
    EntropyListOptions listOptions = {0};
    EntropyListPage page = {0};
    EntropyListPage jumpPage = {0};
    EntropyFileOperationListPage* listOperation = NULL;
    EntropyFileErrorInfo error = {0};
    EntropyPageToken* jumpToken = NULL;
    bool tokenValid = false;
    bool hasNext = false;
    size_t tokenPage = 0;
    size_t tokenPageCount = 0;
    size_t collected = 0;
    int passed = 0;

    REQUIRE(makePath(harness, folderPath, "c-api-folder"));
    REQUIRE(makeFolderAt(harness, folderPath));
    fillPattern(content, sizeof(content), 9u);

    for (size_t index = 0; index < 3; ++index) {
        snprintf(relativeName, sizeof(relativeName), "c-api-folder/%s", FILE_NAMES[index]);
        REQUIRE(makePath(harness, filePath, relativeName));
        REQUIRE(writeFileAt(harness, filePath, content, index + 1));
    }

    CHECK_OK(harness, EntropyListOptions_defaults(&listOptions));
    listOptions.pageSize = 1;
    listOptions.withDetails = true;
    listOptions.sortByName = true;
    CHECK_OK(harness, EntropyFileSystemService_list(harness->fileSystem, folderPath, strlen(folderPath), &listOptions,
                                                    &listOperation));
    REQUIRE(awaitListPage(harness, "list", listOperation, EntropyOperationStatus_Complete, NULL));
    CHECK_OK(harness, EntropyFileOperationListPage_value(listOperation, &page));
    RELEASE_OPERATION(ListPage, listOperation);

    CHECK(harness, page.pageNumber == 0 && page.pageCount == 3 && page.entries_count == 1,
          "the first page is number %llu of %llu with %llu entries, expected number 0 of 3 with 1 entry",
          (unsigned long long)page.pageNumber, (unsigned long long)page.pageCount,
          (unsigned long long)page.entries_count);
    CHECK(harness, strcmp(firstEntryName(&page), FILE_NAMES[0]) == 0 && page.entries[0].type == EntropyFileType_File,
          "the first entry is '%s', expected the file '%s'", firstEntryName(&page), FILE_NAMES[0]);
    CHECK(harness, page.entries[0].details_has_value && page.entries[0].details.size == 1,
          "the first entry has no details of 1 byte");

    CHECK_OK(harness, EntropyPageToken_valid(page.token, &tokenValid));
    CHECK_OK(harness, EntropyPageToken_page(page.token, &tokenPage));
    CHECK_OK(harness, EntropyPageToken_pageCount(page.token, &tokenPageCount));
    CHECK(harness, tokenValid && tokenPage == 0 && tokenPageCount == 3,
          "the page token is page %llu of %llu, expected page 0 of 3", (unsigned long long)tokenPage,
          (unsigned long long)tokenPageCount);

    collected = 1;
    CHECK_OK(harness, EntropyPageToken_valid(page.next, &hasNext));

    while (hasNext && collected < 8) {
        CHECK_OK(harness, EntropyFileSystemService_listPage(harness->fileSystem, page.next, &listOperation));
        REQUIRE(awaitListPage(harness, "listPage", listOperation, EntropyOperationStatus_Complete, NULL));
        EntropyListPage_dispose(&page);
        CHECK_OK(harness, EntropyFileOperationListPage_value(listOperation, &page));
        RELEASE_OPERATION(ListPage, listOperation);

        CHECK(harness, page.pageNumber == collected && page.entries_count == 1 &&
                           strcmp(firstEntryName(&page), FILE_NAMES[collected]) == 0,
              "page %llu holds '%s', expected '%s'", (unsigned long long)collected, firstEntryName(&page),
              FILE_NAMES[collected]);

        collected += 1;
        CHECK_OK(harness, EntropyPageToken_valid(page.next, &hasNext));
    }

    CHECK(harness, collected == 3 && !hasNext, "paging ended after %llu pages, expected 3",
          (unsigned long long)collected);

    CHECK_OK(harness, EntropyPageToken_atPage(page.token, 0, &jumpToken));
    CHECK_OK(harness, EntropyFileSystemService_listPage(harness->fileSystem, jumpToken, &listOperation));
    REQUIRE(awaitListPage(harness, "listPage by jump", listOperation, EntropyOperationStatus_Complete, NULL));
    CHECK_OK(harness, EntropyFileOperationListPage_value(listOperation, &jumpPage));
    RELEASE_OPERATION(ListPage, listOperation);
    CHECK(harness, jumpPage.pageNumber == 0 && jumpPage.entries_count == 1 &&
                       strcmp(firstEntryName(&jumpPage), FILE_NAMES[0]) == 0,
          "the jump to page 0 returned page %llu", (unsigned long long)jumpPage.pageNumber);
    EntropyPageToken_destroy(jumpToken);
    jumpToken = NULL;

    CHECK_OK(harness, EntropyPageToken_atPage(page.token, 3, &jumpToken));
    CHECK_OK(harness, EntropyPageToken_valid(jumpToken, &tokenValid));
    CHECK(harness, !tokenValid, "a token past the last page is valid");
    CHECK_OK(harness, EntropyFileSystemService_listPage(harness->fileSystem, jumpToken, &listOperation));
    REQUIRE(awaitListPage(harness, "listPage past the end", listOperation, EntropyOperationStatus_Failed, &error));
    CHECK(harness, error.code == EntropyFileError_InvalidPath, "a token past the last page failed with error code %d",
          (int)error.code);
    passed = 1;

cleanup:
    if (jumpToken != NULL) {
        EntropyPageToken_destroy(jumpToken);
    }

    RELEASE_OPERATION(ListPage, listOperation);
    EntropyListPage_dispose(&page);
    EntropyListPage_dispose(&jumpPage);
    EntropyFileErrorInfo_dispose(&error);
    return passed;
}

static int stepMetadata(Harness* harness) {
    char filePath[PATH_CAPACITY];
    char folderPath[PATH_CAPACITY];
    char missingPath[PATH_CAPACITY];
    uint8_t content[17];
    EntropyMetadata fileMetadata = {0};
    EntropyMetadata folderMetadata = {0};
    EntropyFileOperationMetadata* operation = NULL;
    EntropyFileErrorInfo error = {0};
    int passed = 0;

    REQUIRE(makePath(harness, filePath, "c-api-meta.bin"));
    REQUIRE(makePath(harness, folderPath, "c-api-meta-folder"));
    REQUIRE(makePath(harness, missingPath, "c-api-meta-missing"));
    fillPattern(content, sizeof(content), 5u);

    REQUIRE(writeFileAt(harness, filePath, content, sizeof(content)));
    REQUIRE(makeFolderAt(harness, folderPath));

    REQUIRE(getMetadataAt(harness, filePath, &fileMetadata));
    CHECK(harness, fileMetadata.type == EntropyFileType_File && fileMetadata.size == sizeof(content),
          "the file metadata is type %d with size %llu", (int)fileMetadata.type,
          (unsigned long long)fileMetadata.size);

    REQUIRE(getMetadataAt(harness, folderPath, &folderMetadata));
    CHECK(harness, folderMetadata.type == EntropyFileType_Directory, "the folder metadata is type %d",
          (int)folderMetadata.type);

    CHECK_OK(harness, EntropyFileSystemService_getMetadata(harness->fileSystem, missingPath, strlen(missingPath),
                                                           &operation));
    REQUIRE(awaitMetadata(harness, "getMetadata of a missing path", operation, EntropyOperationStatus_Failed,
                          &error));
    CHECK(harness, error.code == EntropyFileError_FileNotFound, "a missing path failed with error code %d",
          (int)error.code);
    passed = 1;

cleanup:
    RELEASE_OPERATION(Metadata, operation);
    EntropyMetadata_dispose(&fileMetadata);
    EntropyMetadata_dispose(&folderMetadata);
    EntropyFileErrorInfo_dispose(&error);
    return passed;
}

static int stepWriteBatch(Harness* harness) {
    char firstPath[PATH_CAPACITY];
    char secondPath[PATH_CAPACITY];
    uint8_t firstData[40];
    uint8_t secondData[10];
    EntropyBatchItem items[2] = {0};
    EntropyWriteOptions options = {0};
    EntropyBatchResult batchResult = {0};
    EntropyFileOperationBatchResult* operation = NULL;
    int passed = 0;

    REQUIRE(makePath(harness, firstPath, "c-api-batch-one.bin"));
    REQUIRE(makePath(harness, secondPath, "c-api-batch-two.bin"));
    fillPattern(firstData, sizeof(firstData), 11u);
    fillPattern(secondData, sizeof(secondData), 13u);

    CHECK_OK(harness, EntropyWriteOptions_defaults(&options));
    CHECK_OK(harness, EntropyBatchItem_defaults(&items[0]));
    CHECK_OK(harness, EntropyBatchItem_defaults(&items[1]));
    CHECK_OK(harness, replaceText(&items[0].path, &items[0].path_size, firstPath));
    CHECK_OK(harness, replaceBytes(&items[0].data, &items[0].data_count, firstData, sizeof(firstData)));
    CHECK_OK(harness, replaceText(&items[1].path, &items[1].path_size, secondPath));
    CHECK_OK(harness, replaceBytes(&items[1].data, &items[1].data_count, secondData, sizeof(secondData)));

    CHECK_OK(harness, EntropyFileSystemService_writeBatch(harness->fileSystem, items, 2, &options, &operation));
    REQUIRE(awaitBatchResult(harness, "writeBatch", operation, EntropyOperationStatus_Complete, NULL));
    CHECK_OK(harness, EntropyFileOperationBatchResult_value(operation, &batchResult));
    CHECK(harness, batchResult.perFile_count == 2, "writeBatch reported %llu items, expected 2",
          (unsigned long long)batchResult.perFile_count);
    CHECK(harness,
          batchResult.perFile[0].code == EntropyFileError_None && batchResult.perFile[1].code == EntropyFileError_None,
          "writeBatch item errors are %d and %d", (int)batchResult.perFile[0].code,
          (int)batchResult.perFile[1].code);

    REQUIRE(expectFileAt(harness, firstPath, firstData, sizeof(firstData)));
    REQUIRE(expectFileAt(harness, secondPath, secondData, sizeof(secondData)));
    passed = 1;

cleanup:
    RELEASE_OPERATION(BatchResult, operation);
    EntropyBatchResult_dispose(&batchResult);
    EntropyBatchItem_dispose(&items[0]);
    EntropyBatchItem_dispose(&items[1]);
    return passed;
}

static int stepReadStream(Harness* harness) {
    char path[PATH_CAPACITY];
    uint8_t pattern[PATTERN_SIZE];
    uint8_t chunk[128];
    uint8_t accumulated[PATTERN_SIZE + 64];
    EntropyFileOperationReadStream* openOperation = NULL;
    EntropyFileOperationCount* countOperation = NULL;
    EntropyReadStream* stream = NULL;
    uint64_t chunkCount = 0;
    size_t total = 0;
    size_t reads = 0;
    int passed = 0;

    REQUIRE(makePath(harness, path, "c-api-read-stream.bin"));
    fillPattern(pattern, PATTERN_SIZE, 17u);
    REQUIRE(writeFileAt(harness, path, pattern, PATTERN_SIZE));

    CHECK_OK(harness,
             EntropyFileSystemService_openRead(harness->fileSystem, path, strlen(path), &openOperation));
    REQUIRE(awaitReadStream(harness, "openRead", openOperation, EntropyOperationStatus_Complete, NULL));
    CHECK_OK(harness, EntropyFileOperationReadStream_value(openOperation, &stream));
    RELEASE_OPERATION(ReadStream, openOperation);

    do {
        CHECK_OK(harness, EntropyReadStream_read(stream, chunk, sizeof(chunk), &countOperation));
        REQUIRE(awaitCount(harness, "stream read", countOperation, EntropyOperationStatus_Complete, NULL));
        CHECK_OK(harness, EntropyFileOperationCount_value(countOperation, &chunkCount));
        RELEASE_OPERATION(Count, countOperation);

        CHECK(harness, chunkCount <= sizeof(chunk) && total + chunkCount <= sizeof(accumulated),
              "a stream read returned %llu bytes", (unsigned long long)chunkCount);
        memcpy(accumulated + total, chunk, (size_t)chunkCount);
        total += (size_t)chunkCount;
        reads += 1;
    } while (chunkCount != 0 && reads < 16);

    CHECK(harness, chunkCount == 0 && total == PATTERN_SIZE && memcmp(accumulated, pattern, PATTERN_SIZE) == 0,
          "the stream delivered %llu bytes in %llu reads that differ from the file", (unsigned long long)total,
          (unsigned long long)reads);
    passed = 1;

cleanup:
    if (countOperation != NULL) {
        EntropyFileOperationCount_cancel(countOperation);
    }

    RELEASE_OPERATION(Count, countOperation);
    RELEASE_OPERATION(ReadStream, openOperation);

    if (stream != NULL) {
        EntropyReadStream_destroy(stream);
    }

    return passed;
}

static int openWriteStreamAt(Harness* harness, const char* path, EntropyWriteStream** stream) {
    EntropyWriteOptions options = {0};
    EntropyFileOperationWriteStream* operation = NULL;
    int passed = 0;

    CHECK_OK(harness, EntropyWriteOptions_defaults(&options));
    CHECK_OK(harness,
             EntropyFileSystemService_openWrite(harness->fileSystem, path, strlen(path), &options, &operation));
    REQUIRE(awaitWriteStream(harness, "openWrite", operation, EntropyOperationStatus_Complete, NULL));
    CHECK_OK(harness, EntropyFileOperationWriteStream_value(operation, stream));
    passed = 1;

cleanup:
    RELEASE_OPERATION(WriteStream, operation);
    return passed;
}

static int appendToStream(Harness* harness, EntropyWriteStream* stream, const char* text) {
    EntropyFileOperationCount* operation = NULL;
    uint64_t written = 0;
    int passed = 0;

    CHECK_OK(harness, EntropyWriteStream_write(stream, (const uint8_t*)text, strlen(text), &operation));
    REQUIRE(awaitCount(harness, "stream write", operation, EntropyOperationStatus_Complete, NULL));
    CHECK_OK(harness, EntropyFileOperationCount_value(operation, &written));
    CHECK(harness, written == strlen(text), "a stream write of %llu bytes reported %llu",
          (unsigned long long)strlen(text), (unsigned long long)written);
    passed = 1;

cleanup:
    RELEASE_OPERATION(Count, operation);
    return passed;
}

static int stepWriteStream(Harness* harness) {
    char streamPath[PATH_CAPACITY];
    char abortPath[PATH_CAPACITY];
    EntropyWriteStream* stream = NULL;
    EntropyFileOperationChangeStamp* finishOperation = NULL;
    EntropyFileOperationDone* abortOperation = NULL;
    EntropyChangeStamp stamp = {0};
    int passed = 0;

    REQUIRE(makePath(harness, streamPath, "c-api-write-stream.bin"));
    REQUIRE(makePath(harness, abortPath, "c-api-abort.bin"));

    REQUIRE(openWriteStreamAt(harness, streamPath, &stream));
    REQUIRE(appendToStream(harness, stream, "abc"));
    REQUIRE(appendToStream(harness, stream, "def"));
    CHECK_OK(harness, EntropyWriteStream_finish(stream, &finishOperation));
    REQUIRE(awaitChangeStamp(harness, "stream finish", finishOperation, EntropyOperationStatus_Complete, NULL));
    CHECK_OK(harness, EntropyFileOperationChangeStamp_value(finishOperation, &stamp));
    CHECK(harness, stamp.size == 6, "the finished stream's stamp has size %llu, expected 6",
          (unsigned long long)stamp.size);
    EntropyWriteStream_destroy(stream);
    stream = NULL;
    REQUIRE(expectFileAt(harness, streamPath, (const uint8_t*)"abcdef", 6));

    REQUIRE(writeFileAt(harness, abortPath, (const uint8_t*)"keep", 4));
    REQUIRE(openWriteStreamAt(harness, abortPath, &stream));
    REQUIRE(appendToStream(harness, stream, "discarded"));
    CHECK_OK(harness, EntropyWriteStream_abort(stream, &abortOperation));
    REQUIRE(awaitDone(harness, "stream abort", abortOperation, EntropyOperationStatus_Complete, NULL));
    CHECK_OK(harness, EntropyFileOperationDone_value(abortOperation));
    EntropyWriteStream_destroy(stream);
    stream = NULL;
    REQUIRE(expectFileAt(harness, abortPath, (const uint8_t*)"keep", 4));
    passed = 1;

cleanup:
    RELEASE_OPERATION(ChangeStamp, finishOperation);
    RELEASE_OPERATION(Done, abortOperation);

    if (stream != NULL) {
        EntropyWriteStream_destroy(stream);
    }

    return passed;
}

static void watchCallback(void* userData, EntropyWatchEvent event) {
    WatchProbe* probe = (WatchProbe*)userData;

    probe->calls += 1;

    if (event.path != NULL && strcmp(event.path, probe->expectedPath) == 0) {
        probe->matches += 1;
    }

    if (event.path != NULL && strcmp(event.path, probe->stoppedPath) == 0) {
        probe->afterStopMatches += 1;
    }
}

static int stepWatch(Harness* harness) {
    EntropyFileOperationWatch* watchOperation = NULL;
    EntropyWatch* watch = NULL;
    unsigned int settle = 0;
    int passed = 0;

    memset(&sWatchProbe, 0, sizeof(sWatchProbe));
    snprintf(sWatchProbe.expectedPath, sizeof(sWatchProbe.expectedPath), "%s", WATCHED_FILE);
    snprintf(sWatchProbe.stoppedPath, sizeof(sWatchProbe.stoppedPath), "%s", UNWATCHED_FILE);
    REQUIRE(makeFolderAt(harness, WATCHED_FOLDER));

    CHECK_OK(harness, EntropyFileSystemService_watchDirectory(harness->fileSystem, WATCHED_FOLDER,
                                                              strlen(WATCHED_FOLDER), watchCallback,
                                                              &sWatchProbe, ignoreRelease,
                                                              EntropyExecutionType_MainThread, 0, &watchOperation));
    REQUIRE(awaitWatch(harness, "watchDirectory", watchOperation, EntropyOperationStatus_Complete, NULL));
    CHECK_OK(harness, EntropyFileOperationWatch_value(watchOperation, &watch));

    REQUIRE(writeFileAt(harness, WATCHED_FILE, (const uint8_t*)"seen", 4));
    REQUIRE(pumpUntil(harness, "watch event", &sWatchProbe.matches, 1));

    CHECK_OK(harness, EntropyWatch_stop(watch));
    REQUIRE(writeFileAt(harness, UNWATCHED_FILE, (const uint8_t*)"late", 4));

    while (settle < 20) {
        REQUIRE(pumpMainThread(harness));
        fileSystemCApiSleepMilliseconds(1);
        settle += 1;
    }

    CHECK(harness, sWatchProbe.afterStopMatches == 0, "the watch delivered %d events after stop",
          sWatchProbe.afterStopMatches);
    passed = 1;

cleanup:
    if (watch != NULL) {
        EntropyWatch_destroy(watch);
    }

    RELEASE_OPERATION(Watch, watchOperation);
    return passed;
}

static bool declineEdit(void* userData, uint8_t** buffer, size_t* count) {
    EditProbe* probe = (EditProbe*)userData;

    (void)buffer;
    (void)count;
    probe->calls += 1;
    return false;
}

static bool replaceEdit(void* userData, uint8_t** buffer, size_t* count) {
    EditProbe* probe = (EditProbe*)userData;
    const size_t originalLength = sizeof(ORIGINAL_TEXT) - 1;
    const size_t editedLength = sizeof(EDITED_TEXT) - 1;
    void* replacement = NULL;

    probe->calls += 1;
    probe->sawOriginal = (*count == originalLength && memcmp(*buffer, ORIGINAL_TEXT, originalLength) == 0);

    if (duplicateBytes(EDITED_TEXT, editedLength, &replacement) != EntropyResult_Ok) {
        return false;
    }

    EntropyFree(*buffer);
    *buffer = (uint8_t*)replacement;
    *count = editedLength;
    return true;
}

static bool forwardLineEdit(void* userData, uint8_t** buffer, size_t* count) {
    EditProbe* probe = (EditProbe*)userData;
    bool keep = false;

    probe->calls += 1;

    if (EntropyEditFunction_call(probe->lineEdit, buffer, count, &keep) != EntropyResult_Ok) {
        return false;
    }

    return keep;
}

static int runEdit(Harness* harness, const char* path, EditCallback edit, EntropyOperationStatus expected,
                   EntropyChangeStamp* stamp) {
    EntropyFileOperationChangeStamp* operation = NULL;
    int passed = 0;

    CHECK_OK(harness, EntropyFileSystemService_editFile(harness->fileSystem, path, strlen(path), edit, &sEditProbe,
                                                        ignoreRelease, &operation));
    REQUIRE(awaitChangeStamp(harness, "editFile", operation, expected, NULL));

    if (expected == EntropyOperationStatus_Complete) {
        CHECK_OK(harness, EntropyFileOperationChangeStamp_value(operation, stamp));
    }

    passed = 1;

cleanup:
    RELEASE_OPERATION(ChangeStamp, operation);
    return passed;
}

static int stepEditFile(Harness* harness) {
    char path[PATH_CAPACITY];
    EntropyChangeStamp stamp = {0};
    const size_t originalLength = sizeof(ORIGINAL_TEXT) - 1;
    const size_t editedLength = sizeof(EDITED_TEXT) - 1;
    int passed = 0;

    REQUIRE(makePath(harness, path, "c-api-edit.bin"));
    REQUIRE(writeFileAt(harness, path, (const uint8_t*)ORIGINAL_TEXT, originalLength));

    memset(&sEditProbe, 0, sizeof(sEditProbe));
    REQUIRE(runEdit(harness, path, declineEdit, EntropyOperationStatus_Cancelled, &stamp));
    CHECK(harness, sEditProbe.calls == 1, "the declining edit ran %d times, expected once", sEditProbe.calls);
    REQUIRE(expectFileAt(harness, path, (const uint8_t*)ORIGINAL_TEXT, originalLength));

    memset(&sEditProbe, 0, sizeof(sEditProbe));
    REQUIRE(runEdit(harness, path, replaceEdit, EntropyOperationStatus_Complete, &stamp));
    CHECK(harness, sEditProbe.calls == 1 && sEditProbe.sawOriginal,
          "the replacing edit ran %d times and saw the original content: %d", sEditProbe.calls,
          sEditProbe.sawOriginal);
    CHECK(harness, stamp.size == editedLength, "the edited file's stamp has size %llu, expected %llu",
          (unsigned long long)stamp.size, (unsigned long long)editedLength);
    REQUIRE(expectFileAt(harness, path, (const uint8_t*)EDITED_TEXT, editedLength));
    passed = 1;

cleanup:
    return passed;
}

static EntropyResult makeChange(EntropyLineChange* change, EntropyLineChangeKind kind, size_t line,
                                const char* text) {
    const EntropyResult status = EntropyLineChange_defaults(change);

    if (status != EntropyResult_Ok) {
        return status;
    }

    change->kind = kind;
    change->line = line;
    return replaceText(&change->text, &change->text_size, text);
}

static int stepLineEdit(Harness* harness) {
    char path[PATH_CAPACITY];
    EntropyLineChange changes[4] = {0};
    EntropyEditFunction* lineEdit = NULL;
    EntropyChangeStamp stamp = {0};
    uint8_t* buffer = NULL;
    void* allocated = NULL;
    size_t bufferCount = 0;
    bool keep = false;
    const size_t lineLength = sizeof(LINE_TEXT) - 1;
    const size_t editedLength = sizeof(LINE_EDITED_TEXT) - 1;
    int passed = 0;

    REQUIRE(makePath(harness, path, "c-api-lines.txt"));

    CHECK_OK(harness, makeChange(&changes[0], EntropyLineChangeKind_Delete, 1, ""));
    CHECK_OK(harness, makeChange(&changes[1], EntropyLineChangeKind_Insert, 1, "new"));
    CHECK_OK(harness, makeChange(&changes[2], EntropyLineChangeKind_Replace, 0, "ZERO"));
    CHECK_OK(harness, makeChange(&changes[3], EntropyLineChangeKind_Append, 0, "end"));
    CHECK_OK(harness, Entropy_makeLineEdit(changes, 4, &lineEdit));
    CHECK(harness, lineEdit != NULL, "makeLineEdit returned no edit function");

    CHECK_OK(harness, duplicateBytes(LINE_TEXT, lineLength, &allocated));
    buffer = (uint8_t*)allocated;
    bufferCount = lineLength;
    CHECK_OK(harness, EntropyEditFunction_call(lineEdit, &buffer, &bufferCount, &keep));
    CHECK(harness, keep && bufferCount == editedLength && memcmp(buffer, LINE_EDITED_TEXT, editedLength) == 0,
          "calling the line edit directly left %llu bytes that differ from the expected text",
          (unsigned long long)bufferCount);

    REQUIRE(writeFileAt(harness, path, (const uint8_t*)LINE_TEXT, lineLength));
    memset(&sEditProbe, 0, sizeof(sEditProbe));
    sEditProbe.lineEdit = lineEdit;
    REQUIRE(runEdit(harness, path, forwardLineEdit, EntropyOperationStatus_Complete, &stamp));
    CHECK(harness, sEditProbe.calls == 1, "the forwarding edit ran %d times, expected once", sEditProbe.calls);
    REQUIRE(expectFileAt(harness, path, (const uint8_t*)LINE_EDITED_TEXT, editedLength));
    passed = 1;

cleanup:
    EntropyFree(buffer);

    if (lineEdit != NULL) {
        EntropyEditFunction_destroy(lineEdit);
    }

    for (size_t index = 0; index < 4; ++index) {
        EntropyLineChange_dispose(&changes[index]);
    }

    return passed;
}

static void completeCallback(void* userData, EntropyFileOperationBytes* operation) {
    CompleteProbe* probe = (CompleteProbe*)userData;
    uint8_t* bytes = NULL;
    size_t count = 0;

    probe->calls += 1;

    if (EntropyFileOperationBytes_status(operation, &probe->status) == EntropyResult_Ok &&
        EntropyFileOperationBytes_value(operation, &bytes, &count) == EntropyResult_Ok) {
        probe->valueCount = count;
    }

    EntropyFree(bytes);
}

static void completeRelease(void* userData) {
    CompleteProbe* probe = (CompleteProbe*)userData;
    probe->releaseCalls += 1;
}

static int stepOnComplete(Harness* harness) {
    char path[PATH_CAPACITY];
    uint8_t pattern[PATTERN_SIZE];
    EntropyReadOptions options = {0};
    EntropyFileOperationBytes* operation = NULL;
    bool attached = false;
    int passed = 0;

    REQUIRE(makePath(harness, path, "c-api-complete.bin"));
    fillPattern(pattern, PATTERN_SIZE, 19u);
    REQUIRE(writeFileAt(harness, path, pattern, PATTERN_SIZE));

    memset(&sCompleteProbe, 0, sizeof(sCompleteProbe));
    sCompleteProbe.status = EntropyOperationStatus_Pending;
    CHECK_OK(harness, EntropyReadOptions_defaults(&options));
    CHECK_OK(harness,
             EntropyFileSystemService_readFile(harness->fileSystem, path, strlen(path), &options, &operation));
    CHECK_OK(harness, EntropyFileOperationBytes_onComplete(operation, completeCallback, &sCompleteProbe,
                                                           completeRelease, EntropyExecutionType_MainThread, 0,
                                                           &attached));
    CHECK(harness, attached, "onComplete did not attach the callback");
    REQUIRE(pumpUntil(harness, "onComplete callback release", &sCompleteProbe.releaseCalls, 1));
    CHECK(harness, sCompleteProbe.calls == 1 && sCompleteProbe.releaseCalls == 1 &&
                       sCompleteProbe.status == EntropyOperationStatus_Complete &&
                       sCompleteProbe.valueCount == PATTERN_SIZE,
          "the onComplete callback ran %d times with status %d and %llu value bytes", sCompleteProbe.calls,
          (int)sCompleteProbe.status, (unsigned long long)sCompleteProbe.valueCount);
    passed = 1;

cleanup:
    RELEASE_OPERATION(Bytes, operation);
    EntropyReadOptions_dispose(&options);
    return passed;
}

static void customBackendDestroy(void* userData) {
    CustomBackendState* state = (CustomBackendState*)userData;

    state->destroyCalls += 1;
}

static void customBackendType(void* userData, const char** result, size_t* resultSize) {
    (void)userData;
    *result = "custom";
    *resultSize = sizeof("custom") - 1;
}

static void customBackendCapabilities(void* userData, EntropyCapabilities* result) {
    (void)userData;
    memset(result, 0, sizeof(*result));
    result->read = true;
    result->metadata = true;
}

static EntropyResult holdUntilCancelled(EntropyFileOperationStateBytes* done) {
    EntropyFileErrorInfo error = {0};
    EntropyResult status = EntropyResult_Ok;
    const time_t deadline = time(NULL) + HOLD_TIMEOUT_SECONDS;
    bool requested = false;
    bool accepted = false;

    while (!requested && time(NULL) <= deadline) {
        status = EntropyFileOperationStateBytes_cancelRequested(done, &requested);

        if (status != EntropyResult_Ok) {
            return status;
        }

        if (!requested) {
            fileSystemCApiSleepMilliseconds(1);
        }
    }

    if (requested) {
        status = fillError(&error, EntropyFileError_None, "held read cancelled", "hold");

        if (status == EntropyResult_Ok) {
            status = EntropyFileOperationStateBytes_finishCancelled(done, &error, &accepted);
        }
    } else {
        status = fillError(&error, EntropyFileError_Timeout, "held read was never cancelled", "hold");

        if (status == EntropyResult_Ok) {
            status = EntropyFileOperationStateBytes_fail(done, &error, &accepted);
        }
    }

    EntropyFileErrorInfo_dispose(&error);
    return status;
}

static void copyUtf8(char* buffer, size_t capacity, EntropyUtf8 text) {
    size_t length = text.size;

    if (length >= capacity) {
        length = capacity - 1;
    }

    memcpy(buffer, text.data, length);
    buffer[length] = '\0';
}

static EntropyResult customBackendReadFile(void* userData, EntropyUtf8 pathText, EntropyReadOptions options,
                                           EntropyFileOperationStateBytes* done) {
    CustomBackendState* state = (CustomBackendState*)userData;
    EntropyFileErrorInfo error = {0};
    EntropyResult status = EntropyResult_Ok;
    char path[PATH_CAPACITY];
    char payload[PATH_CAPACITY];
    bool accepted = false;
    int length = 0;

    copyUtf8(path, sizeof(path), pathText);
    (void)options;
    state->readFileCalls += 1;

    if (strcmp(path, "hold") == 0) {
        status = holdUntilCancelled(done);
    } else if (strcmp(path, "missing") == 0 || strcmp(path, "fail-and-error") == 0) {
        status = fillError(&error, EntropyFileError_FileNotFound, CUSTOM_MISSING_MESSAGE, path);

        if (status == EntropyResult_Ok) {
            status = EntropyFileOperationStateBytes_fail(done, &error, &accepted);
        }

        EntropyFileErrorInfo_dispose(&error);
    } else {
        length = snprintf(payload, sizeof(payload), "custom:%s", path);

        if (length < 0 || (size_t)length >= sizeof(payload)) {
            length = 0;
        }

        status = EntropyFileOperationStateBytes_complete(done, (const uint8_t*)payload, (size_t)length, &accepted);
    }

    EntropyFileOperationStateBytes_destroy(done);

    if (status == EntropyResult_Ok &&
        (strcmp(path, "complete-and-error") == 0 || strcmp(path, "fail-and-error") == 0)) {
        return EntropyResult_RuntimeError;
    }

    return status;
}

static EntropyResult customBackendGetMetadata(void* userData, EntropyUtf8 pathText,
                                              EntropyFileOperationStateMetadata* done) {
    CustomBackendState* state = (CustomBackendState*)userData;
    EntropyMetadata metadata = {0};
    EntropyFileErrorInfo error = {0};
    EntropyResult status = EntropyResult_Ok;
    char path[PATH_CAPACITY];
    bool accepted = false;

    copyUtf8(path, sizeof(path), pathText);
    state->getMetadataCalls += 1;

    if (strcmp(path, "info") == 0) {
        metadata.type = EntropyFileType_File;
        metadata.size = CUSTOM_INFO_SIZE;
        metadata.stamp.fileId = 42;
        metadata.stamp.size = CUSTOM_INFO_SIZE;
        status = EntropyFileOperationStateMetadata_complete(done, &metadata, &accepted);
        EntropyMetadata_dispose(&metadata);
    } else {
        status = fillError(&error, EntropyFileError_FileNotFound, CUSTOM_MISSING_MESSAGE, path);

        if (status == EntropyResult_Ok) {
            status = EntropyFileOperationStateMetadata_fail(done, &error, &accepted);
        }

        EntropyFileErrorInfo_dispose(&error);
    }

    EntropyFileOperationStateMetadata_destroy(done);
    return status;
}

static void customHandlerDestroy(void* userData) {
    CustomHandlerState* state = (CustomHandlerState*)userData;

    if (state->backend != NULL) {
        EntropyIBackend_release(state->backend);
        state->backend = NULL;
    }

    state->destroyCalls += 1;
}

static EntropyResult customHandlerResolve(void* userData, const char* path, size_t pathSize,
                                          EntropyBackendResolution* result) {
    CustomHandlerState* state = (CustomHandlerState*)userData;
    void* copy = NULL;
    EntropyResult status = EntropyIBackend_retain(state->backend);

    if (status != EntropyResult_Ok) {
        return status;
    }

    status = duplicateBytes(path, pathSize, &copy);

    if (status != EntropyResult_Ok) {
        EntropyIBackend_release(state->backend);
        return status;
    }

    result->backend = state->backend;
    result->path = (char*)copy;
    result->path_size = pathSize;
    return EntropyResult_Ok;
}

static int checkRequestedBackend(Harness* harness) {
    EntropyBackendRequest request = {0};
    EntropyCapabilities capabilities = {0};
    char* typeText = NULL;
    size_t typeSize = 0;
    int passed = 0;

    CHECK_OK(harness, EntropyFileSystemService_requestBackend(harness->fileSystem, "custom://anything",
                                                              strlen("custom://anything"), &request));
    CHECK(harness, request.backend != NULL && request.error.code == EntropyFileError_None,
          "requestBackend gave no backend for the custom scheme (error code %d)", (int)request.error.code);
    CHECK_OK(harness, EntropyIBackend_type(request.backend, &typeText, &typeSize));
    CHECK(harness, typeSize == sizeof("custom") - 1, "the custom backend reports type size %zu", typeSize);
    CHECK(harness, strcmp(typeText, "custom") == 0, "the custom backend reports type '%s'", textOrEmpty(typeText));
    CHECK_OK(harness, EntropyIBackend_capabilities(request.backend, &capabilities));
    CHECK(harness, capabilities.read && capabilities.metadata && !capabilities.write && !capabilities.watch,
          "the custom backend reports unexpected capabilities");
    passed = 1;

cleanup:
    EntropyFree(typeText);
    EntropyBackendRequest_dispose(&request);
    return passed;
}

static int stepCustomBackend(Harness* harness) {
    EntropyIBackend_VTable backendVTable;
    EntropyIBackendHandler_VTable handlerVTable;
    EntropyIBackend* backend = NULL;
    EntropyIBackendHandler* handler = NULL;
    EntropyBackendRequest request = {0};
    EntropyMetadata metadata = {0};
    EntropyReadOptions readOptions = {0};
    EntropyWriteOptions writeOptions = {0};
    EntropyFileOperationBytes* readOperation = NULL;
    EntropyFileOperationCount* writeOperation = NULL;
    EntropyFileErrorInfo error = {0};
    const uint8_t content[] = {1, 2, 3};
    int passed = 0;

    memset(&sCustomBackend, 0, sizeof(sCustomBackend));
    memset(&sCustomHandler, 0, sizeof(sCustomHandler));
    memset(&backendVTable, 0, sizeof(backendVTable));
    memset(&handlerVTable, 0, sizeof(handlerVTable));
    backendVTable.struct_size = sizeof(backendVTable);
    backendVTable.destroy = customBackendDestroy;
    backendVTable.type = customBackendType;
    backendVTable.capabilities = customBackendCapabilities;
    backendVTable.readFile = customBackendReadFile;
    backendVTable.getMetadata = customBackendGetMetadata;
    handlerVTable.struct_size = sizeof(handlerVTable);
    handlerVTable.destroy = customHandlerDestroy;
    handlerVTable.resolve = customHandlerResolve;

    CHECK_OK(harness, EntropyIBackend_createForeign(&backendVTable, &sCustomBackend, &backend));
    sCustomHandler.backend = backend;
    backend = NULL;
    CHECK_OK(harness, EntropyIBackendHandler_createForeign(&handlerVTable, &sCustomHandler, &handler));
    CHECK_OK(harness, EntropyFileSystemService_registerHandler(harness->fileSystem, "custom", strlen("custom"),
                                                               handler, &request));
    CHECK(harness, request.error.code == EntropyFileError_None, "registering the custom scheme failed with code %d",
          (int)request.error.code);
    EntropyBackendRequest_dispose(&request);
    harness->customBackendLive = 1;

    CHECK_OK(harness, EntropyFileSystemService_registerHandler(harness->fileSystem, "custom", strlen("custom"),
                                                               handler, &request));
    CHECK(harness, request.backend == NULL && request.error.code == EntropyFileError_Conflict,
          "registering the custom scheme twice gave error code %d, expected Conflict", (int)request.error.code);
    EntropyBackendRequest_dispose(&request);

    REQUIRE(checkRequestedBackend(harness));

    REQUIRE(expectFileAt(harness, "custom://greeting", (const uint8_t*)"custom:greeting", 15));
    CHECK(harness, sCustomBackend.readFileCalls >= 1, "the custom readFile slot was not called");

    REQUIRE(getMetadataAt(harness, "custom://info", &metadata));
    CHECK(harness, metadata.type == EntropyFileType_File && metadata.size == CUSTOM_INFO_SIZE &&
                       metadata.stamp.fileId == 42,
          "the custom metadata is type %d, size %llu, file id %llu", (int)metadata.type,
          (unsigned long long)metadata.size, (unsigned long long)metadata.stamp.fileId);
    CHECK(harness, sCustomBackend.getMetadataCalls == 1, "the custom getMetadata slot ran %d times, expected once",
          sCustomBackend.getMetadataCalls);

    CHECK_OK(harness, EntropyReadOptions_defaults(&readOptions));

    /* A foreign slot's call failure must not replace an already published terminal state
       or deliver/release its completion callback twice. Exercise both terminal outcomes. */
    for (int completed = 0; completed < 2; ++completed) {
        const char* path = completed ? "custom://complete-and-error" : "custom://fail-and-error";
        const EntropyOperationStatus expected = completed ? EntropyOperationStatus_Complete : EntropyOperationStatus_Failed;
        bool attached = false;

        memset(&sCompleteProbe, 0, sizeof(sCompleteProbe));
        CHECK_OK(harness, EntropyFileSystemService_readFile(harness->fileSystem, path, strlen(path), &readOptions,
                                                            &readOperation));
        CHECK_OK(harness, EntropyFileOperationBytes_onComplete(readOperation, completeCallback, &sCompleteProbe,
                                                              completeRelease, EntropyExecutionType_MainThread, 0,
                                                              &attached));
        CHECK(harness, attached, "foreign outcome callback did not attach");
        REQUIRE(awaitBytes(harness, "foreign completion before call failure", readOperation, expected, &error));
        REQUIRE(pumpUntil(harness, "foreign outcome callback release", &sCompleteProbe.releaseCalls, 1));
        CHECK(harness, sCompleteProbe.calls == 1 && sCompleteProbe.releaseCalls == 1 &&
                           sCompleteProbe.status == expected,
              "foreign call failure changed completion: %d callbacks, %d releases, status %d",
              sCompleteProbe.calls, sCompleteProbe.releaseCalls, (int)sCompleteProbe.status);
        CHECK(harness, completed ? sCompleteProbe.valueCount == sizeof("custom:complete-and-error") - 1
                                 : error.code == EntropyFileError_FileNotFound,
              "foreign call failure replaced the first terminal value or error");
        RELEASE_OPERATION(Bytes, readOperation);
        EntropyFileErrorInfo_dispose(&error);
    }

    CHECK_OK(harness, EntropyFileSystemService_readFile(harness->fileSystem, "custom://missing",
                                                        strlen("custom://missing"), &readOptions, &readOperation));
    REQUIRE(awaitBytes(harness, "custom readFile of a missing file", readOperation, EntropyOperationStatus_Failed,
                       &error));
    CHECK(harness, error.code == EntropyFileError_FileNotFound && error.message != NULL &&
                       strcmp(error.message, CUSTOM_MISSING_MESSAGE) == 0,
          "the custom failure arrived as code %d with message '%s'", (int)error.code, textOrEmpty(error.message));
    RELEASE_OPERATION(Bytes, readOperation);

    CHECK_OK(harness, EntropyWriteOptions_defaults(&writeOptions));
    CHECK_OK(harness, EntropyFileSystemService_writeFile(harness->fileSystem, "custom://nowhere",
                                                         strlen("custom://nowhere"), content, sizeof(content),
                                                         &writeOptions, &writeOperation));
    REQUIRE(awaitCount(harness, "writeFile on the read-only custom backend", writeOperation,
                       EntropyOperationStatus_Failed, &error));
    CHECK(harness, error.code == EntropyFileError_Unsupported && strstr(textOrEmpty(error.message), "custom") != NULL,
          "writing to the custom backend failed with code %d and message '%s'", (int)error.code,
          textOrEmpty(error.message));
    passed = 1;

cleanup:
    RELEASE_OPERATION(Bytes, readOperation);
    RELEASE_OPERATION(Count, writeOperation);
    EntropyFileErrorInfo_dispose(&error);
    EntropyBackendRequest_dispose(&request);
    EntropyMetadata_dispose(&metadata);
    EntropyReadOptions_dispose(&readOptions);

    if (handler != NULL) {
        EntropyIBackendHandler_release(handler);
    }

    if (backend != NULL) {
        EntropyIBackend_release(backend);
    }

    return passed;
}

static int stepCancel(Harness* harness) {
    EntropyReadOptions options = {0};
    EntropyFileOperationBytes* operation = NULL;
    EntropyOperationStatus status = EntropyOperationStatus_Pending;
    int passed = 0;

    CHECK_OK(harness, EntropyReadOptions_defaults(&options));
    CHECK_OK(harness, EntropyFileSystemService_readFile(harness->fileSystem, "custom://hold", strlen("custom://hold"),
                                                        &options, &operation));
    CHECK_OK(harness, EntropyFileOperationBytes_cancel(operation));
    REQUIRE(awaitBytes(harness, "cancelled readFile", operation, EntropyOperationStatus_Cancelled, NULL));
    CHECK_OK(harness, EntropyFileOperationBytes_status(operation, &status));
    CHECK(harness, status == EntropyOperationStatus_Cancelled, "the cancelled operation reports status %d",
          (int)status);
    passed = 1;

cleanup:
    RELEASE_OPERATION(Bytes, operation);
    EntropyReadOptions_dispose(&options);
    return passed;
}

static const Step STEPS[] = {
    {"write and read", stepWriteAndRead},
    {"folder and listing", stepFolderAndListing},
    {"metadata", stepMetadata},
    {"write batch", stepWriteBatch},
    {"read stream", stepReadStream},
    {"write stream", stepWriteStream},
    {"watch", stepWatch},
    {"edit file", stepEditFile},
    {"line edit", stepLineEdit},
    {"on complete", stepOnComplete},
    {"custom backend", stepCustomBackend},
    {"cancel", stepCancel}
};

int fileSystemCApiEndToEnd(const char* rootDirectory, char* failure, size_t failureSize) {
    Harness harness;
    const size_t stepCount = sizeof(STEPS) / sizeof(STEPS[0]);
    int passed = 0;

    memset(&harness, 0, sizeof(harness));
    harness.rootDirectory = rootDirectory;
    harness.failure = failure;
    harness.failureSize = failureSize;
    harness.stepName = "setup";

    if (failure != NULL && failureSize > 0) {
        failure[0] = '\0';
    }

    if (rootDirectory == NULL) {
        failWith(&harness, "no root directory was given");
        return 0;
    }

    passed = startServices(&harness);

    for (size_t stepIndex = 0; passed && stepIndex < stepCount; ++stepIndex) {
        harness.stepName = STEPS[stepIndex].name;
        passed = STEPS[stepIndex].run(&harness);
    }

    harness.stepName = "teardown";
    passed = stopServices(&harness) && passed;

    if (!passed) {
        failWith(&harness, "failed without a message");
    }

    return passed;
}
