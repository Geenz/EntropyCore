/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 */

/**
 * @file Report.h
 * @brief Owns ordered diagnostics
 */

#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "Description.h"

namespace Volary::Core::Bind
{

/**
 * @brief One error, warning or note of a binder run
 */
struct Diagnostic
{
    std::string severity;  ///< error, warning or note
    std::string message;
    std::string file;  ///< Empty when the diagnostic has no location
    unsigned line = 0;
};

/**
 * @brief Owns ordered diagnostics for a binder run
 *
 * Errors permanently set the failure flag. Warnings preserve it.
 */
class Report
{
public:
    /**
     * @brief Appends an error and permanently marks this report as failed
     * @param location Source object containing file/line metadata, or null for no location
     * @param message Error text copied into the report
     */
    void error(const Json& location, const std::string& message);

    /**
     * @brief Appends an error from optional source metadata and marks the report failed
     * @param location Borrowed source metadata, or nullptr for no location; not retained
     * @param message Error text copied into the report
     */
    void error(const Json* location, const std::string& message);

    /**
     * @brief Appends an error at an explicit file location and marks the report failed
     * @param file File associated with the error
     * @param line One-based line number, or zero when unknown
     * @param message Error text copied into the report
     */
    void errorAt(const std::filesystem::path& file, unsigned line, const std::string& message);

    /**
     * @brief Appends a warning without changing failure status
     * @param location Source object containing file/line metadata, or null for no location
     * @param message Warning text copied into the report
     */
    void warning(const Json& location, const std::string& message);

    /**
     * @brief Appends a warning from optional source metadata without changing failure status
     * @param location Borrowed source metadata, or nullptr for no location; not retained
     * @param message Warning text copied into the report
     */
    void warning(const Json* location, const std::string& message);

    /**
     * @brief Checks whether any error has been reported
     * @return true after the first error; warnings alone do not fail the report
     */
    [[nodiscard]] bool failed() const noexcept;

    /**
     * @brief Retrieves diagnostics in reporting order
     * @return Borrowed vector owned by this report; subsequent reporting may invalidate its elements
     */
    [[nodiscard]] const std::vector<Diagnostic>& diagnostics() const noexcept;

private:
    /**
     * @brief Copies a diagnostic and extracts well-typed source metadata when available
     * @param severity Diagnostic severity text copied into the result
     * @param location Optional borrowed source object; missing or wrong-typed fields are ignored
     * @param message Diagnostic message copied into the result
     * @return Owned diagnostic with empty file and zero line when source metadata is unavailable
     */
    static Diagnostic makeDiagnostic(const char* severity, const Json* location, const std::string& message);

    std::vector<Diagnostic> _diagnostics;
    bool _failed = false;
};

}  // namespace Volary::Core::Bind
