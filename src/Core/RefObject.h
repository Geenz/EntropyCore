//
// Created by goodh on 9/17/2025.
//

#pragma once
#include <cstddef>
#include <functional>
#include <type_traits>
#include <utility>

#include "../TypeSystem/Annotations.h"
#include "EntropyObject.h"
#include "WeakControlBlock.h"

namespace EntropyEngine::Core
{

struct adopt_t
{
    explicit adopt_t() = default;
};
struct retain_t
{
    explicit retain_t() = default;
};
inline constexpr adopt_t adopt{};
inline constexpr retain_t retain{};

template <typename T>
class RefObject
{
    static_assert(std::is_base_of_v<EntropyObject, T>, "T must derive from EntropyObject");

    T* _ptr = nullptr;

public:
    RefObject() noexcept = default;

    // Adopting constructor (default behavior)
    ENTROPY_FUNCTION(Adopt)
    explicit RefObject(T* ptr) noexcept : _ptr(ptr) {}

    // Explicit tag-based constructors to clarify intent
    explicit RefObject(adopt_t, T* ptr) noexcept : _ptr(ptr) {}
    explicit RefObject(retain_t, T* ptr) noexcept : _ptr(nullptr) {
        if (ptr && ptr->tryRetain()) _ptr = ptr;
    }

    ~RefObject() noexcept {
        if (_ptr) _ptr->release();
    }

    RefObject(RefObject&& other) noexcept : _ptr(std::exchange(other._ptr, nullptr)) {}

    RefObject& operator=(RefObject&& other) noexcept {
        if (this != &other) {
            if (_ptr) _ptr->release();
            _ptr = std::exchange(other._ptr, nullptr);
        }
        return *this;
    }

    RefObject(const RefObject& other) noexcept : _ptr(other._ptr) {
        if (_ptr && !_ptr->tryRetain()) {
            _ptr = nullptr;
        }
    }

    RefObject& operator=(const RefObject& other) noexcept {
        if (this != &other) {
            T* newPtr = other._ptr;
            if (newPtr && !newPtr->tryRetain()) {
                newPtr = nullptr;
            }
            T* old = _ptr;
            _ptr = newPtr;
            if (old) old->release();
        }
        return *this;
    }

    // Converting copy ctor from RefObject<U> where U derives from T (upcast)
    template <class U, class = std::enable_if_t<std::is_base_of_v<T, U>>>
    RefObject(const RefObject<U>& other) noexcept : _ptr(static_cast<T*>(other.get())) {
        if (_ptr && !_ptr->tryRetain()) {
            _ptr = nullptr;
        }
    }

    // Converting move ctor from RefObject<U> where U derives from T (upcast)
    template <class U, class = std::enable_if_t<std::is_base_of_v<T, U>>>
    RefObject(RefObject<U>&& other) noexcept : _ptr(static_cast<T*>(other.detach())) {}

    // Converting copy assignment
    template <class U, class = std::enable_if_t<std::is_base_of_v<T, U>>>
    RefObject& operator=(const RefObject<U>& other) noexcept {
        T* newPtr = static_cast<T*>(other.get());
        if (_ptr != newPtr) {
            if (newPtr && !newPtr->tryRetain()) {
                newPtr = nullptr;
            }
            T* old = _ptr;
            _ptr = newPtr;
            if (old) old->release();
        }
        return *this;
    }

    // Converting move assignment
    template <class U, class = std::enable_if_t<std::is_base_of_v<T, U>>>
    RefObject& operator=(RefObject<U>&& other) noexcept {
        if (_ptr) {
            _ptr->release();
        }

        _ptr = static_cast<T*>(other.detach());
        return *this;
    }

    T* get() const noexcept {
        return _ptr;
    }
    T* operator->() const noexcept {
        return _ptr;
    }
    T& operator*() const noexcept {
        return *_ptr;
    }
    explicit operator bool() const noexcept {
        return _ptr != nullptr;
    }

    [[nodiscard]] T* detach() noexcept {
        return std::exchange(_ptr, nullptr);
    }

    void reset(T* ptr = nullptr) noexcept {
        if (ptr == _ptr) return;  // no-op if identical
        if (ptr) ptr->retain();   // take ownership of new before dropping old
        T* old = _ptr;
        _ptr = ptr;
        if (old) old->release();
    }

