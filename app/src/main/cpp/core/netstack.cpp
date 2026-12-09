// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Virtual LAN and router (see netstack.h).
#include "netstack.h"
#include <arpa/inet.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

namespace {

double nowSec() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}
uint16_t rd16(const uint8_t* p) { return uint16_t((p[0] << 8) | p[1]); }
uint32_t rd32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }
void wr16(uint8_t* p, uint16_t v) { p[0] = uint8_t(v >> 8); p[1] = uint8_t(v); }
void wr32(uint8_t* p, uint32_t v) { p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v); }

uint32_t sum16(const uint8_t* p, size_t n, uint32_t s = 0) {
    for (size_t i = 0; i + 1 < n; i += 2) s += uint32_t((p[i] << 8) | p[i + 1]);
    if (n & 1) s += uint32_t(p[n - 1] << 8);
    return s;
}
uint16_t fold(uint32_t s) { while (s >> 16) s = (s & 0xFFFF) + (s >> 16); return uint16_t(~s); }

// Where a guest address really goes: the gateway is the phone itself.
uint32_t hostAddr(uint32_t a) { return a == NetStack::GATEWAY ? 0x7F000001u : a; }
uint32_t guestAddr(uint32_t a) { return a == 0x7F000001u ? NetStack::GATEWAY : a; }

void nonBlocking(int fd) { int f = fcntl(fd, F_GETFL, 0); fcntl(fd, F_SETFL, f | O_NONBLOCK); }

bool readable(int fd) { struct pollfd p = { fd, POLLIN, 0 }; return ::poll(&p, 1, 0) > 0 && (p.revents & (POLLIN | POLLHUP | POLLERR)); }
bool writable(int fd) { struct pollfd p = { fd, POLLOUT, 0 }; return ::poll(&p, 1, 0) > 0 && (p.revents & (POLLOUT | POLLHUP | POLLERR)); }

}

// ---------------------------------------------------------------- connection records

struct NetStack::Tcp {
    int fd = -1;
    uint16_t gport = 0;              // the guest's port
    uint32_t rip = 0; uint16_t rport = 0;   // the far end, as the guest sees it
    enum State { CONNECTING, SYNACK_SENT, ESTABLISHED, INBOUND_SYN } state = CONNECTING;
    uint32_t iss = 0, sndUna = 0, sndNxt = 0, rcvNxt = 0;
    uint32_t guestWin = 4096, mss = 536;
    std::vector<uint8_t> out;        // from the far end; out[0] is at sequence sndUna (after the SYN)
    std::vector<uint8_t> toHost;     // from the guest, not yet written
    bool hostEof = false, finSent = false, guestFin = false, shutWr = false;
    double lastSend = 0, lastActive = 0;
    int retries = 0;
};

struct NetStack::Udp {
    int fd = -1;
    uint16_t gport = 0;
    double lastActive = 0;
};

struct NetStack::Dns {
    uint16_t sport = 0;
    std::vector<uint8_t> query;      // the question as asked
    std::atomic<bool> done{ false };
    std::vector<uint32_t> addrs;     // answers (host order)
    bool failed = false;
    double started = 0;
};

struct NetStack::Ping {
    int fd = -1;
    uint32_t dst = 0;
    uint16_t id = 0, seq = 0;
    std::vector<uint8_t> payload;
    double started = 0;
};

NetStack::NetStack() {}

NetStack::~NetStack() {
    reset();
    for (auto& l : listeners) ::close(l.fd);
}

void NetStack::reset() {
    for (auto& t : tcps) if (t->fd >= 0) ::close(t->fd);
    for (auto& u : udps) if (u->fd >= 0) ::close(u->fd);
    for (auto& p : pings) if (p->fd >= 0) ::close(p->fd);
    tcps.clear(); udps.clear(); pings.clear(); dnss.clear();
    toGuest.clear();
}

bool NetStack::receive(std::vector<uint8_t>& frame) {
    if (toGuest.empty()) return false;
    frame = std::move(toGuest.front());
    toGuest.pop_front();
    return true;
}

bool NetStack::forwardTcp(int hostPort, int guestPort) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a{};
    a.sin_family = AF_INET; a.sin_port = htons(uint16_t(hostPort)); a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || listen(fd, 4) != 0) { ::close(fd); return false; }
    nonBlocking(fd);
    listeners.push_back({ fd, guestPort });
    return true;
}

