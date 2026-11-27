/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

#include "MemoryBackend.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <format>
#include <memory>
#include <mutex>
#include <span>
#include <utility>

#include "../Logging/Logger.h"

namespace EntropyEngine::Core::FileSystem {

namespace {

FileErrorInfo makeError(FileError code, std::string message, const std::string& path) {
    FileErrorInfo error;
    error.code = code;
    error.message = std::move(message);
    error.path = path;
    return error;
}

FileErrorInfo makeEscapeError(const std::string& path) {
    return makeError(FileError::InvalidPath, std::format("path '{}' escapes the backend root", path), path);
}

/// Root is the empty string; '..' that would leave the root fails.
std::optional<std::string> normalizePath(std::string_view path) {
    std::vector<std::string_view> segments;
    size_t start = 0;

    while (start <= path.size()) {
        size_t end = start;

        while (end < path.size() && path[end] != '/' && path[end] != '\\') {
            ++end;
        }

        const std::string_view segment = path.substr(start, end - start);
        start = end + 1;

        if (segment.empty() || segment == ".") {
            continue;
        }

        if (segment == "..") {
            if (segments.empty()) {
                return std::nullopt;
            }

            segments.pop_back();
            continue;
        }

        segments.push_back(segment);
    }

    std::string joined;

    for (const std::string_view segment : segments) {
        if (!joined.empty()) {
            joined.push_back('/');
        }

        joined.append(segment);
    }

    return joined;
}

std::string parentOf(const std::string& normalized) {
    const size_t separator = normalized.rfind('/');

    if (separator == std::string::npos) {
        return std::string();
    }

    return normalized.substr(0, separator);
}

/// Serves a snapshot taken at open.
class MemoryReadStream final : public IReadStream {
public:
    MemoryReadStream(std::vector<uint8_t> data, std::string path) : _data(std::move(data)), _path(std::move(path)) {}

    void read(std::span<uint8_t> buffer, Completion<uint64_t> done) override {
        if (!done) {
            return;
        }

        if (done->cancelRequested()) {
            done->finishCancelled(
                makeError(FileError::None, std::format("MemoryBackend: read of '{}' cancelled", _path), _path));
            return;
        }

        const size_t remaining = _data.size() - _position;
        size_t count = buffer.size();

        if (remaining < count) {
            count = remaining;
        }

        std::copy_n(_data.begin() + static_cast<std::ptrdiff_t>(_position), count, buffer.begin());
        _position += count;
        done->complete(count);
    }

private:
    std::vector<uint8_t> _data;
    std::string _path;
    size_t _position = 0;
};

/// Buffers writes; finish() commits through MemoryBackend::replaceFile.
class MemoryWriteStream final : public IWriteStream {
public:
    MemoryWriteStream(WeakRef<MemoryBackend> backend, std::string path, WriteOptions options)
        : _backend(std::move(backend)), _path(std::move(path)), _options(options) {}

    void write(std::vector<uint8_t> data, Completion<uint64_t> done) override {
        if (!done) {
            return;
        }

        if (_closed) {
            done->fail(makeError(FileError::IOError, std::format("write stream for '{}' is closed", _path), _path));
            return;
        }

        const uint64_t written = data.size();
        _buffer.insert(_buffer.end(), data.begin(), data.end());
        done->complete(written);
    }

    void finish(Completion<ChangeStamp> done) override {
        if (!done) {
            return;
        }

        if (_closed) {
            done->fail(makeError(FileError::IOError, std::format("write stream for '{}' is closed", _path), _path));
            return;
        }

        _closed = true;
        RefObject<MemoryBackend> backend = _backend.lock();

        if (!backend) {
            done->fail(makeError(FileError::IOError, "the memory backend is gone", _path));
            return;
        }

        backend->replaceFile(_path, std::move(_buffer), _options, std::nullopt, std::move(done));
    }

