#include <banal/rpc/Command.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/Helpers.hpp>

#include <banal/scripting/ScriptSystem.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace banal::rpc {
namespace fs = std::filesystem;

// Script commands (spec 09): the project's Lua scripts live under
// <project>/Scripts; attaching binds a ScriptComponent and starts the entity's
// coroutine through the scene's ScriptSystem. Everything runs headless in the
// sol2 sandbox with the step-count watchdog.
namespace {

scripting::ScriptSystem& RequireScriptSystem(BanalContext& ctx) {
    scripting::ScriptSystem* system = ctx.Scene().GetSystem<scripting::ScriptSystem>();
    if (system == nullptr) {
        throw std::runtime_error("script system is not attached to the scene");
    }
    return *system;
}

std::string ScriptsDir(BanalContext& ctx) {
    if (ctx.ProjectPath().empty()) {
        throw std::runtime_error("project path is not set");
    }
    return (fs::path(ctx.ProjectPath()) / "Scripts").generic_string();
}

// Script paths on the wire are project-relative ("player.lua"); on disk they
// resolve under <project>/Scripts. Absolute paths are used as-is.
std::string ResolveScriptPath(BanalContext& ctx, const std::string& path) {
    if (fs::path(path).is_absolute()) {
        return path;
    }
    return (fs::path(ScriptsDir(ctx)) / path).generic_string();
}

} // namespace

