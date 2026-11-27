#pragma once

#include "FixtureApi.h"
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// One declaration per (row, site) of the crossing table; each name starts with its row id.
namespace fixture {

ENTROPY_FUNCTION()
int rowLiveObjects();

ENTROPY_FUNCTION()
int rowLivePlains();

ENTROPY_FUNCTION()
int rowStaleReads();

// Delays RowValue copy assignment, so a finalizer can run first.
ENTROPY_FUNCTION()
void setRowDirectorDelay(int milliseconds);

// Delays RowObject::retain, so a finalizer can run before native code takes its reference.
ENTROPY_FUNCTION()
void setRowRetainDelay(int milliseconds);

enum class RowColor : int { Red = 1, Green = 2 };

struct ENTROPY_CLASS() RowValue {
    ENTROPY_FUNCTION()
    explicit RowValue(int initial = 7);

    RowValue(const RowValue& other);
    RowValue& operator=(const RowValue& other);
    ~RowValue() noexcept;

    ENTROPY_FIELD()
    int number = 7;
};

class ENTROPY_CLASS() RowObject {
public:
    ENTROPY_FUNCTION()
    explicit RowObject(int tag = 3);

    virtual ~RowObject();

    ENTROPY_FUNCTION(Retain)
    void retain() const noexcept;

    ENTROPY_FUNCTION(Release)
    void release() const noexcept;

    ENTROPY_FUNCTION()
    int refs() const;

    ENTROPY_FUNCTION()
    int tag() const;

private:
    mutable std::atomic<int> _refs{1};
    int _tag;
};

template <typename T>
class RowRef {
public:
    RowRef() = default;

    ENTROPY_FUNCTION(Adopt)
    explicit RowRef(T* object) : _object(object) {}

    RowRef(const RowRef& other) : _object(other._object) {
        if (_object) {
            _object->retain();
        }
    }

    RowRef& operator=(const RowRef& other) {
        if (other._object) {
            other._object->retain();
        }

        if (_object) {
            _object->release();
        }

        _object = other._object;
        return *this;
    }

    ~RowRef() {
        if (_object) {
            _object->release();
        }
    }

    T* get() const {
        return _object;
    }

private:
    T* _object = nullptr;
};

class ENTROPY_CLASS() RowPlain {
public:
    ENTROPY_FUNCTION()
    explicit RowPlain(int lanes = 1);

    RowPlain(const RowPlain& other) = delete;
    RowPlain& operator=(const RowPlain& other) = delete;
    ~RowPlain();

    ENTROPY_FUNCTION()
    int lanes() const;

private:
    int _lanes;
};

class ENTROPY_CLASS() RowShared {
public:
    ENTROPY_FUNCTION()
    explicit RowShared(int tag = 5);

    ENTROPY_FUNCTION()
    int tag() const;

private:
    int _tag;
};

struct ENTROPY_CLASS() Rows {
    ENTROPY_FUNCTION()
    Rows();

    Rows(const Rows& other) = delete;
    Rows& operator=(const Rows& other) = delete;
    ~Rows();

    ENTROPY_FUNCTION()
    int r01_parameter_int(int value) const;

    ENTROPY_FUNCTION()
    int r01_result_int() const;

    ENTROPY_FIELD()
    int r01_field_int = 5;

    ENTROPY_FUNCTION()
    std::vector<int> r01_element_int() const;

    ENTROPY_FUNCTION()
    int r02_parameter_enum(RowColor color) const;

    ENTROPY_FUNCTION()
    int r02_parameter_byte(std::byte value) const;

    ENTROPY_FUNCTION()
    RowColor r02_result_enum() const;

    ENTROPY_FUNCTION()
    std::byte r02_result_byte() const;

    ENTROPY_FIELD()
    RowColor r02_field_enum = RowColor::Red;

    ENTROPY_FUNCTION()
    std::vector<RowColor> r02_element_enum() const;

    ENTROPY_FUNCTION()
    std::vector<std::byte> r02_element_byte() const;

    ENTROPY_FUNCTION()
    int r03_parameter_text(std::string text) const;

    ENTROPY_FUNCTION()
    std::string r03_result_text() const;

