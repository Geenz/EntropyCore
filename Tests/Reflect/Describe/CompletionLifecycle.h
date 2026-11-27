/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file CompletionLifecycle.h
 * @brief Equivalent compiler demand orders must produce the same identities and semantic facts
 */

#pragma once

#define LIFECYCLE_API [[clang::annotate("sample::api")]]

namespace lifecycle
{

template <class T>
struct Closures
{
    decltype([] { return T(); }) first;
    decltype([] { return T(); }) second;
};

template <class T>
struct Indirect
{
    Closures<T> value;
};

template <class T>
struct Defaults
{
    static void apply(int count = sizeof(T));
};

#if defined(LIFECYCLE_WARM)
inline Indirect<int> materialized;
inline void unrelated()
{
    Defaults<long long>::apply();
}
#endif

LIFECYCLE_API void take(Indirect<int>, Defaults<long long>);

template <class T, class F = decltype([] {})>
struct Argument
{
};

struct FirstFriend
{
    friend void use(Argument<int>) __attribute__((annotate("sample::api")));
    friend void use(Argument<int>) __attribute__((annotate("sample::api")));
};

struct SecondFriend
{
    friend void use(Argument<int>) __attribute__((annotate("sample::api")));
};

template <class T>
struct Bad
{
    using Missing = typename T::missing;
    static constexpr bool value = true;
};

template <class T>
struct Wrap
{
    Wrap() noexcept(Bad<T>::value);
    explicit Wrap(int) noexcept;
};

#if defined(LIFECYCLE_REVERSE)
struct LIFECYCLE_API Second
{
    Wrap<int> value;
};
#endif

struct LIFECYCLE_API First
{
    Wrap<int> value;
};

#if !defined(LIFECYCLE_REVERSE)
struct LIFECYCLE_API Second
{
    Wrap<int> value;
};
#endif

struct LIFECYCLE_API Derived : First
{
};

struct LIFECYCLE_API Nested
{
    Second value;
};

struct LIFECYCLE_API Array
{
    Wrap<int> value[2];
};

struct LIFECYCLE_API Initialized
{
    Wrap<int> value{0};
};

struct LIFECYCLE_API Explicit
{
    Explicit() noexcept(false) = default;
    Wrap<int> value;
};

template <class T>
int failingInitializer() noexcept(Bad<T>::value);

template <class T>
struct InitializerDependency
{
    int value = failingInitializer<T>();
};

using InitializerRoot LIFECYCLE_API = InitializerDependency<int>;

template <class T>
struct FailedAssertion
{
    static_assert(sizeof(T) == 0);
    static constexpr bool value = true;
};

template <class T>
int recoveredInitializer() noexcept(FailedAssertion<T>::value);

template <class T>
struct InitializerTrigger
{
    int value = recoveredInitializer<T>();
};

template <class T>
struct InitializerNoexcept
{
    bool value = noexcept(recoveredInitializer<T>());
};

template <class T>
struct InitializerNoexcept2
{
    bool value = noexcept(recoveredInitializer<T>());
};

#if defined(LIFECYCLE_REVERSE)
LIFECYCLE_API void initializerOrder(InitializerNoexcept2<int>, InitializerNoexcept<int>, InitializerTrigger<int>);
#else
LIFECYCLE_API void initializerOrder(InitializerTrigger<int>, InitializerNoexcept<int>, InitializerNoexcept2<int>);
#endif

union LIFECYCLE_API UnionInitialized
{
    Wrap<int> inactive;
    int active = 0;
};

struct Throwing
{
    Throwing() noexcept(false);
};

union LIFECYCLE_API UnionKnown
{
    Throwing inactive;
    int active = 0;
};

template <class T>
struct Compare
{
    bool operator==(const Compare&) const noexcept(Bad<T>::value);
};

struct LIFECYCLE_API ComparisonFirst
{
    Compare<int> value;
    bool operator==(const ComparisonFirst&) const = default;
};

struct LIFECYCLE_API ComparisonSecond
{
    Compare<int> value;
    bool operator==(const ComparisonSecond&) const = default;
};

}  // namespace lifecycle

#undef LIFECYCLE_API
