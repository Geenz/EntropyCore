using System;
using fixture;

public static class HostNamesFunctionTypeTest {
    static int failures = 0;

    static void Check(string label, object got, object want) {
        if (!Equals(got, want)) {
            failures++;
            Console.WriteLine("[cs] FAIL " + label + ": got " + got + " want " + want);
        } else {
            Console.WriteLine("[cs] ok   " + label + ": " + got);
        }
    }

    public static int Main() {
        Widget widget = Fixture.widget(5);
        Bench bench = new Bench();

        Check("function after its type", widget.Size, 5);
        Check("function before its type", Fixture.gizmo(), 7);
        Check("method taking the type", bench.widget(widget), 6);
        Check("the other type", new Gizmo().Size, 0);

        Console.WriteLine("[cs] failures " + failures);
        return failures;
    }
}
