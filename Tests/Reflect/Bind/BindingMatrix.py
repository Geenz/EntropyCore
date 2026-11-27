import gc
import sys
import threading
import time

import fixture

failures = 0
NULL_ERRORS = (TypeError, ValueError)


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


def scalar_rows(name, rows):
    check(name + " r01 parameter", rows.r01_parameter_int(4), 5)
    check(name + " r01 result", rows.r01_result_int(), 41)
    rows.r01_field_int = 9
    check(name + " r01 field", rows.r01_field_int, 9)
    check(name + " r01 element", list(rows.r01_element_int()), [1, 2, 3])

    check(name + " r02 parameter enum", rows.r02_parameter_enum(fixture.RowColor_Green), 20)
    check(name + " r02 parameter byte", rows.r02_parameter_byte(200), 200)
    check(name + " r02 result enum", rows.r02_result_enum(), fixture.RowColor_Green)
    check(name + " r02 result byte", rows.r02_result_byte(), 0xAB)
    rows.r02_field_enum = fixture.RowColor_Green
    check(name + " r02 field", rows.r02_field_enum, fixture.RowColor_Green)
    check(name + " r02 element enum", list(rows.r02_element_enum()), [fixture.RowColor_Red, fixture.RowColor_Green])
    check(name + " r02 element byte", list(rows.r02_element_byte()), [1, 200])

    check(name + " r03 parameter", rows.r03_parameter_text("abc"), 3)
    check(name + " r03 result", rows.r03_result_text(), "text")
    rows.r03_field_text = "changed"
    check(name + " r03 field", rows.r03_field_text, "changed")
    check(name + " r03 element", list(rows.r03_element_text()), ["a", "bc"])

    check(name + " r04 parameter view", rows.r04_parameter_view("abcd"), 4)
    check(name + " r04 parameter text", rows.r04_parameter_cstring_nonnull("ab"), 2)
    raises(name + " r04 null rejected", lambda: rows.r04_parameter_cstring_nonnull(None), NULL_ERRORS)
    check(name + " r04 null accepted", rows.r04_parameter_cstring_nullable(None), -1)
    check(name + " r04 result", rows.r04_result_view(), "view")

    check(name + " r05 parameter duration", rows.r05_parameter_duration(1500), 1500)
    check(name + " r05 parameter time point", rows.r05_parameter_timepoint(2000000000), 2000000000)
    check(name + " r05 result duration", rows.r05_result_duration(), 1500)
    check(name + " r05 result time point", rows.r05_result_timepoint(), 2000000000)
    rows.r05_field_duration = 300
    check(name + " r05 field duration", rows.r05_field_duration, 300)
    rows.r05_field_timepoint = -5000000000
    check(name + " r05 field time point", rows.r05_field_timepoint, -5000000000)

    check(name + " r06 element", rows.r06_element_timepoint(True), 3000000000)
    check(name + " r06 empty", rows.r06_element_timepoint(False), None)


