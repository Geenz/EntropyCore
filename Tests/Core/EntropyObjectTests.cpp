#include <EntropyCore.h>
#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <string_view>
#include <vector>

using namespace EntropyEngine::Core;
using namespace EntropyEngine::Core::Concurrency;

static_assert(sizeof(EntropyObject) == 32, "EntropyObject is the vptr, the count word and the handle stamp");

namespace EntropyObjectTestTypes {

/// Number of BaseObject instances currently alive.
static std::atomic<int> sLiveObjects{0};

class BaseObject : public EntropyObject {
    ENTROPY_CLASS_BODY(BaseObject)
public:
    BaseObject() {
        sLiveObjects.fetch_add(1);
    }

    ~BaseObject() override {
        sLiveObjects.fetch_sub(1);
    }
};

class DerivedObject : public BaseObject {
    ENTROPY_CLASS_BODY(DerivedObject)
};

class UnrelatedObject : public EntropyObject {
    ENTROPY_CLASS_BODY(UnrelatedObject)
};

/// What a DyingProbeObject saw from inside its own destructor, where the count is already 0.
struct DyingProbeResult {
    uint32_t countAtStart = 0xFFFFFFFFu;
    bool tryRetainSucceeded = false;
    uint32_t countAfterProbe = 0xFFFFFFFFu;
    bool probed = false;
};

enum class DyingProbeKind {
    TryRetain,
    ReleaseAtZero
};

/// Member calls during destruction are defined behavior, so this is how a test reaches an object at count 0.
class DyingProbeObject : public EntropyObject {
    ENTROPY_CLASS_BODY(DyingProbeObject)
public:
    DyingProbeObject(DyingProbeKind kind, DyingProbeResult* result) : _kind(kind), _result(result) {}

    ~DyingProbeObject() override {
        _result->countAtStart = refCount();

        if (_kind == DyingProbeKind::TryRetain) {
            _result->tryRetainSucceeded = tryRetain();
        }

        if (_kind == DyingProbeKind::ReleaseAtZero) {
            release();
        }

        _result->countAfterProbe = refCount();
        _result->probed = true;
    }

private:
    DyingProbeKind _kind;
    DyingProbeResult* _result;
};

/// Single inheritance, so the allocated pointer and the EntropyObject pointer coincide.
class PlainHookObject : public EntropyObject {
    ENTROPY_CLASS_BODY(PlainHookObject)
};

/// The EntropyObject subobject sits at a nonzero offset inside the allocation.
class VirtualBaseHookObject : public virtual EntropyObject {
public:
    int payload = 7;

    const char* className() const noexcept override {
        return "VirtualBaseHookObject";
    }
};

static const char* sTrackedClassName = "";
static std::vector<void*> sAllocatedPointers;
static std::vector<void*> sFreedPointers;

/// Records the pointer of every tracked allocation.
static void recordAlloc(void* ptr, size_t /*size*/, const char* className) {
    if (std::string_view(className) == sTrackedClassName) {
        sAllocatedPointers.push_back(ptr);
    }
}

/// Records the pointer of every tracked free.
static void recordFree(void* ptr, const char* className) {
    if (std::string_view(className) == sTrackedClassName) {
        sFreedPointers.push_back(ptr);
    }
}

/// Installs recording memory hooks for one test and restores the previous hooks on scope exit.
class ScopedMemoryHooks {
public:
    explicit ScopedMemoryHooks(const char* trackedClassName)
        : _previousAlloc(EntropyObjectMemoryHooks::onAlloc), _previousFree(EntropyObjectMemoryHooks::onFree) {
        sTrackedClassName = trackedClassName;
        sAllocatedPointers.clear();
        sFreedPointers.clear();
        EntropyObjectMemoryHooks::onAlloc = &recordAlloc;
        EntropyObjectMemoryHooks::onFree = &recordFree;
    }

    ~ScopedMemoryHooks() {
        EntropyObjectMemoryHooks::onAlloc = _previousAlloc;
        EntropyObjectMemoryHooks::onFree = _previousFree;
        sTrackedClassName = "";
    }

