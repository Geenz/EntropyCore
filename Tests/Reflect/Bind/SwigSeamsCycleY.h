#pragma once

#include "SwigSeamsCycleX.h"

namespace fixture {

class ENTROPY_CLASS()FIXTURE_EXPORT CycleY {
public:
    ENTROPY_FUNCTION()
    explicit CycleY(int tag = 2);

    ~CycleY();

    ENTROPY_FUNCTION()
    int tag() const;

    ENTROPY_FUNCTION()
    int weigh(CycleX* other) const;

private:
    int _tag;
};

}  // namespace fixture
