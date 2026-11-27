#pragma once

#include "FixtureApi.h"
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace fixture {

ENTROPY_FUNCTION()
int liveConventional();

ENTROPY_FUNCTION()
int livePlains();

// EntropyObject shape: an intrusive count that starts at 1.
class ENTROPY_CLASS() ConvObject {
public:
    ConvObject();
    virtual ~ConvObject();

    ENTROPY_FUNCTION(Retain)
    void retain() const noexcept;

    ENTROPY_FUNCTION(Release)
    void release() const noexcept;

    ENTROPY_FUNCTION()
    int refs() const;

private:
    mutable std::atomic<int> _refs{1};
};

// RefObject shape: the adopting constructor takes the creation count.
template <typename T>
class ConvRef {
public:
    ConvRef() = default;

    ENTROPY_FUNCTION(Adopt)
    explicit ConvRef(T* object) : _object(object) {}

    ConvRef(const ConvRef& other) : _object(other._object) {
        if (_object) {
            _object->retain();
        }
    }

    template <typename U>
    ConvRef(const ConvRef<U>& other) : _object(other.get()) {
        if (_object) {
            _object->retain();
        }
    }

    ConvRef& operator=(const ConvRef& other) {
        if (other._object) {
            other._object->retain();
        }

        if (_object) {
            _object->release();
        }

        _object = other._object;
        return *this;
    }

    ~ConvRef() {
        if (_object) {
            _object->release();
        }
    }

    T* get() const {
        return _object;
    }

private:
    T* _object = nullptr;
};

// IConcurrencyProvider shape: an interface with no base; C# takes it as an interface.
class ENTROPY_CLASS() ConvProvider {
public:
    virtual ~ConvProvider();

    ENTROPY_FUNCTION()
    virtual int lanes() const = 0;
};

// EntropyService shape: counted through a virtual base.
class ENTROPY_CLASS() ConvService : public virtual ConvObject {
public:
    ENTROPY_FUNCTION()
    ConvService();

    ~ConvService() override;

    ENTROPY_FUNCTION()
    virtual std::string name() const;
};

// WorkContractHandle shape: a value that depends on the object that made it.
class ENTROPY_CLASS() ConvHandle {
public:
    ENTROPY_FUNCTION()
    ConvHandle();

    ConvHandle(const ConvObject* owner, int tag);

    ENTROPY_FUNCTION()
    bool ownerAlive() const;

    ENTROPY_FUNCTION()
    int tag() const;

private:
    const ConvObject* _owner = nullptr;
    int _tag = 0;
};

// A handle subclass: its result keeps the receiver alive like the handle's.
class ENTROPY_CLASS() ConvTicket : public ConvHandle {
public:
    ENTROPY_FUNCTION()
    ConvTicket();

    ConvTicket(const ConvObject* owner, int tag);
};

class ConvPlain;

// A value that depends on a plain (not counted) object that made it.
class ENTROPY_CLASS() ConvLease {
public:
    ENTROPY_FUNCTION()
    ConvLease();

    ConvLease(const ConvPlain* owner, int tag);

    ~ConvLease();

    ENTROPY_FUNCTION()
    bool ownerAlive() const;

    ENTROPY_FUNCTION()
    int tag() const;

private:
    const ConvPlain* _owner = nullptr;
    int _tag = 0;
};

// A receiver with no reference count: the host proxy that built it owns it.
class ENTROPY_CLASS() ConvPlain {
public:
    ENTROPY_FUNCTION()
    explicit ConvPlain(int lanes = 1);

    ~ConvPlain();

    ENTROPY_FUNCTION()
    int lanes() const;

    ENTROPY_FUNCTION(lifetime, "return", "this")
    ConvLease makeLease(int tag);

private:
    int _lanes;
};

struct ENTROPY_CLASS() ConvStats {
    ENTROPY_FUNCTION()
    ConvStats();

    ConvStats(const ConvStats& other);
    ConvStats& operator=(const ConvStats& other) = default;
    ~ConvStats();

    ENTROPY_FIELD()
    int count = 0;

    ENTROPY_FIELD()
    std::string label;
};

/// WorkService shape: counted, and a second base that C# takes as an interface.
class ENTROPY_CLASS() ConvWorker : public ConvProvider, public ConvService {
public:
    /// Creates a worker.
    /// @param lanes Lane count.
    /// @param label Debug label.
    ENTROPY_FUNCTION()
    explicit ConvWorker(int lanes = 4, std::string label = "worker");

    ~ConvWorker() override;

    ENTROPY_FUNCTION()
    int lanes() const override;

    ENTROPY_FUNCTION()
    std::string name() const override;

    /// Creates a handle that keeps this worker alive.
    /// @param priority Scheduling priority.
    /// @return The handle.
    ENTROPY_FUNCTION(lifetime, "return", "this")
    ConvHandle createHandle(int priority = 1);

    ENTROPY_FUNCTION(lifetime, "return", "this")
    ConvTicket createTicket(int tag);

    ENTROPY_FUNCTION()
    void fail(int code) const;

    ENTROPY_FUNCTION(nullable, "stats")
    int statsCount(ConvStats* stats) const;

    ENTROPY_FUNCTION()
    void absorb(ConvStats* stats);

    ENTROPY_FIELD()
    ConvStats stats;

private:
    int _lanes;
    std::string _label;
};

// Keeps the worker it was built with and every worker attached to it; holds each one once.
class ENTROPY_CLASS() ConvGraph {
public:
    ENTROPY_FUNCTION(lifetime, "this", "worker")
    explicit ConvGraph(ConvWorker* worker);

    ~ConvGraph();

    ENTROPY_FUNCTION(lifetime, "this", "worker")
    void attach(ConvWorker* worker);

    ENTROPY_FUNCTION()
    ConvWorker* first() const;

    ENTROPY_FUNCTION()
    int firstLanes() const;

    ENTROPY_FUNCTION()
    int attached() const;

private:
    std::vector<ConvWorker*> _workers;
};

// Keeps the plain objects handed to it and the counted workers attached to it.
class ENTROPY_CLASS() ConvRack {
public:
    ENTROPY_FUNCTION(lifetime, "this", "plain")
    explicit ConvRack(ConvPlain* plain);

    ~ConvRack();

    ENTROPY_FUNCTION(lifetime, "this", "plain")
    ENTROPY_FUNCTION(nullable, "plain")
    void put(ConvPlain* plain);

    ENTROPY_FUNCTION(lifetime, "this", "worker")
    void attach(ConvWorker* worker);

    ENTROPY_FUNCTION(lifetime, "return", "this")
    ConvPlain* first() const;

    ENTROPY_FUNCTION()
    int firstLanes() const;

    ENTROPY_FUNCTION()
    int workerLanes() const;

private:
    std::vector<ConvPlain*> _plains;
    std::vector<ConvWorker*> _workers;
};

// A base with a base of its own is not an interface: C# keeps the first base and drops this one.
class ENTROPY_CLASS() ConvLabelled {
public:
    virtual ~ConvLabelled();

    ENTROPY_FUNCTION()
    virtual std::string text() const;
};

class ENTROPY_CLASS() ConvTitled : public ConvLabelled {
public:
    ~ConvTitled() override;
};

class ENTROPY_CLASS() ConvDual : public ConvService, public ConvTitled {
public:
    ENTROPY_FUNCTION()
    ConvDual();

    ~ConvDual() override;
};

struct ENTROPY_CLASS() ConvDiamondRoot {
};

struct ENTROPY_CLASS() ConvDiamondLeft : public ConvDiamondRoot {
};

struct ENTROPY_CLASS() ConvDiamondRight : public ConvDiamondRoot {
};

struct ENTROPY_CLASS() ConvDiamond : public ConvDiamondLeft, public ConvDiamondRight {
    ENTROPY_FUNCTION()
    ConvDiamond();
};

// IWatch shape: abstract, shared, overridable by hosts.
class ENTROPY_CLASS() ConvListener {
public:
    ENTROPY_FUNCTION()
    ConvListener();

    virtual ~ConvListener();

    ENTROPY_FUNCTION()
    virtual int onEvent(int value) = 0;

    ENTROPY_FUNCTION()
    virtual std::string label() const;
};

class ENTROPY_CLASS() ConvPartialListener {
public:
    ENTROPY_FUNCTION()
    ConvPartialListener();

    virtual ~ConvPartialListener();

    ENTROPY_FUNCTION()
    virtual int onEvent(int value) = 0;

    ENTROPY_FUNCTION()
    virtual int take(int volaryElementStorage) = 0;
};

ENTROPY_FUNCTION()
std::shared_ptr<ConvPartialListener> makePartialListener();

class ENTROPY_CLASS() ConvHub {
public:
    ENTROPY_FUNCTION()
    ConvHub();

    ~ConvHub();

    ENTROPY_FUNCTION(lifetime, "this", "listener")
    ENTROPY_FUNCTION(lifetime_store, "listeners", "append", "listener")
    void add(std::shared_ptr<ConvListener> listener);

    ENTROPY_FUNCTION()
    int fire(int value);

    ENTROPY_FUNCTION()
    std::string labels() const;

    ENTROPY_FUNCTION(lifetime_release, "listeners")
    void clear();

private:
    std::vector<std::shared_ptr<ConvListener>> _listeners;
};

// A copy that can throw: by-value results and arguments copy outside the call.
struct ENTROPY_CLASS() ConvFragile {
    ENTROPY_FUNCTION()
    ConvFragile();

    ConvFragile(const ConvFragile& other);
    ConvFragile(ConvFragile&& other) noexcept;
    ConvFragile& operator=(const ConvFragile& other);
    ~ConvFragile();

    ENTROPY_FIELD()
    int value = 5;
};

ENTROPY_FUNCTION()
ConvFragile makeFragile();

ENTROPY_FUNCTION()
void setFragileFailure(bool fail);

ENTROPY_FUNCTION()
void setFragileFailureAfter(int copies);

ENTROPY_FUNCTION()
std::optional<ConvFragile> maybeFragile(bool present);

ENTROPY_FUNCTION()
int readOptionalFragile(std::optional<ConvFragile> value);

ENTROPY_FUNCTION()
int runTask(std::function<void()> task);

ENTROPY_FUNCTION(nullable, "callback")
void notify(std::function<void(bool)> callback, bool value);

ENTROPY_FUNCTION()
ConvRef<ConvWorker> makeWorker(int lanes);

/// Parameters named like keywords in both hosts.
/// @param in First value.
/// @param lambda Second value.
/// @return in * 10 + lambda.
ENTROPY_FUNCTION()
int keyword(int in, int lambda = 6);

ENTROPY_FUNCTION()
int pick(int value);

ENTROPY_FUNCTION()
int pick(std::string text);

}  // namespace fixture
