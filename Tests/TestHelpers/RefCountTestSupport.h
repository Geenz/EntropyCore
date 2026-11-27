#pragma once
#include <atomic>
#include <cstdint>

#include "EntropyCore.h"

namespace entropy::test_helpers {

/// The only place tests read a control block's weak count: 1 for the object's own reference plus one per WeakRef.
/// Retarget this when WeakControlBlock's fields change.
inline uint32_t weakCountOf(const EntropyEngine::Core::WeakControlBlock* block) noexcept {
    return block->refCount.load(std::memory_order_acquire);
}

}  // namespace entropy::test_helpers
