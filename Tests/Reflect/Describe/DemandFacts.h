/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 */

/**
 * @file DemandFacts.h
 * @brief Member definitions, explicit-specifier states, opaque identities and reference-free documentation
 */

#pragma once

#define DEMAND_API() [[clang::annotate("sample::api")]]

namespace demand
{

struct SurfaceDirect { int value; };
struct SurfacePointer { int value; };
struct SurfaceReference { int value; };
struct SurfaceAliasTarget { int value; };
struct SurfaceCallback { int value; };
using SurfaceAlias = SurfaceAliasTarget;

template <class T>
struct DEMAND_API() MarkedSurface
{
    T value;
};
using MarkedSurfaceAlias = MarkedSurface<int>;
using MarkedFloatSurfaceAlias = MarkedSurface<float>;

template <class T>
struct SurfaceCarrier;

DEMAND_API() void surfaces(SurfaceDirect direct, SurfacePointer* pointer, const SurfaceReference& reference,
                           const SurfaceAlias* alias, void (*callback)(SurfaceCallback*),
                           MarkedSurfaceAlias* markedAlias, const MarkedSurface<float>& markedReference,
                           MarkedSurface<char> markedValue, SurfaceCarrier<MarkedSurface<long>>* namingOnly);

template <class T>
struct DEMAND_API() RecursiveSurface
{
    RecursiveSurface<T*>* next;
    int value;
};
using RecursiveSurfaceAlias = RecursiveSurface<int>;

DEMAND_API() void recursiveSurface(RecursiveSurface<int>* value);
DEMAND_API() void independentSurface(RecursiveSurface<int*> value);

struct LookupBase
{
    struct Nested {};
    template <class T> struct Family {};
    enum class Choice { First };
    DEMAND_API() int value(int argument);
    DEMAND_API() int value(double argument);
    DEMAND_API() int mixed(int argument);
    int mixed(const int& argument);
    DEMAND_API() int defaulted(int first, int second = 7);
    int defaulted(int first);
    DEMAND_API() int qualified(int& argument) const &;
    DEMAND_API() int qualified(int&& argument) &&;
};

struct DEMAND_API() LookupHidden : LookupBase
{
    struct Nested {};
    template <class T> struct Family {};
    enum class Choice { Second };
    int value(char argument);
};

struct DEMAND_API() LookupUsing : private LookupBase
{
    using LookupBase::Nested;
    using LookupBase::Family;
    using LookupBase::Choice;
    using LookupBase::value;
    using LookupBase::mixed;
    using LookupBase::defaulted;
    using LookupBase::qualified;
};

struct DEMAND_API() LookupPrivate : private LookupBase
{
};

struct LookupLeft : LookupBase {};
struct LookupRight : LookupBase {};
struct DEMAND_API() LookupAmbiguous : LookupLeft, LookupRight {};
struct LookupVirtualLeft : virtual LookupBase {};
struct LookupVirtualRight : virtual LookupBase {};
struct DEMAND_API() LookupVirtual : LookupVirtualLeft, LookupVirtualRight {};

struct LookupOtherTypes
{
    struct Nested {};
    template <class T> struct Family {};
    enum class Choice { Other };
};
struct DEMAND_API() LookupTypeAmbiguous : LookupBase, LookupOtherTypes {};

struct DEMAND_API() LambdaInitializer
{
    int value = [] { return 7; }();
};

template <class T>
struct Outer
{
    struct Inner
    {
        T value;
    };

    enum class Scoped
    {
        Item = 7
    };

