// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Zilog Z8001: the segmented member of the Z8000 family. Sixteen sixteen-bit
// registers (which pair up, and split into bytes), a seven-bit segment number
// with each address, system and normal modes, and a status code on every bus
// cycle that lets a computer keep programs, data and stacks apart.
// Clocks are from Zilog's tables. Checked against programs recorded on a real
// Z8001 (tpaxia's z8000_test, by way of kdedon's K8000) and MAME's Z8000
// (BSD-3-Clause), read for reference; the code is new.
#pragma once
#include <cstdint>
#include "stateio.h"

class Z8000Bus {
public:
    enum Status : uint8_t { IO = 2, SPECIAL_IO = 3, SEGT_ACK = 4, NMI_ACK = 5, NVI_ACK = 6, VI_ACK = 7,
                            DATA = 8, STACK = 9, PROGRAM = 12, FIRST = 13 };
    virtual ~Z8000Bus() = default;
    // Addresses are segment << 16 | offset, always even. mask: which half is written.
    virtual uint16_t zRead(uint32_t a, uint8_t st) = 0;
    virtual void zWrite(uint32_t a, uint16_t v, uint16_t mask, uint8_t st) = 0;
    virtual uint16_t zIn(uint16_t port, uint8_t st, bool word) = 0;                    // both halves of the bus
    virtual void zOut(uint16_t port, uint16_t v, uint8_t st, bool word) = 0;           // a byte comes on both halves
    virtual uint16_t zAck(uint8_t st) = 0;                                             // the identifier
};

class Z8001 {
public:
    enum : uint16_t { SEG = 0x8000, SYS = 0x4000, EPA = 0x2000, VIE = 0x1000, NVIE = 0x800,
                      C = 0x80, Z = 0x40, S = 0x20, PV = 0x10, DA = 8, H = 4 };
    explicit Z8001(Z8000Bus* b) : bus(b) {}
    void reset();
    int step();                                 // one instruction, one round of a repeat, or an interrupt; clocks used
    bool nvi = false, vi = false;               // the interrupt pins (true = asked for)
    void nmi() { nmiPending = true; }
    void segt() { segtPending = true; }         // the segment trap from a memory manager
    bool halted = false;

    uint16_t r[16] = {};
    uint16_t fcw = 0, refresh = 0;
    uint32_t pc = 0;                            // segment << 16 | offset
    uint16_t psapSeg = 0, psapOff = 0, nspSeg = 0, nspOff = 0;
    void setFcw(uint16_t v);                    // swaps the stack pointers when the mode changes
    bool segmented() const { return fcw & SEG; }
    void io(StateIO& s);

private:
    Z8000Bus* bus;
    bool nmiPending = false, segtPending = false;
    bool pcLong = false;                        // bit 15 of the segment word the program counter came from
    bool addrLong = false;                      // the same for the last address in an instruction
    int cost = 0;
    uint16_t op = 0;

    // Registers
    uint8_t rb(int n) const { return n & 8 ? uint8_t(r[n & 7]) : uint8_t(r[n & 7] >> 8); }
    void rb(int n, uint8_t v) { uint16_t& w = r[n & 7]; w = n & 8 ? uint16_t((w & 0xFF00) | v) : uint16_t((w & 0xFF) | v << 8); }
    uint32_t rl(int n) const { return uint32_t(r[n & 14]) << 16 | r[n | 1]; }
    void rl(int n, uint32_t v) { r[n & 14] = uint16_t(v >> 16); r[n | 1] = uint16_t(v); }
    uint64_t rq(int n) const { return uint64_t(rl(n & 12)) << 32 | rl((n & 12) + 2); }
    void rq(int n, uint64_t v) { rl(n & 12, uint32_t(v >> 32)); rl((n & 12) + 2, uint32_t(v)); }