    void abort(Completion<Done> done) override {
        _closed = true;
        _buffer.clear();

        if (!done) {
            return;
        }

        done->complete(Done{});
    }

private:
    WeakRef<MemoryBackend> _backend;
    std::string _path;
    WriteOptions _options;
    std::vector<uint8_t> _buffer;
    bool _closed = false;
};

bool isUnderRoot(const std::string& root, const std::string& key) {
    if (root.empty() || key == root) {
        return true;
    }

    return key.size() > root.size() && key.starts_with(root) && key[root.size()] == '/';
}

std::string relativeToRoot(const std::string& root, const std::string& key) {
    if (root.empty()) {
        return key;
    }

    if (key == root) {
        return std::string();
    }

    return key.substr(root.size() + 1);
}

std::optional<WatchEvent> mapToWatch(const std::string& root, const WatchEvent& event) {
    WatchEvent mapped;
    mapped.kind = event.kind;

    if (event.kind == WatchEventKind::Renamed) {
        const bool fromInside = isUnderRoot(root, event.oldPath);
        const bool toInside = isUnderRoot(root, event.path);

        if (fromInside && toInside) {
            mapped.path = relativeToRoot(root, event.path);
            mapped.oldPath = relativeToRoot(root, event.oldPath);
            return mapped;
        }

        if (fromInside) {
            mapped.kind = WatchEventKind::Deleted;
            mapped.path = relativeToRoot(root, event.oldPath);
            return mapped;
        }

        if (toInside) {
            mapped.kind = WatchEventKind::Created;
            mapped.path = relativeToRoot(root, event.path);
            return mapped;
        }

        return std::nullopt;
    }

    if (!isUnderRoot(root, event.path)) {
        return std::nullopt;
    }

    mapped.path = relativeToRoot(root, event.path);
    return mapped;
}

}  // namespace

/// Stops through the backend's removeWatch; the destructor stops too.
class MemoryWatch final : public IWatch {
public:
    MemoryWatch(WeakRef<MemoryBackend> backend, uint64_t watchId) : _backend(std::move(backend)), _watchId(watchId) {}

    ~MemoryWatch() override {
        stop();
    }

    void stop() override {
        RefObject<MemoryBackend> backend = _backend.lock();

        if (backend) {
            backend->removeWatch(_watchId);
        }
    }

private:
    WeakRef<MemoryBackend> _backend;
    uint64_t _watchId;
};

MemoryBackend::MemoryBackend() {
    _nodes.emplace(std::string(), makeNode(FileType::Directory));
}

MemoryBackend::~MemoryBackend() = default;

Capabilities MemoryBackend::capabilities() const noexcept {
    Capabilities result;
    result.read = true;
    result.write = true;
    result.atomicWrite = true;
    result.streams = true;
    result.list = true;
    result.metadata = true;
    result.setMetadata = true;
    result.remove = true;
    result.rename = true;
    result.createFolder = true;
    result.copy = true;
    result.watch = true;
    return result;
}

std::string MemoryBackend::normalizeKey(std::string_view path) const {
    std::optional<std::string> normalized = normalizePath(path);

    if (!normalized) {
        return std::string(path);
    }

    return std::move(*normalized);
}

int64_t MemoryBackend::nextModifiedNs() {
    const int64_t nowNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
                              std::chrono::system_clock::now().time_since_epoch())
                              .count();
    _lastModifiedNs = std::max(nowNs, _lastModifiedNs + 1);
    return _lastModifiedNs;
}

MemoryBackend::Node MemoryBackend::makeNode(FileType type) {
    const TimePoint now = std::chrono::system_clock::now();

    Node node;
    node.type = type;
    node.id = _nextNodeId++;
    node.modifiedNs = nextModifiedNs();
    node.modified = now;
    node.accessed = now;
    return node;
}

Metadata MemoryBackend::metadataOf(const Node& node) const {
    Metadata metadata;
    metadata.type = node.type;
    metadata.size = 0;

    if (node.type == FileType::File) {
        metadata.size = node.data.size();
    }

    metadata.modified = node.modified;
    metadata.accessed = node.accessed;
    metadata.readOnly = node.readOnly;
    metadata.stamp.fileId = node.id;
    metadata.stamp.modifiedNs = node.modifiedNs;
    metadata.stamp.size = metadata.size;
    return metadata;
}

