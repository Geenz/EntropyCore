/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

#include "Logger.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <future>

#include "ConsoleSink.h"

namespace EntropyEngine
{
namespace Core
{
namespace Logging
{

namespace {

thread_local Logger* stOutputLogger = nullptr;

class AcceptedWriteScope;
thread_local const AcceptedWriteScope* stAcceptedWrite = nullptr;

class AcceptedWriteScope {
public:
    AcceptedWriteScope(const ILogSink& sink, const LogEntry& entry)
        : _previous(stAcceptedWrite), _sink(sink), _entry(entry) {
        stAcceptedWrite = this;
    }

    ~AcceptedWriteScope() {
        stAcceptedWrite = _previous;
    }

    AcceptedWriteScope(const AcceptedWriteScope&) = delete;
    AcceptedWriteScope& operator=(const AcceptedWriteScope&) = delete;

    bool matches(const ILogSink& sink, const LogEntry& entry) const {
        return &_sink == &sink && &_entry == &entry;
    }

private:
    const AcceptedWriteScope* _previous;
    const ILogSink& _sink;
    const LogEntry& _entry;
};

struct OutputEntry {
    std::string category;
    LogEntry entry;

    explicit OutputEntry(LogEntry source) : category(source.category), entry(std::move(source)) {
        entry.category = category;
    }
};

struct SinkOutput {
    LogSinkPtr sink;
    bool write;
};

}  // namespace

void ILogSink::writeAccepted(const LogEntry& entry) {
    const AcceptedWriteScope accepted(*this, entry);
    write(entry);
}

bool ILogSink::wasAccepted(const LogEntry& entry) const {
    return stAcceptedWrite && stAcceptedWrite->matches(*this, entry);
}

struct Logger::GlobalState {
    std::mutex mutex;
    std::shared_ptr<Logger> logger;
    bool outputStopped = false;
};

Logger::GlobalState& Logger::globalState() {
    // Static destructors registered before the logger may still log after its worker stops.
    static auto& sState = *std::make_unique<GlobalState>().release();
    static const int sShutdownRegistration = std::atexit([]() {
        auto& state = globalState();
        std::shared_ptr<Logger> logger;
        {
            std::lock_guard lock(state.mutex);
            state.outputStopped = true;
            logger = state.logger;
        }

        if (logger) {
            logger->stopOutput();
        }
    });

    if (sShutdownRegistration != 0) {
        std::lock_guard lock(sState.mutex);
        sState.outputStopped = true;
    }

    return sState;
}

Logger::~Logger() {
    stopOutput();
}

Logger& Logger::global() {
    auto& state = globalState();
    std::lock_guard lock(state.mutex);
    if (!state.logger) {
        auto logger = std::make_shared<Logger>("Global");
        logger->_outputFinished = state.outputStopped;
        logger->addSink(std::make_shared<ConsoleSink>());
        state.logger = std::move(logger);
    }

    return *state.logger;
}

void Logger::setGlobal(Logger* logger) {
    auto& state = globalState();
    std::shared_ptr<Logger> previousLogger;
    std::shared_ptr<Logger> currentLogger;
    {
        std::lock_guard lock(state.mutex);
        if (state.logger.get() == logger) {
            return;
        }

        previousLogger.swap(state.logger);
        state.logger.reset(logger);
        if (state.outputStopped) {
            currentLogger = state.logger;
        }
    }

    if (currentLogger) {
        currentLogger->stopOutput();
    }
}

void Logger::addSink(LogSinkPtr sink) {
    std::unique_lock<std::shared_mutex> lock(_sinkMutex);
    _sinks.push_back(std::move(sink));
}

void Logger::removeSink(const LogSinkPtr& sink) {
    bool removed;
    {
        std::unique_lock lock(_sinkMutex);
        removed = std::erase(_sinks, sink) != 0;
    }

    if (removed && sink->writesOnOutputThread()) {
        flushOutput({sink});
    }
}

void Logger::clearSinks() {
    std::vector<LogSinkPtr> removed;
    {
        std::unique_lock lock(_sinkMutex);
        removed.swap(_sinks);
    }

    std::erase_if(removed, [](const auto& sink) {
        return !sink->writesOnOutputThread();
    });

    if (!removed.empty()) {
        flushOutput(std::move(removed));
    }
}

void Logger::flush() {
    std::vector<LogSinkPtr> sinks;
    {
        std::shared_lock lock(_sinkMutex);
        for (const auto& sink : _sinks) {
            if (sink->writesOnOutputThread()) {
                sinks.push_back(sink);
            } else {
                sink->flush();
            }
        }
    }

    flushOutput(std::move(sinks));
}

void Logger::writeToSinks(LogEntry entry) {
    const bool autoFlush = entry.level >= LogLevel::Error;
    const bool fatal = entry.level == LogLevel::Fatal;
    {
        std::shared_lock lock(_sinkMutex);
        std::vector<SinkOutput> sinks;
        for (const auto& sink : _sinks) {
            if (sink->writesOnOutputThread()) {
                const bool write = sink->shouldLog(entry.level);
                if (write || autoFlush) {
                    sinks.push_back({sink, write});
                }
            }
        }

        std::shared_ptr<OutputEntry> ownedEntry;
        if (!sinks.empty()) {
            ownedEntry = std::make_shared<OutputEntry>(std::move(entry));
            std::function<void()> output = [sinks = std::move(sinks), ownedEntry, autoFlush]() {
                for (const auto& sink : sinks) {
                    if (sink.write) {
                        try {
                            sink.sink->writeAccepted(ownedEntry->entry);
                        } catch (...) {
                            std::fputs("Logging output failed\n", stderr);
                        }
                    }
                }

                if (autoFlush) {
                    for (const auto& sink : sinks) {
                        try {
                            sink.sink->flush();
                        } catch (...) {
                            std::fputs("Logging flush failed\n", stderr);
                        }
                    }
                }
            };

            if (!enqueueOutput(output, true)) {
                output();
                if (!autoFlush) {
                    for (const auto& sink : _sinks) {
                        if (sink->writesOnOutputThread()) {
                            sink->flush();
                        }
                    }
                }
            }
        }

        const LogEntry* sinkEntry = &entry;
        if (ownedEntry) {
            sinkEntry = &ownedEntry->entry;
        }

        for (const auto& sink : _sinks) {
            if (!sink->writesOnOutputThread() && sink->shouldLog(sinkEntry->level)) {
                sink->write(*sinkEntry);
            }
        }

        if (autoFlush) {
            for (const auto& sink : _sinks) {
                if (!sink->writesOnOutputThread()) {
                    sink->flush();
                }
            }
        }
    }

    if (fatal) {
        flushOutput({});
    }
}

bool Logger::enqueueOutput(std::function<void()>& output, bool startWorker) {
    {
        std::lock_guard lock(_outputMutex);
        if (_outputFinished) {
            return false;
        }

        if (!_outputStopping && !_outputThread.joinable()) {
            if (!startWorker) {
                return false;
            }

            _outputThread = std::jthread([this]() {
                runOutput();
            });
        }

        _pendingOutput.push_back(std::move(output));
    }

    _outputReady.notify_one();
    return true;
}

void Logger::flushOutput(std::vector<LogSinkPtr> sinks) {
    const bool startWorker = !sinks.empty();
    auto barrier = std::make_shared<std::packaged_task<void()>>([sinks = std::move(sinks)]() {
        for (const auto& sink : sinks) {
            sink->flush();
        }
    });

    std::function<void()> output = [barrier]() {
        (*barrier)();
    };

    if (!enqueueOutput(output, startWorker)) {
        output();
    }

    if (stOutputLogger != this) {
        barrier->get_future().get();
    }
}

void Logger::runOutput() {
    stOutputLogger = this;
    std::deque<std::function<void()>> output;
    for (;;) {
        {
            std::unique_lock lock(_outputMutex);
            _outputReady.wait(lock, [this]() {
                return _outputStopping || !_pendingOutput.empty();
            });

            if (_pendingOutput.empty()) {
                _outputFinished = true;
                return;
            }

            output.swap(_pendingOutput);
        }

        for (auto& task : output) {
            task();
        }

        output.clear();
    }
}

void Logger::stopOutput() {
    std::jthread outputThread;
    {
        std::lock_guard lock(_outputMutex);
        if (_outputStopping || _outputFinished) {
            return;
        }

        _outputStopping = true;
        if (!_outputThread.joinable()) {
            _outputFinished = true;
            return;
        }

        outputThread = std::move(_outputThread);
    }

    _outputReady.notify_one();
    outputThread.join();

    std::vector<LogSinkPtr> sinks;
    {
        std::shared_lock lock(_sinkMutex);
        sinks = _sinks;
    }

    for (const auto& sink : sinks) {
        if (sink->writesOnOutputThread()) {
            try {
                sink->flush();
            } catch (...) {
                std::fputs("Logging flush failed\n", stderr);
            }
        }
    }
}

}  // namespace Logging
}  // namespace Core
}  // namespace EntropyEngine
