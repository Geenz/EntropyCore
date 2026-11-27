//
// Created by goodh on 9/17/2025.
//

#include "EntropyObject.h"

#include <format>
#include <functional>

#include "../CoreCommon.h"
#include "../Logging/Logger.h"
#include "../TypeSystem/TypeID.h"
#include "WeakControlBlock.h"

namespace EntropyEngine::Core
{

static_assert(alignof(WeakControlBlock) >= 2, "the count word encoding drops the block pointer's lowest bit");

/// Top bit of the count word: set when the word holds the encoded WeakControlBlock pointer instead of the count.
static constexpr uintptr_t S_WEAK_BLOCK_FLAG = static_cast<uintptr_t>(1) << (sizeof(uintptr_t) * 8 - 1);

/// True when the count word holds an encoded WeakControlBlock pointer (C++/WinRT is_weak_ref).
static constexpr bool isWeakBlockWord(uintptr_t word) noexcept {
    return (word & S_WEAK_BLOCK_FLAG) != 0;
}

/// Encodes a WeakControlBlock pointer into the count word (C++/WinRT encode_weak_ref).
static uintptr_t encodeWeakBlock(const WeakControlBlock* block) noexcept {
    return (reinterpret_cast<uintptr_t>(block) >> 1) | S_WEAK_BLOCK_FLAG;
}

/// Decodes the WeakControlBlock pointer from a count word that holds one (C++/WinRT decode_weak_ref).
static WeakControlBlock* decodeWeakBlock(uintptr_t word) noexcept {
    return reinterpret_cast<WeakControlBlock*>(word << 1);
}

EntropyObject::~EntropyObject() noexcept {
    uintptr_t word = _refCount.load(std::memory_order_acquire);

    if (!isWeakBlockWord(word)) {
        return;
    }

    // Destroyed without release() reaching 0 (stack, member, unique_ptr, static): detach the block here
    WeakControlBlock* block = decodeWeakBlock(word);
    block->strong.store(0, std::memory_order_release);
    block->object.store(nullptr, std::memory_order_release);
    _refCount.store(0, std::memory_order_release);
    block->release();
}

void EntropyObject::retain() const noexcept {
    [[maybe_unused]] uint32_t previousCount = 0;
    uintptr_t word = _refCount.load(std::memory_order_acquire);

    for (;;) {
        if (isWeakBlockWord(word)) {
            previousCount = decodeWeakBlock(word)->retainStrong();
            break;
        }

        if (_refCount.compare_exchange_weak(word, word + 1, std::memory_order_acquire, std::memory_order_acquire)) {
            previousCount = static_cast<uint32_t>(word);
            break;
        }
    }

    ENTROPY_DEBUG_BLOCK(
        if (previousCount == 0) {
            ENTROPY_LOG_ERROR_CAT("RefCount", std::format("retain() on EntropyObject @ {} found a count of 0",
                                                          static_cast<const void*>(this)));
            ENTROPY_ASSERT(previousCount != 0, "retain() on an object whose count already reached 0");
        });
}

void EntropyObject::release() const noexcept {
    WeakControlBlock* block = nullptr;
    uint32_t previousCount = 0;
    uintptr_t word = _refCount.load(std::memory_order_acquire);

    for (;;) {
        if (isWeakBlockWord(word)) {
            block = decodeWeakBlock(word);
            previousCount = block->releaseStrong();
            break;
        }

        if (word == 0) {
            break;
        }

        if (_refCount.compare_exchange_weak(word, word - 1, std::memory_order_acq_rel, std::memory_order_acquire)) {
            previousCount = static_cast<uint32_t>(word);
            break;
        }
    }

    if (previousCount == 0) {
        ENTROPY_DEBUG_BLOCK(
            ENTROPY_LOG_ERROR_CAT("RefCount",
                                  std::format("release() on EntropyObject @ {} found a count of 0; not applied",
                                              static_cast<const void*>(this)));
            ENTROPY_ASSERT(previousCount != 0, "release() on an object whose count already reached 0"););
        return;
    }

    if (previousCount != 1) {
        return;
    }

    if (block != nullptr) {
        block->object.store(nullptr, std::memory_order_release);
        _refCount.store(0, std::memory_order_release);
        block->release();
    }

    if (EntropyObjectMemoryHooks::onFree) {
        EntropyObjectMemoryHooks::onFree(const_cast<void*>(static_cast<const void*>(this)), className());
    }

    delete this;
}

uint32_t EntropyObject::refCount() const noexcept {
    uintptr_t word = _refCount.load(std::memory_order_acquire);

    if (isWeakBlockWord(word)) {
        return decodeWeakBlock(word)->strong.load(std::memory_order_acquire);
    }

    return static_cast<uint32_t>(word);
}

bool EntropyObject::tryRetain() const noexcept {
    uintptr_t word = _refCount.load(std::memory_order_acquire);

    for (;;) {
        if (isWeakBlockWord(word)) {
            return decodeWeakBlock(word)->tryRetainStrong();
        }

        if (word == 0) {
            return false;
        }

        if (_refCount.compare_exchange_weak(word, word + 1, std::memory_order_acquire, std::memory_order_acquire)) {
            return true;
        }
    }
}

uint64_t EntropyObject::classHash() const noexcept {
    static const uint64_t hash =
        static_cast<uint64_t>(EntropyEngine::Core::TypeSystem::createTypeId<EntropyObject>().id);
    return hash;
}

std::string EntropyObject::toString() const {
    return std::format("{}@{}", className(), static_cast<const void*>(this));
}

std::string EntropyObject::debugString() const {
    // Avoid repeating className() since toString() already includes it by default
    if (hasHandle()) {
        return std::format("{} [refs:{} handle:{:08X}:{:08X}]", toString(), refCount(), handleIndex(),
                           handleGeneration());
    }
    return std::format("{} [refs:{}]", toString(), refCount());
}

std::string EntropyObject::description() const {
    return toString();
}

void EntropyObject::notifyMemoryFootprintChanged() const noexcept {
    size_t footprint = memoryFootprint();
    if (footprint == 0) return;
    // Skip during destruction — release() already fired onFree before delete.
    // Firing here would re-track a pointer that's about to be freed by the allocator,
    // leaving a stale entry that triggers "already tracked" on the next allocation
    // at the same address.
    if (refCount() == 0) return;
    // Re-register with updated size: free old entry, alloc with new size
    if (EntropyObjectMemoryHooks::onFree) {
        EntropyObjectMemoryHooks::onFree(const_cast<void*>(static_cast<const void*>(this)), className());
    }
    if (EntropyObjectMemoryHooks::onAlloc) {
        EntropyObjectMemoryHooks::onAlloc(const_cast<void*>(static_cast<const void*>(this)), footprint, className());
    }
}

WeakControlBlock* EntropyObject::getWeakControlBlock() const {
    uintptr_t word = _refCount.load(std::memory_order_acquire);

    if (isWeakBlockWord(word)) {
        return decodeWeakBlock(word);
    }

    WeakControlBlock* newBlock = new WeakControlBlock(const_cast<EntropyObject*>(this));

    for (;;) {
        newBlock->strong.store(static_cast<uint32_t>(word), std::memory_order_release);

        if (_refCount.compare_exchange_weak(word, encodeWeakBlock(newBlock), std::memory_order_acq_rel,
                                            std::memory_order_acquire)) {
            return newBlock;
        }

        if (isWeakBlockWord(word)) {
            delete newBlock;
            return decodeWeakBlock(word);
        }
    }
}

}  // namespace EntropyEngine::Core
