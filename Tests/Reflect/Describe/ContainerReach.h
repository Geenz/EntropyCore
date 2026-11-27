/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 */

/**
 * @file ContainerReach.h
 * @brief Element records reached only through the specialization arguments of reference, value and pointer parameters
 */

#pragma once

#include <vector>

#define REACH_API() [[clang::annotate("sample::api")]]

namespace reach {

struct ReferencedElement {
    int value;
};

struct MovedElement {
    int value;
};

struct AliasedElement {
    int value;
};

struct ValuedElement {
    int value;
};

struct HeldElement {
    int value;
};

struct Holder {
    std::vector<HeldElement> held;
};

struct PointedElement {
    int value;
};

using AliasedElements = std::vector<AliasedElement>;

REACH_API() int referenced(const std::vector<ReferencedElement>& elements);
REACH_API() int moved(std::vector<MovedElement>&& elements);
REACH_API() int aliased(const AliasedElements& elements);
REACH_API() int valued(std::vector<ValuedElement> elements);
REACH_API() int held(const std::vector<Holder>& holders);
REACH_API() int pointed(const std::vector<PointedElement>* elements);

}  // namespace reach