bool MemoryBackend::folderExists(const std::string& key) const {
    const auto found = _nodes.find(key);

    if (found == _nodes.end()) {
        return false;
    }

    return found->second.type == FileType::Directory;
}

FileErrorInfo MemoryBackend::ensureFolders(const std::string& folderKey, const std::string& reportPath,
                                           std::vector<WatchEvent>& events) {
    std::vector<std::string> missing;
    size_t position = 0;

    while (position < folderKey.size()) {
        size_t separator = folderKey.find('/', position);

        if (separator == std::string::npos) {
            separator = folderKey.size();
        }

        std::string prefix = folderKey.substr(0, separator);
        const auto found = _nodes.find(prefix);
        position = separator + 1;

        if (found == _nodes.end()) {
            missing.push_back(std::move(prefix));
        } else if (found->second.type != FileType::Directory) {
            return makeError(FileError::InvalidPath, std::format("'{}' is a file, not a folder", prefix), reportPath);
        }
    }

    for (std::string& prefix : missing) {
        WatchEvent created;
        created.kind = WatchEventKind::Created;
        created.path = prefix;
        events.push_back(std::move(created));
        _nodes.emplace(std::move(prefix), makeNode(FileType::Directory));
    }

    return FileErrorInfo{};
}

void MemoryBackend::readFile(std::string path, ReadOptions options, Completion<std::vector<uint8_t>> done) {
    if (!done) {
        return;
    }

    FileErrorInfo error;
    std::vector<uint8_t> result;
    const std::optional<std::string> key = normalizePath(path);

    if (!key) {
        error = makeEscapeError(path);
    } else {
        std::shared_lock<std::shared_mutex> lock(_mutex);
        const auto found = _nodes.find(*key);

        if (found == _nodes.end()) {
            error = makeError(FileError::FileNotFound, std::format("file '{}' does not exist", path), path);
        } else if (found->second.type != FileType::File) {
            error = makeError(FileError::InvalidPath, std::format("'{}' is a folder, not a file", path), path);
        } else {
            const std::vector<uint8_t>& data = found->second.data;

            if (options.offset < static_cast<uint64_t>(data.size())) {
                const size_t first = static_cast<size_t>(options.offset);
                size_t count = data.size() - first;

                if (options.length && *options.length < count) {
                    count = *options.length;
                }

                result.assign(data.begin() + static_cast<std::ptrdiff_t>(first),
                              data.begin() + static_cast<std::ptrdiff_t>(first + count));
            }
        }
    }

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    done->complete(std::move(result));
}

void MemoryBackend::writeFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                              Completion<uint64_t> done) {
    if (!done) {
        return;
    }

    FileErrorInfo error;
    std::vector<WatchEvent> events;
    const uint64_t written = data.size();
    const std::optional<std::string> key = normalizePath(path);

    if (!key) {
        error = makeEscapeError(path);
    } else {
        std::unique_lock<std::shared_mutex> lock(_mutex);
        const auto found = _nodes.find(*key);

        if (found != _nodes.end()) {
            Node& node = found->second;

            if (node.type != FileType::File) {
                error = makeError(FileError::InvalidPath, std::format("'{}' is a folder, not a file", path), path);
            } else if (node.readOnly) {
                error = makeError(FileError::AccessDenied, std::format("file '{}' is read-only", path), path);
            } else {
                const TimePoint now = std::chrono::system_clock::now();
                node.data = std::move(data);
                node.modified = now;
                node.accessed = now;
                node.modifiedNs = nextModifiedNs();

                WatchEvent modified;
                modified.kind = WatchEventKind::Modified;
                modified.path = *key;
                events.push_back(std::move(modified));
            }
        } else {
            const std::string parentKey = parentOf(*key);

            if (options.createParents) {
                error = ensureFolders(parentKey, path, events);
            } else if (!folderExists(parentKey)) {
                error = makeError(FileError::InvalidPath, std::format("parent folder of '{}' does not exist", path),
                                  path);
            }

            if (error.code == FileError::None) {
                Node node = makeNode(FileType::File);
                node.data = std::move(data);
                _nodes.emplace(*key, std::move(node));

                WatchEvent created;
                created.kind = WatchEventKind::Created;
                created.path = *key;
                events.push_back(std::move(created));
            }
        }
    }

    notifyWatches(events);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    done->complete(written);
}

