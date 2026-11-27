import sys

import fixture

failures = 0


def check(label, got, want):
    global failures

    if got != want:
        failures += 1
        print("[py] FAIL", label, "got", repr(got), "want", repr(want))
    else:
        print("[py] ok  ", label, repr(got))


widget = fixture.widget(5)
bench = fixture.Bench()

check("function after its type", widget.size, 5)
check("function before its type", fixture.gizmo(), 7)
check("method taking the type", bench.widget(widget), 6)
check("the other type", fixture.Gizmo().size, 0)

print("[py] failures", failures)
sys.exit(failures)
