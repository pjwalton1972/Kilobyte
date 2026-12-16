// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A small HTTP/1.1 server for the admin page: a thread per connection (the
// page is used by one or two people at a time), requests up to 64 MB (disc
// image uploads).
#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <string>
#include <thread>

struct HttpRequest {
    std::string method, path, query, body, peer;
    std::map<std::string, std::string> headers;     // names in lower case
    std::string header(const std::string& n) const { auto it = headers.find(n); return it == headers.end() ? "" : it->second; }
    std::string param(const std::string& n) const;  // from the query string
    std::string cookie(const std::string& n) const;
};

struct HttpResponse {
    int status = 200;
    std::string type = "application/json";
    std::string body;
    std::map<std::string, std::string> headers;
};

class HttpServer {
public:
    using Handler = std::function<void(const HttpRequest&, HttpResponse&)>;
    ~HttpServer() { stop(); }
    bool start(int port, Handler h, std::string& err);
    void stop();
private:
    int listenFd = -1;
    std::atomic<bool> quit{false};
    std::thread th;
    Handler handler;
    void serve(int fd, std::string peer);
};

std::string urlDecode(const std::string& s);