void MemoryBackend::replaceFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                                std::optional<ChangeStamp> ifUnchanged, Completion<ChangeStamp> done) {
    if (!done) {
        return;
    }

    FileErrorInfo error;
    std::vector<WatchEvent> events;
    ChangeStamp stamp;
    const std::optional<std::string> key = normalizePath(path);

    if (!key) {
        error = makeEscapeError(path);
    } else {
        std::unique_lock<std::shared_mutex> lock(_mutex);
        const auto found = _nodes.find(*key);
        const std::string parentKey = parentOf(*key);

        if (!options.createParents && !folderExists(parentKey)) {
            error = makeError(FileError::InvalidPath, std::format("parent folder of '{}' does not exist", path), path);
        } else if (found != _nodes.end() && found->second.type != FileType::File) {
            error = makeError(FileError::InvalidPath, std::format("'{}' is a folder, not a file", path), path);
        } else if (found != _nodes.end() && found->second.readOnly) {
            error = makeError(FileError::AccessDenied, std::format("file '{}' is read-only", path), path);
        } else if (ifUnchanged && found == _nodes.end()) {
            error = makeError(FileError::Conflict, std::format("file '{}' no longer exists", path), path);
        } else if (ifUnchanged && metadataOf(found->second).stamp != *ifUnchanged) {
            error = makeError(FileError::Conflict, std::format("file '{}' changed since it was read", path), path);
        } else if (options.createParents) {
            error = ensureFolders(parentKey, path, events);
        }

        if (error.code == FileError::None) {
            const bool existed = found != _nodes.end();
            Node node = makeNode(FileType::File);
            node.data = std::move(data);
            stamp = metadataOf(node).stamp;
            _nodes.insert_or_assign(*key, std::move(node));

            WatchEvent changed;
            changed.kind = WatchEventKind::Created;

            if (existed) {
                changed.kind = WatchEventKind::Modified;
            }

            changed.path = *key;
            events.push_back(std::move(changed));
        }
    }

    notifyWatches(events);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    done->complete(stamp);
}

void MemoryBackend::openRead(std::string path, Completion<std::shared_ptr<IReadStream>> done) {
    if (!done) {
        return;
    }

    FileErrorInfo error;
    std::shared_ptr<IReadStream> stream;
    const std::optional<std::string> key = normalizePath(path);

    if (!key) {
        error = makeEscapeError(path);
    } else {
        std::shared_lock<std::shared_mutex> lock(_mutex);
        const auto found = _nodes.find(*key);

        if (found == _nodes.end()) {
            error = makeError(FileError::FileNotFound, std::format("file '{}' does not exist", path), path);
        } else if (found->second.type != FileType::File) {
            error = makeError(FileError::InvalidPath, std::format("'{}' is a folder, not a file", path), path);
        } else {
            stream = std::make_shared<MemoryReadStream>(found->second.data, path);
        }
    }

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    done->complete(std::move(stream));
}

void MemoryBackend::openWrite(std::string path, WriteOptions options, Completion<std::shared_ptr<IWriteStream>> done) {
    if (!done) {
        return;
    }

    FileErrorInfo error;
    std::vector<WatchEvent> events;
    std::shared_ptr<IWriteStream> stream;
    const std::optional<std::string> key = normalizePath(path);

    if (!key) {
        error = makeEscapeError(path);
    } else {
        std::unique_lock<std::shared_mutex> lock(_mutex);
        const auto found = _nodes.find(*key);
        const std::string parentKey = parentOf(*key);

        if (found != _nodes.end() && found->second.type != FileType::File) {
            error = makeError(FileError::InvalidPath, std::format("'{}' is a folder, not a file", path), path);
        } else if (options.createParents) {
            error = ensureFolders(parentKey, path, events);
        } else if (!folderExists(parentKey)) {
            error = makeError(FileError::InvalidPath, std::format("parent folder of '{}' does not exist", path), path);
        }

        if (error.code == FileError::None) {
            stream = std::make_shared<MemoryWriteStream>(WeakRef<MemoryBackend>(this), path, options);
        }
    }

    notifyWatches(events);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    done->complete(std::move(stream));
}

