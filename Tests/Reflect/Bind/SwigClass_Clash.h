#pragma once

#include "FixtureApi.h"

namespace fixture {

class ENTROPY_CLASS() ClashBeta {
public:
    ENTROPY_FUNCTION()
    ClashBeta() = default;

    ENTROPY_FUNCTION()
    int beta() const {
        return 2;
    }
};

}  // namespace fixture
