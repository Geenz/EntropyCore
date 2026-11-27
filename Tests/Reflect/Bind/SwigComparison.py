import fixture as bindings
import gc
import sys
import threading
import weakref

assert bindings.TestSmall_Low == -128
assert bindings.TestSmall_High == 127
assert bindings.TestMedium_High == 65535

try:
    bindings.SwigComparison(-1)
except RuntimeError as error:
    assert "fixture constructor failure" in str(error)
else:
    raise AssertionError("native constructor exception was not transferred")

item = bindings.SwigComparison(7)
assert item.value == 7
item.value = 12
assert item.add(3) == 15
assert item.add(3.5) == 115
assert item.withDefault(5) == 17
assert item.virtualValue() == 41
assert not hasattr(bindings.SwigComparison, "derived")
assert not hasattr(item, "hidden")
for method in (item.fail, item.failVoid):
    try:
        method()
    except RuntimeError as error:
        assert "fixture failure" in str(error)
    else:
        raise AssertionError("native exception was not transferred")
del method

events = []

class Callback:
    def __call__(self, value):
        events.append(("call", value))

    def __del__(self):
        events.append(("release",))

callback = Callback()
reference = weakref.ref(callback)
assert item.scheduleCallback(callback, 1)
del callback
assert reference() is not None
item.fireCallback()
assert events == [("call", True), ("release",)] and reference() is None

callback = Callback()
reference = weakref.ref(callback)
assert not item.scheduleCallback(callback, 0)
del callback
assert reference() is None

callback = Callback()
reference = weakref.ref(callback)
try:
    item.scheduleCallback(callback, object())
except TypeError:
    pass
else:
    raise AssertionError("expected conversion failure")
del callback
gc.collect()
assert reference() is None

signal = threading.Event()
def threaded(value):
    assert value is True
    signal.set()

assert item.scheduleCallback(threaded, 1)
item.fireCallbackThread()
assert signal.wait(5)

joined = []
assert item.scheduleCallback(lambda value: joined.append(value), 1)
item.fireCallbackJoined()
assert joined == [True]

unraisable = []
previous_hook = sys.unraisablehook
try:
    sys.unraisablehook = lambda error: unraisable.append(error.exc_value)

    def failing(value):
        raise RuntimeError("callback failure")

    assert item.scheduleCallback(failing, 1)
    item.fireCallback()
    assert len(unraisable) == 1 and str(unraisable[0]) == "callback failure"
finally:
    sys.unraisablehook = previous_hook

unraisable.clear()
callback = Callback()
reference = weakref.ref(callback)
assert item.scheduleCallback(callback, 1)
del callback
assert reference() is not None
del item
gc.collect()
assert reference() is None


def call_pointer(call):
    before = bindings.enteredCount()
    result = None
    raised = None

    try:
        result = call()
    except BaseException as error:
        raised = error

    return result, raised, bindings.enteredCount() - before


def assert_rejects_null(call):
    result, raised, entered = call_pointer(call)
    assert entered == 0 and isinstance(raised, TypeError) and "NULL pointer" in str(raised)


def assert_returns(call, expected):
    result, raised, entered = call_pointer(call)
    assert entered == 1 and raised is None and result == expected


taker = bindings.Taker()
target = bindings.Foo()
assert_rejects_null(lambda: bindings.plainTake(None))
assert_returns(lambda: bindings.nullableTake(None), 1)
assert_rejects_null(lambda: bindings.constTake(None))
assert_returns(lambda: bindings.voidTake(None), 1)
assert_rejects_null(lambda: taker.take(None))
assert_returns(lambda: taker.takeTwo(target, None), 1)
assert_rejects_null(lambda: taker.takeTwo(None, target))
assert_returns(lambda: bindings.plainTake(target), 0)
del taker
del target


class Raiser(bindings.Listener):
    def __init__(self):
        super().__init__()

    def fired(self):
        raise ValueError("director fired marker")

    def compute(self, value):
        raise KeyError("director compute marker")

    def make(self):
        raise TypeError("director make marker")


