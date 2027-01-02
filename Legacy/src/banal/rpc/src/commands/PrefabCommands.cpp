#include <banal/rpc/Command.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/Helpers.hpp>

#include <banal/ecs/Prefab.hpp>

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace banal::rpc {
namespace fs = std::filesystem;

// Prefab commands (spec 05): prefabs live under <project>/Prefabs as
// .banalprefab files, captured from a scene subtree, instantiated back into
// the scene and re-applied to instances through the deferred propagation.
namespace {

std::string PrefabDir(BanalContext& ctx) {
    if (ctx.ProjectPath().empty()) {
        throw std::runtime_error("project path is not set");
    }
    return (fs::path(ctx.ProjectPath()) / "Prefabs").generic_string();
}

std::string PrefabPathFor(BanalContext& ctx, const std::string& name) {
    return (fs::path(PrefabDir(ctx)) / (name + ecs::Prefab::kExtension)).generic_string();
}

} // namespace

void RegisterPrefabCommands(CommandRegistry& registry) {
    registry.Register(Command(
        "prefab.create", Category::Prefab,
        "Capture a scene subtree as a prefab under <project>/Prefabs.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string name = cmd::RequireString(params, "name");
                ecs::Entity root = cmd::GetEntity(ctx.Scene(), params);
                const std::string assetPath = PrefabPathFor(ctx, name);
                std::error_code ec;
                fs::create_directories(fs::path(assetPath).parent_path(), ec);
                Ref<ecs::Prefab> prefab = ecs::Prefab::Capture(ctx.Scene(), root, assetPath);
                if (!prefab) {
                    return CommandResult::Fail("capture failed: root entity is not alive");
                }
                std::string error;
                if (!prefab->SaveToFile(assetPath, &error)) {
                    return CommandResult::Fail("save failed: " + error);
                }
                ctx.MarkDirty();
                Json data;
                data.set("name", Json(name));
                data.set("path", Json(assetPath));
                data.set("nodes", Json(static_cast<i64>(prefab->CountNodes())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "prefab.delete", Category::Prefab,
        "Delete a prefab file from <project>/Prefabs.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string name = cmd::RequireString(params, "name");
                const std::string path = PrefabPathFor(ctx, name);
                std::error_code ec;
                if (!fs::exists(path, ec)) {
                    return CommandResult::Fail("prefab not found: " + name);
                }
                fs::remove(path, ec);
                ctx.MarkDirty();
                return CommandResult::Ok(
                    Json(std::map<std::string, Json>{{"deleted", Json(true)},
                                                     {"name", Json(name)}}));
            });
        }));

    registry.Register(Command(
        "prefab.list", Category::Prefab,
        "List every prefab under <project>/Prefabs.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string dir = PrefabDir(ctx);
                Json list = Json(std::vector<Json>{});
                std::error_code ec;
                if (fs::exists(dir, ec)) {
                    for (const fs::directory_entry& entry :
                         fs::directory_iterator(dir, ec)) {
                        if (ec || !entry.is_regular_file()) {
                            continue;
                        }
                        const std::string name = entry.path().filename().string();
                        if (name.size() <= std::string(ecs::Prefab::kExtension).size() ||
                            name.compare(name.size() - std::string(ecs::Prefab::kExtension).size(),
                                         std::string(ecs::Prefab::kExtension).size(),
                                         ecs::Prefab::kExtension) != 0) {
                            continue;
                        }
                        Json item;
                        item.set("name", Json(name.substr(
                            0, name.size() - std::string(ecs::Prefab::kExtension).size())));
                        item.set("path", Json(entry.path().generic_string()));
                        item.set("size", Json(static_cast<i64>(entry.file_size(ec))));
                        list.push_back(std::move(item));
                    }
                }
                Json data;
                data.set("prefabs", std::move(list));
                data.set("count", Json(static_cast<i64>(data["prefabs"].asArray().size())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "prefab.get", Category::Prefab,
        "Get a prefab's metadata and document.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string name = cmd::RequireString(params, "name");
                std::string error;
                Ref<ecs::Prefab> prefab =
                    ecs::Prefab::LoadFromFile(PrefabPathFor(ctx, name), &error);
                if (!prefab) {
                    return CommandResult::Fail("prefab not found: " + error);
                }
                Json data;
                data.set("name", Json(prefab->GetName()));
                data.set("version", Json(static_cast<i64>(prefab->GetVersion())));
                data.set("nodes", Json(static_cast<i64>(prefab->CountNodes())));
                data.set("path", Json(prefab->GetAssetPath()));
                data.set("document", prefab->GetDocument());
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "prefab.save", Category::Prefab,
        "Re-capture a scene subtree over an existing prefab.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string name = cmd::RequireString(params, "name");
                ecs::Entity root = cmd::GetEntity(ctx.Scene(), params);
                const std::string assetPath = PrefabPathFor(ctx, name);
                Ref<ecs::Prefab> prefab = ecs::Prefab::Capture(ctx.Scene(), root, assetPath);
                if (!prefab) {
                    return CommandResult::Fail("capture failed: root entity is not alive");
                }
                std::string error;
                if (!prefab->SaveToFile(assetPath, &error)) {
                    return CommandResult::Fail("save failed: " + error);
                }
                ctx.MarkDirty();
                Json data;
                data.set("name", Json(name));
                data.set("nodes", Json(static_cast<i64>(prefab->CountNodes())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "prefab.load", Category::Prefab,
        "Load a prefab file and return its document.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string name = cmd::RequireString(params, "name");
                std::string error;
                Ref<ecs::Prefab> prefab =
                    ecs::Prefab::LoadFromFile(PrefabPathFor(ctx, name), &error);
                if (!prefab) {
                    return CommandResult::Fail("prefab not found: " + error);
                }
                Json data;
                data.set("name", Json(prefab->GetName()));
                data.set("document", prefab->GetDocument());
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "prefab.instantiate", Category::Prefab,
        "Instantiate a prefab into the scene (optionally under a parent).",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string name = cmd::RequireString(params, "name");
                std::string error;
                Ref<ecs::Prefab> prefab =
                    ecs::Prefab::LoadFromFile(PrefabPathFor(ctx, name), &error);
                if (!prefab) {
                    return CommandResult::Fail("prefab not found: " + error);
                }
                ecs::Entity parent;
                if (params.contains("parentId") && params["parentId"].isInt()) {
                    parent = cmd::EntityFromRpcId(params["parentId"].asInt());
                    if (!parent.IsValid() || !ctx.Scene().IsAlive(parent)) {
                        return CommandResult::Fail("parent entity not found");
                    }
                } else if (params.contains("parentName") && params["parentName"].isString()) {
                    parent = cmd::GetEntity(ctx.Scene(), params);
                }
                ecs::Scene& scene = ctx.Scene();
                ecs::Entity root = scene.Instantiate(*prefab, parent);
                if (!root.IsValid()) {
                    return CommandResult::Fail("instantiate failed");
                }
                ctx.MarkDirty();
                Json data;
                data.set("id", Json(cmd::RpcEntityId(root)));
                data.set("name", Json(cmd::EntityName(scene, root)));
                data.set("instances", Json(static_cast<i64>(scene.GetPrefabInstanceCount())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "prefab.apply", Category::Prefab,
        "Re-apply a prefab source to its instances (deferred propagation).",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string name = cmd::RequireString(params, "name");
                const std::string assetPath = PrefabPathFor(ctx, name);
                std::string error;
                if (!ecs::Prefab::LoadFromFile(assetPath, &error)) {
                    return CommandResult::Fail("prefab not found: " + error);
                }
                ecs::Scene& scene = ctx.Scene();
                scene.MarkPrefabSourceDirtyFromPath(assetPath);
                scene.PropagatePrefabs();
                Json data;
                data.set("applied", Json(true));
                data.set("name", Json(name));
                data.set("instances", Json(static_cast<i64>(scene.GetPrefabInstanceCount())));
                return CommandResult::Ok(std::move(data));
            });
        }));
}

} // namespace banal::rpc