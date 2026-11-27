#pragma once

#include "FixtureApi.h"

namespace fixture {

// Its seam and the one of SwigClass_Clash.h name the same C# module class.
class ENTROPY_CLASS() ClashAlpha {
public:
    ENTROPY_FUNCTION()
    ClashAlpha() = default;

    ENTROPY_FUNCTION()
    int alpha() const {
        return 1;
    }
};

}  // namespace fixture
