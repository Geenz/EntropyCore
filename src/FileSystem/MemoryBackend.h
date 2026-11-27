/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file MemoryBackend.h
 * @brief In-memory filesystem backend and its scheme handler
 */

#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

#include "../Core/RefObject.h"
#include "../TypeSystem/Annotations.h"
#include "IBackend.h"
#include "Types.h"

namespace EntropyEngine::Core::FileSystem {

class MemoryWatch;

class ENTROPY_CLASS() MemoryBackend : public IBackend {
public:
    ENTROPY_FUNCTION()
    MemoryBackend();
    ~MemoryBackend() override;

    const char* className() const noexcept override {
        return "MemoryBackend";
    }

    std::string_view type() const noexcept override {
        return "memory";
    }

    Capabilities capabilities() const noexcept override;
    std::string normalizeKey(std::string_view path) const override;

    void readFile(std::string path, ReadOptions options, Completion<std::vector<uint8_t>> done) override;
    void writeFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                   Completion<uint64_t> done) override;
    void replaceFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                     std::optional<ChangeStamp> ifUnchanged, Completion<ChangeStamp> done) override;
    void openRead(std::string path, Completion<std::shared_ptr<IReadStream>> done) override;
    void openWrite(std::string path, WriteOptions options, Completion<std::shared_ptr<IWriteStream>> done) override;
    void getMetadata(std::string path, Completion<Metadata> done) override;
    void setMetadata(std::string path, MetadataUpdate update, Completion<Done> done) override;
    void enumerate(std::string path, bool withDetails, Completion<std::vector<DirectoryEntry>> done) override;
    void remove(std::string path, Completion<Done> done) override;
    void rename(std::string from, std::string to, Completion<Done> done) override;
    void createFolder(std::string path, Completion<Done> done) override;
    void copy(std::string from, std::string to, Completion<Done> done) override;
    void watch(std::string path, WatchSink sink, Completion<std::shared_ptr<IWatch>> done) override;

private:
    friend class MemoryWatch;

    struct Node {
        FileType type = FileType::File;
        std::vector<uint8_t> data;
        uint64_t id = 0;
        int64_t modifiedNs = 0;
        std::optional<TimePoint> modified;
        std::optional<TimePoint> accessed;
        bool readOnly = false;
    };

    struct WatchEntry {
        uint64_t id = 0;
        std::string root;
        WatchSink sink;
    };

    int64_t nextModifiedNs();
    Node makeNode(FileType type);
    Metadata metadataOf(const Node& node) const;
    bool folderExists(const std::string& key) const;

    /// Appends a Created event (backend key) for each folder it makes.
    FileErrorInfo ensureFolders(const std::string& folderKey, const std::string& reportPath,
                                std::vector<WatchEvent>& events);
    void removeWatch(uint64_t watchId);

    /// Hands events (paths are backend keys) to the watches whose folder holds them; call with no lock held.
    void notifyWatches(const std::vector<WatchEvent>& events);

    mutable std::shared_mutex _mutex;
    std::map<std::string, Node> _nodes;
    uint64_t _nextNodeId = 1;
    int64_t _lastModifiedNs = 0;

    std::mutex _watchMutex;
    std::vector<WatchEntry> _watches;
    uint64_t _nextWatchId = 1;
};

/// Serves one MemoryBackend for every path of its scheme; the default constructor makes a fresh backend.
class ENTROPY_CLASS() MemoryBackendHandler : public IBackendHandler {
public:
    MemoryBackendHandler();
    ENTROPY_FUNCTION()
    explicit MemoryBackendHandler(RefObject<MemoryBackend> backend);
    ~MemoryBackendHandler() override;

    const char* className() const noexcept override {
        return "MemoryBackendHandler";
    }

    BackendResolution resolve(std::string_view path) override;

private:
    RefObject<MemoryBackend> _backend;
};

}  // namespace EntropyEngine::Core::FileSystem
