// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Intel 8080 CPU core: the processor of the Altair 8800, the IMSAI 8080 and
// the Sol-20. All 256 opcodes, the undocumented ones as the chip runs them
// (the spare NOPs, CB as JMP, D9 as RET, DD/ED/FD as CALL), its own flags (the
// auxiliary carry of the logical and subtract instructions included) and its
// cycle counts. The front panels watch its status: the address and data on
// the bus, and whether it's halted or waiting.
#pragma once
#include <cstdint>

class I8080Bus {
public:
    virtual ~I8080Bus() = default;
    virtual uint8_t read(uint16_t addr) = 0;
    virtual void write(uint16_t addr, uint8_t v) = 0;
    virtual uint8_t in(uint8_t port) = 0;
    virtual void out(uint8_t port, uint8_t v) = 0;
};

class I8080 {
public:
    explicit I8080(I8080Bus* bus);
    void reset();
    // Execute one instruction; returns its cycles and adds them to `t`.
    int step();
    // An interrupt with an instruction on the data bus (normally RST n):
    // returns its cycles, or 0 if interrupts are disabled.
    int interrupt(uint8_t opcode = 0xFF);

    uint8_t A = 0, F = 0x02, B = 0, C = 0, D = 0, E = 0, H = 0, L = 0;
    uint16_t SP = 0, PC = 0;
    bool inte = false, halted = false, eiDelay = false;
    int32_t t = 0;
    // The last address and data on the bus, for the front panel's lights.
    uint16_t busAddr = 0;
    uint8_t busData = 0;

    uint16_t BC() const { return uint16_t(B << 8 | C); }
    uint16_t DE() const { return uint16_t(D << 8 | E); }
    uint16_t HL() const { return uint16_t(H << 8 | L); }

private:
    I8080Bus* bus;
    uint8_t rd(uint16_t a) { busAddr = a; return busData = bus->read(a); }
    void wr(uint16_t a, uint8_t v) { busAddr = a; busData = v; bus->write(a, v); }
    uint8_t fetch() { return rd(PC++); }
    uint16_t fetch16() { uint8_t lo = fetch(); return uint16_t(lo | fetch() << 8); }
    uint16_t rd16(uint16_t a) { uint8_t lo = rd(a); return uint16_t(lo | rd(uint16_t(a + 1)) << 8); }
    void wr16(uint16_t a, uint16_t v) { wr(a, uint8_t(v)); wr(uint16_t(a + 1), uint8_t(v >> 8)); }
    void push(uint16_t v) { SP -= 2; wr16(SP, v); }
    uint16_t pop() { uint16_t v = rd16(SP); SP += 2; return v; }
    uint8_t getR(int r);
    void setR(int r, uint8_t v);
    uint16_t getRP(int p) const;
    void setRP(int p, uint16_t v);
    bool cond(int c) const;
    void alu(int op, uint8_t v);
    void setSZP(uint8_t v);
    int exec(uint8_t op);
};