void MemoryBackend::getMetadata(std::string path, Completion<Metadata> done) {
    if (!done) {
        return;
    }

    FileErrorInfo error;
    Metadata result;
    const std::optional<std::string> key = normalizePath(path);

    if (!key) {
        error = makeEscapeError(path);
    } else {
        std::shared_lock<std::shared_mutex> lock(_mutex);
        const auto found = _nodes.find(*key);

        if (found == _nodes.end()) {
            error = makeError(FileError::FileNotFound, std::format("'{}' does not exist", path), path);
        } else {
            result = metadataOf(found->second);
        }
    }

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    done->complete(std::move(result));
}

void MemoryBackend::setMetadata(std::string path, MetadataUpdate update, Completion<Done> done) {
    if (!done) {
        return;
    }

    FileErrorInfo error;
    std::vector<WatchEvent> events;
    const std::optional<std::string> key = normalizePath(path);

    if (!key) {
        error = makeEscapeError(path);
    } else {
        std::unique_lock<std::shared_mutex> lock(_mutex);
        const auto found = _nodes.find(*key);

        if (found == _nodes.end()) {
            error = makeError(FileError::FileNotFound, std::format("'{}' does not exist", path), path);
        } else {
            Node& node = found->second;

            if (update.modified) {
                node.modified = update.modified;
            }

            if (update.accessed) {
                node.accessed = update.accessed;
            }

            if (update.readOnly) {
                node.readOnly = *update.readOnly;
            }

            node.modifiedNs = nextModifiedNs();

            WatchEvent modified;
            modified.kind = WatchEventKind::Modified;
            modified.path = *key;
            events.push_back(std::move(modified));
        }
    }

    notifyWatches(events);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    done->complete(Done{});
}

void MemoryBackend::enumerate(std::string path, bool withDetails, Completion<std::vector<DirectoryEntry>> done) {
    if (!done) {
        return;
    }

    FileErrorInfo error;
    std::vector<DirectoryEntry> result;
    const std::optional<std::string> key = normalizePath(path);

    if (!key) {
        error = makeEscapeError(path);
    } else {
        std::shared_lock<std::shared_mutex> lock(_mutex);
        const auto found = _nodes.find(*key);

        if (found == _nodes.end()) {
            error = makeError(FileError::FileNotFound, std::format("folder '{}' does not exist", path), path);
        } else if (found->second.type != FileType::Directory) {
            error = makeError(FileError::InvalidPath, std::format("'{}' is a file, not a folder", path), path);
        } else {
            std::string prefix;

            if (!key->empty()) {
                prefix = *key + '/';
            }

            for (auto child = _nodes.lower_bound(prefix); child != _nodes.end() && child->first.starts_with(prefix);
                 ++child) {
                const std::string name = child->first.substr(prefix.size());

                if (name.empty() || name.find('/') != std::string::npos) {
                    continue;
                }

                DirectoryEntry entry;
                entry.name = name;
                entry.type = child->second.type;

                if (withDetails) {
                    entry.details = metadataOf(child->second);
                }

                result.push_back(std::move(entry));
            }
        }
    }

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    done->complete(std::move(result));
}

void MemoryBackend::remove(std::string path, Completion<Done> done) {
    if (!done) {
        return;
    }

    FileErrorInfo error;
    std::vector<WatchEvent> events;
    const std::optional<std::string> key = normalizePath(path);

    if (!key) {
        error = makeEscapeError(path);
    } else {
        std::unique_lock<std::shared_mutex> lock(_mutex);
        const auto found = _nodes.find(*key);

        if (found != _nodes.end()) {
            if (found->second.type != FileType::File) {
                error = makeError(FileError::InvalidPath, std::format("'{}' is a folder, not a file", path), path);
            } else {
                _nodes.erase(found);

                WatchEvent deleted;
                deleted.kind = WatchEventKind::Deleted;
                deleted.path = *key;
                events.push_back(std::move(deleted));
            }
        }
    }

    notifyWatches(events);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    done->complete(Done{});
}

