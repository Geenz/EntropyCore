#include "fixture.h"
#include "fixture_other.h"

#include <stdio.h>
#include <string.h>

enum {
    SWIG_CException_UnknownError = -1,
    SWIG_CException_RuntimeError = -3,
    SWIG_CException_IndexError = -4,
    SWIG_CException_ValueError = -9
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

static int pendingOtherCode(void) {
    fixture_other_SWIG_CException* pending = fixture_other_SWIG_CException_get_pending();
    int code = 0;

    if (pending) {
        code = fixture_other_SWIG_CException_code_get(pending);
        fixture_other_SWIG_CException_reset_pending();
    }

    return code;
}

static void exceptions(const char* label, int (*pending)(void), void (*call)(void* receiver, int code), void* receiver) {
    char text[96];
    int code;

    for (code = 1; code <= 6; ++code) {
        call(receiver, code);
        snprintf(text, sizeof(text), "%s code %d reported", label, code);

        if (code == 1) {
            check(text, pending(), SWIG_CException_IndexError);
        } else if (code == 2) {
            check(text, pending(), SWIG_CException_ValueError);
        } else if (code == 3) {
            check(text, pending(), SWIG_CException_RuntimeError);
        } else if (code == 4) {
            check(text, pending(), SWIG_CException_UnknownError);
        } else {
            check(text, pending() != 0, 1);
        }
    }
}

static void callBase(void* receiver, int code) {
    (void)receiver;
    fixture_baseFail(code);
}

static void callWorker(void* receiver, int code) {
    fixture_Worker_fail((fixture_Worker*)receiver, code);
}

static void callFailB(void* receiver, int code) {
    (void)receiver;
    fixture_failB(code);
}

static void callGadget(void* receiver, int code) {
    fixture_Gadget_explode((fixture_Gadget*)receiver, code);
}

static void callOtherBase(void* receiver, int code) {
    (void)receiver;
    fixture_other_baseFail(code);
}

int main(void) {
    fixture_Worker* worker = fixture_Worker_new(3);
    fixture_Gadget* gadget = fixture_Gadget_new(5);
    fixture_Probe* probe = fixture_Probe_new();
    fixture_other_Probe* otherProbe = fixture_other_Probe_new();
    fixture_Stats* stats = NULL;
    fixture_Stats* echoed = NULL;
    fixture_CycleX* cycleX = fixture_CycleX_new(3);
    fixture_CycleY* cycleY = fixture_CycleY_new(4);
    setvbuf(stdout, NULL, _IONBF, 0);

    check("refs inherited through A", fixture_Worker_refs(worker), 1);
    check("lanes", fixture_Worker_lanes(worker), 3);
    check("gadget refs inherited through B and A", fixture_Gadget_refs(gadget), 1);
    check("gadget lanes inherited from A", fixture_Gadget_lanes(gadget), 5);
    check("live objects in base", fixture_liveObjects(), 4);
    check("both units count the same objects", fixture_other_liveObjects(), 4);
    check("other unit re-emits base members", fixture_other_Probe_refs(otherProbe), 1);
    check("probe", fixture_Probe_refs(probe), 1);
    check("cycle weigh", fixture_CycleX_weigh(cycleX, cycleY), 7);
    check("cycle weigh back", fixture_CycleY_weigh(cycleY, cycleX), 7);

    stats = fixture_makeStats(4);
    check("struct from A", fixture_Stats_count_get(stats), 4);
    check("struct label", strcmp(fixture_Stats_label_get(stats), "made"), 0);
    echoed = fixture_echoStats(stats);
    check("struct through B", fixture_Stats_count_get(echoed), 5);
    check("enum A", (int)fixture_nextColor(fixture_Color_Red), (int)fixture_Color_Green);
    check("enum B", (int)fixture_flip(fixture_Color_Green), (int)fixture_Color_Red);
    check("optional base", fixture_maybeInt(1)->value, 7);
    check("optional base empty", fixture_maybeInt(0)->has, 0);
    check("optional A", fixture_Worker_lastPriority(worker)->value, 3);

    exceptions("base", pendingCode, callBase, NULL);
    exceptions("A", pendingCode, callWorker, worker);
    exceptions("B function", pendingCode, callFailB, NULL);
    exceptions("B class", pendingCode, callGadget, gadget);
    exceptions("other unit", pendingOtherCode, callOtherBase, NULL);

    fixture_other_baseFail(1);
    check("pending state is per unit", pendingCode(), 0);
    check("other unit keeps its pending", pendingOtherCode(), SWIG_CException_IndexError);

    fixture_Stats_delete(stats);
    fixture_Stats_delete(echoed);
    fixture_CycleX_delete(cycleX);
    fixture_CycleY_delete(cycleY);
    fixture_other_Probe_delete(otherProbe);
    fixture_Probe_delete(probe);
    fixture_Worker_delete(worker);
    fixture_Gadget_delete(gadget);
    check("live objects after delete", fixture_liveObjects(), 0);
    printf("[c] failures %d\n", failures);
    return failures;
}
