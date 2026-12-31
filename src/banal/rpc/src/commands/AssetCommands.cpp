#include <banal/rpc/Command.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/Helpers.hpp>

#include <banal/asset/Asset.hpp>
#include <banal/asset/AssetMeta.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace banal::rpc {
namespace fs = std::filesystem;

// Asset commands: the project asset store (spec 04). Everything is rooted at
// <projectPath>/Assets, so a test that points the project at a temp directory
// never touches the repository. Failures (missing project path, unknown
// asset, IO errors) come back as plain ok=false results through cmd::Guard.
namespace {

// Walk the asset root recursively; returns project-relative paths of every
// source file (the .meta sidecars are skipped).
std::vector<std::string> ScanAssetFiles(const fs::path& root, std::vector<std::string>& out) {
    std::error_code ec;
    if (!fs::exists(root, ec)) {
        return out;
    }
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(root, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_regular_file()) {
            continue;
        }
        const std::string name = entry.path().filename().string();
        if (name.size() > 5 && name.substr(name.size() - 5) == ".meta") {
            continue;
        }
        out.push_back(fs::relative(entry.path(), root).generic_string());
    }
    return out;
}

Json AssetMetaToJson(const AssetMeta& meta) {
    Json j;
    j.set("uuid", Json(meta.uuid.ToString()));
    j.set("path", Json(meta.path));
    j.set("type", Json(meta.type));
    Json deps = Json(std::vector<Json>{});
    for (const std::string& dep : meta.deps) {
        deps.push_back(Json(dep));
    }
    j.set("deps", std::move(deps));
    j.set("version", Json(static_cast<i64>(meta.version)));
    return j;
}

} // namespace

