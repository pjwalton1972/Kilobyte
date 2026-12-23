// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "teletext.h"
#include "sockets.h"
#include "ttxservice.h"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>

namespace teletext {

namespace {
constexpr size_t DAT_FIELD = 860, DAT_ROW = 43, FIELD = size_t(PACKETS) * PACKET, FRAME = 2 * FIELD;

struct Channel {
    std::vector<uint8_t> file;
    bool dat = false;
    size_t fields = 0, at = 0;             // fields in the file, and the next one
    int sock = -1;
    int patience = 0;                      // fields to wait for a connection or data
    bool connected = false;
    uint8_t frame[FRAME] = {};             // the server's latest frame
    std::string host;
    int port = 0;
    PageService service;                   // a service's pages, before the file or server
};
Channel ch[CHANNELS];
int asked[CHANNELS] = {};                  // counts the calls to setService for each: the last one made has its way
std::mutex lock;

void closeSock(Channel& c) {
    sock::close(c.sock);
    c.sock = -1;
    c.connected = false;
    memset(c.frame, 0, sizeof c.frame);
}

void connect(Channel& c) {
    closeSock(c);
    if (c.host.empty()) return;
    addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    sock::init();
    if (getaddrinfo(c.host.c_str(), std::to_string(c.port).c_str(), &hints, &res) != 0 || !res) return;
    int s = sock::open(AF_INET, SOCK_STREAM, 0);
    if (s >= 0) {
        sock::nonBlocking(s);
        if (sock::connect(s, res->ai_addr, int(res->ai_addrlen)) == 0 || sock::connecting()) {
            c.sock = s;
            c.patience = 50;               // a second to connect
        } else sock::close(s);
    }
    freeaddrinfo(res);
}

// Bytes waiting on a socket without taking them; -1 if it has closed or failed.
long waiting(int s, uint8_t* buf, size_t n) {
#ifdef _WIN32
    u_long a = 0;
    if (ioctlsocket(SOCKET(s), FIONREAD, &a) != 0) return -1;
    (void)buf; (void)n;
    return long(a);
#else
    long r = long(::recv(s, buf, n, MSG_PEEK | MSG_DONTWAIT));
    if (r == 0) return -1;
    if (r < 0) return sock::wouldBlock() ? 0 : -1;
    return r;
#endif
}

void pollOne(Channel& c) {
    if (c.sock < 0) return;
    if (!c.connected) {
        pollfd p{};
        p.fd = c.sock;
        p.events = POLLOUT;
        if (sock::poll(&p, 1, 0) > 0) {
            int err = 0;
            sock::getOpt(c.sock, SOL_SOCKET, SO_ERROR, err);
            if (err) { closeSock(c); return; }
            c.connected = true;
            c.patience = 50;
        } else if (--c.patience <= 0) closeSock(c);
        return;
    }
    static uint8_t peek[FRAME * 64];
    long n = waiting(c.sock, peek, sizeof peek);
    if (n < 0) { closeSock(c); return; }
    if (n > long(FRAME * 25)) {
        // Far behind (the emulation was paused): skip ten frames to catch up.
        uint8_t skip[FRAME * 10];
        if (sock::recv(c.sock, skip, sizeof skip) <= 0) closeSock(c);
        return;
    }
    if (n >= long(FRAME)) {
        size_t got = 0;
        while (got < FRAME) {
            long r = sock::recv(c.sock, c.frame + got, FRAME - got);
            if (r <= 0) { closeSock(c); return; }
            got += size_t(r);
        }
        c.patience = 50;
    } else if (--c.patience <= 0) closeSock(c);   // a second with nothing: the server has gone
}
}  // namespace

void setFile(int n, const uint8_t* data, size_t len, bool dat) {
    std::lock_guard<std::mutex> g(lock);
    for (int i = 0; i < CHANNELS; i++) {
        if (n >= 0 && i != n) continue;
        Channel& c = ch[i];
        c.file.assign(data, data + len);
        c.dat = dat;
        c.fields = (dat ? len / DAT_FIELD : len / FIELD) & ~size_t(1);   // whole frames
        if (!c.fields && len) c.fields = dat ? len / DAT_FIELD : (len + FIELD - 1) / FIELD;
        c.at = 0;
    }
}

void setServer(const std::string& host, int basePort) {
    std::lock_guard<std::mutex> g(lock);
    for (int i = 0; i < CHANNELS; i++) {
        ch[i].host = host;
        ch[i].port = basePort + i;
        connect(ch[i]);
    }
}

int setService(int n, const std::string& folder, const std::string& name) {
    int mine;
    { std::lock_guard<std::mutex> g(lock); mine = ++asked[n & 3]; }
    std::vector<TtiPage> pages;
    std::string conf;
    if (!folder.empty()) {
        std::error_code ec;
        for (auto it = std::filesystem::recursive_directory_iterator(folder, ec); !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            std::string f = it->path().filename().string(), lower = f;
            for (auto& c : lower) c = char(tolower((unsigned char)c));
            bool tti = lower.size() > 4 && (lower.substr(lower.size() - 4) == ".tti" || lower.substr(lower.size() - 5) == ".ttix");
            if (!tti && lower != "vbit.conf") continue;
            std::ifstream in(it->path(), std::ios::binary);
            std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (lower == "vbit.conf") { conf = text; continue; }
            for (auto& p : parseTti(text)) pages.push_back(std::move(p));
        }
    }
    int count = 0, last = -1;
    for (auto& p : pages) if (p.num != last) { count++; last = p.num; }
    PageService made;
    made.set(std::move(pages), headerTemplate(conf), name);
    std::lock_guard<std::mutex> g(lock);           // (let go before `made`, which has the old pages, goes)
    if (asked[n & 3] == mine) std::swap(ch[n & 3].service, made);
    return count;
}

bool tuned(int n) {
    std::lock_guard<std::mutex> g(lock);
    const Channel& c = ch[n & 3];
    return !c.service.empty() || c.connected || c.fields;
}

void rewind() {
    std::lock_guard<std::mutex> g(lock);
    for (auto& c : ch) c.at = 0;
}

void poll(bool evenField) {
    std::lock_guard<std::mutex> g(lock);
    for (auto& c : ch) {
        // A server that went away is tried again every ten seconds or so.
        if (c.sock < 0 && !c.host.empty()) { if (++c.patience >= 500) connect(c); continue; }
        if (evenField || !c.connected) pollOne(c);
    }
}

void field(int n, bool evenField, uint8_t pk[PACKETS][PACKET], bool present[PACKETS]) {
    std::lock_guard<std::mutex> g(lock);
    Channel& c = ch[n & 3];
    for (int i = 0; i < PACKETS; i++) present[i] = false;
    if (!c.service.empty()) { c.service.field(pk, present); return; }
    if (c.connected) {
        const uint8_t* f = c.frame + (evenField ? 0 : FIELD);
        for (int i = 0; i < PACKETS; i++) {
            if (!f[i * PACKET]) continue;
            memcpy(pk[i], f + i * PACKET, PACKET);
            present[i] = true;
        }
        return;
    }
    if (!c.fields) return;
    if (c.at >= c.fields) c.at = 0;
    if (c.dat) {
        // BeebEm's captures: 20 lines of 43 bytes a field; the teletext is on lines 3-18.
        const uint8_t* f = c.file.data() + c.at * DAT_FIELD + 3 * DAT_ROW;
        for (int i = 0; i < PACKETS; i++) {
            if (!f[i * DAT_ROW]) continue;
            memcpy(pk[i], f + i * DAT_ROW, PACKET);
            present[i] = true;
        }
    } else {
        size_t base = c.at * FIELD;
        for (int i = 0; i < PACKETS; i++) {
            size_t o = base + size_t(i) * PACKET;
            if (o + PACKET > c.file.size()) break;
            if (!c.file[o]) continue;              // (an empty line, as from a packet server)
            memcpy(pk[i], c.file.data() + o, PACKET);
            present[i] = true;
        }
    }
    c.at++;
}

}  // namespace teletext

