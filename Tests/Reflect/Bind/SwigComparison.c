#include "fixture.h"
#include <string.h>
#include <stdio.h>

typedef struct CallbackCounts { int invoked; int released; } CallbackCounts;
static void release_callback(void* context) { ++((CallbackCounts*)context)->released; }
static void invoke_callback(void* context) { ++((CallbackCounts*)context)->invoked; }

static int pointer_rejected(int entered_before) {
    fixture_SWIG_CException* pending = fixture_SWIG_CException_get_pending();
    int failed = 0;

    if (!pending || !strstr(fixture_SWIG_CException_msg_get(pending), "NULL pointer")) {
        failed = 1;
    }

    if (fixture_enteredCount() != entered_before) {
        failed = 1;
    }

    fixture_SWIG_CException_reset_pending();
    return failed;
}

static int pointer_accepted(int entered_before, int result, int expected) {
    int failed = 0;

    if (fixture_SWIG_CException_get_pending() || result != expected) {
        failed = 1;
    }

    if (fixture_enteredCount() != entered_before + 1) {
        failed = 1;
    }

    fixture_SWIG_CException_reset_pending();
    return failed;
}

static int null_rejected(void) {
    fixture_SWIG_CException* pending = fixture_SWIG_CException_get_pending();
    int failed = 0;

    if (!pending || !strstr(fixture_SWIG_CException_msg_get(pending), "NULL pointer")) {
        failed = 1;
    }

    fixture_SWIG_CException_reset_pending();
    return failed;
}

