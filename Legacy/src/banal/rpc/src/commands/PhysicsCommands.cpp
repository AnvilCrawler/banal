#include <banal/rpc/Command.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/Helpers.hpp>

#include <banal/physics/PhysicsSystem.hpp>

#include <map>
#include <string>
#include <vector>

namespace banal::rpc {

// Physics commands (spec 07): the deterministic stand-in world behind
// PhysicsSystem. Bodies are the scene's Transform+RigidBody+Collider triples;
// stepping pushes them in, integrates and pulls dynamic positions back.
namespace {

PhysicsSystem& RequirePhysics(BanalContext& ctx) {
    PhysicsSystem* system = ctx.Scene().GetSystem<PhysicsSystem>();
    if (system == nullptr) {
        throw std::runtime_error("physics system is not attached to the scene");
    }
    return *system;
}

Vec3 ReadVec3(const Json& params, const std::string& key) {
    const Json& v = cmd::Require(params, key);
    if (!v.isArray() || v.asArray().size() != 3) {
        throw std::runtime_error("parameter '" + key + "' must be an array of 3 numbers");
    }
    return Vec3{static_cast<f32>(v[0].asFloat()), static_cast<f32>(v[1].asFloat()),
                static_cast<f32>(v[2].asFloat())};
}

Json Vec3ToJson(const Vec3& v) {
    Json arr = Json(std::vector<Json>{});
    arr.push_back(Json(static_cast<f64>(v.x)));
    arr.push_back(Json(static_cast<f64>(v.y)));
    arr.push_back(Json(static_cast<f64>(v.z)));
    return arr;
}

} // namespace

void RegisterPhysicsCommands(CommandRegistry& registry) {
    registry.Register(Command(
        "physics.step", Category::Physics,
        "Step the physics world once (sync, integrate, pull).",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                PhysicsSystem& physics = RequirePhysics(ctx);
                f32 deltaTime = ctx.Scene().GetSettings().fixedTimestep;
                if (params.contains("deltaTime") && params["deltaTime"].isNumber()) {
                    deltaTime = static_cast<f32>(params["deltaTime"].asFloat());
                }
                physics.Update(ctx.Scene(), deltaTime);
                return CommandResult::Ok(
                    Json(std::map<std::string, Json>{{"stepped", Json(true)},
                                                     {"deltaTime", Json(static_cast<f64>(deltaTime))}}));
            });
        }));

    registry.Register(Command(
        "physics.raycast", Category::Physics,
        "Raycast against the simulated bodies; returns the nearest hit.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                PhysicsSystem& physics = RequirePhysics(ctx);
                const Vec3 origin = ReadVec3(params, "origin");
                const Vec3 direction = ReadVec3(params, "direction");
                f32 maxDistance = 1000.0f;
                if (params.contains("maxDistance") && params["maxDistance"].isNumber()) {
                    maxDistance = static_cast<f32>(params["maxDistance"].asFloat());
                }
                const std::optional<PhysicsWorld::RaycastHit> hit =
                    physics.Raycast(origin, direction, maxDistance);
                Json data;
                if (hit.has_value()) {
                    data.set("hit", Json(true));
                    data.set("distance", Json(static_cast<f64>(hit->distance)));
                    data.set("id", Json(cmd::RpcEntityId(hit->entity)));
                } else {
                    data.set("hit", Json(false));
                }
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "physics.list_bodies", Category::Physics,
        "List the scene's physics bodies (Transform + RigidBody entities).",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                Json list = Json(std::vector<Json>{});
                ctx.Scene().ForEach<ecs::Transform, ecs::RigidBody>(
                    [&](ecs::Entity entity, ecs::Transform& transform, ecs::RigidBody& body) {
                        Json item;
                        item.set("id", Json(cmd::RpcEntityId(entity)));
                        item.set("name", Json(cmd::EntityName(ctx.Scene(), entity)));
                        item.set("position", Vec3ToJson(transform.position));
                        item.set("dynamic", Json(body.bodyType == ecs::BodyType::Dynamic));
                        item.set("bodyType", Json(static_cast<i64>(body.bodyType)));
                        list.push_back(std::move(item));
                    });
                Json data;
                data.set("bodies", std::move(list));
                data.set("count", Json(static_cast<i64>(data["bodies"].asArray().size())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "physics.list_colliders", Category::Physics,
        "List the scene's colliders with shape and size.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                Json list = Json(std::vector<Json>{});
                ctx.Scene().ForEach<ecs::Collider>(
                    [&](ecs::Entity entity, ecs::Collider& collider) {
                        Json item;
                        item.set("id", Json(cmd::RpcEntityId(entity)));
                        item.set("name", Json(cmd::EntityName(ctx.Scene(), entity)));
                        item.set("shape", Json(static_cast<i64>(collider.shape)));
                        item.set("radius", Json(static_cast<f64>(collider.radius)));
                        item.set("size", Vec3ToJson(collider.size));
                        item.set("isTrigger", Json(collider.isTrigger));
                        list.push_back(std::move(item));
                    });
                Json data;
                data.set("colliders", std::move(list));
                data.set("count", Json(static_cast<i64>(data["colliders"].asArray().size())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "physics.settings_get", Category::Physics,
        "Physics settings: gravity, fixed timestep, ground plane.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const ecs::SceneSettings& settings = ctx.Scene().GetSettings();
                Json data;
                data.set("gravity", Vec3ToJson(settings.gravity));
                data.set("fixedTimestep", Json(static_cast<f64>(settings.fixedTimestep)));
                data.set("groundY", Json(static_cast<f64>(PhysicsWorld::sGroundY)));
                data.set("defaultGravity", Json(static_cast<f64>(PhysicsWorld::sGravity)));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "physics.settings_set", Category::Physics,
        "Set physics settings (gravity, fixedTimestep) on the scene.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                ecs::SceneSettings& settings = ctx.Scene().GetSettings();
                if (params.contains("gravity")) {
                    settings.gravity = ReadVec3(params, "gravity");
                }
                if (params.contains("fixedTimestep") && params["fixedTimestep"].isNumber()) {
                    const f32 timestep = static_cast<f32>(params["fixedTimestep"].asFloat());
                    if (timestep <= 0.0f) {
                        return CommandResult::Fail("fixedTimestep must be positive");
                    }
                    settings.fixedTimestep = timestep;
                }
                ctx.MarkDirty();
                Json data;
                data.set("gravity", Vec3ToJson(settings.gravity));
                data.set("fixedTimestep", Json(static_cast<f64>(settings.fixedTimestep)));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "physics.stats", Category::Physics,
        "Physics statistics: body, collider and dynamic counts.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                i64 bodies = 0;
                i64 dynamic = 0;
                i64 colliders = 0;
                ctx.Scene().ForEach<ecs::Transform, ecs::RigidBody>(
                    [&](ecs::Entity, ecs::Transform&, ecs::RigidBody& body) {
                        ++bodies;
                        if (body.bodyType == ecs::BodyType::Dynamic) {
                            ++dynamic;
                        }
                    });
                ctx.Scene().ForEach<ecs::Collider>(
                    [&](ecs::Entity, ecs::Collider&) { ++colliders; });
                Json data;
                data.set("bodies", Json(bodies));
                data.set("dynamic", Json(dynamic));
                data.set("colliders", Json(colliders));
                data.set("gravity", Json(static_cast<f64>(ctx.Scene().GetSettings().gravity.y)));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "physics.reset", Category::Physics,
        "Drop every simulated body; the next step resyncs from the scene.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                RequirePhysics(ctx).Reset();
                return CommandResult::Ok(
                    Json(std::map<std::string, Json>{{"reset", Json(true)}}));
            });
        }));
}

} // namespace banal::rpc