    // Memory
    static uint32_t plus(uint32_t a, int n) { return (a & 0x7F0000) | ((a + uint32_t(n)) & 0xFFFF); }
    static uint32_t fromLong(uint32_t v) { return (v >> 8 & 0x7F0000) | (v & 0xFFFF); }
    uint32_t pcAsLong() const { return (pc & 0x7F0000) << 8 | (pcLong ? 0x80000000u : 0) | (pc & 0xFFFF); }
    uint32_t regAddr(int n) const { return segmented() ? fromLong(rl(n)) : (pc & 0x7F0000) | r[n]; }
    uint8_t spaceOf(int n) const { return n == (segmented() ? 14 : 15) ? Z8000Bus::STACK : Z8000Bus::DATA; }
    void bump(int n, int by) { uint16_t& w = r[segmented() ? n | 1 : n]; w = uint16_t(w + by); }
    uint8_t mb(uint32_t a, uint8_t st) { uint16_t w = bus->zRead(a & ~1u, st); return a & 1 ? uint8_t(w) : uint8_t(w >> 8); }
    uint16_t mw(uint32_t a, uint8_t st) { return bus->zRead(a & ~1u, st); }
    uint32_t ml(uint32_t a, uint8_t st) { uint32_t h = mw(a, st); return h << 16 | mw(plus(a, 2), st); }
    void mb(uint32_t a, uint8_t v, uint8_t st) { bus->zWrite(a & ~1u, uint16_t(v * 0x101), a & 1 ? 0x00FF : 0xFF00, st); }
    void mw(uint32_t a, uint16_t v, uint8_t st) { bus->zWrite(a & ~1u, v, 0xFFFF, st); }
    void ml(uint32_t a, uint32_t v, uint8_t st) { mw(a, uint16_t(v >> 16), st); mw(plus(a, 2), uint16_t(v), st); }
    uint16_t fetch() { uint16_t w = mw(pc, Z8000Bus::PROGRAM); pc = plus(pc, 2); return w; }
    uint32_t fetchLong() { uint32_t h = fetch(); return h << 16 | fetch(); }
    uint32_t address();                         // an address in the instruction, short or long
    int sp() const { return segmented() ? 14 : 15; }
    void pushW(int n, uint16_t v) { bump(n, -2); mw(regAddr(n), v, spaceOf(n)); }
    void pushL(int n, uint32_t v) { bump(n, -4); ml(regAddr(n), v, spaceOf(n)); }
    uint16_t popW(int n) { uint16_t v = mw(regAddr(n), spaceOf(n)); bump(n, 2); return v; }
    uint32_t popL(int n) { uint32_t v = ml(regAddr(n), spaceOf(n)); bump(n, 4); return v; }
    void pushPc() { if (segmented()) pushL(14, pcAsLong()); else pushW(15, uint16_t(pc)); }
    void jumpLong(uint32_t v) { pcLong = v >> 31; pc = fromLong(v); }
    void jump(uint32_t a) { if (segmented()) pcLong = addrLong; pc = a; }

    // Where an instruction's operand is
    struct Ea { uint32_t a = 0; uint8_t st = 0; uint16_t imm = 0; uint8_t reg = 0; enum { REG, MEM, IMM } kind = REG; };
    Ea operand(int mode, int n);                // IR or immediate, DA or X, or R
    uint8_t getB(const Ea& e) { return e.kind == Ea::REG ? rb(e.reg) : e.kind == Ea::MEM ? mb(e.a, e.st) : uint8_t(e.imm); }
    uint16_t getW(const Ea& e) { return e.kind == Ea::REG ? r[e.reg] : e.kind == Ea::MEM ? mw(e.a, e.st) : e.imm; }
    uint32_t getL(const Ea& e) { return e.kind == Ea::REG ? rl(e.reg) : e.kind == Ea::MEM ? ml(e.a, e.st) : uint32_t(e.imm) << 16 | fetch(); }
    void putB(const Ea& e, uint8_t v) { if (e.kind == Ea::REG) rb(e.reg, v); else mb(e.a, v, e.st); }
    void putW(const Ea& e, uint16_t v) { if (e.kind == Ea::REG) r[e.reg] = v; else mw(e.a, v, e.st); }

    // Flags and arithmetic
    void flag(uint16_t f, bool on) { if (on) fcw |= f; else fcw &= uint16_t(~f); }
    bool cond(int cc) const;
    void zsB(uint8_t v) { flag(Z, !v); flag(S, v & 0x80); }
    void zsW(uint16_t v) { flag(Z, !v); flag(S, v & 0x8000); }
    void zsL(uint32_t v) { flag(Z, !v); flag(S, v >> 31); }
    uint8_t addB(uint8_t a, uint8_t b, int c);
    uint16_t addW(uint16_t a, uint16_t b, int c);
    uint32_t addL(uint32_t a, uint32_t b);
    uint8_t subB(uint8_t a, uint8_t b, int c, bool compare = false);
    uint16_t subW(uint16_t a, uint16_t b, int c);
    uint32_t subL(uint32_t a, uint32_t b);
    void logicB(uint8_t v);                     // Z, S and parity
    uint32_t shift(uint32_t v, int bits, int count, bool arithmetic);
    uint16_t rotate(uint16_t v, int bits, bool right, bool carry, bool twice);
    uint32_t mulW(uint16_t a, uint16_t b);
    uint64_t mulL(uint32_t a, uint32_t b);
    uint32_t divW(uint32_t a, uint16_t b);
    uint64_t divL(uint64_t a, uint32_t b);

    uint8_t inB(uint16_t port, bool special);
    void outB(uint16_t port, uint8_t v, bool special);
    uint16_t inW(uint16_t port, bool special);
    void outW(uint16_t port, uint16_t v, bool special);

    void enter(int entry, uint16_t identifier); // an interrupt or trap
    bool privileged();                          // true when it may go ahead
    void execute();
    void common(int mode);                      // the operations with four ways of naming the operand
    void unary(int mode, bool word);
    void relative();                            // 30-3F: LDR, base addresses, LDPS, input and output
    void indexed();                             // 70-7F: base with index, LDA, control
    void registers();                           // B0-BF: shifts, strings, digits
    void blockIo(bool word);
    void blockMove(bool word);
    void translate();
    void undefined();
};
