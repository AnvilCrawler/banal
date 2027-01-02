// tests/test_feature.cpp — M11 end-to-end acceptance scenarios.
// These exercise the RPC transport, command dispatcher, ECS scene state, play
// control and export pipeline from a single headless process. They deliberately
// use the public RPC request path rather than poking subsystem globals directly.
#include "test_harness.hpp"

#include <banal/rpc/BanalContext.hpp>
#include <banal/rpc/JsonRpc.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/AllCommands.hpp>

#ifdef _WIN32
#include <process.h>
#define BanalGetPid() ::_getpid()
#else
#include <unistd.h>
#define BanalGetPid() ::getpid()
#endif

#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using namespace banal;
using namespace banal::rpc;
namespace fs = std::filesystem;

namespace {

Json Obj(std::vector<std::pair<std::string, Json>> fields) {
    Json out(std::map<std::string, Json>{});
    for (auto& [key, value] : fields) {
        out.set(key, std::move(value));
    }
    return out;
}

Json Arr(std::vector<Json> values) {
    return Json(std::move(values));
}

Json IdAsJson(i64 id) {
    return Json(static_cast<i64>(id));
}

Json ParseJson(const std::string& text) {
    try {
        return Json::parse(text);
    } catch (...) {
        return Json();
    }
}

Json Call(BanalContext& ctx, const std::string& method, const Json& params) {
    CommandRegistry registry;
    RegisterDefaultCommands(registry);
    CommandResult result = registry.Invoke(ctx, method, params);
    if (!result.ok) {
        Json error;
        error.set("ok", Json(false));
        error.set("message", Json(result.message));
        return error;
    }
    Json response;
    response.set("ok", Json(true));
    response.set("data", std::move(result.data));
    return response;
}

Json RpcCall(RpcServer& server, const std::string& method, const Json& params,
             const std::string& auth = "") {
    Json request;
    request.set("jsonrpc", Json("2.0"));
    request.set("method", Json(method));
    request.set("id", Json(static_cast<i64>(1)));
    if (!params.isNull()) {
        request.set("params", params);
    }
    return ParseJson(server.HandleRequestBody(request.dump(), auth));
}

bool IsOk(const Json& response) {
    return response.isObject() && response.contains("ok") &&
           response["ok"].isBool() && response["ok"].asBool();
}

const Json& Data(const Json& response) {
    static const Json empty;
    if (response.isObject() && response.contains("data")) {
        return response["data"];
    }
    return empty;
}

fs::path MakeTempProject(const std::string& tag) {
    static int counter = 0;
    const fs::path dir = fs::temp_directory_path() /
                         ("banal_feature_" + tag + "_" + std::to_string(++counter) + "_" +
                          std::to_string(static_cast<long>(BanalGetPid())));
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

void WriteText(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
}

bool ContainsString(const Json& array, const std::string& value) {
    if (!array.isArray()) return false;
    for (const Json& item : array.asArray()) {
        if (item.isString() && item.asString() == value) return true;
        if (item.isObject() && item.contains("name") &&
            item["name"].asString() == value) {
            return true;
        }
    }
    return false;
}

} // namespace

BS_TEST_CASE(feature_rpc_authentication_and_batching) {
    BanalContext ctx;
    RpcServer server(ctx, "feature-token");

    Json denied = RpcCall(server, "server.info", Json());
    BS_CHECK(denied.contains("error"));
    BS_CHECK(denied["error"]["message"].asString() == "unauthorized");

    Json authorized = RpcCall(server, "server.info",
                              Obj({{"token", Json("feature-token")}}));
    BS_CHECK(authorized.contains("result"));
    BS_CHECK(authorized["result"]["engine"].asString() == "banal");

    Json unknown = RpcCall(server, "not.a.command",
                           Obj({{"token", Json("feature-token")}}));
    BS_CHECK(unknown.contains("error"));
    BS_CHECK(unknown["error"]["code"].asInt() ==
             static_cast<i64>(JsonRpc::Code::MethodNotFound));

    Json batchRequest = Arr({
        Obj({{"jsonrpc", Json("2.0")}, {"method", Json("server.info")}, {"id", Json(static_cast<i64>(1))},
             {"params", Obj({{"token", Json("feature-token")}})}}),
        Obj({{"jsonrpc", Json("2.0")}, {"method", Json("scene.get")}, {"id", Json(static_cast<i64>(2))},
             {"params", Obj({{"token", Json("feature-token")}})}}),
    });
    Json batch = ParseJson(server.HandleRequestBody(batchRequest.dump(), ""));
    BS_CHECK(batch.isArray());
    BS_CHECK_EQ(batch.asArray().size(), static_cast<std::size_t>(2));
    BS_CHECK(batch.asArray()[0].contains("result"));
    BS_CHECK(batch.asArray()[1].contains("result"));

    Json count = Call(ctx, "commands.count", Json());
    BS_CHECK(IsOk(count));
    BS_CHECK_EQ(Data(count)["total"].asInt(), static_cast<i64>(110));
}

BS_TEST_CASE(feature_scene_entity_component_lifecycle) {
    BanalContext ctx;

    Json created = Call(ctx, "scene.create", Obj({{"name", Json("MainLevel")}}));
    BS_CHECK(IsOk(created));

    Json sceneList = Call(ctx, "scene.list", Json());
    BS_CHECK(IsOk(sceneList));
    BS_CHECK(ContainsString(Data(sceneList)["scenes"], "MainLevel"));

    Json player = Call(ctx, "entity.create", Obj({{"name", Json("Player")}}));
    BS_CHECK(IsOk(player));
    const i64 playerId = Data(player)["id"].asInt();
    BS_CHECK(playerId != 0);

    Json camera = Call(ctx, "entity.create", Obj({{"name", Json("Camera")}}));
    BS_CHECK(IsOk(camera));
    const i64 cameraId = Data(camera)["id"].asInt();

    Json parented = Call(ctx, "entity.set_parent",
                         Obj({{"id", IdAsJson(cameraId)}, {"parent", Json("Player")}}));
    BS_CHECK(IsOk(parented));
    BS_CHECK_EQ(Data(parented)["parent"].asInt(), playerId);

    Json children = Call(ctx, "entity.get_children", Obj({{"name", Json("Player")}}));
    BS_CHECK(IsOk(children));
    BS_CHECK_EQ(Data(children)["children"].asArray().size(), static_cast<std::size_t>(1));
    BS_CHECK_EQ(Data(children)["children"].asArray()[0]["name"].asString(),
                std::string("Camera"));

    Json added = Call(ctx, "component.add",
                      Obj({{"name", Json("Player")}, {"component", Json("Transform")}}));
    BS_CHECK(IsOk(added));
    BS_CHECK(ContainsString(Data(added)["components"], "Transform"));

    Json fields = Call(ctx, "component.fields",
                       Obj({{"name", Json("Player")}, {"component", Json("Transform")}}));
    BS_CHECK(IsOk(fields));
    BS_CHECK(Data(fields)["fields"].isArray());

    Json component = Call(ctx, "component.get",
                          Obj({{"name", Json("Player")}, {"component", Json("Transform")}}));
    BS_CHECK(IsOk(component));
    BS_CHECK(Data(component)["value"].isObject());

    Json renamed = Call(ctx, "entity.rename",
                        Obj({{"id", IdAsJson(playerId)}, {"name", Json("PlayerOne")}}));
    BS_CHECK(IsOk(renamed));
    BS_CHECK_EQ(Data(renamed)["name"].asString(), std::string("PlayerOne"));

    Json removed = Call(ctx, "entity.remove", Obj({{"name", Json("Camera")}}));
    BS_CHECK(IsOk(removed));
    Json list = Call(ctx, "entity.list", Json());
    BS_CHECK(IsOk(list));
    BS_CHECK(!ContainsString(Data(list)["entities"], "Camera"));
}

BS_TEST_CASE(feature_play_control_advances_engine_frames) {
    BanalContext ctx;
    Json entity = Call(ctx, "entity.create", Obj({{"name", Json("Ticker")}}));
    BS_CHECK(IsOk(entity));

    Json started = Call(ctx, "play.start", Json());
    BS_CHECK(IsOk(started));
    BS_CHECK(Data(started)["running"].asBool());

    i64 frame = 0;
    for (int i = 0; i < 3; ++i) {
        Json stepped = Call(ctx, "play.step", Json());
        BS_CHECK(IsOk(stepped));
        frame = Data(stepped)["frame"].asInt();
    }
    BS_CHECK(frame >= 3);

    Json speed = Call(ctx, "play.set_speed", Obj({{"speed", Json(2.0)}}));
    BS_CHECK(IsOk(speed));
    f64 speedValue = Data(speed)["speed"].asFloat();
    BS_CHECK(speedValue >= 1.99f);
    BS_CHECK(speedValue <= 2.01f);

    Json paused = Call(ctx, "play.pause", Json());
    BS_CHECK(IsOk(paused));
    BS_CHECK(Data(paused)["paused"].asBool());

    Json afterPause = Call(ctx, "play.step", Json());
    BS_CHECK(IsOk(afterPause));
    BS_CHECK_EQ(Data(afterPause)["frame"].asInt(), frame);

    Json resumed = Call(ctx, "play.resume", Json());
    BS_CHECK(IsOk(resumed));
    BS_CHECK(!Data(resumed)["paused"].asBool());

    Json steppedAfterResume = Call(ctx, "play.step", Json());
    BS_CHECK(IsOk(steppedAfterResume));
    BS_CHECK(Data(steppedAfterResume)["frame"].asInt() > frame);

    Json stopped = Call(ctx, "play.stop", Json());
    BS_CHECK(IsOk(stopped));
    BS_CHECK(!Data(stopped)["running"].asBool());

    Json status = Call(ctx, "play.status", Json());
    BS_CHECK(IsOk(status));
    BS_CHECK(!Data(status)["running"].asBool());
    BS_CHECK_EQ(Data(status)["sceneEntities"].asInt(), static_cast<i64>(1));
}

BS_TEST_CASE(feature_export_package_round_trip) {
    BanalContext ctx;
    const fs::path project = MakeTempProject("export");
    const fs::path output = project / "build";

    WriteText(project / "Main.banalscene",
              "{\"format\":\"banal.scene\",\"version\":1,\"name\":\"Main\","
              "\"settings\":{},\"entities\":[]}");

    Json setPath = Call(ctx, "project.set_path", Obj({{"path", Json(project.string())}}));
    BS_CHECK(IsOk(setPath));

    Json validated = Call(ctx, "export.validate", Json());
    BS_CHECK(IsOk(validated));
    BS_CHECK(Data(validated)["valid"].asBool());

    Json config = Call(ctx, "export.config_set",
                       Obj({{"outputDir", Json(output.string())},
                            {"gameName", Json("FeatureGame")},
                            {"runSmokeTest", Json(false)}}));
    BS_CHECK(IsOk(config));

    Json exported = Call(ctx, "export.project", Json());
    BS_CHECK(IsOk(exported));
    BS_CHECK(Data(exported)["ok"].asBool());
    BS_CHECK(fs::exists(output / "FeatureGame" / "game.manifest.json"));
    BS_CHECK(fs::exists(output / "FeatureGame" / "Assets" / "FeatureGame.bpak"));

    Json status = Call(ctx, "export.status", Json());
    BS_CHECK(IsOk(status));
    BS_CHECK(Data(status)["hasResult"].asBool());
    BS_CHECK(Data(status)["ok"].asBool());

    Json last = Call(ctx, "export.last_result", Json());
    BS_CHECK(IsOk(last));
    BS_CHECK(Data(last)["ok"].asBool());

    Json pak = Call(ctx, "export.pak_list", Json());
    BS_CHECK(IsOk(pak));
    BS_CHECK(Data(pak)["count"].asInt() >= 1);

    std::error_code ec;
    fs::remove_all(project, ec);
}
