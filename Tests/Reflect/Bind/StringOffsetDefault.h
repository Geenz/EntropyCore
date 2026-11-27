/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file StringOffsetDefault.h
 * @brief entropy-reflect binder fixture: string parameters defaulted to a pointer at an offset into a literal or an array
 */

#pragma once

#include "FixtureApi.h"

#include <string>
#include <string_view>

namespace fixture {

inline constexpr char STORED_TEXT[] = "prefixvalue";

ENTROPY_FUNCTION()
int offsetLiteral(const char* text = "prefixvalue" + 6);

ENTROPY_FUNCTION()
int subscriptLiteral(const char* text = &"prefixvalue"[6]);

ENTROPY_FUNCTION()
int zeroOffsetLiteral(const char* text = "prefixvalue" + 0);

ENTROPY_FUNCTION()
int terminatorLiteral(const char* text = "prefixvalue" + 11);

ENTROPY_FUNCTION()
int pastEndLiteral(const char* text = "prefixvalue" + 12);

ENTROPY_FUNCTION()
int offsetArray(const char* text = STORED_TEXT + 6);

ENTROPY_FUNCTION()
int rawEmbeddedNull(const char* text = "ab\0cd");

ENTROPY_FUNCTION()
int normalString(std::string text = "value");

ENTROPY_FUNCTION()
int normalView(std::string_view text = "value");

ENTROPY_FUNCTION()
int embeddedNullString(std::string text = "ab\0cd");

ENTROPY_FUNCTION()
int embeddedNullView(std::string_view text = "ab\0cd");

ENTROPY_FUNCTION()
int explicitLengthView(std::string_view text = std::string_view("ab\0cd", 5));

}  // namespace fixture
