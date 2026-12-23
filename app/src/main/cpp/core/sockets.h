// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// BSD sockets on POSIX systems and on Windows (Winsock): the few calls that
// differ, so the network code (the PC's network card, Econet over AUN, the
// modem) is written once. A socket is kept in an int on both.
#pragma once
#include <cstddef>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <sys/types.h>

namespace sock {
// Winsock must be started once before the first socket.
inline void init() {
    static bool done = [] { WSADATA w; return WSAStartup(MAKEWORD(2, 2), &w) == 0; }();
    (void)done;
}
inline int open(int family, int type, int protocol) {
    init();
    SOCKET s = ::socket(family, type, protocol);
    return s == INVALID_SOCKET ? -1 : int(s);
}
inline void close(int fd) { if (fd >= 0) ::closesocket(SOCKET(fd)); }
inline void nonBlocking(int fd) { u_long one = 1; ::ioctlsocket(SOCKET(fd), FIONBIO, &one); }
// The last call would have blocked (try again later) / a connect is under way.
inline bool wouldBlock() { return WSAGetLastError() == WSAEWOULDBLOCK; }
inline bool connecting() { int e = WSAGetLastError(); return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS; }
inline int poll(pollfd* p, unsigned long n, int ms) { return ::WSAPoll(p, n, ms); }
inline int setOpt(int fd, int level, int name, int value) {
    return ::setsockopt(SOCKET(fd), level, name, reinterpret_cast<const char*>(&value), sizeof value);
}
inline int getOpt(int fd, int level, int name, int& value) {
    int len = sizeof value;
    return ::getsockopt(SOCKET(fd), level, name, reinterpret_cast<char*>(&value), &len);
}
inline long send(int fd, const void* p, size_t n) { return ::send(SOCKET(fd), static_cast<const char*>(p), int(n), 0); }
inline long recv(int fd, void* p, size_t n) { return ::recv(SOCKET(fd), static_cast<char*>(p), int(n), 0); }
inline long sendTo(int fd, const void* p, size_t n, const sockaddr* a, int al) {
    return ::sendto(SOCKET(fd), static_cast<const char*>(p), int(n), 0, a, al);
}
inline long recvFrom(int fd, void* p, size_t n, sockaddr* a, socklen_t* al) {
    return ::recvfrom(SOCKET(fd), static_cast<char*>(p), int(n), 0, a, al);
}
inline int bind(int fd, const sockaddr* a, int al) { return ::bind(SOCKET(fd), a, al); }
inline int listen(int fd, int n) { return ::listen(SOCKET(fd), n); }
inline int connect(int fd, const sockaddr* a, int al) { return ::connect(SOCKET(fd), a, al); }
inline int accept(int fd) { SOCKET s = ::accept(SOCKET(fd), nullptr, nullptr); return s == INVALID_SOCKET ? -1 : int(s); }
inline void shutdownWrite(int fd) { ::shutdown(SOCKET(fd), SD_SEND); }
}  // namespace sock

#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

namespace sock {
inline void init() {}
inline int open(int family, int type, int protocol) {
    int fd = ::socket(family, type, protocol);
#ifdef SO_NOSIGPIPE
    if (fd >= 0) { int one = 1; ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one); }
#endif
    return fd;
}
inline void close(int fd) { if (fd >= 0) ::close(fd); }
#ifdef __vita__
inline void nonBlocking(int fd) { int one = 1; ::setsockopt(fd, SOL_SOCKET, SO_NONBLOCK, &one, sizeof one); }
#else
inline void nonBlocking(int fd) { int f = ::fcntl(fd, F_GETFL, 0); ::fcntl(fd, F_SETFL, f | O_NONBLOCK); }
#endif
inline bool wouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK; }
inline bool connecting() { return errno == EINPROGRESS; }
inline int poll(pollfd* p, unsigned long n, int ms) { return ::poll(p, nfds_t(n), ms); }
inline int setOpt(int fd, int level, int name, int value) { return ::setsockopt(fd, level, name, &value, sizeof value); }
inline int getOpt(int fd, int level, int name, int& value) { socklen_t len = sizeof value; return ::getsockopt(fd, level, name, &value, &len); }
inline long send(int fd, const void* p, size_t n) { return long(::send(fd, p, n, MSG_NOSIGNAL)); }
inline long recv(int fd, void* p, size_t n) { return long(::recv(fd, p, n, 0)); }
inline long sendTo(int fd, const void* p, size_t n, const sockaddr* a, socklen_t al) { return long(::sendto(fd, p, n, MSG_NOSIGNAL, a, al)); }
inline long recvFrom(int fd, void* p, size_t n, sockaddr* a, socklen_t* al) { return long(::recvfrom(fd, p, n, 0, a, al)); }
inline int bind(int fd, const sockaddr* a, socklen_t al) { return ::bind(fd, a, al); }
inline int listen(int fd, int n) { return ::listen(fd, n); }
inline int connect(int fd, const sockaddr* a, socklen_t al) { return ::connect(fd, a, al); }
inline int accept(int fd) { return ::accept(fd, nullptr, nullptr); }
inline void shutdownWrite(int fd) { ::shutdown(fd, SHUT_WR); }
}  // namespace sock
#endif
