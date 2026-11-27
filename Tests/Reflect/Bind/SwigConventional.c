#include "fixture.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

enum {
    SWIG_CException_UnknownError = -1,
    SWIG_CException_RuntimeError = -3,
    SWIG_CException_IndexError = -4,
    SWIG_CException_ValueError = -9,
    SWIG_CException_NullReferenceError = -13
};

static int failures = 0;

static void check(const char* label, long long got, long long want) {
    if (got != want) {
        ++failures;
        printf("[c] FAIL %s: got %lld want %lld\n", label, got, want);
    } else {
        printf("[c] ok   %s: %lld\n", label, got);
    }
}

static int pendingCode(void) {
    fixture_SWIG_CException* pending = fixture_SWIG_CException_get_pending();
    int code = 0;

    if (pending) {
        code = fixture_SWIG_CException_code_get(pending);
        fixture_SWIG_CException_reset_pending();
    }

    return code;
}

static int taskRuns = 0;
static int releases = 0;

static void runIt(void* context) {
    (void)context;
    ++taskRuns;
}

static void releaseIt(void* context) {
    (void)context;
    ++releases;
}

static int lastBool = -1;

static void onBool(bool value) {
    lastBool = value;
}

/* Counted receivers: shares, upcasts through the interface bases and the adopted result. */
static void sectionCounted(void) {
    fixture_ConvWorker* worker = fixture_ConvWorker_new(3, "w");
    check("worker refs", fixture_ConvWorker_refs(worker), 1);
    check("lanes", fixture_ConvWorker_lanes(worker), 3);

    fixture_ConvHandle* handle = fixture_ConvWorker_createHandle(worker, 2);
    check("handle tag", fixture_ConvHandle_tag(handle), 2);

    fixture_ConvWorker* share = fixture_ConvWorker_swigRetain(worker);
    check("swigRetain refs", fixture_ConvWorker_refs(worker), 2);
    fixture_ConvWorker_delete(worker);
    check("share keeps owner", fixture_ConvHandle_ownerAlive(handle), 1);
    fixture_ConvWorker_delete(share);
    check("owner gone", fixture_ConvHandle_ownerAlive(handle), 0);
    fixture_ConvHandle_delete(handle);

    worker = fixture_makeWorker(5);
    check("makeWorker refs", fixture_ConvWorker_refs(worker), 1);
    fixture_ConvService* upcast = fixture_ConvWorker_asConvService(worker);
    check("asConvService takes a reference", fixture_ConvWorker_refs(worker), 2);
    fixture_ConvService_delete(upcast);
    check("refs after service drops", fixture_ConvWorker_refs(worker), 1);

    fixture_ConvProvider* provider = fixture_ConvWorker_asConvProvider(worker);
    check("asConvProvider", provider != NULL, 1);

    fixture_ConvWorker_delete(worker);
}

/* A handle subclass and a dual-base class: both keep their native base chain. */
static void sectionBases(void) {
    fixture_ConvWorker* worker = fixture_ConvWorker_new(4, "ticketed");
    fixture_ConvTicket* ticket = fixture_ConvWorker_createTicket(worker, 4);
    check("ticket tag", fixture_ConvTicket_tag(ticket), 4);
    check("ticket owner alive", fixture_ConvTicket_ownerAlive(ticket), 1);
    fixture_ConvTicket_delete(ticket);
    fixture_ConvWorker_delete(worker);

    fixture_ConvDual* dual = fixture_ConvDual_new();
    fixture_ConvService* service = fixture_ConvDual_asConvService(dual);
    check("dual upcast takes a reference", fixture_ConvService_refs(service), 2);
    fixture_ConvService_delete(service);
    check("dual refs after upcast drops", fixture_ConvDual_refs(dual), 1);
    check("dual text", strcmp(fixture_ConvDual_text(dual), "labelled"), 0);
    fixture_ConvDual_delete(dual);

    fixture_ConvDiamond* diamond = fixture_ConvDiamond_new();
    fixture_ConvDiamondLeft* left = fixture_ConvDiamond_asConvDiamondLeft(diamond);
    fixture_ConvDiamondRight* right = fixture_ConvDiamond_asConvDiamondRight(diamond);
    fixture_ConvDiamondRoot* leftRoot = fixture_ConvDiamondLeft_asConvDiamondRoot(left);
    fixture_ConvDiamondRoot* rightRoot = fixture_ConvDiamondRight_asConvDiamondRoot(right);
    check("diamond has distinct base subobjects", leftRoot != NULL && rightRoot != NULL && leftRoot != rightRoot, 1);
    fixture_ConvDiamond_delete(diamond);

    fixture_ConvPartialListener* listener = fixture_makePartialListener();
    check("native implementation of partially projected listener", fixture_ConvPartialListener_onEvent(listener, 4), 9);
    fixture_ConvPartialListener_delete(listener);
}

