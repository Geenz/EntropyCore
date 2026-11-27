/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file RichMirror.h
 * @brief entropy-reflect binder fixture: a struct with string, optional, vector, nested struct and time point fields crosses by value
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "FixtureApi.h"

namespace fixture {

using TimePoint = std::chrono::system_clock::time_point;

struct Offset {
    float x = 0;
    float y = 0;
};

struct Label {
    std::string text = "label";
    uint32_t size = 0;
};

struct Entry {
    std::string name = "entry";
    std::optional<uint32_t> rank = 7;
    std::vector<uint8_t> payload = {1, 2};
    Offset origin;
    Label label;
    TimePoint stamp;
};

class ENTROPY_CLASS() Ledger {
public:
    ENTROPY_FUNCTION()
    Ledger() = default;

    ENTROPY_FUNCTION()
    void store(const Entry& entry) {
        _entry = entry;
    }

    ENTROPY_FUNCTION()
    Entry load() const {
        return _entry;
    }

    ENTROPY_FUNCTION()
    Entry exchange(Entry entry) {
        return std::exchange(_entry, std::move(entry));
    }

private:
    Entry _entry;
};

}  // namespace fixture
