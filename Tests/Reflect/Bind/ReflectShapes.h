/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file ReflectShapes.h
 * @brief entropy-reflect binder fixture: mixed visibility, nested declarators, named and typed template arguments,
 * defaulted and pack template-ids, deduced declaration values, names nested in value specializations, decltype
 * fields, public sugar of private types and unnamed scopes, whose Reflect output must compile with correct offsets,
 * sizes and type text
 */

#pragma once

#include <array>
#include <climits>
#include <cstdint>
#include <vector>

#include "FixtureApi.h"

namespace fixture {

inline constexpr int kSize = 4;

inline int globalValue = 0;

enum class Color : int {
    Red,
    Green
};

struct Limits {
    static constexpr int kCount = 3;
};

template <typename Value>
struct Holder {
    Value held{};

    struct Nested {
        int depth = 1;
    };
};

template <template <typename> class Template>
struct TemplateHolder {
    Template<int> held{};
};

template <int* Pointer>
struct PointerHolder {
    int held = 2;
};

template <Color Hue>
struct ColorHolder {
    int held = 3;
};

template <auto Value>
struct AutoHolder {
    int held = 4;
};

template <typename Value = int>
struct DefaultBox {
    Value held{};
};

template <typename First, typename Second = int, int Count = 3>
struct PartBox {
    First first{};
    Second second{};
};

template <typename... Values>
struct Pack {
    int held = 6;
};

template <unsigned long long Value>
struct WideHolder {
    int held = 7;
};

template <decltype(auto) Value>
struct ReferenceHolder {
    int held = 9;
};

template <auto Value>
struct ValueBox {
    enum class Kind : int {
        A,
        B
    };

    struct Inner {
        int depth = 3;
    };

    using Alias = Inner;
};

template struct ValueBox<Color::Green>;

inline void overloaded(int) {}

inline void overloaded(double) {}

namespace {

struct Concealed {
    int depth = 8;
};

}  // namespace

struct Owner {
    int value = 0;
};

struct Base {
protected:
    using Hidden = int;
    using Exported = int;

    enum class Level : int {
        Low,
        High
    };

    struct Part {
        int weight = 2;
    };
};

class ENTROPY_CLASS() Shapes : public Base {
    using Number = int;
    using Base::Hidden;

    enum class Mode : uint8_t {
        Off,
        On
    };

    struct Inner {
        int depth = 3;
    };

    struct PrivateHolder {
    public:
        struct PublicInside {
            int level = 5;
        };
    };

    template <typename Value>
    using PrivateTemplate = Holder<Value>;

    static constexpr int kPrivateCount = 2;

public:
    using Base::Exported;
    using PublicMode = Mode;
    using Base::Level;
    using Base::Part;
    using Levels = std::vector<Base::Level>;

    ENTROPY_FIELD()
    Number number = 1;

    ENTROPY_FIELD()
    Hidden hidden = 2;

    ENTROPY_FIELD()
    Exported exported = 3;

    ENTROPY_FIELD()
    PrivateTemplate<int> privateTemplate{};

    ENTROPY_FIELD()
    Mode mode = Mode::On;

    ENTROPY_FIELD()
    Inner inner;

    ENTROPY_FIELD()
    PrivateHolder::PublicInside publicInside;

    ENTROPY_FIELD()
    std::vector<Mode> modes;

    ENTROPY_FIELD()
    Holder<Inner> holderOfPrivate{};

    ENTROPY_FIELD()
    Holder<Inner>::Nested nestedOfPrivate;

    ENTROPY_FIELD()
    int Owner::* Owner::* nested = nullptr;

    ENTROPY_FIELD()
    int* Owner::* memberOfPointer = nullptr;

    ENTROPY_FIELD()
    int Owner::** pointerToMember = nullptr;

    ENTROPY_FIELD()
    int (Owner::* Owner::* methodMember)(int) = nullptr;

    ENTROPY_FIELD()
    Holder<int> holderOfInt{};

    ENTROPY_FIELD()
    std::array<int, 2 + 2> literal{};

    ENTROPY_FIELD()
    std::array<int, kSize> sized{};

    ENTROPY_FIELD()
    std::array<int, Limits::kCount> counted{};

    ENTROPY_FIELD()
    std::array<int, kPrivateCount> privateCounted{};

    ENTROPY_FIELD()
    PointerHolder<&globalValue> pointed;

