#include "BindingMatrix.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <mutex>
#include <set>
#include <thread>

namespace fixture {
namespace {
std::mutex sRegistryMutex;
std::set<const RowValue*> sValues;
std::set<const RowObject*> sObjects;
std::set<const RowPlain*> sPlains;
std::atomic<int> sStaleReads{0};
std::atomic<int> sDirectorDelay{0};
std::atomic<int> sRetainDelay{0};

void pauseFor(const std::atomic<int>& delay) {
    const int milliseconds = delay.load();

    if (milliseconds > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
    }
}

class RowStreamImpl final : public RowStream {
public:
    explicit RowStreamImpl(int seed) : _seed(seed) {}

    std::optional<int> peek() const override {
        if (_seed < 0) {
            return std::nullopt;
        }

        return _seed;
    }

private:
    int _seed;
};

template<class Scalar>
constexpr std::array<Scalar, 4> spanPattern() {
    return {Scalar(1), Scalar(2), std::numeric_limits<Scalar>::min(), Scalar(4)};
}

template<>
constexpr std::array<unsigned char, 4> spanPattern<unsigned char>() {
    return {1, 2, 128, 4};
}

template<>
constexpr std::array<unsigned short, 4> spanPattern<unsigned short>() {
    return {1, 2, 32768, 4};
}

template<>
constexpr std::array<unsigned int, 4> spanPattern<unsigned int>() {
    return {1, 2, 2147483648u, 4};
}

template<>
constexpr std::array<unsigned long, 4> spanPattern<unsigned long>() {
    return {1, 2, 2147483648ul, 4};
}

template<>
constexpr std::array<unsigned long long, 4> spanPattern<unsigned long long>() {
    return {1, 2, 9223372036854775808ull, 4};
}

template<>
constexpr std::array<float, 4> spanPattern<float>() {
    return {1.5f, -2.25f, 1e10f, 4.0f};
}

template<>
constexpr std::array<double, 4> spanPattern<double>() {
    return {1.5, -2.25, 1e10, 4.0};
}

template<class Scalar>
bool matchesPattern(std::span<const Scalar> values) {
    constexpr std::array<Scalar, 4> pattern = spanPattern<Scalar>();
    return values.size() == pattern.size() && std::equal(values.begin(), values.end(), pattern.begin());
}

template<class Scalar>
void fillPattern(std::span<Scalar> values) {
    constexpr std::array<Scalar, 4> pattern = spanPattern<Scalar>();

    for (size_t index = 0; index < values.size() && index < pattern.size(); ++index) {
        values[index] = pattern[index];
    }
}

template<class Scalar>
std::span<const Scalar> patternSpan() {
    static constexpr std::array<Scalar, 4> pattern = spanPattern<Scalar>();
    return std::span<const Scalar>(pattern);
}

bool isLiveValue(const RowValue* value) {
    std::lock_guard<std::mutex> guard(sRegistryMutex);
    return sValues.contains(value);
}

std::chrono::system_clock::time_point secondsAfterEpoch(int seconds) {
    return std::chrono::system_clock::time_point(
        std::chrono::duration_cast<std::chrono::system_clock::duration>(std::chrono::seconds(seconds)));
}
}  // namespace

int rowLiveObjects() {
    std::lock_guard<std::mutex> guard(sRegistryMutex);
    return static_cast<int>(sObjects.size());
}

int rowLivePlains() {
    std::lock_guard<std::mutex> guard(sRegistryMutex);
    return static_cast<int>(sPlains.size());
}

int rowStaleReads() {
    return sStaleReads.load();
}

void setRowDirectorDelay(int milliseconds) {
    sDirectorDelay.store(milliseconds);
}

void setRowRetainDelay(int milliseconds) {
    sRetainDelay.store(milliseconds);
}

RowValue::RowValue(int initial) : number(initial) {
    std::lock_guard<std::mutex> guard(sRegistryMutex);
    sValues.insert(this);
}

RowValue::RowValue(const RowValue& other) {
    if (!isLiveValue(&other)) {
        ++sStaleReads;
        number = -1;
    } else {
        number = other.number;
    }

    std::lock_guard<std::mutex> guard(sRegistryMutex);
    sValues.insert(this);
}

RowValue& RowValue::operator=(const RowValue& other) {
    pauseFor(sDirectorDelay);

    if (!isLiveValue(&other)) {
        ++sStaleReads;
        number = -1;
        return *this;
    }

    number = other.number;
    return *this;
}

RowValue::~RowValue() noexcept {
    std::lock_guard<std::mutex> guard(sRegistryMutex);
    sValues.erase(this);
}

RowObject::RowObject(int tag) : _tag(tag) {
    std::lock_guard<std::mutex> guard(sRegistryMutex);
    sObjects.insert(this);
}

RowObject::~RowObject() {
    {
        std::lock_guard<std::mutex> guard(sRegistryMutex);
        sObjects.erase(this);
    }

    _refs.store(std::numeric_limits<int>::min() / 2);
}

void RowObject::retain() const noexcept {
    pauseFor(sRetainDelay);
    ++_refs;
}

void RowObject::release() const noexcept {
    if (--_refs == 0) {
        delete this;
    }
}

int RowObject::refs() const {
    return _refs.load();
}

int RowObject::tag() const {
    return _tag;
}

RowPlain::RowPlain(int lanes) : _lanes(lanes) {
    std::lock_guard<std::mutex> guard(sRegistryMutex);
    sPlains.insert(this);
}

RowPlain::~RowPlain() {
    std::lock_guard<std::mutex> guard(sRegistryMutex);
    sPlains.erase(this);
}

int RowPlain::lanes() const {
    return _lanes;
}

RowShared::RowShared(int tag) : _tag(tag) {}

int RowShared::tag() const {
    return _tag;
}

Rows::Rows() : _object(new RowObject(10)) {}

Rows::~Rows() {
    _object->release();
}

int Rows::r01_parameter_int(int value) const {
    return value + 1;
}

int Rows::r01_result_int() const {
    return 41;
}

std::vector<int> Rows::r01_element_int() const {
    return {1, 2, 3};
}

int Rows::r02_parameter_enum(RowColor color) const {
    return static_cast<int>(color) * 10;
}

int Rows::r02_parameter_byte(std::byte value) const {
    return std::to_integer<int>(value);
}

RowColor Rows::r02_result_enum() const {
    return RowColor::Green;
}

std::byte Rows::r02_result_byte() const {
    return std::byte{0xab};
}

std::vector<RowColor> Rows::r02_element_enum() const {
    return {RowColor::Red, RowColor::Green};
}

std::vector<std::byte> Rows::r02_element_byte() const {
    return {std::byte{1}, std::byte{200}};
}

int Rows::r03_parameter_text(std::string text) const {
    return static_cast<int>(text.size());
}

std::string Rows::r03_result_text() const {
    return "text";
}

std::vector<std::string> Rows::r03_element_text() const {
    return {"a", "bc"};
}

int Rows::r04_parameter_view(std::string_view text) const {
    return static_cast<int>(text.size());
}

int Rows::r04_parameter_cstring_nonnull(const char* text) const {
    if (text == nullptr) {
        return -1;
    }

    return static_cast<int>(std::strlen(text));
}

int Rows::r04_parameter_cstring_nullable(const char* text) const {
    if (text == nullptr) {
        return -1;
    }

    return static_cast<int>(std::strlen(text));
}

std::string_view Rows::r04_result_view() const {
    return "view";
}

std::vector<std::string_view> Rows::r04_element_view() const {
    return {"a", "bc"};
}

long long Rows::r05_parameter_duration(std::chrono::milliseconds value) const {
    return value.count();
}

long long Rows::r05_parameter_timepoint(std::chrono::system_clock::time_point value) const {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(value.time_since_epoch()).count();
}

std::chrono::milliseconds Rows::r05_result_duration() const {
    return std::chrono::milliseconds(1500);
}

std::chrono::system_clock::time_point Rows::r05_result_timepoint() const {
    return secondsAfterEpoch(2);
}

std::vector<std::chrono::milliseconds> Rows::r05_element_duration() const {
    return {std::chrono::milliseconds(1), std::chrono::milliseconds(2)};
}

std::optional<std::chrono::milliseconds> Rows::r05_element_optionalduration() const {
    return std::chrono::milliseconds(3);
}

std::optional<std::chrono::system_clock::time_point> Rows::r06_element_timepoint(bool present) const {
    if (!present) {
        return std::nullopt;
    }

    return secondsAfterEpoch(3);
}

int Rows::r07_parameter_value(RowValue value) const {
    return value.number;
}

int Rows::r07_parameter_constref(const RowValue& value) const {
    return value.number;
}

RowValue Rows::r07_result_value() const {
    return RowValue(70);
}

const RowValue& Rows::r07_result_constref() const {
    return _value;
}

std::vector<RowValue> Rows::r07_element_value() const {
    return {RowValue(1), RowValue(2)};
}

int Rows::r08_parameter_pointer_nonnull(RowPlain* plain) const {
    if (plain == nullptr) {
        return -1;
    }

    return plain->lanes();
}

int Rows::r08_parameter_pointer_nullable(RowPlain* plain) const {
    if (plain == nullptr) {
        return -1;
    }

    return plain->lanes();
}

int Rows::r08_parameter_reference(RowPlain& plain) const {
    return plain.lanes();
}

RowPlain* Rows::r09_result_pointer_kept() {
    return &_plain;
}

RowPlain& Rows::r09_result_reference_kept() {
    return _plain;
}

RowPlain* Rows::r09_result_pointer_unkept() {
    return &_plain;
}

int Rows::r10_parameter_pointer_nonnull(RowObject* object) const {
    if (object == nullptr) {
        return -1;
    }

    return object->tag();
}

int Rows::r10_parameter_pointer_nullable(RowObject* object) const {
    if (object == nullptr) {
        return -1;
    }

    return object->tag();
}

int Rows::r10_parameter_reference(RowObject& object) const {
    return object.tag();
}

RowObject* Rows::r10_result_pointer() const {
    return _object;
}

RowObject& Rows::r10_result_reference() const {
    return *_object;
}

int Rows::r11_parameter_ref_nonnull(RowRef<RowObject> object) const {
    if (object.get() == nullptr) {
        return -1;
    }

    return object.get()->tag();
}

int Rows::r11_parameter_ref_nullable(RowRef<RowObject> object) const {
    if (object.get() == nullptr) {
        return -1;
    }

    return object.get()->tag();
}

RowRef<RowObject> Rows::r11_result_ref() const {
    return RowRef<RowObject>(new RowObject(11));
}

std::vector<RowRef<RowObject>> Rows::r11_element_ref() const {
    std::vector<RowRef<RowObject>> references;
    references.emplace_back(new RowObject(1));
    references.emplace_back(new RowObject(2));
    return references;
}

std::optional<RowRef<RowObject>> Rows::r11_element_optional() const {
    return RowRef<RowObject>(new RowObject(11));
}

int Rows::r12_parameter_shared_nonnull(std::shared_ptr<RowShared> shared) const {
    if (!shared) {
        return -1;
    }

    return shared->tag();
}

int Rows::r12_parameter_shared_nullable(std::shared_ptr<RowShared> shared) const {
    if (!shared) {
        return -1;
    }

    return shared->tag();
}

std::shared_ptr<RowShared> Rows::r12_result_shared() const {
    return std::make_shared<RowShared>(12);
}

std::vector<std::shared_ptr<RowShared>> Rows::r12_element_shared() const {
    return {std::make_shared<RowShared>(1), std::make_shared<RowShared>(2)};
}

int Rows::r13_parameter_callback_nonnull(std::function<void(bool)> callback) const {
    if (!callback) {
        return -1;
    }

    callback(true);
    return 1;
}

int Rows::r13_parameter_callback_nullable(std::function<void(bool)> callback) const {
    if (!callback) {
        return -1;
    }

    callback(true);
    return 1;
}

int Rows::r14_parameter_vector(std::vector<int> values) const {
    int sum = 0;

    for (const int value : values) {
        sum += value;
    }

    return sum;
}

int Rows::r14_parameter_array(std::array<int, 3> values) const {
    return values[0] + values[1] + values[2];
}

std::vector<int> Rows::r14_result_vector() const {
    return {7, 8, 9};
}

std::array<int, 3> Rows::r14_result_array() const {
    return {7, 8, 9};
}

int Rows::r15_parameter_span(std::span<const int> values) const {
    int sum = 0;

    for (const int value : values) {
        sum += value;
    }

    return sum;
}

void Rows::r15_parameter_mutablespan(std::span<int> values) const {
    for (int& value : values) {
        value = 7;
    }
}

int Rows::r15_parameter_bytespan(std::span<const std::byte> values) const {
    int sum = 0;

    for (const std::byte value : values) {
        sum += std::to_integer<int>(value);
    }

    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    return sum;
}

std::vector<std::span<const int>> Rows::r15_element_span() const {
    return {std::span<const int>(_numbers)};
}

std::span<const int> Rows::r16_result_span_kept() const {
    return std::span<const int>(_numbers);
}

std::span<const int> Rows::r16_result_span_unkept() const {
    return std::span<const int>(_numbers);
}

std::span<const std::byte> Rows::r16_result_bytespan_kept() const {
    return std::span<const std::byte>(_bytes);
}

int Rows::r17_parameter_int(std::optional<int> value) const {
    return value.value_or(-1);
}

int Rows::r17_parameter_value(std::optional<RowValue> value) const {
    if (!value) {
        return -1;
    }

    return value->number;
}

std::optional<int> Rows::r17_result_int(bool present) const {
    if (!present) {
        return std::nullopt;
    }

    return 17;
}

std::optional<RowColor> Rows::r17_result_enum(bool present) const {
    if (!present) {
        return std::nullopt;
    }

    return RowColor::Green;
}

std::optional<std::byte> Rows::r17_result_byte(bool present) const {
    if (!present) {
        return std::nullopt;
    }

    return std::byte{0x11};
}

std::optional<std::string> Rows::r17_result_text(bool present) const {
    if (!present) {
        return std::nullopt;
    }

    return "seventeen";
}

std::optional<RowValue> Rows::r17_result_value(bool present) const {
    if (!present) {
        return std::nullopt;
    }

    return RowValue(17);
}

int Rows::r18_element_int(std::vector<int> values) const {
    int sum = 0;

    for (const int value : values) {
        sum += value;
    }

    return sum;
}

int Rows::r18_element_enum(std::vector<RowColor> values) const {
    int sum = 0;

    for (const RowColor value : values) {
        sum += static_cast<int>(value);
    }

    return sum;
}

int Rows::r18_element_byte(std::vector<std::byte> values) const {
    int sum = 0;

    for (const std::byte value : values) {
        sum += std::to_integer<int>(value);
    }

    return sum;
}

int Rows::r18_element_value(std::vector<RowValue> values) const {
    int sum = 0;

    for (const RowValue& value : values) {
        sum += value.number;
    }

    return sum;
}

int Rows::r19_parameter_opaque(void* data) {
    if (data != &_opaque) {
        return 0;
    }

    return 1;
}

void* Rows::r19_result_opaque() {
    return &_opaque;
}

RowTwinsInt makeRowTwins() {
    return RowTwinsInt();
}

int r02_parameter_enumref(const RowColor& color) {
    return static_cast<int>(color) * 10;
}

std::chrono::system_clock::time_point r05_result_timepoint_max() {
    return std::chrono::system_clock::time_point::max();
}

int r11_parameter_ref_constref(const RowRef<RowObject>& object) {
    if (object.get() == nullptr) {
        return -1;
    }

    return object.get()->refs();
}

RowStream::~RowStream() = default;

std::shared_ptr<RowStream> r12_result_shared_abstract(int seed) {
    return std::make_shared<RowStreamImpl>(seed);
}

std::vector<unsigned char> r14_result_vector_bytes() {
    return {0xde, 0xad, 0xbe, 0xef};
}

long long r17_parameter_timepoint(std::optional<std::chrono::steady_clock::time_point> value) {
    if (!value) {
        return -1;
    }

    return std::chrono::duration_cast<std::chrono::nanoseconds>(value->time_since_epoch()).count();
}

RowClock::RowClock() = default;

bool r15_parameter_span_schar(std::span<const signed char> values) {
    return matchesPattern(values);
}

void r15_parameter_mutablespan_schar(std::span<signed char> values) {
    fillPattern(values);
}

std::span<const signed char> r16_result_span_schar() {
    return patternSpan<signed char>();
}

bool r15_parameter_span_uchar(std::span<const unsigned char> values) {
    return matchesPattern(values);
}

void r15_parameter_mutablespan_uchar(std::span<unsigned char> values) {
    fillPattern(values);
}

std::span<const unsigned char> r16_result_span_uchar() {
    return patternSpan<unsigned char>();
}

bool r15_parameter_span_char(std::span<const char> values) {
    return matchesPattern(values);
}

void r15_parameter_mutablespan_char(std::span<char> values) {
    fillPattern(values);
}

std::span<const char> r16_result_span_char() {
    return patternSpan<char>();
}

bool r15_parameter_span_short(std::span<const short> values) {
    return matchesPattern(values);
}

void r15_parameter_mutablespan_short(std::span<short> values) {
    fillPattern(values);
}

std::span<const short> r16_result_span_short() {
    return patternSpan<short>();
}

bool r15_parameter_span_ushort(std::span<const unsigned short> values) {
    return matchesPattern(values);
}

void r15_parameter_mutablespan_ushort(std::span<unsigned short> values) {
    fillPattern(values);
}

std::span<const unsigned short> r16_result_span_ushort() {
    return patternSpan<unsigned short>();
}

bool r15_parameter_span_uint(std::span<const unsigned int> values) {
    return matchesPattern(values);
}

void r15_parameter_mutablespan_uint(std::span<unsigned int> values) {
    fillPattern(values);
}

std::span<const unsigned int> r16_result_span_uint() {
    return patternSpan<unsigned int>();
}

bool r15_parameter_span_long(std::span<const long> values) {
    return matchesPattern(values);
}

void r15_parameter_mutablespan_long(std::span<long> values) {
    fillPattern(values);
}

std::span<const long> r16_result_span_long() {
    return patternSpan<long>();
}

bool r15_parameter_span_ulong(std::span<const unsigned long> values) {
    return matchesPattern(values);
}

void r15_parameter_mutablespan_ulong(std::span<unsigned long> values) {
    fillPattern(values);
}

std::span<const unsigned long> r16_result_span_ulong() {
    return patternSpan<unsigned long>();
}

bool r15_parameter_span_longlong(std::span<const long long> values) {
    return matchesPattern(values);
}

void r15_parameter_mutablespan_longlong(std::span<long long> values) {
    fillPattern(values);
}

std::span<const long long> r16_result_span_longlong() {
    return patternSpan<long long>();
}

bool r15_parameter_span_ulonglong(std::span<const unsigned long long> values) {
    return matchesPattern(values);
}

void r15_parameter_mutablespan_ulonglong(std::span<unsigned long long> values) {
    fillPattern(values);
}

std::span<const unsigned long long> r16_result_span_ulonglong() {
    return patternSpan<unsigned long long>();
}

bool r15_parameter_span_float(std::span<const float> values) {
    return matchesPattern(values);
}

void r15_parameter_mutablespan_float(std::span<float> values) {
    fillPattern(values);
}

std::span<const float> r16_result_span_float() {
    return patternSpan<float>();
}

bool r15_parameter_span_double(std::span<const double> values) {
    return matchesPattern(values);
}

void r15_parameter_mutablespan_double(std::span<double> values) {
    fillPattern(values);
}

std::span<const double> r16_result_span_double() {
    return patternSpan<double>();
}

RowScalarDirector::RowScalarDirector() = default;

RowScalarDirector::~RowScalarDirector() = default;

int RowScalarDirector::readScalar() {
    return r01_directorresult_scalar();
}

RowEnumDirector::RowEnumDirector() = default;

RowEnumDirector::~RowEnumDirector() = default;

int RowEnumDirector::readEnum() {
    return static_cast<int>(r02_directorresult_enum());
}

RowTextDirector::RowTextDirector() = default;

RowTextDirector::~RowTextDirector() = default;

int RowTextDirector::readText() {
    return static_cast<int>(r03_directorresult_text().size());
}

RowValueDirector::RowValueDirector() = default;

RowValueDirector::~RowValueDirector() = default;

int RowValueDirector::readValue() {
    const RowValue result = r07_directorresult_value();
    return result.number;
}

RowPointerDirector::RowPointerDirector() = default;

RowPointerDirector::~RowPointerDirector() = default;

int RowPointerDirector::readPointer() {
    RowObject* object = r10_directorresult_pointer();

    if (object == nullptr) {
        return -1;
    }

    return object->tag();
}

}  // namespace fixture