def value_rows(name, rows):
    argument = fixture.RowValue(5)
    check(name + " r07 parameter value", rows.r07_parameter_value(argument), 5)
    check(name + " r07 parameter const reference", rows.r07_parameter_constref(argument), 5)
    first = rows.r07_result_value()
    second = rows.r07_result_value()
    check(name + " r07 result held across a second call", (first.number, second.number), (70, 70))
    check(name + " r07 results are distinct", first is second, False)
    check(name + " r07 const reference result", rows.r07_result_constref().number, 71)
    check(name + " r07 element", [item.number for item in rows.r07_element_value()], [1, 2])

    check(name + " r14 parameter vector", rows.r14_parameter_vector(fixture.IntVector([1, 2, 3])), 6)
    check(name + " r14 parameter array", rows.r14_parameter_array(rows.r14_result_array()), 24)
    check(name + " r14 result vector", list(rows.r14_result_vector()), [7, 8, 9])
    check(name + " r14 result array", list(rows.r14_result_array()), [7, 8, 9])

    check(name + " r15 span", rows.r15_parameter_span([1, 2, 3]), 6)
    target = fixture.IntVector(3)
    rows.r15_parameter_mutablespan(target)
    check(name + " r15 mutable span written", list(target), [7, 7, 7])
    check(name + " r15 byte span", rows.r15_parameter_bytespan(bytes([1, 2])), 3)

    check(name + " r16 kept span copy", rows.r16_result_span_kept(), [4, 5, 6])
    check(name + " r16 unkept span copy", rows.r16_result_span_unkept(), [4, 5, 6])
    check(name + " r16 byte span copy", rows.r16_result_bytespan_kept(), bytes([0xDE, 0xAD]))

    check(name + " r17 parameter", rows.r17_parameter_int(9), 9)
    check(name + " r17 parameter empty", rows.r17_parameter_int(None), -1)
    check(name + " r17 parameter value", rows.r17_parameter_value(argument), 5)
    check(name + " r17 parameter value empty", rows.r17_parameter_value(None), -1)
    check(name + " r17 int", (rows.r17_result_int(True), rows.r17_result_int(False)), (17, None))
    check(name + " r17 enum", (rows.r17_result_enum(True), rows.r17_result_enum(False)), (fixture.RowColor_Green, None))
    check(name + " r17 byte", (rows.r17_result_byte(True), rows.r17_result_byte(False)), (0x11, None))
    check(name + " r17 text", (rows.r17_result_text(True), rows.r17_result_text(False)), ("seventeen", None))
    check(name + " r17 value", rows.r17_result_value(True).number, 17)
    check(name + " r17 value empty", rows.r17_result_value(False), None)
    rows.r17_field_int = 3
    check(name + " r17 field", rows.r17_field_int, 3)
    rows.r17_field_int = None
    check(name + " r17 field cleared", rows.r17_field_int, None)
    rows.r17_field_text = "note"
    check(name + " r17 field text", rows.r17_field_text, "note")

    check(name + " r18 element int", rows.r18_element_int(fixture.IntVector([1, 2, 3])), 6)
    check(name + " r18 element enum", rows.r18_element_enum(rows.r02_element_enum()), 3)
    check(name + " r18 element byte", rows.r18_element_byte(rows.r02_element_byte()), 201)
    check(name + " r18 element value", rows.r18_element_value(rows.r07_element_value()), 3)

    check(name + " r19 opaque round trip", rows.r19_parameter_opaque(rows.r19_result_opaque()), 1)