    struct Forward;
};

DEMAND_API() void nested(Outer<int>::Inner value);
DEMAND_API() void enumeration(Outer<int>::Scoped value);
DEMAND_API() void forward(Outer<int>::Forward* value);

typedef struct Same
{
    int value;
} Same;

DEMAND_API() void alias(Same value);

/**
 * @param inherited_from Ordinary documentation, not a declaration.
 * @param friend_owner More ordinary documentation.
 * @param kind decl
 * @param qualified An arbitrary qualified string.
 * @param id An arbitrary identity string.
 */
DEMAND_API() void documented(int inherited_from, int friend_owner, int kind, int qualified, int id);

template <bool B>
struct DEMAND_API() ExplicitPattern
{
    explicit(B) ExplicitPattern(int value);
    explicit(B) operator bool();
};

struct DEMAND_API() KnownExplicit
{
    explicit(true) KnownExplicit(int value);
    explicit(false) KnownExplicit(double value);
    KnownExplicit(char value);
    explicit(true) operator bool();
};

namespace api
{
inline namespace v1
{
struct DEMAND_API() Versioned
{
    int first;
};
}
inline namespace v2
{
struct DEMAND_API() Versioned
{
    double second;
};
}
}

DEMAND_API() void versioned(api::v1::Versioned value);
DEMAND_API() void versioned(api::v2::Versioned value);

template <class T>
struct DEMAND_API() Partial;

template <class T>
    requires(sizeof(T) > 1)
struct Partial<T>
{
    int first;
};

template <class T>
    requires(sizeof(T) > 2)
struct Partial<T>
{
    int second;
};

template <class T>
DEMAND_API() inline constexpr int partialValue = 0;

template <class T>
    requires(sizeof(T) > 1)
DEMAND_API() inline constexpr int partialValue<T> = 1;

template <class T>
    requires(sizeof(T) > 2)
DEMAND_API() inline constexpr int partialValue<T> = 2;

template <class T>
class FriendOwner;

template <class T>
class DEMAND_API() FriendEntity
{
    template <class U>
    friend class FriendOwner;

public:
    T value;
};

template <class T>
class FriendOwner
{
    template <class U>
    friend class FriendEntity;
};

DEMAND_API() void friendOwner(FriendOwner<int> value);

inline int identityValue = 0;

template <auto Value>
struct TypedValue
{
    struct Inner
    {
        int value;
    };
};

template <class T>
struct TypedWrapper
{
    T value;
};

template <decltype(auto) Value>
struct TypedDeclaration
{
    int value;
};

DEMAND_API() void nullValues(TypedValue<nullptr> first, TypedValue<static_cast<int*>(nullptr)> second);
DEMAND_API() void nestedNullValues(TypedValue<nullptr>::Inner first,
                                  TypedValue<static_cast<int*>(nullptr)>::Inner second);
DEMAND_API() void wrappedNullValues(TypedWrapper<TypedValue<nullptr>> first,
                                   TypedWrapper<TypedValue<static_cast<int*>(nullptr)>> second);
DEMAND_API() void declarations(TypedDeclaration<(identityValue)> first,
                              TypedDeclaration<static_cast<const int&>(identityValue)> second,
                              TypedDeclaration<&identityValue> third,
                              TypedDeclaration<static_cast<const int*>(&identityValue)> fourth);

union UnionValue
{
    int first;
    int second;
};

template <UnionValue Value>
struct StructuralIdentity
{
    int value;
};

DEMAND_API() void unions(StructuralIdentity<UnionValue{.first = 1}> first,
                        StructuralIdentity<UnionValue{.second = 1}> second);

template <auto Value>
struct ObjectIdentity
{
    int value;
};

struct ObjectNumber
{
    int value;
};

struct ObjectBits
{
    unsigned : 0;
    unsigned first : 3;
    unsigned : 2;
    unsigned second : 3;
};

struct ObjectArray
{
    int values[3];
};

struct ObjectPointer
{
    const int* value;
};

struct ObjectUnion
{
    UnionValue value;
    int tail;
};

inline constexpr int objectValues[] = {1, 2};

DEMAND_API() void objects(ObjectIdentity<ObjectNumber{1}> first, ObjectIdentity<ObjectNumber{2}> second);
DEMAND_API() void objectBits(ObjectIdentity<ObjectBits{1, 2}> first, ObjectIdentity<ObjectBits{1, 3}> second);
DEMAND_API() void objectArrays(ObjectIdentity<ObjectArray{{1, 2, 0}}> first,
                             ObjectIdentity<ObjectArray{{1, 2, 3}}> second);
#if defined(__clang__) || !defined(_MSC_VER)
// MSVC does not yet accept subobject pointer values inside class NTTPs. The Clang-based describer always
// sees these cases, and the generated description is asserted below independently of the host compiler.
DEMAND_API() void objectPointers(ObjectIdentity<ObjectPointer{&objectValues[0]}> first,
                               ObjectIdentity<ObjectPointer{&objectValues[1]}> second);
#endif
DEMAND_API() void objectUnions(ObjectIdentity<ObjectUnion{{.first = 1}, 7}> first,
                             ObjectIdentity<ObjectUnion{{.second = 1}, 7}> second);

struct PathBase
{
    int value;
};
struct PathLeft : PathBase
{
};
struct PathRight : PathBase
{
};
struct PathDerived : PathLeft, PathRight
{
};

using PathMember = int PathDerived::*;
inline constexpr PathMember leftMember = static_cast<PathMember>(static_cast<int PathLeft::*>(&PathBase::value));
inline constexpr PathMember rightMember = static_cast<PathMember>(static_cast<int PathRight::*>(&PathBase::value));
#if defined(__clang__) || !defined(_MSC_VER)
// MSVC currently folds this repeated-base comparison incorrectly. Clang verifies the inequality used by
// the identity regression; the MSVC syntax check still parses the member pointer declarations and uses.
static_assert(leftMember != rightMember);
#endif

struct ObjectMember
{
    PathMember value;
};

inline PathDerived pathObject;
inline constexpr int* leftPointer = &static_cast<PathLeft&>(pathObject).value;
inline constexpr int* rightPointer = &static_cast<PathRight&>(pathObject).value;
static_assert(leftPointer != rightPointer);

DEMAND_API() void memberPaths(ObjectIdentity<leftMember> first, ObjectIdentity<rightMember> second);
DEMAND_API() void nestedMemberPaths(ObjectIdentity<ObjectMember{leftMember}> first,
                                  ObjectIdentity<ObjectMember{rightMember}> second);
#if defined(__clang__) || !defined(_MSC_VER)
DEMAND_API() void pointerPaths(ObjectIdentity<leftPointer> first, ObjectIdentity<rightPointer> second);
DEMAND_API() void nestedPointerPaths(ObjectIdentity<ObjectPointer{leftPointer}> first,
                                   ObjectIdentity<ObjectPointer{rightPointer}> second);
#endif

/** @brief Pointer demand must not instantiate an invalid optional specialization. */
template <class T>
struct PointerOnly
{
    static_assert(sizeof(T) > 1);
    T value;
};

/** @brief Selecting a family does not request layout of pointer-only specializations. */
template <class T>
struct DEMAND_API() SelectedPointerOnly
{
    static_assert(sizeof(T) > 1);
    T value;
};

struct DEMAND_API() PointerDemand
{
    PointerOnly<char>* value;
    SelectedPointerOnly<char>* selectedValue;
};

/** @brief A later independent value reach upgrades an earlier identity-only request. */
template <class T>
struct IndependentDemand
{
    T value;
    IndependentDemand<T*>* next;
};

struct DEMAND_API() DemandUnion
{
    IndependentDemand<int>* pointer;
    IndependentDemand<int> value;
    IndependentDemand<int*> independentlyRequired;
};

/** @brief A selected primary must not enumerate compiler-incidental instances. */
template <class T>
struct DEMAND_API() Incidental
{
    T value;
};
inline Incidental<unsigned char>* unrelatedInstantiation;

/** @brief Default provenance changes written forms without changing the specialization identity. */
template <class T = int>
struct DefaultIdentity
{
    T value;
};
using ImplicitDefault DEMAND_API() = DefaultIdentity<>;
using ExplicitDefault DEMAND_API() = DefaultIdentity<int>;

namespace first { template <class> struct EqualName {}; }
namespace second { template <class> struct EqualName {}; }
template <class T>
DEMAND_API() void namespaceHeads(first::EqualName<T>, second::EqualName<T>);

/** @brief Parameter identity includes its position, not its user-selected spelling. */
template <template <class> class A, template <class> class B>
DEMAND_API() void swappedHeads(A<int>, B<int>);
template <template <class> class A, template <class> class B>
DEMAND_API() void swappedHeads(B<int>, A<int>);

template <class T>
DEMAND_API() inline constexpr int variableRelationship = 0;
template <class T>
DEMAND_API() inline constexpr int variableRelationship<T*> = 1;
template <>
DEMAND_API() inline constexpr int variableRelationship<int> = 2;

template <auto Value>
struct VariableReference {};
DEMAND_API() void variablePartial(VariableReference<&variableRelationship<double*>>);

template <class T>
struct RecordRelationship {};
template <class T>
struct RecordRelationship<T*> {};
DEMAND_API() void recordPartial(RecordRelationship<int*>);

/** @brief Compiler conversion ranges include unnamed values and differ from integer storage. */
enum DEMAND_API() ConversionPositive { PositiveZero = 0, PositiveFour = 4 };
enum DEMAND_API() ConversionNegative { NegativeFive = -5, NegativeFour = 4 };
enum DEMAND_API() ConversionFixed : unsigned char { FixedZero = 0, FixedFour = 4 };
enum DEMAND_API() ConversionIncomplete : int;

int defaultSafe() noexcept;
int defaultThrowing();
DEMAND_API() void defaultEffects(int safe = defaultSafe(), int throwing = defaultThrowing());

} // namespace demand
