#include <EntropyCore.h>
#include <gtest/gtest.h>

#include <atomic>
#include <barrier>
#include <cstdint>
#include <latch>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

#include "RefCountTestSupport.h"

using namespace EntropyEngine::Core;
using namespace EntropyEngine::Core::Concurrency;
using entropy::test_helpers::weakCountOf;

class TestObject : public EntropyObject
{
    ENTROPY_CLASS_BODY(TestObject)
public:
    int value = 42;
};

TEST(WeakRefSafety, BasicLifecycle) {
    WeakRef<TestObject> weak;
    {
        auto obj = makeRef<TestObject>();
        weak = obj;

        EXPECT_FALSE(weak.expired());
        auto locked = weak.lock();
        EXPECT_TRUE(locked);
        EXPECT_EQ(locked->value, 42);
    }
    // obj is gone now
    EXPECT_TRUE(weak.expired());
    auto locked = weak.lock();
    EXPECT_FALSE(locked);
}

TEST(WeakRefSafety, LazyControlBlockCreation) {
    auto obj = makeRef<TestObject>();
    // No weak ref yet, so no block should exist (internal implementation detail, hard to test without friend)
    // But establishing a weak ref should work
    WeakRef<TestObject> weak(obj);
    EXPECT_FALSE(weak.expired());
}

TEST(WeakRefSafety, MultipleWeakRefs) {
    WeakRef<TestObject> w1, w2;
    {
        auto obj = makeRef<TestObject>();
        w1 = obj;
        w2 = w1;  // Copy weak ref

        EXPECT_FALSE(w1.expired());
        EXPECT_FALSE(w2.expired());
    }
    EXPECT_TRUE(w1.expired());
    EXPECT_TRUE(w2.expired());
}

TEST(WeakRefSafety, WeakRefOutlivesObject) {
    WeakRef<TestObject> weak;
    {
        auto obj = makeRef<TestObject>();
        weak = obj;
    }
    // block should keep existing even if object is dead, until weak dies
    EXPECT_TRUE(weak.expired());
}

TEST(WeakRefSafety, ObjectRevivalPrevention) {
    // Ensure we can't lock a dying object
    // This is hard to deterministically test without hooking into release(),
    // but lock() refuses a strong count of 0; RefCountTorture scenarios 3 and 4 cover the race.
}

// Simple stress test
TEST(WeakRefSafety, ThreadedStress) {
    std::atomic<bool> done{false};

    // We want to test race between Object destruction and WeakRef::lock().
    // To do this safetly, we need thread-local WeakRefs pointing to the same object.

    std::mutex sharedMutex;
    WeakRef<TestObject> sharedWeak;  // Protected by mutex

    std::thread owner([&]() {
        for (int i = 0; i < 1000; ++i) {
            auto obj = makeRef<TestObject>();
            {
                std::lock_guard<std::mutex> lock(sharedMutex);
                sharedWeak = obj;
            }
            // Let some readers get it
            std::this_thread::yield();
            // obj dies when it goes out of scope here
        }
        done = true;
    });

    auto worker = [&]() {
        while (!done) {
            WeakRef<TestObject> localWeak;
            {
                std::lock_guard<std::mutex> lock(sharedMutex);
                localWeak = sharedWeak;
            }
            // Now we have a local weak ref. The object might be alive or dead.
            // Attempt to lock it. This races with owner destroying it.
            if (auto locked = localWeak.lock()) {
                // If we got it, it must be valid
                EXPECT_EQ(locked->value, 42);
                // Hold it for a bit while owner might be trying to destroy
                // std::this_thread::yield();
            }
            // localWeak dies here
        }
    };

    std::thread reader1(worker);
    std::thread reader2(worker);
    std::thread reader3(worker);

    owner.join();
    reader1.join();
    reader2.join();
    reader3.join();
}

namespace WeakRefSafetyTypes {

/// Constructions and destructions of CountedObject since the last resetTallies().
static std::atomic<int64_t> sConstructed{0};
static std::atomic<int64_t> sDestroyed{0};

/// Resets both tallies; call before a test starts its threads.
static void resetTallies() {
    sConstructed.store(0);
    sDestroyed.store(0);
}

class CountedObject : public EntropyObject {
    ENTROPY_CLASS_BODY(CountedObject)
public:
    static constexpr uint32_t ALIVE_MAGIC = 0xA11CE5EDu;
    static constexpr uint32_t DEAD_MAGIC = 0xDEADC0DEu;

    std::atomic<uint32_t> canary{ALIVE_MAGIC};

    CountedObject() {
        sConstructed.fetch_add(1);
    }

