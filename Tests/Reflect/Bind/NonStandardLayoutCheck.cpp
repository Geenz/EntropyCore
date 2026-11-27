/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file NonStandardLayoutCheck.cpp
 * @brief entropy-reflect binder check: every marked field of NonStandardLayout.h has the offset and size of its member
 * in the Reflect table
 */

#include <cstddef>
#include <cstdio>
#include <cstring>

#include "NonStandardLayout.h"
#include "fixture.reflect.h"

namespace {

int sFailures = 0;

void expect(bool condition, const char* what) {
    if (!condition) {
        std::printf("FAIL: %s\n", what);
        ++sFailures;
    }
}

const ReflectedField* findField(const ReflectedType& type, const char* name) {
    for (std::size_t position = 0; position < type.fieldCount; ++position) {
        if (std::strcmp(type.fields[position].name, name) == 0) {
            return &type.fields[position];
        }
    }

    return nullptr;
}

void expectCount(const ReflectedType& type, std::size_t count) {
    char what[192];
    std::snprintf(what, sizeof(what), "%s tables %zu marked fields", type.name, count);
    expect(type.fieldCount == count, what);
}

void expectField(const ReflectedType& type, const char* name, const void* object, const void* member,
                 std::size_t size) {
    char what[192];
    const ReflectedField* field = findField(type, name);
    std::snprintf(what, sizeof(what), "%s::%s is in its table", type.name, name);
    expect(field != nullptr, what);

    if (field == nullptr) {
        return;
    }

    const std::size_t offset =
        static_cast<std::size_t>(reinterpret_cast<const char*>(member) - reinterpret_cast<const char*>(object));
    std::snprintf(what, sizeof(what), "%s::%s offset is %zu, expected %zu", type.name, name, field->offset, offset);
    expect(field->offset == offset, what);
    std::snprintf(what, sizeof(what), "%s::%s size is %zu, expected %zu", type.name, name, field->size, size);
    expect(field->size == size, what);
}

}  // namespace

namespace fixture {

Polymorphic::~Polymorphic() = default;

}  // namespace fixture

static void checkObject() {
    fixture::Object object;
    expectCount(FxObjectReflectedType, 1);
    expectField(FxObjectReflectedType, "anotherFlag", &object, &object.anotherFlag, sizeof(object.anotherFlag));
}

static void checkMixed() {
    fixture::Mixed object(1);
    expectCount(FxMixedReflectedType, 2);
    expectField(FxMixedReflectedType, "first", &object, &object.first, sizeof(object.first));
    expectField(FxMixedReflectedType, "second", &object, &object.second, sizeof(object.second));
}

static void checkPolymorphic() {
    fixture::Polymorphic polymorphic;
    expectCount(FxPolymorphicReflectedType, 1);
    expectField(FxPolymorphicReflectedType, "value", &polymorphic, &polymorphic.value, sizeof(polymorphic.value));

    fixture::PolymorphicMixed mixed;
    expectCount(FxPolymorphicMixedReflectedType, 1);
    expectField(FxPolymorphicMixedReflectedType, "value", &mixed, &mixed.value, sizeof(mixed.value));
}

static void checkInherited() {
    fixture::BaseFields base;
    expectCount(FxBaseFieldsReflectedType, 1);
    expectField(FxBaseFieldsReflectedType, "baseValue", &base, &base.baseValue, sizeof(base.baseValue));

    fixture::DerivedFields derived;
    expectCount(FxDerivedFieldsReflectedType, 1);
    expectField(FxDerivedFieldsReflectedType, "derivedValue", &derived, &derived.derivedValue,
                sizeof(derived.derivedValue));
}

static void checkHiddenBases() {
    fixture::ProtectedBase protectedBase;
    expectCount(FxProtectedBaseReflectedType, 1);
    expectField(FxProtectedBaseReflectedType, "protectedBaseValue", &protectedBase, &protectedBase.protectedBaseValue,
                sizeof(protectedBase.protectedBaseValue));

    fixture::PrivateBase privateBase;
    expectCount(FxPrivateBaseReflectedType, 1);
    expectField(FxPrivateBaseReflectedType, "privateBaseValue", &privateBase, &privateBase.privateBaseValue,
                sizeof(privateBase.privateBaseValue));

    fixture::HiddenBases hiddenBases;
    expectCount(FxHiddenBasesReflectedType, 1);
    expectField(FxHiddenBasesReflectedType, "hiddenValue", &hiddenBases, &hiddenBases.hiddenValue,
                sizeof(hiddenBases.hiddenValue));

    fixture::LeftFields left;
    expectCount(FxLeftFieldsReflectedType, 1);
    expectField(FxLeftFieldsReflectedType, "leftValue", &left, &left.leftValue, sizeof(left.leftValue));

    fixture::RightFields right;
    expectCount(FxRightFieldsReflectedType, 1);
    expectField(FxRightFieldsReflectedType, "rightValue", &right, &right.rightValue, sizeof(right.rightValue));

    fixture::MultipleBases multiple;
    expectCount(FxMultipleBasesReflectedType, 1);
    expectField(FxMultipleBasesReflectedType, "multipleValue", &multiple, &multiple.multipleValue,
                sizeof(multiple.multipleValue));
}

