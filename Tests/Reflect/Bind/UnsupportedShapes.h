/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 */

/**
 * @file UnsupportedShapes.h
 * @brief Binder fixture: a private enum behind a constructor, a public alias of its container and an overloaded method, an unnamed record field type, a floating value argument and an anonymous-namespace class, which the generators do not lower
 */

#pragma once

#include <cstdint>
#include <vector>

#include "FixtureApi.h"

namespace fixture {

template <auto Value>
struct Floating {
    int held = 1;
};

class ENTROPY_CLASS() Unsupported {
private:
    enum class Mode : int32_t {
        Off,
        On
    };

public:
    using Modes = std::vector<Mode>;

    ENTROPY_FUNCTION()
    Unsupported() = default;

    ENTROPY_FUNCTION()
    explicit Unsupported(Mode mode) : _mode(mode) {}

    ENTROPY_FUNCTION()
    explicit Unsupported(Modes modes) {
        if (!modes.empty()) {
            _mode = modes.front();
        }
    }

    ENTROPY_FUNCTION()
    void apply(Mode value) {
        _mode = value;
    }

    void apply(int value) {
        _mode = static_cast<Mode>(value);
    }

    ENTROPY_FIELD()
    struct {
        int horizontal = 1;
    } unnamedRecord;

#ifdef FIXTURE_UNSUPPORTED_FLOATING
    // Only the Reflect case defines it: its error ends a run before the C and C# modules build.
    ENTROPY_FIELD()
    Floating<1.5> floating;
#endif

private:
    Mode _mode = Mode::Off;
};

#ifdef FIXTURE_UNSUPPORTED_CONCEALED
// Only the Concealed cases define it: Select's error for it ends a run before any module reports.
namespace {

class ENTROPY_CLASS() Concealed {
public:
    ENTROPY_FUNCTION()
    Concealed() = default;

    ENTROPY_FIELD()
    int depth = 1;
};

}  // namespace
#endif

}  // namespace fixture