    ENTROPY_FIELD()
    std::string r03_field_text = "field";

    ENTROPY_FUNCTION()
    std::vector<std::string> r03_element_text() const;

    ENTROPY_FUNCTION()
    int r04_parameter_view(std::string_view text) const;

    ENTROPY_FUNCTION()
    int r04_parameter_cstring_nonnull(const char* text) const;

    ENTROPY_FUNCTION(nullable, "text")
    int r04_parameter_cstring_nullable(const char* text) const;

    ENTROPY_FUNCTION()
    std::string_view r04_result_view() const;

    ENTROPY_FIELD()
    std::string_view r04_field_view = "field";

    ENTROPY_FUNCTION()
    std::vector<std::string_view> r04_element_view() const;

    ENTROPY_FUNCTION()
    long long r05_parameter_duration(std::chrono::milliseconds value) const;

    ENTROPY_FUNCTION()
    long long r05_parameter_timepoint(std::chrono::system_clock::time_point value) const;

    ENTROPY_FUNCTION()
    std::chrono::milliseconds r05_result_duration() const;

    ENTROPY_FUNCTION()
    std::chrono::system_clock::time_point r05_result_timepoint() const;

    ENTROPY_FIELD()
    std::chrono::milliseconds r05_field_duration{250};

    ENTROPY_FIELD()
    std::chrono::system_clock::time_point r05_field_timepoint{};

    ENTROPY_FUNCTION()
    std::vector<std::chrono::milliseconds> r05_element_duration() const;

    ENTROPY_FUNCTION()
    std::optional<std::chrono::milliseconds> r05_element_optionalduration() const;

    ENTROPY_FUNCTION()
    std::optional<std::chrono::system_clock::time_point> r06_element_timepoint(bool present) const;

    ENTROPY_FUNCTION()
    int r07_parameter_value(RowValue value) const;

    ENTROPY_FUNCTION()
    int r07_parameter_constref(const RowValue& value) const;

    ENTROPY_FUNCTION()
    RowValue r07_result_value() const;

    ENTROPY_FUNCTION()
    const RowValue& r07_result_constref() const;

    ENTROPY_FIELD()
    RowValue r07_field_value;

    ENTROPY_FIELD()
    std::vector<RowValue> r07_field_values;

    ENTROPY_FUNCTION()
    std::vector<RowValue> r07_element_value() const;

    ENTROPY_FUNCTION()
    int r08_parameter_pointer_nonnull(RowPlain* plain) const;

    ENTROPY_FUNCTION(nullable, "plain")
    int r08_parameter_pointer_nullable(RowPlain* plain) const;

    ENTROPY_FUNCTION()
    int r08_parameter_reference(RowPlain& plain) const;

    ENTROPY_FUNCTION(lifetime, "return", "this")
    RowPlain* r09_result_pointer_kept();

    ENTROPY_FUNCTION(lifetime, "return", "this")
    RowPlain& r09_result_reference_kept();

    ENTROPY_FUNCTION()
    RowPlain* r09_result_pointer_unkept();

    ENTROPY_FUNCTION()
    int r10_parameter_pointer_nonnull(RowObject* object) const;

    ENTROPY_FUNCTION(nullable, "object")
    int r10_parameter_pointer_nullable(RowObject* object) const;

    ENTROPY_FUNCTION()
    int r10_parameter_reference(RowObject& object) const;

    ENTROPY_FUNCTION()
    RowObject* r10_result_pointer() const;

    ENTROPY_FUNCTION()
    RowObject& r10_result_reference() const;

    ENTROPY_FUNCTION()
    int r11_parameter_ref_nonnull(RowRef<RowObject> object) const;

    ENTROPY_FUNCTION(nullable, "object")
    int r11_parameter_ref_nullable(RowRef<RowObject> object) const;

    ENTROPY_FUNCTION()
    RowRef<RowObject> r11_result_ref() const;

    ENTROPY_FIELD()
    RowRef<RowObject> r11_field_ref{new RowObject(11)};

    ENTROPY_FUNCTION()
    std::vector<RowRef<RowObject>> r11_element_ref() const;