raiser = Raiser()
returned_before = bindings.nativeReturnedCount()
director_calls = (
    (lambda: bindings.fire(raiser), ValueError, "director fired marker"),
    (lambda: bindings.fireCompute(raiser, 3), KeyError, "director compute marker"),
    (lambda: bindings.fireMake(raiser), TypeError, "director make marker"),
)

for director_call, director_class, director_marker in director_calls:
    try:
        director_call()
    except Exception as error:
        assert type(error) is director_class and director_marker in str(error)
    else:
        raise AssertionError("director exception was not transferred")

assert bindings.nativeReturnedCount() == returned_before
del director_calls
del director_call
del raiser


def collect_lifetime(label):
    gc.collect()
    print(f"[py] {label}: liveGroups={bindings.LifetimeGroup.liveGroups()} "
          f"liveGraphs={bindings.LifetimeGraph.liveGraphs()}", flush=True)


def make_node_dropping_graph(group):
    graph = bindings.LifetimeGraph(group)
    return graph.addNode()


def keep_groups_dropping_proxies(graph):
    groups = [bindings.LifetimeGroup() for _ in range(4)]
    graph.keepObject(groups[0])
    graph.keepRef(groups[1])
    graph.keepIn(groups[2])
    graph.keepFrom(groups[3])
    return [group.references() for group in groups]


def keep_peers_dropping_proxies(graph, group):
    graph.peerObject(bindings.LifetimeGraph(group))
    graph.peerRef(bindings.LifetimeGraph(group))
    graph.peerIn(bindings.LifetimeGraph(group))
    graph.peerFrom(bindings.LifetimeGraph(group))


def make_in_holder_dropping_group():
    return bindings.LifetimeInHolder(bindings.LifetimeGroup())


def make_from_holder_dropping_graph(group):
    return bindings.LifetimeFromHolder(bindings.LifetimeGraph(group))


failures = 0

print("[py] case 1: lifetime return this, refcounted receiver", flush=True)
group = bindings.LifetimeGroup()
contract = group.createContract()
if group.references() != 1:
    failures += 1
del group
collect_lifetime("dropped group proxy")
if contract.use() != 42 or bindings.LifetimeGroup.liveGroups() != 1:
    failures += 1
del contract
collect_lifetime("dropped contract")
if bindings.LifetimeGroup.liveGroups() != 0:
    failures += 1

print("[py] case 2: lifetime this parameter, refcounted argument", flush=True)
group2 = bindings.LifetimeGroup()
graph = bindings.LifetimeGraph(group2)
if group2.references() != 2:
    failures += 1
del group2
collect_lifetime("dropped group proxy")
if graph.use() != 42:
    failures += 1
del graph
collect_lifetime("dropped graph")
if bindings.LifetimeGroup.liveGroups() != 0:
    failures += 1

print("[py] case 3: lifetime return this, non-refcounted receiver, host held", flush=True)
group3 = bindings.LifetimeGroup()
node = make_node_dropping_graph(group3)
collect_lifetime("dropped graph proxy")
if node.use() != 42:
    failures += 1
del node
collect_lifetime("dropped node")
del group3
collect_lifetime("dropped group3")
if bindings.LifetimeGroup.liveGroups() != 0 or bindings.LifetimeGraph.liveGraphs() != 0:
    failures += 1

print("[py] case 6: lifetime this parameter on a method, refcounted argument", flush=True)
host6 = bindings.LifetimeGroup()
graph6 = bindings.LifetimeGraph(host6)
other6 = bindings.LifetimeGroup()
graph6.attach(other6)
if other6.references() != 2:
    failures += 1
del other6
collect_lifetime("dropped other proxy")
if graph6.useAttached() != 42:
    failures += 1
del graph6
del host6
collect_lifetime("dropped graph6 and host6")
if bindings.LifetimeGroup.liveGroups() != 0:
    failures += 1

