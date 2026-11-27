/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file NonStandardLayoutBitFields.h
 * @brief entropy-reflect binder fixture: public bit-fields of every kind next to normal fields, reached by the Reflect
 * output through read and write, and public fields whose types use private nested names
 */

#pragma once

#include <cstdint>

#include "FixtureApi.h"

namespace fixture {

enum class Level : uint8_t {
    Off,
    Low,
    High
};

using Row = int32_t[4];

class ENTROPY_CLASS() Bits {
public:
    ENTROPY_FIELD()
    uint32_t before = 0x11;

    ENTROPY_FIELD()
    int32_t signedBits : 5 = -3;

    ENTROPY_FIELD()
    uint32_t unsignedBits : 7 = 9;

    ENTROPY_FIELD()
    bool flag : 1 = true;

    ENTROPY_FIELD()
    Level level : 8 = Level::Low;

    // Unmarked on purpose: a zero-width separator is never reflected.
    uint32_t : 0;

    ENTROPY_FIELD()
    const uint32_t fixed : 3 = 5;

    ENTROPY_FIELD()
    uint32_t after = 0x22;

    ENTROPY_FIELD()
    Row values = {1, 2, 3, 4};

private:
    int32_t _hidden = 7;
};

template <typename Value>
struct Holder {
    Value held;
};

class ENTROPY_CLASS() PrivateNames {
private:
    using Number = int;

    enum class Mode : uint8_t {
        Off,
        On
    };

    struct Inner {
        int depth = 3;
    };

    template <typename Value>
    struct Wrapper {
        Value wrapped;
    };

    struct Secret {
        using Count = int;
    };

public:
    struct Open {
        using Count = int;
    };

    ENTROPY_FIELD()
    Number number = 1;

    ENTROPY_FIELD()
    Mode mode = Mode::On;

    ENTROPY_FIELD()
    Inner inner;

    ENTROPY_FIELD()
    Holder<Number> held = {4};

    ENTROPY_FIELD()
    Wrapper<int> wrapped = {5};

    ENTROPY_FIELD()
    Secret::Count secretCount = 6;

    ENTROPY_FIELD()
    Open::Count openCount = 7;
};

}  // namespace fixture
