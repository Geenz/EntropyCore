/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file Callable.h
 * @brief entropy-reflect binder fixture: a function named by a plain alias leaves C++ as a result and as a foreign slot argument
 */

#pragma once

#include <cstdint>
#include <functional>

#include "FixtureApi.h"

namespace fixture {

using Predicate = std::function<bool(uint32_t)>;

class Counter {
public:
    Counter(const Counter&) = delete;
    Counter& operator=(const Counter&) = delete;

    ENTROPY_FUNCTION(Retain)
    void addRef() const noexcept;

    ENTROPY_FUNCTION(Release)
    void dropRef() const noexcept;

protected:
    Counter() noexcept = default;
    virtual ~Counter();
};

class ENTROPY_CLASS() Registry {
public:
    ENTROPY_FUNCTION()
    Registry();

    ENTROPY_FUNCTION()
    Predicate filter() const;
};

class ENTROPY_CLASS() Subscriber : public Counter {
public:
    ENTROPY_FUNCTION()
    Subscriber();

    ENTROPY_FUNCTION()
    virtual void install(Predicate predicate) = 0;
};

}  // namespace fixture