print("[py] case 7: span result is a copy that does not hold the receiver", flush=True)
group7 = bindings.LifetimeGroup()
graph7 = bindings.LifetimeGraph(group7)
bytes7 = graph7.bytes()
del graph7
collect_lifetime("dropped graph proxy")
if list(bytes7) != [1, 2, 3, 4] or bindings.LifetimeGraph.liveGraphs() != 0:
    failures += 1
del bytes7
del group7
collect_lifetime("dropped group7")
if bindings.LifetimeGraph.liveGraphs() != 0 or bindings.LifetimeGroup.liveGroups() != 0:
    failures += 1

print("[py] case 8: reference and pointer results of a non-refcounted receiver, host held", flush=True)
group8 = bindings.LifetimeGroup()
graph8 = bindings.LifetimeGraph(group8)
by_reference = graph8.nodeRef()
by_pointer = graph8.nodePtr()
del graph8
collect_lifetime("dropped graph proxy")
if (by_reference.use(), by_pointer.use()) != (42, 42) or bindings.LifetimeGraph.liveGraphs() != 1:
    failures += 1
del by_reference
del by_pointer
collect_lifetime("dropped node proxies")
del group8
collect_lifetime("dropped group8")
if bindings.LifetimeGraph.liveGraphs() != 0 or bindings.LifetimeGroup.liveGroups() != 0:
    failures += 1

print("[py] case 9: keyword-named kept parameters, refcounted kept record", flush=True)
host9 = bindings.LifetimeGroup()
graph9 = bindings.LifetimeGraph(host9)

if keep_groups_dropping_proxies(graph9) != [2, 2, 2, 2]:
    failures += 1

collect_lifetime("dropped kept group proxies")

if graph9.useKept() != 168 or bindings.LifetimeGroup.liveGroups() != 5:
    failures += 1

del graph9
del host9
collect_lifetime("dropped graph9 and host9")

if bindings.LifetimeGroup.liveGroups() != 0:
    failures += 1

print("[py] case 10: keyword-named kept parameters, host held kept record", flush=True)
group10 = bindings.LifetimeGroup()
graph10 = bindings.LifetimeGraph(group10)
keep_peers_dropping_proxies(graph10, group10)
collect_lifetime("dropped peer proxies")

if graph10.usePeers() != 168 or bindings.LifetimeGraph.liveGraphs() != 5:
    failures += 1

del graph10
del group10
collect_lifetime("dropped graph10 and group10")

if bindings.LifetimeGraph.liveGraphs() != 0 or bindings.LifetimeGroup.liveGroups() != 0:
    failures += 1

print("[py] case 11: keyword-named kept constructor parameters, refcounted and host held", flush=True)
in_holder = make_in_holder_dropping_group()
collect_lifetime("dropped in group proxy")

if in_holder.use() != 42 or bindings.LifetimeGroup.liveGroups() != 1:
    failures += 1

del in_holder
collect_lifetime("dropped in holder")

if bindings.LifetimeGroup.liveGroups() != 0:
    failures += 1

group11 = bindings.LifetimeGroup()
from_holder = make_from_holder_dropping_graph(group11)
collect_lifetime("dropped from graph proxy")

if from_holder.use() != 42 or bindings.LifetimeGraph.liveGraphs() != 1:
    failures += 1

del from_holder
del group11
collect_lifetime("dropped from holder and group11")

if bindings.LifetimeGraph.liveGraphs() != 0 or bindings.LifetimeGroup.liveGroups() != 0:
    failures += 1

print("[py] case 12: one thousand keeps of one group and of distinct groups", flush=True)
owner12 = bindings.LifetimeGroup()
graph12 = bindings.LifetimeGraph(owner12)
same12 = bindings.LifetimeGroup()

for _ in range(1000):
    graph12.keepObject(same12)

collect_lifetime("kept one group 1000 times")

if same12.references() != 2 or bindings.LifetimeGroup.liveGroups() != 2:
    failures += 1

del same12
collect_lifetime("dropped same12 proxy")

if bindings.LifetimeGroup.liveGroups() != 2:
    failures += 1

