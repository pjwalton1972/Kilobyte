// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The real Econet, through a Pi Econet Bridge HAT and its kernel module
// (econet-gpio, by Chris Royle: /dev/econet-gpio). The module does the
// four-way handshake on the wire and answers for the stations it's told
// are ours; packets cross in its AUN form: destination and source station
// and network, AUN packet type, port, control byte, a pad byte, a 32-bit
// sequence number, then the data.
//
// The device is talked to from a thread of its own: a transmission waits
// for the handshake on the wire, which mustn't hold up the emulation.
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class WireLink {
public:
    struct Packet {
        uint8_t dst = 0, src = 0, type = 0, port = 0, ctrl = 0;
        uint32_t seq = 0;
        std::vector<uint8_t> data;
        uint64_t tag = 0;                // the sender's: comes back with the result
    };
    struct Result { uint64_t tag; Packet p; bool ok; int err; };

    ~WireLink() { close(); }

    bool open(const std::string& device, std::string& err);
    void close();
    bool isOpen() const { return fd >= 0; }

    // The stations the module answers for on the wire (ours and AUN's).
    void setStations(const std::vector<uint8_t>& stations);
    // The network clock, in microseconds (v2 r2a boards and later).
    void setClock(double period, double mark);

    void send(const Packet& p);
    // Packets from the wire, and the results of sends.
    bool receive(Packet& p);
    bool result(Result& r);

    std::string status() const;

private:
    int fd = -1;
    std::thread th;
    std::atomic<bool> quit{false};
    mutable std::mutex m;
    std::condition_variable cv;
    std::deque<Packet> txq, rxq;
    std::deque<Result> results;
    unsigned sent = 0, received = 0, failed = 0;
    int lastErr = 0;
    void run();
};
