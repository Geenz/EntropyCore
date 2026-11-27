/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

#pragma once

namespace sample {

template <typename T>
[[clang::annotate("sample::api")]] inline constexpr int selectedValue = 7;

template <typename T>
inline constexpr int hiddenValue = 9;

}  // namespace sample
