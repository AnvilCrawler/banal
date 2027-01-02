#pragma once
// banal/physics/PhysicsWorld.hpp — minimal deterministic physics world (spec 07).
//
// A stand-in for the Jolt integration: fixed-timestep semi-implicit Euler with
// gravity, a ground plane at y=0 and sphere raycasts. It exposes exactly the
// surface PhysicsSystem needs, so real Jolt can be dropped in behind this
// interface without touching the ECS sync code.
#include <banal/core/Base.hpp>
#include <banal/ecs/include/banal/ecs/Entity.hpp>
#include <banal/ecs/include/banal/ecs/Components.hpp>
#include <unordered_map>
#include <optional>

namespace banal {
namespace ecs { class Scene; }

class PhysicsWorld {
public:
    struct RaycastHit {
        f32 distance = 0.0f;
        banal::ecs::Entity entity;
    };

    PhysicsWorld();
    ~PhysicsWorld();

    // Drop all simulated bodies.
    void reset();

    // One fixed frame: push ECS components in, integrate, pull dynamic positions
    // back into Transform. Deterministic for a given scene + dt.
    void update(banal::ecs::Scene& scene, f32 dt);

    // Nearest sphere hit along the ray among simulated bodies.
    std::optional<RaycastHit> raycast(const Vec3& origin, const Vec3& direction, f32 maxDistance = 1000.0f);

    static constexpr f32 sGravity = -9.81f;
    static constexpr f32 sGroundY = 0.0f;

private:
    struct SimBody {
        Vec3 position{0.0f, 0.0f, 0.0f};
        Vec3 velocity{0.0f, 0.0f, 0.0f};
        f32 radius = 0.5f;
        f32 restitution = 0.3f;
        bool dynamic = false;
        banal::ecs::Entity entity;
    };

    void sync(banal::ecs::Scene& scene);
    void step(f32 dt);
    void pull(banal::ecs::Scene& scene);

    std::unordered_map<u32, SimBody> mBodies;
};

} // namespace banal
