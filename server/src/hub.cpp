// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "hub.h"
#include "platform.h"
#include "wire.h"
#include "../../app/src/main/cpp/core/sockets.h"
#include <cstdlib>
#include <cstring>
#include <ctime>

// AUN packet types
static constexpr uint8_t AUN_BCAST = 1, AUN_DATA = 2, AUN_ACK = 3, AUN_NAK = 4, AUN_IMM = 5, AUN_IMMREP = 6;
static constexpr uint8_t AUN_RAW = 0x80;      // a whole frame (Amcom E-Net): RetroBeeb's own
static constexpr int ACK_TIMEOUT = 40000, TRIES = 20, POLL = 200;
// How long (in 2 MHz cycles) an answer takes: a real station's turnaround.
static constexpr int ANSWER = 2000;
static constexpr int QUIET = 3000;                            // between one exchange and the next
static constexpr long long DYNAMIC_LIFE = 3600;      // a dynamic station is freed after an hour's silence

static long long unixNow() { return (long long)time(nullptr); }

static std::string addrText(uint32_t ip, uint16_t port) {
    uint32_t h = ntohl(ip);
    char b[40];
    snprintf(b, sizeof b, "%u.%u.%u.%u:%u", h >> 24, (h >> 16) & 255, (h >> 8) & 255, h & 255, ntohs(port));
    return b;
}

NetHub::NetHub() {
    Econet::net().attach(this);
    trace = getenv("RB_TRACE") != nullptr;
    if (trace && getenv("RB_TRACE")[0] == '2') Econet::net().trace = 1;
}

NetHub::~NetHub() {
    Econet::net().detach(this);
    closeWire();
    for (auto& kv : listeners) sock::close(kv.second);
}

void NetHub::note(const std::string& e) {
    time_t t = time(nullptr);
    struct tm lt;
    plat::localTime(t, lt);
    char b[16];
    strftime(b, sizeof b, "%H:%M:%S ", &lt);
    events.push_back(b + e);
    while (events.size() > 200) events.pop_front();
}

void NetHub::heard(uint8_t stn, const std::string& where, bool in) {
    Seen& s = stats[stn];
    if (s.where.empty() || where != "here") s.where = where;
    long long now = unixNow();
    if (where != "here" && (s.lastHeard == 0 || now - s.lastHeard > 3600)) {
        std::string what = where == "wire" ? " on the Econet" : s.name.empty() ? " over AUN" : " (" + s.name + ") over AUN";
        note("Station " + std::to_string(stn) + what + " is talking");
    }
    s.lastHeard = now;
    if (in) s.packetsIn++; else s.packetsOut++;
}

