#pragma once
// banal/rpc/Client.hpp — a tiny JSON-RPC 2.0 HTTP client (spec 11), used by the
// banalctl CLI. Dependency-free (POSIX sockets), synchronous.
#include <banal/core/Json.hpp>

#include <string>

namespace banal::rpc {

class RpcClient {
public:
    RpcClient(std::string host, int port, std::string token = "");

    // Send one request and return the parsed result payload (the `result`
    // object). Throws std::runtime_error on transport failure or a JSON-RPC
    // error object.
    banal::Json Call(const std::string& method, const banal::Json& params);

    // Send a batch of requests; returns the array of result payloads in order.
    std::vector<banal::Json> CallBatch(const std::vector<std::pair<std::string, banal::Json>>& requests);

    bool Connected() const { return m_connected; }
    const std::string& Host() const { return m_host; }
    int Port() const { return m_port; }

private:
    std::string Post(const std::string& body);

    std::string m_host;
    int m_port;
    std::string m_token;
    bool m_connected = false;
};

} // namespace banal::rpc
