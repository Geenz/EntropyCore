using System;
using System.Collections;
using System.Threading;
using fixture;

public static class BindingMatrixTest {
    static int failures = 0;

    static void Check(string label, object got, object want) {
        if (!Equals(got, want)) {
            failures++;
            Console.WriteLine("[cs] FAIL " + label + ": got " + got + " want " + want);
        } else {
            Console.WriteLine("[cs] ok   " + label + ": " + got);
        }
    }

    static void RaisesNull(string label, Action call) {
        try {
            call();
        } catch (Exception error) when (error is NullReferenceException || error is ArgumentNullException) {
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

    static string Join(IEnumerable items) {
        string joined = "";

        foreach (object item in items) {
            if (joined.Length > 0) {
                joined += ",";
            }

            joined += item;
        }

        return joined;
    }

    static void Settle() {
        GC.Collect();
        GC.WaitForPendingFinalizers();
        GC.Collect();
    }

    // Rows and RowTwinsInt share member names, so one dynamic body drives both.
    static void ScalarRows(string name, dynamic rows) {
        Check(name + " r01 parameter", (int)rows.R01_parameter_int(4), 5);
        Check(name + " r01 result", (int)rows.R01_result_int(), 41);
        rows.R01_field_int = 9;
        Check(name + " r01 field", (int)rows.R01_field_int, 9);
        Check(name + " r01 element", Join(rows.R01_element_int()), "1,2,3");

        Check(name + " r02 parameter enum", (int)rows.R02_parameter_enum(RowColor.Green), 20);
        Check(name + " r02 parameter byte", (int)rows.R02_parameter_byte((byte)200), 200);
        Check(name + " r02 result enum", (RowColor)rows.R02_result_enum(), RowColor.Green);
        Check(name + " r02 result byte", (byte)rows.R02_result_byte(), (byte)0xAB);
        rows.R02_field_enum = RowColor.Green;
        Check(name + " r02 field", (RowColor)rows.R02_field_enum, RowColor.Green);
        Check(name + " r02 element enum", Join(rows.R02_element_enum()), "Red,Green");
        Check(name + " r02 element byte", Join(rows.R02_element_byte()), "1,200");

        Check(name + " r03 parameter", (int)rows.R03_parameter_text("abc"), 3);
        Check(name + " r03 result", (string)rows.R03_result_text(), "text");
        rows.R03_field_text = "changed";
        Check(name + " r03 field", (string)rows.R03_field_text, "changed");
        Check(name + " r03 element", Join(rows.R03_element_text()), "a,bc");

        Check(name + " r04 parameter view", (int)rows.R04_parameter_view("abcd"), 4);
        Check(name + " r04 parameter text", (int)rows.R04_parameter_cstring_nonnull("ab"), 2);
        RaisesNull(name + " r04 null rejected", () => rows.R04_parameter_cstring_nonnull(null));
        Check(name + " r04 null accepted", (int)rows.R04_parameter_cstring_nullable(null), -1);
        Check(name + " r04 result", (string)rows.R04_result_view(), "view");

        Check(name + " r05 parameter duration", (long)rows.R05_parameter_duration(1500L), 1500L);
        Check(name + " r05 parameter time point", (long)rows.R05_parameter_timepoint(2000000000L), 2000000000L);
        Check(name + " r05 result duration", (long)rows.R05_result_duration(), 1500L);
        Check(name + " r05 result time point", (long)rows.R05_result_timepoint(), 2000000000L);
        rows.R05_field_duration = 300L;
        Check(name + " r05 field duration", (long)rows.R05_field_duration, 300L);
        rows.R05_field_timepoint = -5000000000L;
        Check(name + " r05 field time point", (long)rows.R05_field_timepoint, -5000000000L);

        Check(name + " r06 element", (long?)rows.R06_element_timepoint(true), (long?)3000000000L);
        Check(name + " r06 empty", (long?)rows.R06_element_timepoint(false), null);
    }

    static void ValueRows(string name, dynamic rows) {
        RowValue argument = new RowValue(5);
        Check(name + " r07 parameter value", (int)rows.R07_parameter_value(argument), 5);
        Check(name + " r07 parameter const reference", (int)rows.R07_parameter_constref(argument), 5);
        RowValue first = rows.R07_result_value();
        RowValue second = rows.R07_result_value();
        Check(name + " r07 result held across a second call", first.Number + second.Number, 140);
        Check(name + " r07 results are distinct", ReferenceEquals(first, second), false);
        Check(name + " r07 const reference result", (int)rows.R07_result_constref().Number, 71);
        Check(name + " r07 element", rows.R07_element_value().Count, 2);

        Check(name + " r14 parameter vector", (int)rows.R14_parameter_vector(rows.R01_element_int()), 6);
        Check(name + " r14 parameter array", (int)rows.R14_parameter_array(rows.R14_result_array()), 24);
        Check(name + " r14 result vector", Join(rows.R14_result_vector()), "7,8,9");
        Check(name + " r14 result array", Join(rows.R14_result_array()), "7,8,9");

        Check(name + " r15 span", (int)rows.R15_parameter_span(new int[] { 1, 2, 3 }), 6);
        int[] target = new int[3];
        rows.R15_parameter_mutablespan(target);
        Check(name + " r15 mutable span written", string.Join(",", target), "7,7,7");
        Check(name + " r15 byte span", (int)rows.R15_parameter_bytespan(new byte[] { 1, 2 }), 3);

        int[] keptSpan = rows.R16_result_span_kept();
        int[] keptSpanAgain = rows.R16_result_span_kept();
        keptSpanAgain[0] = 0;
        Check(name + " r16 kept span is an owned copy", string.Join(",", keptSpan), "4,5,6");
        Check(name + " r16 unkept span copy", string.Join(",", (int[])rows.R16_result_span_unkept()), "4,5,6");
        Check(name + " r16 byte span copy", string.Join(",", (byte[])rows.R16_result_bytespan_kept()), "222,173");

        Check(name + " r17 parameter", (int)rows.R17_parameter_int(9), 9);
        Check(name + " r17 parameter empty", (int)rows.R17_parameter_int(null), -1);
        Check(name + " r17 parameter value", (int)rows.R17_parameter_value(argument), 5);
        Check(name + " r17 parameter value empty", (int)rows.R17_parameter_value(null), -1);
        Check(name + " r17 int", (int?)rows.R17_result_int(true), (int?)17);
        Check(name + " r17 int empty", (int?)rows.R17_result_int(false), null);
        Check(name + " r17 enum", (int?)rows.R17_result_enum(true), (int?)(int)RowColor.Green);
        Check(name + " r17 byte", (byte?)rows.R17_result_byte(true), (byte?)0x11);
        Check(name + " r17 text", (string)rows.R17_result_text(true), "seventeen");
        Check(name + " r17 text empty", (string)rows.R17_result_text(false), null);
        Check(name + " r17 value", (int)rows.R17_result_value(true).Number, 17);
        Check(name + " r17 value empty", (object)rows.R17_result_value(false), null);
        rows.R17_field_int = 3;
        Check(name + " r17 field", (int?)rows.R17_field_int, (int?)3);
        rows.R17_field_text = "note";
        Check(name + " r17 field text", (string)rows.R17_field_text, "note");

        Check(name + " r18 element int", (int)rows.R18_element_int(rows.R01_element_int()), 6);
        Check(name + " r18 element enum", (int)rows.R18_element_enum(rows.R02_element_enum()), 3);
        Check(name + " r18 element byte", (int)rows.R18_element_byte(rows.R02_element_byte()), 201);
        Check(name + " r18 element value", (int)rows.R18_element_value(rows.R07_element_value()), 3);

        Check(name + " r19 opaque round trip", (int)rows.R19_parameter_opaque(rows.R19_result_opaque()), 1);
        first.Dispose();
        second.Dispose();
        argument.Dispose();
    }

    static void HandleRows(string name, dynamic rows) {
        RowPlain plain = new RowPlain(3);
        Check(name + " r08 pointer", (int)rows.R08_parameter_pointer_nonnull(plain), 3);
        RaisesNull(name + " r08 null rejected", () => rows.R08_parameter_pointer_nonnull(null));
        Check(name + " r08 null accepted", (int)rows.R08_parameter_pointer_nullable(null), -1);
        Check(name + " r08 reference", (int)rows.R08_parameter_reference(plain), 3);
        RaisesNull(name + " r08 null reference rejected", () => rows.R08_parameter_reference(null));

        Check(name + " r09 pointer view", (int)rows.R09_result_pointer_kept().Lanes(), 2);
        Check(name + " r09 reference view", (int)rows.R09_result_reference_kept().Lanes(), 2);

        RowObject counted = new RowObject(4);
        Check(name + " r10 pointer", (int)rows.R10_parameter_pointer_nonnull(counted), 4);
        RaisesNull(name + " r10 null rejected", () => rows.R10_parameter_pointer_nonnull(null));
        Check(name + " r10 null accepted", (int)rows.R10_parameter_pointer_nullable(null), -1);
        Check(name + " r10 reference", (int)rows.R10_parameter_reference(counted), 4);
        RaisesNull(name + " r10 null reference rejected", () => rows.R10_parameter_reference(null));
        RowObject result = rows.R10_result_pointer();
        Check(name + " r10 result retained", result.Refs(), 2);
        result.Dispose();
        result = rows.R10_result_pointer();
        Check(name + " r10 Dispose released its reference", result.Refs(), 2);
        Check(name + " r10 reference result", (int)rows.R10_result_reference().Tag(), 10);

        Check(name + " r11 parameter", (int)rows.R11_parameter_ref_nonnull(counted), 4);
        RaisesNull(name + " r11 null rejected", () => rows.R11_parameter_ref_nonnull(null));
        Check(name + " r11 null accepted", (int)rows.R11_parameter_ref_nullable(null), -1);
        RowObject adopted = rows.R11_result_ref();
        Check(name + " r11 result owns one reference", adopted.Refs(), 1);
        Check(name + " r11 field", (int)rows.R11_field_ref.Tag(), 11);
        rows.R11_field_ref = counted;
        Check(name + " r11 field set", (int)rows.R11_field_ref.Tag(), 4);
        RaisesNull(name + " r11 null field rejected", () => rows.R11_field_ref = null);
        Check(name + " r11 element", rows.R11_element_ref().Count, 2);

        RowShared shared = new RowShared(8);
        Check(name + " r12 parameter", (int)rows.R12_parameter_shared_nonnull(shared), 8);
        RaisesNull(name + " r12 null rejected", () => rows.R12_parameter_shared_nonnull(null));
        Check(name + " r12 null accepted", (int)rows.R12_parameter_shared_nullable(null), -1);
        Check(name + " r12 result", (int)rows.R12_result_shared().Tag(), 12);
        Check(name + " r12 field", (int)rows.R12_field_shared.Tag(), 12);
        rows.R12_field_shared = shared;
        Check(name + " r12 field set", (int)rows.R12_field_shared.Tag(), 8);
        RaisesNull(name + " r12 null field rejected", () => rows.R12_field_shared = null);
        Check(name + " r12 element", rows.R12_element_shared().Count, 2);

        result.Dispose();
        adopted.Dispose();
        shared.Dispose();
        counted.Dispose();
        plain.Dispose();
    }

    // A lambda cannot cross a dynamic call, so the callback row is typed per class.
    static void CallbackRows(Rows rows) {
        bool seen = false;
        Check("Rows r13 callback", rows.R13_parameter_callback_nonnull(value => seen = value), 1);
        Check("Rows r13 callback ran", seen, true);
        RaisesNull("Rows r13 null rejected", () => rows.R13_parameter_callback_nonnull(null));
        Check("Rows r13 null accepted", rows.R13_parameter_callback_nullable(null), -1);
        Check("Rows r13 nullable callback", rows.R13_parameter_callback_nullable(value => seen = value), 1);
    }

    static void CallbackTwins(RowTwinsInt rows) {
        bool seen = false;
        Check("RowTwinsInt r13 callback", rows.R13_parameter_callback_nonnull(value => seen = value), 1);
        Check("RowTwinsInt r13 callback ran", seen, true);
        RaisesNull("RowTwinsInt r13 null rejected", () => rows.R13_parameter_callback_nonnull(null));
        Check("RowTwinsInt r13 null accepted", rows.R13_parameter_callback_nullable(null), -1);
        Check("RowTwinsInt r13 nullable callback", rows.R13_parameter_callback_nullable(value => seen = value), 1);
    }

    static void ReceiverGone(string name, dynamic rows) {
        string text = rows.R03_result_text();
        RowValue value = rows.R07_result_value();
        RowPlain kept = rows.R09_result_pointer_kept();
        int[] span = rows.R16_result_span_unkept();
        int? optional = rows.R17_result_int(true);
        rows.Dispose();
        Settle();
        Check(name + " r03 copy outlives the receiver", text, "text");
        Check(name + " r07 copy outlives the receiver", value.Number, 70);
        Check(name + " r09 view keeps its owner", kept.Lanes(), 2);
        Check(name + " r16 copy outlives the receiver", string.Join(",", span), "4,5,6");
        Check(name + " r17 copy outlives the receiver", optional, (int?)17);
        value.Dispose();
        kept.Dispose();
    }

    // Record, vector and array fields copy in and out of plain records only; a template pattern omits them.
    static void OwnedFields(Rows rows) {
        RowValue argument = new RowValue(5);
        rows.R07_field_value = argument;
        Check("Rows r07 field", rows.R07_field_value.Number, 5);
        RaisesNull("Rows r07 null field rejected", () => rows.R07_field_value = null);
        Check("Rows r07 field vector of records", rows.R07_field_values.Count, 0);
        Check("Rows r14 field vector", Join(rows.R14_field_vector), "1,2,3");
        Check("Rows r14 field array", rows.R14_field_array[2], 6);
        RaisesNull("Rows r14 null vector field rejected", () => rows.R14_field_vector = null);
        RaisesNull("Rows r14 null array field rejected", () => rows.R14_field_array = null);
        Check("Rows r14 vector field unchanged", Join(rows.R14_field_vector), "1,2,3");
        Check("Rows r14 array field unchanged", rows.R14_field_array[2], 6);
        argument.Dispose();
    }

    static void SpanType<T>(string name, T[] pattern, Func<T[], bool> matches, Func<T[]> result, Action<T[]> fill) where T : IEquatable<T> {
        Check("r15 span " + name, matches(pattern), true);
        Check("r15 span " + name + " mismatch", matches(new T[4]), false);
        T[] first = result();
        Check("r16 span " + name + " result", string.Join(",", first), string.Join(",", pattern));
        first[0] = default(T);
        Check("r16 span " + name + " result is a copy", result()[0].Equals(pattern[0]), true);
        T[] target = new T[4];
        fill(target);
        Check("r15 mutable span " + name, string.Join(",", target), string.Join(",", pattern));
    }

    static void FreeRows() {
        Check("r02 enum const reference", Fixture.R02_parameter_enumref(RowColor.Green), 20);
        Check("r05 time point saturates", Fixture.R05_result_timepoint_max(), long.MaxValue);

        RowObject counted = new RowObject(4);
        Check("r11 const reference parameter retains", Fixture.R11_parameter_ref_constref(counted), 2);
        RaisesNull("r11 const reference null rejected", () => Fixture.R11_parameter_ref_constref(null));
        Check("r11 const reference released", counted.Refs(), 1);
        counted.Dispose();

        RowStream stream = Fixture.R12_result_shared_abstract(5);
        Check("r12 shared abstract result", stream.Peek(), (int?)5);
        RowStream empty = Fixture.R12_result_shared_abstract(-1);
        Check("r12 shared abstract empty optional", empty.Peek(), null);
        stream.Dispose();
        empty.Dispose();

        Check("r14 vector of unsigned char", Join(Fixture.R14_result_vector_bytes()), "222,173,190,239");
        Check("r17 optional time point parameter", Fixture.R17_parameter_timepoint(123456789L), 123456789L);
        Check("r17 optional time point parameter empty", Fixture.R17_parameter_timepoint(null), -1L);

        RowClock clock = new RowClock();
        clock.R17_field_timepoint = -4200L;
        Check("r17 optional time point field", clock.R17_field_timepoint, (long?)-4200L);
        clock.R17_field_timepoint = null;
        Check("r17 optional time point field cleared", clock.R17_field_timepoint, null);
        clock.Dispose();

        SpanType("schar", new sbyte[] { 1, 2, sbyte.MinValue, 4 }, Fixture.R15_parameter_span_schar, Fixture.R16_result_span_schar, Fixture.R15_parameter_mutablespan_schar);
        SpanType("uchar", new byte[] { 1, 2, 128, 4 }, Fixture.R15_parameter_span_uchar, Fixture.R16_result_span_uchar, Fixture.R15_parameter_mutablespan_uchar);
        SpanType("char", new sbyte[] { 1, 2, sbyte.MinValue, 4 }, Fixture.R15_parameter_span_char, Fixture.R16_result_span_char, Fixture.R15_parameter_mutablespan_char);
        SpanType("short", new short[] { 1, 2, short.MinValue, 4 }, Fixture.R15_parameter_span_short, Fixture.R16_result_span_short, Fixture.R15_parameter_mutablespan_short);
        SpanType("ushort", new ushort[] { 1, 2, 32768, 4 }, Fixture.R15_parameter_span_ushort, Fixture.R16_result_span_ushort, Fixture.R15_parameter_mutablespan_ushort);
        SpanType("uint", new uint[] { 1, 2, 2147483648u, 4 }, Fixture.R15_parameter_span_uint, Fixture.R16_result_span_uint, Fixture.R15_parameter_mutablespan_uint);
        SpanType("long", new int[] { 1, 2, int.MinValue, 4 }, Fixture.R15_parameter_span_long, Fixture.R16_result_span_long, Fixture.R15_parameter_mutablespan_long);
        SpanType("ulong", new uint[] { 1, 2, 2147483648u, 4 }, Fixture.R15_parameter_span_ulong, Fixture.R16_result_span_ulong, Fixture.R15_parameter_mutablespan_ulong);
        SpanType("longlong", new long[] { 1, 2, long.MinValue, 4 }, Fixture.R15_parameter_span_longlong, Fixture.R16_result_span_longlong, Fixture.R15_parameter_mutablespan_longlong);
        SpanType("ulonglong", new ulong[] { 1, 2, 9223372036854775808UL, 4 }, Fixture.R15_parameter_span_ulonglong, Fixture.R16_result_span_ulonglong, Fixture.R15_parameter_mutablespan_ulonglong);
        SpanType("float", new float[] { 1.5f, -2.25f, 1e10f, 4f }, Fixture.R15_parameter_span_float, Fixture.R16_result_span_float, Fixture.R15_parameter_mutablespan_float);
        SpanType("double", new double[] { 1.5, -2.25, 1e10, 4.0 }, Fixture.R15_parameter_span_double, Fixture.R16_result_span_double, Fixture.R15_parameter_mutablespan_double);
    }

    static volatile bool retaining;

    // The argument proxy is unreachable once its handle is read; the delayed native retain lets a finalizer run first.
    [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
    static int ValueArgumentSlow(Rows rows) {
        return rows.R11_parameter_ref_nonnull(new RowObject(6));
    }

    [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
    static int ConstReferenceArgumentSlow() {
        return Fixture.R11_parameter_ref_constref(new RowObject(6));
    }

    [System.Runtime.CompilerServices.MethodImpl(System.Runtime.CompilerServices.MethodImplOptions.NoInlining)]
    static void AddSlow(FixtureRowRefFixtureRowObjectVector references) {
        references.Add(new RowObject(6));
    }

    static void TemporaryArguments() {
        Rows rows = new Rows();
        FixtureRowRefFixtureRowObjectVector references = new FixtureRowRefFixtureRowObjectVector();
        int badValues = 0;
        int badReferences = 0;
        int badElements = 0;
        retaining = true;
        Thread collector = new Thread(() => {
            while (retaining) {
                GC.Collect();
                GC.WaitForPendingFinalizers();
            }
        });
        collector.IsBackground = true;
        collector.Start();
        Fixture.SetRowRetainDelay(20);

        for (int index = 0; index < 10; index++) {
            if (ValueArgumentSlow(rows) != 6) {
                badValues++;
            }

            if (ConstReferenceArgumentSlow() != 2) {
                badReferences++;
            }

            AddSlow(references);
        }

        Fixture.SetRowRetainDelay(0);
        retaining = false;
        collector.Join();

        foreach (RowObject element in references) {
            if (element.Tag() != 6) {
                badElements++;
            }

            element.Dispose();
        }

        Check("r11 temporary argument retained across the call", badValues, 0);
        Check("r11 temporary const reference retained across the call", badReferences, 0);
        Check("r11 temporary vector element retained across the call", badElements, 0);
        references.Dispose();
        rows.Dispose();
        Settle();
    }

    class ScalarOverride : RowScalarDirector {
        public override int R01_directorresult_scalar() {
            return 7;
        }
    }

    class TextOverride : RowTextDirector {
        public override string R03_directorresult_text() {
            return "director";
        }
    }

    class ValueOverride : RowValueDirector {
        public override RowValue R07_directorresult_value() {
            return new RowValue(7);
        }
    }

    static volatile bool collecting;

    // Each override returns a proxy nothing else keeps alive; the delay hook lets a finalizer run before native code reads it.
    static void RunDirector(string label, Func<int> read, int want) {
        int before = Fixture.RowStaleReads();
        int wrong = 0;
        collecting = true;
        Thread collector = new Thread(() => {
            while (collecting) {
                GC.Collect();
                GC.WaitForPendingFinalizers();
            }
        });
        collector.IsBackground = true;
        collector.Start();
        Fixture.SetRowDirectorDelay(2);

        for (int index = 0; index < 1000; index++) {
            if (read() != want) {
                wrong++;
            }
        }

        Fixture.SetRowDirectorDelay(0);
        collecting = false;
        collector.Join();
        Check(label + " wrong results", wrong, 0);
        Check(label + " stale copies", Fixture.RowStaleReads() - before, 0);
    }

    static void Directors() {
        ScalarOverride scalar = new ScalarOverride();
        TextOverride text = new TextOverride();
        ValueOverride value = new ValueOverride();
        RunDirector("r01 director scalar", scalar.ReadScalar, 7);
        RunDirector("r03 director text", text.ReadText, 8);
        RunDirector("r07 director value", value.ReadValue, 7);
        scalar.Dispose();
        text.Dispose();
        value.Dispose();
        Settle();
    }

    public static int Main() {
        int liveObjects = Fixture.RowLiveObjects();
        int livePlains = Fixture.RowLivePlains();

        Rows rows = new Rows();
        ScalarRows("Rows", rows);
        ValueRows("Rows", rows);
        HandleRows("Rows", rows);
        CallbackRows(rows);
        OwnedFields(rows);
        rows.Dispose();
        ReceiverGone("Rows", new Rows());

        RowTwinsInt twins = Fixture.MakeRowTwins();
        ScalarRows("RowTwinsInt", twins);
        ValueRows("RowTwinsInt", twins);
        HandleRows("RowTwinsInt", twins);
        CallbackTwins(twins);
        twins.Dispose();
        ReceiverGone("RowTwinsInt", Fixture.MakeRowTwins());

        FreeRows();
        TemporaryArguments();
        Directors();
        Settle();
        Check("live objects", Fixture.RowLiveObjects(), liveObjects);
        Check("live plains", Fixture.RowLivePlains(), livePlains);
        Console.WriteLine("[cs] failures " + failures);
        return failures;
    }
}