void NetHub::configure(const std::set<uint8_t>& loc, const std::vector<Exposed>& exposed,
                       const std::vector<Remote>& remotes, int dynamicFrom, int dynamicTo) {
    std::lock_guard<std::recursive_mutex> g(Econet::net().lock());
    std::lock_guard<std::recursive_mutex> g2(m);
    local = loc;
    for (uint8_t s : local) { stats[s].where = "here"; }
    // Listeners: close the ones no longer wanted, open the new ones.
    std::map<uint8_t, uint16_t> want;
    for (auto& e : exposed) want[e.station] = e.port ? e.port : uint16_t(10000 + e.station);
    for (auto it = listeners.begin(); it != listeners.end();) {
        auto w = want.find(it->first);
        if (w == want.end() || w->second != listenPort[it->first]) {
            sock::close(it->second);
            listenPort.erase(it->first);
            it = listeners.erase(it);
        } else ++it;
    }
    portErr.clear();
    for (auto& kv : want) {
        if (listeners.count(kv.first)) continue;
        int s = sock::open(AF_INET, SOCK_DGRAM, 0);
        if (s < 0) continue;
        // (No SO_REUSEADDR: it lets two programs share a UDP port, and only one hears the answers.)
        sock::setOpt(s, SOL_SOCKET, SO_BROADCAST, 1);
        sockaddr_in a{};
        a.sin_family = AF_INET; a.sin_port = htons(kv.second); a.sin_addr.s_addr = htonl(INADDR_ANY);
        if (sock::bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
            sock::close(s);
            portErr.push_back("Station " + std::to_string(kv.first) + ": UDP port " + std::to_string(kv.second) + " is in use");
            note(portErr.back());
            continue;
        }
        sock::nonBlocking(s);
        listeners[kv.first] = s;
        listenPort[kv.first] = kv.second;
    }
    // The AUN stations listed (dynamic ones still in use are kept).
    std::map<uint8_t, Addr> keep;
    for (uint8_t d : dynamicStations) if (remote.count(d)) keep[d] = remote[d];
    remote.clear(); remoteName.clear();
    for (const auto& r : remotes) {
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
        if (getaddrinfo(r.host.c_str(), nullptr, &hints, &res) != 0 || !res) {
            note("Station " + std::to_string(r.station) + ": can't find " + r.host);
            continue;
        }
        uint32_t ip = reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr.s_addr;
        freeaddrinfo(res);
        remote[r.station] = {ip, htons(r.port ? r.port : 32768)};
        remoteName[r.station] = r.name;
        Seen& s = stats[r.station];
        s.where = "aun"; s.addr = r.host + ":" + std::to_string(r.port ? r.port : 32768); s.name = r.name; s.dynamic = false;
    }
    dynFrom = dynamicFrom; dynTo = dynamicTo;
    for (auto& kv : keep) if (!remote.count(kv.first) && kv.first >= dynFrom && kv.first <= dynTo) remote[kv.first] = kv.second;
    for (auto it = dynamicStations.begin(); it != dynamicStations.end();)
        if (!remote.count(*it)) it = dynamicStations.erase(it); else ++it;
    // Forget the AUN stations that have gone from the list.
    for (auto it = stats.begin(); it != stats.end();) {
        if (it->second.where == "aun" && !remote.count(it->first)) it = stats.erase(it);
        else if (it->second.where == "here" && !local.count(it->first)) it = stats.erase(it);
        else ++it;
    }
    updateWireStations();
}

bool NetHub::openWire(const std::string& device, double period, double mark, std::string& err) {
    std::lock_guard<std::recursive_mutex> g(m);
    closeWire();
    if (device.empty()) return true;
    auto* w = new WireLink;
    if (!w->open(device, err)) { delete w; note("Econet HAT: " + err); return false; }
    wire = w;
    if (period > 0 && mark > 0) wire->setClock(period, mark);
    updateWireStations();
    note("Econet HAT connected (" + device + ")");
    return true;
}

void NetHub::closeWire() {
    std::lock_guard<std::recursive_mutex> g(m);
    if (wire) { delete wire; wire = nullptr; note("Econet HAT disconnected"); }
}

bool NetHub::wireOpen() const { std::lock_guard<std::recursive_mutex> g(m); return wire != nullptr; }
std::string NetHub::wireStatus() const {
    std::lock_guard<std::recursive_mutex> g(m);
    return wire ? wire->status() : "Not connected";
}

// The module answers on the wire for every station that isn't on it: ours and AUN's.
void NetHub::updateWireStations() {
    if (!wire) return;
    std::vector<uint8_t> st(local.begin(), local.end());
    for (auto& kv : remote) st.push_back(kv.first);
    for (int d = dynFrom; dynFrom && d <= dynTo; d++) st.push_back(uint8_t(d));
    wire->setStations(st);
}

bool NetHub::isWire(uint8_t stn) const {
    return wire && !local.count(stn) && !remote.count(stn) && stn != 0 && stn != 0xFF;
}

std::map<uint8_t, NetHub::Seen> NetHub::seen() const { std::lock_guard<std::recursive_mutex> g(m); return stats; }
std::vector<std::string> NetHub::log() const { std::lock_guard<std::recursive_mutex> g(m); return {events.begin(), events.end()}; }
std::vector<std::string> NetHub::portErrors() const { std::lock_guard<std::recursive_mutex> g(m); return portErr; }

int NetHub::socketFor(uint8_t station) {
    auto it = listeners.find(station);
    if (it != listeners.end()) return it->second;
    return listeners.empty() ? -1 : listeners.begin()->second;
}

