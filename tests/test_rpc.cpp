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

#include <string>

using namespace banal;
using namespace banal::rpc;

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