void TeletextAdapter::reset() {
    status = 0x0F;                         // the links (LK4-7) left open
    control = 0;
    ints = enable = false;
    channel = row = col = 0;
    memset(rows, 0, sizeof rows);
    state = FIELD;
    timer = 128;
    even = true;
}

uint8_t TeletextAdapter::read(int reg) {
    if (!fitted) return 0xFF;
    switch (reg & 3) {
        case 0: return uint8_t(status | (state == DEW && teletext::tuned(channel) ? 0x20 : 0));
        case 2: { uint8_t v = rows[row][col]; col = (col + 1) & 63; return v; }
        case 3: status &= uint8_t(~0xD0); return 0;
        default: return 0;
    }
}

void TeletextAdapter::write(int reg, uint8_t v) {
    if (!fitted) return;
    switch (reg & 3) {
        case 0:
            control = v;
            ints = v & 0x08;
            enable = v & 0x04;
            channel = v & 3;
            break;
        case 1: row = v & 15; col = 0; break;
        case 2: rows[row][col] = v; col = (col + 1) & 63; break;
        case 3: status &= uint8_t(~0xD0); break;
    }
}

// A TV field is 20 ms (40000 cycles). The SAA5030 signals field sync, then
// the teletext lines (DEW) begin about 290 us later (320 on an odd field)
// and last 17 lines; the packets are in when DEW ends.
void TeletextAdapter::tick(int cycles) {
    if (!fitted) return;
    timer -= cycles;
    while (timer <= 0) {
        switch (state) {
            case FIELD:
                state = FIELD_SYNC;
                if (teletext::tuned(channel)) status |= 0x10;
                timer += even ? 580 : 640;
                break;
            case FIELD_SYNC: {
                state = DEW;
                if (teletext::tuned(channel)) status = uint8_t((status & ~0x40) | ((status & 0x80) >> 1));   // INT still set: overrun
                timer += 17 * 128;
                teletext::poll(even);
                uint8_t pk[teletext::PACKETS][teletext::PACKET];
                bool present[teletext::PACKETS];
                teletext::field(channel, even, pk, present);
                if (enable) {
                    for (int i = 0; i < teletext::PACKETS; i++) {
                        // A line without teletext leaves no framing code: the software skips it.
                        if (!present[i]) { memset(rows[i], 0, sizeof rows[i]); continue; }
                        rows[i][0] = 0x27;                   // the framing code
                        memcpy(&rows[i][1], pk[i], teletext::PACKET);
                    }
                    row = col = 0;
                }
                break;
            }
            case DEW:
                state = FIELD;
                if (teletext::tuned(channel)) status |= 0x80;
                timer += 40000 - 17 * 128 - (even ? 580 : 640);
                even = !even;
                break;
        }
    }
}

void TeletextAdapter::save(std::vector<uint8_t>& out) const {
    out.push_back(fitted); out.push_back(status); out.push_back(control);
    out.push_back(row); out.push_back(col); out.push_back(uint8_t(state)); out.push_back(even);
    for (int i = 0; i < 4; i++) out.push_back(uint8_t(timer >> (8 * i)));
    out.insert(out.end(), &rows[0][0], &rows[0][0] + sizeof rows);
}

size_t TeletextAdapter::load(const uint8_t* p, size_t n) {
    size_t need = 11 + sizeof rows;
    if (n < need) return 0;
    fitted = p[0]; status = p[1]; control = p[2];
    ints = control & 0x08; enable = control & 0x04; channel = control & 3;
    row = p[3] & 15; col = p[4] & 63; state = State(p[5] % 3); even = p[6];
    timer = int(uint32_t(p[7]) | uint32_t(p[8]) << 8 | uint32_t(p[9]) << 16 | uint32_t(p[10]) << 24);
    memcpy(rows, p + 11, sizeof rows);
    return need;
}