del graph12
collect_lifetime("dropped graph12")

if bindings.LifetimeGroup.liveGroups() != 1:
    failures += 1

graph12 = bindings.LifetimeGraph(owner12)

for _ in range(1000):
    group12 = bindings.LifetimeGroup()
    graph12.keepObject(group12)

del group12
collect_lifetime("kept 1000 distinct groups")

if bindings.LifetimeGroup.liveGroups() != 1001:
    failures += 1

del graph12
collect_lifetime("dropped graph12 with distinct groups")

if bindings.LifetimeGroup.liveGroups() != 1:
    failures += 1

print("[py] case 13: one thousand host held peers, same and distinct", flush=True)
graph12 = bindings.LifetimeGraph(owner12)
peer12 = bindings.LifetimeGraph(owner12)

for _ in range(1000):
    graph12.peerObject(peer12)

for _ in range(1000):
    other12 = bindings.LifetimeGraph(owner12)
    graph12.peerObject(other12)

del other12
collect_lifetime("peered 1000 same and 1000 distinct graphs")

if bindings.LifetimeGraph.liveGraphs() != 1002:
    failures += 1

del graph12
del peer12
collect_lifetime("dropped graph12 and peer12")

if bindings.LifetimeGraph.liveGraphs() != 0:
    failures += 1

del owner12
collect_lifetime("dropped owner12")

if bindings.LifetimeGroup.liveGroups() != 0:
    failures += 1

print("[py] case 14: class template const results are copied out", flush=True)
item14 = bindings.makeLifetimeItemOperation().value()
collect_lifetime("took item value")

if bindings.liveOperationStates() != 0 or item14.code != 11:
    failures += 1

failure14 = bindings.makeLifetimeItemOperation().error()
collect_lifetime("took operation error")

if bindings.liveOperationStates() != 0 or failure14.code != 3:
    failures += 1

count14 = bindings.makeLifetimeCountOperation().value()
collect_lifetime("took count value")

if count14 != 18446744073709551615 or bindings.liveOperationStates() != 0:
    failures += 1

print("[py] case 15: record, vector and read-only fields are owned copies", flush=True)


def field_copies():
    outer = bindings.OwnedOuter()
    return outer.inner, outer.items, outer.name, outer.pinned


inner15, items15, name15, pinned15 = field_copies()
collect_lifetime("dropped outer")

if (bindings.OwnedOuter.liveOuters() != 0 or inner15.value != 7 or list(items15) != [1, 2, 3] or
        name15 != "outer" or pinned15.read() != 3):
    failures += 1

outer15 = bindings.OwnedOuter()
copy15 = outer15.inner
copy15.value = 55

if outer15.inner.value != 7:
    failures += 1

replacement15 = bindings.OwnedInner()
replacement15.value = 77
outer15.inner = replacement15

if outer15.inner.value != 77:
    failures += 1

try:
    outer15.pinned = pinned15
except AttributeError:
    pass
else:
    failures += 1

del outer15
collect_lifetime("dropped outer15")

print("[py] case 16: const reference results are copied out", flush=True)


def result_copies():
    store = bindings.OwnedStore()
    return store.item(), store.values()


item16, values16 = result_copies()
collect_lifetime("dropped store")

if bindings.OwnedStore.liveStores() != 0 or item16.value != 5 or list(values16) != [1, 2, 3]:
    failures += 1

store16 = bindings.OwnedStore()
mutated16 = store16.item()
mutated16.value = 99

if store16.itemValue() != 5:
    failures += 1

del store16
collect_lifetime("dropped store16")

print("[py] case 17: reference-counted results are retained by the host proxy", flush=True)


def retained_results():
    holder = bindings.OwnedHolder()
    return holder.get(), holder.refer()


counted17, counted_ref17 = retained_results()
collect_lifetime("dropped holder")

if (bindings.OwnedCounted.live() != 1 or counted17.references() != 2 or
        counted17.value() != 42 or counted_ref17.value() != 42):
    failures += 1