    ~CountedObject() override {
        canary.store(DEAD_MAGIC);
        sDestroyed.fetch_add(1);
    }

    bool isLive() const noexcept {
        return canary.load(std::memory_order_acquire) == ALIVE_MAGIC;
    }
};

class DerivedCountedObject : public CountedObject {
    ENTROPY_CLASS_BODY(DerivedCountedObject)
};

struct MemberHolder {
    CountedObject member;
};

static void* sDeferredStorage = nullptr;

/// Keeps its storage past destruction, so a read through a dangling WeakRef lands in mapped memory, not a freed block.
class DeferredFreeObject : public CountedObject {
public:
    static void operator delete(void* ptr) noexcept {
        sDeferredStorage = ptr;
    }

    static void releaseDeferredStorage() {
        ::operator delete(sDeferredStorage);
        sDeferredStorage = nullptr;
    }
};

/// Joins every thread in the list.
static void joinAll(std::vector<std::thread>& threads) {
    for (auto& thread : threads) {
        thread.join();
    }
}

/// What a WeakRef must report once its object was destroyed without release() ever reaching zero.
/// Takes the WeakRef by reference: a copy would add one to the weak count it checks.
template <typename T>
static void expectDetachedAfterDestruction(const WeakRef<T>& weak, const WeakControlBlock* block,
                                           uint32_t weakRefsHeld) {
    EXPECT_TRUE(weak.expired()) << "expired() must read true once the object is destroyed";
    EXPECT_FALSE(weak.lock()) << "lock() must be empty once the object is destroyed";
    EXPECT_EQ(weak.tryLock().status, WeakRef<T>::LockResult::Status::Expired)
        << "tryLock() must report Expired once the object is destroyed";
    EXPECT_EQ(weakCountOf(block), weakRefsHeld) << "the object's own reference to the control block must be dropped";
}

using CountedLock = WeakRef<CountedObject>::LockResult;

/// What expired(), tryLock() and lock() must report for a WeakRef that holds no object.
static void expectEmptyLock(WeakRef<CountedObject> weak, const char* label) {
    SCOPED_TRACE(label);
    EXPECT_TRUE(weak.expired()) << "expired() must read true for a WeakRef without an object";
    CountedLock result = weak.tryLock();
    EXPECT_EQ(result.status, CountedLock::Status::Empty);
    EXPECT_FALSE(result.ref);
    EXPECT_FALSE(weak.lock());
}

}  // namespace WeakRefSafetyTypes

using namespace WeakRefSafetyTypes;

TEST(WeakRefSafety, BlockWeakCount_TracksWeakRefCopyMoveAndReset) {
    auto object = makeRef<CountedObject>();
    WeakRef<CountedObject> first(object);
    WeakControlBlock* block = object->getWeakControlBlock();
    EXPECT_EQ(weakCountOf(block), 2u);
    EXPECT_EQ(object->refCount(), 1u) << "a WeakRef must not hold the object";

    WeakRef<CountedObject> copied(first);
    EXPECT_EQ(weakCountOf(block), 3u);

    WeakRef<CountedObject> moved(std::move(copied));
    EXPECT_EQ(weakCountOf(block), 3u);

    WeakRef<CountedObject> copyAssigned;
    copyAssigned = first;
    EXPECT_EQ(weakCountOf(block), 4u);

    WeakRef<CountedObject> moveAssigned;
    moveAssigned = std::move(moved);
    EXPECT_EQ(weakCountOf(block), 4u);

    first.reset();
    copyAssigned = nullptr;
    EXPECT_EQ(weakCountOf(block), 2u);

    moveAssigned.reset();
    EXPECT_EQ(weakCountOf(block), 1u);
    EXPECT_EQ(object->refCount(), 1u);
}

TEST(WeakRefSafety, ConvertingConstructionAndAssignment_BalanceTheWeakCount) {
    auto derived = makeRef<DerivedCountedObject>();
    WeakControlBlock* block = derived->getWeakControlBlock();
    ASSERT_EQ(weakCountOf(block), 1u);

    WeakRef<CountedObject> constructed(derived);
    EXPECT_EQ(weakCountOf(block), 2u);

    WeakRef<CountedObject> assigned;
    assigned = derived;
    EXPECT_EQ(weakCountOf(block), 3u);

    assigned = derived;
    EXPECT_EQ(weakCountOf(block), 3u) << "re-assigning must release the previous block reference";

    RefObject<CountedObject> locked = assigned.lock();
    ASSERT_TRUE(locked);
    EXPECT_EQ(static_cast<EntropyObject*>(locked.get()), static_cast<EntropyObject*>(derived.get()));
    EXPECT_EQ(derived->refCount(), 2u);
}

