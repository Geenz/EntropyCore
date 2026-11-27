/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file SpecializationIds.h
 * @brief entropy-reflect binder fixture: two class template specializations bound through their aliases and an ordinary record, for the reflected ids
 */

#pragma once

#include "FixtureApi.h"

namespace fixture {

template <typename T>
struct ENTROPY_CLASS() Box {
    ENTROPY_FIELD()
    T value;
};

using IntBox ENTROPY_CLASS() = Box<int>;

using FloatBox ENTROPY_CLASS() = Box<float>;

struct ENTROPY_CLASS() Plain {
    ENTROPY_FIELD()
    int count = 0;
};

}  // namespace fixture
