/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 */

/**
 * @file SwigAdmission.h
 * @brief Binder fixture: every shape the SWIG admission rule binds or omits, generation only
 */

#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "FixtureApi.h"

namespace fixture {

enum class Color : int {
    Red = 1,
    Green = 2
};

struct ENTROPY_CLASS() Inner {
    ENTROPY_FIELD()
    int x = 0;
};

ENTROPY_FUNCTION()
int takeIntRef(int& value);

ENTROPY_FUNCTION()
int& giveIntRef();

ENTROPY_FUNCTION()
int takeConstIntRef(const int& value);

ENTROPY_FUNCTION()
const int& giveConstIntRef();

ENTROPY_FUNCTION()
int takeIntPtr(int* value);

ENTROPY_FUNCTION()
int* giveIntPtr();

ENTROPY_FUNCTION()
int takeIntPtrPtr(int** value);

ENTROPY_FUNCTION()
int** giveIntPtrPtr();

ENTROPY_FUNCTION()
int takeColorRef(Color& value);

ENTROPY_FUNCTION()
Color& giveColorRef();

ENTROPY_FUNCTION()
int takeConstColorRef(const Color& value);

ENTROPY_FUNCTION()
const Color& giveConstColorRef();

ENTROPY_FUNCTION()
int takeColorPtr(Color* value);

ENTROPY_FUNCTION()
Color* giveColorPtr();

ENTROPY_FUNCTION()
int takeStringRef(std::string& value);

ENTROPY_FUNCTION()
std::string& giveStringRef();

ENTROPY_FUNCTION()
int takeConstStringRef(const std::string& value);

ENTROPY_FUNCTION()
const std::string& giveConstStringRef();

ENTROPY_FUNCTION()
int takeStringPtr(std::string* value);

ENTROPY_FUNCTION()
std::string* giveStringPtr();

ENTROPY_FUNCTION()
int takeInnerPtrPtr(Inner** value);

ENTROPY_FUNCTION()
Inner** giveInnerPtrPtr();

ENTROPY_FUNCTION()
int takeCString(const char* text);

ENTROPY_FUNCTION()
const char* giveCString();

ENTROPY_FUNCTION()
int takeMutableCString(char* text);

ENTROPY_FUNCTION()
char* giveMutableCString();

ENTROPY_FUNCTION()
int takeVoidPtr(void* data);

ENTROPY_FUNCTION()
void* giveVoidPtr();

ENTROPY_FUNCTION()
Inner& giveInnerRef();

ENTROPY_FUNCTION()
const Inner& giveConstInnerRef();

class ENTROPY_CLASS() Abstract {
public:
    virtual ~Abstract() = default;

    ENTROPY_FUNCTION()
    virtual int ping() const = 0;
};

struct ENTROPY_CLASS() Held : std::enable_shared_from_this<Held> {
    ENTROPY_FIELD()
    int v = 0;
};

ENTROPY_FUNCTION()
std::shared_ptr<Abstract> makeAbstract();

ENTROPY_FUNCTION()
std::shared_ptr<Held> makeHeld();

union NoProxy {
    int hidden;
    float other;
};

ENTROPY_FUNCTION()
std::vector<NoProxy> giveNoProxies();

ENTROPY_FUNCTION()
int takeNoProxies(const std::vector<NoProxy>& values);

ENTROPY_FUNCTION()
std::optional<NoProxy> giveNoProxyOptional();

ENTROPY_FUNCTION()
std::vector<Inner> giveInners();

template <typename T>
class ENTROPY_CLASS() Op {
public:
    ENTROPY_FUNCTION()
    const T& value() const {
        return _value;
    }

    ENTROPY_FUNCTION()
    int status() const {
        return 7;
    }

    T _value{};
};

using AbstractOp ENTROPY_CLASS() = Op<std::shared_ptr<Abstract>>;

using IntOp ENTROPY_CLASS() = Op<int>;

ENTROPY_FUNCTION()
AbstractOp makeAbstractOp();

ENTROPY_FUNCTION()
IntOp makeIntOp();

struct ENTROPY_CLASS() ArrayFields {
    ENTROPY_FUNCTION()
    ArrayFields();

    ENTROPY_FIELD()
    Inner inners[2];

    ENTROPY_FIELD()
    int values[4];

    ENTROPY_FIELD()
    Color colors[2];

    ENTROPY_FIELD()
    const int fixed[2] = {5, 6};

    ENTROPY_FIELD()
    int grid[2][3];
};

struct ENTROPY_CLASS() StringFields {
    ENTROPY_FUNCTION()
    StringFields();

    ENTROPY_FIELD()
    const char* title;

    ENTROPY_FIELD()
    const char* names[2];