void RegisterAssetCommands(CommandRegistry& registry) {
    registry.Register(Command(
        "asset.import_all", Category::Asset,
        "Import every file under <project>/Assets (creates/updates .meta sidecars).",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                AssetManager& assets = ctx.Assets();
                std::vector<std::string> files;
                ScanAssetFiles(fs::path(assets.RootDir()), files);
                Json imported = Json(std::vector<Json>{});
                for (const std::string& rel : files) {
                    const AssetHandle handle = assets.ImportAsset(rel);
                    Json entry;
                    entry.set("path", Json(rel));
                    entry.set("uuid", Json(handle.GetUUID().ToString()));
                    imported.push_back(std::move(entry));
                }
                Json data;
                data.set("imported", std::move(imported));
                data.set("count", Json(static_cast<i64>(files.size())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "asset.import_file", Category::Asset,
        "Import one project-relative asset file.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string rel = cmd::RequireString(params, "path");
                AssetManager& assets = ctx.Assets();
                const AssetHandle handle = assets.ImportAsset(rel);
                const AssetMeta& meta = assets.GetMeta(handle);
                Json data;
                data.set("path", Json(rel));
                data.set("uuid", Json(handle.GetUUID().ToString()));
                data.set("type", Json(meta.type));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "asset.reimport_all", Category::Asset,
        "Re-import every asset file (forces the importers to re-read sources).",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                AssetManager& assets = ctx.Assets();
                std::vector<std::string> files;
                ScanAssetFiles(fs::path(assets.RootDir()), files);
                i64 count = 0;
                for (const std::string& rel : files) {
                    assets.ImportAsset(rel);
                    ++count;
                }
                return CommandResult::Ok(
                    Json(std::map<std::string, Json>{{"count", Json(count)}}));
            });
        }));

    registry.Register(Command(
        "asset.reimport_file", Category::Asset,
        "Re-import one project-relative asset file.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string rel = cmd::RequireString(params, "path");
                AssetManager& assets = ctx.Assets();
                const AssetHandle handle = assets.ImportAsset(rel);
                const AssetMeta& meta = assets.GetMeta(handle);
                Json data;
                data.set("path", Json(rel));
                data.set("uuid", Json(handle.GetUUID().ToString()));
                data.set("type", Json(meta.type));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "asset.list", Category::Asset,
        "List every known asset (scanned from .meta sidecars).",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                AssetManager& assets = ctx.Assets();
                const std::vector<AssetHandle> handles = assets.ScanAll();
                Json list = Json(std::vector<Json>{});
                for (const AssetHandle& handle : handles) {
                    const AssetMeta& meta = assets.GetMeta(handle);
                    Json entry;
                    entry.set("path", Json(meta.path));
                    entry.set("uuid", Json(handle.GetUUID().ToString()));
                    entry.set("type", Json(meta.type));
                    list.push_back(std::move(entry));
                }
                Json data;
                data.set("assets", std::move(list));
                data.set("count", Json(static_cast<i64>(handles.size())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "asset.get", Category::Asset,
        "Load one asset by path or uuid and report its payload size.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                AssetManager& assets = ctx.Assets();
                AssetHandle handle;
                if (params.contains("path") && params["path"].isString()) {
                    handle = assets.FindByPath(params["path"].asString());
                } else if (params.contains("uuid") && params["uuid"].isString()) {
                    handle = AssetHandle(UUID::FromString(params["uuid"].asString()));
                } else {
                    return CommandResult::Fail("asset.get requires 'path' or 'uuid'");
                }
                if (!handle.IsValid()) {
                    return CommandResult::Fail("asset not found");
                }
                Asset& asset = assets.Load(handle);
                const AssetMeta& meta = assets.GetMeta(handle);
                Json data;
                data.set("path", Json(meta.path));
                data.set("uuid", Json(handle.GetUUID().ToString()));
                data.set("type", Json(asset.Type()));
                data.set("size", Json(static_cast<i64>(asset.RawBytes().size())));
                data.set("loaded", Json(true));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "asset.meta_get", Category::Asset,
        "Read the .meta sidecar of one asset.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string rel = cmd::RequireString(params, "path");
                AssetManager& assets = ctx.Assets();
                const std::string metaPath = assets.Resolve(rel) + ".meta";
                std::error_code ec;
                if (!fs::exists(metaPath, ec)) {
                    return CommandResult::Fail("asset not found: " + rel);
                }
                return CommandResult::Ok(AssetMetaToJson(AssetMeta::LoadOrCreate(metaPath)));
            });
        }));

    registry.Register(Command(
        "asset.meta_set", Category::Asset,
        "Update fields (type, deps, version) of one asset's .meta sidecar.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string rel = cmd::RequireString(params, "path");
                AssetManager& assets = ctx.Assets();
                const std::string metaPath = assets.Resolve(rel) + ".meta";
                std::error_code ec;
                if (!fs::exists(metaPath, ec)) {
                    return CommandResult::Fail("asset not found: " + rel);
                }
                AssetMeta meta = AssetMeta::LoadOrCreate(metaPath);
                if (params.contains("type") && params["type"].isString()) {
                    meta.type = params["type"].asString();
                }
                if (params.contains("deps") && params["deps"].isArray()) {
                    meta.deps.clear();
                    for (const Json& dep : params["deps"].asArray()) {
                        if (dep.isString()) {
                            meta.deps.push_back(dep.asString());
                        }
                    }
                }
                if (params.contains("version") && params["version"].isInt()) {
                    meta.version = static_cast<i32>(params["version"].asInt());
                }
                meta.Save(metaPath);
                ctx.MarkDirty();
                return CommandResult::Ok(AssetMetaToJson(meta));
            });
        }));

    registry.Register(Command(
        "asset.search", Category::Asset,
        "Search assets by substring against path, type and uuid.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string query = cmd::RequireString(params, "query");
                AssetManager& assets = ctx.Assets();
                const std::vector<AssetHandle> handles = assets.ScanAll();
                Json matches = Json(std::vector<Json>{});
                for (const AssetHandle& handle : handles) {
                    const AssetMeta& meta = assets.GetMeta(handle);
                    const std::string uuid = handle.GetUUID().ToString();
                    if (meta.path.find(query) != std::string::npos ||
                        meta.type.find(query) != std::string::npos ||
                        uuid.find(query) != std::string::npos) {
                        Json entry;
                        entry.set("path", Json(meta.path));
                        entry.set("uuid", Json(uuid));
                        entry.set("type", Json(meta.type));
                        matches.push_back(std::move(entry));
                    }
                }
                Json data;
                const i64 count = static_cast<i64>(matches.asArray().size());
                data.set("matches", std::move(matches));
                data.set("count", Json(count));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "asset.delete", Category::Asset,
        "Delete one asset: source file, .meta sidecar and cached payload.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string rel = cmd::RequireString(params, "path");
                AssetManager& assets = ctx.Assets();
                const std::string source = assets.Resolve(rel);
                std::error_code ec;
                if (!fs::exists(source, ec)) {
                    return CommandResult::Fail("asset not found: " + rel);
                }
                const AssetHandle handle = assets.FindByPath(rel);
                if (handle.IsValid() && assets.IsLoaded(handle)) {
                    assets.Unload(handle);
                }
                fs::remove(source, ec);
                fs::remove(source + ".meta", ec);
                ctx.MarkDirty();
                return CommandResult::Ok(
                    Json(std::map<std::string, Json>{{"deleted", Json(true)},
                                                     {"path", Json(rel)}}));
            });
        }));

    registry.Register(Command(
        "asset.create_text", Category::Asset,
        "Write a text asset under <project>/Assets and import it.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const std::string rel = cmd::RequireString(params, "path");
                const std::string content =
                    params.contains("content") && params["content"].isString()
                        ? params["content"].asString()
                        : std::string();
                AssetManager& assets = ctx.Assets();
                const fs::path target = fs::path(assets.RootDir()) / rel;
                std::error_code ec;
                fs::create_directories(target.parent_path(), ec);
                if (ec) {
                    return CommandResult::Fail("cannot create directory: " + ec.message());
                }
                {
                    std::ofstream out(target, std::ios::binary);
                    if (!out) {
                        return CommandResult::Fail("cannot write " + target.string());
                    }
                    out.write(content.data(), static_cast<std::streamsize>(content.size()));
                }
                const AssetHandle handle = assets.ImportAsset(rel);
                ctx.MarkDirty();
                Json data;
                data.set("path", Json(rel));
                data.set("uuid", Json(handle.GetUUID().ToString()));
                data.set("type", Json(assets.GetMeta(handle).type));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "asset.stats", Category::Asset,
        "Asset store statistics: file count by type, loaded count, root.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                AssetManager& assets = ctx.Assets();
                std::vector<std::string> files;
                ScanAssetFiles(fs::path(assets.RootDir()), files);
                const std::vector<AssetHandle> handles = assets.ScanAll();
                Json byType = Json(std::map<std::string, Json>{});
                i64 loaded = 0;
                for (const AssetHandle& handle : handles) {
                    const AssetMeta& meta = assets.GetMeta(handle);
                    byType.set(meta.type,
                               Json(byType.contains(meta.type)
                                        ? byType[meta.type].asInt() + 1
                                        : 1));
                    if (assets.IsLoaded(handle)) {
                        ++loaded;
                    }
                }
                Json data;
                data.set("root", Json(assets.RootDir()));
                data.set("fileCount", Json(static_cast<i64>(files.size())));
                data.set("knownAssets", Json(static_cast<i64>(handles.size())));
                data.set("loaded", Json(loaded));
                data.set("byType", std::move(byType));
                return CommandResult::Ok(std::move(data));
            });
        }));
}

} // namespace banal::rpc