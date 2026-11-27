/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

#include "IBackend.h"

#include <format>
#include <optional>
#include <utility>

namespace EntropyEngine::Core::FileSystem {

namespace {

FileErrorInfo makeUnsupported(std::string_view backendType, std::string_view operationName, std::string path) {
    FileErrorInfo error;
    error.code = FileError::Unsupported;
    error.message = std::format("backend '{}' does not support {}", backendType, operationName);
    error.systemError = std::nullopt;
    error.path = std::move(path);
    return error;
}

}  // namespace

std::string IBackend::normalizeKey(std::string_view path) const {
    return std::string(path);
}

void IBackend::readFile(std::string path, ReadOptions options, Completion<std::vector<uint8_t>> done) {
    (void)options;

    if (!done) {
        return;
    }

    done->fail(makeUnsupported(type(), "readFile", std::move(path)));
}

void IBackend::writeFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                         Completion<uint64_t> done) {
    (void)data;
    (void)options;

    if (!done) {
        return;
    }

    done->fail(makeUnsupported(type(), "writeFile", std::move(path)));
}

void IBackend::replaceFile(std::string path, std::vector<uint8_t> data, WriteOptions options,
                           std::optional<ChangeStamp> ifUnchanged, Completion<ChangeStamp> done) {
    (void)data;
    (void)options;
    (void)ifUnchanged;

    if (!done) {
        return;
    }

    done->fail(makeUnsupported(type(), "replaceFile", std::move(path)));
}

void IBackend::openRead(std::string path, Completion<std::shared_ptr<IReadStream>> done) {
    if (!done) {
        return;
    }

    done->fail(makeUnsupported(type(), "openRead", std::move(path)));
}

void IBackend::openWrite(std::string path, WriteOptions options, Completion<std::shared_ptr<IWriteStream>> done) {
    (void)options;

    if (!done) {
        return;
    }

    done->fail(makeUnsupported(type(), "openWrite", std::move(path)));
}

void IBackend::getMetadata(std::string path, Completion<Metadata> done) {
    if (!done) {
        return;
    }

    done->fail(makeUnsupported(type(), "getMetadata", std::move(path)));
}

void IBackend::setMetadata(std::string path, MetadataUpdate update, Completion<Done> done) {
    (void)update;

    if (!done) {
        return;
    }

    done->fail(makeUnsupported(type(), "setMetadata", std::move(path)));
}

void IBackend::enumerate(std::string path, bool withDetails, Completion<std::vector<DirectoryEntry>> done) {
    (void)withDetails;

    if (!done) {
        return;
    }

    done->fail(makeUnsupported(type(), "enumerate", std::move(path)));
}

void IBackend::remove(std::string path, Completion<Done> done) {
    if (!done) {
        return;
    }

    done->fail(makeUnsupported(type(), "remove", std::move(path)));
}

void IBackend::rename(std::string from, std::string to, Completion<Done> done) {
    (void)to;

    if (!done) {
        return;
    }

    done->fail(makeUnsupported(type(), "rename", std::move(from)));
}

void IBackend::createFolder(std::string path, Completion<Done> done) {
    if (!done) {
        return;
    }

    done->fail(makeUnsupported(type(), "createFolder", std::move(path)));
}

void IBackend::copy(std::string from, std::string to, Completion<Done> done) {
    (void)to;

    if (!done) {
        return;
    }

    done->fail(makeUnsupported(type(), "copy", std::move(from)));
}

void IBackend::watch(std::string path, WatchSink sink, Completion<std::shared_ptr<IWatch>> done) {
    (void)sink;

    if (!done) {
        return;
    }

    done->fail(makeUnsupported(type(), "watch", std::move(path)));
}

}  // namespace EntropyEngine::Core::FileSystem
