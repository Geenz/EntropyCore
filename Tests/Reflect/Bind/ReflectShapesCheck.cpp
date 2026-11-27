/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file ReflectShapesCheck.cpp
 * @brief entropy-reflect binder check: every marked field of ReflectShapes.h has the offset, size and value of its
 * member in the Reflect table, and the pinned declarator and template-argument type texts
 */

#include <cstddef>
#include <cstdio>
#include <cstring>

#include "ReflectShapes.h"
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

void expectField(const char* name, const void* object, const void* member, std::size_t size) {
    char what[256];
    const ReflectedField* field = findField(FxShapesReflectedType, name);
    std::snprintf(what, sizeof(what), "Shapes::%s is in its table", name);
    expect(field != nullptr, what);

    if (field == nullptr) {
        return;
    }

    const std::size_t offset =
        static_cast<std::size_t>(reinterpret_cast<const char*>(member) - reinterpret_cast<const char*>(object));
    std::snprintf(what, sizeof(what), "Shapes::%s offset is %zu, expected %zu", name, field->offset, offset);
    expect(field->offset == offset, what);
    std::snprintf(what, sizeof(what), "Shapes::%s size is %zu, expected %zu", name, field->size, size);
    expect(field->size == size, what);
    std::snprintf(what, sizeof(what), "Shapes::%s is not a bit-field", name);
    expect(field->bitWidth == 0, what);
    std::snprintf(what, sizeof(what), "Shapes::%s has no read or write function", name);
    expect(field->read == nullptr && field->write == nullptr, what);
}

void expectFieldType(const char* name, const char* expectedType) {
    char what[256];
    const ReflectedField* field = findField(FxShapesReflectedType, name);

    if (field == nullptr) {
        return;
    }

    std::snprintf(what, sizeof(what), "Shapes::%s type is '%s', expected '%s'", name, field->type, expectedType);
    expect(std::strcmp(field->type, expectedType) == 0, what);
}

template <typename Value>
bool readField(const char* name, const void* object, Value& value) {
    const ReflectedField* field = findField(FxShapesReflectedType, name);

    if (field == nullptr) {
        return false;
    }

    std::memcpy(&value, static_cast<const char*>(object) + field->offset, sizeof(Value));
    return true;
}

}  // namespace