    friend void swap(RefObject& a, RefObject& b) noexcept {
        using std::swap;
        swap(a._ptr, b._ptr);
    }

    friend bool operator==(const RefObject& a, const RefObject& b) noexcept {
        return a._ptr == b._ptr;
    }
    friend bool operator!=(const RefObject& a, const RefObject& b) noexcept {
        return !(a == b);
    }
    friend bool operator<(const RefObject& a, const RefObject& b) noexcept {
        return std::less<const T*>{}(a._ptr, b._ptr);
    }
};

/**
 * @brief Non-owning weak reference to an EntropyObject, guarded by a control block
 *
 * The first WeakRef to an object moves its strong count into a WeakControlBlock shared by every WeakRef to it.
 * lock() takes a strong reference only while that count is nonzero, so it never returns a destroyed object, and a
 * new object at a reused address never revives an old WeakRef.
 *
 * Bindings expose construction, copying, lock(), expired() and reset() as ordinary methods. Name each exported
 * specialization with an annotated alias. The binding owns the WeakRef value; only a successful lock owns a
 * strong reference to the target. tryLock() remains a native diagnostic API.
 *
 * A WeakRef also works for stack, member, unique_ptr and static objects: once their destructor has run, expired()
 * is true and lock() is empty. Calling lock() while such an object's destructor is running is undefined.
 *
 * @code
 * RefObject<Mesh> mesh = meshService->createMesh();
 * WeakRef<Mesh> weak = mesh;
 *
 * // Later, safely try to use:
 * if (auto locked = weak.lock()) {
 *     locked->render();  // Safe: locked holds a strong reference
 * } // else: mesh was destroyed
 * WeakRef<Mesh>::LockResult result = weak.tryLock();  // result.status: Locked, Empty or Expired
 * @endcode
 */
template <typename T>
class ENTROPY_CLASS() WeakRef
{
    static_assert(std::is_base_of_v<EntropyObject, T>, "T must derive from EntropyObject");

    WeakControlBlock* _block = nullptr;
    T* _ptr = nullptr;  // Stored pointer to handle virtual offsets correctly without RTTI

public:
    ENTROPY_FUNCTION()
    WeakRef() noexcept = default;

    /// Construct from raw pointer (acquires weak block)
    explicit WeakRef(T* ptr) noexcept : _ptr(ptr) {
        if (ptr) {
            _block = ptr->getWeakControlBlock();
            _block->retain();
        }
    }

    /// Construct from RefObject
    ENTROPY_FUNCTION()
    WeakRef(const RefObject<T>& ref) noexcept : WeakRef(ref.get()) {}

    /// Construct from derived RefObject
    template <class U, class = std::enable_if_t<std::is_base_of_v<T, U>>>
    WeakRef(const RefObject<U>& ref) noexcept : WeakRef(static_cast<T*>(ref.get())) {}

    ~WeakRef() noexcept {
        reset();
    }

    ENTROPY_FUNCTION()
    WeakRef(const WeakRef& other) noexcept : _block(other._block), _ptr(other._ptr) {
        if (_block) _block->retain();
    }

    WeakRef& operator=(const WeakRef& other) noexcept {
        if (this != &other) {
            if (other._block) other._block->retain();
            reset();
            _block = other._block;
            _ptr = other._ptr;
        }
        return *this;
    }

    WeakRef(WeakRef&& other) noexcept
        : _block(std::exchange(other._block, nullptr)), _ptr(std::exchange(other._ptr, nullptr)) {}

    WeakRef& operator=(WeakRef&& other) noexcept {
        if (this != &other) {
            reset();
            _block = std::exchange(other._block, nullptr);
            _ptr = std::exchange(other._ptr, nullptr);
        }
        return *this;
    }

    /// Assign from RefObject
    WeakRef& operator=(const RefObject<T>& ref) noexcept {
        reset();
        _ptr = ref.get();
        if (_ptr) {
            _block = _ptr->getWeakControlBlock();
            _block->retain();
        }
        return *this;
    }

    /// Assign from derived RefObject
    template <class U, class = std::enable_if_t<std::is_base_of_v<T, U>>>
    WeakRef& operator=(const RefObject<U>& ref) noexcept {
        reset();
        _ptr = static_cast<T*>(ref.get());

        if (_ptr) {
            _block = _ptr->getWeakControlBlock();
            _block->retain();
        }

        return *this;
    }

