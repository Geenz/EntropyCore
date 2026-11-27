#pragma once

#include "SwigSeamsA.h"
#include "SwigSeamsHooks.h"

namespace fixture {

// Derives from a class of another header, so the C wrapper needs the ancestor's members.
class ENTROPY_CLASS()FIXTURE_EXPORT Gadget : public Worker {
public:
    ENTROPY_FUNCTION()
    explicit Gadget(int lanes);

    ~Gadget() override;

    ENTROPY_FUNCTION()
    Ref<Worker> inner() const;

    ENTROPY_FUNCTION()
    std::vector<int> doubled(const std::vector<int>& values) const;

    ENTROPY_FUNCTION()
    std::string name() const override;

    ENTROPY_FUNCTION()
    std::optional<Color> favorite() const;

    ENTROPY_FUNCTION()
    void explode(int code) const;
};

ENTROPY_FUNCTION() FIXTURE_EXPORT
int sumWorkers(const std::vector<Ref<Worker>>& workers);

ENTROPY_FUNCTION() FIXTURE_EXPORT
Stats echoStats(Stats stats);

ENTROPY_FUNCTION() FIXTURE_EXPORT
Color flip(Color color);

ENTROPY_FUNCTION() FIXTURE_EXPORT
std::optional<int> passInt(std::optional<int> value);

ENTROPY_FUNCTION() FIXTURE_EXPORT
void failB(int code);

// Hooks sits in an unlisted header and holds a director.
ENTROPY_FUNCTION() FIXTURE_EXPORT
int fireHooks(const Hooks& hooks, int value);

}  // namespace fixture
