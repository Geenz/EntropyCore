#pragma once

#include "FixtureApi.h"

namespace fixture {

// The enum is bound because a marked function uses it; C# folds its name into the struct's.
enum class Probe {
    Low,
    High
};

ENTROPY_FUNCTION() inline int level(Probe probe) {
    return static_cast<int>(probe);
}

struct ENTROPY_CLASS() PROBE {
    ENTROPY_FIELD() int size = 0;
};

}  // namespace fixture
