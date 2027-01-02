#include <banal/rpc/HttpServer.hpp>

#include "SocketCompat.hpp"

#include <cctype>
#include <cstring>
#include <string>

namespace banal::rpc {

namespace {

// Read exactly `count` bytes into `buf`, retrying on short reads/EINTR.
// Returns false on EOF or error before `count` bytes arrive.
bool ReadExact(net::Socket fd, char* buf, size_t count) {
    size_t total = 0;
    while (total < count) {
        const long n = net::Recv(fd, buf + total, count - total);
        if (n == 0) {
            return false;
        }
        if (n < 0) {
            if (net::IsInterrupted(net::LastError())) {
                continue;
            }
            return false;
        }
        total += static_cast<size_t>(n);
    }
    return true;
}

// Case-insensitive HTTP header lookup (RFC 7230: field names are
// case-insensitive). Finds `lowerName` (already lowercase) as a whole field
// name at line start and returns its trimmed value.
bool FindHeader(const std::string& headers, const char* lowerName, std::string& value) {
    const size_t nameLen = strlen(lowerName);
    size_t lineStart = 0;
    while (lineStart < headers.size()) {
        size_t lineEnd = headers.find('\n', lineStart);
        if (lineEnd == std::string::npos) lineEnd = headers.size();
        // Field name runs up to ':'; compare case-insensitively.
        size_t colon = headers.find(':', lineStart);
        if (colon != std::string::npos && colon < lineEnd && colon - lineStart == nameLen) {
            bool match = true;
            for (size_t i = 0; i < nameLen && match; ++i) {
                match = tolower(static_cast<unsigned char>(headers[lineStart + i])) == lowerName[i];
            }
            if (match) {
                size_t v = colon + 1;
                while (v < lineEnd && (headers[v] == ' ' || headers[v] == '\t')) ++v;
                size_t vend = lineEnd;
                while (vend > v && (headers[vend - 1] == ' ' || headers[vend - 1] == '\t')) --vend;
                if (vend > v && headers[vend - 1] == '\r') --vend;
                value = headers.substr(v, vend - v);
                return true;
            }
        }
        lineStart = lineEnd + 1;
    }
    return false;
}

// Read the request up to and including the body. Fills `outRequest`.
bool ReadRequest(net::Socket fd, std::string& outRequest) {
    std::string buffer;
    char chunk[2048];
    // Accumulate headers until we find the blank line, tracking Content-Length.
    size_t contentLength = 0;
    bool headersComplete = false;
    while (!headersComplete) {
        const long n = net::Recv(fd, chunk, sizeof(chunk));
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
        // Parse Content-Length from the header block (case-insensitive).
        std::string headerBlock = buffer.substr(0, headerEnd);
        std::string lengthValue;
        if (FindHeader(headerBlock, "content-length", lengthValue)) {
            contentLength = static_cast<size_t>(strtoull(lengthValue.c_str(), nullptr, 10));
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

    if (!net::Startup()) {
        return false;
    }
    net::Socket listenFd = socket(AF_INET, SOCK_STREAM, 0);
    if (!net::Valid(listenFd)) {
        return false;
    }
    const int opt = 1;
    net::SetOption(listenFd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if (host == "0.0.0.0" || host.empty()) {
        addr.sin_addr.s_addr = INADDR_ANY;
    } else if (inet_pton(AF_INET, host.c_str(), &addr.sin_addr) != 1) {
        addr.sin_addr.s_addr = INADDR_LOOPBACK;
    }

    if (bind(listenFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        net::Close(listenFd);
        return false;
    }
    if (listen(listenFd, 16) < 0) {
        net::Close(listenFd);
        return false;
    }
    m_listenFd = static_cast<std::intptr_t>(listenFd);

    socklen_t len = sizeof(addr);
    if (getsockname(listenFd, reinterpret_cast<sockaddr*>(&addr), &len) == 0 && outPort) {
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
            // Closing a socket does not wake a thread blocked in accept() on
            // it; without the shutdown() the join below can hang forever if
            // the accept thread already entered accept().
            const net::Socket listenFd = static_cast<net::Socket>(m_listenFd);
            net::Shutdown(listenFd);
            net::Close(listenFd);
            m_listenFd = -1;
        }
        if (m_acceptThread.joinable()) {
            m_acceptThread.join();
        }
    }
}

void HttpServer::AcceptLoop() {
    while (m_running.load()) {
        const net::Socket clientFd =
            accept(static_cast<net::Socket>(m_listenFd), nullptr, nullptr);
        if (!net::Valid(clientFd)) {
            if (!m_running.load()) {
                break;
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
                FindHeader(headers, "authorization", authHeader);
            }
            std::string responseBody;
            int status = 200;
            // Hand the handler the body only; the raw request line/headers are
            // not JSON and must not reach the JSON-RPC parser.
            std::string body = headerEnd != std::string::npos
                                   ? request.substr(headerEnd + 4)
                                   : request;
            try {
                m_handler(body, authHeader, responseBody, status);
            } catch (const std::exception& e) {
                responseBody = std::string("{\"error\":\"") + e.what() + "\"}";
                status = 500;
            }
            std::string response = BuildResponse(status, responseBody);
            size_t written = 0;
            while (written < response.size()) {
                const long n =
                    net::Send(clientFd, response.data() + written, response.size() - written);
                if (n <= 0) {
                    break;
                }
                written += static_cast<size_t>(n);
            }
        }
        net::Close(clientFd);
    }
}

} // namespace banal::rpc
