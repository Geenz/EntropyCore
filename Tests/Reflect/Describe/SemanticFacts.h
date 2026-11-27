/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file SemanticFacts.h
 * @brief Compiler-authoritative declaration, argument, type and operation facts
 */

#pragma once

#define FACTS_API() [[clang::annotate("sample::api")]]

namespace facts {

template <typename T>
struct LaterDefault;

template <typename T = int>
struct FACTS_API() LaterDefault {
    T value;
};

template <typename T>
T laterFunction(T value = 19);

template <typename T>
FACTS_API()
T laterFunction(T value);

template <typename T>
    requires(sizeof(T) > 0)
FACTS_API()
void leadingConstraint(T value);

template <typename T>
concept CompleteType = sizeof(T) > 0;

template <CompleteType T>
FACTS_API()
void parameterConstraint(T value);

struct FACTS_API() Defaults {
    FACTS_API() int later(int value);
};

inline int Defaults::later(int value = 17) {
    return value;
}

template <typename T>
struct FACTS_API() Child {
    T value{};
};

template <typename T>
struct Parent {
    Child<T> child;
};

using ParentRoot FACTS_API() = Parent<int>;

inline int object = 3;
inline constexpr int count = 4;

FACTS_API() int namedDefault(int value = count);

#define FACTS_COUNT count
FACTS_API() int macroDefault(int value = FACTS_COUNT + 1);
#undef FACTS_COUNT

/** @brief Dependent types retain structure without instantiating their declarations. */
template <typename T, int Count>
struct FACTS_API() DependentTypes
{
    typename T::value_type named;
    Child<T>* specialized;
    int sized[Count];
    DependentTypes* self;
};

template <auto Value>
struct ValueHolder {
    struct Nested {
        int value;
    };
};

template <auto& Value>
struct ReferenceHolder {};

template <auto Value>
using ValueAlias = ValueHolder<Value>;

using PointerRoot FACTS_API() = ValueHolder<static_cast<const int*>(&object)>;
using ReferenceRoot FACTS_API() = ReferenceHolder<static_cast<const int&>(object)>;
using AliasPointerRoot FACTS_API() = ValueAlias<static_cast<const int*>(&object)>;

template <auto First, typename Type, auto Last>
struct Reordered {};

template <typename Type, auto Value>
using ReorderedAlias = Reordered<Value, Type, nullptr>;

using ReorderedRoot FACTS_API() = ReorderedAlias<int, static_cast<const int*>(&object)>;

template <typename Type, int Count>
struct DefaultTarget {};

template <typename Type = int, int Count = 7>
using DefaultAlias = DefaultTarget<Type, Count>;

using AllDefaults FACTS_API() = DefaultAlias<>;
using SomeDefaults FACTS_API() = DefaultAlias<long>;

template <auto... Values>
struct ValuePack {};

using CastConstant FACTS_API() = ValuePack<long(count), bool(count)>;

template <typename Type, auto Value>
struct FACTS_API() Partial;

template <typename Type>
struct Partial<Type*, nullptr> {
    Type value = 0;
};

using PartialRoot FACTS_API() = Partial<const int*, nullptr>;

struct FACTS_API() NestedOnly {
    ValueHolder<static_cast<int*>(nullptr)>::Nested value;
};

template <typename... Types>
struct Pack {};

using NamedInteger = int;
using PackRoot FACTS_API() = Pack<NamedInteger, const int*>;

using ConstantInteger = const int;
using VolatileInteger = volatile int;

struct FACTS_API() Types {
    ConstantInteger constant = 1;
    VolatileInteger changing = 2;
    decltype((object)) reference = object;
    FACTS_API() void parameters(int values[3], const int count);
};

template <typename T>
struct Conditional {
    Conditional() = default;
    Conditional(const Conditional&)
        requires(sizeof(T) == sizeof(int))
    = default;
    Conditional(const Conditional&)
        requires(sizeof(T) != sizeof(int))
    = delete;
    FACTS_API()
    int category()
        requires(sizeof(T) == sizeof(int))
    {
        return 1;
    }
    FACTS_API()
    int category()
        requires(sizeof(T) != sizeof(int))
    {
        return 2;
    }
    FACTS_API()
    void unavailable() noexcept(sizeof(typename T::Missing) > 0)
        requires(sizeof(T) == 0)
    {}

private:
    FACTS_API()
    void privateUnavailable() noexcept(sizeof(typename T::Missing) > 0)
        requires(sizeof(T) == 0)
    {}
};

using ConditionalRoot FACTS_API() = Conditional<int>;

template <typename T>
struct FACTS_API() DestructorFirst {
    [[clang::annotate("facts::chosen")]]
    ~DestructorFirst()
        requires(sizeof(T) == sizeof(int))
    = default;

private:
    [[clang::annotate("facts::alternative")]]
    ~DestructorFirst()
        requires(sizeof(T) != sizeof(int))
    = delete;
};

template <typename T>
struct FACTS_API() DestructorLast {
private:
    [[clang::annotate("facts::alternative")]]
    ~DestructorLast()
        requires(sizeof(T) != sizeof(int))
    = delete;

public:
    [[clang::annotate("facts::chosen")]]
    ~DestructorLast()
        requires(sizeof(T) == sizeof(int))
    = default;
};

template <typename T>
struct FACTS_API() DestructorPrivate {
    ~DestructorPrivate()
        requires(sizeof(T) != sizeof(int))
    = default;

private:
    ~DestructorPrivate()
        requires(sizeof(T) == sizeof(int))
    = default;
};

template <typename T>
struct FACTS_API() DestructorDeleted {
    ~DestructorDeleted()
        requires(sizeof(T) == sizeof(int))
    = delete;
    ~DestructorDeleted()
        requires(sizeof(T) != sizeof(int))
    = default;
};

template <typename T>
struct FACTS_API() DestructorUnconstrained {
    ~DestructorUnconstrained() = default;
};

template <typename T>
struct FACTS_API() DestructorAmbiguous {
    ~DestructorAmbiguous()
        requires(sizeof(T) > 0)
    = default;
    ~DestructorAmbiguous()
        requires(sizeof(T) >= 1)
    = default;
};

template <typename T>
struct FACTS_API() DestructorUnavailable {
    ~DestructorUnavailable()
        requires(sizeof(T) == 0)
    = default;
};

template <typename T>
concept HasSize = sizeof(T) > 0;

template <typename T>
concept IntegerSize = HasSize<T> && sizeof(T) == sizeof(int);

template <typename T>
struct FACTS_API() DestructorMoreFirst {
    [[clang::annotate("facts::chosen")]]
    ~DestructorMoreFirst() requires IntegerSize<T> = default;
    ~DestructorMoreFirst() noexcept(sizeof(typename T::Missing) > 0) requires HasSize<T> {}
};

template <typename T>
struct FACTS_API() DestructorMoreLast {
    ~DestructorMoreLast() noexcept(sizeof(typename T::Missing) > 0) requires HasSize<T> {}
    [[clang::annotate("facts::chosen")]]
    ~DestructorMoreLast() requires IntegerSize<T> = default;
};

struct FACTS_API() DestructorOutOfLine {
    [[clang::annotate("facts::declaration")]] ~DestructorOutOfLine();
};

[[clang::annotate("facts::definition")]] inline DestructorOutOfLine::~DestructorOutOfLine() {}

struct FACTS_API() DestructorImplicit {};

using DestructorFirstRoot FACTS_API() = DestructorFirst<int>;
using DestructorLastRoot FACTS_API() = DestructorLast<int>;
using DestructorPrivateRoot FACTS_API() = DestructorPrivate<int>;
using DestructorDeletedRoot FACTS_API() = DestructorDeleted<int>;
using DestructorUnconstrainedRoot FACTS_API() = DestructorUnconstrained<int>;
using DestructorMoreFirstRoot FACTS_API() = DestructorMoreFirst<int>;
using DestructorMoreLastRoot FACTS_API() = DestructorMoreLast<int>;

template <typename T>
concept PublicDestruction = requires(T& value) { value.~T(); };

static_assert(PublicDestruction<DestructorFirstRoot>);
static_assert(PublicDestruction<DestructorLastRoot>);
static_assert(!PublicDestruction<DestructorPrivateRoot>);
static_assert(!PublicDestruction<DestructorDeletedRoot>);
static_assert(PublicDestruction<DestructorUnconstrainedRoot>);
static_assert(PublicDestruction<DestructorImplicit>);
static_assert(PublicDestruction<DestructorMoreFirstRoot>);
static_assert(PublicDestruction<DestructorMoreLastRoot>);
static_assert(PublicDestruction<DestructorOutOfLine>);

struct FACTS_API() AmbiguousDefault {
    AmbiguousDefault(int = 0);
    AmbiguousDefault(double = 0);
};

struct FACTS_API() MutableCopy {
    MutableCopy(MutableCopy&);
};

struct Base {};
struct Left : Base {};
struct Right : Base {};
struct FACTS_API() Diamond : Left, Right {};
struct VirtualLeft : virtual Base {};
struct VirtualRight : virtual Base {};
struct FACTS_API() VirtualDiamond : VirtualLeft, VirtualRight {};
struct FACTS_API() PrivateBase : private Base {};

/** @brief Dependent enum values remain unknown while independent values retain their integers. */
template <int Count>
struct FACTS_API() EnumValues
{
    enum Value
    {
        Known = 7,
        Dependent = Count,
        Successor,
        Reset = 9,
        KnownSuccessor
    };
};

using EnumValuesRoot FACTS_API() = EnumValues<4>;

/** @brief Inspecting an unused implicit copy must not instantiate its member's exception specification. */
template <typename T>
struct DeferredCopy
{
    DeferredCopy(const DeferredCopy&) noexcept(sizeof(typename T::Missing) > 0);
};

struct FACTS_API() DeferredOwner
{
    DeferredCopy<int> value;
};

struct ConstructorBase
{
    explicit ConstructorBase(int value);
};

/** @brief Inherited constructors and annotated hidden friends enter normal declaration traversal. */
struct FACTS_API() ConstructorDerived : ConstructorBase
{
    using ConstructorBase::ConstructorBase;