    ENTROPY_FUNCTION()
    std::optional<RowRef<RowObject>> r11_element_optional() const;

    ENTROPY_FUNCTION()
    int r12_parameter_shared_nonnull(std::shared_ptr<RowShared> shared) const;

    ENTROPY_FUNCTION(nullable, "shared")
    int r12_parameter_shared_nullable(std::shared_ptr<RowShared> shared) const;

    ENTROPY_FUNCTION()
    std::shared_ptr<RowShared> r12_result_shared() const;

    ENTROPY_FIELD()
    std::shared_ptr<RowShared> r12_field_shared = std::make_shared<RowShared>(12);

    ENTROPY_FUNCTION()
    std::vector<std::shared_ptr<RowShared>> r12_element_shared() const;

    ENTROPY_FUNCTION()
    int r13_parameter_callback_nonnull(std::function<void(bool)> callback) const;

    ENTROPY_FUNCTION(nullable, "callback")
    int r13_parameter_callback_nullable(std::function<void(bool)> callback) const;

    ENTROPY_FUNCTION()
    int r14_parameter_vector(std::vector<int> values) const;

    ENTROPY_FUNCTION()
    int r14_parameter_array(std::array<int, 3> values) const;

    ENTROPY_FUNCTION()
    std::vector<int> r14_result_vector() const;

    ENTROPY_FUNCTION()
    std::array<int, 3> r14_result_array() const;

    ENTROPY_FIELD()
    std::vector<int> r14_field_vector = {1, 2, 3};

    ENTROPY_FIELD()
    int r14_field_array[3] = {4, 5, 6};

    ENTROPY_FUNCTION()
    int r15_parameter_span(std::span<const int> values) const;

    ENTROPY_FUNCTION()
    void r15_parameter_mutablespan(std::span<int> values) const;

    ENTROPY_FUNCTION()
    int r15_parameter_bytespan(std::span<const std::byte> values) const;

    ENTROPY_FIELD()
    std::span<const int> r15_field_span;

    ENTROPY_FUNCTION()
    std::vector<std::span<const int>> r15_element_span() const;

    ENTROPY_FUNCTION(lifetime, "return", "this")
    std::span<const int> r16_result_span_kept() const;

    ENTROPY_FUNCTION()
    std::span<const int> r16_result_span_unkept() const;

    ENTROPY_FUNCTION(lifetime, "return", "this")
    std::span<const std::byte> r16_result_bytespan_kept() const;

    ENTROPY_FUNCTION()
    int r17_parameter_int(std::optional<int> value) const;

    ENTROPY_FUNCTION()
    int r17_parameter_value(std::optional<RowValue> value) const;

    ENTROPY_FUNCTION()
    std::optional<int> r17_result_int(bool present) const;

    ENTROPY_FUNCTION()
    std::optional<RowColor> r17_result_enum(bool present) const;

    ENTROPY_FUNCTION()
    std::optional<std::byte> r17_result_byte(bool present) const;

    ENTROPY_FUNCTION()
    std::optional<std::string> r17_result_text(bool present) const;

    ENTROPY_FUNCTION()
    std::optional<RowValue> r17_result_value(bool present) const;

    ENTROPY_FIELD()
    std::optional<int> r17_field_int;

    ENTROPY_FIELD()
    std::optional<std::string> r17_field_text;

    ENTROPY_FUNCTION()
    int r18_element_int(std::vector<int> values) const;

    ENTROPY_FUNCTION()
    int r18_element_enum(std::vector<RowColor> values) const;

    ENTROPY_FUNCTION()
    int r18_element_byte(std::vector<std::byte> values) const;

    ENTROPY_FUNCTION()
    int r18_element_value(std::vector<RowValue> values) const;

    ENTROPY_FUNCTION()
    int r19_parameter_opaque(void* data);

    ENTROPY_FUNCTION()
    void* r19_result_opaque();

private:
    RowPlain _plain{2};
    RowObject* _object;
    RowValue _value{71};
    std::vector<int> _numbers{4, 5, 6};
    std::vector<std::byte> _bytes{std::byte{0xde}, std::byte{0xad}};
    int _opaque = 19;
};

// Twins: the same members on a specialization, which must bind exactly as the plain ones do.
// A template pattern declares no constructor, so hosts get an instance by value from makeRowTwins.
template <typename T>
struct ENTROPY_CLASS() RowTwins {
    RowTwins() = default;