int main(void) {
    if (fixture_TestSmall_Low != -128 || fixture_TestSmall_High != 127 || fixture_TestMedium_High != 65535)
        return 10;
    CallbackCounts first_counts = {0};
    CallbackCounts second_counts = {0};
    int callback_failed = 0;
    VolarySwigTask first = {0, &first_counts, release_callback};
    VolarySwigTask second = {invoke_callback, &second_counts, release_callback};
    fixture_invokeBoth(first, second);
    if (first_counts.released != 1 || second_counts.released != 1 || !fixture_SWIG_CException_get_pending()) {
        printf("callback releases: first=%d second=%d pending=%d\n", first_counts.released, second_counts.released,
               fixture_SWIG_CException_get_pending() != 0);
        callback_failed = 1;
    }
    fixture_SWIG_CException_reset_pending();
    first_counts.released = 0;
    second_counts.released = 0;
    first.invoke = invoke_callback;
    second.invoke = 0;
    fixture_invokeBoth(first, second);
    if (first_counts.released != 1 || second_counts.released != 1 || !fixture_SWIG_CException_get_pending()) {
        printf("callback releases after second rejection: first=%d second=%d pending=%d\n", first_counts.released,
               second_counts.released, fixture_SWIG_CException_get_pending() != 0);
        callback_failed = 1;
    }
    fixture_SWIG_CException_reset_pending();
    if (callback_failed) return 8;
    first_counts.released = 0;
    second_counts.released = 0;
    second.invoke = invoke_callback;
    fixture_invokeBoth(first, second);
    if (first_counts.invoked != 1 || first_counts.released != 1 || second_counts.invoked != 1 ||
        second_counts.released != 1 || fixture_SWIG_CException_get_pending()) {
        printf("callback invoke/release totals: first=%d/%d second=%d/%d pending=%d\n", first_counts.invoked,
               first_counts.released, second_counts.invoked, second_counts.released, fixture_SWIG_CException_get_pending() != 0);
        return 11;
    }
    fixture_SwigComparison* failed = fixture_SwigComparison_new(-1);
    fixture_SWIG_CException* error = fixture_SWIG_CException_get_pending();
    if (failed || !error || !strstr(fixture_SWIG_CException_msg_get(error), "fixture constructor failure")) {
        return 5;
    }
    fixture_SWIG_CException_reset_pending();

    fixture_SwigComparison* item = fixture_SwigComparison_new(7);
    if (fixture_SwigComparison_value_get(item) != 7) {
        return 1;
    }

    fixture_SwigComparison_value_set(item, 12);
    if (fixture_SwigComparison_add_i(item, 3) != 15 || fixture_SwigComparison_add_d(item, 3.5) != 115) {
        return 2;
    }
    if (fixture_SwigComparison_mode(item) != fixture_ComparisonMode_High) {
        return 6;
    }
    if (fixture_SwigComparison_withDefault(item, 5) != 17 || fixture_SwigComparison_virtualValue(item) != 41) {
        return 7;
    }

    fixture_SwigComparison_fail(item);
    error = fixture_SWIG_CException_get_pending();
    if (!error || !strstr(fixture_SWIG_CException_msg_get(error), "fixture failure")) {
        return 3;
    }
    fixture_SWIG_CException_reset_pending();

    fixture_SwigComparison_failVoid(item);
    error = fixture_SWIG_CException_get_pending();
    if (!error || !strstr(fixture_SWIG_CException_msg_get(error), "fixture failure")) {
        return 4;
    }
    fixture_SWIG_CException_reset_pending();

    fixture_SwigComparison_delete(item);

    int pointer_failures = 0;
    fixture_Taker* taker = fixture_Taker_new();
    fixture_Foo* target = fixture_Foo_new();
    int before = fixture_enteredCount();
    fixture_plainTake(NULL);
    pointer_failures += pointer_rejected(before);
    before = fixture_enteredCount();
    pointer_failures += pointer_accepted(before, fixture_nullableTake(NULL), 1);
    before = fixture_enteredCount();
    fixture_constTake(NULL);
    pointer_failures += pointer_rejected(before);
    before = fixture_enteredCount();
    pointer_failures += pointer_accepted(before, fixture_voidTake(NULL), 1);
    before = fixture_enteredCount();
    fixture_Taker_take(taker, NULL);
    pointer_failures += pointer_rejected(before);
    before = fixture_enteredCount();
    pointer_failures += pointer_accepted(before, fixture_Taker_takeTwo(taker, target, NULL), 1);
    before = fixture_enteredCount();
    fixture_Taker_takeTwo(taker, NULL, target);
    pointer_failures += pointer_rejected(before);
    before = fixture_enteredCount();
    pointer_failures += pointer_accepted(before, fixture_plainTake(target), 0);
    fixture_Foo_delete(target);
    fixture_Taker_delete(taker);
    printf("[c] pointer failures=%d\n", pointer_failures);

    if (pointer_failures != 0) {
        return 13;
    }

    int lifetime_failures = 0;
    fixture_LifetimeGroup* group = fixture_LifetimeGroup_new();
    fixture_LifetimeContract* contract = fixture_LifetimeGroup_createContract(group);
    fixture_LifetimeGroup* retained = fixture_LifetimeGroup_swigRetain(group);
    if (fixture_LifetimeGroup_references(group) != 2) {
        printf("[c] retained references=%d\n", fixture_LifetimeGroup_references(group));
        ++lifetime_failures;
    }

    fixture_LifetimeGroup_delete(group);
    if (fixture_LifetimeGroup_liveGroups() != 1 || fixture_LifetimeContract_use(contract) != 42) {
        printf("[c] contract after group delete: liveGroups=%d use=%d\n", fixture_LifetimeGroup_liveGroups(),
               fixture_LifetimeContract_use(contract));
        ++lifetime_failures;
    }

    fixture_LifetimeContract_delete(contract);
    fixture_LifetimeGroup_delete(retained);
    if (fixture_LifetimeGroup_liveGroups() != 0) {
        printf("[c] contract release: liveGroups=%d\n", fixture_LifetimeGroup_liveGroups());
        ++lifetime_failures;
    }

    fixture_LifetimeGroup* graph_group = fixture_LifetimeGroup_new();
    fixture_LifetimeGraph* graph = fixture_LifetimeGraph_new(graph_group);
    fixture_LifetimeGroup* graph_retained = fixture_LifetimeGroup_swigRetain(graph_group);
    fixture_LifetimeGroup_delete(graph_group);
    if (fixture_LifetimeGraph_use(graph) != 42) {
        printf("[c] graph after group delete: use=%d\n", fixture_LifetimeGraph_use(graph));
        ++lifetime_failures;
    }

    VolarySpanView* graph_bytes = fixture_LifetimeGraph_bytes(graph);
    VolarySpanView* graph_bytes_again = fixture_LifetimeGraph_bytes(graph);
    if (!graph_bytes || !graph_bytes_again || graph_bytes == graph_bytes_again || graph_bytes->size != 4 ||
        ((unsigned char*)graph_bytes->data)[3] != 4) {
        printf("[c] span results: first=%d second=%d\n", graph_bytes != 0, graph_bytes_again != 0);
        ++lifetime_failures;
    }

    fixture_VolarySpanView_delete(graph_bytes_again);
    fixture_VolarySpanView_delete(graph_bytes);

    fixture_LifetimeGraph_delete(graph);
    fixture_LifetimeGroup_delete(graph_retained);
    if (fixture_LifetimeGroup_liveGroups() != 0 || fixture_LifetimeGraph_liveGraphs() != 0) {
        printf("[c] graph release: liveGroups=%d liveGraphs=%d\n", fixture_LifetimeGroup_liveGroups(),
               fixture_LifetimeGraph_liveGraphs());
        ++lifetime_failures;
    }

    fixture_OwnedOuter* outer = fixture_OwnedOuter_new();
    fixture_OwnedInner* owned_inner = fixture_OwnedOuter_inner_get(outer);
    fixture_OwnedOuter_delete(outer);
    if (fixture_OwnedOuter_liveOuters() != 0 || fixture_OwnedInner_value_get(owned_inner) != 7) {
        printf("[c] owned field after outer delete: liveOuters=%d value=%d\n", fixture_OwnedOuter_liveOuters(),
               fixture_OwnedInner_value_get(owned_inner));
        ++lifetime_failures;
    }

    fixture_OwnedInner_delete(owned_inner);

    fixture_OwnedStore* store = fixture_OwnedStore_new();
    fixture_OwnedInner* copied_item = fixture_OwnedStore_item(store);
    fixture_OwnedStore_delete(store);
    if (fixture_OwnedStore_liveStores() != 0 || fixture_OwnedInner_value_get(copied_item) != 5) {
        printf("[c] const result after store delete: liveStores=%d value=%d\n", fixture_OwnedStore_liveStores(),
               fixture_OwnedInner_value_get(copied_item));
        ++lifetime_failures;
    }

    fixture_OwnedInner_delete(copied_item);

    fixture_OwnedHolder* holder = fixture_OwnedHolder_new();
    fixture_OwnedCounted* counted = fixture_OwnedHolder_get(holder);
    if (fixture_OwnedCounted_references(counted) != 2) {
        printf("[c] retained references=%d\n", fixture_OwnedCounted_references(counted));
        ++lifetime_failures;
    }

    fixture_OwnedHolder_delete(holder);
    if (fixture_OwnedCounted_live() != 1 || fixture_OwnedCounted_references(counted) != 1 ||
        fixture_OwnedCounted_value(counted) != 42) {
        printf("[c] retained after holder delete: live=%d references=%d\n", fixture_OwnedCounted_live(),
               fixture_OwnedCounted_references(counted));
        ++lifetime_failures;
    }

    fixture_OwnedCounted_delete(counted);
    if (fixture_OwnedCounted_live() != 0) {
        printf("[c] retained release: live=%d\n", fixture_OwnedCounted_live());
        ++lifetime_failures;
    }

    fixture_armCopyBomb(1, 0);
    fixture_CopyBomb* made = fixture_makeCopyBomb();
    error = fixture_SWIG_CException_get_pending();
    if (made || !error || !strstr(fixture_SWIG_CException_msg_get(error), "copy constructor threw")) {
        printf("[c] by-value result copy: made=%d pending=%d\n", made != 0, error != 0);
        ++lifetime_failures;
    }

    fixture_SWIG_CException_reset_pending();
    fixture_armCopyBomb(0, 0);
    fixture_CopyBomb* bomb = fixture_CopyBomb_new();
    fixture_armCopyBomb(0, 1);
    fixture_takeCopyBomb(bomb);
    error = fixture_SWIG_CException_get_pending();
    if (!error || !strstr(fixture_SWIG_CException_msg_get(error), "copy assignment threw")) {
        printf("[c] by-value parameter copy: pending=%d\n", error != 0);
        ++lifetime_failures;
    }

    fixture_SWIG_CException_reset_pending();
    fixture_armCopyBomb(0, 0);
    if (fixture_takeCopyBomb(bomb) != 7) {
        ++lifetime_failures;
    }

    fixture_CopyBomb_delete(bomb);

    printf("[c] lifetime failures=%d\n", lifetime_failures);
    if (lifetime_failures != 0) {
        return 12;
    }

    int crossing_failures = 0;
    fixture_Inner* crossing_inner = fixture_Inner_new();
    fixture_Box* crossing_box = fixture_Box_new();

    if (fixture_readReference(crossing_inner) != 0 || fixture_Box_size(crossing_box) != 5 ||
        fixture_Box_size_const(crossing_box) != 105 || fixture_takeInner(crossing_inner) != 0 ||
        fixture_cstrLen("abc") != 3 || fixture_cstrLenNullable(NULL) != -1 || fixture_SWIG_CException_get_pending()) {
        printf("[c] valid crossing calls failed\n");
        ++crossing_failures;
    }

    fixture_readReference(NULL);
    crossing_failures += null_rejected();
    fixture_Box_size(NULL);
    crossing_failures += null_rejected();
    fixture_Box_size_const(NULL);
    crossing_failures += null_rejected();
    fixture_takeInner(NULL);
    crossing_failures += null_rejected();
    fixture_cstrLen(NULL);
    crossing_failures += null_rejected();

    fixture_Item* crossing_item = fixture_Item_new();
    fixture_Item_x_set(crossing_item, 5);

    if (fixture_take_p_fixture_Item(crossing_item) != 1005 || fixture_take_r_fixture_Item(crossing_item) != 2005) {
        printf("[c] overloads did not reach their own functions\n");
        ++crossing_failures;
    }

    if (fixture_withDefault(2, "abcd") != 24 || fixture_scaled(3, 4) != 12 || fixture_scaled(3, 2) != 6) {
        printf("[c] full prototypes failed\n");
        ++crossing_failures;
    }

    fixture_ArrayHolder* crossing_holder = fixture_ArrayHolder_new();
    fixture_Int4Array* crossing_values = fixture_ArrayHolder_values_get(crossing_holder);

    if (fixture_Int4Array_get(crossing_values, 2) != 20) {
        printf("[c] array copy element\n");
        ++crossing_failures;
    }

    fixture_Int4Array_set(crossing_values, 2, 77);
    fixture_ArrayHolder_values_set(crossing_holder, crossing_values);
    fixture_Int4Array* crossing_again = fixture_ArrayHolder_values_get(crossing_holder);

    if (fixture_Int4Array_get(crossing_again, 2) != 77) {
        printf("[c] array setter\n");
        ++crossing_failures;
    }

    fixture_FixtureColor2Array* crossing_colors = fixture_ArrayHolder_colors_get(crossing_holder);
    fixture_Int2Array* crossing_fixed = fixture_ArrayHolder_fixed_get(crossing_holder);

    if ((int)fixture_FixtureColor2Array_get(crossing_colors, 1) != 2 || fixture_Int2Array_get(crossing_fixed, 1) != 6) {
        printf("[c] enum and read-only arrays\n");
        ++crossing_failures;
    }

    fixture_ArrayHolder_delete(crossing_holder);
    fixture_Stamp* crossing_stamp = fixture_makeStamp();

    if (fixture_secondsOf(fixture_Stamp_created_get(crossing_stamp)) != 7 ||
        fixture_secondsOf(fixture_epochPlus(12)) != 12) {
        printf("[c] time points\n");
        ++crossing_failures;
    }

    if (fixture_SWIG_CException_get_pending()) {
        printf("[c] pending exception left behind\n");
        ++crossing_failures;
        fixture_SWIG_CException_reset_pending();
    }

    printf("[c] crossing failures=%d\n", crossing_failures);
    if (crossing_failures != 0) {
        return 14;
    }

    return 0;
}
