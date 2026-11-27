/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file Watch.h
 * @brief Folder watch events and the handle FileSystemService::watchDirectory returns
 */

#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>

#include "../TypeSystem/Annotations.h"
#include "Types.h"

namespace EntropyEngine::Core::FileSystem {

class FileSystemService;
struct WatchState;

/// v1 FileWatchEvent plus Rescan: events were missed, so the caller rescans the watched folder.
enum class WatchEventKind {
    Created,
    Modified,
    Deleted,
    Renamed,
    Rescan
};

/// path is the watched path as given plus the entry below it; oldPath is set for Renamed only.
struct WatchEvent {
    WatchEventKind kind = WatchEventKind::Created;
    std::string path;
    std::string oldPath;
};

using WatchCallback = std::function<void(const WatchEvent& event)>;

/// From FileSystemService::watchDirectory; copies share one watch. It ends at stop(), at the service's stop(), or
/// when the last copy, the operation's own included, drops.
class ENTROPY_CLASS() Watch {
public:
    /// Events a watch holds for delivery; past this the backlog is dropped and Rescan is delivered first.
    static constexpr size_t BUFFER_CAPACITY = 1024;

    Watch() = default;

    /// Idempotent. No callback starts afterwards, except one already past its check on another thread.
    ENTROPY_FUNCTION()
    void stop() const;

private:
    friend class FileSystemService;

    explicit Watch(std::shared_ptr<WatchState> state) noexcept;

    std::shared_ptr<WatchState> _state;
};

using FileOperationWatch ENTROPY_CLASS() = FileOperation<Watch>;

}  // namespace EntropyEngine::Core::FileSystem