void RegisterScriptCommands(CommandRegistry& registry) {
    registry.Register(Command(
        "script.list", Category::Script,
        "List every Lua script under <project>/Scripts.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string dir = ScriptsDir(ctx);
                Json list = Json(std::vector<Json>{});
                std::error_code ec;
                if (fs::exists(dir, ec)) {
                    for (const fs::directory_entry& entry :
                         fs::directory_iterator(dir, ec)) {
                        if (ec || !entry.is_regular_file()) {
                            continue;
                        }
                        if (entry.path().extension() != ".lua") {
                            continue;
                        }
                        Json item;
                        item.set("path", Json(entry.path().generic_string()));
                        item.set("size", Json(static_cast<i64>(entry.file_size(ec))));
                        list.push_back(std::move(item));
                    }
                }
                Json data;
                data.set("scripts", std::move(list));
                data.set("count", Json(static_cast<i64>(data["scripts"].asArray().size())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "script.get", Category::Script,
        "Read one script file's source.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string path = ResolveScriptPath(ctx, cmd::RequireString(params, "path"));
                std::ifstream in(path, std::ios::binary);
                if (!in) {
                    return CommandResult::Fail("script not found: " + path);
                }
                std::ostringstream ss;
                ss << in.rdbuf();
                Json data;
                data.set("path", Json(path));
                data.set("source", Json(ss.str()));
                data.set("size", Json(static_cast<i64>(ss.str().size())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "script.attach", Category::Script,
        "Attach a script to an entity (adds ScriptComponent, starts the coroutine).",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                scripting::ScriptSystem& scripts = RequireScriptSystem(ctx);
                ecs::Entity entity = cmd::GetEntity(ctx.Scene(), params);
                const std::string path =
                    ResolveScriptPath(ctx, cmd::RequireString(params, "path"));
                ecs::ScriptComponent& component = ctx.Scene().AddComponent<ecs::ScriptComponent>(entity);
                component.scriptPath = path;
                std::string error;
                if (!scripts.AttachEntity(ctx.Scene(), entity, path, error)) {
                    return CommandResult::Fail("attach failed: " + error);
                }
                ctx.MarkDirty();
                Json data;
                data.set("id", Json(cmd::RpcEntityId(entity)));
                data.set("path", Json(path));
                data.set("instances", Json(static_cast<i64>(scripts.GetInstanceCount())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "script.detach", Category::Script,
        "Detach a script from an entity (runs shutdown, drops the instance).",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                scripting::ScriptSystem& scripts = RequireScriptSystem(ctx);
                ecs::Entity entity = cmd::GetEntity(ctx.Scene(), params);
                scripts.DetachEntity(entity);
                ctx.Scene().RemoveComponent<ecs::ScriptComponent>(entity);
                ctx.MarkDirty();
                Json data;
                data.set("id", Json(cmd::RpcEntityId(entity)));
                data.set("detached", Json(true));
                data.set("instances", Json(static_cast<i64>(scripts.GetInstanceCount())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "script.reload", Category::Script,
        "Hot-reload one entity's script (state-preserving).",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                scripting::ScriptSystem& scripts = RequireScriptSystem(ctx);
                ecs::Entity entity = cmd::GetEntity(ctx.Scene(), params);
                std::string error;
                if (!scripts.ReloadEntity(entity, error)) {
                    return CommandResult::Fail("reload failed: " + error);
                }
                return CommandResult::Ok(
                    Json(std::map<std::string, Json>{{"id", Json(cmd::RpcEntityId(entity))},
                                                     {"reloaded", Json(true)}}));
            });
        }));

    registry.Register(Command(
        "script.reload_all", Category::Script,
        "Reload every attached entity whose script file changed on disk.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                scripting::ScriptSystem& scripts = RequireScriptSystem(ctx);
                const i64 reloaded = scripts.ReloadChanged(ctx.Scene());
                return CommandResult::Ok(
                    Json(std::map<std::string, Json>{{"reloaded", Json(reloaded)}}));
            });
        }));

    registry.Register(Command(
        "script.run", Category::Script,
        "Run a Lua chunk for its side effects in the sandbox.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                scripting::ScriptSystem& scripts = RequireScriptSystem(ctx);
                std::string source;
                std::string chunkName = "rpc";
                if (params.contains("source") && params["source"].isString()) {
                    source = params["source"].asString();
                } else {
                    const std::string path =
                        ResolveScriptPath(ctx, cmd::RequireString(params, "path"));
                    std::ifstream in(path, std::ios::binary);
                    if (!in) {
                        return CommandResult::Fail("script not found: " + path);
                    }
                    std::ostringstream ss;
                    ss << in.rdbuf();
                    source = ss.str();
                    chunkName = path;
                }
                std::string error;
                if (!scripts.GetEngine().RunSource(source, chunkName, error)) {
                    return CommandResult::Fail("run failed: " + error);
                }
                return CommandResult::Ok(
                    Json(std::map<std::string, Json>{{"ran", Json(true)}}));
            });
        }));

    registry.Register(Command(
        "script.errors", Category::Script,
        "Script errors: frame errors from the last update plus load failures.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const scripting::ScriptSystem& scripts = RequireScriptSystem(ctx);
                Json frameErrors = Json(std::vector<Json>{});
                for (const std::string& error : scripts.GetFrameErrors()) {
                    frameErrors.push_back(Json(error));
                }
                Json loadFailures = Json(std::map<std::string, Json>{});
                for (const auto& [path, error] : scripts.GetLoadFailures()) {
                    loadFailures.set(path, Json(error));
                }
                Json data;
                data.set("frameErrors", std::move(frameErrors));
                data.set("loadFailures", std::move(loadFailures));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "script.coverage", Category::Script,
        "Scripted API coverage: registered vs called functions.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const scripting::ScriptApiCoverage coverage =
                    RequireScriptSystem(ctx).GetEngine().GetCoverage();
                Json uncovered = Json(std::vector<Json>{});
                for (const std::string& name : coverage.uncovered) {
                    uncovered.push_back(Json(name));
                }
                Json data;
                data.set("registered", Json(coverage.registered));
                data.set("called", Json(coverage.called));
                data.set("ratio", Json(coverage.ratio));
                data.set("uncovered", std::move(uncovered));
                data.set("format", Json(coverage.Format()));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "script.variables_get", Category::Script,
        "Read an entity's ScriptVariables blob (parsed as Json).",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                ecs::Entity entity = cmd::GetEntity(ctx.Scene(), params);
                const ecs::ScriptVariables* variables =
                    ctx.Scene().GetComponent<ecs::ScriptVariables>(entity);
                if (variables == nullptr) {
                    return CommandResult::Fail("entity has no ScriptVariables component");
                }
                Json data;
                data.set("id", Json(cmd::RpcEntityId(entity)));
                data.set("variables", Json::parse(variables->variablesJson));
                return CommandResult::Ok(std::move(data));
            });
        }));
}

} // namespace banal::rpc