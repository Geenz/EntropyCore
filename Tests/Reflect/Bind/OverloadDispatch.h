/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 */

/**
 * @file OverloadDispatch.h
 * @brief Binder fixture: selected overloads keep their parameter and receiver qualifiers at invocation
 */

#pragma once

#include <memory>
#include <stdexcept>
#include <utility>

#include "FixtureApi.h"

namespace fixture {

class DefaultToken {
public:
    explicit DefaultToken(int value) : _value(value) {}

    int value() const {
        return _value;
    }

private:
    int _value;
};

inline int choose(int&) {
    return 11;
}

ENTROPY_FUNCTION()
inline int choose(const int&) {
    return 22;
}

inline int chooseDefault(int&, DefaultToken = DefaultToken(1)) {
    return 11;
}

ENTROPY_FUNCTION()
inline int chooseDefault(const int& value, DefaultToken token = DefaultToken(29)) {
    return value + token.value();
}

class ENTROPY_CLASS() Probe {
public:
    ENTROPY_FUNCTION()
    Probe() = default;

    virtual ~Probe() = default;

    int value() {
        return 11;
    }

    ENTROPY_FUNCTION()
    int value() const {
        return 22;
    }

    int qualified() & noexcept {
        return 11;
    }

    ENTROPY_FUNCTION()
    int qualified() const& noexcept {
        return 33;
    }

    int virtualValue() {
        return 11;
    }

    ENTROPY_FUNCTION()
    virtual int virtualValue() const {
        return 44;
    }

    int defaultValue(DefaultToken = DefaultToken(1)) {
        return 11;
    }

    ENTROPY_FUNCTION()
    int defaultValue(DefaultToken token = DefaultToken(29)) const {
        return token.value();
    }

    void remember(int&) {
        _remembered = 11;
    }

    ENTROPY_FUNCTION()
    void remember(const int& value) {
        _remembered = value;
    }

    ENTROPY_FUNCTION()
    int remembered() const {
        return _remembered;
    }

private:
    int _remembered = 0;
};

class DerivedProbe : public Probe {
public:
    int virtualValue() const override {
        return 55;
    }
};

class HiddenBase {
public:
    virtual ~HiddenBase() = default;

    ENTROPY_FUNCTION()
    int hiddenValue() const {
        return 11;
    }

    ENTROPY_FUNCTION()
    int hiddenDefault(DefaultToken token = DefaultToken(37)) const {
        return token.value();
    }
};

class ENTROPY_CLASS() HidingProbe : public HiddenBase {
public:
    ENTROPY_FUNCTION()
    HidingProbe() = default;

    int hiddenValue() const {
        return 22;
    }

    int hiddenDefault(DefaultToken = DefaultToken(99)) const {
        return 22;
    }
};

class ENTROPY_CLASS() CreatedProbe {
public:
    explicit CreatedProbe(int&) : _value(11) {}

    ENTROPY_FUNCTION()
    explicit CreatedProbe(const int& value) : _value(value) {}

    ENTROPY_FUNCTION()
    int value() const {
        return _value;
    }

private:
    int _value;
};

class Stamped {
public:
    ENTROPY_FUNCTION()
    int id() const {
        return _id;
    }

private:
    friend struct StampAccess;

    int _id = 0;
};

struct StampAccess {
    ENTROPY_FUNCTION()
    static void set(Stamped& stamp, int id) {
        stamp._id = id;
    }
};

class ENTROPY_CLASS() Stamp : public Stamped {
public:
    int value() {
        return 11;
    }

    ENTROPY_FUNCTION()
    int value() const {
        return id();
    }

    int defaultValue(DefaultToken = DefaultToken(1)) {
        return 11;
    }

    ENTROPY_FUNCTION()
    int defaultValue(DefaultToken token = DefaultToken(29)) const {
        return id() + token.value();
    }
};

class ENTROPY_CLASS() HiddenStamp : public Stamped {
public:
    int id() const {
        return 99;
    }

