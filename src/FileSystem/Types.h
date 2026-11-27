/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file Types.h
 * @brief FileSystem value types: errors, metadata, options, listing pages
 */

#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "../Concurrency/Operation.h"
#include "../TypeSystem/Annotations.h"

namespace EntropyEngine::Core::FileSystem {

using TimePoint = std::chrono::system_clock::time_point;

enum class FileError {
    None = 0,
    FileNotFound,
    AccessDenied,
    DiskFull,
    InvalidPath,
    IOError,
    NetworkError,
    Timeout,
    Conflict,
    Unsupported,
    Unknown
};

struct FileErrorInfo {
    FileError code = FileError::None;
    std::string message;
    std::optional<std::error_code> systemError;
    std::string path;
};

template <typename T>
using FileOperation = Concurrency::Operation<T, FileErrorInfo>;

enum class FileType {
    File,
    Directory
};

/// Identity plus last change of an entry; equal stamps mean unchanged.
struct ChangeStamp {
    uint64_t fileId = 0;
    int64_t modifiedNs = 0;
    uint64_t size = 0;

    friend bool operator==(const ChangeStamp&, const ChangeStamp&) = default;
};

struct Metadata {
    FileType type = FileType::File;
    uint64_t size = 0;
    std::optional<TimePoint> modified;
    std::optional<TimePoint> accessed;
    bool readOnly = false;
    ChangeStamp stamp;
};

struct MetadataUpdate {
    std::optional<TimePoint> modified;
    std::optional<TimePoint> accessed;
    std::optional<bool> readOnly;
};

struct ReadOptions {
    uint64_t offset = 0;
    std::optional<size_t> length;
};

struct WriteOptions {
    bool createParents = false;
};

struct DirectoryEntry {
    std::string name;
    FileType type = FileType::File;
    std::optional<Metadata> details;
};

/// pageSize 0 is treated as 1.
struct ListOptions {
    size_t pageSize = 256;
    bool withDetails = false;
    bool sortByName = false;
};

/// One listing pass cut into pages; owned by the PageTokens that refer to it.
struct ListingIndex {
    std::vector<DirectoryEntry> entries;
    size_t pageSize = 256;

    size_t effectivePageSize() const noexcept {
        size_t size = 1;

        if (pageSize > 1) {
            size = pageSize;
        }

        return size;
    }

    size_t pageCount() const noexcept {
        if (entries.empty()) {
            return 1;
        }

        const size_t entriesPerPage = effectivePageSize();
        size_t count = entries.size() / entriesPerPage;

        if (entries.size() % entriesPerPage != 0) {
            ++count;
        }

        return count;
    }
};

class ENTROPY_CLASS() PageToken {
public:
    PageToken() = default;

    PageToken(std::shared_ptr<const ListingIndex> index, size_t page) noexcept
        : _index(std::move(index)), _page(page) {}

    ENTROPY_FUNCTION()
    bool valid() const noexcept {
        return _index != nullptr && _page < _index->pageCount();
    }

    ENTROPY_FUNCTION()
    size_t page() const noexcept {
        return _page;
    }

    ENTROPY_FUNCTION()
    size_t pageCount() const noexcept {
        if (!_index) {
            return 0;
        }

        return _index->pageCount();
    }

    /// Jumps to page n of the same listing in O(1); the result is invalid when n is out of range.
    ENTROPY_FUNCTION()
    PageToken atPage(size_t page) const {
        return PageToken(_index, page);
    }

    const std::shared_ptr<const ListingIndex>& index() const noexcept {
        return _index;
    }

private:
    std::shared_ptr<const ListingIndex> _index;
    size_t _page = 0;
};

struct ListPage {
    std::vector<DirectoryEntry> entries;
    size_t pageNumber = 0;
    size_t pageCount = 0;
    PageToken token;
    PageToken next;
};

/// The page a valid token names; an invalid token yields an empty ListPage.
inline ListPage makeListPage(const PageToken& token) {
    ListPage page;

    if (!token.valid()) {
        return page;
    }

    const ListingIndex& index = *token.index();
    const size_t first = token.page() * index.effectivePageSize();
    const size_t remaining = index.entries.size() - first;
    const size_t last = first + std::min(index.effectivePageSize(), remaining);
    page.entries.assign(index.entries.begin() + static_cast<std::ptrdiff_t>(first),
                        index.entries.begin() + static_cast<std::ptrdiff_t>(last));
    page.pageNumber = token.page();
    page.pageCount = index.pageCount();
    page.token = token;

    if (token.page() + 1 < page.pageCount) {
        page.next = token.atPage(token.page() + 1);
    }

    return page;
}

struct Done {};

struct BatchItem {
    std::string path;
    std::vector<uint8_t> data;
};

/// One entry per item, in item order; code None means that item was committed.
struct BatchResult {
    std::vector<FileErrorInfo> perFile;
};

/// Runs inline on the thread completing the backend read, with the file's bytes, which it may change; returning
/// false aborts with nothing written.
using EditFunction = std::function<bool(std::vector<uint8_t>& content)>;

using FileOperationBytes ENTROPY_CLASS() = FileOperation<std::vector<uint8_t>>;
using FileOperationCount ENTROPY_CLASS() = FileOperation<uint64_t>;
using FileOperationBatchResult ENTROPY_CLASS() = FileOperation<BatchResult>;
using FileOperationChangeStamp ENTROPY_CLASS() = FileOperation<ChangeStamp>;
using FileOperationListPage ENTROPY_CLASS() = FileOperation<ListPage>;
using FileOperationMetadata ENTROPY_CLASS() = FileOperation<Metadata>;
using FileOperationDone ENTROPY_CLASS() = FileOperation<Done>;

}  // namespace EntropyEngine::Core::FileSystem
