#pragma once

#include "FixtureApi.h"

namespace fixture {

// Each function's C# PascalCase spelling is a type's name: the function keeps its native C# name, in either order.
ENTROPY_FUNCTION() inline int gizmo() {
    return 7;
}

struct ENTROPY_CLASS() Gizmo {
    ENTROPY_FIELD() int size = 0;
};

struct ENTROPY_CLASS() Widget {
    ENTROPY_FIELD() int size = 0;
};

ENTROPY_FUNCTION() inline Widget widget(int size) {
    Widget made;
    made.size = size;
    return made;
}

// The C# spelling of widget() is Widget, a type this class takes as a parameter.
struct ENTROPY_CLASS() Bench {
    ENTROPY_FUNCTION() int widget(const Widget& part) const {
        return part.size + 1;
    }
};

}  // namespace fixture
