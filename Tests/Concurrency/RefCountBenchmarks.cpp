/**
 * @file RefCountBenchmarks.cpp
 * @brief Throughput benchmarks for EntropyObject retain/release, RefObject copies and WeakRef::lock()
 *
 * Disabled by default; they only print timings. Run with:
 *   EntropyCoreTests --gtest_also_run_disabled_tests --gtest_filter='RefCountBenchmark.*'
 * Timings are only comparable between runs of the same build configuration.
 */

#include <EntropyCore.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <latch>
#include <thread>
#include <vector>

using namespace EntropyEngine::Core;

namespace RefCountBenchmarkTypes {

using Clock = std::chrono::steady_clock;

constexpr int RUNS = 5;
constexpr unsigned CONTENDED_THREADS = 8;
constexpr uint64_t RETAIN_RELEASE_PAIRS = 4000000;
constexpr uint64_t COPY_PAIRS = 3000000;
constexpr uint64_t LOCK_PAIRS = 1500000;

class BenchmarkObject : public EntropyObject {
    ENTROPY_CLASS_BODY(BenchmarkObject)
};

/// Names whether the debug definition is on, since timings from different configurations are not comparable.
static const char* debugDefinitionName() {
#ifdef EntropyDebug
    return "EntropyDebug=on";
#else
    return "EntropyDebug=off";
#endif
}

/// Runs body(threadIndex) on threadCount threads released together; returns the wall time until all finish.
template <typename Body>
static Clock::duration runOnce(unsigned threadCount, Body&& body) {
    std::latch readyLatch(threadCount);
    std::latch startLatch(1);

    std::vector<std::thread> threads;
    threads.reserve(threadCount);

    for (unsigned threadIndex = 0; threadIndex < threadCount; ++threadIndex) {
        threads.emplace_back([&, threadIndex]() {
            readyLatch.count_down();
            startLatch.wait();
            body(threadIndex);
        });
    }

    readyLatch.wait();
    const auto begin = Clock::now();
    startLatch.count_down();

    for (auto& thread : threads) {
        thread.join();
    }

    return Clock::now() - begin;
}

/// Times RUNS runs of body and prints the median, minimum and maximum.
template <typename Body>
static void benchmark(const char* name, unsigned threadCount, uint64_t pairsPerThread, Body&& body) {
    std::vector<double> milliseconds;

    for (int run = 0; run < RUNS; ++run) {
        milliseconds.push_back(std::chrono::duration<double, std::milli>(runOnce(threadCount, body)).count());
    }

    std::sort(milliseconds.begin(), milliseconds.end());

    const double median = milliseconds[milliseconds.size() / 2];
    const double nanosecondsPerPair = median * 1.0e6 / static_cast<double>(pairsPerThread);
    const double millionPairsPerSecond =
        static_cast<double>(pairsPerThread) * static_cast<double>(threadCount) / (median * 1.0e3);

    std::printf(
        "[RefCountBenchmark] %-28s threads=%u pairs/thread=%llu  median=%.2f ms  min=%.2f ms  max=%.2f ms  "
        "ns/pair/thread=%.2f  Mpairs/s=%.2f  %s\n",
        name, threadCount, static_cast<unsigned long long>(pairsPerThread), median, milliseconds.front(),
        milliseconds.back(), nanosecondsPerPair, millionPairsPerSecond, debugDefinitionName());
}

/// retain() then release() on one shared object; the owner's reference keeps it alive.
static void benchmarkRetainRelease(const char* name, unsigned threadCount, uint64_t pairsPerThread) {
    auto object = makeRef<BenchmarkObject>();
    BenchmarkObject* raw = object.get();

    benchmark(name, threadCount, pairsPerThread, [&](unsigned /*threadIndex*/) {
        for (uint64_t pair = 0; pair < pairsPerThread; ++pair) {
            raw->retain();
            raw->release();
        }
    });
}

/// Copy-constructs and destroys a RefObject of one shared object (tryRetain, then release).
static void benchmarkRefObjectCopy(const char* name, unsigned threadCount, uint64_t pairsPerThread) {
    auto object = makeRef<BenchmarkObject>();

    benchmark(name, threadCount, pairsPerThread, [&](unsigned /*threadIndex*/) {
        const BenchmarkObject* volatile sink = nullptr;

        for (uint64_t pair = 0; pair < pairsPerThread; ++pair) {
            RefObject<BenchmarkObject> copy = object;
            sink = copy.get();
        }
    });
}

/// lock() on a per-thread WeakRef copy of one shared object, then drops the locked reference.
static void benchmarkWeakLock(const char* name, unsigned threadCount, uint64_t pairsPerThread) {
    auto object = makeRef<BenchmarkObject>();
    WeakRef<BenchmarkObject> weak(object);

    benchmark(name, threadCount, pairsPerThread, [&](unsigned /*threadIndex*/) {
        WeakRef<BenchmarkObject> local = weak;
        const BenchmarkObject* volatile sink = nullptr;

        for (uint64_t pair = 0; pair < pairsPerThread; ++pair) {
            RefObject<BenchmarkObject> locked = local.lock();
            sink = locked.get();
        }
    });
}

}  // namespace RefCountBenchmarkTypes

using namespace RefCountBenchmarkTypes;

TEST(RefCountBenchmark, DISABLED_RetainReleaseUncontended) {
    benchmarkRetainRelease("retain/release uncontended", 1, RETAIN_RELEASE_PAIRS);
}

TEST(RefCountBenchmark, DISABLED_RetainReleaseEightThreads) {
    benchmarkRetainRelease("retain/release 8 threads", CONTENDED_THREADS, RETAIN_RELEASE_PAIRS / 2);
}

TEST(RefCountBenchmark, DISABLED_RefObjectCopyUncontended) {
    benchmarkRefObjectCopy("RefObject copy uncontended", 1, COPY_PAIRS);
}

TEST(RefCountBenchmark, DISABLED_RefObjectCopyEightThreads) {
    benchmarkRefObjectCopy("RefObject copy 8 threads", CONTENDED_THREADS, COPY_PAIRS / CONTENDED_THREADS);
}

TEST(RefCountBenchmark, DISABLED_WeakLockUncontended) {
    benchmarkWeakLock("WeakRef::lock uncontended", 1, LOCK_PAIRS);
}

TEST(RefCountBenchmark, DISABLED_WeakLockEightThreads) {
    benchmarkWeakLock("WeakRef::lock 8 threads", CONTENDED_THREADS, LOCK_PAIRS / 2);
}
