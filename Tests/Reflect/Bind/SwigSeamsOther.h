#pragma once

#include "SwigSeamsBase.h"

namespace fixture {

// Listed by two units, so each unit re-emits Base.h and this class.
class ENTROPY_CLASS()Probe : public virtual Object {
public:
    ENTROPY_FUNCTION()
    Probe() {}

    ~Probe() override {}

    ENTROPY_FUNCTION()
    Stats read() const {
        Stats stats;
        stats.count = 9;
        stats.label = "probe";
        return stats;
    }

    ENTROPY_FUNCTION()
    Color shade() const {
        return Color::Red;
    }

    ENTROPY_FUNCTION()
    std::vector<int> levels() const {
        return makeInts(2);
    }
};

}  // namespace fixture
