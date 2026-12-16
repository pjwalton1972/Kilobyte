// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Intel MCS-51 (8031/8051) CPU: the full instruction set, 128 bytes of
// internal RAM, the four ports, timers 0 and 1 (modes 0-3), the two external
// interrupts and the timer interrupts. The serial port's registers are kept
// but nothing is shifted. Program memory and external data memory (MOVX) go
// through the bus; ports are read and written through it too.
#pragma once
#include <cstdint>

class Mcs51Bus {
public:
    virtual ~Mcs51Bus() = default;
    virtual uint8_t code(uint16_t a) = 0;
    virtual uint8_t xread(uint16_t a) = 0;
    virtual void xwrite(uint16_t a, uint8_t v) = 0;
    // A port's pins as read; a write sets the latch.
    virtual uint8_t portIn(int p) { (void)p; return 0xFF; }
    virtual void portOut(int p, uint8_t v) { (void)p; (void)v; }
};

class Mcs51 {
public:
    explicit Mcs51(Mcs51Bus* b) : bus(b) { reset(); }
    void reset();
    // One instruction (or an interrupt); returns machine cycles (12 clocks each).
    int step();

    uint8_t iram[128] = {};
    uint8_t sfr[128] = {};
    uint16_t pc = 0;
    // The /INT0 and /INT1 inputs (false = asserted, low).
    bool int0Pin = true, int1Pin = true;

private:
    Mcs51Bus* bus;
    int inService = 0;          // 0 none, 1 low priority, 2 high priority level
    bool p3int0Last = true, p3int1Last = true;

    enum { ACC = 0x60, B = 0x70, PSW = 0x50, SP = 0x01, DPL = 0x02, DPH = 0x03, P0 = 0x00, P1 = 0x10, P2 = 0x20, P3 = 0x30,
           IE = 0x28, IP = 0x38, TCON = 0x08, TMOD = 0x09, TL0 = 0x0A, TL1 = 0x0B, TH0 = 0x0C, TH1 = 0x0D,
           SCON = 0x18, SBUF = 0x19, PCON = 0x07 };
    uint8_t& A() { return sfr[ACC]; }
    uint8_t& psw() { return sfr[PSW]; }
    bool cy() const { return sfr[PSW] & 0x80; }
    void setCy(bool c) { sfr[PSW] = uint8_t((sfr[PSW] & 0x7F) | (c ? 0x80 : 0)); }
    int bank() const { return (sfr[PSW] >> 3) & 3; }
    uint8_t& R(int n) { return iram[bank() * 8 + n]; }
    uint16_t dptr() const { return uint16_t(sfr[DPL] | (sfr[DPH] << 8)); }
    void setDptr(uint16_t v) { sfr[DPL] = uint8_t(v); sfr[DPH] = uint8_t(v >> 8); }
    uint8_t fetch() { return bus->code(pc++); }

    uint8_t readDirect(uint8_t a);           // ports read their pins
    uint8_t readDirectLatch(uint8_t a);      // read-modify-write: ports read their latches
    void writeDirect(uint8_t a, uint8_t v);
    uint8_t readIndirect(uint8_t a) { return a < 128 ? iram[a] : 0xFF; }
    void writeIndirect(uint8_t a, uint8_t v) { if (a < 128) iram[a] = v; }
    bool readBit(uint8_t b, bool latch = false);
    void writeBit(uint8_t b, bool v);
    void push(uint8_t v) { sfr[SP]++; writeIndirect(sfr[SP], v); }
    uint8_t pop() { uint8_t v = readIndirect(sfr[SP]); sfr[SP]--; return v; }
    void parity();
    void add(uint8_t v, bool carry);
    void subb(uint8_t v);
    void timers(int cycles);
    bool interrupts();
};