    ScopedMemoryHooks(const ScopedMemoryHooks&) = delete;
    ScopedMemoryHooks& operator=(const ScopedMemoryHooks&) = delete;

private:
    EntropyObjectMemoryHooks::AllocCallback _previousAlloc;
    EntropyObjectMemoryHooks::FreeCallback _previousFree;
};

}  // namespace EntropyObjectTestTypes

using namespace EntropyObjectTestTypes;

TEST(EntropyObject, SmokeBuildsAndRuns) {
    SUCCEED();
}

TEST(EntropyObject, RetainRelease_RawCallsBalance) {
    const int baseline = sLiveObjects.load();
    auto object = makeRef<BaseObject>();
    BaseObject* raw = object.get();
    EXPECT_EQ(raw->refCount(), 1u);

    raw->retain();
    EXPECT_EQ(raw->refCount(), 2u);

    ASSERT_TRUE(raw->tryRetain());
    EXPECT_EQ(raw->refCount(), 3u);

    raw->release();
    raw->release();
    EXPECT_EQ(raw->refCount(), 1u);

    object.reset();
    EXPECT_EQ(sLiveObjects.load(), baseline);
}

TEST(EntropyObject, RefObject_CopyMoveAndAdoptBalance) {
    const int baseline = sLiveObjects.load();
    auto first = makeRef<BaseObject>();
    BaseObject* raw = first.get();

    RefObject<BaseObject> copied = first;
    EXPECT_EQ(raw->refCount(), 2u);

    RefObject<BaseObject> moved = std::move(copied);
    EXPECT_EQ(copied.get(), nullptr);
    EXPECT_EQ(raw->refCount(), 2u);

    RefObject<BaseObject> copyAssigned;
    copyAssigned = first;
    EXPECT_EQ(raw->refCount(), 3u);

    RefObject<BaseObject> moveAssigned;
    moveAssigned = std::move(moved);
    EXPECT_EQ(moved.get(), nullptr);
    EXPECT_EQ(raw->refCount(), 3u);

    RefObject<BaseObject> retained(retain, raw);
    EXPECT_EQ(raw->refCount(), 4u);

    BaseObject* detached = retained.detach();
    EXPECT_EQ(detached, raw);
    EXPECT_EQ(raw->refCount(), 4u);

    RefObject<BaseObject> adopted(adopt, detached);
    EXPECT_EQ(raw->refCount(), 4u);

    adopted.reset();
    EXPECT_EQ(raw->refCount(), 3u);

    moveAssigned.reset();
    copyAssigned.reset();
    EXPECT_EQ(raw->refCount(), 1u);

    first.reset();
    EXPECT_EQ(sLiveObjects.load(), baseline);
}

TEST(EntropyObject, RefObject_ConvertingConstructorsBalance) {
    const int baseline = sLiveObjects.load();
    auto derived = makeRef<DerivedObject>();
    DerivedObject* raw = derived.get();

    RefObject<BaseObject> baseCopy = derived;
    EXPECT_EQ(baseCopy.get(), static_cast<BaseObject*>(raw));
    EXPECT_EQ(raw->refCount(), 2u);

    RefObject<EntropyObject> rootCopy = derived;
    EXPECT_EQ(raw->refCount(), 3u);

    RefObject<BaseObject> baseMoved = std::move(baseCopy);
    EXPECT_EQ(baseCopy.get(), nullptr);
    EXPECT_EQ(raw->refCount(), 3u);

    RefObject<EntropyObject> rootMoved = std::move(baseMoved);
    EXPECT_EQ(baseMoved.get(), nullptr);
    EXPECT_EQ(raw->refCount(), 3u);

    rootMoved.reset();
    rootCopy.reset();
    EXPECT_EQ(raw->refCount(), 1u);

    derived.reset();
    EXPECT_EQ(sLiveObjects.load(), baseline);
}

