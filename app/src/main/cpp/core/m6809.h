// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Motorola 6809 CPU (Dragon 32/64, Tandy CoCo). Instruction-level emulation
// with the datasheet's cycle counts; IRQ/FIRQ are level inputs, NMI an edge.
#pragma once
#include <cstdint>

class Bus6809 {
public:
    virtual ~Bus6809() = default;
    virtual uint8_t read(uint16_t addr) = 0;
    virtual void write(uint16_t addr, uint8_t v) = 0;
};

class M6809 {
public:
    explicit M6809(Bus6809* b) : bus(b) {}
    void reset();
    // Execute one instruction (or take an interrupt); returns cycles used.
    int step();
    void nmi() { nmiPending = true; }

    enum : uint8_t { CC_C = 0x01, CC_V = 0x02, CC_Z = 0x04, CC_N = 0x08, CC_I = 0x10, CC_H = 0x20, CC_F = 0x40, CC_E = 0x80 };

    uint8_t A = 0, B = 0, DP = 0, CC = CC_I | CC_F;
    uint16_t X = 0, Y = 0, U = 0, S = 0, PC = 0;
    bool irqLine = false, firqLine = false, nmiPending = false;
    bool nmiArmed = false;               // NMI only works once S has been set
    bool waiting = false;                // CWAI: state pushed, waiting for an interrupt
    bool syncing = false;                // SYNC: waiting for any interrupt line

    uint16_t D() const { return uint16_t((A << 8) | B); }
    void setD(uint16_t v) { A = uint8_t(v >> 8); B = uint8_t(v); }

private:
    Bus6809* bus;
    int cycles = 0;

    uint8_t rd(uint16_t a) { return bus->read(a); }
    void wr(uint16_t a, uint8_t v) { bus->write(a, v); }
    uint16_t rd16(uint16_t a) { return uint16_t((rd(a) << 8) | rd(uint16_t(a + 1))); }
    void wr16(uint16_t a, uint16_t v) { wr(a, uint8_t(v >> 8)); wr(uint16_t(a + 1), uint8_t(v)); }
    uint8_t fetch() { return rd(PC++); }
    uint16_t fetch16() { uint16_t v = rd16(PC); PC += 2; return v; }

    void push8(uint16_t& sp, uint8_t v) { wr(--sp, v); }
    void push16(uint16_t& sp, uint16_t v) { wr(--sp, uint8_t(v)); wr(--sp, uint8_t(v >> 8)); }
    uint8_t pull8(uint16_t& sp) { return rd(sp++); }
    uint16_t pull16(uint16_t& sp) { uint16_t v = uint16_t(rd(sp) << 8); v |= rd(uint16_t(sp + 1)); sp += 2; return v; }
    void pushAll();
    int interrupts();

    // Addressing
    uint16_t eaDirect() { return uint16_t((DP << 8) | fetch()); }
    uint16_t eaExtended() { return fetch16(); }
    uint16_t eaIndexed();
    uint16_t& indexReg(uint8_t post);

    // Flags
    void nz8(uint8_t v) { CC = uint8_t((CC & ~(CC_N | CC_Z)) | (v & 0x80 ? CC_N : 0) | (v ? 0 : CC_Z)); }
    void nz16(uint16_t v) { CC = uint8_t((CC & ~(CC_N | CC_Z)) | (v & 0x8000 ? CC_N : 0) | (v ? 0 : CC_Z)); }
    uint8_t add8(uint8_t a, uint8_t b, int carry);
    uint8_t sub8(uint8_t a, uint8_t b, int carry);
    uint16_t add16(uint16_t a, uint16_t b);
    uint16_t sub16(uint16_t a, uint16_t b);
    uint8_t rmw(int op, uint8_t v);       // NEG..CLR group by low nibble
    bool cond(int c) const;

    int page0(uint8_t op);
    int page2(uint8_t op);
    int page3(uint8_t op);
    uint16_t getReg(int r) const;
    void setReg(int r, uint16_t v);
};