def handle_rows(name, rows):
    plain = fixture.RowPlain(3)
    check(name + " r08 pointer", rows.r08_parameter_pointer_nonnull(plain), 3)
    raises(name + " r08 null rejected", lambda: rows.r08_parameter_pointer_nonnull(None), NULL_ERRORS)
    check(name + " r08 null accepted", rows.r08_parameter_pointer_nullable(None), -1)
    check(name + " r08 reference", rows.r08_parameter_reference(plain), 3)
    raises(name + " r08 null reference rejected", lambda: rows.r08_parameter_reference(None), NULL_ERRORS)

    check(name + " r09 pointer view", rows.r09_result_pointer_kept().lanes(), 2)
    check(name + " r09 reference view", rows.r09_result_reference_kept().lanes(), 2)

    counted = fixture.RowObject(4)
    check(name + " r10 pointer", rows.r10_parameter_pointer_nonnull(counted), 4)
    raises(name + " r10 null rejected", lambda: rows.r10_parameter_pointer_nonnull(None), NULL_ERRORS)
    check(name + " r10 null accepted", rows.r10_parameter_pointer_nullable(None), -1)
    check(name + " r10 reference", rows.r10_parameter_reference(counted), 4)
    raises(name + " r10 null reference rejected", lambda: rows.r10_parameter_reference(None), NULL_ERRORS)
    result = rows.r10_result_pointer()
    check(name + " r10 result retained", (result.tag(), result.refs()), (10, 2))
    del result
    gc.collect()
    result = rows.r10_result_pointer()
    check(name + " r10 release on collection", result.refs(), 2)
    check(name + " r10 reference result", rows.r10_result_reference().tag(), 10)

    check(name + " r11 parameter", rows.r11_parameter_ref_nonnull(fixture.RowObject(6)), 6)
    raises(name + " r11 null rejected", lambda: rows.r11_parameter_ref_nonnull(None), NULL_ERRORS)
    check(name + " r11 null accepted", rows.r11_parameter_ref_nullable(None), -1)
    adopted = rows.r11_result_ref()
    check(name + " r11 result owns one reference", (adopted.tag(), adopted.refs()), (11, 1))
    check(name + " r11 field", rows.r11_field_ref.tag(), 11)
    rows.r11_field_ref = counted
    check(name + " r11 field set", rows.r11_field_ref.tag(), 4)
    raises(name + " r11 null field rejected", lambda: setattr(rows, "r11_field_ref", None), NULL_ERRORS)
    check(name + " r11 element", [item.tag() for item in rows.r11_element_ref()], [1, 2])

    shared = fixture.RowShared(8)
    check(name + " r12 parameter", rows.r12_parameter_shared_nonnull(shared), 8)
    raises(name + " r12 null rejected", lambda: rows.r12_parameter_shared_nonnull(None), NULL_ERRORS)
    check(name + " r12 null accepted", rows.r12_parameter_shared_nullable(None), -1)
    check(name + " r12 result", rows.r12_result_shared().tag(), 12)
    check(name + " r12 field", rows.r12_field_shared.tag(), 12)
    rows.r12_field_shared = shared
    check(name + " r12 field set", rows.r12_field_shared.tag(), 8)
    raises(name + " r12 null field rejected", lambda: setattr(rows, "r12_field_shared", None), NULL_ERRORS)
    check(name + " r12 element", [item.tag() for item in rows.r12_element_shared()], [1, 2])

    seen = []
    check(name + " r13 callback", rows.r13_parameter_callback_nonnull(lambda value: seen.append(value)), 1)
    check(name + " r13 callback ran", seen, [True])
    raises(name + " r13 null rejected", lambda: rows.r13_parameter_callback_nonnull(None), NULL_ERRORS)
    check(name + " r13 null accepted", rows.r13_parameter_callback_nullable(None), -1)
    check(name + " r13 nullable callback", rows.r13_parameter_callback_nullable(lambda value: seen.append(value)), 1)

    del plain, counted, result, adopted, shared
    gc.collect()


def receiver_gone(name, make):
    rows = make()
    text = rows.r03_result_text()
    value = rows.r07_result_value()
    kept = rows.r09_result_pointer_kept()
    span = rows.r16_result_span_unkept()
    optional = rows.r17_result_int(True)
    del rows
    gc.collect()
    check(name + " r03 copy outlives the receiver", text, "text")
    check(name + " r07 copy outlives the receiver", value.number, 70)
    check(name + " r09 view keeps its owner", kept.lanes(), 2)
    check(name + " r16 copy outlives the receiver", span, [4, 5, 6])
    check(name + " r17 copy outlives the receiver", optional, 17)
    del value, kept
    gc.collect()


def run_rows(name, make):
    rows = make()
    scalar_rows(name, rows)
    value_rows(name, rows)
    handle_rows(name, rows)
    del rows
    gc.collect()
    receiver_gone(name, make)


def owned_fields():
    """Record, vector and array fields copy in and out of plain records only; a template pattern omits them."""
    rows = fixture.Rows()
    argument = fixture.RowValue(5)
    rows.r07_field_value = argument
    check("Rows r07 field", rows.r07_field_value.number, 5)
    raises("Rows r07 null field rejected", lambda: setattr(rows, "r07_field_value", None), NULL_ERRORS)
    check("Rows r07 field vector of records", len(rows.r07_field_values), 0)
    rows.r14_field_vector = fixture.IntVector([4, 5])
    check("Rows r14 field vector", list(rows.r14_field_vector), [4, 5])
    check("Rows r14 field array", list(rows.r14_field_array), [4, 5, 6])
    raises("Rows r14 null vector field rejected", lambda: setattr(rows, "r14_field_vector", None), NULL_ERRORS)
    raises("Rows r14 null array field rejected", lambda: setattr(rows, "r14_field_array", None), NULL_ERRORS)
    check("Rows r14 vector field unchanged", list(rows.r14_field_vector), [4, 5])
    check("Rows r14 array field unchanged", list(rows.r14_field_array), [4, 5, 6])
    del rows, argument
    gc.collect()


