/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

#include "../Logging/Logger.h"
#include "LocalBackend.h"

#include <efsw/efsw.hpp>

#include <cstdlib>
#include <exception>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace EntropyEngine::Core::FileSystem {

namespace {

FileErrorInfo makeError(FileError code, std::string message, const std::string& path) {
    FileErrorInfo error;
    error.code = code;
    error.message = std::move(message);
    error.path = path;
    return error;
}

bool isPathSeparator(char character) {
    if (character == '/') {
        return true;
    }

#if defined(_WIN32)
    if (character == '\\') {
        return true;
    }
#endif

    return false;
}

char foldCase(char character) {
#if defined(_WIN32)
    if (character >= 'A' && character <= 'Z') {
        return static_cast<char>(character - 'A' + 'a');
    }
#endif

    return character;
}

bool sameText(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) {
        return false;
    }

    for (size_t index = 0; index < left.size(); ++index) {
        if (foldCase(left[index]) != foldCase(right[index])) {
            return false;
        }
    }

    return true;
}

/// Separators unified to '/', runs collapsed (a leading "//" kept), trailing '/' removed.
std::string comparableForm(std::string_view path) {
    std::string result;
    result.reserve(path.size());
    size_t index = 0;

    if (path.size() >= 2 && isPathSeparator(path[0]) && isPathSeparator(path[1])) {
        result.append("//");
        index = 2;
    }

    for (; index < path.size(); ++index) {
        char character = path[index];

        if (isPathSeparator(character)) {
            character = '/';
        }

        if (character == '/' && !result.empty() && result.back() == '/') {
            continue;
        }

        result.push_back(character);
    }

    while (!result.empty() && result.back() == '/') {
        result.pop_back();
    }

    return result;
}

/// path below folder ("" for folder itself), both in comparableForm; nullopt when path is outside folder.
std::optional<std::string> relativeTo(const std::string& folder, const std::string& path) {
    if (sameText(folder, path)) {
        return std::string();
    }

    if (path.size() > folder.size() && path[folder.size()] == '/' &&
        sameText(std::string_view(path).substr(0, folder.size()), folder)) {
        return path.substr(folder.size() + 1);
    }

    return std::nullopt;
}

std::string joinEfswPath(const std::string& directory, const std::string& name) {
    std::string joined = directory;

    if (!joined.empty() && joined.back() != '/' && joined.back() != '\\') {
        joined.push_back('/');
    }

    joined.append(name);
    return joined;
}

FileErrorInfo efswFailure(efsw::WatchID code, const std::string& folder) {
    FileError error = FileError::Unknown;

    switch (code) {
        case efsw::Errors::FileNotFound:
            error = FileError::FileNotFound;
            break;
        case efsw::Errors::FileRepeated:
        case efsw::Errors::FileOverlapping:
            error = FileError::Conflict;
            break;
        case efsw::Errors::FileOutOfScope:
            error = FileError::InvalidPath;
            break;
        case efsw::Errors::FileNotReadable:
            error = FileError::AccessDenied;
            break;
        case efsw::Errors::FileRemote:
            error = FileError::Unsupported;
            break;
        case efsw::Errors::WatcherFailed:
        case efsw::Errors::Unspecified:
            error = FileError::IOError;
            break;
        default:
            break;
    }

    return makeError(error, std::format("LocalBackend: watch '{}': efsw error {}", folder, code), folder);
}

/// comparableForm of the real path of folder, for backends that report canonical paths (FSEvents); empty on Windows.
std::string canonicalFolderForm(const std::string& folder) {
#if defined(_WIN32)
    (void)folder;
    return std::string();
#else
    std::string result;
    char* resolved = ::realpath(folder.c_str(), nullptr);

    if (resolved != nullptr) {
        result = comparableForm(resolved);
        std::free(resolved);
    }

    return result;
#endif
}

/// path below the watched folder under its given spelling, else under its canonical spelling.
std::optional<std::string> relativeToWatched(const std::string& folder, const std::string& canonicalFolder,
                                             const std::string& path) {
    std::optional<std::string> relative = relativeTo(folder, path);

    if (!relative && !canonicalFolder.empty()) {
        relative = relativeTo(canonicalFolder, path);
    }

    return relative;
}