// ---------------------------------------------------------------- frames out to the guest

void NetStack::emitIp(uint8_t proto, uint32_t src, uint32_t dst, const uint8_t* payload, size_t n) {
    if (!guestMacKnown) return;
    std::vector<uint8_t> f(14 + 20 + n);
    memcpy(&f[0], guestMac, 6); memcpy(&f[6], gwMac, 6); wr16(&f[12], 0x0800);
    uint8_t* ip = &f[14];
    ip[0] = 0x45; ip[1] = 0; wr16(ip + 2, uint16_t(20 + n)); wr16(ip + 4, ipId++); wr16(ip + 6, 0x4000);
    ip[8] = 64; ip[9] = proto; wr16(ip + 10, 0); wr32(ip + 12, src); wr32(ip + 16, dst);
    wr16(ip + 10, fold(sum16(ip, 20)));
    memcpy(ip + 20, payload, n);
    if (f.size() < 60) f.resize(60, 0);
    toGuest.push_back(std::move(f));
}

static uint16_t l4sum(uint32_t src, uint32_t dst, uint8_t proto, const uint8_t* p, size_t n) {
    uint8_t ph[12];
    wr32(ph, src); wr32(ph + 4, dst); ph[8] = 0; ph[9] = proto; wr16(ph + 10, uint16_t(n));
    return fold(sum16(p, n, sum16(ph, 12)));
}

void NetStack::emitUdp(uint32_t src, uint16_t sport, uint32_t dst, uint16_t dport, const uint8_t* data, size_t n) {
    std::vector<uint8_t> u(8 + n);
    wr16(&u[0], sport); wr16(&u[2], dport); wr16(&u[4], uint16_t(8 + n)); wr16(&u[6], 0);
    memcpy(&u[8], data, n);
    uint16_t c = l4sum(src, dst, 17, u.data(), u.size());
    wr16(&u[6], c ? c : 0xFFFF);
    emitIp(17, src, dst, u.data(), u.size());
}

void NetStack::emitTcp(uint32_t src, uint16_t sport, uint32_t dst, uint16_t dport, uint32_t seq, uint32_t ack,
                       uint8_t flags, uint16_t window, const uint8_t* data, size_t n, bool mss) {
    size_t hl = mss ? 24 : 20;
    std::vector<uint8_t> t(hl + n);
    wr16(&t[0], sport); wr16(&t[2], dport); wr32(&t[4], seq); wr32(&t[8], ack);
    t[12] = uint8_t((hl / 4) << 4); t[13] = flags; wr16(&t[14], window); wr16(&t[16], 0); wr16(&t[18], 0);
    if (mss) { t[20] = 2; t[21] = 4; wr16(&t[22], 1460); }
    if (n) memcpy(&t[hl], data, n);
    wr16(&t[16], l4sum(src, dst, 6, t.data(), t.size()));
    emitIp(6, src, dst, t.data(), t.size());
}

// ---------------------------------------------------------------- frames from the guest

void NetStack::send(const uint8_t* f, size_t n) {
    if (n < 14) return;
    if (!(f[6] & 1)) { memcpy(guestMac, f + 6, 6); guestMacKnown = true; }
    uint16_t type = rd16(f + 12);
    if (type == 0x0806) arp(f + 14, n - 14);
    else if (type == 0x0800) ipv4(f + 14, n - 14);
}

void NetStack::arp(const uint8_t* p, size_t n) {
    if (n < 28 || rd16(p) != 1 || rd16(p + 2) != 0x0800 || rd16(p + 6) != 1) return;
    uint32_t target = rd32(p + 24);
    // Everything on the network but the guest itself is the router.
    if ((target & 0xFFFFFF00u) != NET || target == GUEST || target == (NET | 0xFF)) return;
    std::vector<uint8_t> f(14 + 28, 0);
    memcpy(&f[0], p + 8, 6); memcpy(&f[6], gwMac, 6); wr16(&f[12], 0x0806);
    uint8_t* a = &f[14];
    wr16(a, 1); wr16(a + 2, 0x0800); a[4] = 6; a[5] = 4; wr16(a + 6, 2);
    memcpy(a + 8, gwMac, 6); wr32(a + 14, target);
    memcpy(a + 18, p + 8, 6); memcpy(a + 24, p + 14, 4);
    f.resize(60, 0);
    toGuest.push_back(std::move(f));
}

