/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file Operation.h
 * @brief Handle to asynchronous work: status, waits, completion callbacks and cancel
 */

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

#include "../Logging/Logger.h"
#include "../TypeSystem/Annotations.h"
#include "WorkGraphTypes.h"

namespace EntropyEngine::Core::Concurrency {

enum class OperationStatus {
    Pending,
    Running,
    Complete,
    Failed,
    Cancelled
};

inline constexpr bool isFinished(OperationStatus status) noexcept {
    return status == OperationStatus::Complete || status == OperationStatus::Failed ||
           status == OperationStatus::Cancelled;
}

/// release runs once on the finishing thread before the result is published; post runs a callback delivery
/// per where and pinnedLane. The producer supplies both; they are called with no lock held and must not throw.
struct OperationHooks {
    std::function<void()> release;
    std::function<void(std::function<void()> delivery, ExecutionType where, uint32_t pinnedLane)> post;
    size_t pinnedLaneCount = 0;

    /// Optional cancel source: cancelRequested() also reports true while this does. Called from any thread.
    std::function<bool()> cancelRequested;

    /// When set, a cancel that loses the claim waits until the operation finishes (the producer lends a buffer).
    bool cancelWaitsForFinish = false;
};

template <typename T, typename Error>
class Operation;

template <typename Error>
class OperationStateBase {
public:
    virtual ~OperationStateBase() = default;

    OperationStateBase(const OperationStateBase&) = delete;
    OperationStateBase& operator=(const OperationStateBase&) = delete;

    OperationStatus status() const noexcept {
        return _status.load(std::memory_order_acquire);
    }

    bool finished() const noexcept {
        return isFinished(status());
    }

    /// The executor's claim; false when cancel or another executor claimed first or the operation finished.
    bool tryClaim() noexcept {
        if (_claimed.exchange(true, std::memory_order_acq_rel)) {
            return false;
        }

        if (_finishing.load(std::memory_order_acquire)) {
            return false;
        }

        OperationStatus expected = OperationStatus::Pending;
        _status.compare_exchange_strong(expected, OperationStatus::Running, std::memory_order_acq_rel);
        return true;
    }

    bool claimed() const noexcept {
        return _claimed.load(std::memory_order_acquire);
    }

    ENTROPY_FUNCTION()
    bool cancelRequested() const noexcept {
        if (_cancelRequested.load(std::memory_order_acquire)) {
            return true;
        }

        if (!_hooks.cancelRequested) {
            return false;
        }

        return _hooks.cancelRequested();
    }

    /// Finishes an unclaimed operation Cancelled with error; a claimed one only gets cancelRequested() set, and with
    /// OperationHooks::cancelWaitsForFinish the call then waits for it to finish.
    void requestCancel(Error error = Error{}) {
        if (!_claimed.exchange(true, std::memory_order_acq_rel)) {
            finishCancelled(std::move(error));
            return;
        }

        _cancelRequested.store(true, std::memory_order_release);

        if (_hooks.cancelWaitsForFinish) {
            wait();
        }
    }

    virtual bool fail(Error error) = 0;
    virtual bool finishCancelled(Error error) = 0;

    void wait() const {
        if (finished()) {
            return;
        }

        std::unique_lock<std::mutex> lock(_mutex);
        _finishedCondition.wait(lock, [this]() {
            return finished();
        });
    }

    bool wait(std::chrono::milliseconds timeout) const {
        if (finished()) {
            return true;
        }

        std::unique_lock<std::mutex> lock(_mutex);
        return _finishedCondition.wait_for(lock, timeout, [this]() {
            return finished();
        });
    }

    const Error& error() const {
        wait();
        return _error;
    }

protected:
    explicit OperationStateBase(OperationHooks hooks) : _hooks(std::move(hooks)) {}

    /// First finisher wins; the winner runs the release hook before anything is published.
    bool beginFinish() {
        if (_finishing.exchange(true, std::memory_order_acq_rel)) {
            return false;
        }

        std::function<void()> release = std::move(_hooks.release);
        _hooks.release = nullptr;

        if (release) {
            try {
                release();
            } catch (const std::exception& exception) {
                ENTROPY_LOG_ERROR(std::format("Operation: release hook threw: {}", exception.what()));
            } catch (...) {
                ENTROPY_LOG_ERROR("Operation: release hook threw a non-standard exception");
            }
        }

        return true;
    }

