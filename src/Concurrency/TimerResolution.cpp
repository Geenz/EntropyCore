/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

#include "TimerResolution.h"

#include <cstdint>
#include <format>

#include "../Logging/Logger.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <timeapi.h>
#endif

namespace EntropyEngine {
namespace Core {
namespace Concurrency {

#if defined(_WIN32)
/// Keeps Windows 11 honoring the raised resolution while the process is in the background or minimized.
static void ignoreTimerResolutionThrottling() {
#ifdef PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION
    PROCESS_POWER_THROTTLING_STATE state{};
    state.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    state.ControlMask = PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
    state.StateMask = 0;

    if (!SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &state, sizeof(state))) {
        ENTROPY_LOG_DEBUG(
            std::format("TimerResolution: timer resolution throttling opt-out failed (error {})", GetLastError()));
    }
#endif
}
#endif

std::chrono::nanoseconds requestTimerResolution(std::chrono::nanoseconds period) {
#if defined(_WIN32)
    ignoreTimerResolutionThrottling();

    int64_t periodMs = std::chrono::ceil<std::chrono::milliseconds>(period).count();
    TIMECAPS caps{};

    if (timeGetDevCaps(&caps, sizeof(caps)) == TIMERR_NOERROR) {
        if (periodMs < caps.wPeriodMin) {
            periodMs = caps.wPeriodMin;
        }
    } else {
        ENTROPY_LOG_WARNING(std::format("TimerResolution: timeGetDevCaps failed, requesting {} ms unclamped", periodMs));
    }

    if (timeBeginPeriod(static_cast<UINT>(periodMs)) != TIMERR_NOERROR) {
        ENTROPY_LOG_WARNING(
            std::format("TimerResolution: timeBeginPeriod({}) failed, timed waits keep the default resolution", periodMs));
        return std::chrono::nanoseconds::zero();
    }

    const std::chrono::nanoseconds granted = std::chrono::milliseconds(periodMs);

    if (granted > period) {
        ENTROPY_LOG_WARNING(std::format("TimerResolution: requested {} ns, granted {} ns", period.count(),
                                        granted.count()));
    }

    return granted;
#else
    return period;
#endif
}

void releaseTimerResolution([[maybe_unused]] std::chrono::nanoseconds granted) {
#if defined(_WIN32)
    const int64_t periodMs = std::chrono::duration_cast<std::chrono::milliseconds>(granted).count();

    if (periodMs > 0) {
        timeEndPeriod(static_cast<UINT>(periodMs));
    }
#endif
}

}  // namespace Concurrency
}  // namespace Core
}  // namespace EntropyEngine
