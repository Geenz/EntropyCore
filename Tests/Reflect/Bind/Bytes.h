/*
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 *
 * Copyright (c) 2025 Jonathan "Geenz" Goodman
 * This file is part of the Entropy Core project.
 */

/**
 * @file Bytes.h
 * @brief entropy-reflect binder fixture: std::byte scalar, array and aggregate conversions
 */

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "FixtureApi.h"

namespace fixture {

enum class SignedSample : std::int8_t { Low = -128, High = 127 };
enum class UnsignedSample : std::uint16_t { Low = 1, High = 65535 };

ENTROPY_FUNCTION()
inline std::vector<SignedSample> signedSamples() {
    return {SignedSample::Low, SignedSample::High, SignedSample::Low, SignedSample::High};
}

ENTROPY_FUNCTION()
inline std::vector<UnsignedSample> unsignedSamples() {
    return {UnsignedSample::High, UnsignedSample::Low, UnsignedSample::High, UnsignedSample::Low};
}

class CountedGroupOrigin;

inline std::atomic<int> freedResultBuffers = 0;
inline std::atomic<int> allocatedResultBuffers = 0;
inline std::atomic<int> mutableCalls = 0;

/** @brief Observes generated native frees without changing their allocation contract. */
inline void freeResultBuffer(void* memory)
{
    if (memory != nullptr)
    {
        freedResultBuffers.fetch_add(1, std::memory_order_relaxed);
    }
    std::free(memory);
}

ENTROPY_FUNCTION()
inline int resultBufferFreeCount()
{
    return freedResultBuffers.load(std::memory_order_relaxed);
}

ENTROPY_FUNCTION()
inline int resultBufferAllocationCount()
{
    return allocatedResultBuffers.load(std::memory_order_relaxed);
}

ENTROPY_FUNCTION()
inline int mutableCallCount()
{
    return mutableCalls.load(std::memory_order_relaxed);
}

struct ByteOptions {
    std::byte value;
};

ENTROPY_FUNCTION()
inline std::byte echoByte(std::byte value) {
    return value;
}

ENTROPY_FUNCTION()
inline ByteOptions echoOptions(ByteOptions options) {
    return options;
}

class ENTROPY_CLASS() ByteSource {
public:
    ENTROPY_FUNCTION()
    ByteSource() = default;

    ENTROPY_FUNCTION(lifetime, "return", "this")
    std::span<const std::byte> bytes() const {
        return _values;
    }

private:
    std::byte _values[3]{std::byte{1}, std::byte{2}, std::byte{255}};
};

ENTROPY_FUNCTION()
inline int sumBytes(std::span<const std::byte> values) {
    int sum = 0;

    for (const std::byte value : values) {
        sum += std::to_integer<int>(value);
    }

    return sum;
}

ENTROPY_FUNCTION()
inline std::vector<std::byte> echoBytes(std::vector<std::byte> values) {
    return values;
}

ENTROPY_FUNCTION()
inline std::vector<std::byte> resultBytesWithCleanup(std::span<unsigned char> scratch, int count)
{
    static_cast<void>(scratch);
    return std::vector<std::byte>(count, std::byte{7});
}

ENTROPY_FUNCTION()
inline std::string resultTextWithCleanup(std::span<unsigned char> scratch)
{
    static_cast<void>(scratch);
    return "owned text";
}

struct ResultFields
{
    std::string text;
    std::vector<std::byte> bytes;
};

ENTROPY_FUNCTION()
inline ResultFields resultFieldsWithCleanup(std::span<unsigned char> scratch)
{
    static_cast<void>(scratch);
    return {"owned text", {std::byte{1}, std::byte{2}}};
}

/** @brief Replaces a mutable sequence to exercise the generated allocator contract. */
ENTROPY_FUNCTION()
inline void replaceBytes(std::vector<std::byte>& values)
{
    values = {std::byte{3}, std::byte{5}, std::byte{7}};
}

/** @brief Exercises cleanup of a mutable sequence after an earlier cleanup fails. */
ENTROPY_FUNCTION()
inline void mutateBytesWithCleanup(std::span<unsigned char> scratch, std::vector<std::byte>& values)
{
    static_cast<void>(scratch);
    mutableCalls.fetch_add(1, std::memory_order_relaxed);
    values.push_back(std::byte{4});
}

/** @brief Exercises partial preparation and cleanup before and after another parameter. */
ENTROPY_FUNCTION()
inline void mutateAroundCleanup(std::vector<std::byte>& first, std::span<unsigned char> scratch,
                               std::vector<std::byte>& last)
{
    static_cast<void>(scratch);
    mutableCalls.fetch_add(1, std::memory_order_relaxed);
    first.push_back(std::byte{4});
    last.push_back(std::byte{5});
}

/** @brief Lets a callback replace its borrowed in/out allocation and returns the resulting sum. */
ENTROPY_FUNCTION()
inline int editBytes(std::function<void(std::vector<std::byte>&)> edit)
{
    std::vector<std::byte> values{std::byte{1}, std::byte{2}};
    edit(values);
    return sumBytes(values);
}

/** @brief Exercises ownership of every callback when acquiring the first callback fails. */
ENTROPY_FUNCTION()
inline void invokeBoth(std::function<void()> first, std::function<void()> second)
{
    first();
    second();
}

/** @brief Carries counted text through aggregate field conversions. */
struct TextFields
{
    std::string_view text;
};

/** @brief Returns text whose extent cannot be recovered with strlen. */
ENTROPY_FUNCTION()
inline std::string_view countedText()
{
    static constexpr char TEXT[]{'a', '\0', 'b'};
    return std::string_view(TEXT, sizeof(TEXT));
}

/** @brief Preserves the byte extent of a managed UTF-8 input. */
ENTROPY_FUNCTION()
inline std::string_view echoCountedText(std::string_view text)
{
    return text;
}

/** @brief Round-trips both directions of a counted mirror field. */
ENTROPY_FUNCTION()
inline TextFields echoTextFields(TextFields value)
{
    return value;
}

/** @brief Delivers an explicit extent to a borrowed managed callback argument. */
ENTROPY_FUNCTION()
inline void visitCountedText(std::function<void(std::string_view)> callback)
{
    callback(countedText());
}

/** @brief Exposes a borrowed counted result supplied by a managed implementation. */
class ENTROPY_CLASS() TextSource
{
public:
    ENTROPY_FUNCTION()
    TextSource() = default;

