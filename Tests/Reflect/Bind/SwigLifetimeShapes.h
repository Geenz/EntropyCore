#pragma once

#include "FixtureApi.h"

namespace fixture {

class ENTROPY_CLASS() ValidLifetime {
public:
    ENTROPY_FUNCTION(Retain)
    void retain() const noexcept;

    ENTROPY_FUNCTION(Release)
    void release() const noexcept;
};

class ENTROPY_CLASS() ThrowingRelease {
public:
    ENTROPY_FUNCTION(Retain)
    void retain() const noexcept;

    ENTROPY_FUNCTION(Release)
    void release() const;
};

class ENTROPY_CLASS() ReturningRelease {
public:
    ENTROPY_FUNCTION(Retain)
    void retain() const noexcept;

    ENTROPY_FUNCTION(Release)
    unsigned release() const noexcept;
};

class ENTROPY_CLASS() ParameterRetain {
public:
    ENTROPY_FUNCTION(Retain)
    void retain(int by) const noexcept;

    ENTROPY_FUNCTION(Release)
    void release() const noexcept;
};

class ENTROPY_CLASS() RetainOnly {
public:
    ENTROPY_FUNCTION(Retain)
    void retain() const noexcept;
};

class ENTROPY_CLASS() ReleaseOnly {
public:
    ENTROPY_FUNCTION(Release)
    void release() const noexcept;
};

class ENTROPY_CLASS() InheritedBase {
public:
    virtual ~InheritedBase() = default;

    ENTROPY_FUNCTION(Retain)
    void retain() noexcept;

    ENTROPY_FUNCTION(Release)
    virtual void release() noexcept;
};

class ENTROPY_CLASS() InheritedRelease : public InheritedBase {
public:
    ENTROPY_FUNCTION(Release)
    void release() noexcept override;
};

class ENTROPY_CLASS() InvalidStoreMode {
public:
    ENTROPY_FUNCTION(lifetime, "this", "target")
    ENTROPY_FUNCTION(lifetime_store, "targets", "discard", "target")
    void keep(ValidLifetime* target);
};

}
