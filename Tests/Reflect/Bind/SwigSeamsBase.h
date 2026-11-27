#pragma once

#include "FixtureApi.h"
#include <atomic>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace fixture {

ENTROPY_FUNCTION() FIXTURE_EXPORT
int liveObjects();

// Counted object: the count starts at 1.
class ENTROPY_CLASS()FIXTURE_EXPORT Object {
public:
    ENTROPY_FUNCTION()
    Object();

    virtual ~Object();

    ENTROPY_FUNCTION(Retain)
    void retain() const noexcept;

    ENTROPY_FUNCTION(Release)
    void release() const noexcept;

    ENTROPY_FUNCTION()
    int refs() const;

private:
    mutable std::atomic<int> _refs{1};
};

template <typename T>
class Ref {
public:
    Ref() = default;

    ENTROPY_FUNCTION(Adopt)
    explicit Ref(T* object) : _object(object) {}

    Ref(const Ref& other) : _object(other._object) {
        if (_object) {
            _object->retain();
        }
    }

    Ref& operator=(const Ref& other) {
        if (other._object) {
            other._object->retain();
        }

        if (_object) {
            _object->release();
        }

        _object = other._object;
        return *this;
    }

    ~Ref() {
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

struct ENTROPY_CLASS()FIXTURE_EXPORT Stats {
    ENTROPY_FUNCTION()
    Stats();

    ~Stats();

    ENTROPY_FIELD()
    int count = 0;

    ENTROPY_FIELD()
    std::string label;
};

enum class Color : int { Red = 1, Green = 2 };

ENTROPY_FUNCTION() FIXTURE_EXPORT
std::vector<int> makeInts(int count);

ENTROPY_FUNCTION() FIXTURE_EXPORT
int sumInts(const std::vector<int>& values);

ENTROPY_FUNCTION() FIXTURE_EXPORT
std::optional<int> maybeInt(bool present);

// 1 out_of_range, 2 invalid_argument, 3 runtime_error, 4 int, 5 logic_error, 6 bad_alloc.
ENTROPY_FUNCTION() FIXTURE_EXPORT
void baseFail(int code);

// The callback is stored here and runs from calls of another header.
class ENTROPY_CLASS()FIXTURE_EXPORT Holder {
public:
    ENTROPY_FUNCTION()
    Holder();

    ~Holder();

    ENTROPY_FUNCTION()
    void store(std::function<void()> task);

    void invoke() const;

private:
    std::function<void()> _task;
};

}  // namespace fixture