static void checkLayouts() {
    fixture::Shapes object;
    expect(FxShapesReflectedType.fieldCount == 65, "FxShapes tables sixty-five marked fields");

    expectField("number", &object, &object.number, sizeof(object.number));
    expectField("hidden", &object, &object.hidden, sizeof(object.hidden));
    expectField("exported", &object, &object.exported, sizeof(object.exported));
    expectField("privateTemplate", &object, &object.privateTemplate, sizeof(object.privateTemplate));
    expectField("mode", &object, &object.mode, sizeof(object.mode));
    expectField("inner", &object, &object.inner, sizeof(object.inner));
    expectField("publicInside", &object, &object.publicInside, sizeof(object.publicInside));
    expectField("modes", &object, &object.modes, sizeof(object.modes));
    expectField("holderOfPrivate", &object, &object.holderOfPrivate, sizeof(object.holderOfPrivate));
    expectField("nestedOfPrivate", &object, &object.nestedOfPrivate, sizeof(object.nestedOfPrivate));
    expectField("nested", &object, &object.nested, sizeof(object.nested));
    expectField("memberOfPointer", &object, &object.memberOfPointer, sizeof(object.memberOfPointer));
    expectField("pointerToMember", &object, &object.pointerToMember, sizeof(object.pointerToMember));
    expectField("methodMember", &object, &object.methodMember, sizeof(object.methodMember));
    expectField("holderOfInt", &object, &object.holderOfInt, sizeof(object.holderOfInt));
    expectField("literal", &object, &object.literal, sizeof(object.literal));
    expectField("sized", &object, &object.sized, sizeof(object.sized));
    expectField("counted", &object, &object.counted, sizeof(object.counted));
    expectField("privateCounted", &object, &object.privateCounted, sizeof(object.privateCounted));
    expectField("pointed", &object, &object.pointed, sizeof(object.pointed));
    expectField("colored", &object, &object.colored, sizeof(object.colored));
    expectField("templated", &object, &object.templated, sizeof(object.templated));
    expectField("unnamedEnum", &object, &object.unnamedEnum, sizeof(object.unnamedEnum));
    expectField("intValue", &object, &object.intValue, sizeof(object.intValue));
    expectField("unsignedValue", &object, &object.unsignedValue, sizeof(object.unsignedValue));
    expectField("charValue", &object, &object.charValue, sizeof(object.charValue));
    expectField("longLongValue", &object, &object.longLongValue, sizeof(object.longLongValue));
    expectField("boolValue", &object, &object.boolValue, sizeof(object.boolValue));
    expectField("publicEnumValue", &object, &object.publicEnumValue, sizeof(object.publicEnumValue));
    expectField("castEnumValue", &object, &object.castEnumValue, sizeof(object.castEnumValue));
    expectField("enumValueWithoutName", &object, &object.enumValueWithoutName, sizeof(object.enumValueWithoutName));
    expectField("privateEnumValue", &object, &object.privateEnumValue, sizeof(object.privateEnumValue));
    expectField("privateCastValue", &object, &object.privateCastValue, sizeof(object.privateCastValue));
    expectField("intMinimum", &object, &object.intMinimum, sizeof(object.intMinimum));
    expectField("longLongMinimum", &object, &object.longLongMinimum, sizeof(object.longLongMinimum));
    expectField("shortValue", &object, &object.shortValue, sizeof(object.shortValue));
    expectField("sugaredValue", &object, &object.sugaredValue, sizeof(object.sugaredValue));
    expectField("nullValue", &object, &object.nullValue, sizeof(object.nullValue));
    expectField("typedNull", &object, &object.typedNull, sizeof(object.typedNull));
    expectField("castColor", &object, &object.castColor, sizeof(object.castColor));
    expectField("castColorWithoutName", &object, &object.castColorWithoutName, sizeof(object.castColorWithoutName));
    expectField("allDefaulted", &object, &object.allDefaulted, sizeof(object.allDefaulted));
    expectField("partlyDefaulted", &object, &object.partlyDefaulted, sizeof(object.partlyDefaulted));
    expectField("emptyPack", &object, &object.emptyPack, sizeof(object.emptyPack));
    expectField("packMember", &object, &object.packMember, sizeof(object.packMember));
    expectField("publicMode", &object, &object.publicMode, sizeof(object.publicMode));
    expectField("level", &object, &object.level, sizeof(object.level));
    expectField("part", &object, &object.part, sizeof(object.part));
    expectField("levels", &object, &object.levels, sizeof(object.levels));
    expectField("insideUnnamed", &object, &object.insideUnnamed, sizeof(object.insideUnnamed));
    expectField("concealed", &object, &object.concealed, sizeof(object.concealed));
    expectField("wideMaximum", &object, &object.wideMaximum, sizeof(object.wideMaximum));
    expectField("overloadedAddress", &object, &object.overloadedAddress, sizeof(object.overloadedAddress));
    expectField("referenceValue", &object, &object.referenceValue, sizeof(object.referenceValue));
    expectField("referencePointer", &object, &object.referencePointer, sizeof(object.referencePointer));
    expectField("constPointer", &object, &object.constPointer, sizeof(object.constPointer));
    expectField("constReference", &object, &object.constReference, sizeof(object.constReference));
    expectField("nestedMinimum", &object, &object.nestedMinimum, sizeof(object.nestedMinimum));
    expectField("nestedAlias", &object, &object.nestedAlias, sizeof(object.nestedAlias));
    expectField("nestedWide", &object, &object.nestedWide, sizeof(object.nestedWide));
    expectField("nestedNull", &object, &object.nestedNull, sizeof(object.nestedNull));
    expectField("nestedTypedNull", &object, &object.nestedTypedNull, sizeof(object.nestedTypedNull));
    expectField("nestedExplicit", &object, &object.nestedExplicit, sizeof(object.nestedExplicit));
    expectField("sum", &object, &object.sum, sizeof(object.sum));
    expectField("unnamedAgain", &object, &object.unnamedAgain, sizeof(object.unnamedAgain));
}