void NetHub::sendUdp(uint8_t fromStation, const Addr& a, uint8_t type, uint8_t port, uint8_t ctrl, uint32_t s,
                     const uint8_t* data, size_t n) {
    int sk = socketFor(fromStation);
    if (sk < 0) return;
    std::vector<uint8_t> p = {type, port, uint8_t(ctrl & 0x7F), 0,
                              uint8_t(s), uint8_t(s >> 8), uint8_t(s >> 16), uint8_t(s >> 24)};
    if (n) p.insert(p.end(), data, data + n);
    if (trace) {
        std::string h;
        for (size_t i = 0; i < p.size() && i < 40; i++) { char b[4]; snprintf(b, sizeof b, " %02X", p[i]); h += b; }
        fprintf(stderr, "aun out %d -> %s:%s%s (%zu)\n", fromStation, addrText(a.ip, a.port).c_str(), h.c_str(), p.size() > 40 ? " ..." : "", p.size());
    }
    sockaddr_in to{};
    to.sin_family = AF_INET; to.sin_addr.s_addr = a.ip; to.sin_port = a.port;
    sock::sendTo(sk, p.data(), p.size(), reinterpret_cast<sockaddr*>(&to), sizeof to);
}

// Data for an AUN machine, sent until it says it has it.
void NetHub::resend(const AunOutbox::Packet& p) {
    Addr a; a.ip = p.ip; a.port = p.udpPort;
    sendUdp(p.from, a, AUN_DATA, p.port, p.ctrl, p.seq, p.data.data(), p.data.size());
}
void NetHub::sendData(uint8_t fromStation, const Addr& a, uint8_t port, uint8_t ctrl, const uint8_t* data, size_t n) {
    outbox.add({fromStation, port, ctrl, a.ip, a.port, seq += 4, std::vector<uint8_t>(data, data + n)}, AunOutbox::clock(),
               [this](const AunOutbox::Packet& p) { resend(p); });
}

// Which station sent this: a listed one, else a dynamic one (allocated now).
uint8_t NetHub::stationFor(const Addr& a) {
    for (auto& kv : remote) if (kv.second.ip == a.ip && kv.second.port == a.port) return kv.first;
    if (!dynFrom) return 0;
    long long now = unixNow();
    for (int d = dynFrom; d <= dynTo; d++) {                  // a free number, or one unused for an hour
        uint8_t s = uint8_t(d);
        if (local.count(s)) continue;
        bool free = !remote.count(s) || (dynamicStations.count(s) && now - dynamicUsed[s] > DYNAMIC_LIFE);
        if (!free) continue;
        remote[s] = a;
        dynamicStations.insert(s);
        dynamicUsed[s] = now;
        Seen& st = stats[s];
        st = Seen();
        st.where = "aun"; st.addr = addrText(a.ip, a.port); st.dynamic = true; st.name = "Dynamic";
        note("Station " + std::to_string(s) + " given to " + st.addr);
        updateWireStations();
        return s;
    }
    return 0;
}

// ---------------------------------------------------------------- frames on the virtual wire

void NetHub::econetReceiveFrom(EconetStation* from, const std::vector<uint8_t>& f) {
    std::lock_guard<std::recursive_mutex> g(m);
    if (from && from == rawSource) {                          // E-Net: to the E-Net machines, whole
        long long now = unixNow();
        for (auto it = rawPeers.begin(); it != rawPeers.end();) {
            if (now - it->second > 3600) { it = rawPeers.erase(it); continue; }
            Addr a = {uint32_t(it->first >> 16), uint16_t(it->first & 0xFFFF)};
            sendUdp(rawStation, a, AUN_RAW, 0, 0, seq += 4, f.data(), f.size());
            ++it;
        }
        return;
    }
    econetReceive(f);
}