void NetStack::ipv4(const uint8_t* p, size_t n) {
    if (n < 20 || (p[0] >> 4) != 4) return;
    size_t hl = size_t(p[0] & 15) * 4, total = rd16(p + 2);
    if (hl < 20 || total > n || total < hl) return;
    if ((rd16(p + 6) & 0x3FFF) != 0) return;   // fragments aren't handled
    switch (p[9]) {
    case 1: icmp(p, hl, p + hl, total - hl); break;
    case 6: tcp(p, p + hl, total - hl); break;
    case 17: udp(p, p + hl, total - hl); break;
    }
}

void NetStack::icmp(const uint8_t* ip, size_t, const uint8_t* p, size_t n) {
    if (n < 8 || p[0] != 8) return;
    uint32_t src = rd32(ip + 12), dst = rd32(ip + 16);
    if (dst == GATEWAY || dst == DNS) {
        std::vector<uint8_t> r(p, p + n);
        r[0] = 0; wr16(&r[2], 0); wr16(&r[2], fold(sum16(r.data(), r.size())));
        emitIp(1, dst, src, r.data(), r.size());
        return;
    }
    // A real ping, where the system lets apps send them.
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);
    if (fd < 0) return;
    nonBlocking(fd);
    auto pg = std::make_unique<Ping>();
    pg->fd = fd; pg->dst = dst; pg->id = rd16(p + 4); pg->seq = rd16(p + 6);
    pg->payload.assign(p + 8, p + n); pg->started = nowSec();
    std::vector<uint8_t> m(p, p + n);
    wr16(&m[2], 0); wr16(&m[2], fold(sum16(m.data(), m.size())));
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(hostAddr(dst));
    if (sendto(fd, m.data(), m.size(), 0, reinterpret_cast<sockaddr*>(&a), sizeof a) < 0) { ::close(fd); return; }
    pings.push_back(std::move(pg));
}

void NetStack::udp(const uint8_t* ip, const uint8_t* p, size_t n) {
    if (n < 8) return;
    uint32_t src = rd32(ip + 12), dst = rd32(ip + 16);
    uint16_t sport = rd16(p), dport = rd16(p + 2);
    size_t len = rd16(p + 4);
    if (len < 8 || len > n) return;
    const uint8_t* d = p + 8; size_t dn = len - 8;
    if (dport == 67) { dhcp(d, dn); return; }
    if (dst == DNS && dport == 53) { dns(src, sport, d, dn); return; }
    if (dst == 0xFFFFFFFFu || (dst & 0xFF) == 0xFF || (dst >> 28) == 0xE) return;   // broadcasts, multicast
    Udp* u = nullptr;
    for (auto& x : udps) if (x->gport == sport) { u = x.get(); break; }
    if (!u) {
        int fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0) return;
        nonBlocking(fd);
        auto nu = std::make_unique<Udp>();
        nu->fd = fd; nu->gport = sport;
        u = nu.get();
        udps.push_back(std::move(nu));
    }
    u->lastActive = nowSec();
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(dport); a.sin_addr.s_addr = htonl(hostAddr(dst));
    sendto(u->fd, d, dn, MSG_NOSIGNAL, reinterpret_cast<sockaddr*>(&a), sizeof a);
}

