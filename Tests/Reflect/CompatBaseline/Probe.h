/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file Probe.h
 * @brief entropy-reflect compatibility fixture: one bound function, whose baseline the scratch project creates and then changes
 */

#pragma once

#include <cstdint>

static_assert(PROBE_GLOBAL == 11 && PROBE_CONFIG == 22 && PROBE_OPTION == 33 && PROBE_GROUPED == 44 && PROBE_FORCED == 55);
static_assert(sizeof(PROBE_TEXT) == sizeof("target definitions"));

#if defined(PROBE_DLL_RUNTIME) && (!defined(_DLL) || !defined(_MT))
#error Reflection must preserve the target's MSVC runtime selection.
#endif
#if defined(PROBE_DEBUG_RUNTIME) && !defined(_DEBUG)
#error Reflection must preserve the target's Debug runtime selection.
#endif

struct PackingProbe
{
    char first;
    uint32_t second;
};

static_assert(sizeof(PackingProbe) == 5, "reflection must preserve the compiler's packing option");

#include "@ANNOTATIONS_HEADER@"

namespace probe {

ENTROPY_FUNCTION()
uint32_t number(uint32_t original);

}  // namespace probe