    FACTS_API()
    friend int hiddenValue(ConstructorDerived)
    {
        return 1;
    }
};

/** @brief Inheritance preserves constructor template parameters and constraints without evaluating their bodies. */
struct TemplateConstructorBase
{
    template <typename T>
    TemplateConstructorBase(T&& value) noexcept(sizeof(typename T::Missing) > 0)
        requires(sizeof(T) == sizeof(int));

    template <typename T>
    TemplateConstructorBase(T&& value) noexcept(sizeof(typename T::Missing) > 0)
        requires(sizeof(T) != sizeof(int));
};

struct FACTS_API() TemplateConstructorDerived : TemplateConstructorBase
{
    using TemplateConstructorBase::TemplateConstructorBase;
};

/** @brief The concrete friend is created only when the marked alias causes class instantiation. */
template <typename T>
struct FriendValue
{
    T value;

    FACTS_API()
    friend int inspectValue(const FriendValue& item)
    {
        return static_cast<int>(item.value);
    }
};

using IntegerFriendValue FACTS_API() = FriendValue<int>;

/** @brief An unannotated overload still participates in resolving an annotated hidden friend. */
struct FACTS_API() AmbiguousFriend
{
    FACTS_API() friend int inspectAmbiguous(AmbiguousFriend) { return 1; }
    friend int inspectAmbiguous(const AmbiguousFriend&) { return 2; }
};

/** @brief Omitting a default argument can change an otherwise exact ADL call into an ambiguous one. */
struct FACTS_API() DefaultFriend
{
    FACTS_API() friend int inspectDefault(DefaultFriend*, int value = 0) { return value; }
    friend int inspectDefault(DefaultFriend*) { return 2; }
};

inline constexpr int positions[] = {1, 2};

template <const int* Position>
struct PositionHolder
{};

using OffsetPosition FACTS_API() = PositionHolder<&positions[1]>;

static_assert(sizeof(LaterDefault<>) > 0);
static_assert(sizeof(ParentRoot) > 0);
static_assert(sizeof(PointerRoot) > 0);
static_assert(sizeof(ReferenceRoot) > 0);
static_assert(sizeof(AliasPointerRoot) > 0);
static_assert(sizeof(ReorderedRoot) > 0);
static_assert(sizeof(PartialRoot) > 0);
static_assert(sizeof(NestedOnly) > 0);
static_assert(sizeof(PackRoot) > 0);
static_assert(sizeof(ConditionalRoot) > 0);

}  // namespace facts
