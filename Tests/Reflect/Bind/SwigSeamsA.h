#pragma once

#include "SwigSeamsBase.h"
#include <memory>

namespace fixture {

class ENTROPY_CLASS()FIXTURE_EXPORT Service : public virtual Object {
public:
    ENTROPY_FUNCTION()
    Service();

    ~Service() override;

    ENTROPY_FUNCTION()
    virtual std::string name() const;
};

class ENTROPY_CLASS()FIXTURE_EXPORT Worker : public Service {
public:
    ENTROPY_FUNCTION()
    explicit Worker(int lanes = 4);

    ~Worker() override;

    ENTROPY_FUNCTION()
    int lanes() const;

    ENTROPY_FUNCTION()
    Stats stats() const;

    ENTROPY_FUNCTION()
    Color color() const;

    ENTROPY_FUNCTION()
    std::vector<int> samples() const;

    ENTROPY_FUNCTION()
    std::optional<int> lastPriority() const;

    ENTROPY_FUNCTION()
    void fail(int code) const;

private:
    int _lanes;
};

ENTROPY_FUNCTION() FIXTURE_EXPORT
Ref<Worker> makeWorker(int lanes);

ENTROPY_FUNCTION() FIXTURE_EXPORT
std::vector<Ref<Worker>> makeWorkers(int count);

class ENTROPY_CLASS()FIXTURE_EXPORT Runner {
public:
    ENTROPY_FUNCTION()
    Runner();

    ~Runner();

    ENTROPY_FUNCTION()
    void run(const Holder& holder) const;
};

ENTROPY_FUNCTION() FIXTURE_EXPORT
void runHolder(const Holder& holder);

ENTROPY_FUNCTION() FIXTURE_EXPORT
Stats makeStats(int count);

ENTROPY_FUNCTION() FIXTURE_EXPORT
Color nextColor(Color color);

class ENTROPY_CLASS()FIXTURE_EXPORT Listener {
public:
    ENTROPY_FUNCTION()
    Listener();

    virtual ~Listener();

    ENTROPY_FUNCTION()
    virtual int onEvent(int value) = 0;

    ENTROPY_FUNCTION()
    virtual std::string label() const;
};

class ENTROPY_CLASS()FIXTURE_EXPORT Hub {
public:
    ENTROPY_FUNCTION()
    Hub();

    ~Hub();

    ENTROPY_FUNCTION()
    void add(std::shared_ptr<Listener> listener);

    ENTROPY_FUNCTION()
    int fire(int value);

private:
    std::vector<std::shared_ptr<Listener>> _listeners;
};

}  // namespace fixture
