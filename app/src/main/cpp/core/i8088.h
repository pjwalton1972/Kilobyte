// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Intel 8088 CPU (IBM PC/XT, Tandy 1000). Instruction-level emulation with
// approximate 8088 cycle counts (8086 timings plus the 8-bit bus penalty).
// Behaves as an NMOS 8086/8088: PUSH SP pushes the decremented value, shift
// counts are not masked, 0x60-0x6F alias the conditional jumps, POP CS exists,
// SALC (0xD6) is implemented, and REP string instructions can be interrupted.
#pragma once
#include <cstdint>

class Bus8088 {
public:
    virtual ~Bus8088() = default;
    virtual uint8_t read(uint32_t addr) = 0;          // 20-bit address
    virtual void write(uint32_t addr, uint8_t v) = 0;
    virtual uint8_t in(uint16_t port) = 0;
    virtual void out(uint16_t port, uint8_t v) = 0;
    // Word I/O as one 16-bit access (machines with a 16-bit I/O bus); false: two byte accesses.
    virtual bool in16(uint16_t port, uint16_t& v) { (void)port; (void)v; return false; }
    virtual bool out16(uint16_t port, uint16_t v) { (void)port; (void)v; return false; }
    // Interrupt controller: is INTR asserted, and the vector on acknowledge.
    virtual bool intr() = 0;
    virtual uint8_t inta() = 0;
};

class I8088 {
public:
    explicit I8088(Bus8088* b) : bus(b) {}
    void reset();
    // Execute one instruction (one iteration of a REP string op), or take an
    // interrupt; returns the cycles used.
    int step();
    void nmi() { nmiPending = true; }

    enum { AX, CX, DX, BX, SP, BP, SI, DI };
    enum { ES, CS, SS, DS };
    enum : uint16_t { CF = 0x0001, PF = 0x0004, AF = 0x0010, ZF = 0x0040, SF = 0x0080,
                      TF = 0x0100, IF = 0x0200, DF = 0x0400, OF = 0x0800 };

    uint16_t r[8] = {};
    uint16_t sr[4] = {};
    uint16_t ip = 0, flags = 0xF002;
    bool halted = false;
    bool nmiPending = false;
    bool testAsserted = true;          // the TEST pin (WAIT waits while it isn't)
    bool locked = false;               // a LOCK prefix is on the instruction running
    int wordPenalty = 4;               // extra cycles for a word memory access: 4 on the 8088, 0 on the 8086
    // The 80186's instruction set: PUSHA/POPA, BOUND, PUSH and IMUL with
    // immediates, INS/OUTS, shifts by an immediate (counts masked to 5 bits),
    // ENTER/LEAVE, and the invalid-opcode trap (INT 6) for the rest.
    bool i186 = false;

    uint8_t r8(int i) const { return i < 4 ? uint8_t(r[i]) : uint8_t(r[i - 4] >> 8); }
    void setR8(int i, uint8_t v) {
        if (i < 4) r[i] = uint16_t((r[i] & 0xFF00) | v);
        else r[i - 4] = uint16_t((r[i - 4] & 0x00FF) | (v << 8));
    }
    uint16_t inWord(uint16_t p) { uint16_t v; if (bus->in16(p, v)) return v; return uint16_t(bus->in(p) | (bus->in(uint16_t(p + 1)) << 8)); }
    void outWord(uint16_t p, uint16_t v) { if (!bus->out16(p, v)) { bus->out(p, uint8_t(v)); bus->out(uint16_t(p + 1), uint8_t(v >> 8)); } }
    uint32_t linear(int seg, uint16_t off) const { return ((uint32_t(sr[seg]) << 4) + off) & 0xFFFFF; }

    // Software-interrupt entry, for machines that trap BIOS calls.
    void interrupt(uint8_t vector);

private:
    Bus8088* bus;
    int cyc = 0;

    // Decoding state for the current instruction.
    int segOverride = -1;
    int rep = 0;                      // 0 none, 1 REPNE (F2), 2 REP/REPE (F3)
    uint16_t startIp = 0;             // IP of the first prefix, for restarting REP
    bool inhibitIrq = false;          // after MOV/POP SS, prefixes

    // ModR/M
    int mod = 0, reg = 0, rm = 0;
    int eaSeg = DS;
    uint16_t eaOff = 0;

    uint8_t rd8(int seg, uint16_t off) { return bus->read(linear(seg, off)); }
    void wr8(int seg, uint16_t off, uint8_t v) { bus->write(linear(seg, off), v); }
    uint16_t rd16(int seg, uint16_t off) { return uint16_t(rd8(seg, off) | (rd8(seg, uint16_t(off + 1)) << 8)); }
    void wr16(int seg, uint16_t off, uint16_t v) { wr8(seg, off, uint8_t(v)); wr8(seg, uint16_t(off + 1), uint8_t(v >> 8)); }
    uint8_t fetch() { return rd8(CS, ip++); }
    uint16_t fetch16() { uint16_t v = rd16(CS, ip); ip += 2; return v; }
    void push(uint16_t v) { r[SP] -= 2; wr16(SS, r[SP], v); cyc += wordPenalty; }
    uint16_t pop() { uint16_t v = rd16(SS, r[SP]); r[SP] += 2; cyc += wordPenalty; return v; }

    void modrm();
    uint8_t getRM8() { if (mod == 3) return r8(rm); return rd8(eaSeg, eaOff); }
    uint16_t getRM16() { if (mod == 3) return r[rm]; cyc += wordPenalty; return rd16(eaSeg, eaOff); }
    void setRM8(uint8_t v) { if (mod == 3) setR8(rm, v); else wr8(eaSeg, eaOff, v); }
    void setRM16(uint16_t v) { if (mod == 3) r[rm] = v; else { cyc += wordPenalty; wr16(eaSeg, eaOff, v); } }
    int seg(int def) const { return segOverride >= 0 ? segOverride : def; }

    // Flags
    void setF(uint16_t f, bool on) { if (on) flags |= f; else flags &= uint16_t(~f); }
    bool getF(uint16_t f) const { return (flags & f) != 0; }
    void szp8(uint8_t v);
    void szp16(uint16_t v);
    uint8_t alu8(int op, uint8_t a, uint8_t b);
    uint16_t alu16(int op, uint16_t a, uint16_t b);
    uint8_t inc8(uint8_t v);
    uint8_t dec8(uint8_t v);
    uint16_t inc16(uint16_t v);
    uint16_t dec16(uint16_t v);
    uint8_t shift8(int op, uint8_t v, int count);
    uint16_t shift16(int op, uint16_t v, int count);
    bool cond(int c) const;
    void group3_8();
    void group3_16();
    bool stringOp(uint8_t op);
    void divideError();
    void doInterrupt(uint8_t vector);
    int execute(uint8_t op);
    int execute186(uint8_t op);
};
