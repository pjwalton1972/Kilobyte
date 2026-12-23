// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// National Semiconductor NS32016 with its NS32081 floating point unit: the
// processor of Acorn's 32016 Second Processor (the Cambridge Co-Processor)
// and of the Acorn Cambridge Workstation.
//
// A 32-bit processor on a 16-bit bus with a 24-bit address space. Eight
// general registers, two stack pointers (SP0 for supervisor, SP1 for user),
// a frame pointer, a static base, a module register for the modular software
// scheme (CXP/RXP), and a dispatch table at INTBASE for interrupts and traps.
// Instructions are a basic opcode of one to three bytes followed by index
// bytes, then displacements and immediates (big-endian, unlike the data).
#pragma once
#include "state.h"
#include <cstdint>

#ifdef NS_TRACE
constexpr uint64_t NS_RING = 1u << 23;
extern uint64_t nsRing[NS_RING]; extern uint64_t nsRingPos;
void nsRingMark(uint8_t ch);
void nsRingDump(const char* f);
#endif

class Bus32016 {
public:
    // Thrown by a bus access that can't complete yet (the Tube's R3 during a
    // block transfer): the instruction is abandoned and runs again later.
    struct Wait {};
    virtual ~Bus32016() = default;
    virtual uint8_t read8(uint32_t a) = 0;
    virtual void write8(uint32_t a, uint8_t v) = 0;
};

class Ns32016 {
public:
    explicit Ns32016(Bus32016* b) : bus(b) {}

    void reset();
    int step();                 // one instruction (or interrupt); returns clocks, 0 if it must wait for the bus
    void nmi() { nmiPending = true; }
    // Hold an NMI back until interrupts are enabled again (the Tube sets this
    // as a transfer starts, while the processor is still taking its address).
    bool nmiHold = false;
    // Memory reached without going through the bus: RAM from address 0, and
    // a 32K ROM that answers from there to the last 16 bytes.
    uint8_t* ram = nullptr;
    uint32_t ramSize = 0;
    const uint8_t* rom = nullptr;
    uint32_t ramChanges = 0;    // bytes or words of RAM given a different value (see spin.h)
    int allRegisters(uint8_t* p) const;
    bool irqLine = false;       // level, masked by PSR I

    void save(StateWriter& w) const;
    void load(StateReader& r);

    // registers
    uint32_t R[8] = {};
    uint32_t pc = 0, sp[2] = {}, fp = 0, sb = 0, intbase = 0;
    uint16_t psr = 0, mod = 0;
    uint8_t cfg = 0;
    uint32_t f[8] = {};         // F0-F7; Ln is the pair Fn (low), Fn+1 (high)
    uint32_t fsr = 0;
    bool nmiPending = false, waiting = false;
    uint32_t startPc = 0;       // the instruction being run (for tests)

private:
    enum : uint16_t { C = 1, T = 2, L = 4, F = 0x20, Z = 0x40, N = 0x80, U = 0x100, S = 0x200, P = 0x400, I = 0x800 };
    enum Vec { NVI = 0, NMI = 1, ABT = 2, SLAVE = 3, ILL = 4, SVC = 5, DVZ = 6, FLG = 7, BPT = 8, TRC = 9, UND = 10 };
    struct Op { enum K : uint8_t { NONE, REG, FREG, MEM, TOS, IMM } k = NONE; uint8_t r = 0; uint32_t a = 0; uint64_t imm = 0; };

    Bus32016* bus;
    int clocks = 0;
    bool trapped = false;
    struct { uint32_t R[8], sp0, sp1, fp, sb; uint16_t psr, mod; } saved;
    int execute();

    uint32_t& SP() { return sp[(psr & S) ? 1 : 0]; }
    bool flag(uint16_t b) const { return psr & b; }
    void setFlag(uint16_t b, bool on) { if (on) psr |= b; else psr &= ~b; }

    // memory (little-endian data)
    uint8_t rd8(uint32_t a) { a &= 0xFFFFFF; return a < ramSize ? ram[a] : rom && a < 0xFFFFF0 ? rom[a & 0x7FFF] : bus->read8(a); }
    void wr8(uint32_t a, uint8_t v) { a &= 0xFFFFFF; if (a < ramSize) { ramChanges += ram[a] != v; ram[a] = v; } else bus->write8(a, v); }
    uint32_t rd(uint32_t a, int size);
    void wr(uint32_t a, uint32_t v, int size);
    uint64_t rd64(uint32_t a) { return rd(a, 4) | uint64_t(rd(a + 4, 4)) << 32; }
    void wr64(uint32_t a, uint64_t v) { wr(a, uint32_t(v), 4); wr(a + 4, uint32_t(v >> 32), 4); }
    void push(uint32_t v, int size = 4) { SP() -= size; wr(SP(), v, size); }
    uint32_t pop(int size = 4) { uint32_t v = rd(SP(), size); SP() += size; return v; }

    // the instruction stream
    uint8_t fetch() { return rd8(pc++); }
    int32_t disp();
    uint64_t immediate(int size);

    // general operands
    void genIndex(int gen, uint8_t& idx) { if (gen >= 28) idx = fetch(); }
    Op gen(int g, uint8_t idx, int size, bool flt);
    uint32_t read(const Op& o, int size);
    uint64_t read64(const Op& o);
    void write(const Op& o, uint32_t v, int size);
    void write64(const Op& o, uint64_t v);
    uint32_t address(const Op& o);
    float readF(const Op& o);
    double readD(const Op& o);
    void writeF(const Op& o, float v);
    void writeD(const Op& o, double v);

    void trap(Vec v);
    void interrupt(Vec v);
    void enter(uint32_t desc);
    bool condition(int c) const;
    void compare(uint32_t a, uint32_t b, int size);
    uint32_t add(uint32_t a, uint32_t b, bool c, int size);
    uint32_t sub(uint32_t a, uint32_t b, bool c, int size);
    bool bitBase(Op& base, int32_t offset, int& bit, int& size);

    void format0(uint8_t b0);
    void format1(uint8_t b0);
    void format2(uint16_t op);
    void format3(uint16_t op);
    void format4(uint16_t op);
    void format5(uint32_t op);
    void format6(uint32_t op);
    void format7(uint32_t op);
    void format8(uint32_t op);
    void format9(uint32_t op);
    void format11(uint32_t op);
};
