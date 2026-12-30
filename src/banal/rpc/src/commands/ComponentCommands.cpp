#include <banal/rpc/Command.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/Helpers.hpp>

namespace banal::rpc {

// Component commands: add/read/write/remove components by name on an entity
// (spec 11). These go through the Scene's string-addressable component API, so
// they work for any registered component without a C++ type.
void RegisterComponentCommands(CommandRegistry& registry) {
    registry.Register(Command(
        "component.add", Category::Component,
        "Add a component to an entity (by id or name). Optional 'value' JSON "
        "initializes fields; omit for defaults.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            ecs::Scene& scene = ctx.Scene();
            ecs::Entity entity = cmd::GetEntity(scene, params);
            const std::string name = cmd::RequireString(params, "component");
            bool ok;
            if (params.contains("value") && params["value"].isObject()) {
                ok = scene.AddComponentFromJson(entity, name, params["value"]);
            } else {
                ok = scene.AddComponentByName(entity, name);
            }
            if (!ok) {
                return CommandResult::Fail("unknown component: " + name);
            }
            return CommandResult::Ok(cmd::EntityToJson(scene, entity));
        }));

    registry.Register(Command(
        "component.get", Category::Component,
        "Get the serialized value of one component on an entity.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            ecs::Scene& scene = ctx.Scene();
            ecs::Entity entity = cmd::GetEntity(scene, params);
            const std::string name = cmd::RequireString(params, "component");
            if (!scene.HasComponentByName(entity, name)) {
                return CommandResult::Fail("entity has no component: " + name);
            }
            Json data;
            data.set("entity", Json(cmd::RpcEntityId(entity)));
            data.set("component", Json(name));
            data.set("value", scene.SerializeComponent(entity, name));
            return CommandResult::Ok(std::move(data));
        }));

    registry.Register(Command(
        "component.set", Category::Component,
        "Set one field of a component on an entity.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            ecs::Scene& scene = ctx.Scene();
            ecs::Entity entity = cmd::GetEntity(scene, params);
            const std::string component = cmd::RequireString(params, "component");
            const std::string field = cmd::RequireString(params, "field");
            const Json& value = cmd::Require(params, "value");
            if (!scene.HasComponentByName(entity, component)) {
                return CommandResult::Fail("entity has no component: " + component);
            }
            if (!scene.SetComponentField(entity, component, field, value)) {
                return CommandResult::Fail("unknown field: " + component + "." + field);
            }
            Json data;
            data.set("component", Json(component));
            data.set("field", Json(field));
            data.set("value", scene.SerializeComponent(entity, component));
            return CommandResult::Ok(std::move(data));
        }));

    registry.Register(Command(
        "component.remove", Category::Component,
        "Remove a component from an entity.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            ecs::Scene& scene = ctx.Scene();
            ecs::Entity entity = cmd::GetEntity(scene, params);
            const std::string name = cmd::RequireString(params, "component");
            scene.RemoveComponentByName(entity, name);
            return CommandResult::Ok(cmd::EntityToJson(scene, entity));
        }));

    registry.Register(Command(
        "component.list", Category::Component,
        "List the component names attached to an entity.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            ecs::Scene& scene = ctx.Scene();
            ecs::Entity entity = cmd::GetEntity(scene, params);
            Json list = Json(std::vector<Json>{});
            for (const std::string& name : scene.GetComponentNames(entity)) {
                list.push_back(Json(name));
            }
            Json data;
            data.set("entity", Json(cmd::RpcEntityId(entity)));
            data.set("components", std::move(list));
            return CommandResult::Ok(std::move(data));
        }));

    registry.Register(Command(
        "component.fields", Category::Component,
        "List the writable field names of a component (from reflection).",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            ecs::Scene& scene = ctx.Scene();
            ecs::Entity entity = cmd::GetEntity(scene, params);
            const std::string name = cmd::RequireString(params, "component");
            if (!scene.HasComponentByName(entity, name)) {
                return CommandResult::Fail("entity has no component: " + name);
            }
            Json value = scene.SerializeComponent(entity, name);
            Json fields = Json(std::vector<Json>{});
            if (value.isObject()) {
                for (const auto& [field, /*value*/ _] : value.asObject()) {
                    fields.push_back(Json(field));
                }
            }
            Json data;
            data.set("component", Json(name));
            data.set("fields", std::move(fields));
            return CommandResult::Ok(std::move(data));
        }));
}

} // namespace banal::rpc
