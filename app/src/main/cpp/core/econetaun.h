// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Acorn Universal Networking (AUN): Econet over UDP, as RISC OS, BeebEm,
// b-em, the Pi Econet Bridge and others speak it. The gateway stands in for
// the remote stations on the virtual Econet: a frame for one of them goes out
// as a UDP packet (an 8-byte AUN header and the data), and packets that come
// in are delivered with the four-way handshake to the computer here (or, for
// the file server port &99, to the built-in file server).
//
// Each remote station is an IP address and port. Stations that send to us
// are learnt automatically (their station number is the last part of their
// IPv4 address).
#pragma once
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>
#include "econet.h"

class EconetAun : public EconetStation {
public:
    struct Host { uint8_t station; std::string addr; uint16_t port; };
    ~EconetAun() override { stop(); }

    // Listen on a UDP port (32768 is AUN's) for the computer here (local) and
    // the file server (fs, 0 = none). Returns false if the port can't be opened.
    bool start(uint16_t port, uint8_t local, uint8_t fs, const std::vector<Host>& hosts);
    void stop();
    bool running() const { return sock >= 0; }

    // Stands in for every remote station: econetReceive filters by destination.
    uint8_t econetId() const override { return sock >= 0 ? 0xFF : 0; }
    void econetReceive(const std::vector<uint8_t>& f) override;
    void econetTick(int cycles) override;
    bool selfClocked() const override { return false; }

private:
    struct Addr { uint32_t ip; uint16_t port; };   // network byte order
    int sock = -1;
    uint8_t local = 0, fs = 0;
    std::map<uint8_t, Addr> remote;                  // station -> address
    uint32_t seq = 0;
    int pollTimer = 0;

    // A frame from here to a remote station: its scout, then the data.
    struct Out { bool waiting = false; uint8_t ctrl = 0, port = 0, dst = 0; int timer = 0; };
    std::map<uint8_t, Out> out;                      // by the sending (local) station
    // A packet from a remote station, delivered to a station here.
    struct In { uint8_t from, to, ctrl, port; std::vector<uint8_t> data; uint32_t seq; Addr reply; };
    std::deque<In> inq;
    enum { IN_IDLE, IN_SCOUT, IN_DATA } inState = IN_IDLE;
    int inTimer = 0, inTries = 0;

    void poll();
    void sendUdp(const Addr& a, uint8_t type, uint8_t port, uint8_t ctrl, uint32_t s, const uint8_t* data, size_t n);
    void startIn();
    void finishIn(bool ok);
};
