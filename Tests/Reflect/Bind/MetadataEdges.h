/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 */

/**
 * @file MetadataEdges.h
 * @brief entropy-reflect binder fixture: defaults that depend on evaluation context, reflection field shapes, inline namespaces, virtual destructors, typed annotation arguments and unsupported defaulted parameters; FIXTURE_EDGE_* defines select the cases
 */

#pragma once

#include "FixtureApi.h"

#if defined(FIXTURE_EDGE_SOURCE_LOCATION)
#include <source_location>
#endif

#if defined(FIXTURE_EDGE_UNIQUE)
#include <memory>
#endif

namespace fixture {

#if defined(FIXTURE_EDGE_INLINE_V2)
inline namespace v2 {
#else
inline namespace v1 {
#endif

struct ENTROPY_CLASS() Versioned {
    ENTROPY_FIELD()
    int value = 0;
};

ENTROPY_FUNCTION()
int versionedCall(int value);

}  // namespace

ENTROPY_FUNCTION()
int definedNegativeShift(int value = -1 << 3);

ENTROPY_FUNCTION()
unsigned int definedUnsignedShift(unsigned int value = 1u << 31);

struct ENTROPY_CLASS() VirtualDestructor {
    ENTROPY_FIELD()
    int value = 0;

    virtual ~VirtualDestructor() = default;
};

struct ENTROPY_CLASS() PlainDestructor {
    ENTROPY_FIELD()
    int value = 0;

    ~PlainDestructor() = default;
};

#if defined(FIXTURE_EDGE_ARGUMENTS)
struct ENTROPY_CLASS() TypedArguments {
    ENTROPY_FIELD("a\0b", "", nullptr, 3u, "3", 0.1f)
    int tagged = 0;
};
#endif

#if defined(FIXTURE_EDGE_SOURCE_LOCATION)
ENTROPY_FUNCTION()
int locationDefault(std::source_location location = std::source_location::current());
#endif

#if defined(FIXTURE_EDGE_FUNC)
struct ENTROPY_CLASS() FunctionNamed {
    ENTROPY_FUNCTION()
    const char* name(const char* text = __func__) const;
};
#endif

#if defined(FIXTURE_EDGE_FILE)
ENTROPY_FUNCTION()
const char* fileDefault(const char* path = __FILE__);
#endif

#if defined(FIXTURE_EDGE_UNDEFINED)
ENTROPY_FUNCTION()
int overflowDefault(int value = 2147483647 + 1);

ENTROPY_FUNCTION()
long shiftDefault(long value = 1L << 40);

ENTROPY_FUNCTION()
int convertDefault(int value = (int)1e30);
#endif

#if defined(FIXTURE_EDGE_FLEXIBLE)
struct ENTROPY_CLASS() Flexible {
    ENTROPY_FIELD()
    int count;

    ENTROPY_FIELD()
    int items[];
};
#endif

#if defined(FIXTURE_EDGE_ANONYMOUS)
struct ENTROPY_CLASS() AnonymousShape {
    ENTROPY_FIELD()
    struct {
        int horizontal;
    } shape;
};
#endif

#if defined(FIXTURE_EDGE_UNNAMED_BITFIELD)
struct ENTROPY_CLASS() Padded {
    ENTROPY_FIELD()
    int : 3;

    ENTROPY_FIELD()
    int named : 5;
};
#endif

#if defined(FIXTURE_EDGE_UNIQUE)
struct Hidden {
    int value = 0;
};

struct ENTROPY_CLASS() HolderA {
    ENTROPY_FUNCTION()
    HolderA(std::unique_ptr<Hidden> hidden = nullptr);
};

struct ENTROPY_CLASS() HolderB {
    ENTROPY_FUNCTION()
    HolderB(std::unique_ptr<Hidden> hidden = nullptr);

    ENTROPY_FUNCTION()
    explicit HolderB(int count, std::unique_ptr<Hidden> hidden = nullptr);
};
#endif

}  // namespace fixture
