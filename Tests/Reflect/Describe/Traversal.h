/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file Traversal.h
 * @brief Describer fixture for expanding specializations and unused exception specifications
 */

#pragma once

#define SAMPLE_API() [[clang::annotate("sample::api")]]

namespace sample {

template <typename T>
struct SAMPLE_API() Nest {
    SAMPLE_API()
    Nest<Nest<T>>* first;
    SAMPLE_API()
    Nest<Nest<T>>* second;
};

using Root SAMPLE_API() = Nest<int>;

template <typename T>
struct PointerGrowth {
    PointerGrowth<T*>* next;
};

using PointerRoot SAMPLE_API() = PointerGrowth<int>;

template <typename T>
struct SAMPLE_API() PrivateGrowth {
private:
    void next(PrivateGrowth<T*>*);
};

using PrivateRoot SAMPLE_API() = PrivateGrowth<int>;

template <int N>
struct ValueGrowth {
    ValueGrowth<N + 1>* next;
};

using ValueRoot SAMPLE_API() = ValueGrowth<0>;

template <typename T>
struct Finite {
    T value;
};

using FiniteRoot SAMPLE_API() = Finite<Finite<int>>;

template <typename T>
struct Terminating {
    Terminating<Terminating<T>>* next;
};

template <>
struct Terminating<Terminating<int>> {
    int end;
};

using TerminatingRoot SAMPLE_API() = Terminating<int>;

template <typename T>
struct ExceptionSpecs {
    void unused() noexcept(sizeof(typename T::Missing) > 0) {}

    SAMPLE_API()
    int selected() noexcept(sizeof(T) > 0) {
        return 1;
    }
};

using UnusedException SAMPLE_API() = ExceptionSpecs<int>;
// A source use resolves this valid specification; reflection itself does not demand it.
static_assert(noexcept(static_cast<UnusedException*>(nullptr)->selected()));

template <typename T>
struct DefaultedException {
    DefaultedException() noexcept(sizeof(typename T::Missing) > 0) = default;
    int value;
};

using UnusedDefaultedException SAMPLE_API() = DefaultedException<int>;

static_assert(sizeof(Root) > 0);
static_assert(sizeof(PointerRoot) > 0);
static_assert(sizeof(PrivateRoot) > 0);
static_assert(sizeof(ValueRoot) > 0);
static_assert(sizeof(FiniteRoot) > 0);
static_assert(sizeof(TerminatingRoot) > 0);
static_assert(sizeof(UnusedException) > 0);
static_assert(sizeof(UnusedDefaultedException) > 0);

}  // namespace sample
