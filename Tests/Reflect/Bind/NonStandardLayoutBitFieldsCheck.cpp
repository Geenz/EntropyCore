/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file NonStandardLayoutBitFieldsCheck.cpp
 * @brief entropy-reflect binder check: the generated table of NonStandardLayoutBitFields.h reads and writes each
 * bit-field and leaves its neighbors unchanged, and lists the fields whose types use private nested names
 */

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "NonStandardLayoutBitFields.h"
#include "fixture.reflect.h"

namespace {

int sFailures = 0;

const std::int32_t sExpectedValues[4] = {1, 2, 3, 4};

struct Entries {
    const ReflectedField* before = nullptr;
    const ReflectedField* signedBits = nullptr;
    const ReflectedField* unsignedBits = nullptr;
    const ReflectedField* flag = nullptr;
    const ReflectedField* level = nullptr;
    const ReflectedField* fixed = nullptr;
    const ReflectedField* after = nullptr;
    const ReflectedField* values = nullptr;
};

struct Expected {
    std::int32_t signedBits;
    std::uint32_t unsignedBits;
    bool flag;
    fixture::Level level;
};

void expect(bool condition, const char* subject, const char* what) {
    if (!condition) {
        std::printf("FAIL: %s: %s\n", subject, what);
        ++sFailures;
    }
}

const ReflectedField* findField(const ReflectedType& type, const char* name) {
    for (std::size_t index = 0; index < type.fieldCount; ++index) {
        const ReflectedField& field = type.fields[index];

        if (std::strcmp(field.name, name) == 0) {
            return &field;
        }
    }

    return nullptr;
}

Entries collectEntries() {
    Entries entries;
    entries.before = findField(FxBitsReflectedType, "before");
    entries.signedBits = findField(FxBitsReflectedType, "signedBits");
    entries.unsignedBits = findField(FxBitsReflectedType, "unsignedBits");
    entries.flag = findField(FxBitsReflectedType, "flag");
    entries.level = findField(FxBitsReflectedType, "level");
    entries.fixed = findField(FxBitsReflectedType, "fixed");
    entries.after = findField(FxBitsReflectedType, "after");
    entries.values = findField(FxBitsReflectedType, "values");

    return entries;
}

bool isComplete(const Entries& entries) {
    return entries.before != nullptr && entries.signedBits != nullptr && entries.unsignedBits != nullptr &&
           entries.flag != nullptr && entries.level != nullptr && entries.fixed != nullptr &&
           entries.after != nullptr && entries.values != nullptr;
}

bool isCallable(const Entries& entries) {
    return entries.signedBits->read != nullptr && entries.signedBits->write != nullptr &&
           entries.unsignedBits->read != nullptr && entries.unsignedBits->write != nullptr &&
           entries.flag->read != nullptr && entries.flag->write != nullptr && entries.level->read != nullptr &&
           entries.level->write != nullptr && entries.fixed->read != nullptr;
}

template <typename Value>
Value readValue(const ReflectedField& field, const fixture::Bits& object) {
    Value value{};
    field.read(&object, &value);

    return value;
}

template <typename Value>
void writeValue(const ReflectedField& field, fixture::Bits& object, Value value) {
    field.write(&object, &value);
}

template <typename Object>
void checkOrdinary(const ReflectedField& entry, const Object& object, const void* member, std::size_t size) {
    const char* objectAddress = reinterpret_cast<const char*>(&object);
    const char* memberAddress = reinterpret_cast<const char*>(member);
    const std::size_t expectedOffset = static_cast<std::size_t>(memberAddress - objectAddress);

    expect(entry.offset == expectedOffset, entry.name, "offset is the member address minus the object address");
    expect(entry.size == size, entry.name, "size is sizeof the member");
    expect(entry.bitWidth == 0, entry.name, "is not a bit-field");
    expect(entry.read == nullptr && entry.write == nullptr, entry.name, "has no read or write function");
}

template <typename Object>
void checkNamedField(const ReflectedType& type, const char* name, const Object& object, const void* member,
                     std::size_t size) {
    const ReflectedField* entry = findField(type, name);
    expect(entry != nullptr, name, "has an entry in its table");

    if (entry == nullptr) {
        return;
    }

    checkOrdinary(*entry, object, member, size);
}

void checkBitField(const ReflectedField& entry, std::uint32_t width, std::size_t size) {
    expect(entry.bitWidth == width, entry.name, "reports its declared width");
    expect(entry.offset == 0, entry.name, "reports offset 0");
    expect(entry.size == size, entry.name, "size is sizeof the declared type");
    expect(entry.read != nullptr, entry.name, "has a read function");
}

void checkState(const fixture::Bits& object, const Entries& entries, const Expected& expected, const char* stage) {
    const std::uint32_t unsignedBits = object.unsignedBits;

    expect(readValue<std::int32_t>(*entries.signedBits, object) == expected.signedBits, stage,
           "signedBits reads back");
    expect(object.signedBits == expected.signedBits, stage, "signedBits holds its value");
    expect(readValue<std::uint32_t>(*entries.unsignedBits, object) == expected.unsignedBits, stage,
           "unsignedBits reads back");
    expect(unsignedBits == expected.unsignedBits, stage, "unsignedBits holds its value");
    expect(readValue<bool>(*entries.flag, object) == expected.flag, stage, "flag reads back");
    expect(object.flag == expected.flag, stage, "flag holds its value");
    expect(readValue<fixture::Level>(*entries.level, object) == expected.level, stage, "level reads back");
    expect(object.level == expected.level, stage, "level holds its value");
    expect(readValue<std::uint32_t>(*entries.fixed, object) == 5u, stage, "fixed reads back");
    expect(object.fixed == 5, stage, "fixed is unchanged");
    expect(object.before == 0x11, stage, "before is unchanged");
    expect(object.after == 0x22, stage, "after is unchanged");
    expect(std::memcmp(object.values, sExpectedValues, sizeof(sExpectedValues)) == 0, stage,
           "values is unchanged");
}

}  // namespace

