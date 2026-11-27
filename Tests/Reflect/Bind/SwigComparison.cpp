#include "SwigComparison.h"

#include <cstring>
#include <set>
#include <stdexcept>
#include <thread>
#include <utility>

namespace fixture {

void invokeBoth(std::function<void()> first, std::function<void()> second) {
    first();
    second();
}

int sumTestEnums(TestSmall first, TestMedium second) {
    return static_cast<int>(first) + static_cast<int>(second);
}

SwigComparison::SwigComparison(int initial) : value(initial) {
    if (initial < 0) {
        throw std::runtime_error("fixture constructor failure");
    }
}

int SwigComparison::add(int amount) const {
    return value + amount;
}

int SwigComparison::add(double amount) const {
    return value + static_cast<int>(amount) + 100;
}

int SwigComparison::withDefault(int amount) const {
    return value + amount;
}

int SwigComparison::virtualValue() const {
    return 41;
}

SwigComparison* SwigComparison::derived() {
    class Derived final : public SwigComparison {
    public:
        Derived() : SwigComparison(0) {}
        int virtualValue() const override { return 42; }
    };
    static Derived value;
    return &value;
}

int SwigComparison::fail() const {
    throw std::runtime_error("fixture failure");
}

void SwigComparison::failVoid() const {
    throw std::runtime_error("fixture failure");
}

ComparisonMode SwigComparison::mode() const {
    return ComparisonMode::High;
}

bool SwigComparison::scheduleCallback(std::function<void(bool)> callback, int accepted) {
    if (accepted == 0) {
        return false;
    }

    _callback = std::move(callback);
    return true;
}

void SwigComparison::fireCallback() {
    auto callback = std::move(_callback);
    callback(true);
}

void SwigComparison::fireCallbackThread() {
    auto callback = std::move(_callback);
    std::thread([callback = std::move(callback)]() {
        callback(true);
    }).detach();
}

void SwigComparison::fireCallbackJoined() {
    auto callback = std::move(_callback);
    std::thread worker([callback = std::move(callback)]() {
        callback(true);
    });
    worker.join();
}

void SwigComparison::fireCallbackTwice() {
    auto callback = std::move(_callback);
    callback(true);
    callback(false);
}

void SwigComparison::scheduleTask(std::function<void()> callback) {
    _task = std::move(callback);
}

void SwigComparison::fireTaskJoined() {
    auto callback = std::move(_task);
    std::thread worker([callback = std::move(callback)]() {
        callback();
    });
    worker.join();
}

void SwigComparison::acceptTwoTasks(std::function<void()> first, std::function<void()> second) {
    first();
    second();
}

void SwigComparison::acceptMixedCallbacks(std::function<void(bool)> first, std::function<void()> second) {
    first(true);
    second();
}

int SwigComparison::hidden() const {
    return 999;
}

namespace {

std::set<const LifetimeGroup*>& liveGroupSet() {
    static std::set<const LifetimeGroup*> groups;
    return groups;
}

std::set<const LifetimeGraph*>& liveGraphSet() {
    static std::set<const LifetimeGraph*> graphs;
    return graphs;
}

}  // namespace

LifetimeContract::LifetimeContract() = default;

LifetimeContract::LifetimeContract(LifetimeGroup* group) : _group(group) {}

int LifetimeContract::use() const {
    if (_group == nullptr || !liveGroupSet().contains(_group)) {
        return -1;
    }

    return _group->value;
}

LifetimeGroup::LifetimeGroup() {
    liveGroupSet().insert(this);
}

LifetimeGroup::~LifetimeGroup() {
    liveGroupSet().erase(this);
}

void LifetimeGroup::retain() const noexcept {
    ++_references;
}

void LifetimeGroup::release() const noexcept {
    --_references;
    if (_references == 0) {
        delete this;
    }
}

int LifetimeGroup::references() const {
    return _references;
}

LifetimeContract LifetimeGroup::createContract() {
    return LifetimeContract(this);
}

int LifetimeGroup::liveGroups() {
    return static_cast<int>(liveGroupSet().size());
}

LifetimeNode::LifetimeNode() = default;

LifetimeNode::LifetimeNode(LifetimeGraph* graph) : _graph(graph) {}

int LifetimeNode::use() const {
    if (_graph == nullptr || !liveGraphSet().contains(_graph)) {
        return -1;
    }

    return _graph->use();
}

LifetimeGraph::LifetimeGraph(LifetimeGroup* group) : _group(group) {
    liveGraphSet().insert(this);
}

LifetimeGraph::~LifetimeGraph() {
    liveGraphSet().erase(this);
}

int LifetimeGraph::use() const {
    if (_group == nullptr || !liveGroupSet().contains(_group)) {
        return -1;
    }

    return _group->value;
}

void LifetimeGraph::attach(LifetimeGroup* OWNER) {
    _attached = OWNER;
}

int LifetimeGraph::useAttached() const {
    if (_attached == nullptr || !liveGroupSet().contains(_attached)) {
        return -1;
    }

    return _attached->value;
}

void LifetimeGraph::keepObject(LifetimeGroup* object) {
    _kept.push_back(object);
}

void LifetimeGraph::keepRef(LifetimeGroup* ref) {
    _kept.push_back(ref);
}

void LifetimeGraph::keepIn(LifetimeGroup* in) {
    _kept.push_back(in);
}

void LifetimeGraph::keepFrom(LifetimeGroup* from) {
    _kept.push_back(from);
}

int LifetimeGraph::useKept() const {
    int total = 0;

    for (const LifetimeGroup* group : _kept) {
        if (!liveGroupSet().contains(group)) {
            return -1;
        }

        total += group->value;
    }

    return total;
}

void LifetimeGraph::peerObject(LifetimeGraph* object) {
    _peers.push_back(object);
}

void LifetimeGraph::peerRef(LifetimeGraph* ref) {
    _peers.push_back(ref);
}

void LifetimeGraph::peerIn(LifetimeGraph* in) {
    _peers.push_back(in);
}

void LifetimeGraph::peerFrom(LifetimeGraph* from) {
    _peers.push_back(from);
}

int LifetimeGraph::usePeers() const {
    int total = 0;

    for (const LifetimeGraph* peer : _peers) {
        if (!liveGraphSet().contains(peer)) {
            return -1;
        }

        total += peer->use();
    }

    return total;
}

LifetimeInHolder::LifetimeInHolder(LifetimeGroup* in) : _kept(in) {}

int LifetimeInHolder::use() const {
    if (_kept == nullptr || !liveGroupSet().contains(_kept)) {
        return -1;
    }

    return _kept->value;
}

LifetimeFromHolder::LifetimeFromHolder(LifetimeGraph* from) : _kept(from) {}

int LifetimeFromHolder::use() const {
    if (_kept == nullptr || !liveGraphSet().contains(_kept)) {
        return -1;
    }

    return _kept->use();
}

LifetimeNode LifetimeGraph::addNode() {
    return LifetimeNode(this);
}

LifetimeNode& LifetimeGraph::nodeRef() {
    return _node;
}

LifetimeNode* LifetimeGraph::nodePtr() {
    return &_node;
}

std::span<unsigned char> LifetimeGraph::bytes() {
    return std::span<unsigned char>(_bytes);
}

int LifetimeGraph::liveGraphs() {
    return static_cast<int>(liveGraphSet().size());
}

LifetimeDerivedGraph::LifetimeDerivedGraph(LifetimeGroup* group) : LifetimeGraph(group) {}

LifetimeDerivedGraph::~LifetimeDerivedGraph() = default;

namespace {

int gEntered = 0;
int gReturned = 0;

}  // namespace

Foo::Foo() = default;

int plainTake(Foo* foo) {
    ++gEntered;

    if (foo == nullptr) {
        return 1;
    }

    return 0;
}

int nullableTake(Foo* foo) {
    ++gEntered;

    if (foo == nullptr) {
        return 1;
    }

    return 0;
}

int constTake(const Foo* foo) {
    ++gEntered;

    if (foo == nullptr) {
        return 1;
    }

    return 0;
}

int voidTake(void* data) {
    ++gEntered;

    if (data == nullptr) {
        return 1;
    }

    return 0;
}

Taker::Taker() = default;

int Taker::take(Foo* foo) {
    ++gEntered;

    if (foo == nullptr) {
        return 1;
    }

    return 0;
}

int Taker::takeTwo(Foo* foo, Foo* second) {
    ++gEntered;

    if (foo == nullptr || second == nullptr) {
        return 1;
    }

    return 0;
}

int enteredCount() {
    return gEntered;
}

Listener::Listener() = default;

Listener::~Listener() = default;

void fire(Listener* listener) {
    listener->fired();
    ++gReturned;
}

int fireCompute(Listener* listener, int value) {
    const int result = listener->compute(value);
    ++gReturned;
    return result;
}

int fireMake(Listener* listener) {
    const Result result = listener->make();
    ++gReturned;
    return result.code;
}

int nativeReturnedCount() {
    return gReturned;
}

int& operationStateCounter() {
    static int states = 0;
    return states;
}

LifetimeItemOperation makeLifetimeItemOperation() {
    LifetimeItem item;
    item.code = 11;
    return LifetimeItemOperation(item);
}

LifetimeCountOperation makeLifetimeCountOperation() {
    return LifetimeCountOperation(18446744073709551615ull);
}

int liveOperationStates() {
    return operationStateCounter();
}

namespace {

int gOuters = 0;
int gStores = 0;
int gCounted = 0;
int gListeners = 0;
bool gArmedCopy = false;
bool gArmedAssign = false;

std::function<void(bool)>& shutdownCallback() {
    static std::function<void(bool)> callback;
    return callback;
}

}  // namespace

OwnedFixed::OwnedFixed() = default;

int OwnedFixed::read() const {
    return value;
}

OwnedOuter::OwnedOuter() : items{1, 2, 3}, name("outer") {
    ++gOuters;
}

OwnedOuter::~OwnedOuter() {
    --gOuters;
    inner.value = -999;
    items.assign(3, -999);
    name = "poisoned";
}

int OwnedOuter::liveOuters() {
    return gOuters;
}

OwnedStore::OwnedStore() {
    ++gStores;
    _item.value = 5;
}

OwnedStore::~OwnedStore() {
    --gStores;
    _item.value = -999;
    _values.assign(3, -999);
}

const OwnedInner& OwnedStore::item() const {
    return _item;
}

const std::vector<int>& OwnedStore::values() const {
    return _values;
}

int OwnedStore::itemValue() const {
    return _item.value;
}

int OwnedStore::liveStores() {
    return gStores;
}

OwnedCounted::OwnedCounted() {
    ++gCounted;
}

OwnedCounted::~OwnedCounted() {
    --gCounted;
}

void OwnedCounted::addRef() const noexcept {
    ++_references;
}

void OwnedCounted::dropRef() const noexcept {
    if (--_references == 0) {
        delete this;
    }
}

int OwnedCounted::value() const {
    return 42;
}

int OwnedCounted::references() const {
    return _references;
}

int OwnedCounted::live() {
    return gCounted;
}

OwnedHolder::OwnedHolder() : _counted(new OwnedCounted()) {}

OwnedHolder::~OwnedHolder() {
    _counted->dropRef();
}

OwnedCounted* OwnedHolder::get() const {
    return _counted;
}

OwnedCounted& OwnedHolder::refer() const {
    return *_counted;
}

OwnedCountedBox makeOwnedCountedBox() {
    return OwnedCountedBox(new OwnedCounted());
}

CountedBase::~CountedBase() = default;

void CountedBase::addRef() const noexcept {
    ++_references;
}

void CountedBase::dropRef() const noexcept {
    if (--_references == 0) {
        delete this;
    }
}

HostListener::HostListener() {
    ++gListeners;
}

HostListener::~HostListener() {
    --gListeners;
}

HostRegistry::HostRegistry() = default;

void HostRegistry::add(CountedPtr<HostListener> listener) {
    _stored = listener;
}

int HostRegistry::fire() const {
    return _stored.get()->fired();
}

void HostRegistry::clear() {
    _stored = CountedPtr<HostListener>();
}

int HostRegistry::liveListeners() {
    return gListeners;
}

LifetimeBase::LifetimeBase() = default;

LifetimeBase::~LifetimeBase() = default;

void LifetimeBase::keep(LifetimeGroup* group) {
    _kept = group;
}

int LifetimeBase::useKept() const {
    if (_kept == nullptr || !liveGroupSet().contains(_kept)) {
        return -1;
    }

    return _kept->value;
}

LifetimeDerived::LifetimeDerived() = default;

void LifetimeDerived::keep(LifetimeGroup* other) {
    _kept = other;
}

CopyBomb::CopyBomb(const CopyBomb& other) : code(other.code) {
    if (gArmedCopy) {
        throw std::runtime_error("copy constructor threw");
    }
}

CopyBomb& CopyBomb::operator=(const CopyBomb& other) {
    if (gArmedAssign) {
        throw std::runtime_error("copy assignment threw");
    }

    code = other.code;
    return *this;
}

void armCopyBomb(bool copy, bool assign) {
    gArmedCopy = copy;
    gArmedAssign = assign;
}

CopyBomb makeCopyBomb() {
    return CopyBomb();
}

int takeCopyBomb(CopyBomb value) {
    return value.code;
}

void storeShutdownCallback(std::function<void(bool)> callback) {
    shutdownCallback() = std::move(callback);
}

namespace {

int gArrayHolders = 0;

}  // namespace

Session::Session() = default;

int Session::value() const {
    return stored;
}

std::shared_ptr<Session> openSession() {
    return std::make_shared<Session>();
}

int aTouch(Session* session) {
    return session->value();
}

int bTouch(Session* session) {
    return session->value() + 1;
}

ArrayHolder::ArrayHolder() {
    ++gArrayHolders;
    inners[0].x = 1;
    inners[1].x = 2;

    for (int index = 0; index < 4; ++index) {
        values[index] = index * 10;
    }

    colors[0] = Color::Red;
    colors[1] = Color::Green;
}

ArrayHolder::~ArrayHolder() {
    --gArrayHolders;
}

int liveArrayHolders() {
    return gArrayHolders;
}

StreamOp makeStreamOp() {
    return StreamOp();
}

IntOp makeIntOp() {
    IntOp result;
    result._value = 42;
    return result;
}

int readReference(const Inner& inner) {
    return inner.x;
}

int takeInner(Inner inner) {
    return inner.x;
}

int cstrLen(const char* text) {
    return static_cast<int>(std::strlen(text));
}

int cstrLenNullable(const char* text) {
    if (text == nullptr) {
        return -1;
    }

    return static_cast<int>(std::strlen(text));
}

int Bag::property() const {
    return 11;
}

int lock(int value) {
    return value + 1;
}

int property(int value) {
    return value * 2;
}

event::event() = default;

int useChecked(checked value) {
    return static_cast<int>(value);
}

Box::Box() = default;

int Box::size() {
    return n;
}

int Box::size() const {
    return n + 100;
}

int take(Item* item) {
    return item->x + 1000;
}

int take(Item& item) {
    return item.x + 2000;
}

int withDefault(int count, const std::string& label) {
    return count * 10 + static_cast<int>(label.size());
}

int scaled(int value, int factor) {
    return value * factor;
}

std::optional<std::uint8_t> echoOptionalByte(std::optional<std::uint8_t> value) {
    return value;
}

int measureOptional(const std::optional<std::string>& value) {
    if (!value) {
        return -1;
    }

    return static_cast<int>(value->size());
}

int measureOptional(int value) {
    return value + 50;
}

int sumSamples(std::span<const std::uint16_t> values) {
    int total = 0;

    for (std::uint16_t value : values) {
        total += value;
    }

    return total;
}

int sumSamples(int value) {
    return value + 50;
}

Stamp makeStamp() {
    Stamp stamp;
    stamp.modified = TimePoint(std::chrono::seconds(1000));
    stamp.created = TimePoint(std::chrono::seconds(7));
    return stamp;
}

long long secondsOf(TimePoint value) {
    return std::chrono::duration_cast<std::chrono::seconds>(value.time_since_epoch()).count();
}

TimePoint epochPlus(long long seconds) {
    return TimePoint(std::chrono::seconds(seconds));
}

std::chrono::steady_clock::time_point steadyNow() {
    return std::chrono::steady_clock::now();
}

TimePoint earliestTime() {
    return TimePoint::min();
}

TimePoint latestTime() {
    return TimePoint::max();
}

}
