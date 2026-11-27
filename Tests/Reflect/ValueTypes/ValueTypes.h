/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

#pragma once

#include <string>
#include <vector>

#include "../../../src/TypeSystem/Annotations.h"

namespace fixture {

enum class Mode { First, Second };

struct Leaf {
    float weight = 1.0f;
    Mode mode = Mode::First;
};

struct Inner {
    std::string name;
    Leaf leaf;
    int count = 0;
};

struct Sibling {
    bool enabled = true;
};

struct ENTROPY_CLASS() Marked {
    ENTROPY_FIELD() int number = 0;
};

struct ENTROPY_CLASS() Settings {
    struct Entry {
        std::string path;
        Sibling sibling;
    };

    ENTROPY_FIELD() Inner inner;
    ENTROPY_FIELD() std::vector<Entry> entries;
    ENTROPY_FIELD() std::vector<Sibling> siblings;
    ENTROPY_FIELD() Marked marked;
    ENTROPY_FIELD() int total = 0;
};

}  // namespace fixture
