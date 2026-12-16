// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A virtual Econet: every station in the process (the computers' ADLCs and the
// built-in file server) on one wire. Frames are delivered whole, addressed by
// station number (255 = broadcast); the stations do the four-way handshake
// themselves, as on the real network.
#pragma once
#include <cstdint>
#include <mutex>
#include <vector>

struct EconetStation {
    virtual ~EconetStation() = default;
    virtual uint8_t econetId() const = 0;                       // 0 = not listening
    virtual void econetReceive(const std::vector<uint8_t>& frame) = 0;
    // The same, knowing which station sent it (for stations that care).
    virtual void econetReceiveFrom(EconetStation* from, const std::vector<uint8_t>& frame) { (void)from; econetReceive(frame); }
    // Network time passing, in 2 MHz cycles, for stations without a clock of their own.
    virtual void econetTick(int cycles) { (void)cycles; }
    virtual bool selfClocked() const { return true; }
};

class Econet {
public:
    static Econet& net();
    void attach(EconetStation* s);
    void detach(EconetStation* s);
    // A frame on the wire: [dest stn, dest net, src stn, src net, ...].
    void transmit(EconetStation* from, const std::vector<uint8_t>& frame);
    // Called by a running computer: time passes for the stations that need it.
    void tick(int cycles);
    // Frames seen on the wire (for tests).
    int trace = 0;                      // 1 = frames' first bytes, 2 = whole frames
    std::recursive_mutex& lock() { return m; }
private:
    std::recursive_mutex m;
    std::vector<EconetStation*> stations;
};
