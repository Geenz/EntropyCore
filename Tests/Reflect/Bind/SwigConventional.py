import gc
import sys
import weakref

import fixture

failures = 0


def check(label, got, want):
    global failures

    if got != want:
        failures += 1
        print("[py] FAIL", label, "got", repr(got), "want", repr(want))
    else:
        print("[py] ok  ", label, repr(got))


def raises(label, call, kind):
    global failures

    try:
        call()
    except kind as error:
        print("[py] ok  ", label, type(error).__name__, str(error))
        return
    except BaseException as error:
        failures += 1
        print("[py] FAIL", label, "raised", type(error).__name__, str(error))
        return

    failures += 1
    print("[py] FAIL", label, "did not raise")


class Doubler(fixture.ConvListener):
    def onEvent(self, value):
        return value * 2

    def label(self):
        return "py"


class Broken(fixture.ConvListener):
    def onEvent(self, value):
        raise KeyError("override failed")


def counted_crossing():
    worker = fixture.ConvWorker(3, "w")
    check("refs", worker.refs(), 1)
    check(
        "isinstance provider, service, object",
        (
            isinstance(worker, fixture.ConvProvider),
            isinstance(worker, fixture.ConvService),
            isinstance(worker, fixture.ConvObject),
        ),
        (True, True, True),
    )
    check("name", worker.name(), "w")

    made = fixture.makeWorker(5)
    check("makeWorker crosses as ConvWorker", type(made).__name__, "ConvWorker")
    check("makeWorker refs", made.refs(), 1)
    check("returned proxy owns its pointer", made.thisown, True)

    del worker, made
    gc.collect()


def interfaces():
    dual = fixture.ConvDual()
    check("dual keeps the service base", isinstance(dual, fixture.ConvService), True)
    check("dual keeps the titled base", isinstance(dual, fixture.ConvTitled), True)
    del dual
    gc.collect()


def naming():
    check("default arguments", fixture.ConvWorker().lanes(), 4)
    check("keyword arguments", fixture.ConvWorker(label="kw", lanes=2).name(), "kw")
    check("keyword renamed parameter", fixture.keyword(1, _lambda=2), 12)
    check("keyword default", fixture.keyword(1), 16)
    check("annotations", fixture.keyword.__annotations__.get("return"), "int")
    check("docstring", "First value" in (fixture.keyword.__doc__ or ""), True)
    check("camel case member kept", hasattr(fixture.ConvWorker, "createHandle"), True)
    check("pascal case member absent", hasattr(fixture.ConvWorker, "CreateHandle"), False)
    check("overload by int", fixture.pick(4), 4)
    check("overload by string", fixture.pick("ab"), 200)
    raises("overload rejects keywords", lambda: fixture.pick(value=1), TypeError)


def owned_fields():
    worker = fixture.ConvWorker(3, "w")
    stats = worker.stats
    check("owned field copy", (stats.thisown, stats.label), (True, "stats"))
    stats.count = 4
    check("copy write leaves native", worker.stats.count, 0)
    worker.stats = stats
    check("setter writes back", worker.stats.count, 4)

    raises("null record field", lambda: setattr(worker, "stats", None), (TypeError, ValueError))
    raises("null same-named parameter", lambda: worker.absorb(None), (TypeError, ValueError))
    check("nullable same-named parameter", worker.statsCount(None), -1)
    check("record field unchanged", worker.stats.count, 4)

    del worker, stats
    gc.collect()


def exceptions():
    worker = fixture.makeWorker(2)
    raises("out_of_range", lambda: worker.fail(1), IndexError)
    raises("invalid_argument", lambda: worker.fail(2), ValueError)
    raises("runtime_error", lambda: worker.fail(3), RuntimeError)
    raises("unknown", lambda: worker.fail(4), RuntimeError)

    fixture.setFragileFailure(True)
    raises("throwing copy", lambda: fixture.makeFragile(), RuntimeError)
    fixture.setFragileFailure(False)

    source = fixture.ConvFragile()
    fixture.setFragileFailureAfter(1)
    raises("throwing optional result", lambda: fixture.maybeFragile(True), RuntimeError)
    fixture.setFragileFailureAfter(-1)
    fixture.setFragileFailureAfter(0)
    raises("throwing optional argument", lambda: fixture.readOptionalFragile(source), RuntimeError)
    fixture.setFragileFailureAfter(-1)
    check("optional result when copies work", fixture.maybeFragile(True).value, 5)
    check("optional empty result", fixture.maybeFragile(False), None)
    check("optional argument when copies work", fixture.readOptionalFragile(source), 5)
    check("optional empty argument", fixture.readOptionalFragile(None), -1)

    del worker, source
    gc.collect()


def directors():
    hub = fixture.ConvHub()
    doubler = Doubler()
    held = weakref.ref(doubler)
    hub.add(doubler)
    del doubler
    gc.collect()
    check("stored director host proxy", held() is not None, True)
    check("director", hub.fire(21), 42)
    check("director label", hub.labels(), "py;")
    broken = Broken()
    hub.add(broken)
    raises("override exception keeps its class", lambda: hub.fire(1), KeyError)
    hub.clear()
    del broken
    gc.collect()
    check("clear releases accumulated directors", held() is None, True)

    listener = fixture.makePartialListener()
    check("native implementation of partially projected listener", listener.onEvent(4), 9)
    check("omitted pure virtual has no wrapper", hasattr(listener, "take"), False)
    raises("partial listener has no director constructor", fixture.ConvPartialListener, AttributeError)

    del hub
    gc.collect()


