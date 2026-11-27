/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file LineEdit.h
 * @brief Line edits for FileSystemService::editFile, replacing v1 WriteBatch line operations
 */

#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "../TypeSystem/Annotations.h"
#include "Types.h"

namespace EntropyEngine::Core::FileSystem {

struct LineChange {
    enum class Kind {
        Replace,
        Insert,
        Delete,
        Append
    };

    Kind kind = Kind::Replace;
    size_t line = 0;
    std::string text;
};

/// Applies every delete, then insert, then replace, then append (v1 WriteBatch order) on 0-based lines, keeping
/// the file's line endings and final newline.
ENTROPY_FUNCTION()
EditFunction makeLineEdit(std::vector<LineChange> changes);

}  // namespace EntropyEngine::Core::FileSystem
