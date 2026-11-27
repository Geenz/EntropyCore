/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file TimerResolution.h
 * @brief Platform-neutral control of the OS timer resolution that timed waits round to
 */

#pragma once

#include <chrono>

namespace EntropyEngine {
namespace Core {
namespace Concurrency {

/// Asks the OS for timed waits accurate to @p period; returns the period granted, zero when none was.
/// Pair with releaseTimerResolution(granted).
std::chrono::nanoseconds requestTimerResolution(std::chrono::nanoseconds period);

/// Gives back a period returned by requestTimerResolution().
void releaseTimerResolution(std::chrono::nanoseconds granted);

}  // namespace Concurrency
}  // namespace Core
}  // namespace EntropyEngine
