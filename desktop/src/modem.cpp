// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "modem.h"
#include <SDL3/SDL.h>
#include <cctype>
#include <cstring>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef int socklen_t;
#define CLOSESOCK closesocket
#else
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#define CLOSESOCK close
#endif

Modem::~Modem() { hangUp(); }

std::vector<uint8_t> Modem::exchange(const std::vector<uint8_t>& from) {
    uint64_t now = SDL_GetTicks();
    for (uint8_t b : from) input(b, now);
    if (!outBuf.empty()) { std::vector<uint8_t> b; b.swap(outBuf); sendRaw(b.data(), b.size()); }
    if (plusCount == 3 && now - plusTime > 1000 && online) {
        plusCount = 0;
        online = false;
        reply("OK", 0);
    }
    std::lock_guard<std::mutex> g(lock);
    std::vector<uint8_t> r;
    r.swap(toMachine);
    return r;
}

void Modem::hangUp() {
    generation++;
    int s = sock.exchange(-1);
    connected = false;
    online = false;
    if (s >= 0) { shutdown(s, 2); CLOSESOCK(s); }
}

void Modem::push(const void* p, size_t n) {
    std::lock_guard<std::mutex> g(lock);
    if (toMachine.size() < (1u << 20)) toMachine.insert(toMachine.end(), (const uint8_t*)p, (const uint8_t*)p + n);
}

void Modem::reply(const char* text, int code) {
    if (quiet) return;
    push(verbose ? "\r\n" + std::string(text) + "\r\n" : std::to_string(code) + "\r");
}

void Modem::input(int b, uint64_t now) {
    if (online) {
        // watch for the escape sequence, passing everything through
        if (b == '+' && (plusCount > 0 || now - lastDataTime > 1000) && plusCount < 3) { plusCount++; plusTime = now; }
        else plusCount = 0;
        lastDataTime = now;
        outBuf.push_back(uint8_t(b));
        if (telnet && b == 255) outBuf.push_back(255);
        return;
    }
    if (dialling) return;
    int c = b & 0x7F;
    if (echo) { uint8_t e = uint8_t(b); push(&e, 1); }
    switch (c) {
        case 13: {
            std::string cmd = line;
            line.clear();
            while (!cmd.empty() && cmd.front() == ' ') cmd.erase(0, 1);
            while (!cmd.empty() && cmd.back() == ' ') cmd.pop_back();
            if (cmd.size() >= 2 && toupper(cmd[0]) == 'A' && toupper(cmd[1]) == 'T') command(cmd.substr(2));
            else if (cmd.size() == 2 && toupper(cmd[0]) == 'A' && cmd[1] == '/') command(lastDial);
            break;
        }
        case 8: case 20: case 127: if (!line.empty()) line.pop_back(); break;
        case 10: break;
        default:
            if (c >= 32 && line.size() < 120) {
                line += char(c);
                if (line.size() == 2 && toupper(line[0]) == 'A' && line[1] == '/') { line.clear(); push("\r\n"); command(lastDial); }
            }
    }
}

void Modem::command(const std::string& s) {
    std::string u = s;
    for (auto& c : u) c = char(toupper(uint8_t(c)));
    size_t i = 0;
    auto num = [&]() { int n = 0; while (i < u.size() && isdigit(uint8_t(u[i]))) n = n * 10 + (u[i++] - '0'); return n; };
    while (i < u.size()) {
        char c = u[i++];
        switch (c) {
            case ' ': break;
            case 'D': {
                std::string rest = s.substr(i);
                auto trim = [](std::string& x) { while (!x.empty() && x.front() == ' ') x.erase(0, 1); while (!x.empty() && x.back() == ' ') x.pop_back(); };
                trim(rest);
                if (!rest.empty() && strchr("TtPp", rest[0])) { rest.erase(0, 1); trim(rest); }
                lastDial = "D" + rest;
                if (!rest.empty() && (rest[0] == 'S' || rest[0] == 's')) {        // ATDS n: the phonebook (from 1)
                    int n = atoi(rest.c_str() + 1);
                    if (n < 1 || n > int(phonebook.size())) { reply("ERROR", 4); return; }
                    dial(phonebook[size_t(n - 1)].host, phonebook[size_t(n - 1)].port);
                    return;
                }
                if (rest.empty()) { reply("ERROR", 4); return; }
                bool digits = rest.find_first_not_of("0123456789") == std::string::npos;
                if (digits) { int n = atoi(rest.c_str()); if (n >= 1 && n <= int(phonebook.size())) { dial(phonebook[size_t(n - 1)].host, phonebook[size_t(n - 1)].port); return; } }
                std::string host = rest;
                int port = 23;
                size_t colon = rest.find_last_of(':');
                if (colon != std::string::npos && colon > 0 && colon + 1 < rest.size() && rest.find_first_not_of("0123456789", colon + 1) == std::string::npos) {
                    host = rest.substr(0, colon); port = atoi(rest.c_str() + colon + 1);
                }
                dial(host, port);
                return;
            }
            case 'H': num(); hangUp(); break;
            case 'Z': num(); hangUp(); echo = verbose = telnet = true; quiet = false; break;
            case 'E': echo = num() != 0; break;
            case 'V': verbose = num() != 0; break;
            case 'Q': quiet = num() != 0; break;
            case 'O': num(); if (connected) { online = true; reply("CONNECT", 1); } else reply("NO CARRIER", 3); return;
            case 'I': num(); info(); break;
            case 'A': reply("NO CARRIER", 3); return;
            case 'S': num(); if (i < u.size() && (u[i] == '=' || u[i] == '?')) { i++; num(); } break;
            case 'X': case 'L': case 'M': case 'B': case 'C': case 'F': case 'N': case 'W': case 'Y': case 'P': case 'T': num(); break;
            case '&': if (i < u.size()) i++; num(); break;
            case '+': case '\\': case '%': case '#': case '*': case '$':
                if (c == '$' && i < u.size() && u[i] == 'T') { i++; telnet = num() != 0; }
                else while (i < u.size() && u[i] != ' ') i++;
                break;
            default: reply("ERROR", 4); return;
        }
    }
    reply("OK", 0);
}