/* A throwing copy inside an optional is reported through the pending exception. */
static void sectionOptionalCopy(void) {
    fixture_ConvFragile* source = fixture_ConvFragile_new();
    int reported = 0;
    int resultNull = 0;

    for (int copies = 0; copies < 3 && !reported; ++copies) {
        fixture_setFragileFailureAfter(copies);
        fixture_ConvFragile* result = fixture_maybeFragile(1);

        if (pendingCode() == SWIG_CException_RuntimeError) {
            reported = 1;
            resultNull = result == NULL;
        }

        fixture_setFragileFailureAfter(-1);

        if (result) {
            fixture_ConvFragile_delete(result);
        }
    }

    check("throwing optional result reported", reported, 1);
    check("throwing optional result null", resultNull, 1);

    fixture_setFragileFailureAfter(0);
    fixture_readOptionalFragile(source);
    check("throwing optional argument reported", pendingCode(), SWIG_CException_RuntimeError);
    fixture_setFragileFailureAfter(-1);

    fixture_ConvFragile* result = fixture_maybeFragile(1);
    check("optional result when copies work", result != NULL, 1);
    fixture_ConvFragile_delete(result);
    check("optional empty result", fixture_maybeFragile(0) == NULL, 1);
    check("optional argument when copies work", fixture_readOptionalFragile(source), 5);
    check("optional argument empty", fixture_readOptionalFragile(NULL), -1);
    fixture_ConvFragile_delete(source);
}

/* Assigning NULL to an owned field raises and leaves the field unchanged. */
static void sectionNullFields(void) {
    fixture_ConvWorker* worker = fixture_ConvWorker_new(3, "w");

    fixture_ConvWorker_stats_set(worker, NULL);
    check("null record field rejected", pendingCode(), SWIG_CException_NullReferenceError);

    /* A method parameter named like an owned field keeps its own nullability. */
    fixture_ConvWorker_absorb(worker, NULL);
    check("null same-named parameter rejected", pendingCode(), SWIG_CException_NullReferenceError);
    check("nullable same-named parameter", fixture_ConvWorker_statsCount(worker, NULL), -1);
    check("nullable same-named parameter no exception", pendingCode(), 0);

    fixture_ConvStats* stats = fixture_ConvWorker_stats_get(worker);
    check("record field unchanged", fixture_ConvStats_count_get(stats), 0);
    fixture_ConvStats_delete(stats);

    fixture_ConvWorker_delete(worker);
}

/* Exceptions: each std type, an unknown throw and a throwing copy. */
static void sectionExceptions(void) {
    fixture_ConvWorker* worker = fixture_ConvWorker_new(3, "w");

    fixture_ConvWorker_fail(worker, 1);
    check("out_of_range code", pendingCode(), SWIG_CException_IndexError);
    fixture_ConvWorker_fail(worker, 2);
    check("invalid_argument code", pendingCode(), SWIG_CException_ValueError);
    fixture_ConvWorker_fail(worker, 3);
    check("runtime_error code", pendingCode(), SWIG_CException_RuntimeError);
    fixture_ConvWorker_fail(worker, 4);
    check("unknown code", pendingCode(), SWIG_CException_UnknownError);

    fixture_setFragileFailure(1);
    fixture_ConvFragile* fragile = fixture_makeFragile();
    check("throwing copy reported", pendingCode(), SWIG_CException_RuntimeError);
    check("throwing copy result null", fragile == NULL, 1);
    fixture_setFragileFailure(0);

    fixture_ConvWorker_delete(worker);
}

/* Naming and callbacks: keyword parameters, overloads, a task and a nullable callback. */
static void sectionPlain(void) {
    check("keyword", fixture_keyword(4, 2), 42);
    check("overload int", fixture_pick_i(7), 7);
    check("overload string", fixture_pick_std_string("ab"), 200);

    VolarySwigTask task = {runIt, NULL, releaseIt};
    check("runTask", fixture_runTask(task), 1);
    check("task ran", taskRuns, 1);
    check("task released", releases, 1);
    fixture_notify(onBool, true);
    check("bool callback", lastBool, 1);
    fixture_notify(NULL, true);
    check("null callback accepted", pendingCode(), 0);
    check("null callback leaves the last value", lastBool, 1);
}

/* Lifetime in C: the caller deletes a receiver only after its dependents are done with it. */
static void sectionLifetime(void) {
    fixture_ConvWorker* worker = fixture_ConvWorker_new(2, "kept");
    fixture_ConvGraph* graph = fixture_ConvGraph_new(worker);
    fixture_ConvGraph_attach(graph, worker);
    check("graph attached", fixture_ConvGraph_attached(graph), 2);
    check("graph first lanes", fixture_ConvGraph_firstLanes(graph), 2);
    fixture_ConvGraph_delete(graph);
    check("worker usable after the graph", fixture_ConvWorker_lanes(worker), 2);

    fixture_ConvPlain* plain = fixture_ConvPlain_new(7);
    fixture_ConvLease* lease = fixture_ConvPlain_makeLease(plain, 3);
    check("lease owner alive", fixture_ConvLease_ownerAlive(lease), 1);
    check("lease tag", fixture_ConvLease_tag(lease), 3);

    fixture_ConvRack* rack = fixture_ConvRack_new(plain);
    fixture_ConvRack_put(rack, plain);
    fixture_ConvRack_attach(rack, worker);
    check("rack first lanes", fixture_ConvRack_firstLanes(rack), 7);
    check("rack worker lanes", fixture_ConvRack_workerLanes(rack), 2);
    check("live plains", fixture_livePlains(), 1);

    fixture_ConvRack_delete(rack);
    fixture_ConvLease_delete(lease);
    check("receiver usable after dependents", fixture_ConvPlain_lanes(plain), 7);
    fixture_ConvPlain_delete(plain);
    check("non-counted live plains", fixture_livePlains(), 0);

    fixture_ConvWorker_delete(worker);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);

    sectionCounted();
    sectionBases();
    sectionOptionalCopy();
    sectionNullFields();
    sectionExceptions();
    sectionPlain();
    sectionLifetime();

    check("live objects", fixture_liveConventional(), 0);
    printf("[c] failures %d\n", failures);
    return failures;
}
