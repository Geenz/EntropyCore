/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 */

/**
 * @file SwigLongWidth.h
 * @brief entropy-reflect binder fixture: long, unsigned long and const long& crossings that depend on the target's long width; header free so any target parses it
 */

#pragma once

#include "FixtureApi.h"

namespace fixture {

ENTROPY_FUNCTION()
long shift(long value);

ENTROPY_FUNCTION()
unsigned long grow(unsigned long value);

ENTROPY_FUNCTION()
const long& clampLong(const long& value);

ENTROPY_FUNCTION()
const unsigned long& clampUnsigned(const unsigned long& value);

struct ENTROPY_CLASS() Wide {
    ENTROPY_FIELD()
    long signedAmount = 0;

    ENTROPY_FIELD()
    unsigned long unsignedAmount = 0;
};

}  // namespace fixture
