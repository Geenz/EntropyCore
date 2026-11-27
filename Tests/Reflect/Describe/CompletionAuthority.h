/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file CompletionAuthority.h
 * @brief Compiler creation and recovery facts remain independent of reference and demand order
 */

#pragma once

#define AUTHORITY_API [[clang::annotate("sample::api")]]

namespace authority
{

// Retry bookkeeping must not add unselected compiler declarations to reflection demand.
template <class T>
struct Unused : T
{
    using typename T::Type;
    Type ignored(Type);
};

template <class T, class F = decltype([] { return 1; })>
struct Closure
{
    using Self = Closure;
    Self* next;
    Self copy();
    friend void consume(Closure) __attribute__((annotate("sample::api")));
    T value;
};

struct First
{
    Closure<int> value;
};

struct Second
{
    Closure<int> value;
};

template <class F = decltype([] {})>
using Alias = F;

using AliasFirst = Alias<>;
using AliasSecond = Alias<>;
static_assert(!__is_same(AliasFirst, AliasSecond));

template <class F = decltype([] {})>
F make();

using FunctionFirst = decltype(make());
using FunctionSecond = decltype(make());
static_assert(!__is_same(FunctionFirst, FunctionSecond));

template <class T>
using Body = decltype([] {});

#if defined(AUTHORITY_WARM)
using UnrelatedBody = Body<int>;
#endif

using BodyFirst = Body<int>;
using BodySecond = Body<int>;
using BodyOther = Body<char>;
static_assert(!__is_same(BodyFirst, BodySecond));

template <class T>
auto returned(T) -> decltype([] {});

using ReturnFirst = decltype(returned(0));
using ReturnSecond = decltype(returned(0));
static_assert(__is_same(ReturnFirst, ReturnSecond));

template <class T>
struct NestedOwner
{
    template <class F = decltype([] {})>
    struct Nested
    {
        using Self = Nested;
    };

    Nested<> first;
    Nested<> second;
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
    AUTHORITY_API explicit Wrap(int) noexcept(Bad<T>::value);
};

struct Inherit : Wrap<int>
{
    using Wrap<int>::Wrap;
};

struct Inherit2 : Wrap<int>
{
    using Wrap<int>::Wrap;
};

template <class T>
struct TraitFirst
{
    AUTHORITY_API void run() noexcept(__is_nothrow_constructible(T));
};

template <class T>
struct TraitSecond
{
    AUTHORITY_API void run() noexcept(__is_nothrow_constructible(T));
};

template <class T>
struct RequiresFirst
{
    AUTHORITY_API void run() noexcept(requires { { T() } noexcept; });
};

template <class T>
struct RequiresSecond
{
    AUTHORITY_API void run() noexcept(requires { { T() } noexcept; });
};

template <class T>
concept Safe = requires { { T() } noexcept; };

template <class T>
constexpr bool SafeValue = __is_nothrow_constructible(T);

template <class T>
struct CachedFirst
{
    AUTHORITY_API void conceptValue() noexcept(Safe<T>);
    AUTHORITY_API void variableValue() noexcept(SafeValue<T>);
};

template <class T>
struct CachedSecond
{
    AUTHORITY_API void conceptValue() noexcept(Safe<T>);
    AUTHORITY_API void variableValue() noexcept(SafeValue<T>);
};

template <class T>
struct Independent
{
    Independent() noexcept(Bad<T>::value);
    Independent(int) noexcept;
    ~Independent() noexcept;
};

template <class T>
struct Alternate
{
    AUTHORITY_API void construct() noexcept(__is_nothrow_constructible(T, int));
    AUTHORITY_API void destroy() noexcept(__is_nothrow_destructible(T));
};

template <class T>
struct FailedInner
{
    static_assert(sizeof(T) == 0);
    int value;
};

template <class T>
struct FailedOuter
{
    FailedInner<T> value;
};

struct Good
{
    Good() noexcept;
};

template <class T>
struct EnumOwner
{
    enum class Bad { Value = sizeof(typename T::missing) };
    enum class Good { Value = sizeof(T) };
};

using EnumRoot AUTHORITY_API = EnumOwner<int>;

template <class T>
struct Associated
{
    static_assert(sizeof(T) > 1);
    T value;
};

struct AUTHORITY_API FriendOwner
{
    friend void unavailableFriend(FriendOwner, Associated<char>) __attribute__((annotate("sample::api")));
    friend void availableFriend(FriendOwner, Associated<int>) __attribute__((annotate("sample::api")));
};

template <class T>
int defaultFunction() noexcept(Bad<T>::value);

template <class T>
struct DefaultProjection
{
    bool value = noexcept(defaultFunction<T>());
    int bad = sizeof(typename T::missing);
    int good = 7;
    void unavailable(int value = sizeof(typename T::missing));
    void available(int value = 7) noexcept;
};

AUTHORITY_API void defaults(DefaultProjection<int>);

#if defined(AUTHORITY_WARM)
inline DefaultProjection<int> initializedDefaults{.value = false, .bad = 1};
#endif

#if defined(AUTHORITY_WARM)
inline First firstInstance;
inline Second secondInstance;
inline NestedOwner<int> nestedFirstInstance;
inline NestedOwner<long> nestedSecondInstance;
#endif

#define AUTHORITY_FIRST \
    AUTHORITY_API void first(First, Inherit, TraitFirst<Wrap<int>>, RequiresFirst<Wrap<int>>, CachedFirst<Wrap<int>>); \
    AUTHORITY_API void aliasFirst(AliasFirst); \
    AUTHORITY_API void functionFirst(FunctionFirst); \
    AUTHORITY_API void bodyFirst(BodyFirst, BodyOther); \
    AUTHORITY_API void returnFirst(ReturnFirst); \
    AUTHORITY_API void nestedFirst(NestedOwner<int>); \
    AUTHORITY_API void pointer(FailedInner<short>*);

#define AUTHORITY_SECOND \
    AUTHORITY_API void second(Second, Inherit2, TraitSecond<Wrap<int>>, RequiresSecond<Wrap<int>>, CachedSecond<Wrap<int>>); \
    AUTHORITY_API void aliasSecond(AliasSecond); \
    AUTHORITY_API void functionSecond(FunctionSecond); \
    AUTHORITY_API void bodySecond(BodySecond); \
    AUTHORITY_API void returnSecond(ReturnSecond); \
    AUTHORITY_API void nestedSecond(NestedOwner<long>); \
    AUTHORITY_API void complete(FailedOuter<short>);

#if defined(AUTHORITY_REVERSE)
AUTHORITY_SECOND
AUTHORITY_FIRST
#else
AUTHORITY_FIRST
AUTHORITY_SECOND
#endif

AUTHORITY_API void positive(TraitFirst<Good>, RequiresFirst<Good>, CachedFirst<Good>, CachedSecond<Good>,
                            TraitFirst<Independent<int>>, Alternate<Independent<int>>);

}  // namespace authority

#undef AUTHORITY_SECOND
#undef AUTHORITY_FIRST
#undef AUTHORITY_API