static void checkBitFields() {
    expect(FxBitsReflectedType.fieldCount == 8, "FxBits", "lists the eight marked fields");

    const Entries entries = collectEntries();
    const bool complete = isComplete(entries);
    expect(complete, "FxBits", "has an entry for every marked field");

    if (!complete) {
        return;
    }

    fixture::Bits object;

    checkOrdinary(*entries.before, object, &object.before, sizeof(object.before));
    checkOrdinary(*entries.after, object, &object.after, sizeof(object.after));
    checkOrdinary(*entries.values, object, &object.values, sizeof(object.values));
    checkBitField(*entries.signedBits, 5, sizeof(decltype(fixture::Bits::signedBits)));
    checkBitField(*entries.unsignedBits, 7, sizeof(decltype(fixture::Bits::unsignedBits)));
    checkBitField(*entries.flag, 1, sizeof(decltype(fixture::Bits::flag)));
    checkBitField(*entries.level, 8, sizeof(decltype(fixture::Bits::level)));
    checkBitField(*entries.fixed, 3, sizeof(decltype(fixture::Bits::fixed)));
    expect(entries.fixed->write == nullptr, entries.fixed->name, "a const bit-field has no write function");

    const bool callable = isCallable(entries);
    expect(callable, "FxBits", "every writable bit-field has read and write functions");

    if (!callable) {
        return;
    }

    Expected expected = {-3, 9, true, fixture::Level::Low};
    checkState(object, entries, expected, "initial values");

    writeValue<std::int32_t>(*entries.signedBits, object, 11);
    expected.signedBits = 11;
    checkState(object, entries, expected, "after writing signedBits");

    writeValue<std::uint32_t>(*entries.unsignedBits, object, 100);
    expected.unsignedBits = 100;
    checkState(object, entries, expected, "after writing unsignedBits");

    writeValue<bool>(*entries.flag, object, false);
    expected.flag = false;
    checkState(object, entries, expected, "after writing flag");

    writeValue<fixture::Level>(*entries.level, object, fixture::Level::High);
    expected.level = fixture::Level::High;
    checkState(object, entries, expected, "after writing level");
}

static void checkPrivateNames() {
    expect(FxPrivateNamesReflectedType.fieldCount == 7, "FxPrivateNames", "lists the seven marked fields");

    fixture::PrivateNames object;

    checkNamedField(FxPrivateNamesReflectedType, "number", object, &object.number, sizeof(object.number));
    checkNamedField(FxPrivateNamesReflectedType, "mode", object, &object.mode, sizeof(object.mode));
    checkNamedField(FxPrivateNamesReflectedType, "inner", object, &object.inner, sizeof(object.inner));
    checkNamedField(FxPrivateNamesReflectedType, "held", object, &object.held, sizeof(object.held));
    checkNamedField(FxPrivateNamesReflectedType, "wrapped", object, &object.wrapped, sizeof(object.wrapped));
    checkNamedField(FxPrivateNamesReflectedType, "secretCount", object, &object.secretCount,
                    sizeof(object.secretCount));
    checkNamedField(FxPrivateNamesReflectedType, "openCount", object, &object.openCount, sizeof(object.openCount));
}

int main() {
    checkBitFields();
    checkPrivateNames();
    std::printf("bit-field failures: %d\n", sFailures);

    if (sFailures != 0) {
        return 1;
    }

    return 0;
}
