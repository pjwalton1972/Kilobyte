// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Acorn ARM2 (ARMv2, 26-bit): the processor in the Archimedes A300/A400/A3000.
// R15 holds the PC (bits 2-25) and the PSR (N Z C V I F and the mode in bits
// 0-1). FIQ banks R8-R14, IRQ and SVC bank R13-R14. Multiply, no SWP;
// coprocessor instructions take the undefined-instruction trap (the floating
// point emulator lives there). Data and prefetch aborts come from the bus.
#pragma once
#include <cstdint>

class BusArm {
public:
    virtual ~BusArm() = default;
    // Addresses are 26-bit; a word access may carry A0-A1, which the bus ignores
    // for memory (the Archimedes MEMC reads them on a CAM write).
    virtual uint32_t read32(uint32_t a) = 0;
    virtual uint8_t read8(uint32_t a) = 0;
    virtual void write32(uint32_t a, uint32_t v) = 0;
    virtual void write8(uint32_t a, uint8_t v) = 0;
    virtual uint32_t fetch(uint32_t a) { return read32(a); }
    bool abort = false;      // set by the bus when the access is refused
    bool user = false;       // set by the CPU: the access is made in user mode
};

class ARM2 {
public:
    explicit ARM2(BusArm* b) : bus(b) {}
    enum : uint32_t { N = 0x80000000u, Z = 0x40000000u, C = 0x20000000u, V = 0x10000000u, I = 0x08000000u, F = 0x04000000u };
    enum { USR = 0, FIQ = 1, IRQ = 2, SVC = 3 };

    void reset();
    // Run one instruction (or take an interrupt); returns the cycles used.
    int step();
    void setIrq(bool on) { irqLine = on; }
    void setFiq(bool on) { fiqLine = on; }

    uint32_t r[16] = {};          // r[15] is not used: see pc and psr
    uint32_t pc = 0;              // address of the next instruction
    uint32_t psr = I | F | SVC;   // N Z C V I F (bits 31-26) and mode (bits 1-0)
    uint32_t usrBank[7] = {}, fiqBank[7] = {}, irqBank[2] = {}, svcBank[2] = {};
    bool irqLine = false, fiqLine = false;

    int mode() const { return int(psr & 3); }
    uint32_t r15() const { return (pc & 0x03FFFFFC) | psr; }
    void setMode(int m);
    // The user-mode copy of register n (for LDM/STM with ^).
    uint32_t& userReg(int n);

private:
    BusArm* bus;
    int cyc = 0;
    uint32_t instrAddr = 0;

    bool cond(uint32_t op) const;
    uint32_t shiftOp(uint32_t v, int type, int amount, bool byReg, bool& carry) const;
    void exception(uint32_t vector, int newMode, bool fiqOff, uint32_t ret);
    void setR15(uint32_t v, bool withPsr);
    uint32_t load32(uint32_t a);
    uint8_t load8(uint32_t a);
    void store32(uint32_t a, uint32_t v);
    void store8(uint32_t a, uint8_t v);
    void dataProc(uint32_t op);
    void singleTransfer(uint32_t op);
    void blockTransfer(uint32_t op);
    void multiply(uint32_t op);
};
