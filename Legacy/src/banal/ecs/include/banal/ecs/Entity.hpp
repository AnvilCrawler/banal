#pragma once
// banal/ecs/Entity.hpp — the entity handle callers see (spec 05: "EnTT behind
// Scene/Entity wrappers").
//
// An Entity is a 32-bit EnTT identifier (24-bit index + 8-bit generation) kept
// as a plain integer, so no banal header other than Scene.hpp needs EnTT and so
// a handle survives a scene save/load as an opaque value. The generation bits
// are what make a stale handle fail `Scene::IsAlive` instead of silently
// pointing at a recycled slot.
#include <banal/core/Base.hpp>

namespace banal::ecs {

class Entity {
public:
    // EnTT's null identifier for the default traits (all bits set).
    static constexpr u32 kNullId = 0xFFFFFFFFu;

    Entity() = default;
    explicit constexpr Entity(u32 rawId) : m_id(rawId) {}

    static constexpr Entity Null() { return Entity(); }

    // True for a real identifier. Does NOT mean the entity is still alive —
    // that is Scene::IsAlive, which consults the registry's generation bits.
    constexpr bool IsValid() const { return m_id != kNullId; }
    constexpr u32 GetId() const { return m_id; }

    // Registry index (version stripped). EnTT 3.14's default 32-bit traits use a
    // 20-bit index (entity_mask 0xFFFFF) and a 12-bit version, so kNullId above
    // is exactly entt::null and no live entity can ever equal it. Stable
    // identity for maps/caches while an entity is alive.
    constexpr u32 GetIndex() const { return m_id & 0x000FFFFFu; }

    constexpr explicit operator bool() const { return IsValid(); }
    constexpr bool operator==(const Entity& other) const { return m_id == other.m_id; }
    constexpr bool operator!=(const Entity& other) const { return m_id != other.m_id; }
    // Canonical ordering: ascending identifier. Every ECS iteration and every
    // scene file is sorted this way, which is what makes update order and
    // serialization deterministic.
    constexpr bool operator<(const Entity& other) const { return m_id < other.m_id; }

private:
    u32 m_id = kNullId;
};

} // namespace banal::ecs