void deliverToSink(const WatchSink& sink, WatchEvent event) noexcept {
    try {
        sink(std::move(event));
    } catch (const std::exception& exception) {
        ENTROPY_LOG_ERROR(std::format("LocalBackend: watch sink threw: {}", exception.what()));
    } catch (...) {
        ENTROPY_LOG_ERROR("LocalBackend: watch sink threw a non-standard exception");
    }
}

}  // namespace

class LocalWatchHost final : public efsw::FileWatchListener {
public:
    LocalWatchHost();
    ~LocalWatchHost() override;

    LocalWatchHost(const LocalWatchHost&) = delete;
    LocalWatchHost& operator=(const LocalWatchHost&) = delete;

    /// Recursive efsw watch of folder; on failure the id is negative and error is set.
    efsw::WatchID add(const std::string& folder, WatchSink sink, FileErrorInfo& error);
    void remove(efsw::WatchID watchId);

    void handleFileAction(efsw::WatchID watchId, const std::string& directory, const std::string& filename,
                          efsw::Action action, const std::string& oldFilename) override;
    void handleMissedFileActions(efsw::WatchID watchId, const std::string& directory) override;

private:
    struct Entry {
        std::string folder;
        std::string canonicalFolder;
        WatchSink sink;
    };

    bool findEntry(efsw::WatchID watchId, Entry& copy);

    // Serializes addWatch and removeWatch; the listener never takes it.
    std::mutex _efswMutex;
    std::unique_ptr<efsw::FileWatcher> _watcher;

    // The only lock the listener takes; no efsw call is made while it is held.
    std::mutex _entryMutex;
    std::unordered_map<efsw::WatchID, Entry> _entries;
};

LocalWatchHost::LocalWatchHost() {
    _watcher = std::make_unique<efsw::FileWatcher>();
    _watcher->watch();
    ENTROPY_LOG_INFO("LocalBackend: efsw watcher started");
}

LocalWatchHost::~LocalWatchHost() {
    try {
        _watcher.reset();
    } catch (const std::exception& exception) {
        ENTROPY_LOG_ERROR(std::format("LocalBackend: stopping the efsw watcher threw: {}", exception.what()));
    } catch (...) {
        ENTROPY_LOG_ERROR("LocalBackend: stopping the efsw watcher threw a non-standard exception");
    }

    ENTROPY_LOG_INFO("LocalBackend: efsw watcher stopped");
}

efsw::WatchID LocalWatchHost::add(const std::string& folder, WatchSink sink, FileErrorInfo& error) {
    std::string comparableFolder = comparableForm(folder);
    std::string canonicalFolder = canonicalFolderForm(folder);
    std::lock_guard<std::mutex> efswLock(_efswMutex);
    const efsw::WatchID watchId = _watcher->addWatch(folder, this, true);

    if (watchId < 0) {
        error = efswFailure(watchId, folder);
        return watchId;
    }

    std::lock_guard<std::mutex> entryLock(_entryMutex);
    _entries.insert_or_assign(
        watchId, Entry{std::move(comparableFolder), std::move(canonicalFolder), std::move(sink)});
    return watchId;
}

void LocalWatchHost::remove(efsw::WatchID watchId) {
    WatchSink removedSink;
    std::lock_guard<std::mutex> efswLock(_efswMutex);
    bool found = false;

    {
        std::lock_guard<std::mutex> entryLock(_entryMutex);
        auto entry = _entries.find(watchId);

        if (entry != _entries.end()) {
            removedSink = std::move(entry->second.sink);
            _entries.erase(entry);
            found = true;
        }
    }

    if (found) {
        _watcher->removeWatch(watchId);
    }
}

bool LocalWatchHost::findEntry(efsw::WatchID watchId, Entry& copy) {
    std::lock_guard<std::mutex> entryLock(_entryMutex);
    auto entry = _entries.find(watchId);

    if (entry == _entries.end()) {
        return false;
    }

    copy = entry->second;
    return true;
}

