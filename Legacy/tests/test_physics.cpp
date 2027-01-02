#include <banal/physics/PhysicsSystem.hpp>
#include <banal/ecs/include/banal/ecs/Scene.hpp>
#include <banal/ecs/include/banal/ecs/Components.hpp>
#include <banal/core/Transform.hpp>
#include "test_harness.hpp"

BS_TEST_CASE(PhysicsSimpleFallingBox) {
    banal::ecs::Scene scene;
    auto entity = scene.CreateEntity("box");
    scene.AddComponent<banal::ecs::Transform>(entity) = { {0.0f, 10.0f, 0.0f}, {0.0f,0.0f,0.0f,1.0f}, {1.0f,1.0f,1.0f} };
    auto& rb = scene.AddComponent<banal::ecs::RigidBody>(entity);
    rb.mass = 1.0f;
    rb.bodyType = banal::ecs::BodyType::Dynamic;
    rb.linearDamping = 1.0f;
    rb.angularDamping = 8.0f;
    auto& col = scene.AddComponent<banal::ecs::Collider>(entity);
    col.shape = banal::ecs::ColliderShape::Box;
    col.size = {1.0f,1.0f,1.0f};
    col.center = {0.0f,0.0f,0.0f};

    banal::PhysicsSystem physics;
    for (int i=0; i<60; ++i) {
        physics.Update(scene, 1.0f/60.0f);
    }
    const auto* tf = scene.GetComponent<banal::ecs::Transform>(entity);
    BS_CHECK(tf != nullptr);
    BS_CHECK(tf->position.y < 10.0f);
    BS_CHECK(tf->position.y >= 0.9f);

    banal::Vec3 origin(0.0f, 15.0f, 0.0f);
    banal::Vec3 direction(0.0f, -1.0f, 0.0f);
    auto hitOpt = physics.Raycast(origin, direction, 100.0f);
    BS_CHECK(hitOpt.has_value());
    BS_CHECK(hitOpt->entity == entity);
}

// Regression: a free-falling body must accelerate under gravity across
// simulated frames. Velocity lives in the physics world between updates, so
// re-seeding it from RigidBody.initialVelocity on every sync would reset it
// and the body would creep ~0.16 m in the first second instead of falling
// s = 1/2 g t^2 = 4.905 m.
BS_TEST_CASE(PhysicsFreeFallOneSecond) {
    banal::ecs::Scene scene;
    auto entity = scene.CreateEntity("faller");
    scene.AddComponent<banal::ecs::Transform>(entity) = { {0.0f, 100.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f} };
    auto& rb = scene.AddComponent<banal::ecs::RigidBody>(entity);
    rb.bodyType = banal::ecs::BodyType::Dynamic;
    auto& col = scene.AddComponent<banal::ecs::Collider>(entity);
    col.shape = banal::ecs::ColliderShape::Sphere;
    col.radius = 0.5f;

    banal::PhysicsSystem physics;
    for (int i = 0; i < 60; ++i) {
        physics.Update(scene, 1.0f / 60.0f);
    }
    const auto* tf = scene.GetComponent<banal::ecs::Transform>(entity);
    BS_CHECK(tf != nullptr);
    const float fall = 100.0f - tf->position.y;
    // 4.905 m expected; the world's 0.05/s linear damping shaves it to ~4.90.
    BS_CHECK(fall > 4.80f);
    BS_CHECK(fall < 5.00f);
}