    ENTROPY_FIELD()
    ColorHolder<Color::Green> colored;

    ENTROPY_FIELD()
    TemplateHolder<Holder> templated;

    struct {
        int horizontal = 7;
    } unnamedRecord;

    ENTROPY_FIELD()
    enum {
        Zero,
        One
    } unnamedEnum = One;

    ENTROPY_FIELD()
    AutoHolder<1> intValue;

    ENTROPY_FIELD()
    AutoHolder<1u> unsignedValue;

    ENTROPY_FIELD()
    AutoHolder<'a'> charValue;

    ENTROPY_FIELD()
    AutoHolder<1ll> longLongValue;

    ENTROPY_FIELD()
    AutoHolder<true> boolValue;

    ENTROPY_FIELD()
    AutoHolder<Color::Green> publicEnumValue;

    ENTROPY_FIELD()
    AutoHolder<static_cast<Color>(1)> castEnumValue;

    ENTROPY_FIELD()
    AutoHolder<static_cast<Color>(7)> enumValueWithoutName;

    ENTROPY_FIELD()
    AutoHolder<Mode::On> privateEnumValue;

    ENTROPY_FIELD()
    AutoHolder<static_cast<Mode>(7)> privateCastValue;

    ENTROPY_FIELD()
    AutoHolder<INT_MIN> intMinimum;

    ENTROPY_FIELD()
    AutoHolder<LLONG_MIN> longLongMinimum;

    ENTROPY_FIELD()
    AutoHolder<static_cast<short>(7)> shortValue;

    ENTROPY_FIELD()
    AutoHolder<std::int64_t{5}> sugaredValue;

    ENTROPY_FIELD()
    AutoHolder<nullptr> nullValue;

    ENTROPY_FIELD()
    AutoHolder<static_cast<int*>(nullptr)> typedNull;

    ENTROPY_FIELD()
    ColorHolder<static_cast<Color>(1)> castColor;

    ENTROPY_FIELD()
    ColorHolder<static_cast<Color>(7)> castColorWithoutName;

    ENTROPY_FIELD()
    DefaultBox<> allDefaulted;

    ENTROPY_FIELD()
    PartBox<char> partlyDefaulted;

    ENTROPY_FIELD()
    Pack<> emptyPack;

    ENTROPY_FIELD()
    int Pack<int, char>::* packMember = nullptr;

    ENTROPY_FIELD()
    PublicMode publicMode = PublicMode::On;

    ENTROPY_FIELD()
    Level level = Level::High;

    ENTROPY_FIELD()
    Part part;

    ENTROPY_FIELD()
    Levels levels;

    struct {
        struct Inside {
            int level = 9;
        };

        Inside inside;
    } wrapper;

    ENTROPY_FIELD()
    decltype(wrapper)::Inside insideUnnamed;

    ENTROPY_FIELD()
    Concealed concealed;

    ENTROPY_FIELD()
    WideHolder<18446744073709551615ull> wideMaximum;

    ENTROPY_FIELD()
    AutoHolder<static_cast<void (*)(int)>(&overloaded)> overloadedAddress;

    ENTROPY_FIELD()
    ReferenceHolder<(globalValue)> referenceValue;

    ENTROPY_FIELD()
    ReferenceHolder<&globalValue> referencePointer;

    ENTROPY_FIELD()
    ReferenceHolder<static_cast<const int*>(&globalValue)> constPointer;

    ENTROPY_FIELD()
    ReferenceHolder<static_cast<const int&>(globalValue)> constReference;

    ENTROPY_FIELD()
    ValueBox<INT_MIN>::Kind nestedMinimum = ValueBox<INT_MIN>::Kind::B;

    ENTROPY_FIELD()
    ValueBox<INT_MIN>::Alias nestedAlias;

    ENTROPY_FIELD()
    ValueBox<LLONG_MIN>::Inner nestedWide;

    ENTROPY_FIELD()
    ValueBox<nullptr>::Inner nestedNull;

    ENTROPY_FIELD()
    ValueBox<static_cast<int*>(nullptr)>::Inner nestedTypedNull;

    ENTROPY_FIELD()
    ValueBox<Color::Green>::Kind nestedExplicit = ValueBox<Color::Green>::Kind::A;

    ENTROPY_FIELD()
    decltype(globalValue + 1) sum = 0;

    ENTROPY_FIELD()
    decltype(unnamedEnum) unnamedAgain = One;
};

}  // namespace fixture
