#pragma once

#include "FixtureApi.h"

namespace fixture {

// C# compares type names case-insensitively, so these two collide there.
struct ENTROPY_CLASS() Probe {
    ENTROPY_FIELD() int first = 0;
};

struct ENTROPY_CLASS() PROBE {
    ENTROPY_FIELD() int second = 0;
};

}  // namespace fixture
