// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Texas Instruments TMS9900: 16-bit CPU with its registers in memory (the
// workspace), status flags, CRU bit-serial I/O and 16 interrupt levels.
// Every memory access is a whole word at an even address; byte operations
// read the word and write it back with one half changed, as the chip does.
#pragma once
#include <cstdint>
#include "state.h"

class Tms9900Bus {
public:
    virtual ~Tms9900Bus() = default;
    // Word access at an even address; the bus adds its wait states to `wait`.
    virtual uint16_t read16(uint16_t a) = 0;
    virtual void write16(uint16_t a, uint16_t v) = 0;
    // CRU: one bit at a bit address (R12 / 2 + displacement), 0..4095.
    virtual int cruIn(uint16_t bit) = 0;
    virtual void cruOut(uint16_t bit, int v) = 0;
    int wait = 0;
};

class Tms9900 {
public:
    explicit Tms9900(Tms9900Bus* b) : bus(b) {}
    uint16_t pc = 0, wp = 0, st = 0;
    int intLevel = -1;            // requested interrupt level (0-15), -1 = none
    bool idle = false;
    void reset();
    int step();                   // runs one instruction (or takes an interrupt); returns clock cycles
    void save(StateWriter& w) const;
    void load(StateReader& r);

    enum : uint16_t { LGT = 0x8000, AGT = 0x4000, EQ = 0x2000, C = 0x1000, OV = 0x0800, OP = 0x0400, XOPB = 0x0200 };
    uint16_t reg(int n) { return rd(uint16_t(wp + 2 * n)); }

private:
    Tms9900Bus* bus;
    int cyc = 0;
    bool noInt = false;           // no interrupt after this instruction (BLWP, XOP, LIMI...)
    uint16_t rd(uint16_t a) { return bus->read16(uint16_t(a & ~1)); }
    void wr(uint16_t a, uint16_t v) { bus->write16(uint16_t(a & ~1), v); }
    uint16_t fetch() { uint16_t v = rd(pc); pc = uint16_t(pc + 2); return v; }
    uint16_t ea(int t, int r, bool byte);
    uint8_t rdB(uint16_t a) { uint16_t w = rd(a); return (a & 1) ? uint8_t(w) : uint8_t(w >> 8); }
    void wrB(uint16_t a, uint8_t v);
    void exec(uint16_t ir);
    void context(uint16_t vector, bool xop = false, uint16_t xopEa = 0);
    void lae(uint16_t v);
    void laeB(uint8_t v);
    void cmp(uint16_t a, uint16_t b);
    void parity(uint8_t v);
    void setf(uint16_t f, bool on) { if (on) st |= f; else st &= uint16_t(~f); }
};
