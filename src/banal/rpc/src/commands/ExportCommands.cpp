#include <banal/rpc/Command.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/Helpers.hpp>

#include <banal/asset/PakPacker.hpp>
#include <banal/export/Export.hpp>

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace banal::rpc {
namespace fs = std::filesystem;

// Export commands (spec 11 / M10): run the one-shot project export through
// banal::export_::ExportProject, keep the result on the context so status and
// last_result can report it, and expose the pak/manifest layout for inspection.
// Tests point outputDir at a temp directory and leave runtimePath empty so no
// game is launched.
namespace {

Json ExportResultToJson(const export_::ExportResult& result) {
    Json entries = Json(std::vector<Json>{});
    for (const std::string& entry : result.pakEntries) {
        entries.push_back(Json(entry));
    }
    Json data;
    data.set("ok", Json(result.ok));
    data.set("message", Json(result.message));
    data.set("outputPath", Json(result.outputPath));
    data.set("pakPath", Json(result.pakPath));
    data.set("manifestPath", Json(result.manifestPath));
    data.set("runtimePath", Json(result.runtimePath));
    data.set("smokePassed", Json(result.smokePassed));
    data.set("pakEntries", std::move(entries));
    return data;
}

Json ExportConfigToJson(const BanalContext::ExportConfig& config) {
    Json data;
    data.set("outputDir", Json(config.outputDir));
    data.set("gameName", Json(config.gameName));
    data.set("engineVersion", Json(config.engineVersion));
    data.set("runtimePath", Json(config.runtimePath));
    data.set("runSmokeTest", Json(config.runSmokeTest));
    return data;
}

} // namespace

void RegisterExportCommands(CommandRegistry& registry) {
    registry.Register(Command(
        "export.project", Category::Export,
        "Run the one-shot project export into the configured output directory.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                if (ctx.ProjectPath().empty()) {
                    return CommandResult::Fail("project path is not set");
                }
                export_::ExportOptions options;
                options.projectDir = ctx.ProjectPath();
                options.outputDir = ctx.Export().outputDir.empty()
                                          ? (fs::path(ctx.ProjectPath()) / "Export").generic_string()
                                          : ctx.Export().outputDir;
                options.gameName = ctx.Export().gameName;
                options.engineVersion = ctx.Export().engineVersion;
                options.runtimePath = ctx.Export().runtimePath;
                options.runSmokeTest = ctx.Export().runSmokeTest;
                // Per-run overrides.
                if (params.contains("outputDir") && params["outputDir"].isString()) {
                    options.outputDir = params["outputDir"].asString();
                }
                if (params.contains("gameName") && params["gameName"].isString()) {
                    options.gameName = params["gameName"].asString();
                }
                if (params.contains("runtimePath") && params["runtimePath"].isString()) {
                    options.runtimePath = params["runtimePath"].asString();
                }
                if (params.contains("runSmokeTest") && params["runSmokeTest"].isBool()) {
                    options.runSmokeTest = params["runSmokeTest"].asBool();
                }
                const export_::ExportResult result = export_::ExportProject(options);
                ctx.LastExport() = result;
                ctx.SetHasLastExport(true);
                return CommandResult::Ok(ExportResultToJson(result));
            });
        }));

    registry.Register(Command(
        "export.status", Category::Export,
        "Status of the last export run.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const export_::ExportResult* result = ctx.TryLastExport();
                Json data;
                data.set("hasResult", Json(result != nullptr));
                if (result != nullptr) {
                    data.set("ok", Json(result->ok));
                    data.set("message", Json(result->message));
                    data.set("outputPath", Json(result->outputPath));
                    data.set("pakPath", Json(result->pakPath));
                    data.set("manifestPath", Json(result->manifestPath));
                }
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "export.validate", Category::Export,
        "Validate the project directory without exporting.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                Json errors = Json(std::vector<Json>{});
                if (ctx.ProjectPath().empty()) {
                    errors.push_back(Json("project path is not set"));
                } else {
                    std::error_code ec;
                    if (!fs::is_directory(ctx.ProjectPath(), ec)) {
                        errors.push_back(Json("project directory does not exist: " +
                                              ctx.ProjectPath()));
                    } else {
                        i64 sceneCount = 0;
                        for (const fs::directory_entry& entry :
                             fs::recursive_directory_iterator(ctx.ProjectPath(), ec)) {
                            if (ec) {
                                break;
                            }
                            if (entry.is_regular_file() &&
                                entry.path().extension() == ".banalscene") {
                                ++sceneCount;
                            }
                        }
                        if (sceneCount == 0) {
                            errors.push_back(Json("project contains no .banalscene files"));
                        }
                        Json data;
                        data.set("valid", Json(errors.asArray().empty()));
                        data.set("sceneCount", Json(sceneCount));
                        data.set("errors", std::move(errors));
                        return CommandResult::Ok(std::move(data));
                    }
                }
                Json data;
                data.set("valid", Json(false));
                data.set("errors", std::move(errors));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "export.config_get", Category::Export,
        "Get the persisted export configuration.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                return CommandResult::Ok(ExportConfigToJson(ctx.Export()));
            });
        }));

    registry.Register(Command(
        "export.config_set", Category::Export,
        "Set fields of the persisted export configuration.",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                BanalContext::ExportConfig& config = ctx.Export();
                if (params.contains("outputDir") && params["outputDir"].isString()) {
                    config.outputDir = params["outputDir"].asString();
                }
                if (params.contains("gameName") && params["gameName"].isString()) {
                    config.gameName = params["gameName"].asString();
                }
                if (params.contains("engineVersion") && params["engineVersion"].isString()) {
                    config.engineVersion = params["engineVersion"].asString();
                }
                if (params.contains("runtimePath") && params["runtimePath"].isString()) {
                    config.runtimePath = params["runtimePath"].asString();
                }
                if (params.contains("runSmokeTest") && params["runSmokeTest"].isBool()) {
                    config.runSmokeTest = params["runSmokeTest"].asBool();
                }
                return CommandResult::Ok(ExportConfigToJson(config));
            });
        }));

    registry.Register(Command(
        "export.last_result", Category::Export,
        "The full result of the last export run.",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                const export_::ExportResult* result = ctx.TryLastExport();
                if (result == nullptr) {
                    return CommandResult::Fail("no export has been run yet");
                }
                return CommandResult::Ok(ExportResultToJson(*result));
            });
        }));

    registry.Register(Command(
        "export.pak_list", Category::Export,
        "List the entries of an exported .pak (defaults to the last export).",
        [](BanalContext& ctx, const Json& params) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                std::string pakPath;
                if (params.contains("pak") && params["pak"].isString()) {
                    pakPath = params["pak"].asString();
                } else if (const export_::ExportResult* result = ctx.TryLastExport()) {
                    pakPath = result->pakPath;
                }
                if (pakPath.empty()) {
                    return CommandResult::Fail("no pak: pass 'pak' or run export.project first");
                }
                const std::vector<PakEntry> entries = PakPacker::Unpack(pakPath);
                Json list = Json(std::vector<Json>{});
                for (const PakEntry& entry : entries) {
                    Json item;
                    item.set("name", Json(entry.name));
                    item.set("size", Json(static_cast<i64>(entry.data.size())));
                    list.push_back(std::move(item));
                }
                Json data;
                data.set("pak", Json(pakPath));
                data.set("entries", std::move(list));
                data.set("count", Json(static_cast<i64>(entries.size())));
                return CommandResult::Ok(std::move(data));
            });
        }));

    registry.Register(Command(
        "export.runtime_path_get", Category::Export,
        "The runtime executable the export would copy (config or auto-detected).",
        [](BanalContext& ctx, const Json& /*params*/) -> CommandResult {
            return cmd::Guard([&]() -> CommandResult {
                std::string path = ctx.Export().runtimePath;
                if (path.empty()) {
                    path = export_::DefaultRuntimePath();
                }
                std::error_code ec;
                Json data;
                data.set("path", Json(path));
                data.set("configured", Json(!ctx.Export().runtimePath.empty()));
                data.set("exists", Json(!path.empty() && fs::exists(path, ec)));
                return CommandResult::Ok(std::move(data));
            });
        }));
}

} // namespace banal::rpc