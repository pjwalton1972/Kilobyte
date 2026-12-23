// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Hitachi HD6303R: a 6800 with the 6801's sixteen-bit instructions and
// Hitachi's own (AIM, OIM, EIM, TIM, XGDX, SLP), 128 or 192 bytes of RAM, two
// ports, a timer with input capture and output compare, and a serial port.
// Clocks are the HD6303's own (E cycles). Checked against MAME's 6800 family
// (BSD-3-Clause), read for reference; the code is new.
#pragma once
#include <cstdint>
#include <deque>
#include "stateio.h"

class Hd6303Bus {
public:
    virtual ~Hd6303Bus() = default;
    virtual uint8_t spRead(uint16_t a) = 0;
    virtual void spWrite(uint16_t a, uint8_t v) = 0;
    virtual uint8_t spPort1() = 0;              // the pins, for bits that are inputs
    virtual void spPort1Out(uint8_t v) = 0;     // what the outputs drive (inputs read high)
};

class Hd6303 {
public:
    explicit Hd6303(Hd6303Bus* b) : bus(b) {}
    void reset();
    int step();                                 // one instruction or interrupt; E cycles used
    bool irq1 = false;                          // the /IRQ1 pin is low
    void nmi() { nmiPending = true; }
    void capturePin(bool level);                // P20, the timer's input
    bool timerOut = false;                      // P21, once DDR2 makes it an output
    bool p21Output() const { return io[1] & 2; }
    uint8_t port2Out() const { return io[3]; }
    // The serial port: bytes arriving, at so many E cycles each.
    uint8_t ramForTest(int a) const { return ram[a - 0x40]; }
    std::deque<uint8_t> rx;
    int rxPeriod = 1042;

    uint16_t pc = 0, sp = 0, x = 0;
    uint8_t a = 0, b = 0, cc = 0xD0;
    void io_(StateIO& s);

private:
    enum : uint8_t { H = 0x20, I = 0x10, N = 8, Z = 4, V = 2, C = 1 };
    Hd6303Bus* bus;
    uint8_t io[0x20] = {}, ram[0xC0] = {};
    uint16_t frc = 0, ocr = 0xFFFF, icr = 0;
    uint8_t flagsSeen = 0;                      // timer flags seen by a read of TCSR
    bool pin = false, nmiPending = false, waiting = false, sleeping = false;
    uint8_t rdr = 0;
    bool rdrf = false, rdrfSeen = false, orfe = false;
    int rxWait = 0;

    uint8_t rd(uint16_t ad) { return ad < 0x20 ? regRead(ad) : ad >= 0x40 && ad < 0x100 ? ram[ad - 0x40] : bus->spRead(ad); }
    void wr(uint16_t ad, uint8_t v) { if (ad < 0x20) regWrite(ad, v); else if (ad >= 0x40 && ad < 0x100) ram[ad - 0x40] = v; else bus->spWrite(ad, v); }
    uint8_t regRead(int r);
    void regWrite(int r, uint8_t v);
    uint16_t rd16(uint16_t ad) { uint8_t h = rd(ad); return uint16_t(h << 8 | rd(uint16_t(ad + 1))); }
    void wr16(uint16_t ad, uint16_t v) { wr(ad, uint8_t(v >> 8)); wr(uint16_t(ad + 1), uint8_t(v)); }
    uint8_t fetch() { return rd(pc++); }
    uint16_t fetch16() { uint16_t v = rd16(pc); pc = uint16_t(pc + 2); return v; }
    void push(uint8_t v) { wr(sp--, v); }
    uint8_t pull() { return rd(++sp); }
    void push16(uint16_t v) { push(uint8_t(v)); push(uint8_t(v >> 8)); }
    uint16_t pull16() { uint8_t h = pull(); return uint16_t(h << 8 | pull()); }
    uint16_t d() const { return uint16_t(a << 8 | b); }
    void setD(uint16_t v) { a = uint8_t(v >> 8); b = uint8_t(v); }
    void flag(uint8_t f, bool on) { if (on) cc |= f; else cc &= uint8_t(~f); }
    void nz8(uint8_t v) { flag(N, v & 0x80); flag(Z, v == 0); }
    void nz16(uint16_t v) { flag(N, v & 0x8000); flag(Z, v == 0); }
    uint8_t add8(uint8_t l, uint8_t r, int c);
    uint8_t sub8(uint8_t l, uint8_t r, int c);
    uint16_t add16(uint16_t l, uint16_t r);
    uint16_t sub16(uint16_t l, uint16_t r);
    uint8_t modify(int op, uint8_t v);          // the 4x-7x operations
    void stackAll();
    void trap();
    void interrupt(uint16_t vector);
    bool pending(uint16_t& vector);
    void execute(uint8_t op);
    void tick(int cycles);
};
