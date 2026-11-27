#pragma once

#include "SwigSeamsA.h"

namespace fixture {

// Takes a director of another header, so its wrapper sits with the director.
ENTROPY_FUNCTION() FIXTURE_EXPORT
int pump(std::shared_ptr<Listener> listener, int value);

}  // namespace fixture
