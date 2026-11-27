#include "fixture.h"

#include <stdio.h>

static int failures = 0;

static void check(const char* label, long long got, long long want) {
    if (got != want) {
        ++failures;
        printf("[c] FAIL %s: got %lld want %lld\n", label, got, want);
    } else {
        printf("[c] ok   %s: %lld\n", label, got);
    }
}

int main(void) {
    fixture_Widget* widget = fixture_widget(5);
    fixture_Bench* bench = fixture_Bench_new();
    fixture_Gizmo* gizmo = fixture_Gizmo_new();

    check("function after its type", fixture_Widget_size_get(widget), 5);
    check("function before its type", fixture_gizmo(), 7);
    check("method taking the type", fixture_Bench_widget(bench, widget), 6);
    check("the other type", fixture_Gizmo_size_get(gizmo), 0);

    fixture_Gizmo_delete(gizmo);
    fixture_Bench_delete(bench);
    fixture_Widget_delete(widget);
    printf("[c] failures %d\n", failures);
    return failures;
}
