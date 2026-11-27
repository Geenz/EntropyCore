import gc
import os
import sys

if hasattr(os, "add_dll_directory") and os.environ.get("SWIG_NATIVE_DIR"):
    os.add_dll_directory(os.environ["SWIG_NATIVE_DIR"])

import fixture_SwigSeamsA
import fixture_SwigSeamsB
import fixture_SwigSeamsBase
import fixture_SwigSeamsCycleX
import fixture_SwigSeamsOther
import fixture_functions
import fixture_runtime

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


def matrix(label, call):
    raises(label + " out_of_range", lambda: call(1), IndexError)
    raises(label + " invalid_argument", lambda: call(2), ValueError)
    raises(label + " runtime_error", lambda: call(3), RuntimeError)
    raises(label + " unknown", lambda: call(4), RuntimeError)
    raises(label + " logic_error", lambda: call(5), BaseException)
    raises(label + " bad_alloc", lambda: call(6), BaseException)


class Echo(fixture_functions.Listener):
    def __init__(self, scale):
        super().__init__()
        self.scale = scale

    def onEvent(self, value):
        return value * self.scale

    def label(self):
        return "echo"


class Failing(fixture_functions.Listener):
    def onEvent(self, value):
        raise KeyError("override failed")


def module_of(value):
    return type(value).__module__


worker = fixture_functions.makeWorker(3)
check("worker module", module_of(worker), "fixture_SwigSeamsA")
check("inherited refs from base seam", worker.refs(), 1)
check("isinstance Service and Object", (isinstance(worker, fixture_SwigSeamsA.Service), isinstance(worker, fixture_SwigSeamsBase.Object)), (True, True))
check("lanes", worker.lanes(), 3)
check("name", worker.name(), "service")

gadget = fixture_SwigSeamsB.Gadget(5)
check("gadget refs", gadget.refs(), 1)
check("gadget isinstance Worker, Service and Object", (isinstance(gadget, fixture_SwigSeamsA.Worker), isinstance(gadget, fixture_SwigSeamsA.Service), isinstance(gadget, fixture_SwigSeamsBase.Object)), (True, True, True))
check("gadget name override", gadget.name(), "gadget")
check("gadget inherited lanes", gadget.lanes(), 5)
check("optional owned by B", gadget.favorite(), fixture_SwigSeamsBase.Color_Red)
inner = gadget.inner()
check("counted result crosses B to A", (type(inner).__name__, inner.lanes(), inner.refs()), ("Worker", 105, 1))
del inner

workers = fixture_functions.makeWorkers(3)
check("vector of counted from A", ([item.lanes() for item in workers], module_of(workers[0])), ([1, 2, 3], "fixture_SwigSeamsA"))
check("A vector used by B", fixture_functions.sumWorkers(workers), 6)

samples = worker.samples()
check("base vector instance from A", (module_of(samples), type(samples).__name__, list(samples)), ("fixture_runtime", "IntVector", [1, 2, 3]))
check("base vector as parameter in B", list(gadget.doubled(samples)), [2, 4, 6])
check("base vector sum", fixture_functions.sumInts(samples), 6)
check("no duplicate IntVector in A or B", (hasattr(fixture_SwigSeamsA, "IntVector"), hasattr(fixture_SwigSeamsB, "IntVector")), (False, False))

stats = fixture_functions.makeStats(4)
check("struct from A", (module_of(stats), stats.count, stats.label), ("fixture_SwigSeamsBase", 4, "made"))
echoed = fixture_functions.echoStats(stats)
check("struct through B", (echoed.count, echoed.label), (5, "made"))
check("enum A", fixture_functions.nextColor(fixture_SwigSeamsBase.Color_Red), fixture_SwigSeamsBase.Color_Green)
check("enum B", fixture_functions.flip(fixture_SwigSeamsBase.Color_Green), fixture_SwigSeamsBase.Color_Red)
check("optional base", (fixture_functions.maybeInt(True), fixture_functions.maybeInt(False)), (7, None))
check("optional A", worker.lastPriority(), 3)
check("optional through B", (fixture_functions.passInt(4), fixture_functions.passInt(None)), (5, None))

matrix("base", fixture_functions.baseFail)
matrix("A", worker.fail)
matrix("B function", fixture_functions.failB)
matrix("B class", gadget.explode)

probe = fixture_SwigSeamsOther.Probe()
check("other header", (probe.read().label, probe.shade(), list(probe.levels())), ("probe", fixture_SwigSeamsBase.Color_Red, [1, 2]))

cycleX = fixture_SwigSeamsCycleX.CycleX(3)
cycleY = fixture_SwigSeamsCycleX.CycleY(4)
check("cycle weigh", (cycleX.weigh(cycleY), cycleY.weigh(cycleX)), (7, 7))

echo = Echo(3)
hub = fixture_functions.Hub()
hub.add(echo)
check("director through Hub", hub.fire(2), 6)
check("director through pump", fixture_functions.pump(echo, 4), 12)
check("director label", echo.label(), "echo")

hooks = fixture_functions.Hooks()
hooks.listener = echo
hooks.scale = 2
check("director held by an unlisted header", fixture_functions.fireHooks(hooks, 5), 30)

failing = Failing()
raises("director exception through pump", lambda: fixture_functions.pump(failing, 1), KeyError)

failingHub = fixture_functions.Hub()
failingHub.add(failing)
raises("director exception through Hub", lambda: failingHub.fire(1), KeyError)

del worker, gadget, workers, samples, stats, echoed, probe, cycleX, cycleY, echo, failing, hub, failingHub, hooks
gc.collect()
check("live objects", fixture_functions.liveObjects(), 0)
print("[py] failures", failures)
sys.exit(failures)