void MemoryBackend::rename(std::string from, std::string to, Completion<Done> done) {
    if (!done) {
        return;
    }

    FileErrorInfo error;
    std::vector<WatchEvent> events;
    const std::optional<std::string> fromKey = normalizePath(from);
    const std::optional<std::string> toKey = normalizePath(to);

    if (!fromKey) {
        error = makeEscapeError(from);
    } else if (!toKey) {
        error = makeEscapeError(to);
    } else {
        std::unique_lock<std::shared_mutex> lock(_mutex);
        const std::string fromPrefix = *fromKey + '/';
        const auto source = _nodes.find(*fromKey);
        const bool sameKey = *fromKey == *toKey;

        if (fromKey->empty()) {
            error = makeError(FileError::InvalidPath, "the backend root cannot be renamed", from);
        } else if (!sameKey && toKey->starts_with(fromPrefix)) {
            error = makeError(FileError::InvalidPath, std::format("'{}' cannot move inside itself", from), from);
        } else if (source == _nodes.end()) {
            error = makeError(FileError::FileNotFound, std::format("'{}' does not exist", from), from);
        } else if (!sameKey && !folderExists(parentOf(*toKey))) {
            error = makeError(FileError::InvalidPath, std::format("parent folder of '{}' does not exist", to), to);
        } else if (!sameKey && _nodes.contains(*toKey)) {
            error = makeError(FileError::Conflict, std::format("'{}' already exists", to), to);
        } else if (!sameKey) {
            std::vector<std::pair<std::string, Node>> moved;
            moved.emplace_back(*toKey, std::move(source->second));
            _nodes.erase(source);

            auto child = _nodes.lower_bound(fromPrefix);

            while (child != _nodes.end() && child->first.starts_with(fromPrefix)) {
                moved.emplace_back(*toKey + '/' + child->first.substr(fromPrefix.size()), std::move(child->second));
                child = _nodes.erase(child);
            }

            for (auto& entry : moved) {
                _nodes.emplace(std::move(entry.first), std::move(entry.second));
            }

            WatchEvent renamed;
            renamed.kind = WatchEventKind::Renamed;
            renamed.path = *toKey;
            renamed.oldPath = *fromKey;
            events.push_back(std::move(renamed));
        }
    }

    notifyWatches(events);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    done->complete(Done{});
}

void MemoryBackend::createFolder(std::string path, Completion<Done> done) {
    if (!done) {
        return;
    }

    FileErrorInfo error;
    std::vector<WatchEvent> events;
    const std::optional<std::string> key = normalizePath(path);

    if (!key) {
        error = makeEscapeError(path);
    } else {
        std::unique_lock<std::shared_mutex> lock(_mutex);
        error = ensureFolders(*key, path, events);
    }

    notifyWatches(events);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    done->complete(Done{});
}

void MemoryBackend::copy(std::string from, std::string to, Completion<Done> done) {
    if (!done) {
        return;
    }

    FileErrorInfo error;
    std::vector<WatchEvent> events;
    const std::optional<std::string> fromKey = normalizePath(from);
    const std::optional<std::string> toKey = normalizePath(to);

    if (!fromKey) {
        error = makeEscapeError(from);
    } else if (!toKey) {
        error = makeEscapeError(to);
    } else {
        std::unique_lock<std::shared_mutex> lock(_mutex);
        const auto source = _nodes.find(*fromKey);

        if (source == _nodes.end()) {
            error = makeError(FileError::FileNotFound, std::format("'{}' does not exist", from), from);
        } else if (source->second.type != FileType::File) {
            error = makeError(FileError::InvalidPath, std::format("'{}' is a folder, not a file", from), from);
        } else if (_nodes.contains(*toKey)) {
            error = makeError(FileError::Conflict, std::format("'{}' already exists", to), to);
        } else if (!folderExists(parentOf(*toKey))) {
            error = makeError(FileError::InvalidPath, std::format("parent folder of '{}' does not exist", to), to);
        } else {
            Node node = makeNode(FileType::File);
            node.data = source->second.data;
            _nodes.emplace(*toKey, std::move(node));

            WatchEvent created;
            created.kind = WatchEventKind::Created;
            created.path = *toKey;
            events.push_back(std::move(created));
        }
    }

    notifyWatches(events);

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    done->complete(Done{});
}