def callbacks():
    seen = []
    fixture.notify(lambda value: seen.append(value), True)
    check("bool callback", seen, [True])
    fixture.notify(None, True)
    check("bool callback after null", seen, [True])


def lifetime():
    worker = fixture.ConvWorker(3, "w")
    handle = worker.createHandle(priority=7)
    check("handle tag", handle.tag(), 7)
    ticket = worker.createTicket(4)
    del worker
    gc.collect()
    check("result keeps receiver", handle.ownerAlive(), True)
    check("derived result keeps receiver", ticket.ownerAlive(), True)
    del handle, ticket
    gc.collect()

    kept = fixture.ConvWorker(2, "kept")
    graph = fixture.ConvGraph(kept)
    check("count after construction", kept.refs(), 2)
    alias = graph.first()
    check("alias is a second proxy", alias is kept, False)
    check("alias count", kept.refs(), 3)
    graph.attach(alias)
    check("aliases held once", len(graph._kept), 1)

    for _ in range(1000):
        graph.attach(kept)

    check("attached 1000 times held once", len(graph._kept), 1)
    check("attached natively", graph.attached(), 1002)
    other = fixture.ConvWorker(3, "other")
    graph.attach(other)
    check("second object held", len(graph._kept), 2)
    check("second object count", other.refs(), 2)

    del kept, alias
    gc.collect()
    check("kept argument survives collection", graph.firstLanes(), 2)
    del graph
    gc.collect()
    check("kept argument released with the receiver", other.refs(), 1)

    temporary = fixture.ConvGraph(fixture.ConvWorker(5, "temporary"))
    gc.collect()
    check("temporary argument survives collection", temporary.firstLanes(), 5)
    del temporary, other
    gc.collect()


def make_lease():
    plain = fixture.ConvPlain(7)
    return plain.makeLease(3)


def make_rack():
    return fixture.ConvRack(fixture.ConvPlain(5))


def put_temporary(rack):
    rack.put(fixture.ConvPlain(9))


def alias_then_owner():
    owner = fixture.ConvPlain(6)
    seed = fixture.ConvRack(owner)
    rack = fixture.ConvRack(seed.first())
    rack.put(owner)
    return rack


def non_counted():
    lease = make_lease()
    gc.collect()
    check("result keeps a non-counted receiver after collection", lease.ownerAlive(), True)
    check("receiver native object alive", fixture.livePlains(), 1)
    del lease
    gc.collect()
    check("receiver released with the dependent", fixture.livePlains(), 0)

    plain = fixture.ConvPlain(7)
    first = plain.makeLease(3)
    second = plain.makeLease(4)
    del first
    gc.collect()
    check("receiver alive after one dependent is gone", fixture.livePlains(), 1)
    check("receiver usable after the dependent is gone", plain.lanes(), 7)
    check("sibling dependent still sees the receiver", second.ownerAlive(), True)
    del second
    gc.collect()
    check("receiver alive after every dependent is gone", fixture.livePlains(), 1)
    check("receiver usable after every dependent is gone", plain.lanes(), 7)

    rack = make_rack()
    gc.collect()
    check("constructor keeps a non-counted argument after collection", rack.firstLanes(), 5)
    extra = fixture.ConvPlain(8)

    for _ in range(1000):
        rack.put(extra)

    rack.put(None)
    check("same non-counted argument held once", len(rack._held), 2)
    put_temporary(rack)
    gc.collect()
    check("method keeps a non-counted argument after collection", fixture.livePlains(), 4)
    del rack
    gc.collect()
    check("dropping the dependent drops the held arguments", fixture.livePlains(), 2)
    check("kept argument usable after the dependent is gone", extra.lanes(), 8)

    worker = fixture.ConvWorker(4, "w")
    mixed = fixture.ConvRack(plain)
    mixed.attach(worker)
    check("counted argument retained", worker.refs(), 2)
    check("counted argument held once", len(mixed._kept), 1)
    check("non-counted argument held, not counted", len(mixed._held), 1)
    check("receiver sees both arguments", mixed.firstLanes() + mixed.workerLanes(), 11)
    del mixed
    gc.collect()
    check("counted argument released with the dependent", worker.refs(), 1)
    check("counted argument usable after the dependent is gone", worker.lanes(), 4)
    check("non-counted argument alive after the dependent is gone", fixture.livePlains(), 2)
    check("non-counted argument usable after the dependent is gone", plain.lanes(), 7)

    aliased = alias_then_owner()
    gc.collect()
    check("alias and owner both held", len(aliased._held), 2)
    check("owner kept alive through its alias", aliased.firstLanes(), 6)
    del aliased
    gc.collect()
    check("aliased arguments dropped", fixture.livePlains(), 2)

    del plain, extra, worker
    gc.collect()
    check("non-counted live plains", fixture.livePlains(), 0)


def constructed_proxy():
    worker = fixture.ConvWorker(2, "x")
    check("constructed proxy owns its pointer", worker.thisown, True)
    check("constructed proxy this is a pointer object", type(worker.this).__name__, "SwigPyObject")
    worker.thisown = False
    check("ownership can be released", worker.thisown, False)
    worker.thisown = True
    del worker
    gc.collect()


counted_crossing()
interfaces()
naming()
owned_fields()
exceptions()
directors()
callbacks()
lifetime()
non_counted()
constructed_proxy()

check("live objects", fixture.liveConventional(), 0)
print("[py] failures", failures)
sys.exit(failures)
