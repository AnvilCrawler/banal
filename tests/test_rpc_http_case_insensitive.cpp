// tests/test_rpc_http_case_insensitive.cpp — regression coverage for the
// end-to-end HTTP/RPC/MCP path over real sockets. Earlier tests called
// HandleRequestBody directly and missed every defect in the transport:
//   1. HttpServer handed the handler the raw request (status line + headers),
//      so the JSON-RPC parser saw "POST / HTTP/1.1..." and every real request
//      answered with a parse error.
//   2. Content-Length / Authorization were matched case-sensitively against
//      lowercase; the usual "Content-Length:" spelling never matched, so a
//      request split across TCP segments was treated as an empty body.
//   3. MCP success responses were missing the JSON-RPC 2.0 envelope.
//   4. MCP tools/call for a nonexistent entity threw past the MCP layer and
//      terminated the server process.
#include "test_harness.hpp"

#include <banal/rpc/HttpServer.hpp>
#include <banal/rpc/McpServer.hpp>
#include <banal/rpc/RpcServer.hpp>
#include <banal/rpc/commands/AllCommands.hpp>

#include <banal/rpc/src/SocketCompat.hpp>

#include <chrono>
#include <string>
#include <thread>

using namespace banal;
using namespace banal::rpc;

namespace {

net::Socket ConnectLocal(int port) {
    if (!net::Startup()) {
        return net::kInvalid;
    }
    net::Socket fd = socket(AF_INET, SOCK_STREAM, 0);
    if (!net::Valid(fd)) {
        return net::kInvalid;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        net::Close(fd);
        return net::kInvalid;
    }
    return fd;
}

std::string ReadAll(net::Socket fd) {
    std::string out;
    char buf[4096];
    for (;;) {
        // HTTP/1.1 keep-alive: the server does not close after responding,
        // so stop when the socket goes quiet rather than waiting for EOF.
        if (!net::WaitReadable(fd, 3000)) break;
        const long n = net::Recv(fd, buf, sizeof(buf));
        if (n <= 0) break;
        out.append(buf, static_cast<size_t>(n));
    }
    return out;
}

std::string PostRaw(net::Socket fd, const std::string& body, bool mixedCase, bool splitPacket) {
    std::string req = "POST / HTTP/1.1\r\n"
                      "Host: 127.0.0.1\r\n"
                      "Content-Type: application/json\r\n";
    req += mixedCase ? "Content-Length: " : "content-length: ";
    req += std::to_string(body.size()) + "\r\n\r\n";
    if (splitPacket) {
        // Headers first, body a moment later: two TCP segments, like curl and
        // most real clients produce.
        net::Send(fd, req.data(), req.size());
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        net::Send(fd, body.data(), body.size());
    } else {
        req += body;
        net::Send(fd, req.data(), req.size());
    }
    return ReadAll(fd);
}

// Start an RpcServer on a free localhost port.
bool StartServer(RpcServer& server, int& port) {
    for (int p = 10000; p < 11000; ++p) {
        if (server.Start("127.0.0.1", p)) {
            port = p;
            return true;
        }
    }
    return false;
}

Json ParseBody(const std::string& response) {
    const size_t sep = response.find("\r\n\r\n");
    if (sep == std::string::npos) return Json();
    try {
        return Json::parse(response.substr(sep + 4));
    } catch (const std::exception&) {
        return Json();
    }
}

Json CallServer(RpcServer& server, const std::string& body) {
    std::string response = server.HandleRequestBody(body, "");
    try {
        return Json::parse(response);
    } catch (const std::exception&) {
        return Json();
    }
}

} // namespace

// The full path from the bug report: a client POSTing JSON-RPC over a real
// socket. Old code: the handler received the raw request -> parse error.
BS_TEST_CASE(http_body_reaches_handler) {
    BanalContext ctx;
    RpcServer server(ctx);
    int port = 0;
    BS_CHECK(StartServer(server, port));

    const std::string body =
        R"({"jsonrpc":"2.0","method":"entity.create","params":{"name":"rpc_case_probe"},"id":1})";
    net::Socket fd = ConnectLocal(port);
    BS_CHECK(net::Valid(fd));
    const std::string response = PostRaw(fd, body, /*mixedCase=*/true, /*splitPacket=*/false);
    net::Close(fd);

    BS_CHECK(response.find("200 OK") != std::string::npos);
    Json doc = ParseBody(response);
    BS_CHECK(doc.isObject());
    BS_CHECK(doc.contains("result"));
    BS_CHECK(!doc.contains("error"));
    server.Stop();
}