void MemoryBackend::watch(std::string path, WatchSink sink, Completion<std::shared_ptr<IWatch>> done) {
    if (!done) {
        return;
    }

    FileErrorInfo error;
    std::shared_ptr<IWatch> handle;
    const std::optional<std::string> key = normalizePath(path);

    if (!key) {
        error = makeEscapeError(path);
    } else if (!sink) {
        error = makeError(FileError::InvalidPath, std::format("memory watch '{}' was given no sink", path), path);
    } else {
        std::shared_lock<std::shared_mutex> lock(_mutex);
        const auto found = _nodes.find(*key);

        if (found == _nodes.end()) {
            error = makeError(FileError::FileNotFound, std::format("folder '{}' does not exist", path), path);
        } else if (found->second.type != FileType::Directory) {
            error = makeError(FileError::InvalidPath, std::format("'{}' is a file, not a folder", path), path);
        }
    }

    if (error.code != FileError::None) {
        done->fail(std::move(error));
        return;
    }

    uint64_t watchId = 0;

    {
        std::lock_guard<std::mutex> lock(_watchMutex);
        watchId = _nextWatchId++;
        _watches.push_back(WatchEntry{watchId, *key, std::move(sink)});
    }

    handle = std::make_shared<MemoryWatch>(WeakRef<MemoryBackend>(this), watchId);
    done->complete(std::move(handle));
}

void MemoryBackend::removeWatch(uint64_t watchId) {
    WatchSink removedSink;

    std::lock_guard<std::mutex> lock(_watchMutex);
    auto found = _watches.begin();

    while (found != _watches.end() && found->id != watchId) {
        ++found;
    }

    if (found == _watches.end()) {
        return;
    }

    removedSink = std::move(found->sink);
    _watches.erase(found);
}

void MemoryBackend::notifyWatches(const std::vector<WatchEvent>& events) {
    if (events.empty()) {
        return;
    }

    std::vector<std::pair<uint64_t, WatchEvent>> deliveries;

    {
        std::lock_guard<std::mutex> lock(_watchMutex);

        for (const WatchEntry& entry : _watches) {
            for (const WatchEvent& event : events) {
                std::optional<WatchEvent> mapped = mapToWatch(entry.root, event);

                if (mapped) {
                    deliveries.emplace_back(entry.id, std::move(*mapped));
                }
            }
        }
    }

    for (auto& delivery : deliveries) {
        WatchSink sink;

        {
            std::lock_guard<std::mutex> lock(_watchMutex);
            const auto found = std::find_if(_watches.begin(), _watches.end(), [&delivery](const WatchEntry& entry) {
                return entry.id == delivery.first;
            });

            if (found == _watches.end()) {
                continue;
            }

            sink = found->sink;
        }

        try {
            sink(std::move(delivery.second));
        } catch (const std::exception& exception) {
            ENTROPY_LOG_ERROR(std::format("MemoryBackend: watch sink threw: {}", exception.what()));
        } catch (...) {
            ENTROPY_LOG_ERROR("MemoryBackend: watch sink threw a non-standard exception");
        }
    }
}

MemoryBackendHandler::MemoryBackendHandler() : _backend(makeRef<MemoryBackend>()) {}

MemoryBackendHandler::MemoryBackendHandler(RefObject<MemoryBackend> backend) : _backend(std::move(backend)) {}

MemoryBackendHandler::~MemoryBackendHandler() = default;

BackendResolution MemoryBackendHandler::resolve(std::string_view path) {
    BackendResolution resolution;

    if (!_backend) {
        resolution.error.code = FileError::InvalidPath;
        resolution.error.message = "memory backend handler has no backend";
        resolution.error.path = std::string(path);
        return resolution;
    }

    resolution.backend = _backend;
    resolution.path = std::string(path);
    return resolution;
}

}  // namespace EntropyEngine::Core::FileSystem
