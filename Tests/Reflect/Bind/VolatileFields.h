/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file VolatileFields.h
 * @brief Native reflection fixture preserving scalar, alias, and pointer cv qualifiers
 */

#pragma once

#include "FixtureApi.h"

namespace fixture {

template <typename First, typename Second>
struct ENTROPY_CLASS() FieldPair {
    ENTROPY_FIELD()
    First first;

    ENTROPY_FIELD()
    Second second;
};

using IntFieldPair ENTROPY_CLASS() = FieldPair<int, int>;

using Number = int;
using Pointer = int*;

struct ENTROPY_CLASS() Registers {
    ENTROPY_FIELD()
    volatile int status = 0;

    ENTROPY_FIELD()
    const volatile int flags = 1;

    ENTROPY_FIELD()
    volatile Number alias = 0;

    ENTROPY_FIELD()
    volatile int* pointee = nullptr;

    ENTROPY_FIELD()
    int* volatile pointer = nullptr;

    ENTROPY_FIELD()
    const volatile int* const volatile qualified = nullptr;

    ENTROPY_FIELD()
    volatile Pointer pointerAlias = nullptr;
};

}  // namespace fixture
