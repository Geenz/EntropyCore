using System;
using fixture;

public static class SwigConventionalTest {
    static int failures = 0;

    static void Check(string label, object got, object want) {
        if (!Equals(got, want)) {
            failures++;
            Console.WriteLine("[cs] FAIL " + label + ": got " + got + " want " + want);
        } else {
            Console.WriteLine("[cs] ok   " + label + ": " + got);
        }
    }

    static void Raises<T>(string label, Action call) where T : Exception {
        try {
            call();
        } catch (T error) {
            Console.WriteLine("[cs] ok   " + label + ": " + error.GetType().Name + " " + error.Message);
            return;
        } catch (Exception error) {
            failures++;
            Console.WriteLine("[cs] FAIL " + label + ": raised " + error.GetType().Name + " " + error.Message);
            return;
        }

        failures++;
        Console.WriteLine("[cs] FAIL " + label + ": did not raise");
    }

    static void Settle() {
        GC.Collect();
        GC.WaitForPendingFinalizers();
        GC.Collect();
    }

    class Doubler : ConvListener {
        public override int OnEvent(int value) {
            return value * 2;
        }

        public override string Label() {
            return "cs";
        }
    }

    class Broken : ConvListener {
        public override int OnEvent(int value) {
            throw new InvalidOperationException("override failed");
        }
    }

    class EqualListener : ConvListener {
        public override int OnEvent(int value) {
            return value;
        }

        public override bool Equals(object obj) {
            return obj is EqualListener;
        }

        public override int GetHashCode() {
            return 1;
        }
    }

    static ConvHandle MakeHandle() {
        ConvWorker worker = new ConvWorker(3, "w");
        return worker.CreateHandle(7);
    }

    static WeakReference RegisterDoubler(ConvHub hub) {
        Doubler listener = new Doubler();
        hub.Add(listener);
        return new WeakReference(listener);
    }

    static WeakReference RegisterEqualListeners(ConvHub hub) {
        EqualListener first = new EqualListener();
        EqualListener second = new EqualListener();
        hub.Add(first);
        hub.Add(second);
        return new WeakReference(second);
    }

    static void Scenario() {
        ConvWorker worker = new ConvWorker(3, "w");
        Check("refs", worker.Refs(), 1);
        Check("is ConvProvider/ConvService/ConvObject", worker is ConvProvider && worker is ConvService && worker is ConvObject, true);
        Check("default arguments", new ConvWorker().Lanes(), 4);

        ConvDual dual = new ConvDual();
        Check("dual keeps ConvService", dual is ConvService && dual is ConvObject, true);
        Check("dual base call", dual.Name(), new ConvService().Name());
        dual.Dispose();

        ConvHandle handle = MakeHandle();
        Settle();
        Check("result keeps receiver after GC", handle.OwnerAlive(), true);
        ConvHandle disposed = worker.CreateHandle();
        worker.Dispose();
        Check("explicit Dispose: share keeps owner", disposed.OwnerAlive(), true);
        disposed.Dispose();

        ConvWorker made = Fixture.MakeWorker(5);
        Check("makeWorker refs", made.Refs(), 1);

        Check("overload by int", Fixture.Pick(7), 7);
        Check("overload by string", Fixture.Pick("ab"), 200);
        Check("keyword", Fixture.Keyword(1, 2), 12);
        Check("keyword default", Fixture.Keyword(1), 16);

        ConvStats stats = made.Stats;
        Check("owned field copy", stats.Label, "stats");
        stats.Count = 4;
        Check("copy write leaves native", made.Stats.Count, 0);
        made.Stats = stats;
        Check("setter writes back", made.Stats.Count, 4);

        Raises<IndexOutOfRangeException>("out_of_range", () => made.Fail(1));
        Raises<ArgumentOutOfRangeException>("invalid_argument", () => made.Fail(2));
        Raises<ApplicationException>("runtime_error", () => made.Fail(3));
        Raises<ApplicationException>("unknown", () => made.Fail(4));
        Fixture.SetFragileFailure(true);
        Raises<ApplicationException>("throwing copy", () => Fixture.MakeFragile());
        Fixture.SetFragileFailure(false);

        ConvHub hub = new ConvHub();
        WeakReference doubler = RegisterDoubler(hub);
        Settle();
        Check("stored director host proxy", doubler.IsAlive, true);
        Check("director after caller GC", hub.Fire(21), 42);
        Check("director label", hub.Labels(), "cs;");
        Broken broken = new Broken();
        hub.Add(broken);
        Raises<InvalidOperationException>("override exception keeps its class", () => hub.Fire(1));
        hub.Clear();
        Settle();
        Check("clear releases director host proxy", doubler.IsAlive, false);
        hub.Dispose();

        ConvHub equalHub = new ConvHub();
        WeakReference secondEqual = RegisterEqualListeners(equalHub);
        Settle();
        Check("distinct equal directors stay rooted", secondEqual.IsAlive, true);
        Check("equal directors still call both overrides", equalHub.Fire(21), 42);
        equalHub.Clear();
        Settle();
        Check("equal directors released on clear", secondEqual.IsAlive, false);
        equalHub.Dispose();

        using (ConvPartialListener listener = Fixture.MakePartialListener()) {
            Check("native implementation of partially projected listener", listener.OnEvent(4), 9);
            Check("omitted pure virtual has no wrapper", typeof(ConvPartialListener).GetMethod("Take"), null);
            Check("partial listener has no director constructor", typeof(ConvPartialListener).GetConstructor(Type.EmptyTypes), null);
        }

        ConvWorker kept = new ConvWorker(2, "kept");
        ConvGraph graph = new ConvGraph(kept);

        for (int index = 0; index < 1000; index++) {
            graph.Attach(kept);
        }

        Check("attached natively", graph.Attached(), 1001);
        Check("held once", graph.swigKept.Count, 1);
        Check("kept argument retained", kept.Refs(), 2);
        kept.Dispose();
        Settle();
        Check("kept argument survives Dispose", graph.FirstLanes(), 2);
        graph.Dispose();

        int runs = 0;
        Check("task callback", Fixture.RunTask(() => runs++), 1);
        Check("task ran", runs, 1);
        bool seen = false;
        Fixture.Notify(value => seen = value, true);
        Check("bool callback", seen, true);
        Fixture.Notify(null, true);
        Check("bool callback after null", seen, true);
        Raises<InvalidOperationException>("callback exception reaches caller", () => Fixture.RunTask(() => throw new InvalidOperationException("task failed")));

        stats.Dispose();
        made.Dispose();
        handle.Dispose();
        broken.Dispose();
    }

