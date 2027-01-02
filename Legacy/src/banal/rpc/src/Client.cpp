#include <banal/rpc/Client.hpp>

#include "SocketCompat.hpp"

#include <cctype>
#include <cstring>
#include <sstream>

namespace banal::rpc {

RpcClient::RpcClient(std::string host, int port, std::string token)
    : m_host(std::move(host)), m_port(port), m_token(std::move(token)) {}

namespace {

net::Socket Connect(const std::string& host, int port) {
    if (!net::Startup()) {
        return net::kInvalid;
    }
    const net::Socket fd = socket(AF_INET, SOCK_STREAM, 0);
    if (!net::Valid(fd)) {
        return net::kInvalid;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if (inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    }
    if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        net::Close(fd);
        return net::kInvalid;
    }
    return fd;
}

bool SendRecv(net::Socket fd, const std::string& request, std::string& response) {
    size_t sent = 0;
    while (sent < request.size()) {
        const long n = net::Send(fd, request.data() + sent, request.size() - sent);
        if (n <= 0) {
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    // Read the full response (headers + body). Headers end at "\r\n\r\n".
    char buf[2048];
    std::string raw;
    size_t headerEnd = std::string::npos;
    for (;;) {
        const long n = net::Recv(fd, buf, sizeof(buf));
        if (n <= 0) {
            break;
        }
        raw.append(buf, static_cast<size_t>(n));
        if (headerEnd == std::string::npos) {
            headerEnd = raw.find("\r\n\r\n");
            if (headerEnd != std::string::npos) {
                break; // body follows; read it
            }
        }
    }
    if (headerEnd == std::string::npos) {
        return false;
    }
    // Parse Content-Length from the headers (case-insensitive: the server
    // sends "Content-Length", RFC 7230 says field names are case-insensitive).
    std::string headers = raw.substr(0, headerEnd);
    size_t contentLength = 0;
    {
        const char* lowerName = "content-length";
        const size_t nameLen = strlen(lowerName);
        size_t lineStart = 0;
        while (lineStart < headers.size()) {
            size_t lineEnd = headers.find('\n', lineStart);
            if (lineEnd == std::string::npos) lineEnd = headers.size();
            size_t colon = headers.find(':', lineStart);
            if (colon != std::string::npos && colon < lineEnd && colon - lineStart == nameLen) {
                bool match = true;
                for (size_t i = 0; i < nameLen && match; ++i) {
                    match = tolower(static_cast<unsigned char>(headers[lineStart + i])) == lowerName[i];
                }
                if (match) {
                    size_t v = colon + 1;
                    while (v < lineEnd && (headers[v] == ' ' || headers[v] == '\t')) ++v;
                    contentLength = static_cast<size_t>(
                        strtoull(headers.substr(v, lineEnd - v).c_str(), nullptr, 10));
                    break;
                }
            }
            lineStart = lineEnd + 1;
        }
    }
    size_t bodyStart = headerEnd + 4;
    size_t have = raw.size() - bodyStart;
    while (have < contentLength) {
        const long n = net::Recv(fd, buf, sizeof(buf));
        if (n <= 0) {
            break;
        }
        raw.append(buf, static_cast<size_t>(n));
        have += static_cast<size_t>(n);
    }
    response = raw.substr(bodyStart);
    return true;
}

} // namespace

std::string RpcClient::Post(const std::string& body) {
    const net::Socket fd = Connect(m_host, m_port);
    if (!net::Valid(fd)) {
        m_connected = false;
        throw std::runtime_error("cannot connect to " + m_host + ":" +
                                 std::to_string(m_port));
    }
    std::ostringstream req;
    req << "POST / HTTP/1.1\r\n";
    req << "Host: " << m_host << ":" << m_port << "\r\n";
    req << "Content-Type: application/json\r\n";
    req << "Content-Length: " << body.size() << "\r\n";
    if (!m_token.empty()) {
        req << "Authorization: Bearer " << m_token << "\r\n";
    }
    req << "Connection: close\r\n\r\n";
    req << body;
    std::string response;
    bool ok = SendRecv(fd, req.str(), response);
    net::Close(fd);
    m_connected = ok;
    if (!ok) {
        throw std::runtime_error("transport error talking to " + m_host + ":" +
                                 std::to_string(m_port));
    }
    return response;
}

banal::Json RpcClient::Call(const std::string& method, const banal::Json& params) {
    banal::Json request;
    request.set("jsonrpc", banal::Json(std::string("2.0")));
    request.set("method", banal::Json(method));
    request.set("params", params);
    request.set("id", banal::Json(static_cast<i64>(1)));
    std::string response = Post(request.dump());

    banal::Json doc;
    try {
        doc = banal::Json::parse(response);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("bad JSON-RPC response: ") + e.what());
    }
    if (doc.isObject() && doc.contains("error") && doc["error"].isObject()) {
        const std::string message =
            doc["error"].contains("message") ? doc["error"]["message"].asString() : "error";
        throw std::runtime_error("JSON-RPC error: " + message);
    }
    if (!doc.isObject() || !doc.contains("result")) {
        throw std::runtime_error("JSON-RPC response missing result");
    }
    return doc["result"];
}

std::vector<banal::Json> RpcClient::CallBatch(
    const std::vector<std::pair<std::string, banal::Json>>& requests) {
    banal::Json batch = banal::Json(std::vector<banal::Json>{});
    std::vector<banal::Json> results;
    int id = 0;
    for (const auto& [method, params] : requests) {
        banal::Json r;
        r.set("jsonrpc", banal::Json(std::string("2.0")));
        r.set("method", banal::Json(method));
        r.set("params", params);
        r.set("id", banal::Json(static_cast<i64>(id++)));
        batch.push_back(r);
        results.push_back(banal::Json());
    }
    std::string response = Post(batch.dump());
    banal::Json doc;
    try {
        doc = banal::Json::parse(response);
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("bad JSON-RPC response: ") + e.what());
    }
    if (doc.isArray()) {
        for (size_t i = 0; i < doc.asArray().size() && i < results.size(); ++i) {
            const banal::Json& item = doc.asArray()[i];
            if (item.contains("result") && !item.contains("error")) {
                results[i] = item["result"];
            }
        }
    }
    return results;
}

} // namespace banal::rpc
