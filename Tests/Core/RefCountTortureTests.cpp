/**
 * @file RefCountTortureTests.cpp
 * @brief Abuses the reference-count and weak-reference atomics from many threads
 *
 * Public API only, so it compiles unchanged against any EntropyObject/RefObject/WeakRef design.
 * Each normal test runs about one second. The RefCountTortureSoak tests are disabled by default; run them with
 * --gtest_also_run_disabled_tests --gtest_filter='RefCountTortureSoak.*'.
 *
 * Environment: ENTROPY_TORTURE_SEED replays a failing run (every failure prints its seed),
 * ENTROPY_TORTURE_SECONDS sets the soak duration per scenario (default 60).
 */

#include <EntropyCore.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <latch>
#include <memory>
#include <new>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "RefCountTestSupport.h"

using namespace EntropyEngine::Core;
using entropy::test_helpers::weakCountOf;

namespace RefCountTorture {

constexpr unsigned MAX_THREADS = 64;
constexpr unsigned MAX_PAYLOAD_SLOTS = MAX_THREADS;
constexpr unsigned DEAD_PROBES = 64;
constexpr std::chrono::milliseconds PHASE_TIMEOUT{2000};
constexpr unsigned ROLE_WEAK_HOLDER = 0;
constexpr unsigned ROLE_SHARED_HOLDER = 1;
constexpr unsigned ROLE_OWNER = 2;
constexpr unsigned ROLE_COUNT = 3;

/// Settings every scenario shares.
struct TortureConfig {
    uint64_t seed = 0;
    unsigned threadCount = 4;
    std::chrono::milliseconds duration{1000};
    uint64_t minimumGenerations = 0;
};

/// Reads an unsigned integer from the environment, or returns the fallback when unset or unparsable.
static uint64_t readEnvironmentNumber(const char* name, uint64_t fallback) {
    std::optional<std::string> text = safeGetEnv(name);

    if (!text.has_value() || text->empty()) {
        return fallback;
    }

    char* end = nullptr;
    const unsigned long long parsed = std::strtoull(text->c_str(), &end, 0);

    if (end == text->c_str()) {
        return fallback;
    }

    return static_cast<uint64_t>(parsed);
}

/// Builds the config for one run; ENTROPY_TORTURE_SEED pins the seed.
static TortureConfig makeConfig(std::chrono::milliseconds duration) {
    TortureConfig config;
    std::random_device device;
    const uint64_t randomSeed = (static_cast<uint64_t>(device()) << 32) ^ static_cast<uint64_t>(device());
    config.seed = readEnvironmentNumber("ENTROPY_TORTURE_SEED", randomSeed);

    unsigned hardwareThreads = std::thread::hardware_concurrency();

    if (hardwareThreads == 0) {
        hardwareThreads = 2;
    }

    config.threadCount = std::clamp(2u * hardwareThreads, 4u, MAX_THREADS);
    config.duration = duration;
    return config;
}

/// Soak runs take their duration in seconds from ENTROPY_TORTURE_SECONDS.
static TortureConfig makeSoakConfig() {
    TortureConfig config = makeConfig(std::chrono::milliseconds(0));
    config.duration = std::chrono::seconds(static_cast<int64_t>(readEnvironmentNumber("ENTROPY_TORTURE_SECONDS", 60)));
    return config;
}

/// The text attached to every assertion of a run, so a failure can be replayed.
static std::string describe(const TortureConfig& config) {
    return std::format("seed={} threads={} duration={}ms (replay with ENTROPY_TORTURE_SEED={})", config.seed,
                       config.threadCount, config.duration.count(), config.seed);
}

/// SplitMix64 generator; each thread owns one, seeded from the run seed.
struct ThreadRandom {
    uint64_t state;

    ThreadRandom(uint64_t seed, unsigned threadIndex) : state(seed + 0x9E3779B97F4A7C15ull * (threadIndex + 1ull)) {
    }

    uint64_t next() noexcept {
        state += 0x9E3779B97F4A7C15ull;
        uint64_t mixed = state;
        mixed = (mixed ^ (mixed >> 30)) * 0xBF58476D1CE4E5B9ull;
        mixed = (mixed ^ (mixed >> 27)) * 0x94D049BB133111EBull;
        return mixed ^ (mixed >> 31);
    }

    uint32_t below(uint32_t bound) noexcept {
        return static_cast<uint32_t>(next() % bound);
    }

    void maybeYield(uint32_t oneIn) noexcept {
        if (below(oneIn) == 0) {
            std::this_thread::yield();
        }
    }
};

/// Delays the calling thread for a random time: none, a spin of a few microseconds, or a handful of yields.
static void randomDelay(ThreadRandom& random) {
    const uint32_t flavor = random.below(3);

    if (flavor == 1) {
        volatile uint32_t sink = 0;
        const uint32_t spins = random.below(4000);

        for (uint32_t spin = 0; spin < spins; ++spin) {
            sink = sink + 1;
        }
    }

    if (flavor == 2) {
        const uint32_t yields = random.below(16);

        for (uint32_t index = 0; index < yields; ++index) {
            std::this_thread::yield();
        }
    }
}

/// Construction and destruction tallies, reset by every scenario.
static std::atomic<int64_t> sConstructed{0};
static std::atomic<int64_t> sDestroyed{0};

/// Failures the workers record; the main thread asserts on them after the join so the seed trace attaches.
struct Violations {
    std::atomic<uint64_t> deadObject{0};           ///< an acquired reference pointed at a dead or dying object
    std::atomic<uint64_t> resurrection{0};         ///< an acquire succeeded after the object was seen dead
    std::atomic<uint64_t> liveAcquireFailed{0};    ///< an acquire failed on an object known to be alive
    std::atomic<uint64_t> payload{0};              ///< the destroying thread missed another thread's writes
    std::atomic<uint64_t> ledger{0};               ///< a count differs from what the threads' ledgers add up to
    std::atomic<uint64_t> survivedDestruction{0};  ///< a WeakRef still read alive after its object was destroyed
    std::atomic<uint64_t> blockCount{0};           ///< a control block's weak count differs from the WeakRefs held
    std::atomic<uint64_t> wrongStatus{0};          ///< tryLock()'s status disagreed with its ref or the object
    std::atomic<uint64_t> wrongDestroyer{0};       ///< the object died early or off its last holder's thread
    std::atomic<uint64_t> timeout{0};              ///< a loop that must end did not

