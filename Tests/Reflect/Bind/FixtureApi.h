/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file FixtureApi.h
 * @brief entropy-reflect binder fixture: the production markers every Tests/Reflect/Bind case declares its API with
 */

#pragma once

#include "../../../src/TypeSystem/Annotations.h"

namespace fixture {

#if defined(ENTROPY_REFLECT_PARSE) && defined(__clang__)
using enum EntropyEngine::Core::ReflectPurpose;
#endif

}  // namespace fixture

// Cases whose native owner is a shared library name the symbols consumers need.
#if defined(_WIN32) && defined(FIXTURE_SHARED_OWNER)
#if defined(owner_EXPORTS)
#define FIXTURE_EXPORT __declspec(dllexport)
#else
#define FIXTURE_EXPORT __declspec(dllimport)
#endif
#pragma warning(disable : 4251)
#else
#define FIXTURE_EXPORT
#endif
