// banalctl mcp — MCP (Model Context Protocol) stdio front-end to the banal
// agent-control command registry (spec 09 / M9). Reads newline-delimited
// JSON-RPC 2.0 frames from stdin, writes responses to stdout. Implements
// initialize, tools/list and tools/call.
#include <banal/rpc/McpServer.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/AllCommands.hpp>

#include <iostream>
#include <sstream>
#include <string>

using namespace banal::rpc;

int main() {
    BanalContext context;
    CommandRegistry registry;
    RegisterDefaultCommands(registry);
    McpServer server(context, registry);

    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) {
            continue;
        }
        std::string response = server.ProcessFrame(line);
        std::cout << response << "\n";
        std::cout.flush();
    }
    return 0;
}
