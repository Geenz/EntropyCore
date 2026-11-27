#include "fixture.h"

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    SWIG_CException_NullReferenceError = -13
};

static int failures = 0;

static void check(const char* label, long long got, long long want) {
    if (got != want) {
        ++failures;
        printf("[c] FAIL %s: got %lld want %lld\n", label, got, want);
    } else {
        printf("[c] ok   %s: %lld\n", label, got);
    }
}

static void checkText(const char* label, const char* got, const char* want) {
    if (got == NULL) {
        ++failures;
        printf("[c] FAIL %s: got NULL want %s\n", label, want);
    } else if (strcmp(got, want) != 0) {
        ++failures;
        printf("[c] FAIL %s: got %s want %s\n", label, got, want);
    } else {
        printf("[c] ok   %s: %s\n", label, got);
    }
}

static int pendingCode(void) {
    fixture_SWIG_CException* pending = fixture_SWIG_CException_get_pending();
    int code = 0;

    if (pending) {
        code = fixture_SWIG_CException_code_get(pending);
        fixture_SWIG_CException_reset_pending();
    }

    return code;
}

static void checkNullRejected(const char* label) {
    check(label, pendingCode(), SWIG_CException_NullReferenceError);
}

static void checkNoPending(const char* label) {
    check(label, pendingCode(), 0);
}

static int callbackRuns = 0;

static void onBool(bool value) {
    if (value) {
        ++callbackRuns;
    }
}

#define ROW_CALL(TYPE, NAME) fixture_##TYPE##_##NAME

