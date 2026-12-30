#include <banal/rpc/HttpServer.hpp>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <string>

namespace banal::rpc {

namespace {

// Read exactly `count` bytes into `buf`, retrying on short reads/EINTR.
// Returns false on EOF or error before `count` bytes arrive.
bool ReadExact(int fd, char* buf, size_t count) {
    size_t total = 0;
    while (total < count) {
        ssize_t n = read(fd, buf + total, count - total);
        if (n == 0) {
            return false;
        }
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        total += static_cast<size_t>(n);
    }
    return true;
}

// Read the request up to and including the body. Fills `outRequest`.
bool ReadRequest(int fd, std::string& outRequest) {
    std::string buffer;
    char chunk[2048];
    // Accumulate headers until we find the blank line, tracking Content-Length.
    size_t contentLength = 0;
    bool headersComplete = false;
    while (!headersComplete) {
        ssize_t n = read(fd, chunk, sizeof(chunk));
        if (n <= 0) {
            return false;
        }
        buffer.append(chunk, static_cast<size_t>(n));
        // Headers end at "\r\n\r\n".
        const std::string::size_type headerEnd = buffer.find("\r\n\r\n");
        if (headerEnd == std::string::npos) {
            if (buffer.size() > 65536) {
                return false; // absurdly large headers
            }
            continue;
        }
        // Parse Content-Length from the header block.
        std::string headerBlock = buffer.substr(0, headerEnd);
        size_t pos = 0;
        while ((pos = headerBlock.find("content-length:", pos)) != std::string::npos) {
            pos += strlen("content-length:");
            while (pos < headerBlock.size() && headerBlock[pos] == ' ') {
                ++pos;
            }
            size_t end = headerBlock.find_first_of("\r\n", pos);
            contentLength =
                static_cast<size_t>(strtoull(headerBlock.substr(pos, end - pos).c_str(), nullptr, 10));
            break;
        }
        size_t bodyStart = headerEnd + 4;
        size_t haveBody = buffer.size() - bodyStart;
        if (haveBody >= contentLength) {
            outRequest = buffer;
            headersComplete = true;
            return true;
        }
        // Read the remaining body bytes.
        size_t need = contentLength - haveBody;
        std::string extraBody;
        extraBody.resize(need);
        if (!ReadExact(fd, &extraBody[0], need)) {
            return false;
        }
        buffer.append(extraBody);
        outRequest = buffer;
        headersComplete = true;
        return true;
    }
    return true;
}

// Build an HTTP/1.1 response with the given status and body.
std::string BuildResponse(int status, const std::string& body) {
    const char* reason = status == 200 ? "OK" : "Bad Request";
    std::string out = "HTTP/1.1 " + std::to_string(status) + " " + reason + "\r\n";
    out += "Content-Type: application/json\r\n";
    out += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    out += "Connection: close\r\n";
    out += "\r\n";
    out += body;
    return out;
}

} // namespace

HttpServer::~HttpServer() {
    Stop();
}

bool HttpServer::Start(const std::string& host, int port, Handler handler, int* outPort) {
    m_handler = std::move(handler);
    m_host = host;

    m_listenFd = socket(AF_INET, SOCK_STREAM, 0);
    if (m_listenFd < 0) {
        return false;
    }
    int opt = 1;
    setsockopt(m_listenFd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if (host == "0.0.0.0" || host.empty()) {
        addr.sin_addr.s_addr = INADDR_ANY;
    } else if (inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
        addr.sin_addr.s_addr = INADDR_LOOPBACK;
    }

    if (bind(m_listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        close(m_listenFd);
        m_listenFd = -1;
        return false;
    }
    if (listen(m_listenFd, 16) < 0) {
        close(m_listenFd);
        m_listenFd = -1;
        return false;
    }

    socklen_t len = sizeof(addr);
    if (getsockname(m_listenFd, reinterpret_cast<sockaddr*>(&addr), &len) == 0 && outPort) {
        *outPort = ntohs(addr.sin_port);
    }
    m_port = outPort ? *outPort : port;
    m_running.store(true);
    m_acceptThread = std::thread([this] { AcceptLoop(); });
    return true;
}

void HttpServer::Stop() {
    if (m_running.exchange(false)) {
        if (m_listenFd >= 0) {
            close(m_listenFd);
            m_listenFd = -1;
        }
        if (m_acceptThread.joinable()) {
            m_acceptThread.join();
        }
    }
}

void HttpServer::AcceptLoop() {
    while (m_running.load()) {
        int clientFd = accept(m_listenFd, nullptr, nullptr);
        if (clientFd < 0) {
            if (!m_running.load()) {
                break;
            }
            if (errno == EINTR) {
                continue;
            }
            continue;
        }
        std::string request;
        if (ReadRequest(clientFd, request)) {
            // Extract the Authorization header value for token auth.
            std::string authHeader;
            std::string::size_type headerEnd = request.find("\r\n\r\n");
            if (headerEnd != std::string::npos) {
                std::string headers = request.substr(0, headerEnd);
                std::string::size_type pos = 0;
                while ((pos = headers.find("authorization:", pos)) != std::string::npos) {
                    pos += strlen("authorization:");
                    while (pos < headers.size() && headers[pos] == ' ') {
                        ++pos;
                    }
                    std::string::size_type end = headers.find_first_of("\r\n", pos);
                    authHeader = headers.substr(pos, end - pos);
                    break;
                }
            }
            std::string responseBody;
            int status = 200;
            try {
                m_handler(request, authHeader, responseBody, status);
            } catch (const std::exception& e) {
                responseBody = std::string("{\"error\":\"") + e.what() + "\"}";
                status = 500;
            }
            std::string response = BuildResponse(status, responseBody);
            size_t written = 0;
            while (written < response.size()) {
                ssize_t n = write(clientFd, response.data() + written, response.size() - written);
                if (n <= 0) {
                    break;
                }
                written += static_cast<size_t>(n);
            }
        }
        close(clientFd);
    }
}

} // namespace banal::rpc
