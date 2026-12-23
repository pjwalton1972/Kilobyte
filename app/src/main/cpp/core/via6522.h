// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// MOS 6522 VIA: two ports, two timers, handshake lines, interrupts.
// Used by the 1541 disk drive (and later the VIC-20 / BBC Micro).
#pragma once
#include <cstdint>
#include "state.h"

class Via6522 {
public:
    void reset();
    uint8_t read(int reg);
    void write(int reg, uint8_t v);
    void tick(int cycles);
    // How many cycles until a timer could set its flag.
    int untilTimer() const {
        int n = 1 << 20;
        if (t1armed) n = t1 + 1;
        if (t2armed && !(acr & 0x20) && t2 + 1 < n) n = t2 + 1;
        return n;
    }
    bool irq() const { return (ifr & ier & 0x7F) != 0; }

    // External input levels of the port pins (set by the owner).
    uint8_t inA = 0xFF, inB = 0xFF;
    void setCA1(bool level);                 // edge detection per PCR bit 0
    void setCA2(bool level);                 // inputs, edge per PCR (BBC keyboard, vsync...)
    void setCB1(bool level);
    void setCB2(bool level);
    void flagCA1() { ifr |= 0x02; }          // raw CA1 event (e.g. byte ready)
    void flagCB1() { ifr |= 0x10; }          // raw CB1/CB2 events (an AMX mouse's X and Y pulses)
    void flagCB2() { ifr |= 0x08; }

    // Levels the VIA drives on its outputs (input pins read as 0 here).
    uint8_t t2LatchLow() const { return t2latchLo; }
    uint8_t outA() const { return ora & ddra; }
    uint8_t outB() const { return orb & ddrb; }
    // CA2/CB2 as outputs: low or high by hand (110, 111), or the handshake
    // (100: low from a port access until CA1/CB1 answers) and pulse (101:
    // low for a cycle after it) that port A's reads and writes and port B's
    // writes make. Read as high while they're inputs.
    bool ca2High() const { int m = (pcr >> 1) & 7; return m == 6 ? false : (m == 4 || m == 5) ? ca2Out : true; }
    bool cb2High() const { int m = (pcr >> 5) & 7; return m == 6 ? false : (m == 4 || m == 5) ? cb2Out : true; }

    void save(StateWriter& w) const;
    void load(StateReader& r);

    uint8_t ora = 0, orb = 0, ddra = 0, ddrb = 0, pcr = 0, acr = 0, ifr = 0, ier = 0, sr = 0;
    int srCount = 0;                         // bits shifted (external-clock shift-in mode)

private:
    int32_t t1 = 0xFFFF, t2 = 0xFFFF;
    uint16_t t1latch = 0xFFFF;
    uint8_t t2latchLo = 0xFF;
    bool t1armed = false, t2armed = false, ca1 = false, ca2 = false, cb1 = false, cb2 = false;
    bool ca2Out = true, cb2Out = true;
    // The cycle between 0 and the count loaded again reads as FFFF.
    int t1Count() const { return t1 == t1latch + 1 ? 0xFFFF : t1; }
    void portAHandshake() { int m = (pcr >> 1) & 7; if (m == 4 || m == 5) ca2Out = false; }
};
