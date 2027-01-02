#include <banal/rpc/Command.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/Helpers.hpp>

#include <banal/ecs/SceneSerializer.hpp>

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace banal::rpc {
namespace fs = std::filesystem;

// Project commands: the project the control plane operates on (spec 11). The
// project path is configurable so tests and tools can point the whole surface
// at a temporary directory; save/load use the .banalscene file format through
// the scene serializer.
void RegisterProjectCommands(CommandRegistry& registry) {
    registry.Register(Command(
        "project.get", Category::Project,
        "Get project identity: name, path, scene count and active scene.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            Json data;
            data.set("name", Json(ctx.ProjectName()));
            data.set("path", Json(ctx.ProjectPath()));
            data.set("scene", Json(ctx.SceneName()));
            data.set("sceneCount", Json(static_cast<i64>(ctx.Scenes().Names().size())));
            data.set("dirty", Json(ctx.IsDirty()));
            return CommandResult::Ok(std::move(data));
        }));

    registry.Register(Command(
        "project.set_path", Category::Project,
        "Point the project at a directory (used by tests and tools).",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            const std::string path = cmd::RequireString(params, "path");
            ctx.SetProjectPath(path);
            return CommandResult::Ok(
                Json(std::map<std::string, Json>{{"path", Json(path)}}));
        }));

    registry.Register(Command(
        "project.info", Category::Project,
        "Project overview: name, path, active scene, entity count, systems.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            const ecs::Scene& scene = ctx.Scene();
            Json data;
            data.set("name", Json(ctx.ProjectName()));
            data.set("path", Json(ctx.ProjectPath()));
            data.set("scene", Json(ctx.SceneName()));
            data.set("entityCount", Json(static_cast<i64>(scene.GetEntityCount())));
            data.set("systemCount", Json(static_cast<i64>(scene.GetSystemCount())));
            Json systems = Json(std::vector<Json>{});
            for (const std::string& name : scene.GetSystemOrder()) {
                systems.push_back(Json(name));
            }
            data.set("systems", std::move(systems));
            data.set("playing", Json(ctx.IsPlaying()));
            data.set("dirty", Json(ctx.IsDirty()));
            data.set("projectPathSet", Json(!ctx.ProjectPath().empty()));
            return CommandResult::Ok(std::move(data));
        }));

    registry.Register(Command(
        "project.save", Category::Project,
        "Save the active scene to <project>/Scenes/<scene>.banalscene.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            if (ctx.ProjectPath().empty()) {
                return CommandResult::Fail("project path is not set");
            }
            const fs::path dir = fs::path(ctx.ProjectPath()) / "Scenes";
            std::error_code ec;
            fs::create_directories(dir, ec);
            if (ec) {
                return CommandResult::Fail("cannot create scene directory: " + ec.message());
            }
            const fs::path file = dir / (ctx.SceneName() + ecs::SceneSerializer::kExtension);
            std::string error;
            if (!ecs::SceneSerializer::SaveToFile(ctx.Scene(), file.string(), &error)) {
                return CommandResult::Fail("save failed: " + error);
            }
            ctx.SetDirty(false);
            Json data;
            data.set("path", Json(file.generic_string()));
            data.set("scene", Json(ctx.SceneName()));
            return CommandResult::Ok(std::move(data));
        }));

    registry.Register(Command(
        "project.load", Category::Project,
        "Load <project>/Scenes/<scene>.banalscene over the active scene.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            if (ctx.ProjectPath().empty()) {
                return CommandResult::Fail("project path is not set");
            }
            const fs::path file = fs::path(ctx.ProjectPath()) / "Scenes" /
                                  (ctx.SceneName() + ecs::SceneSerializer::kExtension);
            std::string error;
            Ref<ecs::Scene> loaded = ecs::SceneSerializer::LoadFromFile(file.string(), &error);
            if (!loaded) {
                return CommandResult::Fail("load failed: " + error);
            }
            // Scene is move-only and the store owns it by unique_ptr, so the
            // loaded scene is move-assigned over the stored one; the systems
            // moved with it are gone, so re-wire the subsystem systems.
            ecs::Scene& target = ctx.Scenes().Get(ctx.SceneName());
            target = std::move(*loaded);
            ctx.EnsureSceneSystems(target);
            ctx.SetDirty(false);
            Json data;
            data.set("scene", Json(ctx.SceneName()));
            data.set("entityCount", Json(static_cast<i64>(target.GetEntityCount())));
            return CommandResult::Ok(std::move(data));
        }));

    registry.Register(Command(
        "project.settings_get", Category::Project,
        "Get the project settings object (free-form Json).",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return CommandResult::Ok(ctx.ProjectSettings());
        }));

    registry.Register(Command(
        "project.settings_set", Category::Project,
        "Merge keys into the project settings object.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            const Json& settings = cmd::Require(params, "settings");
            if (!settings.isObject()) {
                return CommandResult::Fail("settings must be an object");
            }
            Json& target = ctx.ProjectSettings();
            for (const auto& [key, value] : settings.asObject()) {
                target.set(key, value);
            }
            ctx.MarkDirty();
            return CommandResult::Ok(target);
        }));

    registry.Register(Command(
        "project.dirty_get", Category::Project,
        "Whether the project has unsaved changes.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return CommandResult::Ok(
                Json(std::map<std::string, Json>{{"dirty", Json(ctx.IsDirty())}}));
        }));
}

} // namespace banal::rpc