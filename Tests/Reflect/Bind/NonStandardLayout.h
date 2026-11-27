/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file NonStandardLayout.h
 * @brief entropy-reflect binder fixture: every class layout, mixed visibility included, whose Reflect, C and C# output
 * compiles with correct offsets
 */

#pragma once

#include <atomic>
#include <cstdint>

#include "FixtureApi.h"

#if defined(_MSC_VER)
#define FIXTURE_NO_UNIQUE_ADDRESS [[msvc::no_unique_address]]
#else
#define FIXTURE_NO_UNIQUE_ADDRESS [[no_unique_address]]
#endif

namespace fixture {

class ENTROPY_CLASS() Object {
    int _flag = 0;

public:
    ENTROPY_FIELD()
    int anotherFlag = 1;
};

class ENTROPY_CLASS() Mixed {
public:
    ENTROPY_FUNCTION()
    explicit Mixed(int seed)
        : first(seed), _guarded(seed + 1), _hidden(seed + 2), second(static_cast<float>(seed)) {}

    ~Mixed() {}

    ENTROPY_FUNCTION()
    int hidden() const {
        return _hidden;
    }

    ENTROPY_FIELD()
    int first = 0;

protected:
    int _guarded = 0;

private:
    int _hidden = 0;

public:
    ENTROPY_FIELD()
    float second = 0;
};

class ENTROPY_CLASS() Polymorphic {
public:
    virtual ~Polymorphic();

    ENTROPY_FIELD()
    int value = 0;
};

class ENTROPY_CLASS() PolymorphicMixed {
    int _hidden = 0;

public:
    virtual ~PolymorphicMixed() {}

    virtual int step() const {
        return _hidden;
    }

    ENTROPY_FIELD()
    int value = 0;
};

class ENTROPY_CLASS() BaseFields {
public:
    ENTROPY_FIELD()
    int baseValue = 1;
};

class ENTROPY_CLASS() DerivedFields : public BaseFields {
public:
    ENTROPY_FIELD()
    int derivedValue = 2;
};

class ENTROPY_CLASS() ProtectedBase {
public:
    ENTROPY_FIELD()
    int protectedBaseValue = 3;
};

class ENTROPY_CLASS() PrivateBase {
public:
    ENTROPY_FIELD()
    int privateBaseValue = 4;
};

class ENTROPY_CLASS() HiddenBases : protected ProtectedBase, private PrivateBase {
public:
    ENTROPY_FIELD()
    int hiddenValue = 5;
};

class ENTROPY_CLASS() LeftFields {
public:
    ENTROPY_FIELD()
    int leftValue = 6;
};

class ENTROPY_CLASS() RightFields {
public:
    ENTROPY_FIELD()
    int rightValue = 7;
};

class ENTROPY_CLASS() MultipleBases : public LeftFields, public RightFields {
public:
    ENTROPY_FIELD()
    int multipleValue = 8;
};

class ENTROPY_CLASS() VirtualRoot {
public:
    ENTROPY_FIELD()
    int rootValue = 9;
};

class ENTROPY_CLASS() VirtualDerived : public virtual VirtualRoot {
public:
    ENTROPY_FIELD()
    int virtualValue = 10;
};

class ENTROPY_CLASS() DiamondLeft : public virtual VirtualRoot {
public:
    ENTROPY_FIELD()
    int diamondLeftValue = 11;
};

class ENTROPY_CLASS() DiamondRight : public virtual VirtualRoot {
public:
    ENTROPY_FIELD()
    int diamondRightValue = 12;
};

class ENTROPY_CLASS() Diamond : public DiamondLeft, public DiamondRight {
public:
    ENTROPY_FIELD()
    int diamondValue = 13;
};

class Counted {
public:
    Counted(const Counted&) = delete;
    Counted& operator=(const Counted&) = delete;

    ENTROPY_FUNCTION(Retain)
    void addRef() const noexcept {
        _count.fetch_add(1, std::memory_order_relaxed);
    }

    ENTROPY_FUNCTION(Release)
    void dropRef() const noexcept {
        if (_count.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            delete this;
        }
    }

protected:
    Counted() noexcept = default;
    virtual ~Counted() = default;

private:
    mutable std::atomic<uint32_t> _count{1};
};

class ENTROPY_CLASS() Tracked : public Counted {
public:
    ENTROPY_FUNCTION()
    Tracked() {}

    ~Tracked() override {}

    ENTROPY_FIELD()
    int level = 14;

private:
    int _hidden = 0;
};

class ENTROPY_CLASS() Aligned {
public:
    ENTROPY_FIELD()
    uint8_t tag = 1;

    ENTROPY_FIELD()
    alignas(64) float wide = 2.0f;
};

#pragma pack(push, 1)
class ENTROPY_CLASS() Packed {
public:
    ENTROPY_FIELD()
    uint8_t packedByte = 1;

    ENTROPY_FIELD()
    int32_t packedInt = 2;

    ENTROPY_FIELD()
    double packedDouble = 3.0;
};
#pragma pack(pop)

class Empty {};

class ENTROPY_CLASS() NoUniqueAddress {
public:
    FIXTURE_NO_UNIQUE_ADDRESS Empty empty;

    ENTROPY_FIELD()
    int value = 15;
};

struct Inner {
    int horizontal = 0;
    int vertical = 0;
};

class ENTROPY_CLASS() Anonymous {
public:
    ENTROPY_FIELD()
    int before = 16;

    union {
        int asInt = 0;
        float asFloat;
    };

    struct {
        int left = 0;
        int right = 0;
    };

    int values[4] = {1, 2, 3, 4};

    ENTROPY_FIELD()
    Inner inner;

    ENTROPY_FIELD()
    int after = 17;
};

class ENTROPY_CLASS() WithReference {
public:
    explicit WithReference(int& target) : ref(target) {}

    ENTROPY_FIELD()
    int before = 18;

    int& ref;

    ENTROPY_FIELD()
    int after = 19;
};

class ENTROPY_CLASS() Example {
    using Number = int;

public:
    ENTROPY_FIELD()
    Number value = 20;
};

}  // namespace fixture
