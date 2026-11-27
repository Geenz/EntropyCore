/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file CompatWidget.h
 * @brief entropy-reflect binder fixture: a standard-layout class with an enum parameter and two ordered fields, and a polymorphic class with two ordered virtuals, for the compatibility baseline
 */

#pragma once

#include <cstdint>

#include "FixtureApi.h"

namespace fixture {

enum class Mode : uint8_t {
    Off,
    On
};

template <auto Value>
struct Tag {
    int held = 1;
};

class ENTROPY_CLASS() Widget {
public:
    ENTROPY_FUNCTION()
    Widget();

    ~Widget();

    ENTROPY_FUNCTION()
    void apply(Mode mode);

    ENTROPY_FIELD()
    int first = 0;

    ENTROPY_FIELD()
    float second = 0.0f;

    ENTROPY_FIELD()
    Tag<static_cast<Mode>(1)> tag;
};

class ENTROPY_CLASS() Gadget {
public:
    virtual ~Gadget();

    virtual void start();

    virtual void stop();
};

}  // namespace fixture