    void reset() noexcept {
        deadObject.store(0);
        resurrection.store(0);
        liveAcquireFailed.store(0);
        payload.store(0);
        ledger.store(0);
        survivedDestruction.store(0);
        blockCount.store(0);
        wrongStatus.store(0);
        wrongDestroyer.store(0);
        timeout.store(0);
    }
};

static Violations sViolations;

/// Starts a scenario: zeroes the tallies and violations.
static void beginScenario() {
    sConstructed.store(0);
    sDestroyed.store(0);
    sViolations.reset();
}

/// Asserts that no worker recorded a violation.
static void expectNoViolations() {
    EXPECT_EQ(sViolations.deadObject.load(), 0u) << "an acquired reference pointed at a dead or dying object";
    EXPECT_EQ(sViolations.resurrection.load(), 0u) << "an acquire succeeded after the object was seen dead";
    EXPECT_EQ(sViolations.liveAcquireFailed.load(), 0u) << "an acquire failed on an object that was alive";
    EXPECT_EQ(sViolations.payload.load(), 0u) << "the destroying thread missed another thread's writes";
    EXPECT_EQ(sViolations.ledger.load(), 0u) << "a count differs from the sum of the thread ledgers";
    EXPECT_EQ(sViolations.survivedDestruction.load(), 0u) << "a WeakRef still read alive after destruction";
    EXPECT_EQ(sViolations.blockCount.load(), 0u) << "a control block's weak count is not the WeakRefs held";
    EXPECT_EQ(sViolations.wrongStatus.load(), 0u) << "tryLock()'s status disagreed with its ref or the object";
    EXPECT_EQ(sViolations.wrongDestroyer.load(), 0u) << "an object died early or off its last holder's thread";
    EXPECT_EQ(sViolations.timeout.load(), 0u) << "a loop that must end did not";
}

/// Asserts that every object constructed was destroyed exactly once.
static void expectBalancedTallies() {
    EXPECT_EQ(sConstructed.load(), sDestroyed.load()) << "constructions and destructions differ";
}

/// Prints one line of run statistics.
static void reportStats(const char* scenario, const TortureConfig& config, uint64_t generations, uint64_t operations) {
    std::printf("[RefCountTorture] %-24s threads=%u generations=%llu operations=%llu seed=%llu\n", scenario,
                config.threadCount, static_cast<unsigned long long>(generations),
                static_cast<unsigned long long>(operations), static_cast<unsigned long long>(config.seed));
}

/// Spins until @p flag is set; after PHASE_TIMEOUT it records a timeout and returns false.
static bool awaitFlag(const std::atomic<bool>& flag) {
    const auto waitStart = std::chrono::steady_clock::now();

    while (!flag.load(std::memory_order_acquire)) {
        if (std::chrono::steady_clock::now() - waitStart >= PHASE_TIMEOUT) {
            sViolations.timeout.fetch_add(1);
            return false;
        }

        std::this_thread::yield();
    }

    return true;
}

/// Counts constructions and destructions and carries a canary that dies with the object.
class TortureObject : public EntropyObject {
    ENTROPY_CLASS_BODY(TortureObject)
public:
    static constexpr uint32_t ALIVE_MAGIC = 0xA11CE5EDu;
    static constexpr uint32_t DEAD_MAGIC = 0xDEADC0DEu;

    std::atomic<uint32_t> canary{ALIVE_MAGIC};
    std::atomic<bool> destructing{false};

    TortureObject() {
        sConstructed.fetch_add(1, std::memory_order_relaxed);
    }

    ~TortureObject() override {
        destructing.store(true, std::memory_order_release);
        canary.store(DEAD_MAGIC, std::memory_order_release);
        sDestroyed.fetch_add(1, std::memory_order_relaxed);
    }

    bool isLive() const noexcept {
        return canary.load(std::memory_order_acquire) == ALIVE_MAGIC && !destructing.load(std::memory_order_acquire);
    }
};

class ChaosObject : public TortureObject {
    ENTROPY_CLASS_BODY(ChaosObject)
};

/// The value a thread writes into its slot, so the destructor can tell a missing write from a stale one.
static uint64_t payloadToken(uint64_t serial, unsigned slotIndex) {
    return serial * 1000003ull + slotIndex + 1ull;
}

/// Plain (non-atomic) per-thread slots, verified by whichever thread releases last.
class PayloadObject : public TortureObject {
    ENTROPY_CLASS_BODY(PayloadObject)
public:
    uint64_t serial = 0;
    uint64_t slots[MAX_PAYLOAD_SLOTS] = {};
    uint8_t wrote[MAX_PAYLOAD_SLOTS] = {};

