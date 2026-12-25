// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Data packets on their way to AUN machines, sent until they're acknowledged.
//
// The sender on the virtual Econet has had its own acknowledgement already
// (it can't be kept waiting that long), so getting the packet there is up to
// us. BeebEm, for one, drops what comes while it's in the middle of something
// else, without a word, and forgets a delivery its computer wasn't listening
// for after a quarter of a second. One packet at a time goes to each machine:
// Econet can't do more, and BeebEm hears no more.
#pragma once
#include <chrono>
#include <cstdint>
#include <deque>
#include <map>
#include <vector>

class AunOutbox {
public:
    struct Packet { uint8_t from, port, ctrl; uint32_t ip; uint16_t udpPort; uint32_t seq; std::vector<uint8_t> data; };
    static constexpr int RESEND = 300, AFTER_NAK = 100, GIVE_UP = 6000;      // milliseconds
    static constexpr size_t MOST = 64;

    static int64_t clock() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

    // send(packet) puts it on the network.
    template <class F> void add(Packet p, int64_t now, F send) {
        auto& q = to[key(p.ip, p.udpPort)];
        if (q.size() >= MOST) return;
        q.push_back({std::move(p), 0, 0});
        if (q.size() == 1) go(q.front(), now, send);
    }
    // An ACK or NAK came: the next packet goes at once, or this one again in a moment.
    template <class F> void answer(uint32_t ip, uint16_t udpPort, uint32_t seq, bool ok, int64_t now, F send) {
        auto it = to.find(key(ip, udpPort));
        if (it == to.end() || it->second.front().p.seq != seq) return;       // late, for one sent twice
        if (!ok) { it->second.front().again = now + AFTER_NAK; return; }
        it->second.pop_front();
        if (it->second.empty()) to.erase(it); else go(it->second.front(), now, send);
    }
    template <class F> void tick(int64_t now, F send) {
        for (auto it = to.begin(); it != to.end();) {
            Going& g = it->second.front();
            if (now - g.first >= GIVE_UP) { it = to.erase(it); continue; }   // it's gone: what follows is no use to it either
            if (now >= g.again) { g.again = now + RESEND; send(g.p); }
            ++it;
        }
    }
    void clear() { to.clear(); }
    bool empty() const { return to.empty(); }

private:
    struct Going { Packet p; int64_t first, again; };
    std::map<uint64_t, std::deque<Going>> to;                                // never an empty queue
    static uint64_t key(uint32_t ip, uint16_t port) { return uint64_t(ip) << 16 | port; }
    template <class F> static void go(Going& g, int64_t now, F send) { g.first = now; g.again = now + RESEND; send(g.p); }
};

// What each machine sent last that was delivered: a machine that missed our
// acknowledgement sends the packet again, and must get the acknowledgement
// again, not have its data delivered twice.
class AunDelivered {
public:
    void note(uint8_t station, uint8_t dst, uint32_t seq, uint8_t port, const std::vector<uint8_t>& d, int64_t now) { last[uint16_t(station << 8 | dst)] = {seq, port, d, now}; }
    bool had(uint8_t station, uint8_t dst, uint32_t seq, uint8_t port, const std::vector<uint8_t>& d, int64_t now) const {
        auto it = last.find(uint16_t(station << 8 | dst));
        return it != last.end() && it->second.seq == seq && it->second.port == port && now - it->second.at < 10000 && it->second.data == d;
    }
    void clear() { last.clear(); }
private:
    struct One { uint32_t seq; uint8_t port; std::vector<uint8_t> data; int64_t at; };
    std::map<uint16_t, One> last;
};
