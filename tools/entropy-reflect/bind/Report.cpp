/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

/**
 * @file Report.cpp
 * @brief Collects diagnostics with optional source metadata
 */

#include "Report.h"

namespace Volary::Core::Bind
{

Diagnostic Report::makeDiagnostic(const char* severity, const Json* location, const std::string& message) {
    Diagnostic diagnostic;
    diagnostic.severity = severity;
    diagnostic.message = message;

    if (location == nullptr || !location->is_object()) {
        return diagnostic;
    }

    const auto file = location->find("file");

    if (file != location->end() && file->is_string()) {
        diagnostic.file = file->get<std::string>();
    }

    const auto line = location->find("line");

    if (line != location->end() && line->is_number_integer()) {
        diagnostic.line = line->get<unsigned>();
    }

    return diagnostic;
}

void Report::error(const Json& location, const std::string& message) {
    error(&location, message);
}

void Report::error(const Json* location, const std::string& message) {
    _diagnostics.push_back(makeDiagnostic("error", location, message));
    _failed = true;
}

void Report::errorAt(const std::filesystem::path& file, unsigned line, const std::string& message) {
    const auto fileText = file.generic_u8string();
    Json location = Json::object();
    location["file"] = std::string(fileText.begin(), fileText.end());
    location["line"] = line;
    location["column"] = 0;
    error(location, message);
}

void Report::warning(const Json& location, const std::string& message) {
    warning(&location, message);
}

void Report::warning(const Json* location, const std::string& message) {
    _diagnostics.push_back(makeDiagnostic("warning", location, message));
}

bool Report::failed() const noexcept {
    return _failed;
}

const std::vector<Diagnostic>& Report::diagnostics() const noexcept {
    return _diagnostics;
}

}  // namespace Volary::Core::Bind
