#include "SwigSeamsA.h"
#include "SwigSeamsB.h"
#include "SwigSeamsBase.h"
#include "SwigSeamsCycleX.h"
#include "SwigSeamsCycleY.h"
#include "SwigSeamsEmpty.h"
#include "SwigSeamsHooks.h"
#include "SwigSeamsOther.h"
#include "SwigSeamsPump.h"

#include <new>
#include <stdexcept>

namespace fixture {
namespace {
std::atomic<int> sObjects{0};

void failByCode(int code) {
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

    if (code == 5) {
        throw std::logic_error("logic failure");
    }

    if (code == 6) {
        throw std::bad_alloc();
    }
}
}  // namespace

int liveObjects() {
    return sObjects.load();
}

Object::Object() {
    ++sObjects;
}

Object::~Object() {
    --sObjects;
}

void Object::retain() const noexcept {
    ++_refs;
}

void Object::release() const noexcept {
    if (--_refs == 0) {
        delete this;
    }
}

int Object::refs() const {
    return _refs.load();
}

Stats::Stats() = default;

Stats::~Stats() = default;

std::vector<int> makeInts(int count) {
    std::vector<int> values;

    for (int index = 0; index < count; ++index) {
        values.push_back(index + 1);
    }

    return values;
}

int sumInts(const std::vector<int>& values) {
    int total = 0;

    for (int value : values) {
        total += value;
    }

    return total;
}

std::optional<int> maybeInt(bool present) {
    if (present) {
        return 7;
    }

    return std::nullopt;
}

void baseFail(int code) {
    failByCode(code);
}

Holder::Holder() = default;

Holder::~Holder() = default;

void Holder::store(std::function<void()> task) {
    _task = std::move(task);
}

void Holder::invoke() const {
    if (_task) {
        _task();
    }
}

Runner::Runner() = default;

Runner::~Runner() = default;

void Runner::run(const Holder& holder) const {
    holder.invoke();
}

void runHolder(const Holder& holder) {
    holder.invoke();
}

Service::Service() = default;

Service::~Service() = default;

std::string Service::name() const {
    return "service";
}

Worker::Worker(int lanes) : _lanes(lanes) {}

Worker::~Worker() = default;

int Worker::lanes() const {
    return _lanes;
}

Stats Worker::stats() const {
    Stats stats;
    stats.count = _lanes;
    stats.label = "worker";
    return stats;
}

Color Worker::color() const {
    return Color::Green;
}

std::vector<int> Worker::samples() const {
    return makeInts(_lanes);
}

std::optional<int> Worker::lastPriority() const {
    return _lanes;
}

void Worker::fail(int code) const {
    failByCode(code);
}

Ref<Worker> makeWorker(int lanes) {
    return Ref<Worker>(new Worker(lanes));
}

std::vector<Ref<Worker>> makeWorkers(int count) {
    std::vector<Ref<Worker>> workers;

    for (int index = 0; index < count; ++index) {
        workers.push_back(makeWorker(index + 1));
    }

    return workers;
}

Stats makeStats(int count) {
    Stats stats;
    stats.count = count;
    stats.label = "made";
    return stats;
}

Color nextColor(Color color) {
    if (color == Color::Red) {
        return Color::Green;
    }

    return Color::Red;
}

Listener::Listener() = default;

Listener::~Listener() = default;

std::string Listener::label() const {
    return "listener";
}

Hub::Hub() = default;

Hub::~Hub() = default;

void Hub::add(std::shared_ptr<Listener> listener) {
    _listeners.push_back(listener);
}

int Hub::fire(int value) {
    int total = 0;

    for (const auto& listener : _listeners) {
        total += listener->onEvent(value);
    }

    return total;
}

Gadget::Gadget(int lanes) : Worker(lanes) {}

Gadget::~Gadget() = default;

Ref<Worker> Gadget::inner() const {
    return makeWorker(lanes() + 100);
}

std::vector<int> Gadget::doubled(const std::vector<int>& values) const {
    std::vector<int> result;

    for (int value : values) {
        result.push_back(value * 2);
    }

    return result;
}

std::string Gadget::name() const {
    return "gadget";
}

std::optional<Color> Gadget::favorite() const {
    return Color::Red;
}

void Gadget::explode(int code) const {
    failByCode(code);
}

int sumWorkers(const std::vector<Ref<Worker>>& workers) {
    int total = 0;

    for (const auto& worker : workers) {
        total += worker.get()->lanes();
    }

    return total;
}

Stats echoStats(Stats stats) {
    stats.count += 1;
    return stats;
}

Color flip(Color color) {
    return nextColor(color);
}

std::optional<int> passInt(std::optional<int> value) {
    if (value) {
        return *value + 1;
    }

    return std::nullopt;
}

void failB(int code) {
    failByCode(code);
}

int fireHooks(const Hooks& hooks, int value) {
    return hooks.listener->onEvent(value * hooks.scale);
}

int pump(std::shared_ptr<Listener> listener, int value) {
    return listener->onEvent(value);
}

CycleX::CycleX(int tag) : _tag(tag) {}

CycleX::~CycleX() = default;

int CycleX::tag() const {
    return _tag;
}

int CycleX::weigh(CycleY* other) const {
    return _tag + other->tag();
}

CycleY::CycleY(int tag) : _tag(tag) {}

CycleY::~CycleY() = default;

int CycleY::tag() const {
    return _tag;
}

int CycleY::weigh(CycleX* other) const {
    return _tag + other->tag();
}

}  // namespace fixture
