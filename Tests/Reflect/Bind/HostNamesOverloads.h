#pragma once

#include "FixtureApi.h"
#include <string>

namespace fixture {

// Every overload here stays bound on every host.
struct ENTROPY_CLASS() Store {
    ENTROPY_FUNCTION() int put(const char* volaryElementStorage) {
        return volaryElementStorage != nullptr;
    }

    ENTROPY_FUNCTION() int put(std::string text) {
        return static_cast<int>(text.size());
    }

    ENTROPY_FUNCTION() int pad(int base, int extra = 1) {
        return base + extra;
    }

    ENTROPY_FUNCTION() int pad(std::string text) {
        return static_cast<int>(text.size());
    }
};

template <typename Value>
struct ENTROPY_CLASS() Pack {
    ENTROPY_FUNCTION() Value take(Value value) const {
        return value;
    }

    ENTROPY_FUNCTION() Value take(Value first, Value second) const {
        return first + second;
    }
};

ENTROPY_FUNCTION() inline Pack<int> makePack() {
    return {};
}

}  // namespace fixture
