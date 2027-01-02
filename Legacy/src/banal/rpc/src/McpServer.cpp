#include <banal/rpc/McpServer.hpp>
#include <banal/rpc/JsonRpc.hpp>

namespace banal::rpc {

// Forward declarations: MCP text-content helpers used by HandleToolsCall.
static banal::Json TextContent(const std::string& text);
static banal::Json BadInput(const std::string& message);

McpServer::McpServer(BanalContext& context, const CommandRegistry& registry)
    : m_context(context), m_registry(registry) {}

std::string McpServer::ProcessFrame(const std::string& input) {
    banal::Json request;
    try {
        request = banal::Json::parse(input);
    } catch (const std::exception& e) {
        return JsonRpc::Error(banal::Json(), JsonRpc::Code::ParseError,
                              std::string("parse error: ") + e.what()).dump();
    }

    banal::Json id;
    if (request.isObject() && request.contains("id")) {
        id = request["id"];
    }
    const std::string method =
        request.isObject() && request.contains("method") && request["method"].isString()
            ? request["method"].asString() : "";
    banal::Json params;
    if (request.isObject() && request.contains("params")) {
        params = request["params"];
    }

    banal::Json result;
    if (method == "initialize") {
        result = HandleInitialize();
    } else if (method == "tools/list") {
        result = HandleToolsList();
    } else if (method == "tools/call") {
        result = HandleToolsCall(params);
    } else if (method == "ping") {
        result = banal::Json(std::map<std::string, banal::Json>{});
    } else {
        return JsonRpcError(id, method).dump();
    }
    // JSON-RPC 2.0 requires the envelope on every response, not just errors.
    banal::Json response;
    response.set("jsonrpc", banal::Json(std::string("2.0")));
    response.set("id", id);
    response.set("result", std::move(result));
    return response.dump();
}

banal::Json McpServer::HandleInitialize() {
    m_initialized = true;
    banal::Json capabilities;
    capabilities.set("tools", banal::Json(std::map<std::string, banal::Json>{}));
    banal::Json serverInfo;
    serverInfo.set("name", banal::Json(std::string("banalctl-mcp")));
    serverInfo.set("version", banal::Json(std::string("0.1.0")));
    banal::Json response;
    response.set("protocolVersion", banal::Json(std::string("2024-11-05")));
    response.set("capabilities", capabilities);
    response.set("serverInfo", serverInfo);
    return response;
}

banal::Json McpServer::HandleToolsList() {
    banal::Json tools = banal::Json(std::vector<banal::Json>{});
    for (const Command& command : m_registry.All()) {
        banal::Json tool = command.Meta();
        // MCP tools need an inputSchema object.
        banal::Json schema;
        schema.set("type", banal::Json(std::string("object")));
        schema.set("properties", banal::Json(std::map<std::string, banal::Json>{}));
        schema.set("additionalProperties", banal::Json(true));
        tool.set("inputSchema", std::move(schema));
        tools.push_back(std::move(tool));
    }
    banal::Json response;
    response.set("tools", std::move(tools));
    return response;
}

banal::Json McpServer::HandleToolsCall(const banal::Json& params) {
    banal::Json result = banal::Json(std::map<std::string, banal::Json>{});
    if (!params.isObject() || !params.contains("name") || !params["name"].isString()) {
        result.set("isError", banal::Json(true));
        result.set("content", BadInput("missing tool name"));
        return result;
    }
    const std::string name = params["name"].asString();
    const Command* command = m_registry.Get(name);
    if (command == nullptr) {
        result.set("isError", banal::Json(true));
        result.set("content", BadInput("unknown tool: " + name));
        return result;
    }
    banal::Json args;
    if (params.contains("arguments")) {
        args = params["arguments"];
    }
    // A command failure must surface as a tool error, not kill the server:
    // lookups like entity.get throw std::runtime_error for missing entities.
    CommandResult res;
    try {
        res = command->Invoke(m_context, args);
    } catch (const std::exception& e) {
        result.set("isError", banal::Json(true));
        result.set("content", BadInput(std::string("tool failed: ") + e.what()));
        return result;
    }
    result.set("isError", banal::Json(!res.ok));
    banal::Json payload = res.data;
    payload.set("ok", banal::Json(res.ok));
    payload.set("message", banal::Json(res.message));
    result.set("content", TextContent(payload.dump()));
    return result;
}

// Build an MCP text-content array for a message.
static banal::Json TextContent(const std::string& text) {
    banal::Json item;
    item.set("type", banal::Json(std::string("text")));
    item.set("text", banal::Json(text));
    return banal::Json(std::vector<banal::Json>{std::move(item)});
}

static banal::Json BadInput(const std::string& message) {
    return TextContent(message);
}

banal::Json McpServer::JsonRpcError(const banal::Json& id, const std::string& method) {
    banal::Json error;
    error.set("code", banal::Json(static_cast<i64>(-32601)));
    error.set("message", banal::Json(std::string("method not found: ") + method));
    banal::Json response;
    response.set("jsonrpc", banal::Json(std::string("2.0")));
    response.set("id", id);
    response.set("error", std::move(error));
    return response;
}

} // namespace banal::rpc
