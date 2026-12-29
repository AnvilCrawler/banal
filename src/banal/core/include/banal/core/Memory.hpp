#pragma once
// banal/core/Memory.hpp — reference-counted and scoped ownership.
// Spec 03 (memory and ownership) + 14 (Ref/Scope, Allman braces).
#include <banal/core/Base.hpp>
#include <utility>
#include <new>

namespace banal {

// Deletes an object in place so it can be constructed inside pre-allocated
// storage (used by Scope::Create and by the reflection default-constructor
// hook when deserializing into a scene).
template<typename T>
struct InplaceDeleter {
    void operator()(T* ptr) const { ptr->~T(); }
};

// Shared, copyable ownership (a minimal shared_ptr). The control block holds
// the reference count and the deleter, so Refs can be copied freely.
template<typename T>
class Ref {
public:
    Ref() = default;
    explicit Ref(T* ptr, void (*deleter)(void*)) : m_cb(new ControlBlock(ptr, deleter)) {}
    Ref(const Ref& other) : m_cb(other.m_cb) { incRef(); }
    Ref(Ref&& other) noexcept : m_cb(other.m_cb) { other.m_cb = nullptr; }
    Ref& operator=(const Ref& other) {
        if (this != &other) {
            release();
            m_cb = other.m_cb;
            incRef();
        }
        return *this;
    }
    Ref& operator=(Ref&& other) noexcept {
        if (this != &other) {
            release();
            m_cb = other.m_cb;
            other.m_cb = nullptr;
        }
        return *this;
    }
    // nullptr interop, so factories can read `if (Ref<Foo> foo = Foo::Load(...))` and
    // fail fast with `return nullptr;` instead of spelling out Ref<Foo>().
    Ref(std::nullptr_t) {}
    Ref& operator=(std::nullptr_t) {
        release();
        m_cb = nullptr;
        return *this;
    }
    bool operator==(std::nullptr_t) const { return get() == nullptr; }
    ~Ref() { release(); }

    T* get() const { return m_cb ? m_cb->ptr : nullptr; }
    T& operator*() const { return *get(); }
    T* operator->() const { return get(); }
    explicit operator bool() const { return get() != nullptr; }
    bool operator==(const Ref& o) const { return m_cb == o.m_cb; }
    long useCount() const { return m_cb ? m_cb->count : 0; }

    // Construct T in place inside freshly allocated storage.
    template<typename... Args>
    static Ref Create(Args&&... args) {
        void* storage = ::operator new(sizeof(T));
        T* ptr = ::new (storage) T(std::forward<Args>(args)...);
        return Ref(ptr, [](void* p) {
            static_cast<T*>(p)->~T(); // destruct, then free storage
            ::operator delete(p);
        });
    }

private:
    struct ControlBlock {
        T* ptr;
        void (*deleter)(void*);
        long count;
        ControlBlock(T* p, void (*d)(void*)) : ptr(p), deleter(d), count(1) {}
    };

    void incRef() { if (m_cb) ++m_cb->count; }
    void release() {
        if (!m_cb) return;
        if (--m_cb->count == 0) {
            m_cb->deleter(m_cb->ptr); // destructs T and frees storage
            delete m_cb;
        }
    }

    ControlBlock* m_cb = nullptr;
};

// Exclusive, move-only ownership. Deletes on destruction.
template<typename T>
class Scope {
public:
    Scope() = default;
    explicit Scope(T* ptr) : m_ptr(ptr) {}
    Scope(Scope&& other) noexcept : m_ptr(other.m_ptr) { other.m_ptr = nullptr; }
    Scope& operator=(Scope&& other) noexcept {
        if (this != &other) { delete m_ptr; m_ptr = other.m_ptr; other.m_ptr = nullptr; }
        return *this;
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
    bool operator==(std::nullptr_t) const { return m_ptr == nullptr; }
    ~Scope() { delete m_ptr; }

    T* get() const { return m_ptr; }
    T& operator*() const { return *m_ptr; }
    T* operator->() const { return m_ptr; }
    explicit operator bool() const { return m_ptr != nullptr; }

    template<typename... Args>
    static Scope Create(Args&&... args) {
        // Direct-init: the T* constructor is explicit, so `return new T(...)`
        // would be ill-formed copy-init.
        return Scope(new T(std::forward<Args>(args)...));
    }

private:
    T* m_ptr = nullptr;
};

} // namespace banal