    RowTwins(const RowTwins& other) = default;
    RowTwins& operator=(const RowTwins& other) = delete;

    ENTROPY_FUNCTION()
    int r01_parameter_int(int value) const {
        return _rows->r01_parameter_int(value);
    }

    ENTROPY_FUNCTION()
    int r01_result_int() const {
        return _rows->r01_result_int();
    }

    ENTROPY_FIELD()
    int r01_field_int = 5;

    ENTROPY_FUNCTION()
    std::vector<int> r01_element_int() const {
        return _rows->r01_element_int();
    }

    ENTROPY_FUNCTION()
    int r02_parameter_enum(RowColor color) const {
        return _rows->r02_parameter_enum(color);
    }

    ENTROPY_FUNCTION()
    int r02_parameter_byte(std::byte value) const {
        return _rows->r02_parameter_byte(value);
    }

    ENTROPY_FUNCTION()
    RowColor r02_result_enum() const {
        return _rows->r02_result_enum();
    }

    ENTROPY_FUNCTION()
    std::byte r02_result_byte() const {
        return _rows->r02_result_byte();
    }

    ENTROPY_FIELD()
    RowColor r02_field_enum = RowColor::Red;

    ENTROPY_FUNCTION()
    std::vector<RowColor> r02_element_enum() const {
        return _rows->r02_element_enum();
    }

    ENTROPY_FUNCTION()
    std::vector<std::byte> r02_element_byte() const {
        return _rows->r02_element_byte();
    }

    ENTROPY_FUNCTION()
    int r03_parameter_text(std::string text) const {
        return _rows->r03_parameter_text(std::move(text));
    }

    ENTROPY_FUNCTION()
    std::string r03_result_text() const {
        return _rows->r03_result_text();
    }

    ENTROPY_FIELD()
    std::string r03_field_text = "field";

    ENTROPY_FUNCTION()
    std::vector<std::string> r03_element_text() const {
        return _rows->r03_element_text();
    }

    ENTROPY_FUNCTION()
    int r04_parameter_view(std::string_view text) const {
        return _rows->r04_parameter_view(text);
    }

    ENTROPY_FUNCTION()
    int r04_parameter_cstring_nonnull(const char* text) const {
        return _rows->r04_parameter_cstring_nonnull(text);
    }

    ENTROPY_FUNCTION(nullable, "text")
    int r04_parameter_cstring_nullable(const char* text) const {
        return _rows->r04_parameter_cstring_nullable(text);
    }

    ENTROPY_FUNCTION()
    std::string_view r04_result_view() const {
        return _rows->r04_result_view();
    }

    ENTROPY_FIELD()
    std::string_view r04_field_view = "field";

    ENTROPY_FUNCTION()
    std::vector<std::string_view> r04_element_view() const {
        return _rows->r04_element_view();
    }

    ENTROPY_FUNCTION()
    long long r05_parameter_duration(std::chrono::milliseconds value) const {
        return _rows->r05_parameter_duration(value);
    }

    ENTROPY_FUNCTION()
    long long r05_parameter_timepoint(std::chrono::system_clock::time_point value) const {
        return _rows->r05_parameter_timepoint(value);
    }

    ENTROPY_FUNCTION()
    std::chrono::milliseconds r05_result_duration() const {
        return _rows->r05_result_duration();
    }

    ENTROPY_FUNCTION()
    std::chrono::system_clock::time_point r05_result_timepoint() const {
        return _rows->r05_result_timepoint();
    }

    ENTROPY_FIELD()
    std::chrono::milliseconds r05_field_duration{250};

    ENTROPY_FIELD()
    std::chrono::system_clock::time_point r05_field_timepoint{};

    ENTROPY_FUNCTION()
    std::vector<std::chrono::milliseconds> r05_element_duration() const {
        return _rows->r05_element_duration();
    }

