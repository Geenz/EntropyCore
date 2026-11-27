using fixture;
using System;
using System.IO;
using System.Runtime.CompilerServices;

internal static class SwigComparisonTest {
    private sealed class CallbackProbe {
        internal static int Calls;
        internal static int FalseCalls;

        internal void Complete(bool value) {
            if (value) {
                Calls++;
            } else {
                FalseCalls++;
            }
        }
    }

    private sealed class ThrowingProbe {
        internal void Complete(bool value) {
            throw new InvalidOperationException("bool callback marker");
        }

        internal void Run() {
            throw new InvalidOperationException("task callback marker");
        }
    }

    private sealed class HostMine : HostListener {
        public override int Fired() {
            return 42;
        }
    }

    private sealed class ThrowingListener : Listener {
        public override void Fired() {
            throw new InvalidOperationException("director fired marker");
        }

        public override int Compute(int value) {
            throw new ArgumentException("director compute marker");
        }

        public override Result Make() {
            throw new FormatException("director make marker");
        }
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static WeakReference ScheduleThrowing(SwigComparison item, bool task) {
        var probe = new ThrowingProbe();
        var reference = new WeakReference(probe);

        if (task) {
            item.ScheduleTask(probe.Run);
        } else if (!item.ScheduleCallback(probe.Complete, 1)) {
            throw new InvalidOperationException("callback was declined");
        }

        return reference;
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static WeakReference RejectSecondCallback(SwigComparison item, bool firstIsBool) {
        var probe = new ThrowingProbe();
        var reference = new WeakReference(probe);

        try {
            if (firstIsBool) {
                item.AcceptMixedCallbacks(probe.Complete, null);
            } else {
                item.AcceptTwoTasks(probe.Run, null);
            }

            throw new InvalidOperationException("null callback was accepted");
        } catch (NullReferenceException) {
            return reference;
        }
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static WeakReference Schedule(SwigComparison item, bool accepted) {
        var probe = new CallbackProbe();
        var reference = new WeakReference(probe);
        int flag = 0;

        if (accepted) {
            flag = 1;
        }

        if (item.ScheduleCallback(probe.Complete, flag) != accepted) {
            throw new InvalidOperationException("callback acceptance mismatch");
        }

        return reference;
    }

    private static void Collect() {
        GC.Collect();
        GC.WaitForPendingFinalizers();
        GC.Collect();
    }

    private static void CollectLifetime(string label) {
        Collect();
        Console.WriteLine($"[cs] {label}: liveGroups={LifetimeGroup.LiveGroups()} liveGraphs={LifetimeGraph.LiveGraphs()}");
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static LifetimeNode MakeNodeDroppingGraph(LifetimeGroup group) {
        var graph = new LifetimeGraph(group);
        return graph.AddNode();
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static WeakReference DropNodeAfterDisposingGraph(LifetimeGroup group) {
        var graph = new LifetimeGraph(group);
        var node = graph.NodePtr();
        graph.Dispose();
        return new WeakReference(node);
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static byte[] MakeBytesDroppingGraph(LifetimeGroup group) {
        var graph = new LifetimeGraph(group);
        return graph.Bytes();
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static Tuple<LifetimeNode, LifetimeNode> MakeNodesDroppingGraph(LifetimeGroup group) {
        var graph = new LifetimeGraph(group);
        return Tuple.Create(graph.NodeRef(), graph.NodePtr());
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static void AbandonContract() {
        var group = new LifetimeGroup();
        var contract = group.CreateContract();
        Console.WriteLine($"[cs] abandon: refs={group.References()} use={contract.Use()}");
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static int KeepGroupsDroppingProxies(LifetimeGraph graph) {
        int failures = 0;
        var first = new LifetimeGroup();
        var second = new LifetimeGroup();
        var third = new LifetimeGroup();
        var fourth = new LifetimeGroup();
        graph.KeepObject(first);
        graph.KeepRef(second);
        graph.KeepIn(third);
        graph.KeepFrom(fourth);

        if (first.References() != 2 || second.References() != 2 || third.References() != 2 || fourth.References() != 2) {
            ++failures;
        }

        first.Dispose();
        second.Dispose();
        third.Dispose();
        fourth.Dispose();
        return failures;
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static void KeepPeersDroppingProxies(LifetimeGraph graph, LifetimeGroup group) {
        graph.PeerObject(new LifetimeGraph(group));
        graph.PeerRef(new LifetimeGraph(group));
        graph.PeerIn(new LifetimeGraph(group));
        graph.PeerFrom(new LifetimeGraph(group));
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static LifetimeInHolder MakeInHolderDroppingGroup() {
        var group = new LifetimeGroup();
        return new LifetimeInHolder(group);
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static LifetimeFromHolder MakeFromHolderDroppingGraph(LifetimeGroup group) {
        var graph = new LifetimeGraph(group);
        return new LifetimeFromHolder(graph);
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static void KeepDistinctGroups(LifetimeGraph graph, int count) {
        for (int index = 0; index < count; index++) {
            var group = new LifetimeGroup();
            graph.KeepObject(group);
        }
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static void PeerDistinctGraphs(LifetimeGraph graph, LifetimeGroup owner, int count) {
        for (int index = 0; index < count; index++) {
            var other = new LifetimeGraph(owner);
            graph.PeerObject(other);
        }
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static LifetimeItem TakeItemValue() {
        return Fixture.MakeLifetimeItemOperation().Value();
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static LifetimeFailure TakeOperationError() {
        return Fixture.MakeLifetimeItemOperation().Error();
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static (OwnedInner, IntVector, string, OwnedFixed) OwnedFieldCopies() {
        var outer = new OwnedOuter();
        return (outer.Inner, outer.Items, outer.Name, outer.Pinned);
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static (OwnedInner, IntVector) OwnedResultCopies() {
        var store = new OwnedStore();
        return (store.Item(), store.Values());
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static (OwnedCounted, OwnedCounted) OwnedRetainedResults() {
        var holder = new OwnedHolder();
        return (holder.Get(), holder.Refer());
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static WeakReference UnregisteredHostListener() {
        return new WeakReference(new HostMine());
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static WeakReference RegisterHostListener(HostRegistry registry) {
        var listener = new HostMine();
        registry.Add(listener);
        return new WeakReference(listener);
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static void KeepNewGroup(LifetimeBase target) {
        target.Keep(new LifetimeGroup());
    }

    private static int CallPointer(Func<int> call, out int result, out Exception raised) {
        int before = Fixture.EnteredCount();
        result = -1;
        raised = null;

        try {
            result = call();
        } catch (Exception error) {
            raised = error;
        }

        return Fixture.EnteredCount() - before;
    }

    private static bool RejectsNull(Func<int> call) {
        int entered = CallPointer(call, out int result, out Exception raised);

        if (raised == null) {
            return false;
        }

        return entered == 0 && raised is NullReferenceException && raised.Message.Contains("NULL pointer");
    }

    private static bool ReturnsOne(Func<int> call) {
        int entered = CallPointer(call, out int result, out Exception raised);
        return entered == 1 && raised == null && result == 1;
    }

    private static bool ReturnsZero(Func<int> call) {
        int entered = CallPointer(call, out int result, out Exception raised);
        return entered == 1 && raised == null && result == 0;
    }

    private static int RunPointers() {
        int failures = 0;
        var taker = new Taker();
        var target = new Foo();

        if (!RejectsNull(() => Fixture.PlainTake(null))) {
            ++failures;
        }

        if (!ReturnsOne(() => Fixture.NullableTake(null))) {
            ++failures;
        }

        if (!RejectsNull(() => Fixture.ConstTake(null))) {
            ++failures;
        }

        if (!ReturnsOne(() => Fixture.VoidTake(null))) {
            ++failures;
        }

        if (!RejectsNull(() => taker.Take(null))) {
            ++failures;
        }

        if (!ReturnsOne(() => taker.TakeTwo(target, null))) {
            ++failures;
        }

        if (!RejectsNull(() => taker.TakeTwo(null, target))) {
            ++failures;
        }

        if (!ReturnsZero(() => Fixture.PlainTake(target))) {
            ++failures;
        }

        taker.Dispose();
        target.Dispose();
        Console.WriteLine($"[cs] pointer failures={failures}");
        return failures;
    }

    private static int RunDirectors() {
        int failures = 0;
        int before = Fixture.NativeReturnedCount();

        using (var listener = new ThrowingListener()) {
            try {
                Fixture.Fire(listener);
                ++failures;
            } catch (InvalidOperationException error) {
                if (!error.Message.Contains("director fired marker")) {
                    ++failures;
                }
            }

            try {
                Fixture.FireCompute(listener, 3);
                ++failures;
            } catch (ArgumentException error) {
                if (!error.Message.Contains("director compute marker")) {
                    ++failures;
                }
            }

            try {
                Fixture.FireMake(listener);
                ++failures;
            } catch (FormatException error) {
                if (!error.Message.Contains("director make marker")) {
                    ++failures;
                }
            }
        }

        if (Fixture.NativeReturnedCount() - before != 3) {
            ++failures;
        }

        Console.WriteLine($"[cs] director failures={failures}");
        return failures;
    }

    private static int RunCallbackFailures() {
        int failures = 0;
        TextWriter originalError = Console.Error;

        using (var diagnostics = new StringWriter())
        using (var item = new SwigComparison(1)) {
            try {
                Console.SetError(diagnostics);

                try {
                    item.AcceptMixedCallbacks(new ThrowingProbe().Complete, () => { });
                    ++failures;
                } catch (InvalidOperationException error) {
                    if (!error.Message.Contains("bool callback marker")) {
                        ++failures;
                    }
                }

                try {
                    item.AcceptTwoTasks(new ThrowingProbe().Run, () => { });
                    ++failures;
                } catch (InvalidOperationException error) {
                    if (!error.Message.Contains("task callback marker")) {
                        ++failures;
                    }
                }
            } finally {
                Console.SetError(originalError);
            }

            string output = diagnostics.ToString();

            if (!output.Contains("System.InvalidOperationException: bool callback marker") ||
                !output.Contains("System.InvalidOperationException: task callback marker")) {
                ++failures;
            }
        }

        Console.WriteLine($"[cs] callback failures={failures}");
        return failures;
    }

    private static int RunLifetime() {
        int failures = 0;

        Console.WriteLine("[cs] case 1: lifetime return this, refcounted receiver");
        var group = new LifetimeGroup();
        var contract = group.CreateContract();

        if (group.References() != 2) {
            ++failures;
        }

        group.Dispose();
        CollectLifetime("disposed group proxy");
        int value = contract.Use();

        if (value != 42) {
            ++failures;
        }

        contract.Dispose();
        CollectLifetime("disposed contract");

        if (LifetimeGroup.LiveGroups() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 2: lifetime this parameter, refcounted argument");
        var group2 = new LifetimeGroup();
        var graph = new LifetimeGraph(group2);

        if (group2.References() != 2) {
            ++failures;
        }

        group2.Dispose();
        CollectLifetime("disposed group proxy");
        value = graph.Use();

        if (value != 42) {
            ++failures;
        }

        graph.Dispose();
        CollectLifetime("disposed graph");

        if (LifetimeGroup.LiveGroups() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 3: lifetime return this, non-refcounted receiver, held as a plain reference");
        var group3 = new LifetimeGroup();
        var node = MakeNodeDroppingGraph(group3);
        CollectLifetime("dropped graph proxy");
        value = node.Use();

        if (value != 42 || LifetimeGraph.LiveGraphs() != 1) {
            ++failures;
        }

        node.Dispose();
        node = null;
        CollectLifetime("disposed node, graph now collectable");
        group3.Dispose();
        CollectLifetime("disposed group3");

        if (LifetimeGroup.LiveGroups() != 0 || LifetimeGraph.LiveGraphs() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 4: both proxies abandoned, finalizers only");
        AbandonContract();
        CollectLifetime("after finalizers");

        if (LifetimeGroup.LiveGroups() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 5: Dispose of a dependent leaves its non-refcounted receiver alive");
        var group5 = new LifetimeGroup();
        var graph5 = new LifetimeGraph(group5);
        var node5 = graph5.AddNode();
        node5.Dispose();

        if (LifetimeGraph.LiveGraphs() != 1 || graph5.Use() != 42) {
            ++failures;
        }

        graph5.Dispose();

        if (LifetimeGraph.LiveGraphs() != 0) {
            ++failures;
        }

        group5.Dispose();
        CollectLifetime("case 5 end");

        if (LifetimeGroup.LiveGroups() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 5b: explicit owner Dispose waits for borrowed results");
        var group5b = new LifetimeGroup();
        var graph5b = new LifetimeGraph(group5b);
        var node5b = graph5b.NodePtr();
        var otherNode5b = graph5b.AddNode();
        graph5b.Dispose();

        if (LifetimeGraph.LiveGraphs() != 1 || node5b.Use() != 42 || otherNode5b.Use() != 42) {
            ++failures;
        }

        node5b.Dispose();

        if (LifetimeGraph.LiveGraphs() != 1 || otherNode5b.Use() != 42) {
            ++failures;
        }

        otherNode5b.Dispose();

        if (LifetimeGraph.LiveGraphs() != 0) {
            ++failures;
        }

        var derivedGraph5b = new LifetimeDerivedGraph(group5b);
        var inheritedNode5b = derivedGraph5b.AddNode();
        derivedGraph5b.Dispose();

        if (LifetimeGraph.LiveGraphs() != 1 || inheritedNode5b.Use() != 42) {
            ++failures;
        }

        inheritedNode5b.Dispose();

        if (LifetimeGraph.LiveGraphs() != 0) {
            ++failures;
        }

        var abandoned5b = DropNodeAfterDisposingGraph(group5b);
        CollectLifetime("finalized borrowed result after explicit owner Dispose");

        if (abandoned5b.IsAlive || LifetimeGraph.LiveGraphs() != 0) {
            ++failures;
        }

        group5b.Dispose();

        if (LifetimeGroup.LiveGroups() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 6: lifetime this parameter on a method, refcounted argument");
        var host6 = new LifetimeGroup();
        var graph6 = new LifetimeGraph(host6);
        var other6 = new LifetimeGroup();
        graph6.Attach(other6);

        if (other6.References() != 2) {
            ++failures;
        }

        other6.Dispose();
        CollectLifetime("disposed other proxy");
        value = graph6.UseAttached();

        if (value != 42) {
            ++failures;
        }

        graph6.Dispose();
        host6.Dispose();
        CollectLifetime("disposed graph6 and host6");

        if (LifetimeGroup.LiveGroups() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 7: span result of a non-refcounted receiver is a copy and holds nothing");
        var group7 = new LifetimeGroup();
        byte[] copied = MakeBytesDroppingGraph(group7);
        CollectLifetime("dropped graph proxy");

        if (copied.Length != 4 || copied[3] != 4 || LifetimeGraph.LiveGraphs() != 0) {
            ++failures;
        }

        group7.Dispose();
        CollectLifetime("disposed group7");

        if (LifetimeGraph.LiveGraphs() != 0 || LifetimeGroup.LiveGroups() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 8: reference and pointer results of a non-refcounted receiver, held as a plain reference");
        var group8 = new LifetimeGroup();
        var nodes8 = MakeNodesDroppingGraph(group8);
        CollectLifetime("dropped graph proxy");
        int byReference = nodes8.Item1.Use();
        int byPointer = nodes8.Item2.Use();

        if (byReference != 42 || byPointer != 42) {
            ++failures;
        }

        nodes8.Item1.Dispose();
        nodes8.Item2.Dispose();
        nodes8 = null;
        CollectLifetime("disposed node proxies");
        group8.Dispose();
        CollectLifetime("disposed group8");

        if (LifetimeGraph.LiveGraphs() != 0 || LifetimeGroup.LiveGroups() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 9: keyword-named kept parameters, refcounted kept record");
        var host9 = new LifetimeGroup();
        var graph9 = new LifetimeGraph(host9);
        failures += KeepGroupsDroppingProxies(graph9);
        CollectLifetime("disposed kept group proxies");

        if (graph9.UseKept() != 168 || LifetimeGroup.LiveGroups() != 5) {
            ++failures;
        }

        graph9.Dispose();
        host9.Dispose();
        CollectLifetime("disposed graph9 and host9");

        if (LifetimeGroup.LiveGroups() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 10: keyword-named kept parameters, non-refcounted kept record");
        var group10 = new LifetimeGroup();
        var graph10 = new LifetimeGraph(group10);
        KeepPeersDroppingProxies(graph10, group10);
        CollectLifetime("dropped peer proxies");

        if (graph10.UsePeers() != 168 || LifetimeGraph.LiveGraphs() != 5) {
            ++failures;
        }

        graph10.Dispose();
        graph10 = null;
        group10.Dispose();
        CollectLifetime("disposed graph10 and group10");

        if (LifetimeGraph.LiveGraphs() != 0 || LifetimeGroup.LiveGroups() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 11: keyword-named kept constructor parameters, refcounted and non-refcounted");
        var inHolder = MakeInHolderDroppingGroup();
        CollectLifetime("dropped in group proxy");

        if (inHolder.Use() != 42 || LifetimeGroup.LiveGroups() != 1) {
            ++failures;
        }

        inHolder.Dispose();
        CollectLifetime("disposed in holder");

        if (LifetimeGroup.LiveGroups() != 0) {
            ++failures;
        }

        var group11 = new LifetimeGroup();
        var fromHolder = MakeFromHolderDroppingGraph(group11);
        CollectLifetime("dropped from graph proxy");

        if (fromHolder.Use() != 42 || LifetimeGraph.LiveGraphs() != 1) {
            ++failures;
        }

        fromHolder.Dispose();
        group11.Dispose();
        CollectLifetime("disposed from holder and group11");

        if (LifetimeGraph.LiveGraphs() != 0 || LifetimeGroup.LiveGroups() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 12: one thousand keeps of one group and of distinct groups");
        var owner12 = new LifetimeGroup();
        var graph12 = new LifetimeGraph(owner12);
        var same12 = new LifetimeGroup();

        for (int index = 0; index < 1000; index++) {
            graph12.KeepObject(same12);
        }

        CollectLifetime("kept one group 1000 times");

        if (same12.References() != 2 || LifetimeGroup.LiveGroups() != 2 || graph12.swigKept.Count != 2) {
            ++failures;
        }

        same12.Dispose();
        CollectLifetime("disposed same12 proxy");

        if (LifetimeGroup.LiveGroups() != 2) {
            ++failures;
        }

        graph12.Dispose();
        CollectLifetime("disposed graph12");

        if (LifetimeGroup.LiveGroups() != 1) {
            ++failures;
        }

        graph12 = new LifetimeGraph(owner12);
        KeepDistinctGroups(graph12, 1000);
        CollectLifetime("kept 1000 distinct groups");

        if (LifetimeGroup.LiveGroups() != 1001) {
            ++failures;
        }

        graph12.Dispose();
        CollectLifetime("disposed graph12 with distinct groups");

        if (LifetimeGroup.LiveGroups() != 1) {
            ++failures;
        }

        Console.WriteLine("[cs] case 13: one thousand held peers, same and distinct");
        graph12 = new LifetimeGraph(owner12);
        var peer12 = new LifetimeGraph(owner12);

        for (int index = 0; index < 1000; index++) {
            graph12.PeerObject(peer12);
        }

        if (graph12.swigHeld.Count != 1) {
            ++failures;
        }

        PeerDistinctGraphs(graph12, owner12, 1000);
        CollectLifetime("peered 1000 same and 1000 distinct graphs");

        if (LifetimeGraph.LiveGraphs() != 1002 || graph12.swigHeld.Count != 1001) {
            ++failures;
        }

        graph12.Dispose();
        peer12.Dispose();
        CollectLifetime("disposed graph12 and peer12");

        if (LifetimeGraph.LiveGraphs() != 0) {
            ++failures;
        }

        owner12.Dispose();
        CollectLifetime("disposed owner12");

        if (LifetimeGroup.LiveGroups() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 14: class template const results are copied out");
        LifetimeItem item14 = TakeItemValue();
        CollectLifetime("took item value");

        if (Fixture.LiveOperationStates() != 0 || item14.Code != 11) {
            ++failures;
        }

        LifetimeFailure failure14 = TakeOperationError();
        CollectLifetime("took operation error");

        if (Fixture.LiveOperationStates() != 0 || failure14.Code != 3) {
            ++failures;
        }

        ulong count14 = Fixture.MakeLifetimeCountOperation().Value();
        CollectLifetime("took count value");

        if (count14 != ulong.MaxValue || Fixture.LiveOperationStates() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 15: record, vector and read-only fields are owned copies");
        var (inner15, items15, name15, pinned15) = OwnedFieldCopies();
        CollectLifetime("dropped outer");

        if (OwnedOuter.LiveOuters() != 0 || inner15.Value != 7 || items15.Count != 3 || items15[0] != 1 ||
            name15 != "outer" || pinned15.Read() != 3) {
            ++failures;
        }

        using (var outer15 = new OwnedOuter()) {
            var copy15 = outer15.Inner;
            copy15.Value = 55;

            if (outer15.Inner.Value != 7) {
                ++failures;
            }

            var replacement15 = new OwnedInner();
            replacement15.Value = 77;
            outer15.Inner = replacement15;

            if (outer15.Inner.Value != 77) {
                ++failures;
            }

            if (typeof(OwnedOuter).GetProperty("Pinned").CanWrite) {
                ++failures;
            }
        }

        Console.WriteLine("[cs] case 16: const reference results are copied out");
        var (item16, values16) = OwnedResultCopies();
        CollectLifetime("dropped store");

        if (OwnedStore.LiveStores() != 0 || item16.Value != 5 || values16.Count != 3 || values16[0] != 1) {
            ++failures;
        }

        using (var store16 = new OwnedStore()) {
            var mutated16 = store16.Item();
            mutated16.Value = 99;

            if (store16.ItemValue() != 5) {
                ++failures;
            }
        }

        Console.WriteLine("[cs] case 17: reference-counted results are retained by the host proxy");
        var (counted17, countedRef17) = OwnedRetainedResults();
        CollectLifetime("dropped holder");

        if (OwnedCounted.Live() != 1 || counted17.References() != 2 ||
            counted17.Value() != 42 || countedRef17.Value() != 42) {
            ++failures;
        }

        counted17.Dispose();

        if (OwnedCounted.Live() != 1 || countedRef17.References() != 1) {
            ++failures;
        }

        countedRef17.Dispose();

        if (OwnedCounted.Live() != 0) {
            ++failures;
        }

        var box17 = Fixture.MakeOwnedCountedBox();
        var boxed17 = box17.Get();

        if (OwnedCounted.Live() != 1 || boxed17.References() != 2) {
            ++failures;
        }

        box17.Dispose();

        if (OwnedCounted.Live() != 1 || boxed17.References() != 1) {
            ++failures;
        }

        boxed17.Dispose();

        if (OwnedCounted.Live() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 18: a counted director remains rooted while registered natively");
        var registry18 = new HostRegistry();
        var listener18 = RegisterHostListener(registry18);
        CollectLifetime("registered director, caller dropped it");

        if (!listener18.IsAlive || HostRegistry.LiveListeners() != 1 || registry18.Fire() != 42) {
            ++failures;
        }

        var replacement18 = RegisterHostListener(registry18);
        CollectLifetime("replaced director, caller dropped it");

        if (listener18.IsAlive || !replacement18.IsAlive || HostRegistry.LiveListeners() != 1 ||
            registry18.Fire() != 42) {
            ++failures;
        }

        registry18.Clear();
        CollectLifetime("registry cleared its director hold");

        if (replacement18.IsAlive || HostRegistry.LiveListeners() != 0) {
            ++failures;
        }

        registry18.Dispose();

        var loose18 = UnregisteredHostListener();
        CollectLifetime("dropped unregistered director");

        if (loose18.IsAlive || HostRegistry.LiveListeners() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 19: an override inherits its base lifetime edge");
        var base19 = new LifetimeBase();
        KeepNewGroup(base19);
        CollectLifetime("kept on base");

        if (LifetimeGroup.LiveGroups() != 1 || base19.UseKept() != 42) {
            ++failures;
        }

        var derived19 = new LifetimeDerived();
        KeepNewGroup(derived19);
        CollectLifetime("kept on derived");

        if (LifetimeGroup.LiveGroups() != 2 || derived19.UseKept() != 42) {
            ++failures;
        }

        base19.Dispose();
        derived19.Dispose();
        CollectLifetime("disposed base and derived");

        if (LifetimeGroup.LiveGroups() != 0) {
            ++failures;
        }

        Console.WriteLine("[cs] case 20: exceptions thrown by by-value copies reach the caller");
        Fixture.ArmCopyBomb(true, false);

        try {
            Fixture.MakeCopyBomb();
            ++failures;
        } catch (ApplicationException error) {
            if (!error.Message.Contains("copy constructor threw")) {
                ++failures;
            }
        }

        Fixture.ArmCopyBomb(false, false);
        var bomb20 = new CopyBomb();
        Fixture.ArmCopyBomb(false, true);

        try {
            Fixture.TakeCopyBomb(bomb20);
            ++failures;
        } catch (ApplicationException error) {
            if (!error.Message.Contains("copy assignment threw")) {
                ++failures;
            }
        }

        Fixture.ArmCopyBomb(false, false);

        if (Fixture.TakeCopyBomb(bomb20) != 7) {
            ++failures;
        }

        Console.WriteLine($"[cs] lifetime failures={failures}");
        return failures;
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static (FixtureInner2Array, Int4Array) ArrayCopies() {
        var holder = new ArrayHolder();
        return (holder.Inners, holder.Values);
    }

    private static bool Rejects(Action call) {
        try {
            call();
        } catch (Exception) {
            return true;
        }

        return false;
    }

    private static int RunCrossing() {
        int failures = 0;

        Console.WriteLine("[cs] case 21: unnamed and named shared-class parameters, null rejected");
        var session = Fixture.OpenSession();

        if (Fixture.ATouch(session) != 17 || Fixture.BTouch(session) != 18) {
            ++failures;
        }

        if (!Rejects(() => Fixture.ATouch(null))) {
            ++failures;
        }

        Console.WriteLine("[cs] case 22: array fields are owned copies");
        var (inners, values) = ArrayCopies();
        Collect();

        if (Fixture.LiveArrayHolders() != 0 || inners[1].X != 2 || values[3] != 30) {
            ++failures;
        }

        using (var holder = new ArrayHolder()) {
            var copy = holder.Values;
            copy[1] = 99;

            if (holder.Values[1] != 10) {
                ++failures;
            }

            holder.Values = copy;

            if (holder.Values[1] != 99) {
                ++failures;
            }

            if (holder.Colors[0] != Color.Red || holder.Colors[1] != Color.Green) {
                ++failures;
            }

            if (typeof(ArrayHolder).GetProperty("Fixed").CanWrite || holder.Fixed[1] != 6) {
                ++failures;
            }
        }

        Console.WriteLine("[cs] case 23: abstract shared pointees bind, other surfaces stay omitted");
        var stream = Fixture.MakeStreamOp();

        if (stream.Status() != 7 || typeof(StreamOp).GetMethod("Value") == null || Fixture.MakeIntOp().Value() != 42) {
            ++failures;
        }

        if (Fixture.CstrLen("abc") != 3 || Fixture.CstrLenNullable(null) != -1) {
            ++failures;
        }

        if (!Rejects(() => Fixture.CstrLen(null))) {
            ++failures;
        }

        Console.WriteLine("[cs] case 24: renamed names reach each host");
        var bag = new Bag();
        using var widget = new Widget();
        widget.widget = 12;

        if (widget.widget != 12) {
            ++failures;
        }

        if (bag.Params.Count != 0 || bag.Event.X != 0 || bag.From.Count != 0 || bag.Lock != 2 || bag.Id != 9 ||
            bag.Property() != 11) {
            ++failures;
        }

        if (Fixture.Lock(1) != 2 || Fixture.Property(4) != 8 || new event_().Code != 4) {
            ++failures;
        }

        if (Fixture.UseChecked(checked_.yes) != 1) {
            ++failures;
        }

        Console.WriteLine("[cs] case 25: overloads reach the kept function, defaults call with fewer arguments");
        var item = new Item();
        item.X = 5;

        if (Fixture.Take(item) != 2005 || new Box().Size() != 5) {
            ++failures;
        }

        if (Fixture.WithDefault() != 31 || Fixture.WithDefault(2) != 21 ||
            Fixture.WithDefault(2, "abcd") != 24 || Fixture.Scaled(3) != 12 ||
            Fixture.Scaled(3, 2) != 6) {
            ++failures;
        }

        Console.WriteLine("[cs] case 26: time points cross as nanoseconds");
        var stamp = Fixture.MakeStamp();
        long created = stamp.Created;

        if (!stamp.Modified.HasValue || stamp.Modified.Value != 1000000000000L || stamp.NextDue.HasValue) {
            ++failures;
        }

        if (created != 7000000000L || Fixture.SecondsOf(created) != 7 ||
            Fixture.SecondsOf(Fixture.EpochPlus(12)) != 12) {
            ++failures;
        }

        stamp.Created = 5L * 1000000000L;

        if (Fixture.SecondsOf(stamp.Created) != 5) {
            ++failures;
        }

        stamp.Modified = 3L * 1000000000L;

        if (stamp.Modified.Value != 3000000000L || Fixture.SteadyNow() <= 0) {
            ++failures;
        }

        stamp.Modified = null;

        if (stamp.Modified.HasValue) {
            ++failures;
        }

        if (Fixture.EarliestTime() != long.MinValue || Fixture.LatestTime() != long.MaxValue) {
            ++failures;
        }

        Console.WriteLine($"[cs] crossing failures={failures}");
        return failures;
    }

    private static int Main() {
        int[] widths = { (int)TestSmall.Low, (int)TestSmall.High, (int)TestMedium.High };

        if (widths[0] != -128 || widths[1] != 127 || widths[2] != 65535) {
            return 7;
        }

        using (var item = new SwigComparison(7)) {
            if (item.Value != 7) {
                return 1;
            }

            item.Value = 12;

            if (item.Add(3) != 15 || item.Add(3.5) != 115) {
                return 2;
            }

            if (item.WithDefault(5) != 17 || item.VirtualValue() != 41) {
                return 6;
            }

            if (typeof(SwigComparison).GetMethod("Hidden") != null) {
                return 3;
            }

            if (typeof(SwigComparison).GetMethod("Derived") != null) {
                return 17;
            }

            try {
                item.Fail();
                return 4;
            } catch (ApplicationException error) {
                if (!error.Message.Contains("fixture failure")) {
                    return 5;
                }
            }

            var declined = Schedule(item, false);
            Collect();

            if (declined.IsAlive || item.ScheduleCallback(null, 0)) {
                return 7;
            }

            if (!item.ScheduleCallback(null, 1)) {
                return 8;
            }

            var retained = Schedule(item, true);
            Collect();

            if (!retained.IsAlive) {
                return 9;
            }

            item.FireCallbackJoined();
            Collect();

            if (CallbackProbe.Calls != 1 || retained.IsAlive) {
                return 10;
            }

            retained = Schedule(item, true);
            item.FireCallbackTwice();
            Collect();

            if (CallbackProbe.Calls != 2 || CallbackProbe.FalseCalls != 1 || retained.IsAlive) {
                return 11;
            }

            TextWriter originalError = Console.Error;

            using (var diagnostics = new StringWriter()) {
                try {
                    Console.SetError(diagnostics);
                    var throwingBool = ScheduleThrowing(item, false);
                    item.FireCallbackJoined();
                    var throwingTask = ScheduleThrowing(item, true);
                    item.FireTaskJoined();
                    Collect();
                    string output = diagnostics.ToString();

                    if (throwingBool.IsAlive || throwingTask.IsAlive ||
                        !output.Contains("System.InvalidOperationException: bool callback marker") ||
                        !output.Contains("System.InvalidOperationException: task callback marker") ||
                        !output.Contains("ThrowingProbe")) {
                        return 12;
                    }
                } finally {
                    Console.SetError(originalError);
                }
            }

            var rejectedTask = RejectSecondCallback(item, false);
            var rejectedBool = RejectSecondCallback(item, true);
            Collect();

            if (rejectedTask.IsAlive || rejectedBool.IsAlive) {
                return 15;
            }
        }

        WeakReference abandoned;

        using (var owner = new SwigComparison(2)) {
            abandoned = Schedule(owner, true);
            Collect();

            if (!abandoned.IsAlive) {
                return 13;
            }
        }

        Collect();

        if (abandoned.IsAlive) {
            return 14;
        }

        if (RunPointers() != 0) {
            return 18;
        }

        if (RunDirectors() != 0) {
            return 19;
        }

        if (RunCallbackFailures() != 0) {
            return 20;
        }

        if (RunLifetime() != 0) {
            return 16;
        }

        if (RunCrossing() != 0) {
            return 21;
        }

        return 0;
    }
}
