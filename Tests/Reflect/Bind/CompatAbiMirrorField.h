/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file CompatAbiMirrorField.h
 * @brief entropy-reflect binder fixture: CompatAbi.h with Margins::left a double
 */

#pragma once

#include "FixtureApi.h"

namespace fixture {

struct Margins {
    int top = 0;
    double left = 0;
};

class ENTROPY_CLASS() Panel {
public:
    ENTROPY_FUNCTION()
    Panel();

    virtual ~Panel();

    virtual int depth() const;

    ENTROPY_FUNCTION()
    void layout(Margins margins);

    ENTROPY_FUNCTION()
    void take(unsigned long long count);
};

ENTROPY_FUNCTION()
int number();

}  // namespace fixture