class FailingLength:
    def __len__(self):
        raise RuntimeError("length failed")

    def __getitem__(self, index):
        return 1


class FailingItem:
    def __len__(self):
        return 3

    def __getitem__(self, index):
        raise RuntimeError("item failed")


class NegativeLength:
    def __len__(self):
        return -1

    def __getitem__(self, index):
        return 1


SPAN_CASES = [
    ("schar", [1, 2, -128, 4], True, fixture.r15_parameter_span_schar, fixture.r15_parameter_mutablespan_schar,
     fixture.r16_result_span_schar),
    ("uchar", [1, 2, 128, 4], True, fixture.r15_parameter_span_uchar, fixture.r15_parameter_mutablespan_uchar,
     fixture.r16_result_span_uchar),
    ("char", [1, 2, -128, 4], True, fixture.r15_parameter_span_char, fixture.r15_parameter_mutablespan_char,
     fixture.r16_result_span_char),
    ("short", [1, 2, -32768, 4], False, fixture.r15_parameter_span_short, fixture.r15_parameter_mutablespan_short,
     fixture.r16_result_span_short),
    ("ushort", [1, 2, 32768, 4], False, fixture.r15_parameter_span_ushort, fixture.r15_parameter_mutablespan_ushort,
     fixture.r16_result_span_ushort),
    ("uint", [1, 2, 2 ** 31, 4], False, fixture.r15_parameter_span_uint, fixture.r15_parameter_mutablespan_uint,
     fixture.r16_result_span_uint),
    ("long", [1, 2, -(2 ** 31), 4], False, fixture.r15_parameter_span_long, fixture.r15_parameter_mutablespan_long,
     fixture.r16_result_span_long),
    ("ulong", [1, 2, 2 ** 31, 4], False, fixture.r15_parameter_span_ulong, fixture.r15_parameter_mutablespan_ulong,
     fixture.r16_result_span_ulong),
    ("longlong", [1, 2, -(2 ** 63), 4], False, fixture.r15_parameter_span_longlong,
     fixture.r15_parameter_mutablespan_longlong, fixture.r16_result_span_longlong),
    ("ulonglong", [1, 2, 2 ** 63, 4], False, fixture.r15_parameter_span_ulonglong,
     fixture.r15_parameter_mutablespan_ulonglong, fixture.r16_result_span_ulonglong),
    ("float", [1.5, -2.25, 1e10, 4.0], False, fixture.r15_parameter_span_float, fixture.r15_parameter_mutablespan_float,
     fixture.r16_result_span_float),
    ("double", [1.5, -2.25, 1e10, 4.0], False, fixture.r15_parameter_span_double,
     fixture.r15_parameter_mutablespan_double, fixture.r16_result_span_double),
]


