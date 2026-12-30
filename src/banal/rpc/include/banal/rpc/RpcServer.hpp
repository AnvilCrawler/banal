#pragma once
// banal/rpc/RpcServer.hpp — the agent-control server (spec 11).
//
// Ties together the BanalContext, the CommandRegistry and token auth, and sits
// on top of the HttpServer. It speaks JSON-RPC 2.0: each HTTP POST body is a
// request whose `method` is a registered command name. Auth is a shared token
// sent as `Authorization: Bearer <token>` or as params.token; a missing/wrong
// token yields a JSON-RPC error (not a command result). The server is fully
// headless-capable and thread-safe (each request is handled on the accept
// thread; the context guards its own mutable state).
#include <banal/rpc/BanalContext.hpp>
#include <banal/rpc/Command.hpp>
#include <banal/rpc/HttpServer.hpp>
#include <banal/rpc/JsonRpc.hpp>

#include <string>

namespace banal::rpc {

class RpcServer {
public:
    RpcServer(BanalContext& context, std::string token = "");
    ~RpcServer();

    // Register the standard command set (project/scene/entity/.../export).
    void RegisterDefaultCommands();

    // Start listening on host:port (background thread). outPort receives the
    // actual bound port. Returns false if the socket could not be bound.
    bool Start(const std::string& host, int port, int* outPort = nullptr);
    void Stop();
    bool IsRunning() const { return m_http.IsRunning(); }
    int Port() const { return m_http.Port(); }

    // The command registry (for tools/list, commands.list, banalctl --list).
    const CommandRegistry& Registry() const { return m_registry; }

    // Handle a single JSON-RPC request body in-process (no socket). Used by the
    // CLI/MCP unit tests and by batch files. `authHeader` is the raw
    // Authorization header (may be empty); returns the response body string.
    std::string HandleRequestBody(const std::string& body, const std::string& authHeader);

    // The shared token. Empty means auth is disabled (local testing only).
    const std::string& Token() const { return m_token; }
    void SetToken(std::string token) { m_token = std::move(token); }

private:
    // Returns the JSON-RPC response (object or array) for one request object.
    banal::Json HandleOne(const banal::Json& request, const std::string& authHeader);
    // Extracts and validates the token from a request (header or params).
    bool Authenticate(const banal::Json& request, const std::string& headerToken);

    BanalContext& m_context;
    std::string m_token;
    CommandRegistry m_registry;
    HttpServer m_http;
};

} // namespace banal::rpc
