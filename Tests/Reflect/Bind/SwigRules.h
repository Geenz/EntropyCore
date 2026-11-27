#pragma once

#include "FixtureApi.h"
#include <chrono>
#include <memory>
#include <utility>

namespace fixture {

struct ENTROPY_CLASS() MoveOnly {
    ENTROPY_FIELD()
    int code = 1;

    MoveOnly() = default;
    MoveOnly(MoveOnly&&) = default;
    MoveOnly(const MoveOnly&) = delete;
    MoveOnly& operator=(const MoveOnly&) = delete;
};

ENTROPY_FUNCTION()
MoveOnly makeMoveOnly();

struct ENTROPY_CLASS() MoveOnlyField {
    ENTROPY_FIELD()
    MoveOnly inner;
};

ENTROPY_FUNCTION()
int takeIntPointer(int* value);

ENTROPY_FUNCTION()
int* returnIntPointer();

struct ENTROPY_CLASS() Pinned {
    Pinned() = default;
    Pinned(const Pinned&) = delete;

    ENTROPY_FIELD()
    int count = 0;
};

class ENTROPY_CLASS() PinnedOwner {
public:
    ENTROPY_FUNCTION(lifetime, "return", "this")
    const Pinned& pinned() const;
};

class ENTROPY_CLASS() SharedDirector {
public:
    ENTROPY_FUNCTION()
    SharedDirector();

    ENTROPY_FUNCTION()
    virtual int fired() = 0;

    virtual ~SharedDirector();
};

ENTROPY_FUNCTION()
void keepSharedDirector(std::shared_ptr<SharedDirector> director);

struct ENTROPY_CLASS() RuleTarget {
    ENTROPY_FIELD()
    int code = 0;
};

class ENTROPY_CLASS() RefReceiver {
public:
    ENTROPY_FUNCTION()
    RefReceiver();

    ENTROPY_FUNCTION(Retain)
    void retain() const noexcept;

    ENTROPY_FUNCTION(Release)
    void release() const noexcept;

    ENTROPY_FUNCTION(lifetime, "this", "target")
    void keepTarget(RuleTarget* target);

    virtual ~RefReceiver();
};

ENTROPY_FUNCTION()
int takeReservedElement(int volaryElementStorage);

class ENTROPY_CLASS() PlainVirtual {
public:
    ENTROPY_FUNCTION()
    PlainVirtual();

    ENTROPY_FUNCTION()
    virtual int fire();

    ~PlainVirtual();
};

struct ENTROPY_CLASS() Sequenced {
    ENTROPY_FIELD()
    std::make_index_sequence<3> sequence;

    ENTROPY_FIELD()
    int plain = 0;
};

struct ENTROPY_CLASS() BaseA {
    ENTROPY_FIELD()
    int a = 0;
};

struct ENTROPY_CLASS() BaseB {
    ENTROPY_FIELD()
    int b = 0;
};

struct ENTROPY_CLASS() DerivedAB : BaseA, BaseB {
    ENTROPY_FIELD()
    int c = 0;
};

struct EmptyProvider {
    virtual ~EmptyProvider() = default;
};

struct ENTROPY_CLASS() ChainRoot {
    ENTROPY_FIELD()
    int root = 0;
};

struct ENTROPY_CLASS() ChainMiddle : ChainRoot {
};

struct ENTROPY_CLASS() ChainDerived : EmptyProvider, ChainMiddle {
};

struct ENTROPY_CLASS() TimedField {
    ENTROPY_FIELD()
    std::chrono::milliseconds timeout{5};
};

enum class PythonKeyword {
    None,
    Value
};

ENTROPY_FUNCTION()
PythonKeyword currentKeyword();

}
