#pragma once

#include "FixtureApi.h"

namespace fixture {

class CycleY;

// CycleX and CycleY use each other by pointer, so their headers cannot be separate seams.
class ENTROPY_CLASS()FIXTURE_EXPORT CycleX {
public:
    ENTROPY_FUNCTION()
    explicit CycleX(int tag = 1);

    ~CycleX();

    ENTROPY_FUNCTION()
    int tag() const;

    ENTROPY_FUNCTION()
    int weigh(CycleY* other) const;

private:
    int _tag;
};

}  // namespace fixture