void NetStack::dhcp(const uint8_t* p, size_t n) {
    if (n < 240 || p[0] != 1 || rd32(p + 236) != 0x63825363) return;
    int type = 0;
    for (size_t i = 240; i < n && p[i] != 255;) {
        if (p[i] == 0) { i++; continue; }
        if (i + 1 >= n) break;
        if (p[i] == 53 && p[i + 1] >= 1) type = p[i + 2];
        i += 2 + p[i + 1];
    }
    if (type != 1 && type != 3) return;   // DISCOVER, REQUEST
    std::vector<uint8_t> r(300, 0);
    r[0] = 2; r[1] = 1; r[2] = 6;
    memcpy(&r[4], p + 4, 4);              // xid
    memcpy(&r[10], p + 10, 2);            // flags
    wr32(&r[16], GUEST);                  // yiaddr
    wr32(&r[20], GATEWAY);                // siaddr
    memcpy(&r[28], p + 28, 16);           // chaddr
    wr32(&r[236], 0x63825363);
    size_t o = 240;
    auto opt = [&](uint8_t code, std::initializer_list<uint8_t> v) { r[o++] = code; r[o++] = uint8_t(v.size()); for (uint8_t b : v) r[o++] = b; };
    opt(53, { uint8_t(type == 1 ? 2 : 5) });
    opt(54, { 10, 0, 2, 2 });
    opt(51, { 0x00, 0x01, 0x51, 0x80 });  // one day
    opt(1, { 255, 255, 255, 0 });
    opt(3, { 10, 0, 2, 2 });
    opt(6, { 10, 0, 2, 3 });
    opt(28, { 10, 0, 2, 255 });
    r[o++] = 255;
    if (!guestMacKnown) { memcpy(guestMac, p + 28, 6); guestMacKnown = true; }
    emitUdp(GATEWAY, 67, 0xFFFFFFFFu, 68, r.data(), r.size());
    // The guest's MAC was used as the frame's destination by emitIp; a
    // broadcast destination suits stacks that ask for one too.
    if (!toGuest.empty() && (p[10] & 0x80)) memset(toGuest.back().data(), 0xFF, 6);
}

void NetStack::dns(uint32_t, uint16_t sport, const uint8_t* p, size_t n) {
    if (n < 17) return;
    // One question: name, type, class.
    size_t i = 12;
    std::string name;
    while (i < n && p[i]) {
        size_t l = p[i];
        if (l & 0xC0 || i + 1 + l > n) return;
        if (!name.empty()) name += '.';
        name.append(reinterpret_cast<const char*>(p + i + 1), l);
        i += 1 + l;
    }
    if (i + 5 > n) return;
    uint16_t qtype = rd16(p + i + 1);
    size_t qend = i + 5;
    auto d = std::make_shared<Dns>();
    d->sport = sport;
    d->query.assign(p, p + qend);
    d->started = nowSec();
    if (qtype != 1 || name.empty()) { d->done = true; }
    else {
        std::thread([d, name]() {
            addrinfo hints{}; hints.ai_family = AF_INET; hints.ai_socktype = SOCK_STREAM;
            addrinfo* res = nullptr;
            if (getaddrinfo(name.c_str(), nullptr, &hints, &res) == 0) {
                for (addrinfo* a = res; a; a = a->ai_next)
                    if (a->ai_family == AF_INET) d->addrs.push_back(ntohl(reinterpret_cast<sockaddr_in*>(a->ai_addr)->sin_addr.s_addr));
                freeaddrinfo(res);
            } else d->failed = true;
            d->done = true;
        }).detach();
    }
    dnss.push_back(d);
}

