// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "econetaun.h"
#include "sockets.h"
#include <cstring>

// AUN packet types
static constexpr uint8_t AUN_BCAST = 1, AUN_DATA = 2, AUN_ACK = 3, AUN_NAK = 4, AUN_IMM = 5, AUN_IMMREP = 6;
static constexpr uint8_t AUN_RAW = 0x80;     // a whole frame (Amcom E-Net): RetroBeeb's own
static constexpr int ACK_TIMEOUT = 40000, TRIES = 50, POLL = 200;
// How long (in 2 MHz cycles) an answer takes: a real station's turnaround.
static constexpr int ANSWER = 2000;
static constexpr int IMM_WAIT = 4000;                         // an asker is still listening for this long
static constexpr int64_t IMM_KEEP = 2000;                     // milliseconds an answer that came too late is good for
static constexpr int QUIET = 3000;                            // between one exchange and the next

bool EconetAun::start(uint16_t port, uint8_t loc, uint8_t fileServer, const std::vector<Host>& hosts) {
    std::lock_guard<std::recursive_mutex> g(Econet::net().lock());
    stop();
    int s = sock::open(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return false;
    // (No SO_REUSEADDR: it lets two programs share a UDP port, and only one hears the answers.)
    sock::setOpt(s, SOL_SOCKET, SO_BROADCAST, 1);
    sockaddr_in a{};
    a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (sock::bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) { sock::close(s); return false; }
    sock::nonBlocking(s);
    sock = s; local = loc; fs = fileServer;
    remote.clear();
    for (const auto& h : hosts) {
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
        if (getaddrinfo(h.addr.c_str(), nullptr, &hints, &res) != 0 || !res) continue;
        uint32_t ip = reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr.s_addr;
        freeaddrinfo(res);
        remote[h.station] = {ip, htons(h.port ? h.port : 32768)};
    }
    Econet::net().attach(this);
    return true;
}

void EconetAun::stop() {
    std::lock_guard<std::recursive_mutex> g(Econet::net().lock());
    Econet::net().detach(this);
    if (sock >= 0) sock::close(sock);
    sock = -1;
    out.clear(); outbox.clear(); delivered.clear(); inq.clear(); later.clear(); imm.clear(); inState = IN_IDLE;
}

void EconetAun::sendUdp(const Addr& a, uint8_t type, uint8_t port, uint8_t ctrl, uint32_t s, const uint8_t* data, size_t n) {
    std::vector<uint8_t> p = {type, port, uint8_t(ctrl & 0x7F), 0,
                              uint8_t(s), uint8_t(s >> 8), uint8_t(s >> 16), uint8_t(s >> 24)};
    if (n) p.insert(p.end(), data, data + n);
    sockaddr_in to{};
    to.sin_family = AF_INET; to.sin_addr.s_addr = a.ip; to.sin_port = a.port;
    sock::sendTo(sock, p.data(), p.size(), reinterpret_cast<sockaddr*>(&to), sizeof to);
}

void EconetAun::sendData(const AunOutbox::Packet& p) { sendUdp({p.ip, p.udpPort}, AUN_DATA, p.port, p.ctrl, p.seq, p.data.data(), p.data.size()); }

// ---------------------------------------------------------------- frames from here

void EconetAun::econetReceive(const std::vector<uint8_t>& f) {
    if (sock < 0 || f.empty()) return;
    quiet = QUIET;
    if (raw) {                                                // E-Net: the frame as it is
        for (auto& kv : remote) sendUdp(kv.second, AUN_RAW, 0, 0, seq += 4, f.data(), f.size());
        return;
    }
    if (f.size() < 4) return;
    uint8_t dst = f[0], src = f[2];
    // Acknowledgements for our deliveries to the stations here.
    if (f.size() == 4 && inState != IN_IDLE && !inq.empty() && src == inq.front().to && dst == inq.front().from) {
        if (inState == IN_SCOUT) {
            std::vector<uint8_t> d = {inq.front().to, 0, inq.front().from, 0};
            d.insert(d.end(), inq.front().data.begin(), inq.front().data.end());
            inState = IN_DATA; inTimer = ACK_TIMEOUT + int(d.size()) * 100;
            sendLater(d, ANSWER);
        } else finishIn(true);
        return;
    }
    if (dst == 0xFF) {                                        // a broadcast: to everyone we know
        if (f.size() >= 6) for (auto& kv : remote) sendUdp(kv.second, AUN_BCAST, f[5], f[4], seq += 4, f.data() + 6, f.size() - 6);
        return;
    }
    auto r = remote.find(dst);
    if (r == remote.end()) return;                            // not one of ours
    Out& o = out[src];
    // The scout again, not its data: the sender didn't hear our answer in time.
    // (Data that's exactly its own scout's two bytes would look the same, but
    // that's next to never, and passing on a scout as data spoils files.)
    if (o.waiting && o.dst == dst && f.size() == 6 && f[4] == o.ctrl && f[5] == o.port) {
        for (auto& l : later) if (l.f.size() == 4 && l.f[0] == src && l.f[2] == dst) return;      // still to come
        o.timer = ACK_TIMEOUT * 5;
        sendLater({src, f[3], dst, 0}, ANSWER);
        return;
    }
    if (o.waiting && o.dst == dst) {                          // the data frame: send it on
        o.waiting = false;
        outbox.add({src, o.port, o.ctrl, r->second.ip, r->second.port, seq += 4, std::vector<uint8_t>(f.begin() + 4, f.end())}, AunOutbox::clock(),
                   [this](const AunOutbox::Packet& p) { sendData(p); });
        sendLater({src, f[3], dst, 0}, ANSWER);              // its acknowledgement
        return;
    }
    if (f.size() >= 6 && (f[4] & 0x80)) {                     // a scout
        if (f[5] == 0) {                                      // immediate operation
            sendUdp(r->second, AUN_IMM, 0, f[4], seq += 4, f.data() + 6, f.size() - 6);
            Imm& i = imm[src];
            std::vector<uint8_t> d(f.begin() + 6, f.end());
            bool same = i.dst == dst && i.ctrl == f[4] && i.data == d && AunOutbox::clock() - i.at < IMM_KEEP;
            if (!same) { i = Imm(); i.dst = dst; i.ctrl = f[4]; i.data = d; }
            i.net = f[3]; i.age = 0;
            if (!i.answered) i.at = AunOutbox::clock();
            else {
                immAnswer(src, i);
                i.age = IMM_WAIT;                             // answered: the one on its way now is for next time
                if ((f[4] & 0x7F) != 0x08) i.answered = false;    // only the machine type stays the same
            }
            return;
        }
        o.waiting = true; o.dst = dst; o.ctrl = f[4]; o.port = f[5]; o.timer = ACK_TIMEOUT * 5;
        sendLater({src, f[3], dst, 0}, ANSWER);               // the remote end is "listening"
    }
}

void EconetAun::immAnswer(uint8_t asker, const Imm& i) {
    std::vector<uint8_t> d = {asker, i.net, i.dst, 0};
    d.insert(d.end(), i.reply.begin(), i.reply.end());
    sendLater(d, ANSWER);
}

// ---------------------------------------------------------------- packets from there

void EconetAun::econetTick(int cycles) {
    if (sock < 0) return;
    for (auto it = later.begin(); it != later.end();) {
        if ((it->timer -= cycles) <= 0) { quiet = QUIET; auto f = std::move(it->f); it = later.erase(it); Econet::net().transmit(this, f); }
        else ++it;
    }
    for (auto& kv : imm) if (kv.second.age < IMM_WAIT) kv.second.age += cycles;
    for (auto& kv : out) if (kv.second.waiting && (kv.second.timer -= cycles) <= 0) kv.second.waiting = false;
    if ((pollTimer -= cycles) <= 0) { pollTimer = POLL; poll(); if (!outbox.empty()) outbox.tick(AunOutbox::clock(), [this](const AunOutbox::Packet& p) { sendData(p); }); }
    if (inState != IN_IDLE && (inTimer -= cycles) <= 0) {
        if (++inTries >= TRIES) finishIn(false);
        else { inState = IN_IDLE; }
    }
    // Only while the line is free: a delivery begun in the middle of a
    // station's own exchange is heard in place of its acknowledgement, and
    // the station sends the whole thing again.
    if (quiet > 0) quiet -= cycles;
    bool busy = quiet > 0 || !later.empty();
    for (auto& kv : out) busy = busy || kv.second.waiting;
    if (inState == IN_IDLE && !busy) startIn();
}

void EconetAun::poll() {
    static uint8_t buf[32768];
    for (int k = 0; k < 16; k++) {
        sockaddr_in from{};
        socklen_t fl = sizeof from;
        long n = sock::recvFrom(sock, buf, sizeof buf, reinterpret_cast<sockaddr*>(&from), &fl);
        if (n < 8) return;
        Addr a = {from.sin_addr.s_addr, from.sin_port};
        if (buf[0] == AUN_ACK || buf[0] == AUN_NAK) {
            outbox.answer(a.ip, a.port, uint32_t(buf[4]) | uint32_t(buf[5]) << 8 | uint32_t(buf[6]) << 16 | uint32_t(buf[7]) << 24, buf[0] == AUN_ACK, AunOutbox::clock(),
                          [this](const AunOutbox::Packet& p) { sendData(p); });
            continue;
        }
        uint8_t station = 0;
        for (auto& kv : remote) if (kv.second.ip == a.ip && kv.second.port == a.port) { station = kv.first; break; }
        if (!station) {                                       // learn it: the last part of its address
            station = uint8_t(ntohl(a.ip) & 0xFF);
            if (station == 0 || station == 0xFF || station == local || station == fs) continue;
            remote[station] = a;
        }
        uint8_t type = buf[0], port = buf[1], ctrl = uint8_t(buf[2] | 0x80);
        uint32_t s = uint32_t(buf[4]) | uint32_t(buf[5]) << 8 | uint32_t(buf[6]) << 16 | uint32_t(buf[7]) << 24;
        std::vector<uint8_t> data(buf + 8, buf + n);
        if (type == AUN_RAW) {                                // E-Net: put it on the wire as it is
            if (raw && !data.empty()) Econet::net().transmit(this, data);
            continue;
        }
        switch (type) {
        case AUN_DATA: {
            uint8_t to = (port == 0x99 && fs) ? fs : local;
            if (!to) { sendUdp(a, AUN_NAK, port, ctrl, s, nullptr, 0); break; }
            if (delivered.had(station, to, s, port, data, AunOutbox::clock())) { sendUdp(a, AUN_ACK, port, ctrl, s, nullptr, 0); break; }
            // A repeat of the packet being delivered (the sender retried): ignore it.
            bool dup = false;
            for (auto& i : inq) if (i.from == station && i.seq == s) dup = true;
            if (!dup && inq.size() < 64) inq.push_back({station, to, ctrl, port, data, s, a});
            break;
        }
        case AUN_IMM:
            if ((ctrl & 0x7F) == 0x08) {                      // machine type: a BBC Micro running NFS 3
                uint8_t r[4] = {0x01, 0x00, 0x60, 0x03};
                sendUdp(a, AUN_IMMREP, port, ctrl, s, r, 4);
            }
            break;
        case AUN_BCAST:
            if (local) {
                std::vector<uint8_t> f = {0xFF, 0xFF, station, 0, ctrl, port};
                f.insert(f.end(), data.begin(), data.end());
                Econet::net().transmit(this, f);
            }
            break;
        case AUN_IMMREP:
            for (auto& kv : imm) {
                Imm& i = kv.second;
                if (i.dst != station || i.ctrl != ctrl || AunOutbox::clock() - i.at >= IMM_KEEP) continue;
                i.reply = data; i.answered = true; i.at = AunOutbox::clock();
                if (i.age < IMM_WAIT) { immAnswer(kv.first, i); i.age = IMM_WAIT; if ((ctrl & 0x7F) != 0x08) i.answered = false; }
            }
            break;
        default: break;
        }
    }
}

void EconetAun::startIn() {
    if (inq.empty()) return;
    const In& i = inq.front();
    inState = IN_SCOUT; inTimer = ACK_TIMEOUT;
    Econet::net().transmit(this, {i.to, 0, i.from, 0, i.ctrl, i.port});
}

void EconetAun::finishIn(bool ok) {
    const In& i = inq.front();
    sendUdp(i.reply, ok ? AUN_ACK : AUN_NAK, i.port, i.ctrl, i.seq, nullptr, 0);
    if (ok) delivered.note(i.from, i.to, i.seq, i.port, i.data, AunOutbox::clock());
    inq.pop_front();
    inState = IN_IDLE; inTries = 0;
}
