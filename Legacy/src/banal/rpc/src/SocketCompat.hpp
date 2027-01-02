#pragma once
// banal/rpc/src/SocketCompat.hpp — one thin socket layer for the HTTP server
// and the RPC client, so the same sources build on POSIX and Windows (Winsock).
#include <cstddef>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

// Windows headers define these as macros; they collide with ordinary
// identifiers used across the project.
#undef ERROR
#undef DELETE
#undef GetObject
#undef CreateWindow
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <poll.h>
#include <cerrno>
#endif

namespace banal::rpc {
namespace net {

#if defined(_WIN32)
using Socket = SOCKET;
inline constexpr Socket kInvalid = INVALID_SOCKET;
#else
using Socket = int;
inline constexpr Socket kInvalid = -1;
#endif

inline bool Valid(Socket s) { return s != kInvalid; }

inline void Close(Socket s) {
    if (!Valid(s)) {
        return;
    }
#if defined(_WIN32)
    closesocket(s);
#else
    close(s);
#endif
}

// Both directions, so a peer blocked in read()/accept() wakes up.
inline void Shutdown(Socket s) {
    if (!Valid(s)) {
        return;
    }
#if defined(_WIN32)
    shutdown(s, SD_BOTH);
#else
    shutdown(s, SHUT_RDWR);
#endif
}

// True when the socket is readable within `milliseconds` (< 0 waits).
inline bool WaitReadable(Socket s, int milliseconds) {
#if defined(_WIN32)
    WSAPOLLFD pfd{};
    pfd.fd = s;
    pfd.events = POLLIN;
    return WSAPoll(&pfd, 1, milliseconds) > 0;
#else
    pollfd pfd{};
    pfd.fd = s;
    pfd.events = POLLIN;
    return ::poll(&pfd, 1, milliseconds) > 0;
#endif
}

// WSAStartup exactly once (function-local static, thread-safe, runs before the
// first socket()); always true on POSIX.
inline bool Startup() {
#if defined(_WIN32)
    static const bool ok = [] {
        WSADATA data{};
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return ok;
#else
    return true;
#endif
}

// ssize_t does not exist in MSVC; long is the common return width here.
inline long Recv(Socket s, char* buf, size_t count) {
#if defined(_WIN32)
    return static_cast<long>(recv(s, buf, static_cast<int>(count), 0));
#else
    return static_cast<long>(::recv(s, buf, count, 0));
#endif
}

inline long Send(Socket s, const char* data, size_t count) {
#if defined(_WIN32)
    return static_cast<long>(send(s, data, static_cast<int>(count), 0));
#else
#ifdef MSG_NOSIGNAL
    return static_cast<long>(::send(s, data, count, MSG_NOSIGNAL));
#else
    return static_cast<long>(::send(s, data, count, 0));
#endif
#endif
}

inline int SetOption(Socket s, int level, int name, const void* value, socklen_t size) {
    return setsockopt(s, level, name, reinterpret_cast<const char*>(value), size);
}

// option is SO_RCVTIMEO / SO_SNDTIMEO; Windows wants a DWORD, POSIX a timeval.
inline void SetTimeout(Socket s, int option, int milliseconds) {
#if defined(_WIN32)
    const DWORD ms = static_cast<DWORD>(milliseconds);
    setsockopt(s, SOL_SOCKET, option, reinterpret_cast<const char*>(&ms), sizeof(ms));
#else
    timeval tv{};
    tv.tv_sec = milliseconds / 1000;
    tv.tv_usec = static_cast<long>((milliseconds % 1000) * 1000L);
    setsockopt(s, SOL_SOCKET, option, &tv, sizeof(tv));
#endif
}

// Last error of a failed call, in the platform's own numbering.
inline int LastError() {
#if defined(_WIN32)
    return WSAGetLastError();
#else
    return errno;
#endif
}

inline bool IsInterrupted(int code) {
#if defined(_WIN32)
    return code == WSAEINTR;
#else
    return code == EINTR;
#endif
}

} // namespace net
} // namespace banal::rpc