    ENTROPY_FUNCTION()
    std::optional<std::chrono::milliseconds> r05_element_optionalduration() const {
        return _rows->r05_element_optionalduration();
    }

    ENTROPY_FUNCTION()
    std::optional<std::chrono::system_clock::time_point> r06_element_timepoint(bool present) const {
        return _rows->r06_element_timepoint(present);
    }

    ENTROPY_FUNCTION()
    int r07_parameter_value(RowValue value) const {
        return _rows->r07_parameter_value(value);
    }

    ENTROPY_FUNCTION()
    int r07_parameter_constref(const RowValue& value) const {
        return _rows->r07_parameter_constref(value);
    }

    ENTROPY_FUNCTION()
    RowValue r07_result_value() const {
        return _rows->r07_result_value();
    }

    ENTROPY_FUNCTION()
    const RowValue& r07_result_constref() const {
        return _rows->r07_result_constref();
    }

    ENTROPY_FIELD()
    RowValue r07_field_value;

    ENTROPY_FIELD()
    std::vector<RowValue> r07_field_values;

    ENTROPY_FUNCTION()
    std::vector<RowValue> r07_element_value() const {
        return _rows->r07_element_value();
    }

    ENTROPY_FUNCTION()
    int r08_parameter_pointer_nonnull(RowPlain* plain) const {
        return _rows->r08_parameter_pointer_nonnull(plain);
    }

    ENTROPY_FUNCTION(nullable, "plain")
    int r08_parameter_pointer_nullable(RowPlain* plain) const {
        return _rows->r08_parameter_pointer_nullable(plain);
    }

    ENTROPY_FUNCTION()
    int r08_parameter_reference(RowPlain& plain) const {
        return _rows->r08_parameter_reference(plain);
    }

    ENTROPY_FUNCTION(lifetime, "return", "this")
    RowPlain* r09_result_pointer_kept() {
        return _rows->r09_result_pointer_kept();
    }

    ENTROPY_FUNCTION(lifetime, "return", "this")
    RowPlain& r09_result_reference_kept() {
        return _rows->r09_result_reference_kept();
    }

    ENTROPY_FUNCTION()
    RowPlain* r09_result_pointer_unkept() {
        return _rows->r09_result_pointer_unkept();
    }

    ENTROPY_FUNCTION()
    int r10_parameter_pointer_nonnull(RowObject* object) const {
        return _rows->r10_parameter_pointer_nonnull(object);
    }

    ENTROPY_FUNCTION(nullable, "object")
    int r10_parameter_pointer_nullable(RowObject* object) const {
        return _rows->r10_parameter_pointer_nullable(object);
    }

    ENTROPY_FUNCTION()
    int r10_parameter_reference(RowObject& object) const {
        return _rows->r10_parameter_reference(object);
    }

    ENTROPY_FUNCTION()
    RowObject* r10_result_pointer() const {
        return _rows->r10_result_pointer();
    }

    ENTROPY_FUNCTION()
    RowObject& r10_result_reference() const {
        return _rows->r10_result_reference();
    }

    ENTROPY_FUNCTION()
    int r11_parameter_ref_nonnull(RowRef<RowObject> object) const {
        return _rows->r11_parameter_ref_nonnull(object);
    }

    ENTROPY_FUNCTION(nullable, "object")
    int r11_parameter_ref_nullable(RowRef<RowObject> object) const {
        return _rows->r11_parameter_ref_nullable(object);
    }

    ENTROPY_FUNCTION()
    RowRef<RowObject> r11_result_ref() const {
        return _rows->r11_result_ref();
    }

    ENTROPY_FIELD()
    RowRef<RowObject> r11_field_ref{new RowObject(11)};

    ENTROPY_FUNCTION()
    std::vector<RowRef<RowObject>> r11_element_ref() const {
        return _rows->r11_element_ref();
    }

    ENTROPY_FUNCTION()
    std::optional<RowRef<RowObject>> r11_element_optional() const {
        return _rows->r11_element_optional();
    }

    ENTROPY_FUNCTION()
    int r12_parameter_shared_nonnull(std::shared_ptr<RowShared> shared) const {
        return _rows->r12_parameter_shared_nonnull(std::move(shared));
    }