static void checkTypes() {
    expectFieldType("nested", "int (::fixture::Owner::*(::fixture::Owner::*))");
    expectFieldType("memberOfPointer", "int*(::fixture::Owner::*)");
    expectFieldType("pointerToMember", "int (::fixture::Owner::**)");
    expectFieldType("methodMember", "int (::fixture::Owner::*(::fixture::Owner::*))(int)");
    expectFieldType("literal", "::std::array<int, 4>");
    expectFieldType("sized", "::std::array<int, ::fixture::kSize>");
    expectFieldType("counted", "::std::array<int, ::fixture::Limits::kCount>");
    expectFieldType("privateCounted", "::std::array<int, ::fixture::Shapes::kPrivateCount>");
    expectFieldType("pointed", "::fixture::PointerHolder<&::fixture::globalValue>");
    expectFieldType("colored", "::fixture::ColorHolder< ::fixture::Color::Green>");
    expectFieldType("templated", "::fixture::TemplateHolder< ::fixture::Holder>");
    expectFieldType("intValue", "::fixture::AutoHolder<1>");
    expectFieldType("unsignedValue", "::fixture::AutoHolder<1u>");
    expectFieldType("charValue", "::fixture::AutoHolder<static_cast<char>(97)>");
    expectFieldType("longLongValue", "::fixture::AutoHolder<1ll>");
    expectFieldType("boolValue", "::fixture::AutoHolder<true>");
    expectFieldType("publicEnumValue", "::fixture::AutoHolder< ::fixture::Color::Green>");
    expectFieldType("castEnumValue", "::fixture::AutoHolder< ::fixture::Color::Green>");
    expectFieldType("enumValueWithoutName", "::fixture::AutoHolder<static_cast< ::fixture::Color>(7)>");
    expectFieldType("privateEnumValue", "::fixture::AutoHolder< ::fixture::Shapes::Mode::On>");
    expectFieldType("privateCastValue", "::fixture::AutoHolder<static_cast< ::fixture::Shapes::Mode>(7)>");
    expectFieldType("intMinimum", "::fixture::AutoHolder<(-2147483647 - 1)>");
    expectFieldType("longLongMinimum", "::fixture::AutoHolder<(-9223372036854775807ll - 1)>");
    expectFieldType("shortValue", "::fixture::AutoHolder<static_cast<short>(7)>");
    expectFieldType("nullValue", "::fixture::AutoHolder<nullptr>");
    expectFieldType("typedNull", "::fixture::AutoHolder<static_cast<int*>(nullptr)>");
    expectFieldType("castColor", "::fixture::ColorHolder< ::fixture::Color::Green>");
    expectFieldType("castColorWithoutName", "::fixture::ColorHolder<static_cast< ::fixture::Color>(7)>");
    expectFieldType("allDefaulted", "::fixture::DefaultBox<>");
    expectFieldType("partlyDefaulted", "::fixture::PartBox<char>");
    expectFieldType("emptyPack", "::fixture::Pack<>");
    expectFieldType("packMember", "int (::fixture::Pack<int, char>::*)");
    expectFieldType("wideMaximum", "::fixture::WideHolder<18446744073709551615ull>");
    expectFieldType("overloadedAddress", "::fixture::AutoHolder<static_cast<void (*)(int)>(::fixture::overloaded)>");
    expectFieldType("referenceValue", "::fixture::ReferenceHolder<(::fixture::globalValue)>");
    expectFieldType("referencePointer", "::fixture::ReferenceHolder<&::fixture::globalValue>");
    expectFieldType("constPointer", "::fixture::ReferenceHolder<static_cast<const int*>(&::fixture::globalValue)>");
    expectFieldType("constReference", "::fixture::ReferenceHolder<static_cast<const int&>(::fixture::globalValue)>");
    expectFieldType("nestedMinimum", "::fixture::ValueBox<(-2147483647 - 1)>::Kind");
    expectFieldType("nestedAlias", "fixture::ValueBox<(-2147483647 - 1)>::Alias");
    expectFieldType("nestedWide", "::fixture::ValueBox<(-9223372036854775807ll - 1)>::Inner");
    expectFieldType("nestedNull", "::fixture::ValueBox<nullptr>::Inner");
    expectFieldType("nestedTypedNull", "::fixture::ValueBox<static_cast<int*>(nullptr)>::Inner");
    expectFieldType("nestedExplicit", "::fixture::ValueBox< ::fixture::Color::Green>::Kind");
    expectFieldType("sum", "int");
}