    /// Clear the reference. Needed so `weak = {}` resolves unambiguously to this
    /// overload instead of tying between the copy/move/RefObject<T> conversions.
    WeakRef& operator=(std::nullptr_t) noexcept {
        reset();
        return *this;
    }

    /// tryLock()'s answer: Locked (ref holds the object), Empty (no object referenced) or Expired (the object died).
    struct LockResult {
        enum class Status {
            Locked,
            Empty,
            Expired
        } status = Status::Empty;
        RefObject<T> ref;
    };

    /// Like lock(), and says why it failed: Empty when this WeakRef holds no object, Expired once the object died.
    [[nodiscard]] LockResult tryLock() const noexcept {
        if (!_block || !_ptr) {
            return LockResult{};
        }

        if (!_block->tryRetainStrong()) {
            return LockResult{LockResult::Status::Expired, RefObject<T>()};
        }

        return LockResult{LockResult::Status::Locked, RefObject<T>(adopt, _ptr)};
    }

    /**
     * @brief Attempt to acquire a strong reference
     *
     * Safely checks if the object is still alive using the control block.
     * @return RefObject<T> if successful, empty RefObject if expired
     */
    ENTROPY_FUNCTION()
    [[nodiscard]] RefObject<T> lock() const noexcept {
        return tryLock().ref;
    }

    ENTROPY_FUNCTION()
    [[nodiscard]] bool expired() const noexcept {
        if (!_block) {
            return true;
        }

        return _block->strong.load(std::memory_order_acquire) == 0;
    }

    ENTROPY_FUNCTION()
    void reset() noexcept {
        if (_block) {
            _block->release();
            _block = nullptr;
        }
        _ptr = nullptr;
    }

    friend bool operator==(const WeakRef& a, const WeakRef& b) noexcept {
        return a._ptr == b._ptr;  // Comparing pointers is more semantically correct for equality
    }
    friend bool operator!=(const WeakRef& a, const WeakRef& b) noexcept {
        return !(a == b);
    }
};

template <typename T, typename... Args>
ENTROPY_FUNCTION()
[[nodiscard]] RefObject<T> makeRef(Args&&... args) {
    T* ptr = new T(std::forward<Args>(args)...);
    if (EntropyObjectMemoryHooks::onAlloc) {
        // Pass actual class name for tracking visibility
        EntropyObjectMemoryHooks::onAlloc(static_cast<EntropyObject*>(ptr), sizeof(T), ptr->className());
    }
    return RefObject<T>(ptr);
}

// Transparent hasher/equality for heterogeneous lookup by raw pointer
template <class T>
struct RefPtrHash
{
    using is_transparent = void;
    size_t operator()(const RefObject<T>& r) const noexcept {
        return std::hash<const T*>{}(r.get());
    }
    size_t operator()(const T* p) const noexcept {
        return std::hash<const T*>{}(p);
    }
};

template <class T>
struct RefPtrEq
{
    using is_transparent = void;
    bool operator()(const RefObject<T>& a, const RefObject<T>& b) const noexcept {
        return a.get() == b.get();
    }
    bool operator()(const RefObject<T>& a, const T* b) const noexcept {
        return a.get() == b;
    }
    bool operator()(const T* a, const RefObject<T>& b) const noexcept {
        return a == b.get();
    }
};

// Casting helpers: wrap the same underlying pointer and RETAIN it to avoid double-release
template <class To, class From>
RefObject<To> ref_static_cast(const RefObject<From>& r) noexcept {
    if (auto p = static_cast<To*>(r.get())) {
        if (p->tryRetain()) return RefObject<To>(adopt, p);
    }
    return RefObject<To>{};
}

template <class To, class From>
RefObject<To> ref_dynamic_cast(const RefObject<From>& r) noexcept {
    if (auto p = dynamic_cast<To*>(r.get())) {
        if (p->tryRetain()) return RefObject<To>(adopt, p);
    }
    return RefObject<To>{};
}

}  // namespace EntropyEngine::Core

// Hash support for RefObject<T> by identity
namespace std
{
template <class T>
struct hash<EntropyEngine::Core::RefObject<T>>
{
    size_t operator()(const EntropyEngine::Core::RefObject<T>& r) const noexcept {
        return std::hash<const T*>{}(r.get());
    }
};
}  // namespace std
