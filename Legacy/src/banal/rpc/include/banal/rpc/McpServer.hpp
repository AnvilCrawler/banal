#pragma once
// banal/rpc/McpServer.hpp — an MCP (Model Context Protocol) stdio server over
// the same command registry (spec 11, "banalctl mcp").
//
// MCP is JSON-RPC 2.0 over stdin/stdout with newline-delimited frames. This
// server implements the three methods an agent needs: initialize, tools/list
// (one tool per registered command) and tools/call (delegates to the registry).
// It is front-end agnostic: the same BanalContext and CommandRegistry back the
// HTTP JSON-RPC server, the CLI and this stdio server.
#include <banal/rpc/BanalContext.hpp>
#include <banal/rpc/Command.hpp>

#include <string>

namespace banal::rpc {

class McpServer {
public:
    McpServer(BanalContext& context, const CommandRegistry& registry);

    // Process one newline-delimited JSON-RPC frame from `input` and return the
    // response frame to write to stdout. Handles initialize, tools/list,
    // tools/call and ping; unknown methods return a method-not-found error.
    std::string ProcessFrame(const std::string& input);

private:
    banal::Json HandleInitialize();
    banal::Json HandleToolsList();
    banal::Json HandleToolsCall(const banal::Json& params);
    banal::Json JsonRpcError(const banal::Json& id, const std::string& method);

    BanalContext& m_context;
    const CommandRegistry& m_registry;
    bool m_initialized = false;
};

} // namespace banal::rpc