TEST(WeakRefSafety, Lock_RetainsOnceAndDropsOnScopeExit) {
    auto object = makeRef<CountedObject>();
    WeakRef<CountedObject> weak(object);
    ASSERT_EQ(object->refCount(), 1u);

    {
        RefObject<CountedObject> locked = weak.lock();
        ASSERT_TRUE(locked);
        EXPECT_EQ(object->refCount(), 2u);
        EXPECT_FALSE(weak.expired());
        EXPECT_EQ(object->refCount(), 2u) << "expired() must not touch the strong count";
    }

    EXPECT_EQ(object->refCount(), 1u);
}

TEST(WeakRefSafety, StackObject_ReadsDeadAfterDestruction) {
    resetTallies();
    std::optional<CountedObject> storage;
    storage.emplace();
    WeakRef<CountedObject> weak(&*storage);
    WeakRef<CountedObject> weakCopy = weak;
    WeakControlBlock* block = storage->getWeakControlBlock();
    ASSERT_EQ(weakCountOf(block), 3u);
    EXPECT_FALSE(weak.expired());

    storage.reset();
    ASSERT_EQ(sDestroyed.load(), 1);

    expectDetachedAfterDestruction(weak, block, 2u);
    expectDetachedAfterDestruction(weakCopy, block, 2u);
}

TEST(WeakRefSafety, MemberObject_ReadsDeadAfterDestruction) {
    resetTallies();
    std::optional<MemberHolder> holder;
    holder.emplace();
    WeakRef<CountedObject> weak(&holder->member);
    WeakControlBlock* block = holder->member.getWeakControlBlock();
    ASSERT_EQ(weakCountOf(block), 2u);
    EXPECT_FALSE(weak.expired());

    holder.reset();
    ASSERT_EQ(sDestroyed.load(), 1);

    expectDetachedAfterDestruction(weak, block, 1u);
}

TEST(WeakRefSafety, UniquePtrObject_ReadsDeadAfterDestruction) {
    resetTallies();
    std::unique_ptr<DeferredFreeObject> object = std::make_unique<DeferredFreeObject>();
    WeakRef<DeferredFreeObject> weak(object.get());
    WeakControlBlock* block = object->getWeakControlBlock();
    ASSERT_EQ(weakCountOf(block), 2u);
    EXPECT_FALSE(weak.expired());

    object.reset();
    ASSERT_EQ(sDestroyed.load(), 1);

    expectDetachedAfterDestruction(weak, block, 1u);
    DeferredFreeObject::releaseDeferredStorage();
}

TEST(WeakRefSafety, StackWorkContractGroup_ReadsDeadAfterDestruction) {
    std::optional<WorkContractGroup> group;
    group.emplace(8, "WeakRefStackGroup");
    WeakRef<WorkContractGroup> weak(&*group);
    WeakControlBlock* block = group->getWeakControlBlock();
    ASSERT_EQ(weakCountOf(block), 2u);
    EXPECT_FALSE(weak.expired());

    group.reset();

    expectDetachedAfterDestruction(weak, block, 1u);
}

TEST(WeakRefSafety, LockRacesFinalRelease_NeverReturnsADeadObject) {
    resetTallies();
    constexpr int GENERATIONS = 4000;
    constexpr int LOCKER_COUNT = 4;

    std::mutex sharedMutex;
    WeakRef<CountedObject> sharedWeak;
    std::atomic<bool> finished{false};
    std::atomic<int> deadObjectsSeen{0};

    std::thread owner([&]() {
        for (int generation = 0; generation < GENERATIONS; ++generation) {
            auto object = makeRef<CountedObject>();
            {
                std::lock_guard<std::mutex> guard(sharedMutex);
                sharedWeak = object;
            }

            for (int spin = generation % 7; spin > 0; --spin) {
                std::this_thread::yield();
            }
        }

        finished.store(true);
    });

    std::vector<std::thread> lockers;

    for (int lockerIndex = 0; lockerIndex < LOCKER_COUNT; ++lockerIndex) {
        lockers.emplace_back([&]() {
            while (!finished.load()) {
                WeakRef<CountedObject> local;
                {
                    std::lock_guard<std::mutex> guard(sharedMutex);
                    local = sharedWeak;
                }

                RefObject<CountedObject> locked = local.lock();

                if (locked && !locked->isLive()) {
                    deadObjectsSeen.fetch_add(1);
                }
            }
        });
    }

    owner.join();
    joinAll(lockers);
    sharedWeak.reset();

    EXPECT_EQ(deadObjectsSeen.load(), 0);
    EXPECT_EQ(sConstructed.load(), GENERATIONS);
    EXPECT_EQ(sDestroyed.load(), GENERATIONS);
}