void NetHub::econetReceive(const std::vector<uint8_t>& f) {
    std::lock_guard<std::recursive_mutex> g(m);
    if (f.size() < 4) return;
    quiet = QUIET;
    uint8_t dst = f[0], src = f[2];
    // Acknowledgements for a delivery to a station here.
    if (f.size() == 4 && inState != IN_IDLE && !inq.empty() && src == inq.front().to && dst == inq.front().from) {
        if (inState == IN_SCOUT) {
            std::vector<uint8_t> d = {inq.front().to, 0, inq.front().from, 0};
            d.insert(d.end(), inq.front().data.begin(), inq.front().data.end());
            // Patiently: the MDFS reads slowly while it's writing to its hard
            // disc, and calling again before it answers confuses it.
            inState = IN_DATA; inTimer = ACK_TIMEOUT * 2 + int(d.size()) * 300;
            sendLater(d, ANSWER);
        } else finishIn(true);
        return;
    }
    if (local.count(dst)) return;                             // between stations here: nothing to do
    if (!local.count(src)) return;                            // (our own frames, played back)
    if (dst == 0xFF) {                                        // a broadcast: to everyone
        if (f.size() >= 6) {
            for (auto& kv : remote) sendUdp(src, kv.second, AUN_BCAST, f[5], f[4], seq += 4, f.data() + 6, f.size() - 6);
            if (wire) toWire(src, 0xFF, AUN_BCAST, f[5], f[4], seq += 4, f.data() + 6, f.size() - 6, Addr(), false);
            heard(src, "here", false);
        }
        return;
    }
    bool toRemote = remote.count(dst) != 0, onWire = isWire(dst);
    if (!toRemote && !onWire) return;                         // nobody there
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
    if (o.waiting && o.dst == dst) {                       // the data frame: send it on
        o.waiting = false;
        if (toRemote) sendData(src, remote[dst], o.port, o.ctrl, f.data() + 4, f.size() - 4);
        else toWire(src, dst, AUN_DATA, o.port, o.ctrl, seq += 4, f.data() + 4, f.size() - 4, Addr(), false);
        heard(src, "here", false);
        heard(dst, toRemote ? "aun" : "wire", false);
        sendLater({src, f[3], dst, 0}, ANSWER);               // its acknowledgement
        return;
    }
    if (f.size() >= 6 && (f[4] & 0x80)) {                     // a scout
        if (f[5] == 0) {                                      // an immediate operation: no handshake
            if (toRemote) sendUdp(src, remote[dst], AUN_IMM, 0, f[4], seq += 4, f.data() + 6, f.size() - 6);
            else toWire(src, dst, AUN_IMM, 0, f[4], seq += 4, f.data() + 6, f.size() - 6, Addr(), false);
            return;
        }
        o.waiting = true; o.dst = dst; o.ctrl = f[4]; o.port = f[5]; o.timer = ACK_TIMEOUT * 5;
        sendLater({src, f[3], dst, 0}, ANSWER);               // the far end is "listening"
    }
}

void NetHub::toWire(uint8_t src, uint8_t dst, uint8_t type, uint8_t port, uint8_t ctrl, uint32_t s,
                    const uint8_t* data, size_t n, Addr replyTo, bool ackBack) {
    if (!wire) return;
    WireLink::Packet p;
    p.dst = dst; p.src = src; p.type = type; p.port = port; p.ctrl = ctrl; p.seq = s;
    if (n) p.data.assign(data, data + n);
    // The tag says where an AUN acknowledgement goes when it's done.
    p.tag = ackBack ? (uint64_t(replyTo.ip) << 32 | uint64_t(replyTo.port) << 16 | 1) : 0;
    wire->send(p);
}

// ---------------------------------------------------------------- packets from AUN and the wire

