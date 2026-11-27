/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file NonStandardLayoutDeclaratorsCheck.cpp
 * @brief entropy-reflect binder check: every marked field of NonStandardLayoutDeclarators.h has the offset, size and
 * exact type text of its declarator in the Reflect table
 */

#include <cstddef>
#include <cstdio>
#include <cstring>

#include "NonStandardLayoutDeclarators.h"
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

void expectField(const char* name, const void* object, const void* member, std::size_t size,
                 const char* expectedType) {
    char what[256];
    const ReflectedField* field = findField(FxDeclaratorsReflectedType, name);
    std::snprintf(what, sizeof(what), "Declarators::%s is in its table", name);
    expect(field != nullptr, what);

    if (field == nullptr) {
        return;
    }

    const std::size_t offset =
        static_cast<std::size_t>(reinterpret_cast<const char*>(member) - reinterpret_cast<const char*>(object));
    std::snprintf(what, sizeof(what), "Declarators::%s offset is %zu, expected %zu", name, field->offset, offset);
    expect(field->offset == offset, what);
    std::snprintf(what, sizeof(what), "Declarators::%s size is %zu, expected %zu", name, field->size, size);
    expect(field->size == size, what);
    std::snprintf(what, sizeof(what), "Declarators::%s is not a bit-field", name);
    expect(field->bitWidth == 0, what);
    std::snprintf(what, sizeof(what), "Declarators::%s has no read or write function", name);
    expect(field->read == nullptr && field->write == nullptr, what);
    std::snprintf(what, sizeof(what), "Declarators::%s type is '%s', expected '%s'", name, field->type, expectedType);
    expect(std::strcmp(field->type, expectedType) == 0, what);
}

}  // namespace

static void checkDeclarators() {
    fixture::Declarators object;
    expect(FxDeclaratorsReflectedType.fieldCount == 8, "FxDeclarators tables eight marked fields");

    expectField("callback", &object, &object.callback, sizeof(object.callback), "int (*)(int)");
    expectField("nothrowCallback", &object, &object.nothrowCallback, sizeof(object.nothrowCallback),
                "int (*)(int) noexcept");
    expectField("method", &object, &object.method, sizeof(object.method), "int (::fixture::Declarators::*)(int) const");
    expectField("row", &object, &object.row, sizeof(object.row), "int (*)[4]");
    expectField("values", &object, &object.values, sizeof(object.values), "int[4]");
    expectField("factory", &object, &object.factory, sizeof(object.factory), "int (*(*)(int))(char)");
    expectField("recordMember", &object, &object.recordMember, sizeof(object.recordMember),
                "::fixture::Payload (::fixture::Declarators::*)");
    expectField("aliasMember", &object, &object.aliasMember, sizeof(object.aliasMember),
                "fixture::Amount (::fixture::Declarators::*)");
}

int main() {
    checkDeclarators();
    std::printf("declarator failures: %d\n", sFailures);

    if (sFailures != 0) {
        return 1;
    }

    return 0;
}