TEST(WeakRefSafety, FirstWeakRefRacesRetainRelease_AllShareOneBlock) {
    resetTallies();
    constexpr int OBJECTS = 3000;
    constexpr unsigned CREATOR_COUNT = 2;
    constexpr unsigned RETAINER_COUNT = 2;
    constexpr unsigned WORKER_COUNT = CREATOR_COUNT + RETAINER_COUNT;

    std::barrier startBarrier(WORKER_COUNT + 1);
    std::barrier endBarrier(WORKER_COUNT + 1);
    CountedObject* sharedObject = nullptr;
    std::vector<WeakRef<CountedObject>> weakRefs(CREATOR_COUNT);
    std::atomic<int> workerViolations{0};

    std::vector<std::thread> workers;

    for (unsigned workerIndex = 0; workerIndex < WORKER_COUNT; ++workerIndex) {
        workers.emplace_back([&, workerIndex]() {
            for (int index = 0; index < OBJECTS; ++index) {
                startBarrier.arrive_and_wait();
                CountedObject* object = sharedObject;

                if (workerIndex < CREATOR_COUNT) {
                    weakRefs[workerIndex] = WeakRef<CountedObject>(object);
                    RefObject<CountedObject> locked = weakRefs[workerIndex].lock();

                    if (!locked || !locked->isLive()) {
                        workerViolations.fetch_add(1);
                    }
                } else {
                    for (int round = 0; round < 64; ++round) {
                        object->retain();
                        object->release();

                        RefObject<CountedObject> copy(retain, object);

                        if (!copy || !copy->isLive()) {
                            workerViolations.fetch_add(1);
                        }
                    }
                }

                endBarrier.arrive_and_wait();
            }
        });
    }

    int countMismatches = 0;
    int blockMismatches = 0;
    int survivors = 0;

    for (int index = 0; index < OBJECTS; ++index) {
        auto object = makeRef<CountedObject>();
        sharedObject = object.get();
        startBarrier.arrive_and_wait();
        endBarrier.arrive_and_wait();

        WeakControlBlock* block = object->getWeakControlBlock();

        if (object->refCount() != 1u) {
            ++countMismatches;
        }

        if (weakCountOf(block) != CREATOR_COUNT + 1) {
            ++blockMismatches;
        }

        object.reset();

        for (auto& weak : weakRefs) {
            if (!weak.expired() || weak.lock()) {
                ++survivors;
            }
        }

        if (weakCountOf(block) != CREATOR_COUNT) {
            ++blockMismatches;
        }

        for (auto& weak : weakRefs) {
            weak.reset();
        }
    }

    joinAll(workers);

    EXPECT_EQ(workerViolations.load(), 0);
    EXPECT_EQ(countMismatches, 0) << "retain/release pairs must leave the count at the owner's reference";
    EXPECT_EQ(blockMismatches, 0) << "every WeakRef must land on one block, and the object's reference must drop";
    EXPECT_EQ(survivors, 0);
    EXPECT_EQ(sConstructed.load(), OBJECTS);
    EXPECT_EQ(sDestroyed.load(), OBJECTS);
}

TEST(WeakRefSafety, ManyThreadsLockOneObject_EveryLockSucceeds) {
    resetTallies();
    constexpr int THREAD_COUNT = 8;
    constexpr int LOCKS_PER_THREAD = 50000;

    auto object = makeRef<CountedObject>();
    WeakRef<CountedObject> weak(object);
    WeakControlBlock* block = object->getWeakControlBlock();
    std::atomic<int> failures{0};
    std::latch startLatch(1);

    std::vector<std::thread> threads;

    for (int threadIndex = 0; threadIndex < THREAD_COUNT; ++threadIndex) {
        threads.emplace_back([&]() {
            WeakRef<CountedObject> local = weak;
            startLatch.wait();

            for (int lockIndex = 0; lockIndex < LOCKS_PER_THREAD; ++lockIndex) {
                RefObject<CountedObject> locked = local.lock();

                if (!locked || !locked->isLive()) {
                    failures.fetch_add(1);
                }
            }
        });
    }

    startLatch.count_down();
    joinAll(threads);

    EXPECT_EQ(failures.load(), 0) << "an object with a live owner must always lock";
    EXPECT_EQ(object->refCount(), 1u);
    EXPECT_EQ(weakCountOf(block), 2u);
    EXPECT_EQ(sDestroyed.load(), 0);

    object.reset();
    EXPECT_EQ(sDestroyed.load(), 1);
    EXPECT_TRUE(weak.expired());
}

