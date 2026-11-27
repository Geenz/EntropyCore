/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file NonStandardLayoutDeclarators.h
 * @brief entropy-reflect binder fixture: function-pointer, member-pointer and array fields, whose declarators the
 * Reflect output spells inside out
 */

#pragma once

#include "FixtureApi.h"

namespace fixture {

struct Payload {
    int amount = 0;
};

using Amount = int;

class ENTROPY_CLASS() Declarators {
public:
    int scale(int value) const {
        return value * factor;
    }

    ENTROPY_FIELD()
    int (*callback)(int) = nullptr;

    ENTROPY_FIELD()
    int (*nothrowCallback)(int) noexcept = nullptr;

    ENTROPY_FIELD()
    int (Declarators::*method)(int) const = nullptr;

    ENTROPY_FIELD()
    int (*row)[4] = nullptr;

    ENTROPY_FIELD()
    int values[4] = {1, 2, 3, 4};

    ENTROPY_FIELD()
    int (*(*factory)(int))(char) = nullptr;

    ENTROPY_FIELD()
    Payload Declarators::* recordMember = nullptr;

    ENTROPY_FIELD()
    Amount Declarators::* aliasMember = nullptr;

    int factor = 2;
};

}  // namespace fixture
