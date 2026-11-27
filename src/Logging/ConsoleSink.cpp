/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

#include "ConsoleSink.h"

#include <iomanip>
#include <sstream>

namespace EntropyEngine
{
namespace Core
{
namespace Logging
{

void ConsoleSink::write(const LogEntry& entry) {
    if (!wasAccepted(entry) && !shouldLog(entry.level)) {
        return;
    }

    std::lock_guard<std::mutex> lock(_mutex);

    if (entry.level >= LogLevel::Error) {
        formatAndWrite(std::cerr, entry);
    } else {
        formatAndWrite(std::cout, entry);
    }
}

void ConsoleSink::flush() {
    std::lock_guard<std::mutex> lock(_mutex);
    std::cout.flush();
    std::cerr.flush();
}

bool ConsoleSink::shouldLog(LogLevel level) const {
    return level >= _minLevel.load(std::memory_order_relaxed);
}

void ConsoleSink::setMinLevel(LogLevel level) {
    _minLevel.store(level, std::memory_order_relaxed);
}

const char* ConsoleSink::getColorForLevel(LogLevel level) const {
    if (!_useColor.load(std::memory_order_relaxed)) {
        return "";
    }

    switch (level) {
        case LogLevel::Trace:
            return GRAY;
        case LogLevel::Debug:
            return CYAN;
        case LogLevel::Info:
            return GREEN;
        case LogLevel::Warning:
            return YELLOW;
        case LogLevel::Error:
            return RED;
        case LogLevel::Fatal:
            return MAGENTA;
        default:
            return RESET;
    }
}

void ConsoleSink::formatAndWrite(std::ostream& stream, const LogEntry& entry) {
    // Format: [TIMESTAMP] [LEVEL] [THREAD?] [CATEGORY] MESSAGE [LOCATION?]

    // Timestamp
    auto timeVal = std::chrono::system_clock::to_time_t(entry.timestamp);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(entry.timestamp.time_since_epoch()) % 1000;

#ifdef _WIN32
    std::tm tmBuf;
    localtime_s(&tmBuf, &timeVal);
    stream << "[" << std::put_time(&tmBuf, "%H:%M:%S");
#else
    std::tm tmBuf;
    localtime_r(&timeVal, &tmBuf);
    stream << "[" << std::put_time(&tmBuf, "%H:%M:%S");
#endif
    stream << "." << std::setfill('0') << std::setw(3) << ms.count() << "] ";

    // Level with color
    const char* color = getColorForLevel(entry.level);
    if (*color != '\0') {
        stream << color;
    }

    stream << "[" << logLevelToString(entry.level) << "]";
    if (*color != '\0') {
        stream << RESET;
    }

    stream << " ";

    // Thread ID (optional)
    if (_showThreadId.load(std::memory_order_relaxed)) {
        std::ostringstream threadStr;
        threadStr << entry.threadId;
        auto threadIdStr = threadStr.str();

        // Truncate thread ID to last 4 characters for readability
        if (threadIdStr.length() > 4) {
            threadIdStr = threadIdStr.substr(threadIdStr.length() - 4);
        }
        stream << "[" << std::setw(4) << threadIdStr << "] ";
    }

    // Category
    if (!entry.category.empty()) {
        stream << "[" << entry.category << "] ";
    }

    // Message
    stream << entry.message;

    // Source location (optional)
    if (_showLocation.load(std::memory_order_relaxed) && entry.location.line() != 0) {
        stream << " (" << entry.location.file_name() << ":" << entry.location.line() << ")";
    }

    stream << '\n';
}

}  // namespace Logging
}  // namespace Core
}  // namespace EntropyEngine