void NetHub::econetTick(int cycles) {
    std::lock_guard<std::recursive_mutex> g(m);
    for (auto it = later.begin(); it != later.end();) {
        if ((it->timer -= cycles) <= 0) { quiet = QUIET; auto f = std::move(it->f); it = later.erase(it); Econet::net().transmit(this, f); }
        else ++it;
    }
    for (auto& kv : out) if (kv.second.waiting && (kv.second.timer -= cycles) <= 0) kv.second.waiting = false;
    if ((pollTimer -= cycles) <= 0) { pollTimer = POLL; poll(); pollWire(); if (!outbox.empty()) outbox.tick(AunOutbox::clock(), [this](const AunOutbox::Packet& p) { resend(p); }); }
    if (inState != IN_IDLE && (inTimer -= cycles) <= 0) {
        if (++inTries >= TRIES) finishIn(false);
        else inState = IN_IDLE;                               // try again
    }
    // Only while the line is free: a delivery begun in the middle of a
    // station's own exchange is heard in place of its acknowledgement, and
    // the station sends the whole thing again.
    if (quiet > 0) quiet -= cycles;
    bool busy = quiet > 0 || !later.empty();
    for (auto& kv : out) busy = busy || kv.second.waiting;
    if (inState == IN_IDLE && !busy) startIn();
}

void NetHub::poll() {
    static uint8_t buf[32768];
    for (auto& kv : listeners) {
        uint8_t to = kv.first;
        for (int k = 0; k < 16; k++) {
            sockaddr_in from{};
            socklen_t fl = sizeof from;
            long n = sock::recvFrom(kv.second, buf, sizeof buf, reinterpret_cast<sockaddr*>(&from), &fl);
            if (n < 8) break;
            Addr a = {from.sin_addr.s_addr, from.sin_port};
            if (trace) {
                std::string h;
                for (long i = 0; i < n && i < 40; i++) { char b[4]; snprintf(b, sizeof b, " %02X", buf[i]); h += b; }
                fprintf(stderr, "aun in  %s -> %d:%s%s (%ld)\n", addrText(a.ip, a.port).c_str(), to, h.c_str(), n > 40 ? " ..." : "", n);
            }
            uint8_t type = buf[0], port = buf[1], ctrl = uint8_t(buf[2] | 0x80);
            uint32_t s = uint32_t(buf[4]) | uint32_t(buf[5]) << 8 | uint32_t(buf[6]) << 16 | uint32_t(buf[7]) << 24;
            if (type == AUN_ACK || type == AUN_NAK) {           // for one of our sends
                outbox.answer(a.ip, a.port, s, type == AUN_ACK, AunOutbox::clock(), [this](const AunOutbox::Packet& p) { resend(p); });
                continue;
            }
            if (type == AUN_RAW) {                            // E-Net: on to the wire, whole
                // Only on the E-Net server's own port: a client that knows several
                // stations on this machine sends its E-Net frames to each of them,
                // and the server must see each frame once.
                if (rawSource && n > 8 && to == rawStation) {
                    uint64_t key = uint64_t(a.ip) << 16 | a.port;
                    if (!rawPeers.count(key)) note("An E-Net station at " + addrText(a.ip, a.port) + " is talking");
                    rawPeers[key] = unixNow();
                    Econet::net().transmit(this, std::vector<uint8_t>(buf + 8, buf + n));
                }
                continue;
            }
            uint8_t station = stationFor(a);
            if (!station) {
                if (type == AUN_DATA) sendUdp(to, a, AUN_NAK, port, ctrl, s, nullptr, 0);
                continue;
            }
            if (dynamicStations.count(station)) dynamicUsed[station] = unixNow();
            heard(station, "aun", true);
            std::vector<uint8_t> data(buf + 8, buf + n);
            bool here = local.count(to) != 0;
            switch (type) {
            case AUN_DATA:
                if (here && delivered.had(station, to, s, port, data, AunOutbox::clock())) sendUdp(to, a, AUN_ACK, port, ctrl, s, nullptr, 0);   // our ACK got lost
                else if (here) {
                    bool dup = false;
                    for (auto& i : inq) if (i.from == station && i.seq == s) dup = true;
                    if (!dup && inq.size() < 64) inq.push_back({station, to, ctrl, port, data, s, false, a, to});
                } else if (isWire(to)) toWire(station, to, AUN_DATA, port, ctrl, s, data.data(), data.size(), a, true);
                else sendUdp(to, a, AUN_NAK, port, ctrl, s, nullptr, 0);
                break;
            case AUN_IMM:
                if (here) {
                    if ((ctrl & 0x7F) == 0x08) {              // machine type: a BBC Micro running NFS 3
                        uint8_t r[4] = {0x01, 0x00, 0x60, 0x03};
                        sendUdp(to, a, AUN_IMMREP, port, ctrl, s, r, 4);
                    }
                } else if (isWire(to)) toWire(station, to, AUN_IMM, port, ctrl, s, data.data(), data.size(), a, false);
                break;
            case AUN_IMMREP:
                if (isWire(to)) toWire(station, to, AUN_IMMREP, port, ctrl, s, data.data(), data.size(), a, false);
                break;
            case AUN_BCAST: {
                std::vector<uint8_t> fr = {0xFF, 0, station, 0, ctrl, port};
                fr.insert(fr.end(), data.begin(), data.end());
                Econet::net().transmit(this, fr);
                if (wire) toWire(station, 0xFF, AUN_BCAST, port, ctrl, s, data.data(), data.size(), Addr(), false);
                break;
            }
            default: break;
            }
        }
    }
}

