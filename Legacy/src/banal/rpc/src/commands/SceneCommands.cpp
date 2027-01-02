#include <banal/rpc/Command.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/Helpers.hpp>

namespace banal::rpc {

// Scene commands: inspect and manage the named-scene store (spec 11).
void RegisterSceneCommands(CommandRegistry& registry) {
    registry.Register(Command(
        "scene.get", Category::Scene,
        "Get the active scene: name, entity count and settings.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            const ecs::Scene& scene = ctx.Scene();
            const ecs::SceneSettings& s = scene.GetSettings();
            Json data;
            data.set("name", Json(scene.GetName()));
            data.set("entityCount", Json(static_cast<i64>(scene.GetEntityCount())));
            Json settings;
            settings.set("gravity", Json(std::vector<Json>{Json(s.gravity.x), Json(s.gravity.y),
                                                           Json(s.gravity.z)}));
            settings.set("ambientColor",
                          Json(std::vector<Json>{Json(s.ambientColor.r), Json(s.ambientColor.g),
                                                 Json(s.ambientColor.b), Json(s.ambientColor.a)}));
            settings.set("fixedTimestep", Json(s.fixedTimestep));
            settings.set("fogDensity", Json(s.fogDensity));
            settings.set("fogEnabled", Json(s.fogEnabled));
            data.set("settings", std::move(settings));
            return CommandResult::Ok(std::move(data));
        }));

    registry.Register(Command(
        "scene.rename", Category::Scene,
        "Rename the active scene.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            const std::string name = cmd::RequireString(params, "name");
            ctx.Scenes().Rename(ctx.SceneName(), name);
            return CommandResult::Ok(Json(std::map<std::string, Json>{{"name", Json(name)}}));
        }));

    registry.Register(Command(
        "scene.set_setting", Category::Scene,
        "Set a scene setting: gravity [x,y,z], ambientColor [r,g,b,a], "
        "fixedTimestep, fogDensity, fogEnabled.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            ecs::Scene& scene = ctx.Scene();
            ecs::SceneSettings& s = scene.GetSettings();
            const std::string key = cmd::RequireString(params, "setting");
            const Json& value = cmd::Require(params, "value");
            if (key == "gravity") {
                if (!value.isArray() || value.asArray().size() != 3) {
                    return CommandResult::Fail("gravity must be an array of 3 numbers");
                }
                s.gravity = Vec3{static_cast<f32>(value.asArray()[0].asFloat()),
                                 static_cast<f32>(value.asArray()[1].asFloat()),
                                 static_cast<f32>(value.asArray()[2].asFloat())};
            } else if (key == "ambientColor") {
                if (!value.isArray() || value.asArray().size() != 4) {
                    return CommandResult::Fail("ambientColor must be an array of 4 numbers");
                }
                s.ambientColor = Color{static_cast<f32>(value.asArray()[0].asFloat()),
                                       static_cast<f32>(value.asArray()[1].asFloat()),
                                       static_cast<f32>(value.asArray()[2].asFloat()),
                                       static_cast<f32>(value.asArray()[3].asFloat())};
            } else if (key == "fixedTimestep") {
                s.fixedTimestep = static_cast<f32>(value.asFloat());
            } else if (key == "fogDensity") {
                s.fogDensity = static_cast<f32>(value.asFloat());
            } else if (key == "fogEnabled") {
                s.fogEnabled = value.asBool();
            } else {
                return CommandResult::Fail("unknown setting: " + key);
            }
            return CommandResult::Ok(Json(std::map<std::string, Json>{{"setting", Json(key)}}));
        }));

    registry.Register(Command(
        "scene.list", Category::Scene,
        "List all scenes in the store (active marked).",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            Json list = Json(std::vector<Json>{});
            for (const std::string& name : ctx.Scenes().Names()) {
                Json entry = Json(std::map<std::string, Json>{{"name", Json(name)},
                                                              {"active", Json(name == ctx.Scenes().Active())}});
                list.push_back(std::move(entry));
            }
            Json data;
            data.set("scenes", std::move(list));
            return CommandResult::Ok(std::move(data));
        }));

    registry.Register(Command(
        "scene.create", Category::Scene,
        "Create a new named scene and make it active.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            const std::string name = cmd::RequireString(params, "name");
            ctx.Scenes().Create(name);
            return CommandResult::Ok(Json(std::map<std::string, Json>{{"name", Json(name)}}));
        }));

    registry.Register(Command(
        "scene.switch", Category::Scene,
        "Switch the active scene.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            const std::string name = cmd::RequireString(params, "name");
            ctx.Scenes().SetActive(name);
            return CommandResult::Ok(Json(std::map<std::string, Json>{{"name", Json(name)}}));
        }));
}

} // namespace banal::rpc