void Modem::info() {
    std::string s = "\r\nKilobyte WiFi modem\r\nATDT host:port  ATDS n (phonebook)  ATH  ATO  +++\r\n";
    for (size_t n = 0; n < phonebook.size(); n++)
        s += std::to_string(n + 1) + ": " + phonebook[n].name + " (" + phonebook[n].host + ":" + std::to_string(phonebook[n].port) + ")\r\n";
    push(s);
}

void Modem::dial(const std::string& host, int port) {
    if (host.empty()) { reply("ERROR", 4); return; }
    hangUp();
    dialling = true;
    int gen = generation;
    std::thread([this, host, port, gen] {
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        int fd = -1;
        if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) == 0) {
            for (addrinfo* a = res; a && fd < 0; a = a->ai_next) {
                fd = int(socket(a->ai_family, a->ai_socktype, a->ai_protocol));
                if (fd < 0) continue;
                if (connect(fd, a->ai_addr, socklen_t(a->ai_addrlen)) != 0) { CLOSESOCK(fd); fd = -1; }
            }
            freeaddrinfo(res);
        }
        if (gen != generation) { if (fd >= 0) CLOSESOCK(fd); return; }
        dialling = false;
        if (fd < 0) { reply("NO ANSWER", 8); return; }
        int one = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof one);
        sock = fd;
        connected = true;
        online = true;
        lastDataTime = SDL_GetTicks();
        reply("CONNECT", 1);
        reader(fd, gen);
    }).detach();
}

void Modem::reader(int fd, int gen) {
    uint8_t buf[4096];
    int iac = 0, cmd = 0;
    std::vector<uint8_t> data;
    while (true) {
        int n = int(recv(fd, (char*)buf, sizeof buf, 0));
        if (n <= 0) break;
        data.clear();
        for (int k = 0; k < n; k++) {
            int b = buf[k];
            if (!telnet) { data.push_back(uint8_t(b)); continue; }
            switch (iac) {
                case 0: if (b == 255) iac = 1; else data.push_back(uint8_t(b)); break;
                case 1:
                    if (b == 255) { data.push_back(255); iac = 0; }
                    else if (b >= 251 && b <= 254) { cmd = b; iac = 2; }
                    else if (b == 250) iac = 3;               // subnegotiation: skip to IAC SE
                    else iac = 0;
                    break;
                case 2: negotiate(cmd, b); iac = 0; break;
                case 3: if (b == 255) iac = 4; break;
                case 4: iac = b == 240 ? 0 : 3; break;
            }
        }
        if (!data.empty()) push(data.data(), data.size());
    }
    if (gen == generation) {
        int expected = fd;
        if (sock.compare_exchange_strong(expected, -1)) CLOSESOCK(fd);
        connected = false;
        online = false;
        reply("NO CARRIER", 3);
    }
}

// Telnet: let the server echo and suppress go-ahead; refuse everything else.
void Modem::negotiate(int cmd, int opt) {
    int answer;
    if (cmd == 251) answer = (opt == 1 || opt == 3) ? 253 : 254;
    else if (cmd == 253) answer = opt == 3 ? 251 : 252;
    else return;
    uint8_t r[3] = {255, uint8_t(answer), uint8_t(opt)};
    sendRaw(r, 3);
}

void Modem::sendRaw(const uint8_t* p, size_t n) {
    int s = sock;
    if (s < 0) return;
    if (send(s, (const char*)p, int(n), 0) < 0) { hangUp(); reply("NO CARRIER", 3); }
}
