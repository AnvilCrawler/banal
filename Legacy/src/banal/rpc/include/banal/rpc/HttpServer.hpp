#pragma once
// banal/rpc/HttpServer.hpp — a minimal, dependency-free HTTP/1.1 server for the
// localhost JSON-RPC endpoint (spec 11).
//
// This is intentionally small: it binds to a loopback address, accepts POST
// requests with a Content-Length body, invokes the handler with the raw body,
// and writes back a JSON response with Content-Length. It closes each connection
// after one response (Connection: close), which is all a JSON-RPC client needs
// and keeps the implementation free of keep-alive/chunked complexity. It uses
// only POSIX sockets, so it builds and runs in an unprivileged headless
// container.
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace banal::rpc {

class HttpServer {
public:
    // handler(requestBody, authHeader, outResponseBody, outHttpStatus)
    // authHeader is the raw value of the Authorization header (may be empty).
    using Handler = std::function<void(const std::string& body, const std::string& authHeader,
                                       std::string& outBody, int& outStatus)>;

    HttpServer() = default;
    ~HttpServer();

    HttpServer(const HttpServer&) = delete;
    HttpServer& operator=(const HttpServer&) = delete;

    // Bind to host:port and start accepting in a background thread. Returns true
    // on success (socket bound and listening); `outPort` receives the actual
    // bound port (useful when port 0 is requested for an ephemeral port).
    bool Start(const std::string& host, int port, Handler handler, int* outPort = nullptr);
    void Stop();
    bool IsRunning() const { return m_running.load(); }
    int Port() const { return m_port; }

private:
    void AcceptLoop();

    // A socket descriptor, stored wide so this header needs no Winsock.
    std::intptr_t m_listenFd = -1;
    int m_port = 0;
    std::string m_host;
    Handler m_handler;
    std::atomic<bool> m_running{false};
    std::thread m_acceptThread;
};

} // namespace banal::rpc
