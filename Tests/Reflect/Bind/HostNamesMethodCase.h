#pragma once

#include "FixtureApi.h"

namespace fixture {

// The C# spelling of value() is Value, the other method.
struct ENTROPY_CLASS() Holder {
    ENTROPY_FUNCTION() int value() const {
        return 1;
    }

    ENTROPY_FUNCTION() int Value() const {
        return 2;
    }
};

}  // namespace fixture
