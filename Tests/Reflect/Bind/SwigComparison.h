#pragma once

#include "FixtureApi.h"
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace fixture {

enum class TestSmall : signed char { Low = -128, High = 127 };
enum class TestMedium : unsigned short { High = 65535 };

ENTROPY_FUNCTION()
int sumTestEnums(TestSmall first, TestMedium second);

enum class ComparisonMode {
    Low,
    High
};

enum class UnrelatedMode {
    Unused
};

ENTROPY_FUNCTION()
void invokeBoth(std::function<void()> first, std::function<void()> second);

class ENTROPY_CLASS()SwigComparison {
public:
    ENTROPY_FUNCTION()
    explicit SwigComparison(int initial);

    ENTROPY_FIELD()
    int value;

    ENTROPY_FUNCTION()
    int add(int amount) const;

    ENTROPY_FUNCTION()
    int add(double amount) const;

    ENTROPY_FUNCTION()
    int withDefault(int amount = 5) const;

    ENTROPY_FUNCTION()
    virtual int virtualValue() const;

    ENTROPY_FUNCTION()
    static SwigComparison* derived();

    ENTROPY_FUNCTION()
    int fail() const;

    ENTROPY_FUNCTION()
    void failVoid() const;

    ENTROPY_FUNCTION()
    ComparisonMode mode() const;

    ENTROPY_FUNCTION(nullable, "callback")
    bool scheduleCallback(std::function<void(bool)> callback, int accepted);

    ENTROPY_FUNCTION()
    void fireCallback();

    ENTROPY_FUNCTION()
    void fireCallbackThread();

    ENTROPY_FUNCTION()
    void fireCallbackJoined();

    ENTROPY_FUNCTION()
    void fireCallbackTwice();

    ENTROPY_FUNCTION()
    void scheduleTask(std::function<void()> callback);

    ENTROPY_FUNCTION()
    void fireTaskJoined();

    ENTROPY_FUNCTION()
    void acceptTwoTasks(std::function<void()> first, std::function<void()> second);

    ENTROPY_FUNCTION()
    void acceptMixedCallbacks(std::function<void(bool)> first, std::function<void()> second);

    int hidden() const;

private:
    std::function<void(bool)> _callback;
    std::function<void()> _task;
};

class LifetimeGroup;
class LifetimeGraph;

class ENTROPY_CLASS()LifetimeContract {
public:
    ENTROPY_FUNCTION()
    LifetimeContract();

    explicit LifetimeContract(LifetimeGroup* group);

    ENTROPY_FUNCTION()
    int use() const;

private:
    LifetimeGroup* _group = nullptr;
};

class ENTROPY_CLASS()LifetimeGroup {
public:
    ENTROPY_FUNCTION()
    LifetimeGroup();

    ENTROPY_FUNCTION(Retain)
    void retain() const noexcept;

    ENTROPY_FUNCTION(Release)
    void release() const noexcept;

    ENTROPY_FUNCTION()
    int references() const;

    ENTROPY_FUNCTION(lifetime, "return", "this")
    LifetimeContract createContract();

    ENTROPY_FUNCTION()
    static int liveGroups();

    virtual ~LifetimeGroup();

    int value = 42;

private:
    mutable int _references = 1;
};

class ENTROPY_CLASS()LifetimeNode {
public:
    ENTROPY_FUNCTION()
    LifetimeNode();

    explicit LifetimeNode(LifetimeGraph* graph);

    ENTROPY_FUNCTION()
    int use() const;

private:
    LifetimeGraph* _graph = nullptr;
};

class ENTROPY_CLASS()LifetimeGraph {
public:
    ENTROPY_FUNCTION(lifetime, "this", "group")
    explicit LifetimeGraph(LifetimeGroup* group);

    ENTROPY_FUNCTION()
    virtual ~LifetimeGraph();

    ENTROPY_FUNCTION()
    int use() const;

    ENTROPY_FUNCTION(lifetime, "this", "OWNER")
    void attach(LifetimeGroup* OWNER);

    ENTROPY_FUNCTION()
    int useAttached() const;

    ENTROPY_FUNCTION(lifetime, "this", "object")
    void keepObject(LifetimeGroup* object);

    ENTROPY_FUNCTION(lifetime, "this", "ref")
    void keepRef(LifetimeGroup* ref);

    ENTROPY_FUNCTION(lifetime, "this", "in")
    void keepIn(LifetimeGroup* in);

    ENTROPY_FUNCTION(lifetime, "this", "from")
    void keepFrom(LifetimeGroup* from);

    ENTROPY_FUNCTION()
    int useKept() const;

    ENTROPY_FUNCTION(lifetime, "this", "object")
    void peerObject(LifetimeGraph* object);

    ENTROPY_FUNCTION(lifetime, "this", "ref")
    void peerRef(LifetimeGraph* ref);

    ENTROPY_FUNCTION(lifetime, "this", "in")
    void peerIn(LifetimeGraph* in);

    ENTROPY_FUNCTION(lifetime, "this", "from")
    void peerFrom(LifetimeGraph* from);

    ENTROPY_FUNCTION()
    int usePeers() const;

    ENTROPY_FUNCTION(lifetime, "return", "this")
    LifetimeNode addNode();

    ENTROPY_FUNCTION(lifetime, "return", "this")
    LifetimeNode& nodeRef();

    ENTROPY_FUNCTION(lifetime, "return", "this")
    LifetimeNode* nodePtr();

    ENTROPY_FUNCTION(lifetime, "return", "this")
    std::span<unsigned char> bytes();

    ENTROPY_FUNCTION()
    static int liveGraphs();

private:
    LifetimeGroup* _group = nullptr;
    LifetimeGroup* _attached = nullptr;
    std::vector<LifetimeGroup*> _kept;
    std::vector<LifetimeGraph*> _peers;
    unsigned char _bytes[4] = {1, 2, 3, 4};
    LifetimeNode _node{this};
};

class ENTROPY_CLASS()LifetimeDerivedGraph : public LifetimeGraph {
public:
    ENTROPY_FUNCTION(lifetime, "this", "group")
    explicit LifetimeDerivedGraph(LifetimeGroup* group);

    ENTROPY_FUNCTION()
    ~LifetimeDerivedGraph() override;
};

class ENTROPY_CLASS()LifetimeInHolder {
public:
    ENTROPY_FUNCTION(lifetime, "this", "in")
    explicit LifetimeInHolder(LifetimeGroup* in);

    ENTROPY_FUNCTION()
    int use() const;

private:
    LifetimeGroup* _kept = nullptr;
};

class ENTROPY_CLASS()LifetimeFromHolder {
public:
    ENTROPY_FUNCTION(lifetime, "this", "from")
    explicit LifetimeFromHolder(LifetimeGraph* from);

    ENTROPY_FUNCTION()
    int use() const;

private:
    LifetimeGraph* _kept = nullptr;
};

class ENTROPY_CLASS()Foo {
public:
    ENTROPY_FUNCTION()
    Foo();
};

ENTROPY_FUNCTION()
int plainTake(Foo* foo);

ENTROPY_FUNCTION(nullable, "foo")
int nullableTake(Foo* foo);

ENTROPY_FUNCTION()
int constTake(const Foo* foo);

ENTROPY_FUNCTION()
int voidTake(void* data);

class ENTROPY_CLASS()Taker {
public:
    ENTROPY_FUNCTION()
    Taker();

    ENTROPY_FUNCTION()
    int take(Foo* foo);

    ENTROPY_FUNCTION(nullable, "second")
    int takeTwo(Foo* foo, Foo* second);
};

ENTROPY_FUNCTION()
int enteredCount();

struct ENTROPY_CLASS()Result {
    ENTROPY_FIELD()
    int code = 0;
};

class ENTROPY_CLASS()Listener {
public:
    ENTROPY_FUNCTION()
    Listener();

    ENTROPY_FUNCTION()
    virtual void fired() = 0;

    ENTROPY_FUNCTION()
    virtual int compute(int value) = 0;

    ENTROPY_FUNCTION()
    virtual Result make() = 0;

    ENTROPY_FUNCTION()
    virtual ~Listener();
};

ENTROPY_FUNCTION()
void fire(Listener* listener);

ENTROPY_FUNCTION()
int fireCompute(Listener* listener, int value);

ENTROPY_FUNCTION()
int fireMake(Listener* listener);

ENTROPY_FUNCTION()
int nativeReturnedCount();

int& operationStateCounter();

struct ENTROPY_CLASS()LifetimeItem {
    ENTROPY_FIELD()
    int code = 7;
};

struct ENTROPY_CLASS()LifetimeFailure {
    ENTROPY_FIELD()
    int code = 3;
};

template <class T, class Error>
class ENTROPY_CLASS()LifetimeOperation {
public:
    explicit LifetimeOperation(T value) : _state(std::make_shared<State>()) {
        _state->value = value;
    }

    ENTROPY_FUNCTION(lifetime, "return", "this")
    const T& value() const& {
        return _state->value;
    }

    ENTROPY_FUNCTION(lifetime, "return", "this")
    const Error& error() const& {
        return _state->error;
    }

private:
    struct State {
        State() {
            ++operationStateCounter();
        }

        ~State() {
            --operationStateCounter();
        }

        T value{};
        Error error{};
    };

    std::shared_ptr<State> _state;
};

using LifetimeItemOperation ENTROPY_CLASS() =LifetimeOperation<LifetimeItem, LifetimeFailure>;
using LifetimeCountOperation ENTROPY_CLASS() =LifetimeOperation<std::uint64_t, LifetimeFailure>;

ENTROPY_FUNCTION()
LifetimeItemOperation makeLifetimeItemOperation();

ENTROPY_FUNCTION()
LifetimeCountOperation makeLifetimeCountOperation();

ENTROPY_FUNCTION()
int liveOperationStates();

struct ENTROPY_CLASS()OwnedInner {
    ENTROPY_FIELD()
    int value = 7;
};

struct ENTROPY_CLASS()OwnedFixed {
    ENTROPY_FUNCTION()
    OwnedFixed();

    ENTROPY_FUNCTION()
    int read() const;

    const int value = 3;
};

class ENTROPY_CLASS()OwnedOuter {
public:
    ENTROPY_FUNCTION()
    OwnedOuter();

    ENTROPY_FUNCTION()
    ~OwnedOuter();

    ENTROPY_FIELD()
    OwnedInner inner;

    ENTROPY_FIELD()
    std::vector<int> items;

    ENTROPY_FIELD()
    std::string name;

    ENTROPY_FIELD()
    OwnedFixed pinned;

    ENTROPY_FUNCTION()
    static int liveOuters();
};

class ENTROPY_CLASS()OwnedStore {
public:
    ENTROPY_FUNCTION()
    OwnedStore();

    ENTROPY_FUNCTION()
    ~OwnedStore();

    ENTROPY_FUNCTION(lifetime, "return", "this")
    const OwnedInner& item() const;

    ENTROPY_FUNCTION(lifetime, "return", "this")
    const std::vector<int>& values() const;

    ENTROPY_FUNCTION()
    int itemValue() const;

    ENTROPY_FUNCTION()
    static int liveStores();

private:
    OwnedInner _item;
    std::vector<int> _values{1, 2, 3};
};

class ENTROPY_CLASS()OwnedCounted {
public:
    ENTROPY_FUNCTION()
    OwnedCounted();

    ENTROPY_FUNCTION(Retain)
    void addRef() const noexcept;

    ENTROPY_FUNCTION(Release)
    void dropRef() const noexcept;

    ENTROPY_FUNCTION()
    int value() const;

    ENTROPY_FUNCTION()
    int references() const;

    ENTROPY_FUNCTION()
    static int live();

    virtual ~OwnedCounted();

private:
    mutable int _references = 1;
};

class ENTROPY_CLASS()OwnedHolder {
public:
    ENTROPY_FUNCTION()
    OwnedHolder();

    ENTROPY_FUNCTION()
    ~OwnedHolder();

    ENTROPY_FUNCTION(lifetime, "return", "this")
    OwnedCounted* get() const;

    ENTROPY_FUNCTION(lifetime, "return", "this")
    OwnedCounted& refer() const;

private:
    OwnedCounted* _counted = nullptr;
};

template <class T>
class ENTROPY_CLASS()OwnedBox {
public:
    explicit OwnedBox(T* pointer) : _pointer(pointer) {}

    OwnedBox(const OwnedBox& other) : _pointer(other._pointer) {
        _pointer->addRef();
    }

    OwnedBox& operator=(const OwnedBox&) = delete;

    ~OwnedBox() {
        _pointer->dropRef();
    }

    ENTROPY_FUNCTION(lifetime, "return", "this")
    T* get() const {
        return _pointer;
    }

private:
    T* _pointer;
};

using OwnedCountedBox ENTROPY_CLASS() =OwnedBox<OwnedCounted>;

ENTROPY_FUNCTION()
OwnedCountedBox makeOwnedCountedBox();

class CountedBase {
public:
    CountedBase(const CountedBase&) = delete;
    CountedBase& operator=(const CountedBase&) = delete;

    ENTROPY_FUNCTION(Retain)
    void addRef() const noexcept;

    ENTROPY_FUNCTION(Release)
    void dropRef() const noexcept;

protected:
    CountedBase() noexcept = default;
    virtual ~CountedBase();

private:
    mutable int _references = 1;
};

template <typename T>
class ENTROPY_CLASS()CountedPtr {
public:
    CountedPtr() noexcept = default;

    ENTROPY_FUNCTION(Adopt)
    explicit CountedPtr(T* pointer) noexcept : _pointer(pointer) {}

    CountedPtr(const CountedPtr& other) noexcept : _pointer(other._pointer) {
        if (_pointer != nullptr) {
            _pointer->addRef();
        }
    }

    CountedPtr& operator=(const CountedPtr& other) noexcept {
        if (other._pointer != nullptr) {
            other._pointer->addRef();
        }

        if (_pointer != nullptr) {
            _pointer->dropRef();
        }

        _pointer = other._pointer;
        return *this;
    }

    ~CountedPtr() {
        if (_pointer != nullptr) {
            _pointer->dropRef();
        }
    }

    T* get() const noexcept {
        return _pointer;
    }

private:
    T* _pointer = nullptr;
};

class ENTROPY_CLASS()HostListener : public CountedBase {
public:
    ENTROPY_FUNCTION()
    HostListener();

    ENTROPY_FUNCTION()
    virtual int fired() = 0;

    ~HostListener() override;
};

using HostListenerRef ENTROPY_CLASS() =CountedPtr<HostListener>;

class ENTROPY_CLASS()HostRegistry {
public:
    ENTROPY_FUNCTION()
    HostRegistry();

    ENTROPY_FUNCTION(lifetime, "this", "listener")
    ENTROPY_FUNCTION(lifetime_store, "stored", "replace", "listener")
    void add(CountedPtr<HostListener> listener);

    ENTROPY_FUNCTION()
    int fire() const;

    ENTROPY_FUNCTION(lifetime_release, "stored")
    void clear();

    ENTROPY_FUNCTION()
    static int liveListeners();

private:
    CountedPtr<HostListener> _stored;
};

class ENTROPY_CLASS()LifetimeBase {
public:
    ENTROPY_FUNCTION()
    LifetimeBase();

    ENTROPY_FUNCTION(lifetime, "this", "group")
    virtual void keep(LifetimeGroup* group);

    ENTROPY_FUNCTION()
    int useKept() const;

    ENTROPY_FUNCTION()
    virtual ~LifetimeBase();

protected:
    LifetimeGroup* _kept = nullptr;
};

class ENTROPY_CLASS()LifetimeDerived : public LifetimeBase {
public:
    ENTROPY_FUNCTION()
    LifetimeDerived();

    ENTROPY_FUNCTION()
    void keep(LifetimeGroup* other) override;
};

struct ENTROPY_CLASS()CopyBomb {
    ENTROPY_FIELD()
    int code = 7;

    ENTROPY_FUNCTION()
    CopyBomb() = default;

    CopyBomb(const CopyBomb& other);
    CopyBomb& operator=(const CopyBomb& other);
};

ENTROPY_FUNCTION()
void armCopyBomb(bool copy, bool assign);

ENTROPY_FUNCTION()
CopyBomb makeCopyBomb();

ENTROPY_FUNCTION()
int takeCopyBomb(CopyBomb value);

ENTROPY_FUNCTION()
void storeShutdownCallback(std::function<void(bool)> callback);

class ENTROPY_CLASS()Session {
public:
    ENTROPY_FUNCTION()
    Session();

    ENTROPY_FUNCTION()
    int value() const;

    int stored = 17;
};

ENTROPY_FUNCTION()
std::shared_ptr<Session> openSession();

ENTROPY_FUNCTION()
int aTouch(Session*);

ENTROPY_FUNCTION()
int bTouch(Session* session);

enum class Color : int {
    Red = 1,
    Green = 2
};

struct ENTROPY_CLASS()Inner {
    ENTROPY_FIELD()
    int x = 0;
};

struct ENTROPY_CLASS()ArrayHolder {
    ENTROPY_FUNCTION()
    ArrayHolder();

    ~ArrayHolder();

    ENTROPY_FIELD()
    Inner inners[2];

    ENTROPY_FIELD()
    int values[4];

    ENTROPY_FIELD()
    Color colors[2];

    ENTROPY_FIELD()
    const int fixed[2] = {5, 6};
};

ENTROPY_FUNCTION()
int liveArrayHolders();

class ENTROPY_CLASS()IAbstract {
public:
    virtual ~IAbstract() = default;

    ENTROPY_FUNCTION()
    virtual int ping() const = 0;
};

template <typename T>
class ENTROPY_CLASS()Op {
public:
    ENTROPY_FUNCTION()
    const T& value() const {
        return _value;
    }

    ENTROPY_FUNCTION()
    int status() const {
        return 7;
    }

    T _value{};
};

using StreamOp ENTROPY_CLASS() =Op<std::shared_ptr<IAbstract>>;

using IntOp ENTROPY_CLASS() =Op<int>;

ENTROPY_FUNCTION()
StreamOp makeStreamOp();

ENTROPY_FUNCTION()
IntOp makeIntOp();

template <typename Derived>
struct Counted {
    int count() const {
        return 1;
    }
};

struct ENTROPY_CLASS()Widget : Counted<Widget> {
    ENTROPY_FIELD()
    int x = 3;

    ENTROPY_FIELD()
    int widget = 9;
};

ENTROPY_FUNCTION()
int readReference(const Inner& inner);

ENTROPY_FUNCTION()
int takeInner(Inner inner);

ENTROPY_FUNCTION()
int cstrLen(const char* text);

ENTROPY_FUNCTION(nullable, "text")
int cstrLenNullable(const char* text);

inline constexpr int kFactor = 4;

struct ENTROPY_CLASS()Item {
    ENTROPY_FIELD()
    int x = 0;
};

struct ENTROPY_CLASS()Bag {
    ENTROPY_FIELD()
    std::vector<Item> params;

    ENTROPY_FIELD()
    Item event;

    ENTROPY_FIELD()
    std::vector<int> from;

    ENTROPY_FIELD()
    int lock = 2;

    ENTROPY_FUNCTION()
    int property() const;

    ENTROPY_FIELD()
    int id = 9;
};

ENTROPY_FUNCTION()
int lock(int value);

ENTROPY_FUNCTION()
int property(int value);

struct ENTROPY_CLASS()event {
    ENTROPY_FUNCTION()
    event();

    ENTROPY_FIELD()
    int code = 4;
};

enum class checked : int {
    yes = 1
};

ENTROPY_FUNCTION()
int useChecked(checked value);

struct ENTROPY_CLASS()Box {
    ENTROPY_FUNCTION()
    Box();

    ENTROPY_FUNCTION()
    int size();

    ENTROPY_FUNCTION()
    int size() const;

    int n = 5;
};

ENTROPY_FUNCTION()
int take(Item* item);

ENTROPY_FUNCTION()
int take(Item& item);

ENTROPY_FUNCTION()
int withDefault(int count = 3, const std::string& label = "x");

ENTROPY_FUNCTION()
int scaled(int value, int factor = kFactor);

ENTROPY_FUNCTION()
std::optional<std::uint8_t> echoOptionalByte(std::optional<std::uint8_t> value);

ENTROPY_FUNCTION()
int measureOptional(const std::optional<std::string>& value);

ENTROPY_FUNCTION()
int measureOptional(int value);

ENTROPY_FUNCTION()
int sumSamples(std::span<const std::uint16_t> values);

ENTROPY_FUNCTION()
int sumSamples(int value);

using TimePoint = std::chrono::system_clock::time_point;

struct ENTROPY_CLASS()Stamp {
    ENTROPY_FIELD()
    std::optional<TimePoint> modified;

    ENTROPY_FIELD()
    std::optional<std::chrono::steady_clock::time_point> nextDue;

    ENTROPY_FIELD()
    TimePoint created;
};

ENTROPY_FUNCTION()
Stamp makeStamp();

ENTROPY_FUNCTION()
long long secondsOf(TimePoint value);

ENTROPY_FUNCTION()
TimePoint epochPlus(long long seconds);

ENTROPY_FUNCTION()
std::chrono::steady_clock::time_point steadyNow();

ENTROPY_FUNCTION()
TimePoint earliestTime();

ENTROPY_FUNCTION()
TimePoint latestTime();

}
