using System;
using System.Linq;
using fixture;

public class EchoListener : Listener {
    public int Scale;

    public EchoListener(int scale) {
        Scale = scale;
    }

    public override int OnEvent(int value) {
        return value * Scale;
    }

    public override string Label() {
        return "echo";
    }
}

public class FailingListener : Listener {
    public override int OnEvent(int value) {
        throw new InvalidOperationException("override failed");
    }
}

public static class SwigSeamsTest {
    static int failures = 0;

    static void Check(string label, object got, object want) {
        if (!Equals(got, want)) {
            failures++;
            Console.WriteLine("[cs] FAIL " + label + ": got " + got + " want " + want);
        } else {
            Console.WriteLine("[cs] ok   " + label + ": " + got);
        }
    }

    static void Raises(string label, Action call, Type expected) {
        try {
            call();
        } catch (Exception error) {
            if (expected == null || expected.IsInstanceOfType(error)) {
                Console.WriteLine("[cs] ok   " + label + ": " + error.GetType().Name + " " + error.Message);
            } else {
                failures++;
                Console.WriteLine("[cs] FAIL " + label + ": raised " + error.GetType().Name + " " + error.Message);
            }

            return;
        }

        failures++;
        Console.WriteLine("[cs] FAIL " + label + ": did not raise");
    }

    static void Matrix(string label, Action<int> call) {
        Raises(label + " out_of_range", () => call(1), typeof(IndexOutOfRangeException));
        Raises(label + " invalid_argument", () => call(2), typeof(ArgumentOutOfRangeException));
        Raises(label + " runtime_error", () => call(3), typeof(ApplicationException));
        Raises(label + " unknown", () => call(4), typeof(ApplicationException));
        Raises(label + " logic_error", () => call(5), null);
        Raises(label + " bad_alloc", () => call(6), null);
    }

    static void Scenario() {
        Worker worker = Fixture.MakeWorker(3);
        Check("inherited refs from base seam", worker.Refs(), 1);
        Check("is Service and Object", worker is Service && worker is fixture.Object, true);
        Check("lanes", worker.Lanes(), 3);

        Gadget gadget = new Gadget(5);
        Check("gadget refs", gadget.Refs(), 1);
        Check("gadget is Worker", gadget is Worker, true);
        Check("gadget name override", gadget.Name(), "gadget");
        Check("optional owned by B", gadget.Favorite(), (int)Color.Red);
        Worker inner = gadget.Inner();
        Check("counted result crosses B to A", inner.Lanes() + "/" + inner.Refs(), "105/1");
        inner.Dispose();

        var workers = Fixture.MakeWorkers(3);
        Check("vector of counted from A", workers.Count, 3);
        Check("A vector used by B", Fixture.SumWorkers(workers), 6);

        var samples = worker.Samples();
        Check("base vector instance from A", string.Join(",", samples), "1,2,3");
        Check("base vector as parameter in B", string.Join(",", gadget.Doubled(samples)), "2,4,6");
        Check("base vector sum", Fixture.SumInts(samples), 6);

        Stats stats = Fixture.MakeStats(4);
        Check("struct from A", stats.Count + stats.Label, "4made");
        Stats echoed = Fixture.EchoStats(stats);
        Check("struct through B", echoed.Count + echoed.Label, "5made");
        Check("enum A", Fixture.NextColor(Color.Red), Color.Green);
        Check("enum B", Fixture.Flip(Color.Green), Color.Red);
        Check("optional base", Fixture.MaybeInt(true) + "/" + Fixture.MaybeInt(false), "7/");
        Check("optional A", worker.LastPriority(), 3);
        Check("optional through B", Fixture.PassInt(4) + "/" + Fixture.PassInt(null), "5/");

        Matrix("base", code => Fixture.BaseFail(code));
        Matrix("A", code => worker.Fail(code));
        Matrix("B function", code => Fixture.FailB(code));
        Matrix("B class", code => gadget.Explode(code));

        Probe probe = new Probe();
        Check("other header", probe.Read().Label, "probe");
        Check("other header enum", probe.Shade(), Color.Red);
        Check("other header vector", string.Join(",", probe.Levels()), "1,2");

        CycleX cycleX = new CycleX(3);
        CycleY cycleY = new CycleY(4);
        Check("cycle weigh", cycleX.Weigh(cycleY) + "/" + cycleY.Weigh(cycleX), "7/7");

        EchoListener echo = new EchoListener(3);
        Hub hub = new Hub();
        hub.Add(echo);
        Check("director through Hub", hub.Fire(2), 6);
        Check("director through pump", Fixture.Pump(echo, 4), 12);
        Check("director label", echo.Label(), "echo");

        Hooks hooks = new Hooks();
        hooks.Listener = echo;
        hooks.Scale = 2;
        Check("director held by an unlisted header", Fixture.FireHooks(hooks, 5), 30);

        FailingListener failing = new FailingListener();
        Raises("director exception through pump", () => Fixture.Pump(failing, 1), typeof(InvalidOperationException));
        Check("call after a director exception", Fixture.MakeStats(1).Count, 1);

        Hub failingHub = new Hub();
        failingHub.Add(failing);
        Raises("director exception through Hub", () => failingHub.Fire(1), typeof(InvalidOperationException));

        Holder holder = new Holder();
        Runner runner = new Runner();
        holder.Store(() => throw new InvalidOperationException("task failed"));
        Raises("callback exception through a record of another seam", () => runner.Run(holder), typeof(InvalidOperationException));
        Check("call after a callback exception", Fixture.MakeStats(2).Count, 2);
        Raises("callback exception through a function", () => Fixture.RunHolder(holder), typeof(InvalidOperationException));
        Check("call after a function callback exception", Fixture.MakeStats(3).Count, 3);
        holder.Dispose();
        runner.Dispose();

        hub.Dispose();
        failingHub.Dispose();
        cycleX.Dispose();
        cycleY.Dispose();
        probe.Dispose();
        worker.Dispose();
        gadget.Dispose();
        workers.Dispose();
        samples.Dispose();
        stats.Dispose();
        echoed.Dispose();
    }

    private static int Main() {
        Scenario();
        GC.Collect();
        GC.WaitForPendingFinalizers();
        GC.Collect();
        Check("live objects", Fixture.LiveObjects(), 0);
        Console.WriteLine("[cs] failures " + failures);
        return failures;
    }
}
