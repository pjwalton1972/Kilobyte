// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The server's network hub: one Econet joining
//   - the stations emulated here (Level 3's BBC, the built-in file server),
//     which are on the in-process virtual wire (Econet::net()),
//   - AUN stations: machines elsewhere that speak Econet over UDP (BeebEm,
//     b-em, Kilobyte, RISC OS, other bridges), each an address and port,
//   - the real Econet on a Pi Econet Bridge HAT (through the econet-gpio
//     kernel module, which does the four-way handshake on the wire).
//
// Each station here and on the wire that AUN stations may reach has a UDP
// port of its own (by default 10000 + station, as the Pi Econet Bridge
// numbers them), so one address serves many stations.
#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "../../app/src/main/cpp/core/aunoutbox.h"
#include "../../app/src/main/cpp/core/econet.h"

class WireLink;

class NetHub : public EconetStation {
public:
    struct Remote { uint8_t station; std::string host; uint16_t port; std::string name; };
    struct Exposed { uint8_t station; uint16_t port; };
    // What the admin page shows about a station.
    struct Seen {
        std::string where;                 // "here", "aun", "wire"
        std::string addr;                  // for AUN stations
        std::string name;
        bool dynamic = false;
        long long lastHeard = 0;           // unix time, 0 = never
        unsigned packetsIn = 0, packetsOut = 0;
    };

    NetHub();
    ~NetHub() override;

    // (Re)configure. local: the stations emulated here. exposed: the stations
    // here or on the wire that get a UDP port. dynamicFrom/To: station numbers
    // for AUN machines that aren't listed (0 = none).
    void configure(const std::set<uint8_t>& local, const std::vector<Exposed>& exposed,
                   const std::vector<Remote>& remotes, int dynamicFrom, int dynamicTo);
    // The HAT: device "" = none. period and mark of the network clock in
    // microseconds (0 = leave the clock as it is).
    bool openWire(const std::string& device, double period, double mark, std::string& err);
    void closeWire();
    bool wireOpen() const;
    std::string wireStatus() const;

    std::map<uint8_t, Seen> seen() const;
    std::vector<std::string> log() const;  // recent events
    std::vector<std::string> portErrors() const;

    // EconetStation: stands in for every station not emulated here.
    uint8_t econetId() const override { return 0xFF; }
    void econetReceive(const std::vector<uint8_t>& f) override;
    void econetReceiveFrom(EconetStation* from, const std::vector<uint8_t>& f) override;
    // Amcom's E-Net server here (its frames don't use Econet's addressing):
    // they cross AUN whole, in RetroBeeb's own packet type, to the machines
    // that have sent such frames (Kilobyte and RetroBeeb with the E-Net client).
    void setRawSource(EconetStation* s, uint8_t station) { std::lock_guard<std::recursive_mutex> g(m); rawSource = s; rawStation = station; }
    void econetTick(int cycles) override;
    bool selfClocked() const override { return false; }

private:
    struct Addr { uint32_t ip = 0; uint16_t port = 0; };   // network byte order
    mutable std::recursive_mutex m;
    std::set<uint8_t> local;
    std::map<uint8_t, int> listeners;                      // station -> socket
    std::map<uint8_t, uint16_t> listenPort;
    std::vector<std::string> portErr;
    std::map<uint8_t, Addr> remote;
    std::map<uint8_t, std::string> remoteName;
    std::set<uint8_t> dynamicStations;
    std::map<uint8_t, long long> dynamicUsed;
    int dynFrom = 0, dynTo = 0;
    std::map<uint8_t, Seen> stats;
    std::deque<std::string> events;
    uint32_t seq = 0;
    int pollTimer = 0;
    AunOutbox outbox;                                      // data on its way to AUN machines
    AunDelivered delivered;
    void sendData(uint8_t fromStation, const Addr& a, uint8_t port, uint8_t ctrl, const uint8_t* data, size_t n);
    void resend(const AunOutbox::Packet& p);
    WireLink* wire = nullptr;
    bool trace = false;
    EconetStation* rawSource = nullptr;
    uint8_t rawStation = 0;
    std::map<uint64_t, long long> rawPeers;                // ip<<16|port -> last heard                                    // RB_TRACE set: packets to stderr

    // A frame from here to a remote or wire station: the scout, then the data.
    struct Out { bool waiting = false; uint8_t ctrl = 0, port = 0, dst = 0; int timer = 0; };
    std::map<uint8_t, Out> out;                            // by sending station

    // A packet for a station here, delivered with the four-way handshake.
    struct In {
        uint8_t from, to, ctrl, port; std::vector<uint8_t> data; uint32_t seq;
        bool fromWire; Addr reply; uint8_t replyFrom;      // where the AUN ACK goes (and which listener sends it)
    };
    std::deque<In> inq;
    // Frames to put on the virtual wire after a moment, as a real station
    // answers: the stations here need the time to get ready for what follows.
    struct Later { std::vector<uint8_t> f; int timer; };
    std::deque<Later> later;
    void sendLater(const std::vector<uint8_t>& f, int cycles) { later.push_back({f, cycles}); }
    enum { IN_IDLE, IN_SCOUT, IN_DATA } inState = IN_IDLE;
    int inTimer = 0, inTries = 0;
    int quiet = 0;                      // until the line has been silent for a moment

    void note(const std::string& e);
    void heard(uint8_t stn, const std::string& where, bool in);
    void poll();
    void pollWire();
    int socketFor(uint8_t station);
    void sendUdp(uint8_t fromStation, const Addr& a, uint8_t type, uint8_t port, uint8_t ctrl, uint32_t s,
                 const uint8_t* data, size_t n);
    uint8_t stationFor(const Addr& a);
    bool isWire(uint8_t stn) const;
    void toWire(uint8_t src, uint8_t dst, uint8_t type, uint8_t port, uint8_t ctrl, uint32_t s,
                const uint8_t* data, size_t n, Addr replyTo, bool ackBack);
    void updateWireStations();
    void startIn();
    void finishIn(bool ok);
};