void LocalWatchHost::handleFileAction(efsw::WatchID watchId, const std::string& directory, const std::string& filename,
                                      efsw::Action action, const std::string& oldFilename) {
    try {
        WatchEventKind kind = WatchEventKind::Created;

        switch (action) {
            case efsw::Actions::Add:
                kind = WatchEventKind::Created;
                break;
            case efsw::Actions::Delete:
                kind = WatchEventKind::Deleted;
                break;
            case efsw::Actions::Modified:
                kind = WatchEventKind::Modified;
                break;
            case efsw::Actions::Moved:
                kind = WatchEventKind::Renamed;
                break;
            default:
                return;
        }

        Entry entry;

        if (!findEntry(watchId, entry)) {
            return;
        }

        const std::string fullPath = joinEfswPath(directory, filename);
        std::optional<std::string> relative =
            relativeToWatched(entry.folder, entry.canonicalFolder, comparableForm(fullPath));

        if (!relative) {
            ENTROPY_LOG_DEBUG(std::format("LocalBackend: efsw path '{}' is outside watched folder '{}', Rescan queued",
                                          fullPath, entry.folder));
            deliverToSink(entry.sink, WatchEvent{WatchEventKind::Rescan, std::string(), std::string()});
            return;
        }

        WatchEvent event;
        event.kind = kind;
        event.path = std::move(*relative);

        if (kind == WatchEventKind::Renamed && !oldFilename.empty()) {
            std::optional<std::string> oldRelative = relativeToWatched(
                entry.folder, entry.canonicalFolder, comparableForm(joinEfswPath(directory, oldFilename)));

            if (oldRelative) {
                event.oldPath = std::move(*oldRelative);
            } else {
                event.kind = WatchEventKind::Created;
            }
        }

        deliverToSink(entry.sink, std::move(event));
    } catch (const std::exception& exception) {
        ENTROPY_LOG_ERROR(std::format("LocalBackend: handling an efsw event threw: {}", exception.what()));
    } catch (...) {
        ENTROPY_LOG_ERROR("LocalBackend: handling an efsw event threw a non-standard exception");
    }
}

void LocalWatchHost::handleMissedFileActions(efsw::WatchID watchId, const std::string& directory) {
    try {
        Entry entry;

        if (!findEntry(watchId, entry)) {
            return;
        }

        ENTROPY_LOG_WARNING(std::format("LocalBackend: efsw reported missed events under '{}'", directory));
        deliverToSink(entry.sink, WatchEvent{WatchEventKind::Rescan, std::string(), std::string()});
    } catch (const std::exception& exception) {
        ENTROPY_LOG_ERROR(std::format("LocalBackend: handling missed efsw events threw: {}", exception.what()));
    } catch (...) {
        ENTROPY_LOG_ERROR("LocalBackend: handling missed efsw events threw a non-standard exception");
    }
}

namespace {

class LocalWatch final : public IWatch {
public:
    LocalWatch(std::shared_ptr<LocalWatchHost> host, efsw::WatchID watchId) noexcept
        : _host(std::move(host)), _watchId(watchId) {}

    ~LocalWatch() override {
        try {
            stop();
        } catch (const std::exception& exception) {
            ENTROPY_LOG_ERROR(std::format("LocalBackend: stopping a dropped watch threw: {}", exception.what()));
        } catch (...) {
            ENTROPY_LOG_ERROR("LocalBackend: stopping a dropped watch threw a non-standard exception");
        }
    }

    LocalWatch(const LocalWatch&) = delete;
    LocalWatch& operator=(const LocalWatch&) = delete;

    /// The last watch of a backend releases its host, which joins efsw's thread.
    void stop() override {
        std::shared_ptr<LocalWatchHost> host;

        {
            std::lock_guard<std::mutex> lock(_mutex);
            host.swap(_host);
        }

        if (!host) {
            return;
        }

        host->remove(_watchId);
    }

private:
    std::mutex _mutex;
    std::shared_ptr<LocalWatchHost> _host;
    efsw::WatchID _watchId;
};

}  // namespace

void LocalBackend::watchFolder(std::string folder, WatchSink sink, Completion<std::shared_ptr<IWatch>> done) {
    std::shared_ptr<LocalWatchHost> host;
    FileErrorInfo error;
    efsw::WatchID watchId = 0;

    try {
        {
            std::lock_guard<std::mutex> lock(_watchHostMutex);
            host = _watchHost.lock();

            if (!host) {
                host = std::make_shared<LocalWatchHost>();
                _watchHost = host;
            }
        }

        watchId = host->add(folder, std::move(sink), error);
    } catch (const std::exception& exception) {
        std::string message = std::format("LocalBackend: watch '{}' could not start: {}", folder, exception.what());
        error = makeError(FileError::Unknown, std::move(message), folder);
    }

    if (error.code != FileError::None) {
        host.reset();
        done->fail(std::move(error));
        return;
    }

    done->complete(std::make_shared<LocalWatch>(std::move(host), watchId));
}

}  // namespace EntropyEngine::Core::FileSystem