    static void NullFields() {
        ConvWorker worker = new ConvWorker(3, "w");
        Raises<NullReferenceException>("null record field", () => worker.Stats = null);
        Raises<NullReferenceException>("null same-named parameter", () => worker.Absorb(null));
        Check("nullable same-named parameter", worker.StatsCount(null), -1);
        Check("record field unchanged", worker.Stats.Count, 0);
        worker.Dispose();
        Settle();
    }

    static void DisposeReleases() {
        ConvWorker worker = new ConvWorker(3, "w");
        ConvHandle handle = worker.CreateHandle(7);
        Check("result retains its owner", worker.Refs(), 2);
        handle.Dispose();
        Check("Dispose releases the result owner", worker.Refs(), 1);
        handle.Dispose();
        Check("second Dispose is harmless", worker.Refs(), 1);

        ConvTicket ticket = worker.CreateTicket(4);
        Check("derived result retains its owner", worker.Refs(), 2);
        ticket.Dispose();
        Check("Dispose releases the derived result owner", worker.Refs(), 1);

        ConvWorker first = new ConvWorker(2, "first");
        ConvWorker second = new ConvWorker(3, "second");
        ConvGraph graph = new ConvGraph(first);
        graph.Attach(second);
        Check("receiver retains first argument", first.Refs(), 2);
        Check("receiver retains second argument", second.Refs(), 2);
        graph.Dispose();
        Check("Dispose releases first argument", first.Refs(), 1);
        Check("Dispose releases second argument", second.Refs(), 1);
        graph.Dispose();
        Check("second receiver Dispose is harmless", first.Refs(), 1);

        worker.Dispose();
        first.Dispose();
        second.Dispose();
        Settle();
    }

    static void KeptAliases() {
        ConvWorker kept = new ConvWorker(2, "kept");
        ConvGraph graph = new ConvGraph(kept);
        ConvWorker alias = graph.First();
        Check("alias is a second proxy", ReferenceEquals(kept, alias), false);
        graph.Attach(alias);
        Check("aliases held once", graph.swigKept.Count, 1);
        Check("count after aliases", kept.Refs(), 3);
        graph.Dispose();
        alias.Dispose();
        kept.Dispose();
        Settle();
    }

    static ConvLease MakeLease() {
        ConvPlain plain = new ConvPlain(7);
        return plain.MakeLease(3);
    }

    static ConvRack MakeRack() {
        return new ConvRack(new ConvPlain(5));
    }

    static void PutTemporary(ConvRack rack) {
        rack.Put(new ConvPlain(9));
    }

    static ConvRack AliasThenOwner() {
        ConvPlain owner = new ConvPlain(6);
        ConvRack seed = new ConvRack(owner);
        ConvRack rack = new ConvRack(seed.First());
        rack.Put(owner);
        seed.Dispose();
        return rack;
    }