def spans():
    for name, pattern, one_byte, matches, fill, result in SPAN_CASES:
        check("r15 span " + name, matches(pattern), True)
        check("r15 span " + name + " mismatch", matches([0] * 4), False)

        if one_byte:
            raw = bytes(value & 0xFF for value in pattern)
            check("r15 span " + name + " from bytes", matches(raw), True)
            check("r15 span " + name + " from bytearray", matches(bytearray(raw)), True)
            check("r16 span " + name + " result", result(), raw)
            buffer = bytearray(4)
            fill(buffer)
            check("r15 mutable span " + name, bytes(buffer), raw)
        else:
            check("r16 span " + name + " result", result(), pattern)

    rows = fixture.Rows()
    check("r15 span from a vector", rows.r15_parameter_span(fixture.IntVector([4, 5, 6])), 15)

    source = bytearray([1, 2])
    start = threading.Event()
    resized = threading.Event()

    def resize_source():
        start.wait()
        time.sleep(0.02)
        source.extend(b"\0" * 100000)
        resized.set()

    worker = threading.Thread(target=resize_source)
    original_interval = sys.getswitchinterval()
    sys.setswitchinterval(1.0)

    try:
        worker.start()
        start.set()
        result = rows.r15_parameter_bytespan(source)
        resized_during_call = resized.is_set()
    finally:
        sys.setswitchinterval(original_interval)
        worker.join(5)

    check("r15 byte span holds the GIL", (result, resized_during_call, worker.is_alive()), (3, False, False))
    raises("r15 span of text", lambda: rows.r15_parameter_span("abcd"), TypeError)
    raises("r15 span element of the wrong type", lambda: rows.r15_parameter_span([1, "x", 3]), TypeError)
    raises("r15 sequence with failing length", lambda: rows.r15_parameter_span(FailingLength()), RuntimeError)
    raises("r15 sequence with failing item", lambda: rows.r15_parameter_span(FailingItem()), RuntimeError)
    raises("r15 sequence with negative length", lambda: rows.r15_parameter_span(NegativeLength()), ValueError)
    check("r15 list still works", rows.r15_parameter_span([1, 2, 3]), 6)
    del rows
    gc.collect()


def free_rows():
    check("r02 enum const reference", fixture.r02_parameter_enumref(fixture.RowColor_Green), 20)
    check("r05 time point saturates", fixture.r05_result_timepoint_max(), 2 ** 63 - 1)

    counted = fixture.RowObject(4)
    check("r11 const reference parameter retains", fixture.r11_parameter_ref_constref(counted), 2)
    raises("r11 const reference null rejected", lambda: fixture.r11_parameter_ref_constref(None), NULL_ERRORS)
    check("r11 const reference released", counted.refs(), 1)

    stream = fixture.r12_result_shared_abstract(5)
    check("r12 shared abstract result", type(stream).__name__, "RowStream")
    check("r12 shared abstract optional", stream.peek(), 5)
    check("r12 shared abstract empty optional", fixture.r12_result_shared_abstract(-1).peek(), None)

    check("r14 vector of unsigned char", list(fixture.r14_result_vector_bytes()), [0xDE, 0xAD, 0xBE, 0xEF])
    check("r17 optional time point parameter", fixture.r17_parameter_timepoint(123456789), 123456789)
    check("r17 optional time point parameter empty", fixture.r17_parameter_timepoint(None), -1)

    clock = fixture.RowClock()
    clock.r17_field_timepoint = -4200
    check("r17 optional time point field", clock.r17_field_timepoint, -4200)
    clock.r17_field_timepoint = None
    check("r17 optional time point field cleared", clock.r17_field_timepoint, None)

    del counted, stream, clock
    gc.collect()


class ScalarOverride(fixture.RowScalarDirector):
    def r01_directorresult_scalar(self):
        return 7


class TextOverride(fixture.RowTextDirector):
    def r03_directorresult_text(self):
        return "director"


class ValueOverride(fixture.RowValueDirector):
    def r07_directorresult_value(self):
        return fixture.RowValue(7)


def run_director(label, read, want):
    before = fixture.rowStaleReads()
    wrong = 0

    for _ in range(100):
        if read() != want:
            wrong += 1

    check(label + " wrong results", wrong, 0)
    check(label + " stale copies", fixture.rowStaleReads() - before, 0)


def directors():
    scalar = ScalarOverride()
    text = TextOverride()
    value = ValueOverride()
    run_director("r01 director scalar", scalar.readScalar, 7)
    run_director("r03 director text", text.readText, 8)
    run_director("r07 director value", value.readValue, 7)
    del scalar, text, value
    gc.collect()


live_objects = fixture.rowLiveObjects()
live_plains = fixture.rowLivePlains()
run_rows("Rows", fixture.Rows)
run_rows("RowTwinsInt", fixture.makeRowTwins)
owned_fields()
spans()
free_rows()
directors()
gc.collect()
check("live objects", fixture.rowLiveObjects(), live_objects)
check("live plains", fixture.rowLivePlains(), live_plains)
print("[py] failures", failures)
sys.exit(failures)
