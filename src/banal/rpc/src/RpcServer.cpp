#include <banal/rpc/RpcServer.hpp>

#include <banal/rpc/commands/AllCommands.hpp>

namespace banal::rpc {

// Custom error code for auth failures (not a standard JSON-RPC code).
constexpr int kUnauthorizedCode = -32001;

RpcServer::RpcServer(BanalContext& context, std::string token)
    : m_context(context), m_token(std::move(token)) {
    RegisterDefaultCommands();
}

RpcServer::~RpcServer() {
    Stop();
}

bool RpcServer::Start(const std::string& host, int port, int* outPort) {
    return m_http.Start(host, port,
                        [this](const std::string& body, const std::string& authHeader,
                               std::string& outBody, int& outStatus) {
                            outBody = HandleRequestBody(body, authHeader);
                            outStatus = 200;
                        },
                        outPort);
}

void RpcServer::Stop() { m_http.Stop(); }

void RpcServer::RegisterDefaultCommands() {
    banal::rpc::RegisterDefaultCommands(m_registry);
}

bool RpcServer::Authenticate(const banal::Json& request, const std::string& authHeader) {
    if (m_token.empty()) {
        return true; // auth disabled (local testing)
    }
    // Token may arrive as params.token or as an Authorization: Bearer header.
    std::string provided;
    if (request.isObject() && request.contains("params") &&
        request["params"].isObject()) {
        const banal::Json& p = request["params"];
        if (p.contains("token") && p["token"].isString()) {
            provided = p["token"].asString();
        }
    }
    if (provided.empty() && !authHeader.empty()) {
        // Strip a "Bearer " prefix if present.
        std::string header = authHeader;
        while (!header.empty() && header.front() == ' ') {
            header.erase(header.begin());
        }
        const std::string prefix = "bearer ";
        if (header.size() >= prefix.size() &&
            header.compare(0, prefix.size(), prefix) == 0) {
            header = header.substr(prefix.size());
        }
        provided = header;
    }
    return provided == m_token;
}

banal::Json RpcServer::HandleOne(const banal::Json& request, const std::string& authHeader) {
    // Every request must be a JSON object with a "jsonrpc":"2.0" field.
    banal::Json id;
    if (request.isObject() && request.contains("id")) {
        id = request["id"];
    }
    if (!request.isObject() || !request.contains("method")) {
        return JsonRpc::Error(id, JsonRpc::Code::InvalidRequest, "invalid request");
    }
    if (!request.contains("jsonrpc") || !request["jsonrpc"].isString() ||
        request["jsonrpc"].asString() != "2.0") {
        return JsonRpc::Error(id, JsonRpc::Code::InvalidRequest, "invalid request");
    }

    // Auth: a missing/wrong token is a protocol error, not a command result.
    if (!Authenticate(request, authHeader)) {
        return JsonRpc::Error(id, JsonRpc::Code::ParseError, "unauthorized");
    }

    const std::string method = request["method"].asString();
    banal::Json params; // default null when params omitted
    if (request.contains("params")) {
        params = request["params"];
    }

    try {
        CommandResult result = m_registry.Invoke(m_context, method, params);
        if (!result.ok) {
            return JsonRpc::Error(id, JsonRpc::Code::InvalidParams,
                                  result.message.empty() ? "command failed" : result.message);
        }
        return JsonRpc::Result(id, result.data);
    } catch (const std::runtime_error& e) {
        if (std::string(e.what()) == "unknown command: " + method) {
            return JsonRpc::Error(id, JsonRpc::Code::MethodNotFound,
                                  "method not found: " + method);
        }
        return JsonRpc::Error(id, JsonRpc::Code::InvalidParams, e.what());
    } catch (const std::exception& e) {
        return JsonRpc::Error(id, JsonRpc::Code::InternalError, e.what());
    }
}

std::string RpcServer::HandleRequestBody(const std::string& body, const std::string& authHeader) {
    std::vector<banal::Json> requests;
    std::string parseError;
    if (!JsonRpc::Parse(body, requests, parseError)) {
        return JsonRpc::Serialize(JsonRpc::Error(banal::Json(), JsonRpc::Code::ParseError,
                                                 parseError));
    }
    if (requests.size() == 1) {
        banal::Json response = HandleOne(requests[0], authHeader);
        return JsonRpc::Serialize(response);
    }
    // Batch: one response per request, in order.
    banal::Json batch(std::vector<banal::Json>{});
    for (const banal::Json& req : requests) {
        batch.push_back(HandleOne(req, authHeader));
    }
    return JsonRpc::Serialize(batch);
}

} // namespace banal::rpc