    ENTROPY_FUNCTION(nullable, "shared")
    int r12_parameter_shared_nullable(std::shared_ptr<RowShared> shared) const {
        return _rows->r12_parameter_shared_nullable(std::move(shared));
    }

    ENTROPY_FUNCTION()
    std::shared_ptr<RowShared> r12_result_shared() const {
        return _rows->r12_result_shared();
    }

    ENTROPY_FIELD()
    std::shared_ptr<RowShared> r12_field_shared = std::make_shared<RowShared>(12);

    ENTROPY_FUNCTION()
    std::vector<std::shared_ptr<RowShared>> r12_element_shared() const {
        return _rows->r12_element_shared();
    }

    ENTROPY_FUNCTION()
    int r13_parameter_callback_nonnull(std::function<void(bool)> callback) const {
        return _rows->r13_parameter_callback_nonnull(std::move(callback));
    }

    ENTROPY_FUNCTION(nullable, "callback")
    int r13_parameter_callback_nullable(std::function<void(bool)> callback) const {
        return _rows->r13_parameter_callback_nullable(std::move(callback));
    }

    ENTROPY_FUNCTION()
    int r14_parameter_vector(std::vector<int> values) const {
        return _rows->r14_parameter_vector(std::move(values));
    }

    ENTROPY_FUNCTION()
    int r14_parameter_array(std::array<int, 3> values) const {
        return _rows->r14_parameter_array(values);
    }

    ENTROPY_FUNCTION()
    std::vector<int> r14_result_vector() const {
        return _rows->r14_result_vector();
    }

    ENTROPY_FUNCTION()
    std::array<int, 3> r14_result_array() const {
        return _rows->r14_result_array();
    }

    ENTROPY_FIELD()
    std::vector<int> r14_field_vector = {1, 2, 3};

    ENTROPY_FIELD()
    int r14_field_array[3] = {4, 5, 6};

    ENTROPY_FUNCTION()
    int r15_parameter_span(std::span<const int> values) const {
        return _rows->r15_parameter_span(values);
    }

    ENTROPY_FUNCTION()
    void r15_parameter_mutablespan(std::span<int> values) const {
        _rows->r15_parameter_mutablespan(values);
    }

    ENTROPY_FUNCTION()
    int r15_parameter_bytespan(std::span<const std::byte> values) const {
        return _rows->r15_parameter_bytespan(values);
    }

    ENTROPY_FIELD()
    std::span<const int> r15_field_span;

    ENTROPY_FUNCTION()
    std::vector<std::span<const int>> r15_element_span() const {
        return _rows->r15_element_span();
    }

    ENTROPY_FUNCTION(lifetime, "return", "this")
    std::span<const int> r16_result_span_kept() const {
        return _rows->r16_result_span_kept();
    }

    ENTROPY_FUNCTION()
    std::span<const int> r16_result_span_unkept() const {
        return _rows->r16_result_span_unkept();
    }

    ENTROPY_FUNCTION(lifetime, "return", "this")
    std::span<const std::byte> r16_result_bytespan_kept() const {
        return _rows->r16_result_bytespan_kept();
    }

    ENTROPY_FUNCTION()
    int r17_parameter_int(std::optional<int> value) const {
        return _rows->r17_parameter_int(value);
    }

    ENTROPY_FUNCTION()
    int r17_parameter_value(std::optional<RowValue> value) const {
        return _rows->r17_parameter_value(std::move(value));
    }

    ENTROPY_FUNCTION()
    std::optional<int> r17_result_int(bool present) const {
        return _rows->r17_result_int(present);
    }

    ENTROPY_FUNCTION()
    std::optional<RowColor> r17_result_enum(bool present) const {
        return _rows->r17_result_enum(present);
    }

    ENTROPY_FUNCTION()
    std::optional<std::byte> r17_result_byte(bool present) const {
        return _rows->r17_result_byte(present);
    }

    ENTROPY_FUNCTION()
    std::optional<std::string> r17_result_text(bool present) const {
        return _rows->r17_result_text(present);
    }