    virtual ~TextSource() = default;

    ENTROPY_FUNCTION()
    virtual std::string_view text() const noexcept = 0;
};

/** @brief Measures the foreign result in C++ before any managed output conversion. */
ENTROPY_FUNCTION()
inline size_t textSourceLength(TextSource* source)
{
    return source->text().size();
}

inline int foreignArgumentCount = 0;

/** @brief Counts each native ownership obligation passed into a foreign slot. */
class ENTROPY_CLASS() ForeignArgument
{
public:
    ENTROPY_FUNCTION()
    ForeignArgument()
    {
        ++foreignArgumentCount;
    }

    ForeignArgument(const ForeignArgument&)
    {
        ++foreignArgumentCount;
    }

    ~ForeignArgument()
    {
        --foreignArgumentCount;
    }
};

struct ForeignPayload
{
    ForeignArgument value;
    std::string label = "ok";
};

ENTROPY_FUNCTION()
inline ForeignArgument makeForeignArgument()
{
    return {};
}

ENTROPY_FUNCTION()
inline ForeignPayload makeForeignPayload()
{
    return {};
}

ENTROPY_FUNCTION()
inline ForeignPayload foreignPayloadWithCleanup(std::span<unsigned char> scratch)
{
    mutableCalls.fetch_add(1, std::memory_order_relaxed);

    if (!scratch.empty())
    {
        scratch.front() = 0x5a;
    }

    return makeForeignPayload();
}

/** @brief Receives an owned argument after a conversion which can fail before invocation. */
class ENTROPY_CLASS() ArgumentSink
{
public:
    ENTROPY_FUNCTION()
    ArgumentSink() = default;

    virtual ~ArgumentSink() = default;

    ENTROPY_FUNCTION()
    virtual void accept(std::string_view text, ForeignArgument first, ForeignArgument second) = 0;

    ENTROPY_FUNCTION()
    virtual void acceptAfterFirst(ForeignArgument first, std::string_view text, ForeignArgument second) = 0;

    ENTROPY_FUNCTION()
    virtual void acceptCounted(CountedGroupOrigin* value, std::string_view text) = 0;
};

/** @brief Supplies valid inputs to the fixture's rejecting managed text-conversion rule. */
ENTROPY_FUNCTION()
inline void callArgumentSink(ArgumentSink* sink, bool reject)
{
    sink->accept(reject ? "reject" : "x", ForeignArgument{}, ForeignArgument{});
}

ENTROPY_FUNCTION()
inline void callArgumentSinkAfterFirst(ArgumentSink* sink, bool reject)
{
    std::string_view text = "x";

    if (reject)
    {
        text = "reject";
    }

    sink->acceptAfterFirst(ForeignArgument{}, text, ForeignArgument{});
}

ENTROPY_FUNCTION()
inline void callArgumentSinkCounted(ArgumentSink* sink, CountedGroupOrigin* value, bool reject)
{
    std::string_view text = "x";
    if (reject) {
        text = "reject";
    }

    sink->acceptCounted(value, text);
}

/** @brief Reports leaked native obligations without depending on managed finalization. */
ENTROPY_FUNCTION()
inline int foreignArgumentsAlive()
{
    return foreignArgumentCount;
}

}  // namespace fixture