TEST(WeakRefSafety, TryLock_EmptyForEveryWeakRefWithoutAnObject) {
    auto object = makeRef<CountedObject>();
    WeakRef<CountedObject> defaulted;
    WeakRef<CountedObject> fromEmpty{RefObject<CountedObject>()};
    WeakRef<CountedObject> wasReset(object);
    WeakRef<CountedObject> nulled(object);
    WeakRef<CountedObject> movedFrom(object);

    wasReset.reset();
    nulled = nullptr;
    WeakRef<CountedObject> movedTo(std::move(movedFrom));

    expectEmptyLock(defaulted, "default-constructed");
    expectEmptyLock(fromEmpty, "built from an empty RefObject");
    expectEmptyLock(wasReset, "after reset()");
    expectEmptyLock(nulled, "after = nullptr");
    expectEmptyLock(movedFrom, "moved-from");

    EXPECT_FALSE(movedTo.expired());
    CountedLock moved = movedTo.tryLock();
    EXPECT_EQ(moved.status, CountedLock::Status::Locked) << "the moved-to WeakRef keeps the object";
    EXPECT_TRUE(moved.ref);
}

/// Scenario 8: A's unlocked WeakRef must fail once the owner and then C, B's last shared holder, have released B.
TEST(WeakRefSafety, UnlockedWeakRef_FailsOnceTheLastSharedHolderDies) {
    resetTallies();
    RefObject<CountedObject> owner = makeRef<CountedObject>();
    WeakRef<CountedObject> weakA(owner);
    RefObject<CountedObject> sharedC = owner;

    owner.reset();
    ASSERT_EQ(sDestroyed.load(), 0) << "C still holds B";
    EXPECT_FALSE(weakA.expired());

    {
        CountedLock locked = weakA.tryLock();
        ASSERT_EQ(locked.status, CountedLock::Status::Locked);
        ASSERT_TRUE(locked.ref);
        EXPECT_TRUE(locked.ref->isLive());
        EXPECT_EQ(sharedC->refCount(), 2u);
    }

    EXPECT_EQ(sDestroyed.load(), 0) << "A's released lock must not destroy B while C holds it";
    EXPECT_EQ(sharedC->refCount(), 1u);

    sharedC.reset();
    EXPECT_EQ(sDestroyed.load(), 1) << "C's release destroys B";

    EXPECT_TRUE(weakA.expired());
    CountedLock late = weakA.tryLock();
    EXPECT_EQ(late.status, CountedLock::Status::Expired);
    EXPECT_FALSE(late.ref);

    if (late.ref) {
        (void)late.ref.detach();
    }

    RefObject<CountedObject> lateLock = weakA.lock();
    EXPECT_FALSE(lateLock);

    if (lateLock) {
        (void)lateLock.detach();
    }

    EXPECT_EQ(sDestroyed.load(), 1) << "B is destroyed exactly once";
    EXPECT_EQ(sConstructed.load(), 1);
}

/// Scenario 9: A's lock, taken while C holds B, keeps B usable after the owner and C release; B dies when A drops it.
TEST(WeakRefSafety, LockedWeakRef_KeepsTheObjectUntilItsLockDrops) {
    resetTallies();
    RefObject<CountedObject> owner = makeRef<CountedObject>();
    WeakRef<CountedObject> weakA(owner);
    RefObject<CountedObject> sharedC = owner;

    EXPECT_FALSE(weakA.expired());
    CountedLock held = weakA.tryLock();
    ASSERT_EQ(held.status, CountedLock::Status::Locked);
    ASSERT_TRUE(held.ref);

    owner.reset();
    sharedC.reset();
    ASSERT_EQ(sDestroyed.load(), 0) << "A's lock keeps B alive after the owner and C release";

    EXPECT_TRUE(held.ref->isLive());
    EXPECT_EQ(held.ref->refCount(), 1u) << "A's lock is the only reference left";
    EXPECT_FALSE(weakA.expired());

    held.ref.reset();
    EXPECT_EQ(sDestroyed.load(), 1) << "dropping A's lock destroys B";

    EXPECT_TRUE(weakA.expired());
    CountedLock late = weakA.tryLock();
    EXPECT_EQ(late.status, CountedLock::Status::Expired);
    EXPECT_FALSE(late.ref);

    if (late.ref) {
        (void)late.ref.detach();
    }
}
