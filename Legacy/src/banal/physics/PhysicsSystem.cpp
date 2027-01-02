#include "PhysicsSystem.hpp"
#include <banal/ecs/include/banal/ecs/Scene.hpp>

namespace banal {

PhysicsSystem::PhysicsSystem() {}

PhysicsSystem::~PhysicsSystem() = default;

void PhysicsSystem::Update(banal::ecs::Scene& scene, f32 deltaTime) {
    // Sync, step, pull in one frame.
    m_world.update(scene, deltaTime);
}

} // namespace banal