    ENTROPY_FUNCTION()
    std::optional<RowValue> r17_result_value(bool present) const {
        return _rows->r17_result_value(present);
    }

    ENTROPY_FIELD()
    std::optional<int> r17_field_int;

    ENTROPY_FIELD()
    std::optional<std::string> r17_field_text;

    ENTROPY_FUNCTION()
    int r18_element_int(std::vector<int> values) const {
        return _rows->r18_element_int(std::move(values));
    }

    ENTROPY_FUNCTION()
    int r18_element_enum(std::vector<RowColor> values) const {
        return _rows->r18_element_enum(std::move(values));
    }

    ENTROPY_FUNCTION()
    int r18_element_byte(std::vector<std::byte> values) const {
        return _rows->r18_element_byte(std::move(values));
    }

    ENTROPY_FUNCTION()
    int r18_element_value(std::vector<RowValue> values) const {
        return _rows->r18_element_value(std::move(values));
    }

    ENTROPY_FUNCTION()
    int r19_parameter_opaque(void* data) {
        return _rows->r19_parameter_opaque(data);
    }

    ENTROPY_FUNCTION()
    void* r19_result_opaque() {
        return _rows->r19_result_opaque();
    }

private:
    std::shared_ptr<Rows> _rows = std::make_shared<Rows>();
};

using RowTwinsInt ENTROPY_CLASS() = RowTwins<int>;

ENTROPY_FUNCTION()
RowTwinsInt makeRowTwins();

// Free rows: shapes whose outcome does not depend on the owner, so they carry no twin.
ENTROPY_FUNCTION()
int r02_parameter_enumref(const RowColor& color);

ENTROPY_FUNCTION()
std::chrono::system_clock::time_point r05_result_timepoint_max();

ENTROPY_FUNCTION()
int r11_parameter_ref_constref(const RowRef<RowObject>& object);

// IReadStream shape: abstract, shared, returned through a shared pointer.
class ENTROPY_CLASS() RowStream {
public:
    virtual ~RowStream();

    ENTROPY_FUNCTION()
    virtual std::optional<int> peek() const = 0;
};

ENTROPY_FUNCTION()
std::shared_ptr<RowStream> r12_result_shared_abstract(int seed);

ENTROPY_FUNCTION()
std::vector<unsigned char> r14_result_vector_bytes();

ENTROPY_FUNCTION()
long long r17_parameter_timepoint(std::optional<std::chrono::steady_clock::time_point> value);

struct ENTROPY_CLASS() RowClock {
    ENTROPY_FUNCTION()
    RowClock();