/* Rows and RowTwinsInt run the same calls: twins must bind and behave exactly like the plain rows. */
#define ROW_SECTION(TYPE, MAKE) \
    static void section##TYPE(void) { \
        fixture_##TYPE* rows = MAKE; \
        \
        check(#TYPE " r01 parameter", ROW_CALL(TYPE, r01_parameter_int)(rows, 4), 5); \
        check(#TYPE " r01 result", ROW_CALL(TYPE, r01_result_int)(rows), 41); \
        ROW_CALL(TYPE, r01_field_int_set)(rows, 9); \
        check(#TYPE " r01 field", ROW_CALL(TYPE, r01_field_int_get)(rows), 9); \
        fixture_IntVector* numbers = ROW_CALL(TYPE, r01_element_int)(rows); \
        check(#TYPE " r01 element", fixture_IntVector_get(numbers, 2), 3); \
        \
        check(#TYPE " r02 parameter enum", ROW_CALL(TYPE, r02_parameter_enum)(rows, fixture_RowColor_Green), 20); \
        check(#TYPE " r02 parameter byte", ROW_CALL(TYPE, r02_parameter_byte)(rows, (unsigned char)200), 200); \
        check(#TYPE " r02 result enum", ROW_CALL(TYPE, r02_result_enum)(rows), fixture_RowColor_Green); \
        check(#TYPE " r02 result byte", ROW_CALL(TYPE, r02_result_byte)(rows), 0xab); \
        ROW_CALL(TYPE, r02_field_enum_set)(rows, fixture_RowColor_Green); \
        check(#TYPE " r02 field", ROW_CALL(TYPE, r02_field_enum_get)(rows), fixture_RowColor_Green); \
        fixture_FixtureRowColorVector* colors = ROW_CALL(TYPE, r02_element_enum)(rows); \
        check(#TYPE " r02 element enum", (long long)fixture_FixtureRowColorVector_size(colors), 2); \
        fixture_StdByteVector* bytes = ROW_CALL(TYPE, r02_element_byte)(rows); \
        check(#TYPE " r02 element byte", (long long)fixture_StdByteVector_size(bytes), 2); \
        \
        check(#TYPE " r03 parameter", ROW_CALL(TYPE, r03_parameter_text)(rows, "abc"), 3); \
        const char* text = ROW_CALL(TYPE, r03_result_text)(rows); \
        const char* textAgain = ROW_CALL(TYPE, r03_result_text)(rows); \
        checkText(#TYPE " r03 result held across a second call", text, "text"); \
        check(#TYPE " r03 results are distinct", text != textAgain, 1); \
        free((void*)textAgain); \
        ROW_CALL(TYPE, r03_field_text_set)(rows, "changed"); \
        const char* fieldText = ROW_CALL(TYPE, r03_field_text_get)(rows); \
        checkText(#TYPE " r03 field", fieldText, "changed"); \
        free((void*)fieldText); \
        fixture_StdBasicStringCharVector* texts = ROW_CALL(TYPE, r03_element_text)(rows); \
        check(#TYPE " r03 element", (long long)fixture_StdBasicStringCharVector_size(texts), 2); \
        fixture_StdBasicStringCharVector_delete(texts); \
        \
        check(#TYPE " r04 parameter view", ROW_CALL(TYPE, r04_parameter_view)(rows, "abcd"), 4); \
        check(#TYPE " r04 parameter text", ROW_CALL(TYPE, r04_parameter_cstring_nonnull)(rows, "ab"), 2); \
        ROW_CALL(TYPE, r04_parameter_cstring_nonnull)(rows, NULL); \
        checkNullRejected(#TYPE " r04 null rejected"); \
        check(#TYPE " r04 null accepted", ROW_CALL(TYPE, r04_parameter_cstring_nullable)(rows, NULL), -1); \
        checkNoPending(#TYPE " r04 nullable no exception"); \
        const char* view = ROW_CALL(TYPE, r04_result_view)(rows); \
        checkText(#TYPE " r04 result", view, "view"); \
        free((void*)view); \
        \
        check(#TYPE " r05 parameter duration", ROW_CALL(TYPE, r05_parameter_duration)(rows, 1500), 1500); \
        check(#TYPE " r05 parameter time point", ROW_CALL(TYPE, r05_parameter_timepoint)(rows, 2000000000LL), 2000000000LL); \
        check(#TYPE " r05 result duration", ROW_CALL(TYPE, r05_result_duration)(rows), 1500); \
        check(#TYPE " r05 result time point", ROW_CALL(TYPE, r05_result_timepoint)(rows), 2000000000LL); \
        ROW_CALL(TYPE, r05_field_duration_set)(rows, 300); \
        check(#TYPE " r05 field duration", ROW_CALL(TYPE, r05_field_duration_get)(rows), 300); \
        ROW_CALL(TYPE, r05_field_timepoint_set)(rows, -5000000000LL); \
        check(#TYPE " r05 field time point", ROW_CALL(TYPE, r05_field_timepoint_get)(rows), -5000000000LL); \
        \
        fixture_StdChronoTimePointStdChronoSystemClockOptional* due = ROW_CALL(TYPE, r06_element_timepoint)(rows, true); \
        fixture_StdChronoTimePointStdChronoSystemClockOptional* none = ROW_CALL(TYPE, r06_element_timepoint)(rows, false); \
        check(#TYPE " r06 empty", none->has, 0); \
        free(none); \
        \
        fixture_RowValue* argument = fixture_RowValue_new(5); \
        check(#TYPE " r07 parameter value", ROW_CALL(TYPE, r07_parameter_value)(rows, argument), 5); \
        check(#TYPE " r07 parameter const reference", ROW_CALL(TYPE, r07_parameter_constref)(rows, argument), 5); \
        fixture_RowValue* value = ROW_CALL(TYPE, r07_result_value)(rows); \
        fixture_RowValue* valueAgain = ROW_CALL(TYPE, r07_result_value)(rows); \
        check(#TYPE " r07 results are distinct", value != valueAgain, 1); \
        fixture_RowValue_delete(valueAgain); \
        fixture_RowValue* constref = ROW_CALL(TYPE, r07_result_constref)(rows); \
        check(#TYPE " r07 const reference result", fixture_RowValue_number_get(constref), 71); \
        fixture_RowValue_delete(constref); \
        fixture_FixtureRowValueVector* values = ROW_CALL(TYPE, r07_element_value)(rows); \
        check(#TYPE " r07 element", (long long)fixture_FixtureRowValueVector_size(values), 2); \
        \
        fixture_RowPlain* plain = fixture_RowPlain_new(3); \
        check(#TYPE " r08 pointer", ROW_CALL(TYPE, r08_parameter_pointer_nonnull)(rows, plain), 3); \
        ROW_CALL(TYPE, r08_parameter_pointer_nonnull)(rows, NULL); \
        checkNullRejected(#TYPE " r08 null rejected"); \
        check(#TYPE " r08 null accepted", ROW_CALL(TYPE, r08_parameter_pointer_nullable)(rows, NULL), -1); \
        checkNoPending(#TYPE " r08 nullable no exception"); \
        check(#TYPE " r08 reference", ROW_CALL(TYPE, r08_parameter_reference)(rows, plain), 3); \
        ROW_CALL(TYPE, r08_parameter_reference)(rows, NULL); \
        checkNullRejected(#TYPE " r08 null reference rejected"); \
        fixture_RowPlain_delete(plain); \
        \
        fixture_RowPlain* kept = ROW_CALL(TYPE, r09_result_pointer_kept)(rows); \
        fixture_RowPlain* keptAgain = ROW_CALL(TYPE, r09_result_reference_kept)(rows); \
        check(#TYPE " r09 view while the owner lives", fixture_RowPlain_lanes(kept), 2); \
        check(#TYPE " r09 reference view", fixture_RowPlain_lanes(keptAgain), 2); \
        \
        fixture_RowObject* object = fixture_RowObject_new(4); \
        check(#TYPE " r10 pointer", ROW_CALL(TYPE, r10_parameter_pointer_nonnull)(rows, object), 4); \
        ROW_CALL(TYPE, r10_parameter_pointer_nonnull)(rows, NULL); \
        checkNullRejected(#TYPE " r10 null rejected"); \
        check(#TYPE " r10 null accepted", ROW_CALL(TYPE, r10_parameter_pointer_nullable)(rows, NULL), -1); \
        checkNoPending(#TYPE " r10 nullable no exception"); \
        check(#TYPE " r10 reference", ROW_CALL(TYPE, r10_parameter_reference)(rows, object), 4); \
        ROW_CALL(TYPE, r10_parameter_reference)(rows, NULL); \
        checkNullRejected(#TYPE " r10 null reference rejected"); \
        fixture_RowObject* counted = ROW_CALL(TYPE, r10_result_pointer)(rows); \
        check(#TYPE " r10 result retained", fixture_RowObject_refs(counted), 2); \
        fixture_RowObject* countedAgain = ROW_CALL(TYPE, r10_result_reference)(rows); \
        check(#TYPE " r10 reference result retained", fixture_RowObject_refs(countedAgain), 3); \
        fixture_RowObject_delete(countedAgain); \
        \
        check(#TYPE " r11 parameter", ROW_CALL(TYPE, r11_parameter_ref_nonnull)(rows, object), 4); \
        ROW_CALL(TYPE, r11_parameter_ref_nonnull)(rows, NULL); \
        checkNullRejected(#TYPE " r11 null rejected"); \
        check(#TYPE " r11 null accepted", ROW_CALL(TYPE, r11_parameter_ref_nullable)(rows, NULL), -1); \
        checkNoPending(#TYPE " r11 nullable no exception"); \
        fixture_RowObject* adopted = ROW_CALL(TYPE, r11_result_ref)(rows); \
        check(#TYPE " r11 result owns one reference", fixture_RowObject_refs(adopted), 1); \
        fixture_RowObject_delete(adopted); \
        ROW_CALL(TYPE, r11_field_ref_set)(rows, object); \
        fixture_RowObject* fieldObject = ROW_CALL(TYPE, r11_field_ref_get)(rows); \
        check(#TYPE " r11 field", fixture_RowObject_tag(fieldObject), 4); \
        fixture_RowObject_delete(fieldObject); \
        ROW_CALL(TYPE, r11_field_ref_set)(rows, NULL); \
        checkNullRejected(#TYPE " r11 null field rejected"); \
        fixture_FixtureRowRefFixtureRowObjectVector* references = ROW_CALL(TYPE, r11_element_ref)(rows); \
        check(#TYPE " r11 element", (long long)fixture_FixtureRowRefFixtureRowObjectVector_size(references), 2); \
        fixture_RowObject* firstReference = fixture_FixtureRowRefFixtureRowObjectVector_get(references, 0); \
        check(#TYPE " r11 element refs", fixture_RowObject_refs(firstReference), 2); \
        fixture_FixtureRowRefFixtureRowObjectVector_delete(references); \
        check(#TYPE " r11 element survives its vector", fixture_RowObject_tag(firstReference), 1); \
        fixture_RowObject_delete(firstReference); \
        \
        fixture_RowShared* shared = fixture_RowShared_new(8); \
        check(#TYPE " r12 parameter", ROW_CALL(TYPE, r12_parameter_shared_nonnull)(rows, shared), 8); \
        ROW_CALL(TYPE, r12_parameter_shared_nonnull)(rows, NULL); \
        checkNullRejected(#TYPE " r12 null rejected"); \
        check(#TYPE " r12 null accepted", ROW_CALL(TYPE, r12_parameter_shared_nullable)(rows, NULL), -1); \
        checkNoPending(#TYPE " r12 nullable no exception"); \
        fixture_RowShared* sharedResult = ROW_CALL(TYPE, r12_result_shared)(rows); \
        check(#TYPE " r12 result", fixture_RowShared_tag(sharedResult), 12); \
        fixture_RowShared_delete(sharedResult); \
        ROW_CALL(TYPE, r12_field_shared_set)(rows, shared); \
        fixture_RowShared* sharedField = ROW_CALL(TYPE, r12_field_shared_get)(rows); \
        check(#TYPE " r12 field", fixture_RowShared_tag(sharedField), 8); \
        fixture_RowShared_delete(sharedField); \
        ROW_CALL(TYPE, r12_field_shared_set)(rows, NULL); \
        checkNullRejected(#TYPE " r12 null field rejected"); \
        fixture_StdSharedPtrFixtureRowSharedVector* sharedItems = ROW_CALL(TYPE, r12_element_shared)(rows); \
        check(#TYPE " r12 element", (long long)fixture_StdSharedPtrFixtureRowSharedVector_size(sharedItems), 2); \
        fixture_StdSharedPtrFixtureRowSharedVector_delete(sharedItems); \
        fixture_RowShared_delete(shared); \
        \
        callbackRuns = 0; \
        check(#TYPE " r13 callback", ROW_CALL(TYPE, r13_parameter_callback_nonnull)(rows, onBool), 1); \
        check(#TYPE " r13 callback ran", callbackRuns, 1); \
        ROW_CALL(TYPE, r13_parameter_callback_nonnull)(rows, NULL); \
        checkNullRejected(#TYPE " r13 null rejected"); \
        check(#TYPE " r13 null accepted", ROW_CALL(TYPE, r13_parameter_callback_nullable)(rows, NULL), -1); \
        checkNoPending(#TYPE " r13 nullable no exception"); \
        check(#TYPE " r13 nullable callback", ROW_CALL(TYPE, r13_parameter_callback_nullable)(rows, onBool), 1); \
        \
        check(#TYPE " r14 parameter vector", ROW_CALL(TYPE, r14_parameter_vector)(rows, numbers), 6); \
        fixture_IntVector* resultVector = ROW_CALL(TYPE, r14_result_vector)(rows); \
        fixture_Int3Array* triple = ROW_CALL(TYPE, r14_result_array)(rows); \
        check(#TYPE " r14 result array", fixture_Int3Array_get(triple, 0), 7); \
        check(#TYPE " r14 parameter array", ROW_CALL(TYPE, r14_parameter_array)(rows, triple), 24); \
        fixture_Int3Array_delete(triple); \
        \
        int spanNumbers[3] = {1, 2, 3}; \
        VolarySpanView spanView = {spanNumbers, 3}; \
        check(#TYPE " r15 span", ROW_CALL(TYPE, r15_parameter_span)(rows, &spanView), 6); \
        ROW_CALL(TYPE, r15_parameter_mutablespan)(rows, &spanView); \
        check(#TYPE " r15 mutable span written", spanNumbers[2], 7); \
        unsigned char spanBytes[2] = {1, 2}; \
        VolarySpanView byteView = {spanBytes, 2}; \
        check(#TYPE " r15 byte span", ROW_CALL(TYPE, r15_parameter_bytespan)(rows, &byteView), 3); \
        \
        VolarySpanView* keptSpan = ROW_CALL(TYPE, r16_result_span_kept)(rows); \
        VolarySpanView* keptSpanAgain = ROW_CALL(TYPE, r16_result_span_kept)(rows); \
        check(#TYPE " r16 view held across a second call", ((const int*)keptSpan->data)[0], 4); \
        check(#TYPE " r16 view size", (long long)keptSpanAgain->size, 3); \
        fixture_VolarySpanView_delete(keptSpanAgain); \
        fixture_VolarySpanView_delete(keptSpan); \
        VolarySpanView* keptBytes = ROW_CALL(TYPE, r16_result_bytespan_kept)(rows); \
        check(#TYPE " r16 byte view", ((const unsigned char*)keptBytes->data)[0], 0xde); \
        fixture_VolarySpanView_delete(keptBytes); \
        \
        fixture_IntOptional present = {1, 9}; \
        check(#TYPE " r17 parameter", ROW_CALL(TYPE, r17_parameter_int)(rows, &present), 9); \
        check(#TYPE " r17 parameter empty", ROW_CALL(TYPE, r17_parameter_int)(rows, NULL), -1); \
        check(#TYPE " r17 parameter value", ROW_CALL(TYPE, r17_parameter_value)(rows, argument), 5); \
        check(#TYPE " r17 parameter value empty", ROW_CALL(TYPE, r17_parameter_value)(rows, NULL), -1); \
        fixture_IntOptional* optional = ROW_CALL(TYPE, r17_result_int)(rows, true); \
        fixture_IntOptional* optionalEmpty = ROW_CALL(TYPE, r17_result_int)(rows, false); \
        check(#TYPE " r17 empty result", optionalEmpty->has, 0); \
        free(optionalEmpty); \
        fixture_FixtureRowColorOptional* optionalColor = ROW_CALL(TYPE, r17_result_enum)(rows, true); \
        check(#TYPE " r17 enum", optionalColor->value, fixture_RowColor_Green); \
        free(optionalColor); \
        fixture_StdByteOptional* optionalByte = ROW_CALL(TYPE, r17_result_byte)(rows, true); \
        check(#TYPE " r17 byte", optionalByte->value, 0x11); \
        free(optionalByte); \
        const char* optionalText = ROW_CALL(TYPE, r17_result_text)(rows, true); \
        checkText(#TYPE " r17 text", optionalText, "seventeen"); \
        free((void*)optionalText); \
        check(#TYPE " r17 text empty", ROW_CALL(TYPE, r17_result_text)(rows, false) == NULL, 1); \
        fixture_RowValue* optionalValue = ROW_CALL(TYPE, r17_result_value)(rows, true); \
        check(#TYPE " r17 value", fixture_RowValue_number_get(optionalValue), 17); \
        fixture_RowValue_delete(optionalValue); \
        check(#TYPE " r17 value empty", ROW_CALL(TYPE, r17_result_value)(rows, false) == NULL, 1); \
        ROW_CALL(TYPE, r17_field_int_set)(rows, &present); \
        fixture_IntOptional* fieldOptional = ROW_CALL(TYPE, r17_field_int_get)(rows); \
        check(#TYPE " r17 field", fieldOptional->value, 9); \
        free(fieldOptional); \
        ROW_CALL(TYPE, r17_field_text_set)(rows, "note"); \
        const char* fieldNote = ROW_CALL(TYPE, r17_field_text_get)(rows); \
        checkText(#TYPE " r17 field text", fieldNote, "note"); \
        free((void*)fieldNote); \
        \
        check(#TYPE " r18 element int", ROW_CALL(TYPE, r18_element_int)(rows, numbers), 6); \
        check(#TYPE " r18 element enum", ROW_CALL(TYPE, r18_element_enum)(rows, colors), 3); \
        check(#TYPE " r18 element byte", ROW_CALL(TYPE, r18_element_byte)(rows, bytes), 201); \
        check(#TYPE " r18 element value", ROW_CALL(TYPE, r18_element_value)(rows, values), 3); \
        \
        void* opaque = ROW_CALL(TYPE, r19_result_opaque)(rows); \
        check(#TYPE " r19 opaque round trip", ROW_CALL(TYPE, r19_parameter_opaque)(rows, opaque), 1); \
        \
        fixture_##TYPE##_delete(rows); \
        checkText(#TYPE " r03 copy outlives the receiver", text, "text"); \
        check(#TYPE " r06 copy outlives the receiver", due->value, 3000000000LL); \
        check(#TYPE " r07 copy outlives the receiver", fixture_RowValue_number_get(value), 70); \
        check(#TYPE " r10 counted result outlives the receiver", fixture_RowObject_tag(counted), 10); \
        check(#TYPE " r14 copy outlives the receiver", fixture_IntVector_get(resultVector, 2), 9); \
        check(#TYPE " r17 copy outlives the receiver", optional->value, 17); \
        free((void*)text); \
        free(due); \
        free(optional); \
        fixture_RowValue_delete(value); \
        fixture_RowObject_delete(counted); \
        fixture_IntVector_delete(resultVector); \
        fixture_IntVector_delete(numbers); \
        fixture_FixtureRowColorVector_delete(colors); \
        fixture_StdByteVector_delete(bytes); \
        fixture_FixtureRowValueVector_delete(values); \
        fixture_RowValue_delete(argument); \
        fixture_RowObject_delete(object); \
    }

ROW_SECTION(Rows, fixture_Rows_new())
ROW_SECTION(RowTwinsInt, fixture_makeRowTwins())

/* Record, vector and array fields copy in and out of plain records only; a template pattern omits them. */
static void sectionOwnedFields(void) {
    fixture_Rows* rows = fixture_Rows_new();
    fixture_RowValue* argument = fixture_RowValue_new(5);

    fixture_Rows_r07_field_value_set(rows, argument);
    fixture_RowValue* fieldValue = fixture_Rows_r07_field_value_get(rows);
    check("Rows r07 field", fixture_RowValue_number_get(fieldValue), 5);
    fixture_RowValue_delete(fieldValue);
    fixture_Rows_r07_field_value_set(rows, NULL);
    checkNullRejected("Rows r07 null field rejected");
    fixture_FixtureRowValueVector* fieldValues = fixture_Rows_r07_field_values_get(rows);
    check("Rows r07 field vector of records", (long long)fixture_FixtureRowValueVector_size(fieldValues), 0);
    fixture_FixtureRowValueVector_delete(fieldValues);

    fixture_IntVector* fieldVector = fixture_Rows_r14_field_vector_get(rows);
    check("Rows r14 field vector", (long long)fixture_IntVector_size(fieldVector), 3);
    fixture_IntVector_delete(fieldVector);
    fixture_Int3Array* fieldArray = fixture_Rows_r14_field_array_get(rows);
    check("Rows r14 field array", fixture_Int3Array_get(fieldArray, 2), 6);
    fixture_Int3Array_set(fieldArray, 2, 61);
    fixture_Rows_r14_field_array_set(rows, fieldArray);
    fixture_Int3Array_delete(fieldArray);
    fieldArray = fixture_Rows_r14_field_array_get(rows);
    check("Rows r14 field array setter wrote back", fixture_Int3Array_get(fieldArray, 2), 61);
    fixture_Int3Array_delete(fieldArray);

    fixture_RowValue_delete(argument);
    fixture_Rows_delete(rows);
}

#define SPAN_ROW(MATCHES, FILL, TYPE, FIRST, SECOND, THIRD) \
    { \
        TYPE pattern[4] = {(TYPE)(FIRST), (TYPE)(SECOND), (TYPE)(THIRD), (TYPE)4}; \
        TYPE wrong[4] = {(TYPE)0, (TYPE)0, (TYPE)0, (TYPE)0}; \
        TYPE target[4] = {(TYPE)0, (TYPE)0, (TYPE)0, (TYPE)0}; \
        VolarySpanView patternView = {pattern, 4}; \
        VolarySpanView wrongView = {wrong, 4}; \
        VolarySpanView targetView = {target, 4}; \
        check(#MATCHES, MATCHES(&patternView), 1); \
        check(#MATCHES " mismatch", MATCHES(&wrongView), 0); \
        FILL(&targetView); \
        check(#FILL, memcmp(target, pattern, sizeof(pattern)), 0); \
    }

/* Free rows: shapes whose outcome does not depend on an owner. */
static void sectionFreeRows(void) {
    check("r02 enum const reference", fixture_r02_parameter_enumref(fixture_RowColor_Green), 20);
    check("r05 time point saturates", fixture_r05_result_timepoint_max(), LLONG_MAX);

    fixture_RowObject* object = fixture_RowObject_new(4);
    check("r11 const reference parameter retains", fixture_r11_parameter_ref_constref(object), 2);
    fixture_r11_parameter_ref_constref(NULL);
    checkNullRejected("r11 const reference null rejected");
    check("r11 const reference released", fixture_RowObject_refs(object), 1);
    fixture_RowObject_delete(object);

    fixture_RowStream* streamFive = fixture_r12_result_shared_abstract(5);
    fixture_RowStream* streamEmpty = fixture_r12_result_shared_abstract(-1);
    fixture_IntOptional* peeked = fixture_RowStream_peek(streamFive);
    fixture_IntOptional* peekedEmpty = fixture_RowStream_peek(streamEmpty);
    check("r12 shared abstract result", peeked->value, 5);
    check("r12 shared abstract empty optional", peekedEmpty->has, 0);
    free(peekedEmpty);
    free(peeked);
    fixture_RowStream_delete(streamEmpty);
    fixture_RowStream_delete(streamFive);

    fixture_UnsignedCharVector* bytes = fixture_r14_result_vector_bytes();
    check("r14 vector of unsigned char", fixture_UnsignedCharVector_get(bytes, 3), 0xef);
    fixture_UnsignedCharVector_delete(bytes);

    fixture_StdChronoTimePointStdChronoSteadyClockOptional due = {1, 123456789};
    check("r17 optional time point parameter", fixture_r17_parameter_timepoint(&due), 123456789);
    check("r17 optional time point parameter empty", fixture_r17_parameter_timepoint(NULL), -1);

    fixture_RowClock* clock = fixture_RowClock_new();
    fixture_StdChronoTimePointStdChronoSystemClockOptional accessed = {1, -4200};
    fixture_RowClock_r17_field_timepoint_set(clock, &accessed);
    fixture_StdChronoTimePointStdChronoSystemClockOptional* stamp = fixture_RowClock_r17_field_timepoint_get(clock);
    check("r17 optional time point field", stamp->value, -4200);
    free(stamp);
    fixture_RowClock_r17_field_timepoint_set(clock, NULL);
    stamp = fixture_RowClock_r17_field_timepoint_get(clock);
    check("r17 optional time point field cleared", stamp->has, 0);
    free(stamp);
    fixture_RowClock_delete(clock);

    SPAN_ROW(fixture_r15_parameter_span_schar, fixture_r15_parameter_mutablespan_schar, signed char, 1, 2, SCHAR_MIN)
    SPAN_ROW(fixture_r15_parameter_span_uchar, fixture_r15_parameter_mutablespan_uchar, unsigned char, 1, 2, 128)
    SPAN_ROW(fixture_r15_parameter_span_char, fixture_r15_parameter_mutablespan_char, char, 1, 2, CHAR_MIN)
    SPAN_ROW(fixture_r15_parameter_span_short, fixture_r15_parameter_mutablespan_short, short, 1, 2, SHRT_MIN)
    SPAN_ROW(fixture_r15_parameter_span_ushort, fixture_r15_parameter_mutablespan_ushort, unsigned short, 1, 2, 32768)
    SPAN_ROW(fixture_r15_parameter_span_uint, fixture_r15_parameter_mutablespan_uint, unsigned int, 1, 2, 2147483648u)
    SPAN_ROW(fixture_r15_parameter_span_long, fixture_r15_parameter_mutablespan_long, long, 1, 2, LONG_MIN)
    SPAN_ROW(fixture_r15_parameter_span_ulong, fixture_r15_parameter_mutablespan_ulong, unsigned long, 1, 2, 2147483648ul)
    SPAN_ROW(fixture_r15_parameter_span_longlong, fixture_r15_parameter_mutablespan_longlong, long long, 1, 2, LLONG_MIN)
    SPAN_ROW(fixture_r15_parameter_span_ulonglong, fixture_r15_parameter_mutablespan_ulonglong, unsigned long long, 1, 2,
             9223372036854775808ull)
    SPAN_ROW(fixture_r15_parameter_span_float, fixture_r15_parameter_mutablespan_float, float, 1.5f, -2.25f, 1e10f)
    SPAN_ROW(fixture_r15_parameter_span_double, fixture_r15_parameter_mutablespan_double, double, 1.5, -2.25, 1e10)
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);

    int liveObjects = fixture_rowLiveObjects();
    int livePlains = fixture_rowLivePlains();

    sectionRows();
    sectionRowTwinsInt();
    sectionOwnedFields();
    sectionFreeRows();

    check("live objects", fixture_rowLiveObjects(), liveObjects);
    check("live plains", fixture_rowLivePlains(), livePlains);
    printf("[c] failures %d\n", failures);
    return failures;
}