TEST(EntropyObject, RefObject_ConvertingCopyAssignBalance) {
    const int baseline = sLiveObjects.load();
    auto derived = makeRef<DerivedObject>();
    DerivedObject* raw = derived.get();

    RefObject<BaseObject> target;
    target = derived;
    EXPECT_EQ(raw->refCount(), 2u);

    target = derived;
    EXPECT_EQ(raw->refCount(), 2u) << "assigning the same object again must not change the count";

    auto other = makeRef<DerivedObject>();
    target = other;
    EXPECT_EQ(raw->refCount(), 1u);
    EXPECT_EQ(other->refCount(), 2u);

    target.reset();
    other.reset();
    derived.reset();
    EXPECT_EQ(sLiveObjects.load(), baseline);
}

TEST(EntropyObject, RefObject_ConvertingMoveAssignOfDifferentObjectBalance) {
    const int baseline = sLiveObjects.load();
    auto derived = makeRef<DerivedObject>();
    DerivedObject* raw = derived.get();
    RefObject<BaseObject> target = makeRef<BaseObject>();
    ASSERT_EQ(sLiveObjects.load(), baseline + 2);

    target = std::move(derived);
    EXPECT_EQ(derived.get(), nullptr);
    EXPECT_EQ(target.get(), static_cast<BaseObject*>(raw));
    EXPECT_EQ(raw->refCount(), 1u);
    EXPECT_EQ(sLiveObjects.load(), baseline + 1) << "the previous target must be released";

    target.reset();
    EXPECT_EQ(sLiveObjects.load(), baseline);
}

TEST(EntropyObject, RefObject_ConvertingMoveAssignOfSameObjectDropsOneReference) {
    auto derived = makeRef<DerivedObject>();
    DerivedObject* raw = derived.get();
    RefObject<BaseObject> target = derived;
    ASSERT_EQ(raw->refCount(), 2u);

    target = std::move(derived);
    EXPECT_EQ(derived.get(), nullptr);
    EXPECT_EQ(target.get(), static_cast<BaseObject*>(raw));

    const uint32_t countAfterAssign = raw->refCount();
    EXPECT_EQ(countAfterAssign, 1u) << "two references went in and one holder remains, so the count must be 1";

    target.reset();

    for (uint32_t leaked = 1; leaked < countAfterAssign; ++leaked) {
        raw->release();
    }
}

TEST(EntropyObject, RefObject_StaticAndDynamicCastBalance) {
    const int baseline = sLiveObjects.load();
    auto derived = makeRef<DerivedObject>();
    DerivedObject* raw = derived.get();
    RefObject<BaseObject> base = derived;
    ASSERT_EQ(raw->refCount(), 2u);

    RefObject<DerivedObject> staticCast = ref_static_cast<DerivedObject>(base);
    EXPECT_EQ(staticCast.get(), raw);
    EXPECT_EQ(raw->refCount(), 3u);

    RefObject<DerivedObject> dynamicCast = ref_dynamic_cast<DerivedObject>(base);
    EXPECT_EQ(dynamicCast.get(), raw);
    EXPECT_EQ(raw->refCount(), 4u);

    RefObject<UnrelatedObject> failedCast = ref_dynamic_cast<UnrelatedObject>(base);
    EXPECT_EQ(failedCast.get(), nullptr);
    EXPECT_EQ(raw->refCount(), 4u) << "a failed cast must not retain";

    staticCast.reset();
    dynamicCast.reset();
    base.reset();
    EXPECT_EQ(raw->refCount(), 1u);

    derived.reset();
    EXPECT_EQ(sLiveObjects.load(), baseline);
}

TEST(EntropyObject, TryRetain_ReturnsFalseAtZero) {
    DyingProbeResult result;
    {
        auto object = makeRef<DyingProbeObject>(DyingProbeKind::TryRetain, &result);
    }

    ASSERT_TRUE(result.probed);
    EXPECT_EQ(result.countAtStart, 0u);
    EXPECT_FALSE(result.tryRetainSucceeded);
    EXPECT_EQ(result.countAfterProbe, 0u) << "tryRetain at zero must not move the count";
}