    ENTROPY_FIELD()
    std::optional<std::chrono::system_clock::time_point> r17_field_timepoint;
};

// One span parameter, mutable span and span result per bulk scalar; the pattern is {1, 2, high, 4}.
ENTROPY_FUNCTION()
bool r15_parameter_span_schar(std::span<const signed char> values);

ENTROPY_FUNCTION()
void r15_parameter_mutablespan_schar(std::span<signed char> values);

ENTROPY_FUNCTION()
std::span<const signed char> r16_result_span_schar();

ENTROPY_FUNCTION()
bool r15_parameter_span_uchar(std::span<const unsigned char> values);

ENTROPY_FUNCTION()
void r15_parameter_mutablespan_uchar(std::span<unsigned char> values);

ENTROPY_FUNCTION()
std::span<const unsigned char> r16_result_span_uchar();

ENTROPY_FUNCTION()
bool r15_parameter_span_char(std::span<const char> values);

ENTROPY_FUNCTION()
void r15_parameter_mutablespan_char(std::span<char> values);

ENTROPY_FUNCTION()
std::span<const char> r16_result_span_char();

ENTROPY_FUNCTION()
bool r15_parameter_span_short(std::span<const short> values);

ENTROPY_FUNCTION()
void r15_parameter_mutablespan_short(std::span<short> values);

ENTROPY_FUNCTION()
std::span<const short> r16_result_span_short();

ENTROPY_FUNCTION()
bool r15_parameter_span_ushort(std::span<const unsigned short> values);

ENTROPY_FUNCTION()
void r15_parameter_mutablespan_ushort(std::span<unsigned short> values);

ENTROPY_FUNCTION()
std::span<const unsigned short> r16_result_span_ushort();

ENTROPY_FUNCTION()
bool r15_parameter_span_uint(std::span<const unsigned int> values);

ENTROPY_FUNCTION()
void r15_parameter_mutablespan_uint(std::span<unsigned int> values);

ENTROPY_FUNCTION()
std::span<const unsigned int> r16_result_span_uint();

ENTROPY_FUNCTION()
bool r15_parameter_span_long(std::span<const long> values);

ENTROPY_FUNCTION()
void r15_parameter_mutablespan_long(std::span<long> values);

ENTROPY_FUNCTION()
std::span<const long> r16_result_span_long();

ENTROPY_FUNCTION()
bool r15_parameter_span_ulong(std::span<const unsigned long> values);

ENTROPY_FUNCTION()
void r15_parameter_mutablespan_ulong(std::span<unsigned long> values);

ENTROPY_FUNCTION()
std::span<const unsigned long> r16_result_span_ulong();

ENTROPY_FUNCTION()
bool r15_parameter_span_longlong(std::span<const long long> values);

ENTROPY_FUNCTION()
void r15_parameter_mutablespan_longlong(std::span<long long> values);

ENTROPY_FUNCTION()
std::span<const long long> r16_result_span_longlong();

ENTROPY_FUNCTION()
bool r15_parameter_span_ulonglong(std::span<const unsigned long long> values);

ENTROPY_FUNCTION()
void r15_parameter_mutablespan_ulonglong(std::span<unsigned long long> values);

ENTROPY_FUNCTION()
std::span<const unsigned long long> r16_result_span_ulonglong();

ENTROPY_FUNCTION()
bool r15_parameter_span_float(std::span<const float> values);

ENTROPY_FUNCTION()
void r15_parameter_mutablespan_float(std::span<float> values);

ENTROPY_FUNCTION()
std::span<const float> r16_result_span_float();

ENTROPY_FUNCTION()
bool r15_parameter_span_double(std::span<const double> values);

ENTROPY_FUNCTION()
void r15_parameter_mutablespan_double(std::span<double> values);

ENTROPY_FUNCTION()
std::span<const double> r16_result_span_double();

// One director class per DirectorResult row; read* calls the override the way native code would.
// RowEnumDirector and RowPointerDirector return forms without a DirectorResult row, so neither is a director.
class ENTROPY_CLASS() RowScalarDirector {
public:
    ENTROPY_FUNCTION()
    RowScalarDirector();

    virtual ~RowScalarDirector();

    ENTROPY_FUNCTION()
    virtual int r01_directorresult_scalar() = 0;

    ENTROPY_FUNCTION()
    int readScalar();
};

class ENTROPY_CLASS() RowEnumDirector {
public:
    ENTROPY_FUNCTION()
    RowEnumDirector();

    virtual ~RowEnumDirector();

    ENTROPY_FUNCTION()
    virtual RowColor r02_directorresult_enum() = 0;

    ENTROPY_FUNCTION()
    int readEnum();
};

class ENTROPY_CLASS() RowTextDirector {
public:
    ENTROPY_FUNCTION()
    RowTextDirector();

    virtual ~RowTextDirector();

    ENTROPY_FUNCTION()
    virtual std::string r03_directorresult_text() = 0;

    ENTROPY_FUNCTION()
    int readText();
};

class ENTROPY_CLASS() RowValueDirector {
public:
    ENTROPY_FUNCTION()
    RowValueDirector();

    virtual ~RowValueDirector();

    ENTROPY_FUNCTION()
    virtual RowValue r07_directorresult_value() = 0;

    ENTROPY_FUNCTION()
    int readValue();
};

class ENTROPY_CLASS() RowPointerDirector {
public:
    ENTROPY_FUNCTION()
    RowPointerDirector();

    virtual ~RowPointerDirector();

    ENTROPY_FUNCTION()
    virtual RowObject* r10_directorresult_pointer() = 0;

    ENTROPY_FUNCTION()
    int readPointer();
};

}  // namespace fixture