void NetHub::pollWire() {
    if (!wire) return;
    WireLink::Result r;
    while (wire->result(r)) {                                 // a send from AUN finished: tell the sender
        if (!(r.tag & 1)) continue;
        Addr a = {uint32_t(r.tag >> 32), uint16_t(r.tag >> 16)};
        sendUdp(r.p.dst, a, r.ok ? AUN_ACK : AUN_NAK, r.p.port, r.p.ctrl, r.p.seq, nullptr, 0);
        if (!r.ok) note("Station " + std::to_string(r.p.dst) + " on the wire didn't answer");
    }
    WireLink::Packet p;
    while (wire->receive(p)) {
        heard(p.src, "wire", true);
        if (p.type == AUN_BCAST || p.dst == 0xFF) {
            std::vector<uint8_t> fr = {0xFF, 0, p.src, 0, p.ctrl, p.port};
            fr.insert(fr.end(), p.data.begin(), p.data.end());
            Econet::net().transmit(this, fr);
            for (auto& kv : remote) sendUdp(p.src, kv.second, AUN_BCAST, p.port, p.ctrl, p.seq, p.data.data(), p.data.size());
            continue;
        }
        if (local.count(p.dst)) {
            if (p.type == AUN_DATA && inq.size() < 64) inq.push_back({p.src, p.dst, p.ctrl, p.port, p.data, p.seq, true, Addr(), p.dst});
            continue;
        }
        auto r2 = remote.find(p.dst);
        if (r2 != remote.end()) {
            if (!listeners.count(p.src)) {                    // the wire station's own port, for the reply
                int s = sock::open(AF_INET, SOCK_DGRAM, 0);
                if (s >= 0) {
                    sockaddr_in a{};
                    a.sin_family = AF_INET; a.sin_port = htons(uint16_t(10000 + p.src)); a.sin_addr.s_addr = htonl(INADDR_ANY);
                    if (sock::bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0) {
                        sock::nonBlocking(s);
                        listeners[p.src] = s; listenPort[p.src] = uint16_t(10000 + p.src);
                    } else sock::close(s);
                }
            }
            if (p.type == AUN_DATA) sendData(p.src, r2->second, p.port, p.ctrl, p.data.data(), p.data.size());
            else sendUdp(p.src, r2->second, p.type, p.port, p.ctrl, p.seq, p.data.data(), p.data.size());
            heard(p.dst, "aun", false);
        }
    }
}

void NetHub::startIn() {
    if (inq.empty()) return;
    const In& i = inq.front();
    inState = IN_SCOUT; inTimer = ACK_TIMEOUT;
    Econet::net().transmit(this, {i.to, 0, i.from, 0, i.ctrl, i.port});
}

void NetHub::finishIn(bool ok) {
    const In& i = inq.front();
    if (ok && !i.fromWire) delivered.note(i.from, i.to, i.seq, i.port, i.data, AunOutbox::clock());
    if (!i.fromWire) sendUdp(i.replyFrom, i.reply, ok ? AUN_ACK : AUN_NAK, i.port, i.ctrl, i.seq, nullptr, 0);
    heard(i.to, "here", true);
    inq.pop_front();
    inState = IN_IDLE; inTries = 0;
}
