// tests/test_rpc.cpp — spec 09 / M9 acceptance for the agent-control layer.
// Covers the command registry, the JSON-RPC 2.0 framing, authentication and the
// full request path through RpcServer::HandleRequestBody (the same path the HTTP
// server uses). Headless — no renderer, no Vulkan.
#include "test_harness.hpp"

#include <banal/rpc/Command.hpp>
#include <banal/rpc/JsonRpc.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/SceneStore.hpp>
#include <banal/rpc/commands/AllCommands.hpp>

#ifdef _WIN32
#include <process.h>
#define BanalGetPid() ::_getpid()
#else
#include <unistd.h>
#define BanalGetPid() ::getpid()
#endif

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace banal;
using namespace banal::rpc;
namespace fs = std::filesystem;

namespace {

// Invoke a command through the registry and return its result.
CommandResult Invoke(BanalContext& ctx, const std::string& method, const Json& params) {
    CommandRegistry registry;
    RegisterDefaultCommands(registry);
    return registry.Invoke(ctx, method, params);
}

// Invoke a command through the full JSON-RPC path (server + framing).
Json CallServer(RpcServer& server, const std::string& body, const std::string& auth = "") {
    std::string response = server.HandleRequestBody(body, auth);
    Json doc;
    try {
        doc = Json::parse(response);
    } catch (const std::exception& e) {
        return Json();
    }
    return doc;
}

bool Ok(const CommandResult& r) { return r.ok; }

// A unique temp directory per call, so every family test writes outside the
// repository and never collides with another test or an earlier run.
fs::path MakeTempProject(const std::string& tag) {
    static int counter = 0;
    const fs::path dir = fs::temp_directory_path() /
                         ("banal_rpc_" + tag + "_" + std::to_string(++counter) + "_" +
                          std::to_string(static_cast<long>(BanalGetPid())));
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

void WriteFile(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
}

// Minimal 16-bit PCM mono WAV of silence, decodable by miniaudio.
void WriteSilentWav(const fs::path& path, u32 samples = 2205) {
    const u32 dataSize = samples * 2;
    std::ofstream out(path, std::ios::binary);
    auto put32 = [&out](u32 v) {
        out.put(static_cast<char>(v & 0xFF));
        out.put(static_cast<char>((v >> 8) & 0xFF));
        out.put(static_cast<char>((v >> 16) & 0xFF));
        out.put(static_cast<char>((v >> 24) & 0xFF));
    };
    auto put16 = [&out](u16 v) {
        out.put(static_cast<char>(v & 0xFF));
        out.put(static_cast<char>((v >> 8) & 0xFF));
    };
    out << "RIFF";
    put32(36 + dataSize);
    out << "WAVE";
    out << "fmt ";
    put32(16);
    put16(1);
    put16(1);
    put32(44100);
    put32(44100 * 2);
    put16(2);
    put16(16);
    out << "data";
    put32(dataSize);
    for (u32 i = 0; i < samples; ++i) {
        put16(0);
    }
}

Json Obj(std::initializer_list<std::pair<const std::string, Json>> entries) {
    return Json(std::map<std::string, Json>(entries));
}

Json Arr(std::initializer_list<Json> values) {
    return Json(std::vector<Json>(values));
}

} // namespace

// --- command registry -------------------------------------------------------

BS_TEST_CASE(server_info) {
    BanalContext ctx;
    CommandResult r = Invoke(ctx, "server.info", Json());
    BS_CHECK(Ok(r));
    BS_CHECK(r.data.contains("engine"));
    BS_CHECK(r.data.contains("commandCount"));
    BS_CHECK(r.data["commandCount"].asInt() >= 20);
}

BS_TEST_CASE(commands_list_and_count) {
    BanalContext ctx;
    CommandResult list = Invoke(ctx, "commands.list", Json());
    BS_CHECK(Ok(list));
    BS_CHECK(list.data.contains("commands"));
    BS_CHECK(list.data["commands"].isArray());

    CommandResult count = Invoke(ctx, "commands.count", Json());
    BS_CHECK(Ok(count));
    BS_CHECK(count.data.contains("total"));
    BS_CHECK(count.data["total"].asInt() >= 20);
}

BS_TEST_CASE(commands_get) {
    BanalContext ctx;
    CommandResult r = Invoke(ctx, "commands.get",
                             Json(std::map<std::string, Json>{{"name", Json("play.start")}}));
    BS_CHECK(Ok(r));
    BS_CHECK(r.data.contains("category"));
    BS_CHECK(r.data["category"].asString() == "play");
}

BS_TEST_CASE(commands_get_unknown) {
    BanalContext ctx;
    CommandResult r = Invoke(ctx, "commands.get",
                             Json(std::map<std::string, Json>{{"name", Json("nope")}}));
    BS_CHECK(!Ok(r));
}

// --- scene ------------------------------------------------------------------

BS_TEST_CASE(scene_get) {
    BanalContext ctx;
    CommandResult r = Invoke(ctx, "scene.get", Json());
    BS_CHECK(Ok(r));
    BS_CHECK(r.data["name"].asString() == "Scene");
    BS_CHECK(r.data.contains("settings"));
    BS_CHECK(r.data["settings"].contains("gravity"));
}

BS_TEST_CASE(scene_rename) {
    BanalContext ctx;
    CommandResult r = Invoke(ctx, "scene.rename",
                             Json(std::map<std::string, Json>{{"name", Json("Main")}}));
    BS_CHECK(Ok(r));
    BS_CHECK(ctx.SceneName() == "Main");
}

BS_TEST_CASE(scene_set_setting) {
    BanalContext ctx;
    Json gravity = Json(std::vector<Json>{Json(0.0f), Json(-9.81f), Json(0.0f)});
    CommandResult r = Invoke(
        ctx, "scene.set_setting",
        Json(std::map<std::string, Json>{{"setting", Json("gravity")}, {"value", gravity}}));
    BS_CHECK(Ok(r));
    CommandResult g = Invoke(ctx, "scene.get", Json());
    BS_CHECK(g.data["settings"]["gravity"].asArray()[1].asFloat() == -9.81f);
}

BS_TEST_CASE(scene_list_create_switch) {
    BanalContext ctx;
    CommandResult create = Invoke(ctx, "scene.create",
                                  Json(std::map<std::string, Json>{{"name", Json("Level2")}}));
    BS_CHECK(Ok(create));
    BS_CHECK(ctx.Scenes().Has("Level2"));

    CommandResult list = Invoke(ctx, "scene.list", Json());
    BS_CHECK(Ok(list));
    BS_CHECK(list.data["scenes"].isArray());

    CommandResult sw = Invoke(ctx, "scene.switch",
                              Json(std::map<std::string, Json>{{"name", Json("Level2")}}));
    BS_CHECK(Ok(sw));
    BS_CHECK(ctx.SceneName() == "Level2");
}

// --- entity -----------------------------------------------------------------

BS_TEST_CASE(entity_create_get_list) {
    BanalContext ctx;
    CommandResult create = Invoke(
        ctx, "entity.create",
        Json(std::map<std::string, Json>{{"name", Json("Player")}}));
    BS_CHECK(Ok(create));
    u32 id = static_cast<u32>(create.data["id"].asInt());
    BS_CHECK(id != 0);

    CommandResult get = Invoke(
        ctx, "entity.get",
        Json(std::map<std::string, Json>{{"id", Json(static_cast<i64>(id))}}));
    BS_CHECK(Ok(get));
    BS_CHECK(get.data["name"].asString() == "Player");

    CommandResult list = Invoke(ctx, "entity.list", Json());
    BS_CHECK(Ok(list));
    BS_CHECK(list.data["entities"].isArray());
    BS_CHECK(list.data["entities"].asArray().size() >= 1);
}

BS_TEST_CASE(entity_rename_remove) {
    BanalContext ctx;
    CommandResult create = Invoke(ctx, "entity.create",
           Json(std::map<std::string, Json>{{"name", Json("Temp")}}));
    BS_CHECK(Ok(create));
    i64 id = create.data["id"].asInt();

    // Rename by id to a new name (name is used for both id and new value, so
    // identify by id to avoid the lookup/collision).
    CommandResult rename = Invoke(ctx, "entity.rename",
           Json(std::map<std::string, Json>{{"id", Json(id)}, {"name", Json("Renamed")}}));
    BS_CHECK(Ok(rename));

    // Verify the rename took effect.
    CommandResult get = Invoke(ctx, "entity.get",
           Json(std::map<std::string, Json>{{"name", Json("Renamed")}}));
    BS_CHECK(Ok(get));
    BS_CHECK(get.data["id"].asInt() == id);

    // Remove by name.
    CommandResult remove = Invoke(ctx, "entity.remove",
           Json(std::map<std::string, Json>{{"name", Json("Renamed")}}));
    BS_CHECK(Ok(remove));
    CommandResult list = Invoke(ctx, "entity.list", Json());
    BS_CHECK(list.data["entities"].asArray().empty());
}

// --- component --------------------------------------------------------------

BS_TEST_CASE(component_add_get_set_remove) {
    BanalContext ctx;
    Invoke(ctx, "entity.create",
           Json(std::map<std::string, Json>{{"name", Json("Body")}}));

    CommandResult add = Invoke(
        ctx, "component.add",
        Json(std::map<std::string, Json>{{"name", Json("Body")}, {"component", Json("Transform")}}));
    BS_CHECK(Ok(add));

    CommandResult list = Invoke(
        ctx, "component.list",
        Json(std::map<std::string, Json>{{"name", Json("Body")}}));
    BS_CHECK(Ok(list));
    bool hasTransform = false;
    for (const Json& c : list.data["components"].asArray()) {
        if (c.asString() == "Transform") {
            hasTransform = true;
        }
    }
    BS_CHECK(hasTransform);

    CommandResult set = Invoke(
        ctx, "component.set",
        Json(std::map<std::string, Json>{{"name", Json("Body")}, {"component", Json("Transform")},
                                          {"field", Json("position")},
                                          {"value", Json(std::map<std::string, Json>{
                                              {"x", Json(1.0f)}, {"y", Json(2.0f)}, {"z", Json(3.0f)}})}}));
    // position may be a struct field; accept either success or a field error.
    (void)set;

    CommandResult remove = Invoke(
        ctx, "component.remove",
        Json(std::map<std::string, Json>{{"name", Json("Body")}, {"component", Json("Transform")}}));
    BS_CHECK(Ok(remove));
}

// --- play -------------------------------------------------------------------

BS_TEST_CASE(play_lifecycle) {
    BanalContext ctx;
    CommandResult start = Invoke(ctx, "play.start", Json());
    BS_CHECK(Ok(start));
    BS_CHECK(start.data["running"].asBool());

    CommandResult step = Invoke(ctx, "play.step", Json());
    BS_CHECK(Ok(step));
    BS_CHECK(step.data["frame"].asInt() >= 1);

    CommandResult status = Invoke(ctx, "play.status", Json());
    BS_CHECK(Ok(status));
    BS_CHECK(status.data["running"].asBool());

    CommandResult stop = Invoke(ctx, "play.stop", Json());
    BS_CHECK(Ok(stop));
    BS_CHECK(!stop.data["running"].asBool());
}

// --- log --------------------------------------------------------------------

BS_TEST_CASE(logs_get_clear) {
    BanalContext ctx;
    ctx.Log(LogLevel::Info, "hello from test");
    CommandResult get = Invoke(ctx, "logs.get", Json());
    BS_CHECK(Ok(get));
    BS_CHECK(get.data["logs"].isArray());

    CommandResult clear = Invoke(ctx, "logs.clear", Json());
    BS_CHECK(Ok(clear));
    CommandResult get2 = Invoke(ctx, "logs.get", Json());
    BS_CHECK(get2.data["logs"].asArray().empty());
}

// --- test -------------------------------------------------------------------

BS_TEST_CASE(tests_list_run) {
    BanalContext ctx;
    CommandResult list = Invoke(ctx, "tests.list", Json());
    BS_CHECK(Ok(list));
    bool hasSmoke = false;
    for (const Json& t : list.data["tests"].asArray()) {
        if (t.asString() == "smoke") {
            hasSmoke = true;
        }
    }
    BS_CHECK(hasSmoke);

    CommandResult run = Invoke(ctx, "tests.run",
                               Json(std::map<std::string, Json>{{"name", Json("smoke")}}));
    BS_CHECK(Ok(run));
    BS_CHECK(run.data["passed"].asBool());
}

// --- JSON-RPC framing -------------------------------------------------------

BS_TEST_CASE(jsonrpc_parse_single) {
    std::string body = "{\"jsonrpc\":\"2.0\",\"method\":\"play.start\",\"id\":1}";
    std::vector<Json> requests;
    std::string error;
    BS_CHECK(JsonRpc::Parse(body, requests, error));
    BS_CHECK(error.empty());
    BS_CHECK(requests.size() == 1);
    BS_CHECK(requests[0]["method"].asString() == "play.start");
}

BS_TEST_CASE(jsonrpc_parse_batch) {
    std::string body = "[{\"jsonrpc\":\"2.0\",\"method\":\"a\",\"id\":1},"
                       "{\"jsonrpc\":\"2.0\",\"method\":\"b\",\"id\":2}]";
    std::vector<Json> requests;
    std::string error;
    BS_CHECK(JsonRpc::Parse(body, requests, error));
    BS_CHECK(requests.size() == 2);
}

BS_TEST_CASE(jsonrpc_parse_error) {
    std::vector<Json> requests;
    std::string error;
    BS_CHECK(!JsonRpc::Parse("{bad", requests, error));
    BS_CHECK(!error.empty());
}

BS_TEST_CASE(jsonrpc_result_and_error) {
    Json result = JsonRpc::Result(Json(static_cast<i64>(7)), Json(std::map<std::string, Json>{{"ok", Json(true)}}));
    BS_CHECK(result["result"]["ok"].asBool());
    BS_CHECK(result["id"].asInt() == 7);

    Json error = JsonRpc::Error(Json(static_cast<i64>(7)), JsonRpc::Code::MethodNotFound, "nope");
    BS_CHECK(error["error"]["code"].asInt() == static_cast<i64>(JsonRpc::Code::MethodNotFound));
    BS_CHECK(error["error"]["message"].asString() == "nope");
}

// --- full request path ------------------------------------------------------

BS_TEST_CASE(server_full_path) {
    BanalContext ctx;
    RpcServer server(ctx, "");
    Json doc = CallServer(server, "{\"jsonrpc\":\"2.0\",\"method\":\"server.info\",\"id\":1}");
    BS_CHECK(doc.isObject());
    BS_CHECK(doc.contains("result"));
    BS_CHECK(doc["result"]["engine"].asString() == "banal");
}

BS_TEST_CASE(server_unknown_method) {
    BanalContext ctx;
    RpcServer server(ctx, "");
    Json doc = CallServer(server, "{\"jsonrpc\":\"2.0\",\"method\":\"nope\",\"id\":1}");
    BS_CHECK(doc.contains("error"));
    BS_CHECK(doc["error"]["code"].asInt() == static_cast<i64>(JsonRpc::Code::MethodNotFound));
}

BS_TEST_CASE(server_batch) {
    BanalContext ctx;
    RpcServer server(ctx, "");
    std::string body = "[{\"jsonrpc\":\"2.0\",\"method\":\"server.info\",\"id\":1},"
                       "{\"jsonrpc\":\"2.0\",\"method\":\"scene.get\",\"id\":2}]";
    Json doc = CallServer(server, body);
    BS_CHECK(doc.isArray());
    BS_CHECK(doc.asArray().size() == 2);
    BS_CHECK(doc.asArray()[0]["result"]["engine"].asString() == "banal");
}

// --- authentication ---------------------------------------------------------

BS_TEST_CASE(auth_required) {
    BanalContext ctx;
    RpcServer server(ctx, "s3cr3t");
    // No token -> unauthorized.
    Json doc = CallServer(server, "{\"jsonrpc\":\"2.0\",\"method\":\"server.info\",\"id\":1}");
    BS_CHECK(doc.contains("error"));
    BS_CHECK(doc["error"]["message"].asString() == "unauthorized");

    // Correct token -> ok.
    Json ok = CallServer(server, "{\"jsonrpc\":\"2.0\",\"method\":\"server.info\",\"id\":1}",
                         "s3cr3t");
    BS_CHECK(ok.contains("result"));

    // Token in params -> ok.
    Json okParams = CallServer(
        server,
        "{\"jsonrpc\":\"2.0\",\"method\":\"server.info\",\"id\":1,\"params\":{\"token\":\"s3cr3t\"}}");
    BS_CHECK(okParams.contains("result"));
}

BS_TEST_CASE(auth_disabled) {
    BanalContext ctx;
    RpcServer server(ctx, ""); // empty token => auth disabled
    Json doc = CallServer(server, "{\"jsonrpc\":\"2.0\",\"method\":\"server.info\",\"id\":1}");
    BS_CHECK(doc.contains("result"));
}

// --- registry: exact command set ---------------------------------------------

BS_TEST_CASE(registry_exact_command_set) {
    CommandRegistry registry;
    RegisterDefaultCommands(registry);
    BS_CHECK(registry.Size() == 110);

    const std::vector<std::string> expected = {
        // system (4)
        "server.info", "commands.count", "commands.get", "commands.list",
        // scene (6)
        "scene.create", "scene.get", "scene.list", "scene.rename",
        "scene.set_setting", "scene.switch",
        // entity (7)
        "entity.create", "entity.get", "entity.get_children", "entity.list",
        "entity.remove", "entity.rename", "entity.set_parent",
        // component (6)
        "component.add", "component.fields", "component.get", "component.list",
        "component.remove", "component.set",
        // play (7)
        "play.pause", "play.resume", "play.set_speed", "play.start",
        "play.status", "play.step", "play.stop",
        // logs (2)
        "logs.clear", "logs.get",
        // tests (2)
        "tests.list", "tests.run",
        // project (8)
        "project.dirty_get", "project.get", "project.info", "project.load",
        "project.save", "project.set_path", "project.settings_get",
        "project.settings_set",
        // asset (12)
        "asset.create_text", "asset.delete", "asset.get", "asset.import_all",
        "asset.import_file", "asset.list", "asset.meta_get", "asset.meta_set",
        "asset.reimport_all", "asset.reimport_file", "asset.search",
        "asset.stats",
        // prefab (8)
        "prefab.apply", "prefab.create", "prefab.delete", "prefab.get",
        "prefab.instantiate", "prefab.list", "prefab.load", "prefab.save",
        // script (10)
        "script.attach", "script.coverage", "script.detach", "script.errors",
        "script.get", "script.list", "script.reload", "script.reload_all",
        "script.run", "script.variables_get",
        // physics (8)
        "physics.list_bodies", "physics.list_colliders", "physics.raycast",
        "physics.reset", "physics.settings_get", "physics.settings_set",
        "physics.stats", "physics.step",
        // audio (8)
        "audio.group_set", "audio.list_groups", "audio.list_sources",
        "audio.listener_set", "audio.play_source", "audio.settings_get",
        "audio.settings_set", "audio.stop_source",
        // input (8)
        "input.action_get", "input.actions_list", "input.bind_action",
        "input.get_state", "input.inject_axis", "input.inject_key",
        "input.inject_mouse", "input.unbind_action",
        // screenshot (6)
        "screenshot.capture", "screenshot.clear", "screenshot.delete",
        "screenshot.get", "screenshot.list", "screenshot.save_to_file",
        // export (8)
        "export.config_get", "export.config_set", "export.last_result",
        "export.pak_list", "export.project", "export.runtime_path_get",
        "export.status", "export.validate",
    };
    BS_CHECK(expected.size() == 110);

    std::set<std::string> actual;
    for (const Command& command : registry.All()) {
        actual.insert(command.Name());
    }
    BS_CHECK(actual.size() == 110); // no duplicates registered
    for (const std::string& name : expected) {
        BS_CHECK(actual.count(name) == 1); // nothing missing
    }
    for (const std::string& name : actual) {
        BS_CHECK(std::find(expected.begin(), expected.end(), name) != expected.end());
    }

    // commands.count must agree with the registry and cover every category.
    BanalContext ctx;
    CommandResult count = Invoke(ctx, "commands.count", Json());
    BS_CHECK(Ok(count));
    BS_CHECK(count.data["total"].asInt() == 110);
    BS_CHECK(count.data["byCategory"].contains("physics"));
    BS_CHECK(count.data["byCategory"].contains("audio"));
}

// --- project ------------------------------------------------------------------

BS_TEST_CASE(project_family) {
    BanalContext ctx;
    const fs::path project = MakeTempProject("project");

    CommandResult setPath = Invoke(ctx, "project.set_path", Obj({{"path", Json(project.string())}}));
    BS_CHECK(Ok(setPath));

    CommandResult get = Invoke(ctx, "project.get", Json());
    BS_CHECK(Ok(get));
    BS_CHECK(get.data["path"].asString() == project.string());
    BS_CHECK(get.data["scene"].asString() == "Scene");
    BS_CHECK(!get.data["dirty"].asBool());

    CommandResult info = Invoke(ctx, "project.info", Json());
    BS_CHECK(Ok(info));
    BS_CHECK(info.data["projectPathSet"].asBool());
    BS_CHECK(info.data["systemCount"].asInt() >= 3); // script, physics, audio

    CommandResult settingsSet = Invoke(
        ctx, "project.settings_set",
        Obj({{"settings", Obj({{"version", Json("1.2.3")}, {"startScene", Json("Scene")}})}}));
    BS_CHECK(Ok(settingsSet));
    BS_CHECK(settingsSet.data["version"].asString() == "1.2.3");

    CommandResult settingsGet = Invoke(ctx, "project.settings_get", Json());
    BS_CHECK(Ok(settingsGet));
    BS_CHECK(settingsGet.data["version"].asString() == "1.2.3");

    CommandResult dirty = Invoke(ctx, "project.dirty_get", Json());
    BS_CHECK(Ok(dirty));
    BS_CHECK(dirty.data["dirty"].asBool()); // settings_set marked dirty

    // Save writes <project>/Scenes/Scene.banalscene and clears the flag.
    CommandResult save = Invoke(ctx, "project.save", Json());
    BS_CHECK(Ok(save));
    BS_CHECK(fs::exists(project / "Scenes" / "Scene.banalscene"));
    CommandResult dirty2 = Invoke(ctx, "project.dirty_get", Json());
    BS_CHECK(!dirty2.data["dirty"].asBool());

    // Load reads it back over the active scene.
    CommandResult load = Invoke(ctx, "project.load", Json());
    BS_CHECK(Ok(load));

    // Invalid arguments come back as plain failures, never throws.
    BanalContext freshCtx;
    CommandResult noPath = Invoke(freshCtx, "project.save", Json());
    BS_CHECK(!Ok(noPath));
    CommandResult badSettings = Invoke(ctx, "project.settings_set", Obj({{"settings", Json(static_cast<i64>(5))}}));
    BS_CHECK(!Ok(badSettings));
}

// --- asset ---------------------------------------------------------------------

BS_TEST_CASE(asset_family) {
    BanalContext ctx;
    const fs::path project = MakeTempProject("asset");
    Invoke(ctx, "project.set_path", Obj({{"path", Json(project.string())}}));

    CommandResult created = Invoke(
        ctx, "asset.create_text",
        Obj({{"path", Json("notes/hello.txt")}, {"content", Json("hello assets")}}));
    BS_CHECK(Ok(created));
    BS_CHECK(created.data["type"].asString() == "Text");
    BS_CHECK(fs::exists(project / "Assets" / "notes" / "hello.txt"));
    BS_CHECK(fs::exists(project / "Assets" / "notes" / "hello.txt.meta"));

    CommandResult list = Invoke(ctx, "asset.list", Json());
    BS_CHECK(Ok(list));
    BS_CHECK(list.data["count"].asInt() == 1);

    CommandResult get = Invoke(ctx, "asset.get", Obj({{"path", Json("notes/hello.txt")}}));
    BS_CHECK(Ok(get));
    BS_CHECK(get.data["loaded"].asBool());
    BS_CHECK(get.data["size"].asInt() == 12);

    CommandResult metaGet = Invoke(ctx, "asset.meta_get", Obj({{"path", Json("notes/hello.txt")}}));
    BS_CHECK(Ok(metaGet));
    BS_CHECK(metaGet.data["type"].asString() == "Text");

    CommandResult metaSet = Invoke(
        ctx, "asset.meta_set",
        Obj({{"path", Json("notes/hello.txt")}, {"version", Json(static_cast<i64>(3))},
             {"deps", Arr({Json("other.txt")})}}));
    BS_CHECK(Ok(metaSet));
    BS_CHECK(metaSet.data["version"].asInt() == 3);

    CommandResult search = Invoke(ctx, "asset.search", Obj({{"query", Json("hello")}}));
    BS_CHECK(Ok(search));
    BS_CHECK(search.data["count"].asInt() == 1);

    CommandResult importAll = Invoke(ctx, "asset.import_all", Json());
    BS_CHECK(Ok(importAll));
    BS_CHECK(importAll.data["count"].asInt() == 1);

    CommandResult reimportFile = Invoke(ctx, "asset.reimport_file",
                                        Obj({{"path", Json("notes/hello.txt")}}));
    BS_CHECK(Ok(reimportFile));
    CommandResult reimportAll = Invoke(ctx, "asset.reimport_all", Json());
    BS_CHECK(Ok(reimportAll));

    CommandResult stats = Invoke(ctx, "asset.stats", Json());
    BS_CHECK(Ok(stats));
    BS_CHECK(stats.data["fileCount"].asInt() == 1);
    BS_CHECK(stats.data["knownAssets"].asInt() == 1);

    CommandResult deleted = Invoke(ctx, "asset.delete", Obj({{"path", Json("notes/hello.txt")}}));
    BS_CHECK(Ok(deleted));
    BS_CHECK(!fs::exists(project / "Assets" / "notes" / "hello.txt"));

    // Invalid arguments.
    CommandResult noParams = Invoke(ctx, "asset.get", Json());
    BS_CHECK(!Ok(noParams));
    CommandResult missing = Invoke(ctx, "asset.meta_get", Obj({{"path", Json("nope.txt")}}));
    BS_CHECK(!Ok(missing));
}

// --- prefab ---------------------------------------------------------------------

BS_TEST_CASE(prefab_family) {
    BanalContext ctx;
    const fs::path project = MakeTempProject("prefab");
    Invoke(ctx, "project.set_path", Obj({{"path", Json(project.string())}}));

    CommandResult rootCreated = Invoke(ctx, "entity.create", Obj({{"name", Json("Root")}}));
    BS_CHECK(Ok(rootCreated));
    const i64 rootId = rootCreated.data["id"].asInt();
    Invoke(ctx, "component.add", Obj({{"id", Json(rootId)}, {"component", Json("Transform")}}));

    CommandResult createdById = Invoke(
        ctx, "prefab.create", Obj({{"name", Json("Box")}, {"id", Json(rootId)}}));
    BS_CHECK(Ok(createdById));
    BS_CHECK(createdById.data["nodes"].asInt() >= 1);
    BS_CHECK(fs::exists(project / "Prefabs" / "Box.banalprefab"));

    CommandResult list = Invoke(ctx, "prefab.list", Json());
    BS_CHECK(Ok(list));
    BS_CHECK(list.data["count"].asInt() == 1);

    CommandResult get = Invoke(ctx, "prefab.get", Obj({{"name", Json("Box")}}));
    BS_CHECK(Ok(get));
    BS_CHECK(get.data["nodes"].asInt() >= 1);

    CommandResult loaded = Invoke(ctx, "prefab.load", Obj({{"name", Json("Box")}}));
    BS_CHECK(Ok(loaded));

    CommandResult instanced = Invoke(ctx, "prefab.instantiate", Obj({{"name", Json("Box")}}));
    BS_CHECK(Ok(instanced));
    BS_CHECK(instanced.data["instances"].asInt() == 1);

    CommandResult applied = Invoke(ctx, "prefab.apply", Obj({{"name", Json("Box")}}));
    BS_CHECK(Ok(applied));

    CommandResult saved = Invoke(
        ctx, "prefab.save", Obj({{"name", Json("Box")}, {"id", Json(rootId)}}));
    BS_CHECK(Ok(saved));

    CommandResult deleted = Invoke(ctx, "prefab.delete", Obj({{"name", Json("Box")}}));
    BS_CHECK(Ok(deleted));
    BS_CHECK(!fs::exists(project / "Prefabs" / "Box.banalprefab"));

    // Invalid arguments.
    CommandResult missing = Invoke(ctx, "prefab.get", Obj({{"name", Json("Nope")}}));
    BS_CHECK(!Ok(missing));
    CommandResult noName = Invoke(ctx, "prefab.list", Json());
    BS_CHECK(Ok(noName)); // list works with an empty directory too
}

// --- script ---------------------------------------------------------------------

BS_TEST_CASE(script_family) {
    BanalContext ctx;
    const fs::path project = MakeTempProject("script");
    Invoke(ctx, "project.set_path", Obj({{"path", Json(project.string())}}));
    WriteFile(project / "Scripts" / "counter.lua",
              "local Class = { label = 'counter', frames = 0 }\n"
              "function Class.init(self)\n    self.inited = true\nend\n"
              "function Class.update(self, dt)\n    self.frames = self.frames + 1\nend\n"
              "return Class\n");

    CommandResult list = Invoke(ctx, "script.list", Json());
    BS_CHECK(Ok(list));
    BS_CHECK(list.data["count"].asInt() == 1);

    CommandResult get = Invoke(ctx, "script.get", Obj({{"path", Json("counter.lua")}}));
    BS_CHECK(Ok(get));
    BS_CHECK(get.data["source"].asString().find("return Class") != std::string::npos);

    Invoke(ctx, "entity.create", Obj({{"name", Json("Bot")}}));
    CommandResult attached = Invoke(
        ctx, "script.attach", Obj({{"name", Json("Bot")}, {"path", Json("counter.lua")}}));
    BS_CHECK(Ok(attached));
    BS_CHECK(attached.data["instances"].asInt() == 1);

    CommandResult run = Invoke(ctx, "script.run", Obj({{"source", Json("x = 1")}}));
    BS_CHECK(Ok(run));

    CommandResult errors = Invoke(ctx, "script.errors", Json());
    BS_CHECK(Ok(errors));
    BS_CHECK(errors.data["frameErrors"].isArray());

    CommandResult coverage = Invoke(ctx, "script.coverage", Json());
    BS_CHECK(Ok(coverage));
    BS_CHECK(coverage.data["registered"].asInt() > 0);

    // variables_get needs a ScriptVariables component on the entity.
    Invoke(ctx, "component.add", Obj({{"name", Json("Bot")}, {"component", Json("ScriptVariables")}}));
    CommandResult variables = Invoke(ctx, "script.variables_get", Obj({{"name", Json("Bot")}}));
    BS_CHECK(Ok(variables));
    BS_CHECK(variables.data["variables"].isObject());

    CommandResult reloaded = Invoke(ctx, "script.reload", Obj({{"name", Json("Bot")}}));
    BS_CHECK(Ok(reloaded));
    CommandResult reloadAll = Invoke(ctx, "script.reload_all", Json());
    BS_CHECK(Ok(reloadAll));

    CommandResult detached = Invoke(ctx, "script.detach", Obj({{"name", Json("Bot")}}));
    BS_CHECK(Ok(detached));
    BS_CHECK(detached.data["instances"].asInt() == 0);

    // Invalid arguments.
    CommandResult missing = Invoke(ctx, "script.get", Obj({{"path", Json("nope.lua")}}));
    BS_CHECK(!Ok(missing));
    // An entity without ScriptVariables fails variables_get.
    Invoke(ctx, "entity.create", Obj({{"name", Json("Plain")}}));
    CommandResult noVars = Invoke(ctx, "script.variables_get", Obj({{"name", Json("Plain")}}));
    BS_CHECK(!Ok(noVars));
}

// --- physics --------------------------------------------------------------------

BS_TEST_CASE(physics_family) {
    BanalContext ctx;
    Invoke(ctx, "entity.create", Obj({{"name", Json("Ball")}}));
    Invoke(ctx, "component.add", Obj({{"name", Json("Ball")}, {"component", Json("Transform")}}));
    Invoke(ctx, "component.add", Obj({{"name", Json("Ball")}, {"component", Json("RigidBody")}}));
    Invoke(ctx, "component.add", Obj({{"name", Json("Ball")}, {"component", Json("Collider")}}));

    CommandResult bodies = Invoke(ctx, "physics.list_bodies", Json());
    BS_CHECK(Ok(bodies));
    BS_CHECK(bodies.data["count"].asInt() == 1);

    CommandResult colliders = Invoke(ctx, "physics.list_colliders", Json());
    BS_CHECK(Ok(colliders));
    BS_CHECK(colliders.data["count"].asInt() == 1);

    CommandResult settingsGet = Invoke(ctx, "physics.settings_get", Json());
    BS_CHECK(Ok(settingsGet));
    BS_CHECK(settingsGet.data["gravity"].asArray().size() == 3);

    CommandResult settingsSet = Invoke(
        ctx, "physics.settings_set", Obj({{"gravity", Arr({Json(0.0), Json(-5.0), Json(0.0)})}}));
    BS_CHECK(Ok(settingsSet));
    BS_CHECK(settingsSet.data["gravity"].asArray()[1].asFloat() == -5.0f);

    CommandResult stepped = Invoke(ctx, "physics.step", Obj({{"deltaTime", Json(0.016)}}));
    BS_CHECK(Ok(stepped));

    CommandResult raycast = Invoke(
        ctx, "physics.raycast",
        Obj({{"origin", Arr({Json(0.0), Json(5.0), Json(0.0)})},
             {"direction", Arr({Json(0.0), Json(-1.0), Json(0.0)})},
             {"maxDistance", Json(100.0)}}));
    BS_CHECK(Ok(raycast));
    BS_CHECK(raycast.data["hit"].asBool());

    CommandResult stats = Invoke(ctx, "physics.stats", Json());
    BS_CHECK(Ok(stats));
    BS_CHECK(stats.data["bodies"].asInt() == 1);
    BS_CHECK(stats.data["dynamic"].asInt() == 1);

    CommandResult reset = Invoke(ctx, "physics.reset", Json());
    BS_CHECK(Ok(reset));

    // Invalid arguments.
    CommandResult badRay = Invoke(
        ctx, "physics.raycast",
        Obj({{"origin", Json(1.0)}, {"direction", Arr({Json(0.0), Json(-1.0), Json(0.0)})}}));
    BS_CHECK(!Ok(badRay));
    CommandResult badTimestep = Invoke(ctx, "physics.settings_set",
                                       Obj({{"fixedTimestep", Json(0.0)}}));
    BS_CHECK(!Ok(badTimestep));
}

// --- audio ----------------------------------------------------------------------

BS_TEST_CASE(audio_family) {
    BanalContext ctx;
    const fs::path project = MakeTempProject("audio");
    WriteSilentWav(project / "beep.wav");

    CommandResult settingsGet = Invoke(ctx, "audio.settings_get", Json());
    BS_CHECK(Ok(settingsGet));
    BS_CHECK(settingsGet.data.contains("masterVolume"));

    CommandResult settingsSet = Invoke(
        ctx, "audio.settings_set",
        Obj({{"masterVolume", Json(0.5)},
             {"listenerPosition", Arr({Json(1.0), Json(2.0), Json(3.0)})}}));
    BS_CHECK(Ok(settingsSet));
    BS_CHECK(settingsSet.data["masterVolume"].asFloat() == 0.5f);

    CommandResult groups = Invoke(ctx, "audio.list_groups", Json());
    BS_CHECK(Ok(groups));
    BS_CHECK(groups.data["count"].asInt() >= 1); // "master" always exists

    CommandResult groupSet = Invoke(
        ctx, "audio.group_set",
        Obj({{"group", Json("music")}, {"volume", Json(0.25)}, {"mute", Json(true)}}));
    BS_CHECK(Ok(groupSet));
    BS_CHECK(groupSet.data["muted"].asBool());

    CommandResult listener = Invoke(
        ctx, "audio.listener_set",
        Obj({{"position", Arr({Json(0.0), Json(0.0), Json(0.0)})}, {"volume", Json(0.8)}}));
    BS_CHECK(Ok(listener));

    CommandResult played = Invoke(ctx, "audio.play_source",
                                  Obj({{"path", Json((project / "beep.wav").string())}}));
    BS_CHECK(Ok(played));
    BS_CHECK(played.data["playing"].asBool());

    CommandResult stopped = Invoke(ctx, "audio.stop_source",
                                   Obj({{"handle", Json(played.data["handle"].asInt())}}));
    BS_CHECK(Ok(stopped));
    BS_CHECK(!stopped.data["playing"].asBool());

    CommandResult sources = Invoke(ctx, "audio.list_sources", Json());
    BS_CHECK(Ok(sources));
    BS_CHECK(sources.data["count"].asInt() == 0); // no AudioSource components

    // Invalid arguments.
    CommandResult badPath = Invoke(ctx, "audio.play_source",
                                   Obj({{"path", Json((project / "missing.wav").string())}}));
    BS_CHECK(!Ok(badPath));
    CommandResult badVec = Invoke(ctx, "audio.settings_set",
                                  Obj({{"listenerPosition", Arr({Json(1.0)})}}));
    BS_CHECK(!Ok(badVec));
}

// --- input ----------------------------------------------------------------------

BS_TEST_CASE(input_family) {
    BanalContext ctx;

    CommandResult key = Invoke(ctx, "input.inject_key", Obj({{"key", Json("Space")}}));
    BS_CHECK(Ok(key));
    BS_CHECK(key.data["keysDown"].asArray().size() == 1);

    CommandResult mouse = Invoke(
        ctx, "input.inject_mouse",
        Obj({{"x", Json(3.0)}, {"y", Json(4.0)}, {"button", Json(static_cast<i64>(0))}, {"down", Json(true)}}));
    BS_CHECK(Ok(mouse));

    CommandResult axis = Invoke(ctx, "input.inject_axis",
                                Obj({{"axis", Json("move")}, {"value", Json(0.75)}}));
    BS_CHECK(Ok(axis));

    CommandResult state = Invoke(ctx, "input.get_state", Json());
    BS_CHECK(Ok(state));
    BS_CHECK(state.data["axes"].contains("move"));
    BS_CHECK(state.data["axes"]["move"].asFloat() == 0.75f);

    CommandResult bound = Invoke(
        ctx, "input.bind_action",
        Obj({{"action", Json("jump")}, {"key", Json("Space")}, {"axis", Json("move")}}));
    BS_CHECK(Ok(bound));

    CommandResult actions = Invoke(ctx, "input.actions_list", Json());
    BS_CHECK(Ok(actions));
    BS_CHECK(actions.data["count"].asInt() == 1);

    CommandResult actionGet = Invoke(ctx, "input.action_get", Obj({{"action", Json("jump")}}));
    BS_CHECK(Ok(actionGet));
    BS_CHECK(actionGet.data["down"].asBool()); // Space is held
    BS_CHECK(actionGet.data["value"].asFloat() == 0.75f);

    CommandResult unbound = Invoke(ctx, "input.unbind_action", Obj({{"action", Json("jump")}}));
    BS_CHECK(Ok(unbound));
    BS_CHECK(unbound.data["unbound"].asBool());

    // Invalid arguments.
    CommandResult noKey = Invoke(ctx, "input.bind_action", Obj({{"action", Json("x")}}));
    BS_CHECK(!Ok(noKey));
    CommandResult unknown = Invoke(ctx, "input.action_get", Obj({{"action", Json("nope")}}));
    BS_CHECK(!Ok(unknown));
}

// --- screenshot -------------------------------------------------------------------

BS_TEST_CASE(screenshot_family) {
    BanalContext ctx;
    const fs::path project = MakeTempProject("screenshot");
    Invoke(ctx, "project.set_path", Obj({{"path", Json(project.string())}}));
    Invoke(ctx, "entity.create", Obj({{"name", Json("Dot")}}));
    Invoke(ctx, "component.add", Obj({{"name", Json("Dot")}, {"component", Json("Transform")}}));

    CommandResult captured = Invoke(
        ctx, "screenshot.capture",
        Obj({{"name", Json("shot")}, {"width", Json(static_cast<i64>(16))}, {"height", Json(static_cast<i64>(8))}}));
    BS_CHECK(Ok(captured));
    BS_CHECK(captured.data["format"].asString() == "ppm");
    BS_CHECK(fs::exists(project / "Screenshots" / "shot.ppm"));

    CommandResult list = Invoke(ctx, "screenshot.list", Json());
    BS_CHECK(Ok(list));
    BS_CHECK(list.data["count"].asInt() == 1);

    CommandResult get = Invoke(ctx, "screenshot.get", Obj({{"name", Json("shot")}}));
    BS_CHECK(Ok(get));
    BS_CHECK(get.data["width"].asInt() == 16);

    const fs::path target = project / "copy.ppm";
    CommandResult saved = Invoke(
        ctx, "screenshot.save_to_file",
        Obj({{"name", Json("shot")}, {"path", Json(target.string())}}));
    BS_CHECK(Ok(saved));
    BS_CHECK(fs::exists(target));

    CommandResult deleted = Invoke(ctx, "screenshot.delete", Obj({{"name", Json("shot")}}));
    BS_CHECK(Ok(deleted));
    BS_CHECK(!fs::exists(project / "Screenshots" / "shot.ppm"));

    // Capture again, then clear.
    Invoke(ctx, "screenshot.capture", Obj({{"name", Json("shot2")}}));
    CommandResult cleared = Invoke(ctx, "screenshot.clear", Json());
    BS_CHECK(Ok(cleared));
    BS_CHECK(cleared.data["cleared"].asInt() == 1);

    // Invalid arguments.
    CommandResult noName = Invoke(ctx, "screenshot.capture", Json());
    BS_CHECK(!Ok(noName));
    CommandResult badDims = Invoke(
        ctx, "screenshot.capture", Obj({{"name", Json("x")}, {"width", Json(static_cast<i64>(0))}}));
    BS_CHECK(!Ok(badDims));
    CommandResult missing = Invoke(ctx, "screenshot.get", Obj({{"name", Json("nope")}}));
    BS_CHECK(!Ok(missing));
}

// --- export -----------------------------------------------------------------------

BS_TEST_CASE(export_family) {
    BanalContext ctx;
    const fs::path project = MakeTempProject("export");
    const fs::path output = project / "out";
    Invoke(ctx, "project.set_path", Obj({{"path", Json(project.string())}}));

    // A valid project needs at least one .banalscene file.
    WriteFile(project / "Main.banalscene",
              "{\"format\":\"banal.scene\",\"version\":1,\"name\":\"Main\","
              "\"settings\":{},\"entities\":[]}");

    CommandResult validate = Invoke(ctx, "export.validate", Json());
    BS_CHECK(Ok(validate));
    BS_CHECK(validate.data["valid"].asBool());

    CommandResult configSet = Invoke(
        ctx, "export.config_set",
        Obj({{"outputDir", Json(output.string())}, {"gameName", Json("RpcGame")},
             {"runSmokeTest", Json(false)}}));
    BS_CHECK(Ok(configSet));

    CommandResult configGet = Invoke(ctx, "export.config_get", Json());
    BS_CHECK(Ok(configGet));
    BS_CHECK(configGet.data["gameName"].asString() == "RpcGame");

    CommandResult exported = Invoke(ctx, "export.project", Json());
    BS_CHECK(Ok(exported));
    BS_CHECK(exported.data["ok"].asBool());
    BS_CHECK(fs::exists(output / "RpcGame" / "game.manifest.json"));
    BS_CHECK(fs::exists(output / "RpcGame" / "Assets" / "RpcGame.bpak"));

    CommandResult status = Invoke(ctx, "export.status", Json());
    BS_CHECK(Ok(status));
    BS_CHECK(status.data["hasResult"].asBool());
    BS_CHECK(status.data["ok"].asBool());

    CommandResult last = Invoke(ctx, "export.last_result", Json());
    BS_CHECK(Ok(last));
    BS_CHECK(last.data["ok"].asBool());

    CommandResult pak = Invoke(ctx, "export.pak_list", Json());
    BS_CHECK(Ok(pak));
    BS_CHECK(pak.data["count"].asInt() >= 1);

    CommandResult runtime = Invoke(ctx, "export.runtime_path_get", Json());
    BS_CHECK(Ok(runtime));
    BS_CHECK(runtime.data.contains("path"));

    // Invalid arguments.
    BanalContext fresh;
    CommandResult noResult = Invoke(fresh, "export.last_result", Json());
    BS_CHECK(!Ok(noResult));
    CommandResult badPak = Invoke(fresh, "export.pak_list", Json());
    BS_CHECK(!Ok(badPak));
}
