#pragma once

#include "FixtureApi.h"
#include <cstdint>
#include <cwchar>
#include <functional>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace fixture {

enum class OmittedFlags : std::uint32_t { All = 0xFFFFFFFFu };

ENTROPY_FUNCTION()
OmittedFlags getOmittedFlags();

ENTROPY_FUNCTION()
void setOmittedFlags(OmittedFlags flags);

struct ENTROPY_CLASS() OmittedStrings {
    ENTROPY_FIELD()
    std::string_view label;

    ENTROPY_FIELD()
    char* name;
};

union ENTROPY_CLASS() OmittedOwner {
    struct ENTROPY_CLASS() Inner {
        int v = 0;
    };

    int raw;
};

struct ENTROPY_CLASS() OmittedOwnerInner {
    int w = 0;
};

struct ENTROPY_CLASS() NestedKeptChild {
    int w = 0;
};

struct ENTROPY_CLASS() NestedKeptOuter {
    struct ENTROPY_CLASS() Counted {
        ENTROPY_FUNCTION(Retain)
        void retain() const noexcept;

        ENTROPY_FUNCTION(Release)
        void release() const noexcept;

        ENTROPY_FUNCTION(lifetime, "return", "this")
        NestedKeptChild child();
    };
};

struct ENTROPY_CLASS() LifetimeKept {
    int w = 0;
};

class ENTROPY_CLASS() LifetimeBase {
public:
    ENTROPY_FUNCTION()
    LifetimeBase();

    ENTROPY_FUNCTION()
    virtual ~LifetimeBase();

    ENTROPY_FUNCTION(lifetime, "other", "this")
    virtual void keep(LifetimeKept* other);
};

class ENTROPY_CLASS() LifetimeDerived : public LifetimeBase {
public:
    ENTROPY_FUNCTION()
    LifetimeDerived();

    ENTROPY_FUNCTION()
    void keep(LifetimeKept* other) override;
};

struct OmittedEnumOwner {
    enum class Kind { A };

    struct ENTROPY_CLASS() Inner {
        int w = 0;
    };
};

ENTROPY_FUNCTION()
OmittedEnumOwner::Kind getOmittedKind();

struct ENTROPY_CLASS() AnonymousNestedOwner {
    struct ENTROPY_CLASS() {
        ENTROPY_FIELD()
        int x = 0;
    } inner;
};

struct ENTROPY_CLASS() BorrowedTarget {
    ENTROPY_FIELD()
    int value = 0;
};

class ENTROPY_CLASS() BorrowedOwner {
public:
    ENTROPY_FUNCTION()
    BorrowedTarget& targetRef();

    ENTROPY_FUNCTION()
    BorrowedTarget* targetPtr();

    ENTROPY_FUNCTION()
    std::span<int> ints();

    ENTROPY_FUNCTION()
    static BorrowedTarget* shared();

    ENTROPY_FUNCTION(lifetime, "return", "this")
    BorrowedTarget& keptRef();

    ENTROPY_FUNCTION()
    const std::uint64_t& identifier() const;

    ENTROPY_FUNCTION()
    BorrowedTarget* const& targetPtrRef() const;

    ENTROPY_FUNCTION()
    BorrowedTarget** targetSlot();

private:
    BorrowedTarget* _target = nullptr;
};

ENTROPY_FUNCTION()
BorrowedTarget* borrowedFree();

struct ENTROPY_CLASS() BorrowedFields {
    ENTROPY_FIELD()
    BorrowedTarget* target = nullptr;

    ENTROPY_FIELD()
    unsigned char* bytes = nullptr;

    ENTROPY_FIELD()
    std::span<int> ints;
};

template <typename T>
class ENTROPY_CLASS() BorrowedBox {
public:
    ENTROPY_FUNCTION()
    const T& value() const;
};

using BorrowedTargetBox ENTROPY_CLASS() = BorrowedBox<BorrowedTarget>;

ENTROPY_FUNCTION()
BorrowedTargetBox makeBorrowedBox();

struct ENTROPY_CLASS() HeldElement {
    ENTROPY_FIELD()
    int value = 7;
};

template <typename T>
struct ENTROPY_CLASS() HeldFieldBox {
    ENTROPY_FIELD()
    T held;

    ENTROPY_FIELD()
    int count = 0;
};

using HeldElementBox ENTROPY_CLASS() = HeldFieldBox<HeldElement>;

ENTROPY_FUNCTION()
HeldElementBox makeHeldBox();

struct ENTROPY_CLASS() ElementPointee {
    ENTROPY_FIELD()
    int v = 0;
};

struct ENTROPY_CLASS() ElementNoDefault {
    ENTROPY_FUNCTION()
    explicit ElementNoDefault(int value);

    ENTROPY_FIELD()
    int v;
};

ENTROPY_FUNCTION()
std::vector<std::unique_ptr<ElementPointee>>& getElementUniques();

ENTROPY_FUNCTION()
std::vector<ElementNoDefault>& getElementNoDefaults();

ENTROPY_FUNCTION()
std::vector<long double>& getElementWide();

ENTROPY_FUNCTION()
std::vector<int> getElementInts();

struct ENTROPY_CLASS() ElementNoCopy {
    ENTROPY_FUNCTION()
    ElementNoCopy() = default;

    ElementNoCopy(const ElementNoCopy&) = delete;

    ENTROPY_FIELD()
    int v = 0;
};

struct ENTROPY_CLASS() ElementArrays {
    ENTROPY_FIELD()
    ElementNoDefault noDefaults[2];

    ENTROPY_FIELD()
    ElementNoCopy noCopies[2];

    ENTROPY_FIELD()
    ElementPointee pointees[2];

    ENTROPY_FIELD()
    long double samples[4];

    ENTROPY_FIELD()
    wchar_t name[16];

    ENTROPY_FIELD()
    std::shared_ptr<ElementPointee> slots[4];

    ENTROPY_FIELD()
    std::function<void()> hooks[2];

    ENTROPY_FIELD()
    volatile int flags[2];

    ENTROPY_FIELD()
    int plain[3];
};

ENTROPY_FUNCTION(nullable, "second")
int unnamedNullable(BorrowedTarget*, BorrowedTarget* second);

class ENTROPY_CLASS() DirectorUnsupportedVirtual {
public:
    ENTROPY_FUNCTION()
    DirectorUnsupportedVirtual() = default;

    virtual ~DirectorUnsupportedVirtual() = default;

    ENTROPY_FUNCTION()
    virtual void fire() = 0;

    ENTROPY_FUNCTION()
    virtual std::vector<int> label();
};

class ENTROPY_CLASS() DirectorScalarVirtual {
public:
    ENTROPY_FUNCTION()
    DirectorScalarVirtual() = default;

    virtual ~DirectorScalarVirtual() = default;

    ENTROPY_FUNCTION()
    virtual void fire() = 0;

    ENTROPY_FUNCTION()
    virtual double scale();
};

}