TEST(EntropyObject, Release_AtZeroDoesNotWrap) {
#ifdef EntropyDebug
    if (!safeGetEnv("ENTROPY_TEST_RELEASE_AT_ZERO")) {
        GTEST_SKIP() << "debug builds assert on release at zero; set ENTROPY_TEST_RELEASE_AT_ZERO=1 to run it";
    }
#endif

    DyingProbeResult result;
    {
        auto object = makeRef<DyingProbeObject>(DyingProbeKind::ReleaseAtZero, &result);
    }

    ASSERT_TRUE(result.probed);
    EXPECT_EQ(result.countAtStart, 0u);
    EXPECT_EQ(result.countAfterProbe, 0u) << "release at zero wrapped the count to " << result.countAfterProbe;
}

TEST(EntropyObject, MemoryHooks_PlainTypeSeesSamePointerOnAllocAndFree) {
    ScopedMemoryHooks hooks("PlainHookObject");
    {
        auto object = makeRef<PlainHookObject>();
    }

    ASSERT_EQ(sAllocatedPointers.size(), 1u);
    ASSERT_EQ(sFreedPointers.size(), 1u);
    EXPECT_EQ(sAllocatedPointers[0], sFreedPointers[0]);
}

TEST(EntropyObject, MemoryHooks_VirtualBaseTypeSeesSamePointerOnAllocAndFree) {
    ScopedMemoryHooks hooks("VirtualBaseHookObject");
    {
        auto object = makeRef<VirtualBaseHookObject>();
    }

    ASSERT_EQ(sAllocatedPointers.size(), 1u);
    ASSERT_EQ(sFreedPointers.size(), 1u);
    EXPECT_EQ(sAllocatedPointers[0], sFreedPointers[0])
        << "onAlloc got " << sAllocatedPointers[0] << " but onFree got " << sFreedPointers[0];
}

TEST(EntropyObject, MemoryHooks_AreRestoredAfterAHookTest) {
    {
        ScopedMemoryHooks hooks("PlainHookObject");
        EXPECT_EQ(EntropyObjectMemoryHooks::onAlloc, &recordAlloc);
    }

    EXPECT_NE(EntropyObjectMemoryHooks::onAlloc, &recordAlloc);
    EXPECT_NE(EntropyObjectMemoryHooks::onFree, &recordFree);
}

TEST(EntropyObject, WorkContractHandle_CopyAndMoveKeepTheirOwnReferenceCount) {
    WorkContractGroup group(8, "EntropyObjectHandleTest");
    WorkContractHandle original = group.createContract([]() {});
    ASSERT_TRUE(original.hasHandle());
    ASSERT_EQ(original.refCount(), 1u);

    WorkContractHandle copied(original);
    EXPECT_EQ(copied.refCount(), 1u);
    EXPECT_EQ(original.refCount(), 1u);
    EXPECT_EQ(copied.handleOwner(), original.handleOwner());
    EXPECT_EQ(copied.handleId(), original.handleId());

    WorkContractHandle copyAssigned;
    EXPECT_EQ(copyAssigned.refCount(), 1u);
    copyAssigned = original;
    EXPECT_EQ(copyAssigned.refCount(), 1u);
    EXPECT_EQ(original.refCount(), 1u);
    EXPECT_EQ(copyAssigned.handleId(), original.handleId());

    WorkContractHandle moved(std::move(copied));
    EXPECT_EQ(moved.refCount(), 1u);
    EXPECT_EQ(moved.handleOwner(), original.handleOwner());
    EXPECT_EQ(moved.handleId(), original.handleId());

    WorkContractHandle moveAssigned;
    moveAssigned = std::move(copyAssigned);
    EXPECT_EQ(moveAssigned.refCount(), 1u);
    EXPECT_EQ(moveAssigned.handleId(), original.handleId());

    EXPECT_TRUE(original.valid());
    original.release();
    EXPECT_FALSE(moved.valid());
}