del counted17
collect_lifetime("dropped one retained proxy")

if bindings.OwnedCounted.live() != 1 or counted_ref17.references() != 1:
    failures += 1

del counted_ref17
collect_lifetime("dropped both retained proxies")

if bindings.OwnedCounted.live() != 0:
    failures += 1

box17 = bindings.makeOwnedCountedBox()
boxed17 = box17.get()

if bindings.OwnedCounted.live() != 1 or boxed17.references() != 2:
    failures += 1

del box17
collect_lifetime("dropped box")

if bindings.OwnedCounted.live() != 1 or boxed17.references() != 1:
    failures += 1

del boxed17
collect_lifetime("dropped boxed result")

if bindings.OwnedCounted.live() != 0:
    failures += 1

print("[py] case 18: a retained director keeps its host override alive", flush=True)


class Mine(bindings.HostListener):
    def __init__(self):
        super().__init__()

    def fired(self):
        return 42


def unregistered():
    return weakref.ref(Mine())


registry18 = bindings.HostRegistry()
mine18 = Mine()
weak18 = weakref.ref(mine18)
registry18.add(mine18)
del mine18
collect_lifetime("registered director proxy")

if weak18() is None or bindings.HostRegistry.liveListeners() != 1 or registry18.fire() != 42:
    failures += 1

replacement18 = Mine()
replacement_weak18 = weakref.ref(replacement18)
registry18.add(replacement18)
del replacement18
collect_lifetime("replaced director proxy")

if weak18() is not None or replacement_weak18() is None or \
        bindings.HostRegistry.liveListeners() != 1 or registry18.fire() != 42:
    failures += 1

registry18.clear()
collect_lifetime("native released the director")

if replacement_weak18() is not None or bindings.HostRegistry.liveListeners() != 0:
    failures += 1

del registry18
collect_lifetime("receiver released after clear")

if bindings.HostRegistry.liveListeners() != 0:
    failures += 1

loose18 = unregistered()
collect_lifetime("dropped unregistered director")

if loose18() is not None or bindings.HostRegistry.liveListeners() != 0:
    failures += 1

print("[py] case 19: an override inherits its base lifetime edge", flush=True)


def keep_on(target):
    target.keep(bindings.LifetimeGroup())


base19 = bindings.LifetimeBase()
keep_on(base19)
collect_lifetime("kept on base")

if bindings.LifetimeGroup.liveGroups() != 1 or base19.useKept() != 42:
    failures += 1

derived19 = bindings.LifetimeDerived()
keep_on(derived19)
collect_lifetime("kept on derived")

if bindings.LifetimeGroup.liveGroups() != 2 or derived19.useKept() != 42:
    failures += 1

del base19
del derived19
collect_lifetime("dropped base and derived")

if bindings.LifetimeGroup.liveGroups() != 0:
    failures += 1

print("[py] case 20: exceptions thrown by by-value copies reach the caller", flush=True)
bindings.armCopyBomb(True, False)

try:
    bindings.makeCopyBomb()
except RuntimeError as error:
    if "copy constructor threw" not in str(error):
        failures += 1
else:
    failures += 1

bindings.armCopyBomb(False, False)
bomb20 = bindings.CopyBomb()
bindings.armCopyBomb(False, True)

try:
    bindings.takeCopyBomb(bomb20)
except RuntimeError as error:
    if "copy assignment threw" not in str(error):
        failures += 1
else:
    failures += 1

bindings.armCopyBomb(False, False)

if bindings.takeCopyBomb(bomb20) != 7:
    failures += 1

print("[py] case 21: unnamed and named shared-class parameters, null rejected", flush=True)
session21 = bindings.openSession()

if bindings.aTouch(session21) != 17 or bindings.bTouch(session21) != 18:
    failures += 1

try:
    bindings.aTouch(None)
except TypeError:
    pass
else:
    failures += 1

print("[py] case 22: array fields are owned copies", flush=True)
holder22 = bindings.ArrayHolder()
inners22 = holder22.inners
values22 = holder22.values
colors22 = holder22.colors
fixed22 = holder22.fixed

