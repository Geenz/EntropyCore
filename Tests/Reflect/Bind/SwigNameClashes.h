#pragma once

#include "FixtureApi.h"
#include <vector>

struct a_b {
    int x;
};

namespace A {

struct ENTROPY_CLASS() BC {
    int value;
};

}

namespace AB {

struct ENTROPY_CLASS() C {
    int value;
};

}

struct ENTROPY_CLASS() ArrayNames {
    ENTROPY_FIELD()
    A::BC first[2];

    ENTROPY_FIELD()
    AB::C second[2];
};

namespace a {

struct b {
    int y;
};

}

namespace first {

enum Level {
    Low,
    High
};

}

namespace second {

enum Grade {
    Low = 5,
    High = 9
};

}

namespace shipping {

struct ENTROPY_CLASS() Box {
    ENTROPY_FUNCTION()
    int size() const;
};

}

namespace fixture {

ENTROPY_FUNCTION()
first::Level currentLevel();

ENTROPY_FUNCTION()
second::Grade currentGrade();

ENTROPY_FUNCTION()
int Box_size();

ENTROPY_FUNCTION()
std::vector<a_b> getUnderscore();

ENTROPY_FUNCTION()
std::vector<a::b> getScoped();

class ENTROPY_CLASS() FloatVector {
public:
    int z = 0;
};

ENTROPY_FUNCTION()
std::vector<float> getFloats();

ENTROPY_FUNCTION()
FloatVector makeFloatVector();

struct ENTROPY_CLASS() Outer {
    struct ENTROPY_CLASS() Inner {
        int v = 0;
    };
};

struct ENTROPY_CLASS() OuterInner {
    int w = 0;
};

template <typename T>
struct ENTROPY_CLASS() Box {
    ENTROPY_FUNCTION()
    T get() const;

    T value{};
};

struct ENTROPY_CLASS() BoxInt {
    int q = 0;
};

ENTROPY_FUNCTION()
Box<int> makeBox();

class ENTROPY_CLASS() RetainClash {
public:
    ENTROPY_FUNCTION(Retain)
    void retain() const noexcept;

    ENTROPY_FUNCTION(Release)
    void release() const noexcept;
};

class ENTROPY_CLASS() Node {
public:
    ENTROPY_FUNCTION()
    int baseValue() const;

    virtual ~Node();
};

class ENTROPY_CLASS() NodeDerived : public Node {
public:
    ENTROPY_FUNCTION()
    int asNode() const;
};

class Counter {
public:
    Counter(const Counter&) = delete;
    Counter& operator=(const Counter&) = delete;

    ENTROPY_FUNCTION(Retain)
    void addRef() const noexcept;

    ENTROPY_FUNCTION(Release)
    void dropRef() const noexcept;

protected:
    Counter() noexcept = default;
    virtual ~Counter();
};

class ENTROPY_CLASS() Gadget : public Counter {
public:
    ENTROPY_FUNCTION()
    Gadget();
};

template <typename T>
class Ptr {
public:
    Ptr() noexcept = default;

    ENTROPY_FUNCTION(Adopt)
    explicit Ptr(T* pointer) noexcept;

    ENTROPY_FUNCTION()
    T* get() const noexcept;

private:
    T* _pointer = nullptr;
};

class ENTROPY_CLASS() Shelf {
public:
    ENTROPY_FUNCTION()
    Shelf();

    ENTROPY_FUNCTION()
    void put(Ptr<Gadget> gadget);

    ENTROPY_FUNCTION()
    Ptr<Gadget> take();
};

}