static void checkVirtualBases() {
    fixture::VirtualRoot root;
    expectCount(FxVirtualRootReflectedType, 1);
    expectField(FxVirtualRootReflectedType, "rootValue", &root, &root.rootValue, sizeof(root.rootValue));

    fixture::VirtualDerived derived;
    expectCount(FxVirtualDerivedReflectedType, 1);
    expectField(FxVirtualDerivedReflectedType, "virtualValue", &derived, &derived.virtualValue,
                sizeof(derived.virtualValue));

    fixture::DiamondLeft left;
    expectCount(FxDiamondLeftReflectedType, 1);
    expectField(FxDiamondLeftReflectedType, "diamondLeftValue", &left, &left.diamondLeftValue,
                sizeof(left.diamondLeftValue));

    fixture::DiamondRight right;
    expectCount(FxDiamondRightReflectedType, 1);
    expectField(FxDiamondRightReflectedType, "diamondRightValue", &right, &right.diamondRightValue,
                sizeof(right.diamondRightValue));

    fixture::Diamond diamond;
    expectCount(FxDiamondReflectedType, 1);
    expectField(FxDiamondReflectedType, "diamondValue", &diamond, &diamond.diamondValue, sizeof(diamond.diamondValue));
}

static void checkCounted() {
    fixture::Tracked tracked;
    expectCount(FxTrackedReflectedType, 1);
    expectField(FxTrackedReflectedType, "level", &tracked, &tracked.level, sizeof(tracked.level));
}

static void checkLayoutAttributes() {
    fixture::Aligned aligned;
    expectCount(FxAlignedReflectedType, 2);
    expectField(FxAlignedReflectedType, "tag", &aligned, &aligned.tag, sizeof(aligned.tag));
    expectField(FxAlignedReflectedType, "wide", &aligned, &aligned.wide, sizeof(aligned.wide));

    fixture::Packed packed;
    expectCount(FxPackedReflectedType, 3);
    expectField(FxPackedReflectedType, "packedByte", &packed, &packed.packedByte, sizeof(packed.packedByte));
    expectField(FxPackedReflectedType, "packedInt", &packed, &packed.packedInt, sizeof(packed.packedInt));
    expectField(FxPackedReflectedType, "packedDouble", &packed, &packed.packedDouble, sizeof(packed.packedDouble));

    fixture::NoUniqueAddress shared;
    expectCount(FxNoUniqueAddressReflectedType, 1);
    expectField(FxNoUniqueAddressReflectedType, "value", &shared, &shared.value, sizeof(shared.value));
}

static void checkAnonymous() {
    fixture::Anonymous anonymous;
    expectCount(FxAnonymousReflectedType, 3);
    expectField(FxAnonymousReflectedType, "before", &anonymous, &anonymous.before, sizeof(anonymous.before));
    expectField(FxAnonymousReflectedType, "inner", &anonymous, &anonymous.inner, sizeof(anonymous.inner));
    expectField(FxAnonymousReflectedType, "after", &anonymous, &anonymous.after, sizeof(anonymous.after));
}

static void checkReference() {
    int target = 0;
    fixture::WithReference object(target);
    expectCount(FxWithReferenceReflectedType, 2);
    expectField(FxWithReferenceReflectedType, "before", &object, &object.before, sizeof(object.before));
    expectField(FxWithReferenceReflectedType, "after", &object, &object.after, sizeof(object.after));
}

static void checkExample() {
    fixture::Example object;
    expectCount(FxExampleReflectedType, 1);
    expectField(FxExampleReflectedType, "value", &object, &object.value, sizeof(object.value));
}

int main() {
    checkObject();
    checkMixed();
    checkPolymorphic();
    checkInherited();
    checkHiddenBases();
    checkVirtualBases();
    checkCounted();
    checkLayoutAttributes();
    checkAnonymous();
    checkReference();
    checkExample();
    std::printf("layout failures: %d\n", sFailures);

    if (sFailures != 0) {
        return 1;
    }

    return 0;
}
