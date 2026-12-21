// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <limits>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace pipelang::sockets {

#ifdef _WIN32
class Winsock {
public:
    Winsock()
    {
        WSADATA data{};
        error = WSAStartup(MAKEWORD(2, 2), &data);
    }
    ~Winsock()
    {
        if (!error)
            WSACleanup();
    }
    int error = 0;
};

/// Map platform socket errors to the transport error vocabulary.
inline int normalize(int error)
{
    switch (error) {
    case WSAEINTR: return EINTR;
    case WSAEWOULDBLOCK: return EWOULDBLOCK;
    case WSAEINPROGRESS: return EINPROGRESS;
    case WSAECONNREFUSED: return ECONNREFUSED;
    case WSAECONNRESET: return ECONNRESET;
    case WSAECONNABORTED: return ECONNABORTED;
    case WSAETIMEDOUT: return ETIMEDOUT;
    default: return error;
    }
}

/// Report the current socket failure to the transport caller.
inline int failed()
{
    errno = normalize(WSAGetLastError());
    return -1;
}

/// Set nonblocking mode before exposing the socket to the transport.
inline int configure(SOCKET socket)
{
    if (socket == INVALID_SOCKET)
        return failed();
    // The v1 TLS handoff carries a signed 32-bit descriptor. Never truncate.
    if (socket > static_cast<SOCKET>(std::numeric_limits<std::int32_t>::max())) {
        closesocket(socket);
        errno = EOVERFLOW;
        return -1;
    }
    u_long enabled = 1;
    if (ioctlsocket(socket, FIONBIO, &enabled) != 0) {
        const int error = normalize(WSAGetLastError());
        closesocket(socket);
        errno = error;
        return -1;
    }
    return static_cast<int>(socket);
}

/// Create a TCP stream socket and release it if configuration fails.
inline int openStream()
{
    static Winsock runtime;
    if (runtime.error) {
        errno = runtime.error;
        return -1;
    }

    return configure(WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0,
                                WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT));
}

/// Accept a connection and configure the new stream for nonblocking I/O.
inline int acceptStream(int fd, sockaddr* address, socklen_t* size)
{
    const auto socket = ::accept(fd, address, size);
    if (socket == INVALID_SOCKET)
        return failed();
    if (!SetHandleInformation(reinterpret_cast<HANDLE>(socket), HANDLE_FLAG_INHERIT, 0)) {
        closesocket(socket);
        errno = EIO;
        return -1;
    }

    return configure(socket);
}

/// Release the native socket associated with this descriptor.
inline int closeStream(int fd)
{
    return closesocket(fd) == 0 ? 0 : failed();
}

/// Wait for the requested socket events within the timeout.
inline int wait(int fd, short events, int timeout)
{
    WSAPOLLFD descriptor{static_cast<SOCKET>(fd), events, 0};
    const int ready = WSAPoll(&descriptor, 1, timeout);
    return ready == SOCKET_ERROR ? failed() : ready;
}

/// Read up to the supplied capacity and preserve short reads.
inline int receive(int fd, void* bytes, std::size_t count, int flags)
{
    const auto size = std::min<std::size_t>(count, std::numeric_limits<int>::max());
    const int result = ::recv(fd, static_cast<char*>(bytes), static_cast<int>(size), flags);
    return result == SOCKET_ERROR ? failed() : result;
}

/// Send one buffer and return the number of bytes accepted.
inline int send(int fd, const void* bytes, std::size_t count)
{
    const auto size = std::min<std::size_t>(count, std::numeric_limits<int>::max());
    const int result = ::send(fd, static_cast<const char*>(bytes), static_cast<int>(size), 0);
    return result == SOCKET_ERROR ? failed() : result;
}

/// Read the last socket error before another system call changes it.
inline int lastError()
{
    return normalize(WSAGetLastError());
}

#else

#ifdef __APPLE__
/// Set nonblocking mode before exposing the socket to the transport.
inline int configure(int fd)
{
    if (fd < 0)
        return -1;
    const int enabled = 1;
    const int flags = fcntl(fd, F_GETFL);
    if (flags < 0 || fcntl(fd, F_SETFD, FD_CLOEXEC) < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0 ||
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) < 0) {
        const int error = errno;
        ::close(fd);
        errno = error;
        return -1;
    }
    return fd;
}
#endif

/// Create a TCP stream socket and release it if configuration fails.
inline int openStream()
{
#ifdef __APPLE__
    return configure(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
#else
    return ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_TCP);
#endif
}

/// Accept a connection and configure the new stream for nonblocking I/O.
inline int acceptStream(int fd, sockaddr* address, socklen_t* size)
{
#ifdef __APPLE__
    return configure(::accept(fd, address, size));
#else
    return ::accept4(fd, address, size, SOCK_NONBLOCK | SOCK_CLOEXEC);
#endif
}

/// Release the native socket associated with this descriptor.
inline int closeStream(int fd)
{
    return ::close(fd);
}
/// Read the last socket error before another system call changes it.
inline int lastError()
{
    return errno;
}
/// Map platform socket errors to the transport error vocabulary.
inline int normalize(int error)
{
    return error;
}

/// Wait for the requested socket events within the timeout.
inline int wait(int fd, short events, int timeout)
{
    pollfd descriptor{fd, events, 0};
    return ::poll(&descriptor, 1, timeout);
}

/// Read up to the supplied capacity and preserve short reads.
inline auto receive(int fd, void* bytes, std::size_t count, int flags)
{
    return ::recv(fd, bytes, count, flags);
}

/// Send one buffer and return the number of bytes accepted.
inline auto send(int fd, const void* bytes, std::size_t count)
{
#ifdef __APPLE__
    return ::send(fd, bytes, count, 0);
#else
    return ::send(fd, bytes, count, MSG_NOSIGNAL);
#endif
}
#endif

}
