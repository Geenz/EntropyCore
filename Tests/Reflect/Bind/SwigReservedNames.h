#pragma once

#include "FixtureApi.h"

namespace fixture {

class ENTROPY_CLASS() ReservedMember {
public:
    ENTROPY_FUNCTION()
    void Dispose();

    ENTROPY_FIELD()
    int count = 0;

    ENTROPY_FUNCTION()
    int count_get() const;
};

}