void NetStack::tcp(const uint8_t* ip, const uint8_t* p, size_t n) {
    if (n < 20) return;
    uint32_t dst = rd32(ip + 16);
    uint16_t sport = rd16(p), dport = rd16(p + 2);
    uint32_t seq = rd32(p + 4), ack = rd32(p + 8);
    size_t hl = size_t(p[12] >> 4) * 4;
    uint8_t fl = p[13];
    uint16_t win = rd16(p + 14);
    if (hl < 20 || hl > n) return;
    const uint8_t* data = p + hl; size_t dn = n - hl;
    enum { FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16 };

    size_t idx = tcps.size();
    for (size_t i = 0; i < tcps.size(); i++)
        if (tcps[i]->gport == sport && tcps[i]->rip == dst && tcps[i]->rport == dport) { idx = i; break; }

    if (idx == tcps.size()) {
        if (fl & RST) return;
        if (!(fl & SYN) || (fl & ACK)) {
            // Not a connection we know: reset it.
            emitTcp(dst, dport, GUEST, sport, (fl & ACK) ? ack : 0, seq + uint32_t(dn) + ((fl & SYN) ? 1 : 0) + ((fl & FIN) ? 1 : 0),
                    uint8_t(RST | ((fl & ACK) ? 0 : ACK)), 0, nullptr, 0);
            return;
        }
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) return;
        nonBlocking(fd);
        sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(dport); a.sin_addr.s_addr = htonl(hostAddr(dst));
        int r = connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a);
        if (r != 0 && errno != EINPROGRESS) {
            ::close(fd);
            emitTcp(dst, dport, GUEST, sport, 0, seq + 1, RST | ACK, 0, nullptr, 0);
            return;
        }
        auto c = std::make_unique<Tcp>();
        c->fd = fd; c->gport = sport; c->rip = dst; c->rport = dport;
        c->rcvNxt = seq + 1;
        c->guestWin = win;
        // MSS option
        for (size_t o = 20; o + 1 < hl;) {
            uint8_t k = p[o];
            if (k == 0) break;
            if (k == 1) { o++; continue; }
            if (k == 2 && o + 3 < hl) c->mss = std::min<uint32_t>(rd16(p + o + 2), 1460);
            o += std::max<size_t>(2, p[o + 1]);
        }
        c->iss = uint32_t(nowSec() * 250000.0) * 2654435761u;
        c->sndUna = c->sndNxt = c->iss;
        c->state = Tcp::CONNECTING;
        c->lastActive = nowSec();
        tcps.push_back(std::move(c));
        return;
    }

    Tcp& c = *tcps[idx];
    c.lastActive = nowSec();
    if (fl & RST) { closeTcp(idx); return; }
    if (c.state == Tcp::CONNECTING) return;              // the guest repeating its SYN
    if (c.state == Tcp::SYNACK_SENT && (fl & SYN)) {     // our SYN-ACK went missing
        emitTcp(c.rip, c.rport, GUEST, c.gport, c.iss, c.rcvNxt, SYN | ACK, 32768, nullptr, 0, true);
        return;
    }
    if (c.state == Tcp::INBOUND_SYN) {
        if ((fl & SYN) && (fl & ACK) && ack == c.iss + 1) {
            c.rcvNxt = seq + 1; c.sndUna = c.sndNxt = c.iss + 1; c.guestWin = win;
            c.state = Tcp::ESTABLISHED;
            emitTcp(c.rip, c.rport, GUEST, c.gport, c.sndNxt, c.rcvNxt, ACK, 32768, nullptr, 0);
        }
        return;
    }
    if (fl & ACK) {
        if (c.state == Tcp::SYNACK_SENT && ack == c.iss + 1) { c.state = Tcp::ESTABLISHED; c.sndUna = c.iss + 1; }
        int32_t acked = int32_t(ack - c.sndUna);
        int32_t ahead = int32_t(c.sndNxt - ack);
        if (acked > 0 && ahead >= 0) {
            size_t dataAcked = std::min<size_t>(size_t(acked), c.out.size());
            c.out.erase(c.out.begin(), c.out.begin() + long(dataAcked));
            c.sndUna = ack;
            c.retries = 0;
            c.lastSend = nowSec();
        }
        c.guestWin = win;
    }
    if (c.state != Tcp::ESTABLISHED) return;
    if (dn || (fl & FIN)) {
        if (seq == c.rcvNxt) {
            size_t take = std::min(dn, size_t(65536) - std::min(c.toHost.size(), size_t(65536)));
            c.toHost.insert(c.toHost.end(), data, data + take);
            c.rcvNxt += uint32_t(take);
            if ((fl & FIN) && take == dn && !c.guestFin) { c.guestFin = true; c.rcvNxt++; }
        }
        uint32_t space = uint32_t(65536 - std::min(c.toHost.size(), size_t(65536)));
        emitTcp(c.rip, c.rport, GUEST, c.gport, c.sndNxt, c.rcvNxt, ACK, uint16_t(std::min<uint32_t>(space, 65535)), nullptr, 0);
    }
}

void NetStack::closeTcp(size_t i) {
    if (tcps[i]->fd >= 0) ::close(tcps[i]->fd);
    tcps.erase(tcps.begin() + long(i));
}

// ---------------------------------------------------------------- socket work