    ENTROPY_FIELD()
    int count = 0;
};

template <typename Derived>
struct Counted {
    int count() const {
        return 1;
    }
};

struct ENTROPY_CLASS() Widget : Counted<Widget> {
    ENTROPY_FIELD()
    int x = 3;
};

template <typename T>
struct ENTROPY_CLASS() SpecBase {
    ENTROPY_FUNCTION()
    int specValue() const;
};

struct ENTROPY_CLASS() SpecDerived : public SpecBase<int> {
    ENTROPY_FIELD()
    int specOwn = 0;
};

struct ENTROPY_CLASS() SpecGrand : public SpecDerived {
    ENTROPY_FIELD()
    int specGrandOwn = 0;
};

ENTROPY_FUNCTION()
SpecBase<int> makeSpecBase();

class ENTROPY_CLASS() SharedBase {
public:
    virtual ~SharedBase() = default;

    ENTROPY_FUNCTION()
    int baseValue() const;
};

ENTROPY_FUNCTION()
std::shared_ptr<SharedBase> makeSharedBase();

class ENTROPY_CLASS() PlainDerived : public SharedBase {
public:
    ENTROPY_FUNCTION()
    int derivedValue() const;
};

struct ENTROPY_CLASS() PlainBase {
    ENTROPY_FIELD()
    int a = 0;
};

struct ENTROPY_CLASS() PlainChild : PlainBase {
    ENTROPY_FIELD()
    int b = 0;
};

class ENTROPY_CLASS() Session {
public:
    ENTROPY_FUNCTION()
    Session();

    ENTROPY_FUNCTION()
    int value() const;

    ENTROPY_FUNCTION()
    int pair(Session*, Session* other);

    int stored = 17;
};

ENTROPY_FUNCTION()
std::shared_ptr<Session> openSession();

ENTROPY_FUNCTION()
int touchUnnamed(Session*);

ENTROPY_FUNCTION()
int touchNamed(Session* session);

struct ENTROPY_CLASS() Sized {
    ENTROPY_FUNCTION()
    int size();

    ENTROPY_FUNCTION()
    int size() const;
};

ENTROPY_FUNCTION()
int take(Inner* inner);

ENTROPY_FUNCTION()
int take(Inner& inner);

ENTROPY_FUNCTION()
int over(int value);

ENTROPY_FUNCTION()
int over(long value);

ENTROPY_FUNCTION()
int pick(int value);

ENTROPY_FUNCTION()
int pick(Color value);

ENTROPY_FUNCTION()
int wait(std::chrono::milliseconds duration);

ENTROPY_FUNCTION()
int wait(long long count);

ENTROPY_FUNCTION()
int fill(Color color);

ENTROPY_FUNCTION()
int fill(int count = 1, int extra = 2);

struct ENTROPY_CLASS() Bag {
    ENTROPY_FIELD()
    std::vector<Inner> params;

    ENTROPY_FIELD()
    Inner event;

    ENTROPY_FIELD()
    std::vector<int> from;

    ENTROPY_FIELD()
    int lock = 2;

    ENTROPY_FUNCTION()
    int property() const;
};

ENTROPY_FUNCTION()
int lock(int value);

ENTROPY_FUNCTION()
int property(int value);

struct ENTROPY_CLASS() event {
    ENTROPY_FUNCTION()
    event();

    ENTROPY_FIELD()
    int code = 4;
};

enum class checked : int {
    yes = 1
};

ENTROPY_FUNCTION()
int useChecked(checked value);

template <typename T>
struct ENTROPY_CLASS() Cell {
    ENTROPY_FUNCTION()
    T get() const;

    T value{};
};

struct ENTROPY_CLASS() Label {
    ENTROPY_FUNCTION()
    explicit Label(const char* text);

    ENTROPY_FUNCTION()
    explicit Label(const std::string& text);

    ENTROPY_FUNCTION()
    explicit Label(int count);

    ENTROPY_FUNCTION()
    explicit Label(long count);
};

template <typename T>
class ENTROPY_CLASS() Slot {
public:
    ENTROPY_FUNCTION()
    Slot();

    ENTROPY_FUNCTION()
    void put(T item);

    ENTROPY_FUNCTION()
    void put(int item);

    ENTROPY_FUNCTION()
    void solo(T item);
};

using LongSlot ENTROPY_CLASS() = Slot<long>;

using ColorSlot ENTROPY_CLASS() = Slot<Color>;

using readonly ENTROPY_CLASS() = Cell<int>;

ENTROPY_FUNCTION()
readonly makeReadonly();

ENTROPY_FUNCTION(nullable, "inner")
int defaults(int count = 1, unsigned int mask = 2u, float ratio = 0.5f, bool flag = true,
             const std::string& label = "a\"b\\c", Inner* inner = nullptr, Color color = Color::Green,
             Inner fallback = Inner{});

enum class DeadKind { Added, Removed };

struct DeadEvent {
    DeadKind kind;
    int code;
};

struct DeadPayload {
    int size;
};

struct DeadMixed {
    int size;
};

struct LiveItem {
    int size;
};

ENTROPY_FUNCTION()
void deadWatch(std::function<void(const DeadEvent&)> callback);

ENTROPY_FUNCTION()
int deadConsume(std::vector<DeadPayload*> payloads);

ENTROPY_FUNCTION()
int deadMixed(const DeadMixed& mixed, int** raw);

ENTROPY_FUNCTION()
int consumeLiveItem(const LiveItem& item);

}  // namespace fixture
