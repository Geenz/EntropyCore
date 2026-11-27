#include "fixture.h"

int main(void)
{
    unsigned char value = (unsigned char)255;
    fixture_ByteSource* source = fixture_ByteSource_new();
    VolarySpanView* span = fixture_ByteSource_bytes(source);
    fixture_StdByteVector* vector = fixture_StdByteVector_new();
    if (fixture_echoByte(value) != value || !source || !span || span->size != 3 ||
        ((const unsigned char*)span->data)[2] != 255 || fixture_sumBytes(span) != 258 || !vector) {
        return 1;
    }

    fixture_StdByteVector_push_back(vector, value);
    fixture_StdByteVector_push_back(vector, (unsigned char)1);
    fixture_StdByteVector_push_back(vector, (unsigned char)2);
    fixture_StdByteVector_push_back(vector, (unsigned char)3);
    fixture_StdByteVector* copy = fixture_echoBytes(vector);
    if (!copy || fixture_StdByteVector_size(copy) != 4 || fixture_StdByteVector_get(copy, 0) != value ||
        fixture_StdByteVector_get(copy, 1) != (unsigned char)1 ||
        fixture_StdByteVector_get(copy, 2) != (unsigned char)2 ||
        fixture_StdByteVector_get(copy, 3) != (unsigned char)3)
        return 2;
    fixture_StdByteVector_set(copy, 1, (unsigned char)128);
    if (fixture_StdByteVector_get(copy, 1) != (unsigned char)128) return 4;
    (void)fixture_StdByteVector_get(copy, 99);
    if (!fixture_SWIG_CException_get_pending()) return 5;
    fixture_SWIG_CException_reset_pending();
    fixture_StdByteVector_set(copy, 99, value);
    if (!fixture_SWIG_CException_get_pending()) return 6;
    fixture_SWIG_CException_reset_pending();
    fixture_replaceBytes(copy);
    if (fixture_StdByteVector_size(copy) != 3 || fixture_StdByteVector_get(copy, 2) != (unsigned char)7)
        return 3;
    fixture_FixtureSignedSampleVector* signedValues = fixture_signedSamples();
    fixture_FixtureUnsignedSampleVector* unsignedValues = fixture_unsignedSamples();
    if (!signedValues || !unsignedValues || fixture_FixtureSignedSampleVector_size(signedValues) != 4 ||
        fixture_FixtureSignedSampleVector_get(signedValues, 0) != fixture_SignedSample_Low ||
        fixture_FixtureSignedSampleVector_get(signedValues, 1) != fixture_SignedSample_High ||
        fixture_FixtureUnsignedSampleVector_size(unsignedValues) != 4 ||
        fixture_FixtureUnsignedSampleVector_get(unsignedValues, 0) != fixture_UnsignedSample_High ||
        fixture_FixtureUnsignedSampleVector_get(unsignedValues, 1) != fixture_UnsignedSample_Low)
        return 7;
    fixture_FixtureSignedSampleVector_set(signedValues, 1, fixture_SignedSample_Low);
    fixture_FixtureUnsignedSampleVector_set(unsignedValues, 1, fixture_UnsignedSample_High);
    if (fixture_FixtureSignedSampleVector_get(signedValues, 1) != fixture_SignedSample_Low ||
        fixture_FixtureUnsignedSampleVector_get(unsignedValues, 1) != fixture_UnsignedSample_High)
        return 8;
    (void)fixture_FixtureSignedSampleVector_get(signedValues, 99);
    if (!fixture_SWIG_CException_get_pending()) return 9;
    fixture_SWIG_CException_reset_pending();
    fixture_FixtureUnsignedSampleVector_set(unsignedValues, 99, fixture_UnsignedSample_Low);
    if (!fixture_SWIG_CException_get_pending()) return 10;
    fixture_SWIG_CException_reset_pending();
    fixture_FixtureSignedSampleVector_delete(signedValues);
    fixture_FixtureUnsignedSampleVector_delete(unsignedValues);
    fixture_StdByteVector_delete(copy);
    fixture_StdByteVector_delete(vector);
    fixture_VolarySpanView_delete(span);
    fixture_ByteSource_delete(source);
    return 0;
}
