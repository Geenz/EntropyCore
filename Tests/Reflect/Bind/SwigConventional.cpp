#include "SwigConventional.h"

#include <limits>
#include <mutex>
#include <set>
#include <stdexcept>
#include <utility>

namespace fixture {
namespace {
std::atomic<int> sLive{0};
std::mutex sObjectMutex;
std::set<const ConvObject*> sObjects;
std::mutex sPlainMutex;
std::set<const ConvPlain*> sPlains;
bool sFailCopies = false;
int sFailAfter = -1;

class ConvNativePartialListener final : public ConvPartialListener {
public:
    int onEvent(int value) override {
        return take(value) + 1;
    }

    int take(int value) override {
        return value * 2;
    }
};

// sFailCopies fails every copy; sFailAfter lets that many copies pass, fails the next one, then clears itself.
void checkFragileCopy() {
    if (sFailCopies) {
        throw std::runtime_error("copy failed");
    }

    if (sFailAfter == 0) {
        sFailAfter = -1;
        throw std::runtime_error("copy failed");
    }

    if (sFailAfter > 0) {
        --sFailAfter;
    }
}
}  // namespace

int liveConventional() {
    return sLive.load();
}

int livePlains() {
    std::lock_guard<std::mutex> guard(sPlainMutex);
    return static_cast<int>(sPlains.size());
}

ConvObject::ConvObject() {
    ++sLive;
    std::lock_guard<std::mutex> guard(sObjectMutex);
    sObjects.insert(this);
}

ConvObject::~ConvObject() {
    --sLive;

    {
        std::lock_guard<std::mutex> guard(sObjectMutex);
        sObjects.erase(this);
    }

    _refs.store(std::numeric_limits<int>::min() / 2);
}

void ConvObject::retain() const noexcept {
    ++_refs;
}

void ConvObject::release() const noexcept {
    if (--_refs == 0) {
        delete this;
    }
}

int ConvObject::refs() const {
    return _refs.load();
}

ConvProvider::~ConvProvider() = default;

ConvService::ConvService() = default;

ConvService::~ConvService() = default;

std::string ConvService::name() const {
    return "service";
}

ConvHandle::ConvHandle() = default;

ConvHandle::ConvHandle(const ConvObject* owner, int tag) : _owner(owner), _tag(tag) {}

bool ConvHandle::ownerAlive() const {
    std::lock_guard<std::mutex> guard(sObjectMutex);
    return _owner != nullptr && sObjects.contains(_owner);
}

int ConvHandle::tag() const {
    return _tag;
}

ConvTicket::ConvTicket() = default;

ConvTicket::ConvTicket(const ConvObject* owner, int tag) : ConvHandle(owner, tag) {}

ConvLease::ConvLease() = default;

ConvLease::ConvLease(const ConvPlain* owner, int tag) : _owner(owner), _tag(tag) {}

ConvLease::~ConvLease() = default;

bool ConvLease::ownerAlive() const {
    std::lock_guard<std::mutex> guard(sPlainMutex);
    return _owner != nullptr && sPlains.contains(_owner);
}

int ConvLease::tag() const {
    return _tag;
}

ConvPlain::ConvPlain(int lanes) : _lanes(lanes) {
    std::lock_guard<std::mutex> guard(sPlainMutex);
    sPlains.insert(this);
}

ConvPlain::~ConvPlain() {
    std::lock_guard<std::mutex> guard(sPlainMutex);
    sPlains.erase(this);
}

int ConvPlain::lanes() const {
    return _lanes;
}

ConvLease ConvPlain::makeLease(int tag) {
    return ConvLease(this, tag);
}

ConvStats::ConvStats() {
    ++sLive;
}

ConvStats::ConvStats(const ConvStats& other) : count(other.count), label(other.label) {
    ++sLive;
}

ConvStats::~ConvStats() {
    --sLive;
}

ConvWorker::ConvWorker(int lanes, std::string label) : _lanes(lanes), _label(std::move(label)) {
    stats.label = "stats";
}

ConvWorker::~ConvWorker() = default;

int ConvWorker::lanes() const {
    return _lanes;
}

std::string ConvWorker::name() const {
    return _label;
}

ConvHandle ConvWorker::createHandle(int priority) {
    return ConvHandle(this, priority);
}

ConvTicket ConvWorker::createTicket(int tag) {
    return ConvTicket(this, tag);
}

void ConvWorker::absorb(ConvStats* incoming) {
    stats = *incoming;
}

int ConvWorker::statsCount(ConvStats* incoming) const {
    if (incoming == nullptr) {
        return -1;
    }

    return incoming->count;
}

void ConvWorker::fail(int code) const {
    if (code == 1) {
        throw std::out_of_range("index past end");
    }

    if (code == 2) {
        throw std::invalid_argument("bad argument");
    }

    if (code == 3) {
        throw std::runtime_error("runtime failure");
    }

    if (code == 4) {
        throw 42;
    }
}

ConvGraph::ConvGraph(ConvWorker* worker) {
    _workers.push_back(worker);
}

ConvGraph::~ConvGraph() = default;

void ConvGraph::attach(ConvWorker* worker) {
    _workers.push_back(worker);
}

ConvWorker* ConvGraph::first() const {
    return _workers.front();
}

int ConvGraph::firstLanes() const {
    return _workers.front()->lanes();
}

int ConvGraph::attached() const {
    return static_cast<int>(_workers.size());
}

ConvRack::ConvRack(ConvPlain* plain) {
    _plains.push_back(plain);
}

ConvRack::~ConvRack() = default;

void ConvRack::put(ConvPlain* plain) {
    _plains.push_back(plain);
}

void ConvRack::attach(ConvWorker* worker) {
    _workers.push_back(worker);
}

ConvPlain* ConvRack::first() const {
    return _plains.front();
}

int ConvRack::firstLanes() const {
    return _plains.front()->lanes();
}

int ConvRack::workerLanes() const {
    return _workers.front()->lanes();
}

ConvLabelled::~ConvLabelled() = default;

std::string ConvLabelled::text() const {
    return "labelled";
}

ConvTitled::~ConvTitled() = default;

ConvDual::ConvDual() = default;

ConvDual::~ConvDual() = default;

ConvDiamond::ConvDiamond() = default;

ConvListener::ConvListener() = default;

ConvListener::~ConvListener() = default;

std::string ConvListener::label() const {
    return "native";
}

ConvPartialListener::ConvPartialListener() = default;

ConvPartialListener::~ConvPartialListener() = default;

std::shared_ptr<ConvPartialListener> makePartialListener() {
    return std::make_shared<ConvNativePartialListener>();
}

ConvHub::ConvHub() = default;

ConvHub::~ConvHub() = default;

void ConvHub::add(std::shared_ptr<ConvListener> listener) {
    _listeners.push_back(std::move(listener));
}

int ConvHub::fire(int value) {
    int total = 0;

    for (const auto& listener : _listeners) {
        total += listener->onEvent(value);
    }

    return total;
}

std::string ConvHub::labels() const {
    std::string text;

    for (const auto& listener : _listeners) {
        text += listener->label() + ";";
    }

    return text;
}

void ConvHub::clear() {
    _listeners.clear();
}

ConvFragile::ConvFragile() = default;

ConvFragile::ConvFragile(const ConvFragile& other) : value(other.value) {
    checkFragileCopy();
}

ConvFragile::ConvFragile(ConvFragile&& other) noexcept : value(other.value) {}

ConvFragile& ConvFragile::operator=(const ConvFragile& other) {
    checkFragileCopy();
    value = other.value;
    return *this;
}

ConvFragile::~ConvFragile() = default;

ConvFragile makeFragile() {
    return ConvFragile();
}

void setFragileFailure(bool fail) {
    sFailCopies = fail;
}

void setFragileFailureAfter(int copies) {
    sFailAfter = copies;
}

std::optional<ConvFragile> maybeFragile(bool present) {
    std::optional<ConvFragile> result;

    if (present) {
        result.emplace();
    }

    return result;
}

int readOptionalFragile(std::optional<ConvFragile> value) {
    if (!value) {
        return -1;
    }

    return value->value;
}

int runTask(std::function<void()> task) {
    task();
    return 1;
}

void notify(std::function<void(bool)> callback, bool value) {
    if (callback) {
        callback(value);
    }
}

ConvRef<ConvWorker> makeWorker(int lanes) {
    return ConvRef<ConvWorker>(new ConvWorker(lanes, "made"));
}

int keyword(int in, int lambda) {
    return in * 10 + lambda;
}

int pick(int value) {
    return value;
}

int pick(std::string text) {
    return static_cast<int>(text.size()) * 100;
}

}  // namespace fixture