static void checkValues() {
    fixture::Shapes object;

    int number = 0;
    expect(readField("number", &object, number) && number == 1, "Shapes::number reads 1 through its offset");

    int hidden = 0;
    expect(readField("hidden", &object, hidden) && hidden == 2, "Shapes::hidden reads 2 through its offset");

    int exported = 0;
    expect(readField("exported", &object, exported) && exported == 3, "Shapes::exported reads 3 through its offset");

    decltype(object.mode) mode{};
    expect(readField("mode", &object, mode) && static_cast<int>(mode) == 1, "Shapes::mode reads On through its offset");

    decltype(object.inner) inner{};
    inner.depth = 0;
    expect(readField("inner", &object, inner) && inner.depth == 3, "Shapes::inner reads depth 3 through its offset");

    decltype(object.publicInside) publicInside{};
    publicInside.level = 0;
    expect(readField("publicInside", &object, publicInside) && publicInside.level == 5,
           "Shapes::publicInside reads level 5 through its offset");

    decltype(object.nestedOfPrivate) nestedOfPrivate{};
    nestedOfPrivate.depth = 0;
    expect(readField("nestedOfPrivate", &object, nestedOfPrivate) && nestedOfPrivate.depth == 1,
           "Shapes::nestedOfPrivate reads depth 1 through its offset");

    decltype(object.pointed) pointed{};
    pointed.held = 0;
    expect(readField("pointed", &object, pointed) && pointed.held == 2,
           "Shapes::pointed reads held 2 through its offset");

    decltype(object.colored) colored{};
    colored.held = 0;
    expect(readField("colored", &object, colored) && colored.held == 3,
           "Shapes::colored reads held 3 through its offset");

    decltype(object.unnamedEnum) unnamedEnum{};
    expect(readField("unnamedEnum", &object, unnamedEnum) && static_cast<int>(unnamedEnum) == 1,
           "Shapes::unnamedEnum reads One through its offset");

    decltype(object.holderOfInt) holderOfInt{};
    holderOfInt.held = -1;
    expect(readField("holderOfInt", &object, holderOfInt) && holderOfInt.held == 0,
           "Shapes::holderOfInt reads held 0 through its offset");

    decltype(object.unsignedValue) unsignedValue{};
    unsignedValue.held = 0;
    expect(readField("unsignedValue", &object, unsignedValue) && unsignedValue.held == 4,
           "Shapes::unsignedValue reads held 4 through its offset");

    decltype(object.allDefaulted) allDefaulted{};
    allDefaulted.held = -1;
    expect(readField("allDefaulted", &object, allDefaulted) && allDefaulted.held == 0,
           "Shapes::allDefaulted reads held 0 through its offset");

    decltype(object.emptyPack) emptyPack{};
    emptyPack.held = 0;
    expect(readField("emptyPack", &object, emptyPack) && emptyPack.held == 6,
           "Shapes::emptyPack reads held 6 through its offset");

    decltype(object.concealed) concealed{};
    concealed.depth = 0;
    expect(readField("concealed", &object, concealed) && concealed.depth == 8,
           "Shapes::concealed reads depth 8 through its offset");

    decltype(object.insideUnnamed) insideUnnamed{};
    insideUnnamed.level = 0;
    expect(readField("insideUnnamed", &object, insideUnnamed) && insideUnnamed.level == 9,
           "Shapes::insideUnnamed reads level 9 through its offset");

    decltype(object.publicMode) publicMode{};
    expect(readField("publicMode", &object, publicMode) && static_cast<int>(publicMode) == 1,
           "Shapes::publicMode reads On through its offset");

    decltype(object.wideMaximum) wideMaximum{};
    wideMaximum.held = 0;
    expect(readField("wideMaximum", &object, wideMaximum) && wideMaximum.held == 7,
           "Shapes::wideMaximum reads held 7 through its offset");

    decltype(object.referenceValue) referenceValue{};
    referenceValue.held = 0;
    expect(readField("referenceValue", &object, referenceValue) && referenceValue.held == 9,
           "Shapes::referenceValue reads held 9 through its offset");

    decltype(object.nestedMinimum) nestedMinimum{};
    expect(readField("nestedMinimum", &object, nestedMinimum) && static_cast<int>(nestedMinimum) == 1,
           "Shapes::nestedMinimum reads B through its offset");

    decltype(object.nestedNull) nestedNull{};
    nestedNull.depth = 0;
    expect(readField("nestedNull", &object, nestedNull) && nestedNull.depth == 3,
           "Shapes::nestedNull reads depth 3 through its offset");

    decltype(object.nestedExplicit) nestedExplicit{};
    nestedExplicit = decltype(object.nestedExplicit)::B;
    expect(readField("nestedExplicit", &object, nestedExplicit) && static_cast<int>(nestedExplicit) == 0,
           "Shapes::nestedExplicit reads A through its offset");

    decltype(object.unnamedAgain) unnamedAgain{};
    expect(readField("unnamedAgain", &object, unnamedAgain) && static_cast<int>(unnamedAgain) == 1,
           "Shapes::unnamedAgain reads One through its offset");
}

int main() {
    checkLayouts();
    checkTypes();
    checkValues();
    std::printf("shape failures: %d\n", sFailures);

    if (sFailures != 0) {
        return 1;
    }

    return 0;
}