    ENTROPY_FUNCTION()
    int baseId() const {
        return Stamped::id();
    }
};

ENTROPY_FUNCTION()
inline HiddenStamp makeHiddenStamp() {
    HiddenStamp stamp;
    StampAccess::set(stamp, 5);
    return stamp;
}

ENTROPY_FUNCTION()
inline HiddenStamp echoHiddenStamp(HiddenStamp stamp) {
    return stamp;
}

class VirtualIdentity {
public:
    ENTROPY_FUNCTION()
    virtual int id() const {
        return _id;
    }

private:
    friend struct VirtualIdentityAccess;

    int _id = 13;
};

struct VirtualIdentityAccess {
    ENTROPY_FUNCTION()
    static void set(VirtualIdentity& stamp, int id) {
        stamp._id = id;
    }
};

inline int virtualIdentityCalls = 0;

class ENTROPY_CLASS() VirtualStamp : public VirtualIdentity {
public:
    int id() const override {
        ++virtualIdentityCalls;
        return VirtualIdentity::id();
    }
};

ENTROPY_FUNCTION()
inline VirtualStamp makeVirtualStamp() {
    return {};
}

inline int retainedCalls = 0;
inline int releasedCalls = 0;
inline int wrongLifetimeCalls = 0;

class LifetimeBase {
public:
    virtual ~LifetimeBase() = default;

    void retain() {
        ++wrongLifetimeCalls;
    }

    ENTROPY_FUNCTION(Retain)
    virtual void retain() const noexcept {
        ++retainedCalls;
    }

    void release() {
        ++wrongLifetimeCalls;
    }

    ENTROPY_FUNCTION(Release)
    virtual void release() const noexcept {
        ++releasedCalls;
    }
};

class ENTROPY_CLASS() Counter : public LifetimeBase {
public:
    ENTROPY_FUNCTION()
    Counter() = default;

    // Factory results must preserve the actual object address.
    Counter* operator&() { return nullptr; }

    // Generated lifetime calls deliberately name the declaring base, without virtual dispatch.
    void retain() const noexcept override {
        ++wrongLifetimeCalls;
    }

    void release() const noexcept override {
        ++wrongLifetimeCalls;
    }
};

template <typename T>
class CounterPtr {
public:
    CounterPtr() = default;

    ENTROPY_FUNCTION(Adopt)
    explicit CounterPtr(T* pointer) : _pointer(pointer) {}

    CounterPtr(const CounterPtr& other) : _pointer(other._pointer) {
        if (_pointer != nullptr) {
            static_cast<const LifetimeBase*>(_pointer)->LifetimeBase::retain();
        }
    }

    CounterPtr(CounterPtr&& other) noexcept : _pointer(std::exchange(other._pointer, nullptr)) {}

    CounterPtr& operator=(CounterPtr other) noexcept {
        std::swap(_pointer, other._pointer);
        return *this;
    }

    ~CounterPtr() {
        if (_pointer != nullptr) {
            static_cast<const LifetimeBase*>(_pointer)->LifetimeBase::release();
        }
    }

    ENTROPY_FUNCTION()
    T* get() const {
        return _pointer;
    }

    T& operator*() const {
        return *_pointer;
    }

private:
    T* _pointer = nullptr;
};

template <typename T, typename... Arguments>
ENTROPY_FUNCTION()
CounterPtr<T> createCounter(Arguments&&... arguments) {
    return CounterPtr<T>(new T(std::forward<Arguments>(arguments)...));
}

struct CounterMirror {
    CounterPtr<Counter> counter;
};

inline Counter counter;

ENTROPY_FUNCTION()
inline Counter* returnCounter() {
    return std::addressof(counter);
}

ENTROPY_FUNCTION()
inline Counter& returnCounterReference()
{
    return counter;
}

ENTROPY_FUNCTION()
inline CounterPtr<Counter> returnCounterWrapper() {
    return CounterPtr<Counter>(std::addressof(counter));
}

ENTROPY_FUNCTION()
inline bool takeCounterWrapper(CounterPtr<Counter> value) {
    return value.get() == std::addressof(counter);
}

ENTROPY_FUNCTION()
inline CounterMirror returnCounterMirror() {
    return CounterMirror{CounterPtr<Counter>(std::addressof(counter))};
}

ENTROPY_FUNCTION()
inline bool takeCounterMirror(CounterMirror value) {
    return value.counter.get() == std::addressof(counter);
}

}  // namespace fixture
