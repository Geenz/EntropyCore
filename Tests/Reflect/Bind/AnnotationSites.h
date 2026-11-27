/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2026 Jonathan "Geenz" Goodman
 */

/**
 * @file AnnotationSites.h
 * @brief entropy-reflect binder fixture: valid use-site annotations, plus one malformed site or operand per FIXTURE_SITES_* define
 */

#pragma once

#include "FixtureApi.h"

namespace fixture {

struct ENTROPY_CLASS() SiteTarget {
    ENTROPY_FIELD()
    int value = 0;
};

class ENTROPY_CLASS() SiteHolder {
public:
    ENTROPY_FUNCTION()
    SiteHolder();

    ENTROPY_FUNCTION(lifetime, "return", "this")
    SiteTarget& target();

    ENTROPY_FUNCTION(nullable, "target")
    void assign(SiteTarget* target);

    ENTROPY_FUNCTION(lifetime, "this", "target")
    void keep(SiteTarget* target);
};

#if defined(FIXTURE_SITES_NULLABLE_NAME)
ENTROPY_FUNCTION(nullable, "missing")
void nullableNamesNothing(SiteTarget* target);
#endif

#if defined(FIXTURE_SITES_LIFETIME_FIRST)
ENTROPY_FUNCTION(lifetime, "missing", "target")
void lifetimeFirstNamesNothing(SiteTarget* target);
#endif

#if defined(FIXTURE_SITES_LIFETIME_SECOND)
ENTROPY_FUNCTION(lifetime, "target", "missing")
void lifetimeSecondNamesNothing(SiteTarget* target);
#endif

#if defined(FIXTURE_SITES_NULLABLE_INT)
ENTROPY_FUNCTION(nullable, "count")
void nullableInteger(int count);
#endif

#if defined(FIXTURE_SITES_NULLABLE_RETURN)
ENTROPY_FUNCTION(nullable, "return")
int nullableIntegerResult();
#endif

#if defined(FIXTURE_SITES_STRING)
ENTROPY_FUNCTION("customCName")
int stringOperand(int value);
#endif

}  // namespace fixture
