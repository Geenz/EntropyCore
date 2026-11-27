#pragma once

#include "SwigSeamsA.h"

#include <memory>

namespace fixture {

// Not listed by any unit and not selected: it is admitted only because a listed header uses it.
struct Hooks {
    ENTROPY_FIELD()
    std::shared_ptr<Listener> listener;

    ENTROPY_FIELD()
    int scale = 1;
};

}  // namespace fixture