void NetStack::pollTcp(Tcp& c) {
    enum { FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16 };
    double t = nowSec();
    if (c.state == Tcp::CONNECTING) {
        if (!writable(c.fd)) return;
        int err = 0; socklen_t el = sizeof err;
        getsockopt(c.fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err) { emitTcp(c.rip, c.rport, GUEST, c.gport, 0, c.rcvNxt, RST | ACK, 0, nullptr, 0); c.hostEof = c.guestFin = true; c.state = Tcp::ESTABLISHED; c.fd = (::close(c.fd), -1); return; }
        c.state = Tcp::SYNACK_SENT;
        c.sndNxt = c.iss + 1;
        c.lastSend = t;
        emitTcp(c.rip, c.rport, GUEST, c.gport, c.iss, c.rcvNxt, SYN | ACK, 32768, nullptr, 0, true);
        return;
    }
    if (c.state == Tcp::INBOUND_SYN) {
        if (t - c.lastSend > 1.0 && c.retries < 5) {
            c.retries++; c.lastSend = t;
            emitTcp(c.rip, c.rport, GUEST, c.gport, c.iss, 0, SYN, 32768, nullptr, 0, true);
        }
        return;
    }
    if (c.state == Tcp::SYNACK_SENT) {
        if (t - c.lastSend > 1.0) { c.lastSend = t; emitTcp(c.rip, c.rport, GUEST, c.gport, c.iss, c.rcvNxt, SYN | ACK, 32768, nullptr, 0, true); }
        return;
    }
    if (c.fd < 0) return;
    // Guest -> far end
    if (!c.toHost.empty()) {
        ssize_t w = ::send(c.fd, c.toHost.data(), c.toHost.size(), MSG_NOSIGNAL);
        if (w > 0) {
            bool wasFull = c.toHost.size() >= 32768;
            c.toHost.erase(c.toHost.begin(), c.toHost.begin() + w);
            // Tell the guest there's room again.
            if (wasFull) emitTcp(c.rip, c.rport, GUEST, c.gport, c.sndNxt, c.rcvNxt, ACK, 32768, nullptr, 0);
        } else if (w < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            emitTcp(c.rip, c.rport, GUEST, c.gport, c.sndNxt, c.rcvNxt, RST | ACK, 0, nullptr, 0);
            ::close(c.fd); c.fd = -1; c.hostEof = c.guestFin = true; c.finSent = true; c.sndUna = c.sndNxt;
            return;
        }
    }
    if (c.guestFin && c.toHost.empty() && !c.shutWr) { shutdown(c.fd, SHUT_WR); c.shutWr = true; }
    // Far end -> guest
    if (!c.hostEof && c.out.size() < 65536 && readable(c.fd)) {
        uint8_t buf[16384];
        ssize_t r = recv(c.fd, buf, std::min<size_t>(sizeof buf, 65536 - c.out.size()), 0);
        if (r > 0) c.out.insert(c.out.end(), buf, buf + r);
        else if (r == 0) c.hostEof = true;
        else if (errno != EAGAIN && errno != EWOULDBLOCK) {
            emitTcp(c.rip, c.rport, GUEST, c.gport, c.sndNxt, c.rcvNxt, RST | ACK, 0, nullptr, 0);
            ::close(c.fd); c.fd = -1; c.hostEof = c.guestFin = true; c.finSent = true; c.sndUna = c.sndNxt;
            return;
        }
    }
    // Retransmit what wasn't acknowledged.
    uint32_t inFlight = c.sndNxt - c.sndUna;
    if (inFlight && t - c.lastSend > 0.6) {
        c.sndNxt = c.sndUna;
        if (c.finSent && c.out.empty()) c.finSent = false;
        else if (c.finSent) c.finSent = false;
        c.retries++;
        if (c.retries > 12) { emitTcp(c.rip, c.rport, GUEST, c.gport, c.sndUna, c.rcvNxt, RST | ACK, 0, nullptr, 0); ::close(c.fd); c.fd = -1; c.hostEof = c.guestFin = c.finSent = true; return; }
    }
    // Send new data within the guest's window.
    for (int segs = 0; segs < 8; segs++) {
        size_t sent = c.sndNxt - c.sndUna;
        if (sent > c.out.size()) sent = c.out.size();
        size_t avail = c.out.size() - sent;
        if (!avail) break;
        uint32_t win = c.guestWin;
        if (inFlight >= win && win) break;
        size_t room = win > (c.sndNxt - c.sndUna) ? win - (c.sndNxt - c.sndUna) : 0;
        if (!room) break;
        size_t len = std::min(std::min(avail, size_t(c.mss)), room);
        emitTcp(c.rip, c.rport, GUEST, c.gport, c.sndNxt, c.rcvNxt, ACK | PSH, 32768, c.out.data() + sent, len);
        c.sndNxt += uint32_t(len);
        c.lastSend = t;
        inFlight = c.sndNxt - c.sndUna;
    }
    if (c.hostEof && !c.finSent && c.sndNxt - c.sndUna == c.out.size()) {
        emitTcp(c.rip, c.rport, GUEST, c.gport, c.sndNxt, c.rcvNxt, FIN | ACK, 32768, nullptr, 0);
        c.sndNxt++;
        c.finSent = true;
        c.lastSend = t;
    }
}

