/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file Outer.h
 * @brief entropy-reflect listed-header fixture: a listed header outside the source root that includes Inner.h by its include spelling
 */

#pragma once

#include <Listed/Inner.h>

#include "FixtureApi.h"

namespace fixture {

/// Returns a copy of inner.
ENTROPY_FUNCTION()
Inner copyInner(const Inner& inner);

}  // namespace fixture