if not (inners22.thisown and values22.thisown):
    failures += 1

if list(values22) != [0, 10, 20, 30] or list(fixed22) != [5, 6] or [int(color) for color in colors22] != [1, 2]:
    failures += 1

first22 = inners22[0]
first22.x = 41

if holder22.inners[0].x != 1:
    failures += 1

values22[1] = 99
holder22.values = values22

if list(holder22.values) != [0, 99, 20, 30]:
    failures += 1

del holder22
gc.collect()

if bindings.liveArrayHolders() != 0 or list(values22) != [0, 99, 20, 30] or inners22[1].x != 2:
    failures += 1

readonly22 = bindings.ArrayHolder()

try:
    readonly22.fixed = fixed22
except AttributeError:
    pass
else:
    failures += 1

del readonly22

print("[py] case 23: omitted and recorded surfaces", flush=True)
stream23 = bindings.makeStreamOp()

if stream23.status() != 7 or not hasattr(stream23, "value") or bindings.makeIntOp().value() != 42:
    failures += 1

widget23 = bindings.Widget()

if widget23.x != 3 or widget23.widget != 9 or hasattr(widget23, "count"):
    failures += 1

if bindings.cstrLen("abc") != 3 or bindings.cstrLenNullable(None) != -1:
    failures += 1

try:
    bindings.cstrLen(None)
except TypeError:
    pass
else:
    failures += 1

print("[py] case 24: renamed names reach each host", flush=True)
bag24 = bindings.Bag()

if (len(bag24.params), bag24.event.x, len(bag24._from), bag24.lock, bag24.id, bag24._property()) != (0, 0, 0, 2, 9, 11):
    failures += 1

if (bindings.lock(1), bindings._property(4), bindings.event().code) != (2, 8, 4):
    failures += 1

if bindings.useChecked(bindings.checked_yes) != 1:
    failures += 1

print("[py] case 25: overloads reach the kept function, defaults call with fewer arguments", flush=True)
item25 = bindings.Item()
item25.x = 5

if bindings.take(item25) != 2005 or bindings.Box().size() != 5:
    failures += 1

defaults25 = (bindings.withDefault(), bindings.withDefault(2), bindings.withDefault(2, "abcd"),
              bindings.scaled(3), bindings.scaled(3, 2))

if defaults25 != (31, 21, 24, 12, 6):
    failures += 1

print("[py] case 26: time points cross as nanoseconds", flush=True)
stamp26 = bindings.makeStamp()

if stamp26.modified != 1000000000000 or stamp26.nextDue is not None:
    failures += 1

if stamp26.created != 7000000000 or bindings.secondsOf(stamp26.created) != 7 or bindings.secondsOf(bindings.epochPlus(12)) != 12:
    failures += 1

stamp26.created = 5 * 1000000000

if bindings.secondsOf(stamp26.created) != 5:
    failures += 1

stamp26.modified = 3 * 1000000000

if stamp26.modified != 3000000000 or bindings.steadyNow() <= 0:
    failures += 1

stamp26.modified = None

if stamp26.modified is not None:
    failures += 1

if bindings.earliestTime() != -9223372036854775808 or bindings.latestTime() != 9223372036854775807:
    failures += 1

print("[py] case 27: fixed-width scalars and container overloads", flush=True)

if (bindings.echoOptionalByte(255), bindings.echoOptionalByte(None)) != (255, None):
    failures += 1

if (bindings.measureOptional("sample"), bindings.measureOptional(""), bindings.measureOptional(None),
        bindings.measureOptional(2)) != (6, 0, -1, 52):
    failures += 1

if (bindings.sumSamples([256, 65535]), bindings.sumSamples(()), bindings.sumSamples(2)) != (65791, 0, 52):
    failures += 1

print(f"[py] lifetime failures={failures}", flush=True)
bindings.storeShutdownCallback(lambda value: None)
sys.exit(failures)