    mutable std::mutex _mutex;
    mutable std::condition_variable _finishedCondition;
    std::atomic<OperationStatus> _status{OperationStatus::Pending};
    std::atomic<bool> _claimed{false};
    std::atomic<bool> _cancelRequested{false};
    std::atomic<bool> _finishing{false};
    Error _error{};
    OperationHooks _hooks;
};

template <typename T, typename Error>
class ENTROPY_CLASS() OperationState final : public OperationStateBase<Error>,
                             public std::enable_shared_from_this<OperationState<T, Error>> {
public:
    using Callback = std::function<void(const Operation<T, Error>&)>;

    static_assert(std::is_default_constructible_v<T>, "Operation value type must be default constructible");
    static_assert(std::is_default_constructible_v<Error>, "Operation error type must be default constructible");

    /// Create with std::make_shared only: callback deliveries hold the state through shared_from_this().
    explicit OperationState(OperationHooks hooks) : OperationStateBase<Error>(std::move(hooks)) {}

    ENTROPY_FUNCTION()
    bool complete(T value) {
        return finish(OperationStatus::Complete, std::optional<T>(std::move(value)), Error{});
    }

    ENTROPY_FUNCTION()
    bool fail(Error error) override {
        return finish(OperationStatus::Failed, std::nullopt, std::move(error));
    }

    ENTROPY_FUNCTION()
    bool finishCancelled(Error error) override {
        return finish(OperationStatus::Cancelled, std::nullopt, std::move(error));
    }

    /// False when callback is empty, the producer gave no post hook, or a PinnedThread lane is out of range.
    ENTROPY_FUNCTION()
    bool addCallback(Callback callback, ExecutionType where = ExecutionType::AnyThread, uint32_t pinnedLane = 0);

    const T& value() const {
        this->wait();
        return _value;
    }

private:
    struct PendingCallback {
        Callback callback;
        ExecutionType where = ExecutionType::AnyThread;
        uint32_t pinnedLane = 0;
    };

    bool finish(OperationStatus status, std::optional<T> value, Error error);
    void post(PendingCallback pending);

    T _value{};
    std::vector<PendingCallback> _callbacks;
};

template <typename T, typename Error>
class ENTROPY_CLASS() Operation {
public:
    using State = OperationState<T, Error>;
    using Callback = typename State::Callback;

    explicit Operation(std::shared_ptr<State> state) noexcept : _state(std::move(state)) {}

    ENTROPY_FUNCTION()
    OperationStatus status() const noexcept {
        return _state->status();
    }

    /// Condition-variable wait that never runs other work. Blocking use: operation.wait().value().
    const Operation& wait() const& {
        _state->wait();
        return *this;
    }

    /// On a temporary handle the result is a handle copy, so a chained value() cannot dangle.
    Operation wait() const&& {
        _state->wait();
        return *this;
    }

    /// True when the operation finished within timeout.
    ENTROPY_FUNCTION()
    bool wait(std::chrono::milliseconds timeout) const {
        return _state->wait(timeout);
    }

    ENTROPY_FUNCTION()
    void cancel() const {
        _state->requestCancel();
    }

    ENTROPY_FUNCTION()
    [[nodiscard]] bool onComplete(Callback callback, ExecutionType where = ExecutionType::AnyThread,
                                  uint32_t pinnedLane = 0) const {
        return _state->addCallback(std::move(callback), where, pinnedLane);
    }

    /// Waits for completion; value-initialized unless status() is Complete.
    ENTROPY_FUNCTION(lifetime, "return", "this")
    const T& value() const& {
        return _state->value();
    }

    /// On a temporary handle the result is a copy, so a bound reference or range-for stays valid.
    T value() const&& {
        return _state->value();
    }

    /// Waits for completion; value-initialized when status() is Complete.
    ENTROPY_FUNCTION(lifetime, "return", "this")
    const Error& error() const& {
        return _state->error();
    }

    /// On a temporary handle the result is a copy, so a bound reference stays valid.
    Error error() const&& {
        return _state->error();
    }

private:
    std::shared_ptr<State> _state;
};

template <typename T, typename Error>
bool OperationState<T, Error>::addCallback(Callback callback, ExecutionType where, uint32_t pinnedLane) {
    if (!callback || !this->_hooks.post) {
        return false;
    }

    if (where == ExecutionType::PinnedThread && pinnedLane >= this->_hooks.pinnedLaneCount) {
        ENTROPY_LOG_ERROR(std::format("Operation: callback refused, pinned lane {} is out of range (lane count {})",
                                      pinnedLane, this->_hooks.pinnedLaneCount));
        return false;
    }

    PendingCallback pending{std::move(callback), where, pinnedLane};

    {
        std::lock_guard<std::mutex> lock(this->_mutex);

        if (!this->finished()) {
            _callbacks.push_back(std::move(pending));
            return true;
        }
    }

    post(std::move(pending));
    return true;
}

template <typename T, typename Error>
bool OperationState<T, Error>::finish(OperationStatus status, std::optional<T> value, Error error) {
    if (!this->beginFinish()) {
        return false;
    }

    std::vector<PendingCallback> callbacks;

    {
        std::lock_guard<std::mutex> lock(this->_mutex);

        if (value) {
            _value = std::move(*value);
        }

        this->_error = std::move(error);
        this->_status.store(status, std::memory_order_release);
        callbacks.swap(_callbacks);
    }

    this->_finishedCondition.notify_all();

    for (auto& pending : callbacks) {
        post(std::move(pending));
    }

    return true;
}

template <typename T, typename Error>
void OperationState<T, Error>::post(PendingCallback pending) {
    Operation<T, Error> operation(this->shared_from_this());
    std::function<void()> delivery = [callback = std::move(pending.callback), operation]() {
        try {
            callback(operation);
        } catch (const std::exception& exception) {
            ENTROPY_LOG_ERROR(std::format("Operation: completion callback threw: {}", exception.what()));
        } catch (...) {
            ENTROPY_LOG_ERROR("Operation: completion callback threw a non-standard exception");
        }
    };
    this->_hooks.post(std::move(delivery), pending.where, pending.pinnedLane);
}

}  // namespace EntropyEngine::Core::Concurrency
