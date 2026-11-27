/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file BoxConst.h
 * @brief entropy-reflect binder fixture: a record with a const marked field that crosses only inside a shared pointer to const, whose generated C++ must compile
 */

#pragma once

#include <cstdint>
#include <memory>

#include "FixtureApi.h"

namespace fixture {

class ENTROPY_CLASS() Snapshot {
public:
    ENTROPY_FUNCTION()
    uint32_t value() const {
        return 42;
    }

    ENTROPY_FIELD()
    const uint32_t revision = 0;
};

class ENTROPY_CLASS() Archive {
public:
    ENTROPY_FUNCTION()
    Archive() = default;

    ENTROPY_FUNCTION()
    std::shared_ptr<const Snapshot> latest() const {
        return std::make_shared<const Snapshot>();
    }
};

/**
 * @brief A copyable box with an explicitly deleted move constructor
 * @tparam T Type owned by the box
 */
template <typename T>
class CopyBox
{
public:
    CopyBox() : _value(std::make_shared<T>())
    {
    }
    CopyBox(const CopyBox&) = default;
    CopyBox(CopyBox&&) = delete;

    T& operator*() const
    {
        return *_value;
    }

    bool operator!=(std::nullptr_t) const
    {
        return _value != nullptr;
    }

private:
    std::shared_ptr<T> _value;
};

class ENTROPY_CLASS() CopyNode
{
public:
    ENTROPY_FUNCTION()
    int value() const
    {
        return 42;
    }
};

/**
 * @brief Returns a box reference whose generated owned result must copy, not move
 * @return Shared immutable box storage copied into each generated result
 */
ENTROPY_FUNCTION()
inline const CopyBox<CopyNode>& copyOnlyBox()
{
    static CopyBox<CopyNode> sValue;
    return sValue;
}

}  // namespace fixture
