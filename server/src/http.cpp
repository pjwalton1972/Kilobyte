// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "http.h"
#include "../../app/src/main/cpp/core/sockets.h"
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>

static constexpr size_t MAX_BODY = 64u << 20;

std::string urlDecode(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '+') out += ' ';
        else if (s[i] == '%' && i + 2 < s.size()) { out += char(strtol(s.substr(i + 1, 2).c_str(), nullptr, 16)); i += 2; }
        else out += s[i];
    }
    return out;
}

std::string HttpRequest::param(const std::string& n) const {
    size_t p = 0;
    while (p < query.size()) {
        size_t e = query.find('&', p);
        if (e == std::string::npos) e = query.size();
        std::string kv = query.substr(p, e - p);
        size_t eq = kv.find('=');
        if (urlDecode(kv.substr(0, eq)) == n) return eq == std::string::npos ? "" : urlDecode(kv.substr(eq + 1));
        p = e + 1;
    }
    return "";
}

std::string HttpRequest::cookie(const std::string& n) const {
    std::string c = header("cookie");
    size_t p = 0;
    while (p < c.size()) {
        while (p < c.size() && c[p] == ' ') p++;
        size_t e = c.find(';', p);
        if (e == std::string::npos) e = c.size();
        std::string kv = c.substr(p, e - p);
        size_t eq = kv.find('=');
        if (eq != std::string::npos && kv.substr(0, eq) == n) return kv.substr(eq + 1);
        p = e + 1;
    }
    return "";
}

bool HttpServer::start(int port, Handler h, std::string& err) {
    handler = std::move(h);
    int fd = sock::open(AF_INET6, SOCK_STREAM, 0);
    bool v6 = fd >= 0;
    if (!v6) fd = sock::open(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { err = strerror(errno); return false; }
#ifndef _WIN32
    sock::setOpt(fd, SOL_SOCKET, SO_REUSEADDR, 1);       // (on Windows this would let a second server share the port)
#endif
    int rc;
    if (v6) {
        sock::setOpt(fd, IPPROTO_IPV6, IPV6_V6ONLY, 0);    // IPv4 too
        sockaddr_in6 a{};
        a.sin6_family = AF_INET6; a.sin6_port = htons(uint16_t(port)); a.sin6_addr = in6addr_any;
        rc = sock::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a);
    } else {
        sockaddr_in a{};
        a.sin_family = AF_INET; a.sin_port = htons(uint16_t(port)); a.sin_addr.s_addr = htonl(INADDR_ANY);
        rc = sock::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a);
    }
    if (rc != 0 || sock::listen(fd, 16) != 0) {
        err = "port " + std::to_string(port) + " is in use";
#ifndef _WIN32
        if (errno != EADDRINUSE) err = "port " + std::to_string(port) + ": " + strerror(errno);
#endif
        sock::close(fd);
        return false;
    }
    listenFd = fd;
    quit = false;
    th = std::thread([this] {
        while (!quit) {
            pollfd p = {listenFd, POLLIN, 0};
            if (sock::poll(&p, 1, 250) <= 0) continue;
            sockaddr_storage peer{};
            socklen_t pl = sizeof peer;
#ifdef _WIN32
            SOCKET cs = ::accept(SOCKET(listenFd), reinterpret_cast<sockaddr*>(&peer), &pl);
            int c = cs == INVALID_SOCKET ? -1 : int(cs);
#else
            int c = ::accept(listenFd, reinterpret_cast<sockaddr*>(&peer), &pl);
#endif
            if (c < 0) continue;
            char name[INET6_ADDRSTRLEN] = "";
            if (peer.ss_family == AF_INET6) inet_ntop(AF_INET6, &reinterpret_cast<sockaddr_in6*>(&peer)->sin6_addr, name, sizeof name);
            else inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(&peer)->sin_addr, name, sizeof name);
            std::string who = name;
            if (who.rfind("::ffff:", 0) == 0) who = who.substr(7);
            std::thread([this, c, who] { serve(c, who); }).detach();
        }
    });
    return true;
}

