#include "PhysicsWorld.hpp"
#include <banal/ecs/include/banal/ecs/Scene.hpp>
#include <banal/ecs/include/banal/ecs/Components.hpp>
#include <banal/core/Transform.hpp>
#include <cmath>

namespace banal {

PhysicsWorld::PhysicsWorld() {}
PhysicsWorld::~PhysicsWorld() {}

void PhysicsWorld::reset() {
    mBodies.clear();
}

void PhysicsWorld::sync(banal::ecs::Scene& scene) {
    // Carry velocity across frames. pull() only writes position back into
    // Transform, so the simulated velocity lives here; re-seeding it from
    // rb.initialVelocity on every sync would reset it each frame and gravity
    // would never accumulate (a free fall would creep instead of accelerating).
    std::unordered_map<u32, Vec3> previousVelocity;
    previousVelocity.reserve(mBodies.size());
    for (const auto& [id, body] : mBodies) {
        previousVelocity.emplace(id, body.velocity);
    }
    mBodies.clear();
    // Every entity that participates in physics carries Transform + RigidBody +
    // Collider. Read them in one pass so the sim state tracks the scene.
    scene.ForEach<ecs::Transform, ecs::RigidBody, ecs::Collider>(
        [this, &previousVelocity](ecs::Entity entity, const ecs::Transform& tf, const ecs::RigidBody& rb, const ecs::Collider& col) {
            SimBody body;
            body.position = tf.position;
            auto carried = previousVelocity.find(entity.GetId());
            body.velocity = (carried != previousVelocity.end()) ? carried->second : rb.initialVelocity;
            body.dynamic = rb.bodyType == ecs::BodyType::Dynamic;
            body.restitution = col.restitution;
            body.radius = col.radius;
            body.entity = entity;
            mBodies[entity.GetId()] = body;
        });
}

void PhysicsWorld::step(f32 dt) {
    if (dt <= 0.0f) {
        return;
    }
    for (auto& [id, body] : mBodies) {
        if (!body.dynamic) {
            continue;
        }
        // Semi-implicit Euler: velocity first, then position.
        body.velocity.y += sGravity * dt;
        body.velocity = body.velocity * (1.0f - 0.05f * dt); // simple linear damping
        body.position = body.position + body.velocity * dt;

        // Ground collision at y=0, body treated as a sphere of radius.
        const f32 floorY = sGroundY + body.radius;
        if (body.position.y < floorY) {
            body.position.y = floorY;
            if (body.velocity.y < 0.0f) {
                body.velocity.y = -body.velocity.y * body.restitution;
                // Kill tiny bounces so bodies come to rest instead of jittering.
                if (std::abs(body.velocity.y) < 0.05f) {
                    body.velocity.y = 0.0f;
                }
            }
        }
    }
}

void PhysicsWorld::pull(banal::ecs::Scene& scene) {
    scene.ForEach<ecs::Transform, ecs::RigidBody>(
        [this, &scene](ecs::Entity entity, ecs::Transform& tf, const ecs::RigidBody& rb) {
            if (rb.bodyType != ecs::BodyType::Dynamic) {
                return;
            }
            auto it = mBodies.find(entity.GetId());
            if (it == mBodies.end()) {
                return;
            }
            tf.position = it->second.position;
        });
}

void PhysicsWorld::update(banal::ecs::Scene& scene, f32 dt) {
    sync(scene);
    step(dt);
    pull(scene);
}

std::optional<PhysicsWorld::RaycastHit> PhysicsWorld::raycast(const Vec3& origin, const Vec3& direction, f32 maxDistance) {
    Vec3 dir = direction;
    const f32 len = std::sqrt(dir.Dot(dir));
    if (len < 1e-6f) {
        return std::nullopt;
    }
    dir = dir * (1.0f / len);

    std::optional<RaycastHit> best;
    for (const auto& [id, body] : mBodies) {
        // Solve |origin + t*dir - body.position| = body.radius, smallest t>0.
        const Vec3 oc = body.position - origin;
        const f32 b = oc.Dot(dir);
        const f32 c = oc.Dot(oc) - body.radius * body.radius;
        const f32 disc = b * b - c;
        if (disc < 0.0f) {
            continue;
        }
        const f32 t = b - std::sqrt(disc);
        if (t > 1e-4f && t <= maxDistance && (!best || t < best->distance)) {
            best = RaycastHit{t, body.entity};
        }
    }
    return best;
}

} // namespace banal