    // Non-counted owner and kept arguments are plain references: Dispose drops them and never disposes them.
    static void NonCounted() {
        int baseline = Fixture.LivePlains();
        ConvLease lease = MakeLease();
        Settle();
        Check("result keeps a non-counted receiver across GC", lease.OwnerAlive(), true);
        Check("receiver native object alive", Fixture.LivePlains(), baseline + 1);
        lease.Dispose();
        Settle();
        Check("Dispose drops the held receiver", Fixture.LivePlains(), baseline);

        ConvPlain plain = new ConvPlain(7);
        ConvLease first = plain.MakeLease(3);
        ConvLease second = plain.MakeLease(4);
        first.Dispose();
        Check("dependent Dispose leaves the receiver alive", Fixture.LivePlains(), baseline + 1);
        Check("receiver usable after the dependent Dispose", plain.Lanes(), 7);
        Check("sibling dependent still sees the receiver", second.OwnerAlive(), true);
        first.Dispose();
        second.Dispose();
        Settle();
        Check("receiver alive after every dependent Dispose", Fixture.LivePlains(), baseline + 1);
        Check("receiver usable after every dependent Dispose", plain.Lanes(), 7);

        ConvRack rack = MakeRack();
        Settle();
        Check("constructor keeps a non-counted argument across GC", rack.FirstLanes(), 5);
        ConvPlain extra = new ConvPlain(8);

        for (int index = 0; index < 1000; index++) {
            rack.Put(extra);
        }

        rack.Put(null);
        Check("same non-counted argument held once", rack.swigHeld.Count, 2);
        PutTemporary(rack);
        Settle();
        Check("method keeps a non-counted argument across GC", Fixture.LivePlains(), baseline + 4);
        rack.Dispose();
        rack.Dispose();
        Settle();
        GC.KeepAlive(extra);
        Check("Dispose drops the held arguments", Fixture.LivePlains(), baseline + 2);
        Check("kept argument usable after the dependent Dispose", extra.Lanes(), 8);

        ConvWorker worker = new ConvWorker(4, "w");
        ConvRack mixed = new ConvRack(plain);
        mixed.Attach(worker);
        Check("counted argument retained", worker.Refs(), 2);
        Check("counted argument held once", mixed.swigKept.Count, 1);
        Check("non-counted argument held, not counted", mixed.swigHeld.Count, 1);
        Check("receiver sees both arguments", mixed.FirstLanes() + mixed.WorkerLanes(), 11);
        mixed.Dispose();
        Check("counted argument released at Dispose", worker.Refs(), 1);
        Check("counted argument usable after Dispose", worker.Lanes(), 4);
        Check("non-counted argument alive after Dispose", Fixture.LivePlains(), baseline + 2);
        Check("non-counted argument usable after Dispose", plain.Lanes(), 7);

        ConvRack aliased = AliasThenOwner();
        Settle();
        Check("alias and owner both held", aliased.swigHeld.Count, 2);
        Check("owner kept alive through its alias", aliased.FirstLanes(), 6);
        aliased.Dispose();
        Settle();
        Check("aliased arguments dropped", Fixture.LivePlains(), baseline + 2);

        plain.Dispose();
        extra.Dispose();
        worker.Dispose();
        Settle();
        Check("non-counted live plains", Fixture.LivePlains(), baseline);
    }

    static void OptionalCopy() {
        ConvFragile source = new ConvFragile();
        Fixture.SetFragileFailureAfter(1);
        Raises<ApplicationException>("throwing optional result", () => Fixture.MaybeFragile(true));
        Fixture.SetFragileFailureAfter(-1);
        Fixture.SetFragileFailureAfter(0);
        Raises<ApplicationException>("throwing optional argument", () => Fixture.ReadOptionalFragile(source));
        Fixture.SetFragileFailureAfter(-1);
        Check("optional result when copies work", Fixture.MaybeFragile(true).Value, 5);
        Check("optional empty result", Fixture.MaybeFragile(false), null);
        Check("optional argument when copies work", Fixture.ReadOptionalFragile(source), 5);
        Check("optional empty argument", Fixture.ReadOptionalFragile(null), -1);
        source.Dispose();
        Settle();
    }

    public static int Main() {
        int baseline = Fixture.LiveConventional();
        Scenario();
        Settle();
        Check("live objects", Fixture.LiveConventional(), baseline);
        NullFields();
        DisposeReleases();
        KeptAliases();
        OptionalCopy();
        NonCounted();
        Check("live objects at the end", Fixture.LiveConventional(), baseline);

        Console.WriteLine("[cs] failures " + failures);
        return failures;
    }
}