void HttpServer::stop() {
    quit = true;
    if (th.joinable()) th.join();
    if (listenFd >= 0) sock::close(listenFd);
    listenFd = -1;
}

static bool readSome(int fd, std::string& buf) {
    pollfd p = {fd, POLLIN, 0};
    if (sock::poll(&p, 1, 15000) <= 0) return false;
    char b[65536];
    long n = sock::recv(fd, b, sizeof b);
    if (n <= 0) return false;
    buf.append(b, size_t(n));
    return true;
}

static const char* reason(int s) {
    switch (s) {
        case 200: return "OK"; case 204: return "No Content"; case 302: return "Found";
        case 400: return "Bad Request"; case 401: return "Unauthorized"; case 403: return "Forbidden";
        case 404: return "Not Found"; case 413: return "Payload Too Large"; default: return "Error";
    }
}

void HttpServer::serve(int fd, std::string peer) {
    std::string buf;
    for (int requests = 0; requests < 100; requests++) {
        size_t end;
        while ((end = buf.find("\r\n\r\n")) == std::string::npos) {
            if (buf.size() > 65536 || !readSome(fd, buf)) { sock::close(fd); return; }
        }
        HttpRequest rq;
        rq.peer = peer;
        std::string head = buf.substr(0, end);
        buf.erase(0, end + 4);
        size_t le = head.find("\r\n");
        std::string first = head.substr(0, le);
        size_t s1 = first.find(' '), s2 = first.rfind(' ');
        if (s1 == std::string::npos || s2 == s1) { sock::close(fd); return; }
        rq.method = first.substr(0, s1);
        std::string target = first.substr(s1 + 1, s2 - s1 - 1);
        size_t q = target.find('?');
        rq.path = urlDecode(target.substr(0, q));
        if (q != std::string::npos) rq.query = target.substr(q + 1);
        size_t p = le == std::string::npos ? head.size() : le + 2;
        while (p < head.size()) {
            size_t e = head.find("\r\n", p);
            if (e == std::string::npos) e = head.size();
            std::string line = head.substr(p, e - p);
            size_t c = line.find(':');
            if (c != std::string::npos) {
                std::string k = line.substr(0, c), v = line.substr(c + 1);
                for (auto& ch : k) ch = char(tolower(ch));
                while (!v.empty() && v[0] == ' ') v.erase(0, 1);
                rq.headers[k] = v;
            }
            p = e + 2;
        }
        size_t len = size_t(atol(rq.header("content-length").c_str()));
        HttpResponse rs;
        if (len > MAX_BODY) { rs.status = 413; rs.body = "{\"error\":\"too big\"}"; }
        else {
            while (buf.size() < len) if (!readSome(fd, buf)) { sock::close(fd); return; }
            rq.body = buf.substr(0, len);
            buf.erase(0, len);
            try { handler(rq, rs); } catch (...) { rs.status = 500; rs.body = "{\"error\":\"internal\"}"; }
        }
        std::string out = "HTTP/1.1 " + std::to_string(rs.status) + " " + reason(rs.status) + "\r\n";
        out += "Content-Type: " + rs.type + "\r\nContent-Length: " + std::to_string(rs.body.size()) + "\r\n";
        out += "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n";
        for (auto& kv : rs.headers) out += kv.first + ": " + kv.second + "\r\n";
        bool keep = rq.header("connection") != "close" && rs.status != 413;
        out += keep ? "Connection: keep-alive\r\n\r\n" : "Connection: close\r\n\r\n";
        out += rs.body;
        size_t sent = 0;
        while (sent < out.size()) {
            long n = sock::send(fd, out.data() + sent, out.size() - sent);
            if (n <= 0) { sock::close(fd); return; }
            sent += size_t(n);
        }
        if (!keep) break;
    }
    sock::close(fd);
}