void NetStack::poll() {
    double t = nowSec();
    // TCP
    for (size_t i = 0; i < tcps.size();) {
        Tcp& c = *tcps[i];
        pollTcp(c);
        bool finished = c.finSent && c.guestFin && c.toHost.empty() && c.sndUna == c.sndNxt;
        bool stale = t - c.lastActive > (c.state == Tcp::ESTABLISHED ? 7200.0 : 75.0);
        if (finished || stale || (c.fd < 0 && c.sndUna == c.sndNxt)) closeTcp(i); else i++;
    }
    // New connections from outside.
    for (auto& l : listeners) {
        int fd = accept(l.fd, nullptr, nullptr);
        if (fd < 0) continue;
        nonBlocking(fd);
        auto c = std::make_unique<Tcp>();
        c->fd = fd; c->gport = uint16_t(l.guestPort); c->rip = GATEWAY; c->rport = nextPort++;
        if (nextPort > 60000) nextPort = 40000;
        c->state = Tcp::INBOUND_SYN;
        c->iss = uint32_t(t * 250000.0) * 2654435761u;
        c->sndUna = c->sndNxt = c->iss;
        c->lastSend = t; c->lastActive = t;
        emitTcp(c->rip, c->rport, GUEST, c->gport, c->iss, 0, 2, 32768, nullptr, 0, true);
        tcps.push_back(std::move(c));
    }
    // UDP
    for (size_t i = 0; i < udps.size();) {
        Udp& u = *udps[i];
        for (int k = 0; k < 16; k++) {
            uint8_t buf[2048];
            sockaddr_in a{}; socklen_t al = sizeof a;
            ssize_t r = recvfrom(u.fd, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&a), &al);
            if (r <= 0) break;
            u.lastActive = t;
            emitUdp(guestAddr(ntohl(a.sin_addr.s_addr)), ntohs(a.sin_port), GUEST, u.gport, buf, size_t(r));
        }
        if (t - u.lastActive > 120.0) { ::close(u.fd); udps.erase(udps.begin() + long(i)); } else i++;
    }
    // DNS answers
    for (size_t i = 0; i < dnss.size();) {
        auto& d = *dnss[i];
        if (!d.done) { if (t - d.started > 10) { dnss.erase(dnss.begin() + long(i)); continue; } i++; continue; }
        std::vector<uint8_t> r = d.query;
        r[2] = 0x81; r[3] = uint8_t(d.failed ? 0x83 : 0x80);   // response, recursion available, NXDOMAIN on failure
        wr16(&r[4], 1); wr16(&r[6], uint16_t(d.addrs.size())); wr16(&r[8], 0); wr16(&r[10], 0);
        for (uint32_t a : d.addrs) {
            uint8_t rr[16] = { 0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4 };
            wr32(rr + 12, a);
            r.insert(r.end(), rr, rr + 16);
        }
        emitUdp(DNS, 53, GUEST, d.sport, r.data(), r.size());
        dnss.erase(dnss.begin() + long(i));
    }
    // Ping replies
    for (size_t i = 0; i < pings.size();) {
        Ping& pg = *pings[i];
        uint8_t buf[2048];
        ssize_t r = recv(pg.fd, buf, sizeof buf, 0);
        if (r >= 8 && buf[0] == 0) {
            std::vector<uint8_t> e(8 + pg.payload.size());
            e[0] = 0; e[1] = 0; wr16(&e[4], pg.id); wr16(&e[6], pg.seq);
            memcpy(&e[8], pg.payload.data(), pg.payload.size());
            wr16(&e[2], fold(sum16(e.data(), e.size())));
            emitIp(1, pg.dst, GUEST, e.data(), e.size());
            ::close(pg.fd); pings.erase(pings.begin() + long(i)); continue;
        }
        if (t - pg.started > 5) { ::close(pg.fd); pings.erase(pings.begin() + long(i)); continue; }
        i++;
    }
    // Don't let a guest that stopped listening fill memory.
    while (toGuest.size() > 512) toGuest.pop_front();
}
