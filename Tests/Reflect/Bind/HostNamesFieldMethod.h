#pragma once

#include "FixtureApi.h"

namespace fixture {

// The C# field count becomes Count, the name of the method.
struct ENTROPY_CLASS() Tally {
    ENTROPY_FIELD() int count = 0;

    ENTROPY_FUNCTION() int Count() const {
        return count;
    }
};

}  // namespace fixture
