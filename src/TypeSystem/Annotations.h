/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file Annotations.h
 * @brief Markers that select declarations for generated bindings and reflection
 *
 * ENTROPY_CLASS() goes after the class-key; ENTROPY_FUNCTION() goes on its own line directly above a
 * constructor or method. Every entropy-reflect parse sees ENTROPY_ANNOTATION() and the purposes; the
 * markers need the target's parse define (default ENTROPY_REFLECT_PARSE). Other compiles see empty macros.
 * ENTROPY_FIELD() goes on its own line directly above a public data member.
 * Every marker's arguments are recorded as written.
 *
 * @code
 * class ENTROPY_CLASS() WorkGraph : public Debug::Named
 * {
 * public:
 *     ENTROPY_FUNCTION()
 *     void execute();
 * };
 * @endcode
 */

#pragma once

#if defined(VOLARY_REFLECT_TOOL_PARSE) && defined(__clang__)
namespace EntropyEngine::Core {
/// Parse-only names that ENTROPY_FUNCTION() takes as its first argument.
enum ReflectPurpose {
    Retain,
    Release,
    Adopt,
    nullable,
    lifetime,
    lifetime_store,
    lifetime_release
};
}  // namespace EntropyEngine::Core

#define ENTROPY_ANNOTATION(definition) [[clang::annotate("entropy::annotation", definition)]]
#else
#define ENTROPY_ANNOTATION(definition)
#endif

#if defined(ENTROPY_REFLECT_PARSE) && defined(__clang__)
#define ENTROPY_CLASS(...) [[clang::annotate("entropy::class" __VA_OPT__(, ) __VA_ARGS__)]]
#define ENTROPY_FUNCTION(...) [[clang::annotate("entropy::function" __VA_OPT__(, ) __VA_ARGS__)]]
#define ENTROPY_FIELD(...) [[clang::annotate("entropy::field" __VA_OPT__(, ) __VA_ARGS__)]]
#else
#define ENTROPY_CLASS(...)
#define ENTROPY_FUNCTION(...)
#define ENTROPY_FIELD(...)
#endif
