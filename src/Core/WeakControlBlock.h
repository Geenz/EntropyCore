//
// Created by goodh on 9/17/2025.
//

#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>  // unused here; kept because code reaches std::mutex through RefObject.h

namespace EntropyEngine::Core
{

class EntropyObject;

/**
 * @brief Control block for handling safe weak references to EntropyObjects
 *
 * This block allows WeakRef instances to safely check if the underlying object
 * is still alive. The block persists as long as either the object is alive OR
 * there are any WeakRefs pointing to it.
 */
struct WeakControlBlock
{
    // Strong count of the object once its count word points here; 0 once the object is dead
    std::atomic<uint32_t> strong{0};

    // Number of references to this control block (1 for the object itself + N for WeakRefs)
    std::atomic<uint32_t> refCount{1};

    // Pointer to the object; set to nullptr when the object is destroyed
    std::atomic<EntropyObject*> object;

    explicit WeakControlBlock(EntropyObject* obj) : object(obj) {}

    void retain() {
        refCount.fetch_add(1, std::memory_order_relaxed);
    }

    void release() {
        if (refCount.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            delete this;
        }
    }

    /// Adds a strong reference; returns the count before the increment (C++/WinRT increment_strong)
    uint32_t retainStrong() noexcept {
        return strong.fetch_add(1, std::memory_order_relaxed);
    }

    /// Drops a strong reference unless the count is 0; returns the count it found (C++/WinRT decrement_strong)
    uint32_t releaseStrong() noexcept {
        uint32_t count = strong.load(std::memory_order_relaxed);

        while (count != 0) {
            if (strong.compare_exchange_weak(count, count - 1, std::memory_order_acq_rel, std::memory_order_relaxed)) {
                break;
            }
        }

        return count;
    }

    /// Adds a strong reference only while the count is nonzero; never touches the object (C++/WinRT Resolve)
    bool tryRetainStrong() noexcept {
        uint32_t count = strong.load(std::memory_order_relaxed);

        while (count != 0) {
            if (strong.compare_exchange_weak(count, count + 1, std::memory_order_acquire, std::memory_order_relaxed)) {
                return true;
            }
        }

        return false;
    }
};

}  // namespace EntropyEngine::Core
