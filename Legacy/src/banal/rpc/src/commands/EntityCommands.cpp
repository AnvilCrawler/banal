#include <banal/rpc/Command.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/Helpers.hpp>

namespace banal::rpc {

// Entity commands: create, inspect, rename, remove and parent entities
// (spec 11).
void RegisterEntityCommands(CommandRegistry& registry) {
    registry.Register(Command(
        "entity.create", Category::Entity,
        "Create an entity (optional 'name'). Returns the new entity.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            ecs::Scene& scene = ctx.Scene();
            std::string name = cmd::GetString(params, "name", "");
            ecs::Entity entity = scene.CreateEntity(name);
            return CommandResult::Ok(cmd::EntityToJson(scene, entity));
        }));

    registry.Register(Command(
        "entity.get", Category::Entity,
        "Get one entity by id or name, with its components.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            ecs::Scene& scene = ctx.Scene();
            ecs::Entity entity = cmd::GetEntity(scene, params);
            return CommandResult::Ok(cmd::EntityToJson(scene, entity));
        }));

    registry.Register(Command(
        "entity.list", Category::Entity,
        "List every entity in the active scene.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            const ecs::Scene& scene = ctx.Scene();
            Json list = Json(std::vector<Json>{});
            for (const ecs::Entity& e : scene.GetEntities()) {
                list.push_back(cmd::EntityToJson(scene, e));
            }
            Json data;
            data.set("count", Json(static_cast<i64>(list.asArray().size())));
            data.set("entities", std::move(list));
            return CommandResult::Ok(std::move(data));
        }));

    registry.Register(Command(
        "entity.rename", Category::Entity,
        "Rename an entity by id or name.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            ecs::Scene& scene = ctx.Scene();
            ecs::Entity entity = cmd::GetEntity(scene, params);
            const std::string name = cmd::RequireString(params, "name");
            cmd::SetEntityName(scene, entity, name);
            return CommandResult::Ok(cmd::EntityToJson(scene, entity));
        }));

    registry.Register(Command(
        "entity.remove", Category::Entity,
        "Remove an entity by id or name.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            ecs::Scene& scene = ctx.Scene();
            ecs::Entity entity = cmd::GetEntity(scene, params);
            scene.DestroyEntity(entity);
            scene.FlushDeferred();
            Json data;
            data.set("removed", Json(cmd::RpcEntityId(entity)));
            data.set("entityCount", Json(static_cast<i64>(scene.GetEntityCount())));
            return CommandResult::Ok(std::move(data));
        }));

    registry.Register(Command(
        "entity.set_parent", Category::Entity,
        "Set the parent of an entity (by id or name).",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            ecs::Scene& scene = ctx.Scene();
            ecs::Entity child = cmd::GetEntity(scene, params);
            const std::string parentName = cmd::GetString(params, "parent", "");
            ecs::Entity parent;
            if (!parentName.empty()) {
                parent = cmd::GetEntity(scene, Json(std::map<std::string, Json>{{"name", Json(parentName)}}));
            }
            scene.SetParent(child, parent);
            Json data = Json(std::map<std::string, Json>{
                {"child", Json(cmd::RpcEntityId(child))}});
            data.set("parent", Json(cmd::RpcEntityId(parent)));
            return CommandResult::Ok(std::move(data));
        }));

    registry.Register(Command(
        "entity.get_children", Category::Entity,
        "List the children of an entity (by id or name).",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            ecs::Scene& scene = ctx.Scene();
            ecs::Entity entity = cmd::GetEntity(scene, params);
            Json list = Json(std::vector<Json>{});
            for (const ecs::Entity& c : scene.GetChildren(entity)) {
                list.push_back(cmd::EntityToJson(scene, c));
            }
            Json data;
            data.set("entity", Json(cmd::RpcEntityId(entity)));
            data.set("children", std::move(list));
            return CommandResult::Ok(std::move(data));
        }));
}

} // namespace banal::rpc
