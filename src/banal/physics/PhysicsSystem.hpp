#pragma once

#include <banal/ecs/include/banal/ecs/System.hpp>
#include "PhysicsWorld.hpp"
#include <optional>

namespace banal {

class PhysicsSystem : public banal::ecs::System {
public:
    PhysicsSystem();
    ~PhysicsSystem() override;

    const char* GetName() const override { return "PhysicsSystem"; }
    i32 GetPriority() const override { return 0; }

    void Update(banal::ecs::Scene& scene, f32 deltaTime) override;

    // Expose raycast to tests.
    std::optional<PhysicsWorld::RaycastHit> Raycast(const Vec3& origin, const Vec3& direction, f32 maxDistance = 1000.0f) {
        return m_world.raycast(origin, direction, maxDistance);
    }

    // Drop every simulated body (the next update resyncs from the scene).
    void Reset() { m_world.reset(); }

private:
    PhysicsWorld m_world;
};

} // namespace banal
