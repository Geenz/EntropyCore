/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file Inner.h
 * @brief entropy-reflect listed-header fixture: a bound class in a listed header reached through an include path
 */

#pragma once

#include "FixtureApi.h"

namespace fixture {

class ENTROPY_CLASS() Inner {
public:
    ENTROPY_FUNCTION()
    Inner() = default;
};

}  // namespace fixture