// Headers and body in separate TCP segments with the standard mixed-case
// Content-Length: the old parser never matched the header, so the second
// segment was never read and the JSON body arrived empty.
BS_TEST_CASE(http_split_packet_content_length) {
    BanalContext ctx;
    RpcServer server(ctx);
    int port = 0;
    BS_CHECK(StartServer(server, port));

    const std::string body =
        R"({"jsonrpc":"2.0","method":"entity.create","params":{"name":"rpc_split_probe"},"id":2})";
    net::Socket fd = ConnectLocal(port);
    BS_CHECK(net::Valid(fd));
    const std::string response = PostRaw(fd, body, /*mixedCase=*/true, /*splitPacket=*/true);
    net::Close(fd);

    Json doc = ParseBody(response);
    BS_CHECK(doc.isObject());
    BS_CHECK(doc.contains("result"));
    BS_CHECK(!doc.contains("error"));
    server.Stop();
}

// Lowercase header spellings must work too (legal per RFC 7230).
BS_TEST_CASE(http_lowercase_content_length) {
    BanalContext ctx;
    RpcServer server(ctx);
    int port = 0;
    BS_CHECK(StartServer(server, port));

    const std::string body = R"({"jsonrpc":"2.0","method":"server.info","id":3})";
    net::Socket fd = ConnectLocal(port);
    BS_CHECK(net::Valid(fd));
    const std::string response = PostRaw(fd, body, /*mixedCase=*/false, /*splitPacket=*/true);
    net::Close(fd);

    Json doc = ParseBody(response);
    BS_CHECK(doc.isObject());
    BS_CHECK(doc.contains("result"));
    server.Stop();
}

// MCP success replies must carry the full JSON-RPC 2.0 envelope.
BS_TEST_CASE(mcp_success_has_jsonrpc_envelope) {
    BanalContext ctx;
    CommandRegistry registry;
    RegisterDefaultCommands(registry);
    McpServer mcp(ctx, registry);

    const std::string raw = mcp.ProcessFrame(
        R"({"jsonrpc":"2.0","id":7,"method":"initialize","params":{}})");
    Json doc = Json::parse(raw);
    BS_CHECK(doc.contains("jsonrpc"));
    BS_CHECK(doc["jsonrpc"].asString() == "2.0");
    BS_CHECK(doc.contains("id"));
    BS_CHECK(doc.contains("result"));
    BS_CHECK(doc["result"].contains("protocolVersion"));

    const std::string tools = mcp.ProcessFrame(
        R"({"jsonrpc":"2.0","id":8,"method":"tools/list"})");
    Json list = Json::parse(tools);
    BS_CHECK(list.contains("result"));
    BS_CHECK(list["result"].contains("tools"));
}

// A tools/call for a nonexistent entity must return an error result, not
// terminate the process (the lookup throws inside Command::Invoke).
BS_TEST_CASE(mcp_missing_entity_returns_error_not_crash) {
    BanalContext ctx;
    CommandRegistry registry;
    RegisterDefaultCommands(registry);
    McpServer mcp(ctx, registry);

    const std::string raw = mcp.ProcessFrame(
        R"({"jsonrpc":"2.0","id":9,"method":"tools/call",
            "params":{"name":"entity.get","arguments":{"id":999999}}})");
    Json doc = Json::parse(raw);
    BS_CHECK(doc.contains("result"));
    BS_CHECK(doc["result"].contains("isError"));
    BS_CHECK(doc["result"]["isError"].asBool() == true);
}

// The same lookup over the JSON-RPC framing: a structured error, no crash.
BS_TEST_CASE(rpc_missing_entity_returns_error) {
    BanalContext ctx;
    RpcServer server(ctx);
    Json doc = CallServer(server,
        R"({"jsonrpc":"2.0","method":"entity.get","params":{"id":999999},"id":10})");
    BS_CHECK(doc.contains("error"));
    BS_CHECK(!doc.contains("result"));
}
