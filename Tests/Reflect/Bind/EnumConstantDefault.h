/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file EnumConstantDefault.h
 * @brief entropy-reflect binder fixture: enum parameters defaulted by named constants, one named like another enumerator
 */

#pragma once

#include "FixtureApi.h"

namespace fixture {

enum class Mode {
    Idle,
    Active
};

inline constexpr Mode DEFAULT_MODE = Mode::Active;

inline constexpr Mode Active = Mode::Idle;

extern const Mode EXTERN_MODE;

inline constexpr Mode CHAINED_MODE = DEFAULT_MODE;

inline Mode CURRENT_MODE = Mode::Active;

inline constexpr Mode& CURRENT_REFERENCE = CURRENT_MODE;

inline const Mode CONST_MODE = Mode::Active;

ENTROPY_FUNCTION()
int viaConstant(Mode mode = DEFAULT_MODE);

ENTROPY_FUNCTION()
int viaCollidingName(Mode mode = Active);

ENTROPY_FUNCTION()
int viaUnresolved(Mode mode = EXTERN_MODE);

ENTROPY_FUNCTION()
int viaEnumerator(Mode mode = Mode::Active);

ENTROPY_FUNCTION()
int viaConstantChain(Mode mode = CHAINED_MODE);

ENTROPY_FUNCTION()
int viaMutable(Mode mode = CURRENT_MODE);

ENTROPY_FUNCTION()
int viaMutableReference(Mode mode = CURRENT_REFERENCE);

ENTROPY_FUNCTION()
int viaNonConstexpr(Mode mode = CONST_MODE);

}  // namespace fixture
