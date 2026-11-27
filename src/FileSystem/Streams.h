/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file Streams.h
 * @brief Pull read streams and all-or-nothing write streams opened by FileSystemService
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "../TypeSystem/Annotations.h"
#include "Types.h"

namespace EntropyEngine::Core::FileSystem {

class FileSystemService;
struct ReadStreamState;
struct WriteStreamState;

/// From FileSystemService::openRead; copies share one stream. Dropping the last copy waits for an outstanding read.
class ENTROPY_CLASS() ReadStream {
public:
    ReadStream() = default;

    /// Fills buffer until full or the end (0 bytes: the end). buffer must outlive the operation; a cancel that loses
    /// to a running read waits for it. Conflict at once while another read is outstanding.
    ENTROPY_FUNCTION(lifetime, "return", "buffer")
    FileOperation<uint64_t> read(std::span<uint8_t> buffer) const;

private:
    friend class FileSystemService;

    explicit ReadStream(std::shared_ptr<ReadStreamState> state) noexcept;

    std::shared_ptr<ReadStreamState> _state;
};

/// From FileSystemService::openWrite; holds the path's writer key until finish() or abort() runs or the last copy
/// drops, which aborts and logs. One call may be outstanding; another fails Conflict at once.
class ENTROPY_CLASS() WriteStream {
public:
    WriteStream() = default;

    /// Appends a copy the stream owns.
    ENTROPY_FUNCTION()
    FileOperation<uint64_t> write(std::vector<uint8_t> data) const;

    /// Replaces the destination all-or-nothing and closes the stream; the value is the new file's stamp.
    ENTROPY_FUNCTION()
    FileOperation<ChangeStamp> finish() const;

    /// Discards everything written and closes the stream; the destination is untouched.
    ENTROPY_FUNCTION()
    FileOperation<Done> abort() const;

private:
    friend class FileSystemService;

    explicit WriteStream(std::shared_ptr<WriteStreamState> state) noexcept;

    std::shared_ptr<WriteStreamState> _state;
};

using FileOperationReadStream ENTROPY_CLASS() = FileOperation<ReadStream>;
using FileOperationWriteStream ENTROPY_CLASS() = FileOperation<WriteStream>;

}  // namespace EntropyEngine::Core::FileSystem