    ~PayloadObject() override {
        for (unsigned slotIndex = 0; slotIndex < MAX_PAYLOAD_SLOTS; ++slotIndex) {
            if (wrote[slotIndex] != 0 && slots[slotIndex] != payloadToken(serial, slotIndex)) {
                sViolations.payload.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
};

/// Keeps the storage mapped after the destructor, so raw probes of a dead object read a count, not freed memory.
class ArenaObject : public TortureObject {
    ENTROPY_CLASS_BODY(ArenaObject)
public:
    static void operator delete(void* /*ptr*/) noexcept {
    }

    static void operator delete(void* /*ptr*/, void* /*where*/) noexcept {
    }
};

struct ArenaSlot {
    alignas(ArenaObject) unsigned char bytes[sizeof(ArenaObject)];

    ArenaObject* construct() {
        return new (bytes) ArenaObject();
    }
};

struct MemberHolder {
    TortureObject member;
};

/// Records the thread that destroys it and counts the operations A performs through its lock.
class HandoffObject : public TortureObject {
    ENTROPY_CLASS_BODY(HandoffObject)
public:
    std::atomic<std::thread::id>* destroyedOn = nullptr;
    uint64_t operations = 0;

    ~HandoffObject() override {
        if (destroyedOn != nullptr) {
            destroyedOn->store(std::this_thread::get_id(), std::memory_order_release);
        }
    }
};

using HandoffLock = WeakRef<HandoffObject>::LockResult;

/// One triple of scenarios 8 and 9: A's WeakRef, C's and the owner's references to B, the phase flags, B's destroyer.
struct HandoffSlot {
    RefObject<HandoffObject> owner;
    RefObject<HandoffObject> shared;
    WeakRef<HandoffObject> weak;
    std::atomic<bool> weakTaken{false};
    std::atomic<bool> sharedTaken{false};
    std::atomic<bool> weakLocked{false};
    std::atomic<bool> ownerReleased{false};
    std::atomic<bool> weakCheckedWhileShared{false};
    std::atomic<bool> sharedReleased{false};
    std::atomic<std::thread::id> destroyedOn{};

    /// Clears the flags and gives the owner a fresh B.
    void prepare() {
        weakTaken.store(false, std::memory_order_release);
        sharedTaken.store(false, std::memory_order_release);
        weakLocked.store(false, std::memory_order_release);
        ownerReleased.store(false, std::memory_order_release);
        weakCheckedWhileShared.store(false, std::memory_order_release);
        sharedReleased.store(false, std::memory_order_release);
        destroyedOn.store(std::thread::id{});
        owner = makeRef<HandoffObject>();
        owner->destroyedOn = &destroyedOn;
    }
};

/// Releases the threads together through a latch, runs body(threadIndex, stop), and joins after the duration.
template <typename Body>
static void runTimed(const TortureConfig& config, Body&& body) {
    std::atomic<bool> stop{false};
    std::latch readyLatch(config.threadCount);
    std::latch startLatch(1);

    std::vector<std::thread> threads;
    threads.reserve(config.threadCount);

    for (unsigned threadIndex = 0; threadIndex < config.threadCount; ++threadIndex) {
        threads.emplace_back([&, threadIndex]() {
            readyLatch.count_down();
            startLatch.wait();
            body(threadIndex, stop);
        });
    }

    readyLatch.wait();
    startLatch.count_down();
    std::this_thread::sleep_for(config.duration);
    stop.store(true, std::memory_order_release);

    for (auto& thread : threads) {
        thread.join();
    }
}

/// Runs lockstep generations until the deadline and the minimum generation count.
/// Per generation: prepare and mainWork run on this thread, workerWork on every worker, verify after all finish.
template <typename Prepare, typename MainWork, typename WorkerWork, typename Verify>
static uint64_t runGenerations(const TortureConfig& config, unsigned workerCount, Prepare&& prepare,
                               MainWork&& mainWork, WorkerWork&& workerWork, Verify&& verify) {
    std::barrier startBarrier(workerCount + 1);
    std::barrier endBarrier(workerCount + 1);
    std::latch readyLatch(workerCount);
    std::latch startLatch(1);
    std::atomic<bool> finished{false};

    std::vector<std::thread> workers;
    workers.reserve(workerCount);

    for (unsigned workerIndex = 0; workerIndex < workerCount; ++workerIndex) {
        workers.emplace_back([&, workerIndex]() {
            ThreadRandom random(config.seed, workerIndex);
            readyLatch.count_down();
            startLatch.wait();

            for (;;) {
                startBarrier.arrive_and_wait();

                if (finished.load(std::memory_order_acquire)) {
                    return;
                }

                workerWork(workerIndex, random);
                endBarrier.arrive_and_wait();
            }
        });
    }

    readyLatch.wait();
    startLatch.count_down();

    ThreadRandom mainRandom(config.seed, workerCount);
    const auto deadline = std::chrono::steady_clock::now() + config.duration;
    uint64_t generation = 0;

    while (generation < config.minimumGenerations || std::chrono::steady_clock::now() < deadline) {
        prepare(generation, mainRandom);
        startBarrier.arrive_and_wait();
        mainWork(generation, mainRandom);
        endBarrier.arrive_and_wait();
        verify(generation);
        ++generation;
    }

    finished.store(true, std::memory_order_release);
    startBarrier.arrive_and_wait();

    for (auto& worker : workers) {
        worker.join();
    }

    return generation;
}

/// Scenario 1: retain/release storms on one object that never gets a WeakRef.
static void runInlineModeStorm(const TortureConfig& config) {
    SCOPED_TRACE(describe(config));
    beginScenario();

    auto object = makeRef<TortureObject>();
    TortureObject* raw = object.get();
    std::atomic<uint64_t> totalOperations{0};

    runTimed(config, [&](unsigned threadIndex, const std::atomic<bool>& stop) {
        ThreadRandom random(config.seed, threadIndex);
        uint64_t operations = 0;

        while (!stop.load(std::memory_order_acquire)) {
            std::array<RefObject<TortureObject>, 8> copies;
            uint32_t copyCount = 0;
            uint32_t rawHeld = 0;

            const uint32_t depth = 1 + random.below(8);

            for (uint32_t step = 0; step < depth; ++step) {
                random.maybeYield(8);

                const uint32_t choice = random.below(3);

                if (choice == 0) {
                    raw->retain();
                    ++rawHeld;
                } else if (choice == 1) {
                    if (raw->tryRetain()) {
                        ++rawHeld;
                    } else {
                        sViolations.liveAcquireFailed.fetch_add(1);
                    }
                } else if (copyCount < copies.size()) {
                    copies[copyCount] = object;

                    if (!copies[copyCount]) {
                        sViolations.liveAcquireFailed.fetch_add(1);
                    } else {
                        ++copyCount;
                    }
                }

                ++operations;
            }

            while (rawHeld > 0 || copyCount > 0) {
                random.maybeYield(8);

                if (rawHeld > 0 && (copyCount == 0 || random.below(2) == 0)) {
                    raw->release();
                    --rawHeld;
                } else {
                    --copyCount;
                    copies[copyCount].reset();
                }

                ++operations;
            }
        }

        totalOperations.fetch_add(operations);
    });

    EXPECT_EQ(raw->refCount(), 1u) << "every retain must be balanced, so the count returns to the owner's reference";
    EXPECT_EQ(sDestroyed.load(), 0);

    object.reset();
    EXPECT_EQ(sDestroyed.load(), 1);

    expectNoViolations();
    expectBalancedTallies();
    reportStats("InlineModeStorm", config, 1, totalOperations.load());
}

/// Scenario 2: the first WeakRef on each fresh object races retain and release on other threads.
static void runMigrationRace(const TortureConfig& config) {
    SCOPED_TRACE(describe(config));
    beginScenario();

    constexpr unsigned BATCH_SIZE = 500;
    const unsigned creatorCount = std::max(1u, config.threadCount / 2);
    const unsigned retainerCount = std::max(1u, config.threadCount - creatorCount);
    const unsigned workerCount = creatorCount + retainerCount;

    std::vector<RefObject<TortureObject>> owners(BATCH_SIZE);
    std::vector<std::vector<WeakRef<TortureObject>>> weakRefs(creatorCount,
                                                              std::vector<WeakRef<TortureObject>>(BATCH_SIZE));
    std::atomic<uint64_t> totalOperations{0};

    const uint64_t generations = runGenerations(
        config, workerCount,
        [&](uint64_t /*generation*/, ThreadRandom& /*random*/) {
            for (unsigned index = 0; index < BATCH_SIZE; ++index) {
                owners[index] = makeRef<TortureObject>();
            }
        },
        [&](uint64_t /*generation*/, ThreadRandom& /*random*/) {
        },
        [&](unsigned workerIndex, ThreadRandom& random) {
            unsigned startIndex = 0;

            if (random.below(4) == 0) {
                startIndex = random.below(BATCH_SIZE);
            }

            uint64_t operations = 0;

            for (unsigned step = 0; step < BATCH_SIZE; ++step) {
                const unsigned index = (startIndex + step) % BATCH_SIZE;
                TortureObject* object = owners[index].get();

                if (workerIndex < creatorCount) {
                    weakRefs[workerIndex][index] = WeakRef<TortureObject>(object);

                    RefObject<TortureObject> locked = weakRefs[workerIndex][index].lock();

                    if (!locked) {
                        sViolations.liveAcquireFailed.fetch_add(1);
                    } else if (!locked->isLive()) {
                        sViolations.deadObject.fetch_add(1);
                    }

                    ++operations;
                    random.maybeYield(16);
                } else {
                    const uint32_t rounds = 1 + random.below(4);

                    for (uint32_t round = 0; round < rounds; ++round) {
                        const uint32_t choice = random.below(3);

                        if (choice == 0) {
                            object->retain();
                            random.maybeYield(8);
                            object->release();
                        } else if (choice == 1) {
                            RefObject<TortureObject> copy = owners[index];

                            if (!copy) {
                                sViolations.liveAcquireFailed.fetch_add(1);
                            }

                            random.maybeYield(8);
                        } else if (object->tryRetain()) {
                            random.maybeYield(8);
                            object->release();
                        } else {
                            sViolations.liveAcquireFailed.fetch_add(1);
                        }

                        ++operations;
                    }
                }
            }

            totalOperations.fetch_add(operations);
        },
        [&](uint64_t /*generation*/) {
            for (unsigned index = 0; index < BATCH_SIZE; ++index) {
                TortureObject* object = owners[index].get();

                if (object->refCount() != 1) {
                    sViolations.ledger.fetch_add(1);
                }

                WeakControlBlock* block = object->getWeakControlBlock();

                if (weakCountOf(block) != creatorCount + 1) {
                    sViolations.blockCount.fetch_add(1);
                }

                for (unsigned creator = 0; creator < creatorCount; ++creator) {
                    if (weakRefs[creator][index].expired()) {
                        sViolations.liveAcquireFailed.fetch_add(1);
                    }
                }

                owners[index].reset();

                for (unsigned creator = 0; creator < creatorCount; ++creator) {
                    if (!weakRefs[creator][index].expired() || weakRefs[creator][index].lock()) {
                        sViolations.survivedDestruction.fetch_add(1);
                    }
                }

                if (weakCountOf(block) != creatorCount) {
                    sViolations.blockCount.fetch_add(1);
                }

                for (unsigned creator = 0; creator < creatorCount; ++creator) {
                    weakRefs[creator][index].reset();
                }
            }
        });

    expectNoViolations();
    expectBalancedTallies();
    EXPECT_EQ(sConstructed.load(), static_cast<int64_t>(generations * BATCH_SIZE));
    reportStats("MigrationRace", config, generations, totalOperations.load());
}

/// Scenario 3: lockers spin on lock() while the owner drops the last reference at a random point.
static void runLockAgainstFinalRelease(const TortureConfig& config) {
    SCOPED_TRACE(describe(config));
    beginScenario();

    RefObject<TortureObject> owner;
    WeakRef<TortureObject> sharedWeak;
    WeakControlBlock* block = nullptr;
    std::atomic<bool> ownerDropped{false};
    std::atomic<uint64_t> totalOperations{0};

    const uint64_t generations = runGenerations(
        config, config.threadCount,
        [&](uint64_t /*generation*/, ThreadRandom& /*random*/) {
            owner = makeRef<TortureObject>();
            sharedWeak = owner;
            block = owner->getWeakControlBlock();
            ownerDropped.store(false, std::memory_order_release);
        },
        [&](uint64_t /*generation*/, ThreadRandom& random) {
            randomDelay(random);
            owner.reset();
            ownerDropped.store(true, std::memory_order_release);
        },
        [&](unsigned /*workerIndex*/, ThreadRandom& random) {
            WeakRef<TortureObject> local = sharedWeak;
            bool seenDead = false;
            uint64_t operations = 0;

            while (!ownerDropped.load(std::memory_order_acquire) && !seenDead) {
                RefObject<TortureObject> locked = local.lock();
                ++operations;

                if (locked) {
                    if (!locked->isLive()) {
                        sViolations.deadObject.fetch_add(1);
                        (void)locked.detach();
                    } else {
                        random.maybeYield(3);
                    }
                } else {
                    seenDead = true;
                }
            }

            const auto waitStart = std::chrono::steady_clock::now();

            while (!seenDead && std::chrono::steady_clock::now() - waitStart < PHASE_TIMEOUT) {
                seenDead = local.expired();
                std::this_thread::yield();
            }

            if (!seenDead) {
                sViolations.timeout.fetch_add(1);
            }

            for (uint32_t probe = 0; probe < DEAD_PROBES; ++probe) {
                RefObject<TortureObject> locked = local.lock();
                ++operations;

                if (locked) {
                    sViolations.resurrection.fetch_add(1);
                    (void)locked.detach();
                }

                if (!local.expired()) {
                    sViolations.resurrection.fetch_add(1);
                }
            }

            totalOperations.fetch_add(operations);
        },
        [&](uint64_t generation) {
            if (!sharedWeak.expired() || sharedWeak.lock()) {
                sViolations.survivedDestruction.fetch_add(1);
            }

            if (weakCountOf(block) != 1) {
                sViolations.blockCount.fetch_add(1);
            }

            if (sConstructed.load() != static_cast<int64_t>(generation + 1) ||
                sDestroyed.load() != static_cast<int64_t>(generation + 1)) {
                sViolations.ledger.fetch_add(1);
            }

            sharedWeak.reset();
        });

    expectNoViolations();
    expectBalancedTallies();
    EXPECT_EQ(sConstructed.load(), static_cast<int64_t>(generations));
    reportStats("LockAgainstFinalRelease", config, generations, totalOperations.load());
}

/// Scenario 4: tryRetain and lock keep failing on objects whose count already reached zero.
static void runNeverResurrects(const TortureConfig& config) {
    SCOPED_TRACE(describe(config));
    beginScenario();

    ArenaSlot slot;
    ArenaObject* object = nullptr;
    RefObject<ArenaObject> owner;
    WeakRef<ArenaObject> sharedWeak;
    bool useWeak = false;
    std::atomic<bool> ownerDropped{false};
    std::atomic<uint64_t> totalOperations{0};

    const uint64_t generations = runGenerations(
        config, config.threadCount,
        [&](uint64_t /*generation*/, ThreadRandom& random) {
            object = slot.construct();
            owner = RefObject<ArenaObject>(adopt, object);
            useWeak = random.below(2) == 0;

            if (useWeak) {
                sharedWeak = owner;
            }

            ownerDropped.store(false, std::memory_order_release);
        },
        [&](uint64_t /*generation*/, ThreadRandom& random) {
            randomDelay(random);
            owner.reset();
            ownerDropped.store(true, std::memory_order_release);
        },
        [&](unsigned /*workerIndex*/, ThreadRandom& random) {
            WeakRef<ArenaObject> local;

            if (useWeak) {
                local = sharedWeak;
            }

            bool seenDead = false;
            uint64_t operations = 0;

            while (!ownerDropped.load(std::memory_order_acquire) && !seenDead) {
                ++operations;

                if (object->tryRetain()) {
                    if (!object->isLive()) {
                        sViolations.deadObject.fetch_add(1);
                    } else {
                        random.maybeYield(4);
                        object->release();
                    }
                } else {
                    seenDead = true;
                }

                if (useWeak && !seenDead) {
                    RefObject<ArenaObject> locked = local.lock();

                    if (!locked) {
                        seenDead = true;
                    } else if (!locked->isLive()) {
                        sViolations.deadObject.fetch_add(1);
                        (void)locked.detach();
                    }
                }
            }

            const auto waitStart = std::chrono::steady_clock::now();

            while (!seenDead && std::chrono::steady_clock::now() - waitStart < PHASE_TIMEOUT) {
                if (useWeak) {
                    seenDead = local.expired();
                } else {
                    seenDead = object->refCount() == 0;
                }

                std::this_thread::yield();
            }

            if (!seenDead) {
                sViolations.timeout.fetch_add(1);
            }

            for (uint32_t probe = 0; probe < DEAD_PROBES; ++probe) {
                ++operations;

                if (object->tryRetain()) {
                    sViolations.resurrection.fetch_add(1);
                }

                if (useWeak) {
                    RefObject<ArenaObject> locked = local.lock();

                    if (locked) {
                        sViolations.resurrection.fetch_add(1);
                        (void)locked.detach();
                    }
                }
            }

            totalOperations.fetch_add(operations);
        },
        [&](uint64_t generation) {
            if (object->refCount() != 0) {
                sViolations.resurrection.fetch_add(1);
            }

            if (sConstructed.load() != static_cast<int64_t>(generation + 1) ||
                sDestroyed.load() != static_cast<int64_t>(generation + 1)) {
                sViolations.ledger.fetch_add(1);
            }

            sharedWeak.reset();
        });

    expectNoViolations();
    expectBalancedTallies();
    EXPECT_EQ(sConstructed.load(), static_cast<int64_t>(generations));
    reportStats("NeverResurrects", config, generations, totalOperations.load());
}

/// Scenario 5: plain writes made before a release must be visible to the thread that destroys the object.
static void runPayloadVisibility(const TortureConfig& config) {
    SCOPED_TRACE(describe(config));
    beginScenario();

    RefObject<PayloadObject> owner;
    PayloadObject* object = nullptr;
    WeakRef<PayloadObject> sharedWeak;
    std::atomic<uint64_t> totalOperations{0};

    const uint64_t generations = runGenerations(
        config, config.threadCount,
        [&](uint64_t generation, ThreadRandom& /*random*/) {
            owner = makeRef<PayloadObject>();
            object = owner.get();
            object->serial = generation + 1;
            sharedWeak = owner;

            for (unsigned workerIndex = 0; workerIndex < config.threadCount; workerIndex += 2) {
                object->retain();
            }
        },
        [&](uint64_t /*generation*/, ThreadRandom& random) {
            randomDelay(random);
            owner.reset();
        },
        [&](unsigned workerIndex, ThreadRandom& random) {
            RefObject<PayloadObject> held;

            if (workerIndex % 2 == 0) {
                held = RefObject<PayloadObject>(adopt, object);
            } else {
                held = sharedWeak.lock();
            }

            if (held) {
                held->slots[workerIndex] = payloadToken(held->serial, workerIndex);
                held->wrote[workerIndex] = 1;
                random.maybeYield(4);
            }

            held.reset();
            totalOperations.fetch_add(1);
        },
        [&](uint64_t generation) {
            if (sDestroyed.load() != static_cast<int64_t>(generation + 1)) {
                sViolations.ledger.fetch_add(1);
            }

            sharedWeak.reset();
        });

    expectNoViolations();
    expectBalancedTallies();
    EXPECT_EQ(sConstructed.load(), static_cast<int64_t>(generations));
    reportStats("PayloadVisibility", config, generations, totalOperations.load());
}

/// One thread's private references for the chaos scenario.
struct ChaosThreadState {
    static constexpr unsigned SLOT_COUNT = 6;
    static constexpr unsigned WEAK_SLOT_COUNT = 4;

    std::array<RefObject<ChaosObject>, SLOT_COUNT> typed;
    std::array<RefObject<TortureObject>, SLOT_COUNT> base;
    std::array<RefObject<EntropyObject>, SLOT_COUNT> root;
    std::array<WeakRef<ChaosObject>, WEAK_SLOT_COUNT> weak;
    std::array<bool, WEAK_SLOT_COUNT> weakSet{};
    uint32_t rawHeld = 0;

    /// References this thread holds on the object: its ledger.
    uint32_t strongCount() const noexcept {
        uint32_t count = rawHeld;

        for (const auto& reference : typed) {
            if (reference) {
                ++count;
            }
        }

        for (const auto& reference : base) {
            if (reference) {
                ++count;
            }
        }

        for (const auto& reference : root) {
            if (reference) {
                ++count;
            }
        }

        return count;
    }

    /// WeakRefs this thread holds on the object.
    uint32_t weakCount() const noexcept {
        uint32_t count = 0;

        for (bool isSet : weakSet) {
            if (isSet) {
                ++count;
            }
        }

        return count;
    }

    /// Drops every reference this thread holds, raw ones included.
    void drain(ChaosObject* object) {
        for (; rawHeld > 0; --rawHeld) {
            object->release();
        }

        for (auto& reference : typed) {
            reference.reset();
        }

        for (auto& reference : base) {
            reference.reset();
        }

        for (auto& reference : root) {
            reference.reset();
        }

        for (auto& reference : weak) {
            reference.reset();
        }

        weakSet.fill(false);
    }
};

/// Runs one random operation from the mixed menu on this thread's private state.
static void runChaosOperation(ChaosThreadState& state, ThreadRandom& random, ChaosObject* object,
                              RefObject<ChaosObject> ownerRef) {
    const unsigned slot = random.below(ChaosThreadState::SLOT_COUNT);
    const unsigned other = random.below(ChaosThreadState::SLOT_COUNT);
    const unsigned weakSlot = random.below(ChaosThreadState::WEAK_SLOT_COUNT);
    const unsigned otherWeak = random.below(ChaosThreadState::WEAK_SLOT_COUNT);

    switch (random.below(21)) {
        case 0: {
            object->retain();
            ++state.rawHeld;
            break;
        }
        case 1: {
            if (state.rawHeld > 0) {
                object->release();
                --state.rawHeld;
            }

            break;
        }
        case 2: {
            if (object->tryRetain()) {
                ++state.rawHeld;
            } else {
                sViolations.liveAcquireFailed.fetch_add(1);
            }

            break;
        }
        case 3: {
            state.typed[slot] = ownerRef;
            break;
        }
        case 4: {
            state.typed[slot] = state.typed[other];
            break;
        }
        case 5: {
            if (slot != other) {
                state.typed[slot] = std::move(state.typed[other]);
            }

            break;
        }
        case 6: {
            state.base[slot] = state.typed[other];
            break;
        }
        case 7: {
            state.base[slot] = std::move(state.typed[other]);
            break;
        }
        case 8: {
            state.root[slot] = state.base[other];
            break;
        }
        case 9: {
            state.root[slot] = std::move(state.base[other]);
            break;
        }
        case 10: {
            RefObject<TortureObject> converted(state.typed[other]);
            state.base[slot] = std::move(converted);
            break;
        }
        case 11: {
            RefObject<EntropyObject> converted(std::move(state.base[other]));
            state.root[slot] = std::move(converted);
            break;
        }
        case 12: {
            state.typed[slot].reset();
            break;
        }
        case 13: {
            state.weak[weakSlot] = ownerRef;
            state.weakSet[weakSlot] = true;
            break;
        }
        case 14: {
            state.weak[weakSlot] = state.weak[otherWeak];
            state.weakSet[weakSlot] = state.weakSet[otherWeak];
            break;
        }
        case 15: {
            if (weakSlot != otherWeak) {
                state.weak[weakSlot] = std::move(state.weak[otherWeak]);
                state.weakSet[weakSlot] = state.weakSet[otherWeak];
                state.weakSet[otherWeak] = false;
            }

            break;
        }
        case 16: {
            state.weak[weakSlot].reset();
            state.weakSet[weakSlot] = false;
            break;
        }
        case 17: {
            RefObject<ChaosObject> locked = state.weak[weakSlot].lock();

            if (state.weakSet[weakSlot] && !locked) {
                sViolations.liveAcquireFailed.fetch_add(1);
            }

            state.typed[slot] = std::move(locked);
            break;
        }
        case 18: {
            if (state.weakSet[weakSlot] && state.weak[weakSlot].expired()) {
                sViolations.liveAcquireFailed.fetch_add(1);
            }

            break;
        }
        case 19: {
            state.typed[slot] = ref_static_cast<ChaosObject>(state.base[other]);
            break;
        }
        default: {
            state.typed[slot] = ref_dynamic_cast<ChaosObject>(state.base[other]);
            break;
        }
    }
}

/// First description of a chaos mismatch; chaos verifies on the main thread only, so it needs no lock.
static std::string sFirstChaosMismatch;

/// Counts a chaos mismatch and keeps the first description for the report.
static void recordChaosMismatch(std::atomic<uint64_t>& counter, const std::string& description) {
    counter.fetch_add(1);

    if (sFirstChaosMismatch.empty()) {
        sFirstChaosMismatch = description;
    }
}

/// One chaos round on a fresh object: every thread draws random operations, then the ledgers must add up exactly.
static void runChaosRound(const TortureConfig& roundConfig, uint64_t& operations) {
    RefObject<ChaosObject> owner = makeRef<ChaosObject>();
    ChaosObject* object = owner.get();
    std::vector<ChaosThreadState> states(roundConfig.threadCount);
    std::atomic<uint64_t> roundOperations{0};

    runTimed(roundConfig, [&](unsigned threadIndex, const std::atomic<bool>& stop) {
        ThreadRandom random(roundConfig.seed, threadIndex);
        ChaosThreadState& state = states[threadIndex];
        uint64_t threadOperations = 0;

        while (!stop.load(std::memory_order_acquire)) {
            runChaosOperation(state, random, object, owner);
            random.maybeYield(16);
            ++threadOperations;
        }

        roundOperations.fetch_add(threadOperations);
    });

    operations += roundOperations.load();

    WeakRef<ChaosObject> probe(owner);
    WeakControlBlock* block = object->getWeakControlBlock();
    uint64_t expectedStrong = 1;
    uint64_t expectedWeak = 2;

    for (const auto& state : states) {
        expectedStrong += state.strongCount();
        expectedWeak += state.weakCount();
    }

    if (object->refCount() != expectedStrong) {
        recordChaosMismatch(sViolations.ledger,
                            std::format("refCount() is {} but 1 plus the thread ledgers is {}", object->refCount(),
                                        expectedStrong));
    }

    if (weakCountOf(block) != expectedWeak) {
        recordChaosMismatch(sViolations.blockCount,
                            std::format("the weak count is {} but the object, the probe and the ledgers make {}",
                                        weakCountOf(block), expectedWeak));
    }

    for (auto& state : states) {
        state.drain(object);
    }

    if (object->refCount() != 1) {
        recordChaosMismatch(sViolations.ledger,
                            std::format("after every thread drained, refCount() is {} instead of 1",
                                        object->refCount()));
    }

    if (weakCountOf(block) != 2) {
        recordChaosMismatch(sViolations.blockCount,
                            std::format("after every thread drained, the weak count is {} instead of 2",
                                        weakCountOf(block)));
    }

    owner.reset();

    if (weakCountOf(block) != 1) {
        recordChaosMismatch(sViolations.blockCount,
                            std::format("after the object died, the weak count is {} instead of 1",
                                        weakCountOf(block)));
    }

    if (!probe.expired() || probe.lock()) {
        recordChaosMismatch(sViolations.survivedDestruction, "the probe still reads alive after the owner released");
    }
}

/// Scenario 6: short rounds of random operations from every thread on one shared object, each on a fresh object.
static void runMixedChaos(const TortureConfig& config) {
    SCOPED_TRACE(describe(config));
    beginScenario();
    sFirstChaosMismatch.clear();

    const std::chrono::milliseconds roundLength =
        std::clamp(config.duration / 40, std::chrono::milliseconds(25), std::chrono::milliseconds(250));
    const auto deadline = std::chrono::steady_clock::now() + config.duration;
    uint64_t rounds = 0;
    uint64_t operations = 0;

    do {
        TortureConfig roundConfig = config;
        roundConfig.duration = roundLength;
        roundConfig.seed = config.seed + rounds * 7919ull;
        runChaosRound(roundConfig, operations);
        ++rounds;
    } while (std::chrono::steady_clock::now() < deadline);

    EXPECT_EQ(sConstructed.load(), static_cast<int64_t>(rounds));
    EXPECT_TRUE(sFirstChaosMismatch.empty()) << "first mismatch: " << sFirstChaosMismatch;
    expectNoViolations();
    expectBalancedTallies();
    reportStats("MixedChaos", config, rounds, operations);
}

/// Scenario 7: stack, member and unique_ptr objects die without release() reaching zero; other threads then read.
static void runNonHeapObjects(const TortureConfig& config) {
    SCOPED_TRACE(describe(config));
    beginScenario();

    constexpr unsigned PER_KIND = 12;
    constexpr unsigned OBJECT_COUNT = PER_KIND * 3;

    std::optional<TortureObject> stackObjects[PER_KIND];
    std::optional<MemberHolder> memberHolders[PER_KIND];
    ArenaSlot arenaSlots[PER_KIND];
    std::unique_ptr<ArenaObject> pointerObjects[PER_KIND];
    std::vector<TortureObject*> rawObjects(OBJECT_COUNT, nullptr);
    std::vector<WeakControlBlock*> blocks(OBJECT_COUNT, nullptr);
    std::vector<std::vector<WeakRef<TortureObject>>> weakRefs(config.threadCount,
                                                              std::vector<WeakRef<TortureObject>>(OBJECT_COUNT));
    std::unique_ptr<std::latch> destroyedLatch;
    std::atomic<uint64_t> totalOperations{0};

    const uint64_t generations = runGenerations(
        config, config.threadCount,
        [&](uint64_t /*generation*/, ThreadRandom& /*random*/) {
            for (unsigned index = 0; index < PER_KIND; ++index) {
                stackObjects[index].emplace();
                memberHolders[index].emplace();
                pointerObjects[index].reset(arenaSlots[index].construct());

                rawObjects[index] = &*stackObjects[index];
                rawObjects[PER_KIND + index] = &memberHolders[index]->member;
                rawObjects[2 * PER_KIND + index] = pointerObjects[index].get();
            }

            for (unsigned objectIndex = 0; objectIndex < OBJECT_COUNT; ++objectIndex) {
                for (auto& perWorker : weakRefs) {
                    perWorker[objectIndex] = WeakRef<TortureObject>(rawObjects[objectIndex]);
                }

                blocks[objectIndex] = rawObjects[objectIndex]->getWeakControlBlock();
            }

            destroyedLatch = std::make_unique<std::latch>(1);
        },
        [&](uint64_t /*generation*/, ThreadRandom& random) {
            randomDelay(random);

            for (unsigned index = 0; index < PER_KIND; ++index) {
                stackObjects[index].reset();
                memberHolders[index].reset();
                pointerObjects[index].reset();
            }

            destroyedLatch->count_down();
        },
        [&](unsigned workerIndex, ThreadRandom& random) {
            destroyedLatch->wait();

            uint64_t operations = 0;

            for (uint32_t pass = 0; pass < 4; ++pass) {
                for (unsigned objectIndex = 0; objectIndex < OBJECT_COUNT; ++objectIndex) {
                    WeakRef<TortureObject>& weak = weakRefs[workerIndex][objectIndex];

                    if (!weak.expired()) {
                        sViolations.survivedDestruction.fetch_add(1);
                    }

                    if (weak.lock()) {
                        sViolations.survivedDestruction.fetch_add(1);
                    }

                    ++operations;
                }

                random.maybeYield(2);
            }

            totalOperations.fetch_add(operations);
        },
        [&](uint64_t generation) {
            for (unsigned objectIndex = 0; objectIndex < OBJECT_COUNT; ++objectIndex) {
                if (weakCountOf(blocks[objectIndex]) != config.threadCount) {
                    sViolations.blockCount.fetch_add(1);
                }
            }

            for (auto& perWorker : weakRefs) {
                for (auto& weak : perWorker) {
                    weak.reset();
                }
            }

            const int64_t expected = static_cast<int64_t>((generation + 1) * OBJECT_COUNT);

            if (sConstructed.load() != expected || sDestroyed.load() != expected) {
                sViolations.ledger.fetch_add(1);
            }
        });

    expectNoViolations();
    expectBalancedTallies();
    EXPECT_EQ(sConstructed.load(), static_cast<int64_t>(generations * OBJECT_COUNT));
    reportStats("NonHeapObjects", config, generations, totalOperations.load());
}

/// A's check while B must be alive: expired() first, then tryLock() must be Locked with a live object.
static HandoffLock lockWhileAlive(WeakRef<HandoffObject> weak, ThreadRandom& random, uint64_t& operations) {
    const bool expiredSeen = weak.expired();
    random.maybeYield(4);

    HandoffLock result = weak.tryLock();
    operations += 2;

    if (expiredSeen) {
        sViolations.liveAcquireFailed.fetch_add(1);
    }

    if ((result.status == HandoffLock::Status::Locked) != static_cast<bool>(result.ref)) {
        sViolations.wrongStatus.fetch_add(1);
    }

    if (result.status != HandoffLock::Status::Locked) {
        sViolations.liveAcquireFailed.fetch_add(1);

        if (result.ref) {
            (void)result.ref.detach();
        }
    } else if (result.ref && !result.ref->isLive()) {
        sViolations.deadObject.fetch_add(1);
        (void)result.ref.detach();
    }

    return result;
}

/// A's check once B is gone: expired() first, then tryLock() must be Expired with an empty ref, and lock() empty.
static void checkWeakAfterDeath(WeakRef<HandoffObject> weak, ThreadRandom& random, uint64_t& operations) {
    const bool expiredSeen = weak.expired();
    random.maybeYield(4);

    HandoffLock result = weak.tryLock();
    RefObject<HandoffObject> locked = weak.lock();
    operations += 3;

    if (!expiredSeen) {
        sViolations.survivedDestruction.fetch_add(1);
    }

    if (result.status == HandoffLock::Status::Locked || result.ref) {
        sViolations.resurrection.fetch_add(1);
    } else if (result.status != HandoffLock::Status::Expired) {
        sViolations.wrongStatus.fetch_add(1);
    }

    if (result.ref) {
        (void)result.ref.detach();
    }

    if (locked) {
        sViolations.resurrection.fetch_add(1);
        (void)locked.detach();
    }
}

/// Per generation: each reference was released by its own thread, A's WeakRef reads Empty after reset(), and
/// constructions and destructions both equal the objects made so far.
static void verifyHandoffs(std::vector<HandoffSlot>& slots, uint64_t generation) {
    for (HandoffSlot& slot : slots) {
        if (slot.owner || slot.shared) {
            sViolations.ledger.fetch_add(1);
        }

        slot.weak.reset();

        if (slot.weak.tryLock().status != HandoffLock::Status::Empty) {
            sViolations.wrongStatus.fetch_add(1);
        }

        slot.shared.reset();
        slot.owner.reset();
    }

    const int64_t expected = static_cast<int64_t>((generation + 1) * slots.size());

    if (sConstructed.load() != expected || sDestroyed.load() != expected) {
        sViolations.ledger.fetch_add(1);
    }
}

/// Scenario 8: A's unlocked WeakRef must fail once the owner and then C, B's last shared holder, have released B.
static void runUnlockedWeakRef(const TortureConfig& config) {
    SCOPED_TRACE(describe(config));
    beginScenario();

    const unsigned tripleCount = std::max(1u, config.threadCount / ROLE_COUNT);
    std::vector<HandoffSlot> slots(tripleCount);
    std::atomic<uint64_t> totalOperations{0};

    const uint64_t generations = runGenerations(
        config, tripleCount * ROLE_COUNT,
        [&](uint64_t /*generation*/, ThreadRandom& /*random*/) {
            for (HandoffSlot& slot : slots) {
                slot.prepare();
            }
        },
        [&](uint64_t /*generation*/, ThreadRandom& /*random*/) {
        },
        [&](unsigned workerIndex, ThreadRandom& random) {
            HandoffSlot& slot = slots[workerIndex / ROLE_COUNT];
            const unsigned role = workerIndex % ROLE_COUNT;
            uint64_t operations = 0;

            if (role == ROLE_WEAK_HOLDER) {
                randomDelay(random);
                slot.weak = slot.owner;
                slot.weakTaken.store(true, std::memory_order_release);

                if (awaitFlag(slot.ownerReleased)) {
                    randomDelay(random);

                    HandoffLock result = lockWhileAlive(slot.weak, random, operations);
                    result.ref.reset();

                    if (slot.destroyedOn.load(std::memory_order_acquire) != std::thread::id{}) {
                        sViolations.wrongDestroyer.fetch_add(1);
                    }

                    slot.weakCheckedWhileShared.store(true, std::memory_order_release);
                }

                if (awaitFlag(slot.sharedReleased)) {
                    randomDelay(random);
                    checkWeakAfterDeath(slot.weak, random, operations);
                }
            }

            if (role == ROLE_SHARED_HOLDER) {
                randomDelay(random);
                slot.shared = slot.owner;
                ++operations;

                if (!slot.shared) {
                    sViolations.liveAcquireFailed.fetch_add(1);
                }

                slot.sharedTaken.store(true, std::memory_order_release);

                if (awaitFlag(slot.weakCheckedWhileShared)) {
                    randomDelay(random);

                    if (slot.destroyedOn.load(std::memory_order_acquire) != std::thread::id{}) {
                        sViolations.wrongDestroyer.fetch_add(1);
                    }

                    slot.shared.reset();
                    ++operations;

                    if (slot.destroyedOn.load(std::memory_order_acquire) != std::this_thread::get_id()) {
                        sViolations.wrongDestroyer.fetch_add(1);
                    }

                    slot.sharedReleased.store(true, std::memory_order_release);
                }
            }

            if (role == ROLE_OWNER) {
                if (awaitFlag(slot.weakTaken) && awaitFlag(slot.sharedTaken)) {
                    randomDelay(random);
                    slot.owner.reset();
                    ++operations;

                    if (slot.destroyedOn.load(std::memory_order_acquire) != std::thread::id{}) {
                        sViolations.wrongDestroyer.fetch_add(1);
                    }

                    slot.ownerReleased.store(true, std::memory_order_release);
                }
            }

            totalOperations.fetch_add(operations);
        },
        [&](uint64_t generation) {
            verifyHandoffs(slots, generation);
        });

    expectNoViolations();
    expectBalancedTallies();
    EXPECT_EQ(sConstructed.load(), static_cast<int64_t>(generations * tripleCount));
    reportStats("UnlockedWeakRef", config, generations, totalOperations.load());
}

/// Scenario 9: A's lock, taken while C holds B, keeps B usable after the owner and C release; B dies when A drops it.
static void runLockedWeakRef(const TortureConfig& config) {
    SCOPED_TRACE(describe(config));
    beginScenario();

    const unsigned tripleCount = std::max(1u, config.threadCount / ROLE_COUNT);
    std::vector<HandoffSlot> slots(tripleCount);
    std::atomic<uint64_t> totalOperations{0};

    const uint64_t generations = runGenerations(
        config, tripleCount * ROLE_COUNT,
        [&](uint64_t /*generation*/, ThreadRandom& /*random*/) {
            for (HandoffSlot& slot : slots) {
                slot.prepare();
            }
        },
        [&](uint64_t /*generation*/, ThreadRandom& /*random*/) {
        },
        [&](unsigned workerIndex, ThreadRandom& random) {
            HandoffSlot& slot = slots[workerIndex / ROLE_COUNT];
            const unsigned role = workerIndex % ROLE_COUNT;
            uint64_t operations = 0;

            if (role == ROLE_WEAK_HOLDER) {
                randomDelay(random);
                slot.weak = slot.owner;
                slot.weakTaken.store(true, std::memory_order_release);

                HandoffLock held;

                if (awaitFlag(slot.sharedTaken)) {
                    randomDelay(random);
                    held = lockWhileAlive(slot.weak, random, operations);
                    slot.weakLocked.store(true, std::memory_order_release);
                }

                if (awaitFlag(slot.sharedReleased)) {
                    randomDelay(random);

                    if (held.ref) {
                        if (!held.ref->isLive()) {
                            sViolations.deadObject.fetch_add(1);
                            (void)held.ref.detach();
                        } else {
                            held.ref->operations += 1;
                            ++operations;

                            if (held.ref->operations != 1u || held.ref->refCount() != 1u || slot.weak.expired()) {
                                sViolations.ledger.fetch_add(1);
                            }

                            held.ref.reset();

                            if (slot.destroyedOn.load(std::memory_order_acquire) != std::this_thread::get_id()) {
                                sViolations.wrongDestroyer.fetch_add(1);
                            }
                        }
                    }

                    checkWeakAfterDeath(slot.weak, random, operations);
                }
            }

            if (role == ROLE_SHARED_HOLDER) {
                randomDelay(random);
                slot.shared = slot.owner;
                ++operations;

                if (!slot.shared) {
                    sViolations.liveAcquireFailed.fetch_add(1);
                }

                slot.sharedTaken.store(true, std::memory_order_release);

                if (awaitFlag(slot.ownerReleased)) {
                    randomDelay(random);
                    slot.shared.reset();
                    ++operations;

                    if (slot.destroyedOn.load(std::memory_order_acquire) != std::thread::id{}) {
                        sViolations.wrongDestroyer.fetch_add(1);
                    }

                    slot.sharedReleased.store(true, std::memory_order_release);
                }
            }

            if (role == ROLE_OWNER) {
                if (awaitFlag(slot.weakLocked)) {
                    randomDelay(random);
                    slot.owner.reset();
                    ++operations;

                    if (slot.destroyedOn.load(std::memory_order_acquire) != std::thread::id{}) {
                        sViolations.wrongDestroyer.fetch_add(1);
                    }

                    slot.ownerReleased.store(true, std::memory_order_release);
                }
            }

            totalOperations.fetch_add(operations);
        },
        [&](uint64_t generation) {
            verifyHandoffs(slots, generation);
        });

    expectNoViolations();
    expectBalancedTallies();
    EXPECT_EQ(sConstructed.load(), static_cast<int64_t>(generations * tripleCount));
    reportStats("LockedWeakRef", config, generations, totalOperations.load());
}

/// Scenario 10: A spins expired() then tryLock() on its WeakRef while C drops B's last strong reference unordered.
static void runWeakRefRace(const TortureConfig& config) {
    SCOPED_TRACE(describe(config));
    beginScenario();

    constexpr unsigned PAIR_SIZE = 2;
    const unsigned pairCount = std::max(1u, config.threadCount / PAIR_SIZE);
    std::vector<HandoffSlot> slots(pairCount);
    std::atomic<uint64_t> totalOperations{0};
    std::atomic<uint64_t> expiredRaces{0};

    const uint64_t generations = runGenerations(
        config, pairCount * PAIR_SIZE,
        [&](uint64_t /*generation*/, ThreadRandom& /*random*/) {
            for (HandoffSlot& slot : slots) {
                slot.prepare();
                slot.weak = slot.owner;
                slot.shared = std::move(slot.owner);
            }
        },
        [&](uint64_t /*generation*/, ThreadRandom& /*random*/) {
        },
        [&](unsigned workerIndex, ThreadRandom& random) {
            HandoffSlot& slot = slots[workerIndex / PAIR_SIZE];
            const unsigned role = workerIndex % PAIR_SIZE;
            uint64_t operations = 0;

            if (role == ROLE_WEAK_HOLDER) {
                const auto raceStart = std::chrono::steady_clock::now();
                bool seenExpired = false;

                while (!seenExpired) {
                    if (std::chrono::steady_clock::now() - raceStart >= PHASE_TIMEOUT) {
                        sViolations.timeout.fetch_add(1);
                        break;
                    }

                    const bool expiredSeen = slot.weak.expired();
                    random.maybeYield(4);

                    HandoffLock result = slot.weak.tryLock();
                    operations += 2;

                    if (result.status == HandoffLock::Status::Locked) {
                        if (expiredSeen) {
                            sViolations.resurrection.fetch_add(1);
                        }

                        if (!result.ref) {
                            sViolations.wrongStatus.fetch_add(1);
                        } else {
                            const bool liveOnLock = result.ref->isLive() && result.ref->refCount() != 0;

                            if (random.below(4) == 0) {
                                randomDelay(random);
                            }

                            if (!liveOnLock || !result.ref->isLive() || result.ref->refCount() == 0) {
                                sViolations.deadObject.fetch_add(1);
                                (void)result.ref.detach();
                            } else if (slot.destroyedOn.load(std::memory_order_acquire) != std::thread::id{}) {
                                sViolations.wrongDestroyer.fetch_add(1);
                                (void)result.ref.detach();
                            }
                        }
                    } else {
                        if (result.status == HandoffLock::Status::Expired) {
                            seenExpired = true;

                            if (!expiredSeen) {
                                expiredRaces.fetch_add(1);
                            }
                        } else {
                            sViolations.wrongStatus.fetch_add(1);
                        }

                        if (result.ref) {
                            sViolations.wrongStatus.fetch_add(1);
                            (void)result.ref.detach();
                        }
                    }
                }

                if (seenExpired) {
                    for (uint32_t probe = 0; probe < DEAD_PROBES; ++probe) {
                        checkWeakAfterDeath(slot.weak, random, operations);
                    }
                }
            }

            if (role == ROLE_SHARED_HOLDER) {
                randomDelay(random);
                slot.shared.reset();
                ++operations;
            }

            totalOperations.fetch_add(operations);
        },
        [&](uint64_t generation) {
            verifyHandoffs(slots, generation);
        });

    expectNoViolations();
    expectBalancedTallies();
    EXPECT_EQ(sConstructed.load(), static_cast<int64_t>(generations * pairCount));
    EXPECT_GT(expiredRaces.load(), 0u) << "expired() false then tryLock() Expired never happened: the race was not hit";
    reportStats("WeakRefRace", config, generations, totalOperations.load());
    std::printf("[RefCountTorture] %-24s expiredThenLockExpired=%llu (allowed race)\n", "WeakRefRace",
                static_cast<unsigned long long>(expiredRaces.load()));
}

}  // namespace RefCountTorture

using namespace RefCountTorture;

TEST(RefCountTorture, InlineModeStorm_CountReturnsToOne) {
    runInlineModeStorm(makeConfig(std::chrono::milliseconds(1000)));
}

TEST(RefCountTorture, MigrationRace_AllWeakRefsShareOneBlock) {
    TortureConfig config = makeConfig(std::chrono::milliseconds(1000));
    config.minimumGenerations = 200;
    runMigrationRace(config);
}

TEST(RefCountTorture, LockAgainstFinalRelease_NoLockSucceedsAfterDeath) {
    runLockAgainstFinalRelease(makeConfig(std::chrono::milliseconds(1000)));
}

TEST(RefCountTorture, NeverResurrects_AcquiresFailAtZero) {
    runNeverResurrects(makeConfig(std::chrono::milliseconds(1000)));
}

TEST(RefCountTorture, PayloadVisibility_LastReleaserSeesEveryWrite) {
    runPayloadVisibility(makeConfig(std::chrono::milliseconds(1000)));
}

TEST(RefCountTorture, MixedChaos_LedgersAddUpExactly) {
    runMixedChaos(makeConfig(std::chrono::milliseconds(1000)));
}

TEST(RefCountTorture, NonHeapObjects_WeakRefsReadDeadAndBlocksDoNotLeak) {
    runNonHeapObjects(makeConfig(std::chrono::milliseconds(1000)));
}

TEST(RefCountTorture, UnlockedWeakRef_FailsOnceTheLastSharedHolderDies) {
    runUnlockedWeakRef(makeConfig(std::chrono::milliseconds(1000)));
}

TEST(RefCountTorture, LockedWeakRef_KeepsTheObjectUntilItsLockDrops) {
    runLockedWeakRef(makeConfig(std::chrono::milliseconds(1000)));
}

TEST(RefCountTorture, WeakRefRace_StaleExpiredCheckNeverYieldsALockOnADeadObject) {
    runWeakRefRace(makeConfig(std::chrono::milliseconds(1000)));
}

TEST(RefCountTortureSoak, DISABLED_InlineModeStorm) {
    runInlineModeStorm(makeSoakConfig());
}

TEST(RefCountTortureSoak, DISABLED_MigrationRace) {
    runMigrationRace(makeSoakConfig());
}

TEST(RefCountTortureSoak, DISABLED_LockAgainstFinalRelease) {
    runLockAgainstFinalRelease(makeSoakConfig());
}

TEST(RefCountTortureSoak, DISABLED_NeverResurrects) {
    runNeverResurrects(makeSoakConfig());
}

TEST(RefCountTortureSoak, DISABLED_PayloadVisibility) {
    runPayloadVisibility(makeSoakConfig());
}

TEST(RefCountTortureSoak, DISABLED_MixedChaos) {
    runMixedChaos(makeSoakConfig());
}

TEST(RefCountTortureSoak, DISABLED_NonHeapObjects) {
    runNonHeapObjects(makeSoakConfig());
}

TEST(RefCountTortureSoak, DISABLED_UnlockedWeakRef) {
    runUnlockedWeakRef(makeSoakConfig());
}

TEST(RefCountTortureSoak, DISABLED_LockedWeakRef) {
    runLockedWeakRef(makeSoakConfig());
}

TEST(RefCountTortureSoak, DISABLED_WeakRefRace) {
    runWeakRefRace(makeSoakConfig());
}
