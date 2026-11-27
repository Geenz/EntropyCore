/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file BoxCast.h
 * @brief entropy-reflect binder fixture: boxed records upcast to an unboxed base and to boxed bases, each at a nonzero
 * offset
 */

#pragma once

#include <cstdint>
#include <memory>

#include "FixtureApi.h"

namespace fixture {

class Pad {
public:
    virtual ~Pad() = default;

    int64_t padding[3] = {1, 2, 3};
};

inline int liveLeaves = 0;
inline int liveConstLeaves = 0;

class ENTROPY_CLASS() Plain {
public:
    ENTROPY_FUNCTION()
    int plainValue() const {
        return plainField;
    }

    int plainField = 17;
};

class ENTROPY_CLASS() Shared {
public:
    ENTROPY_FUNCTION()
    int sharedValue() const {
        return sharedField;
    }

    int sharedField = 23;
};

class ENTROPY_CLASS() Leaf : public Pad, public Plain, public Shared {
public:
    Leaf() {
        ++liveLeaves;
    }

    ~Leaf() override {
        --liveLeaves;
    }

    ENTROPY_FUNCTION()
    int leafValue() const {
        return 41;
    }
};

class ENTROPY_CLASS() ConstShared {
public:
    ENTROPY_FUNCTION()
    int constSharedValue() const {
        return constSharedField;
    }

    ENTROPY_FUNCTION(lifetime, "owner", "this", "remove")
    void forget(Plain* owner) const {
        static_cast<void>(owner);
    }

    int constSharedField = 31;
};

class ENTROPY_CLASS() ConstLeaf : public Pad, public ConstShared {
public:
    ConstLeaf() {
        ++liveConstLeaves;
    }

    ~ConstLeaf() override {
        --liveConstLeaves;
    }

    ENTROPY_FUNCTION()
    int constLeafValue() const {
        return 43;
    }
};

ENTROPY_FUNCTION()
inline std::shared_ptr<Leaf> createLeaf() {
    return std::make_shared<Leaf>();
}

ENTROPY_FUNCTION()
inline std::shared_ptr<Shared> createShared() {
    return std::make_shared<Shared>();
}

ENTROPY_FUNCTION()
inline std::shared_ptr<const ConstLeaf> createConstLeaf() {
    return std::make_shared<const ConstLeaf>();
}

ENTROPY_FUNCTION()
inline std::shared_ptr<const ConstShared> createConstShared() {
    return std::make_shared<const ConstShared>();
}

ENTROPY_FUNCTION()
inline int liveLeafCount() {
    return liveLeaves;
}

ENTROPY_FUNCTION()
inline int liveConstLeafCount() {
    return liveConstLeaves;
}

ENTROPY_FUNCTION(lifetime, "owner", "value", "remove")
inline void forgetShared(Plain* owner, std::shared_ptr<Shared> value) {
    static_cast<void>(owner);
    static_cast<void>(value);
}

}  // namespace fixture
