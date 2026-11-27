#pragma once

#include "FixtureApi.h"

namespace fixture {

// Selected with entropy::class and entropy::function only: number is in the interface by the class-plus-field rule.
struct ENTROPY_CLASS() Value {
    ENTROPY_FIELD() int number = 7;

    ENTROPY_FUNCTION() int twice() const {
        return number * 2;
    }
};

}  // namespace fixture
