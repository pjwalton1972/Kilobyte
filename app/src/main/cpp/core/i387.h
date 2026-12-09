// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Intel 80387 / 486DX floating-point unit. Registers are held as the host's
// widest float (128-bit quad on ARM64, 80-bit on x86-64), so 64-bit integer
// loads and stores round-trip exactly; the 80-bit memory format is converted
// bit by bit.
#pragma once
#include "stateio.h"
#include <cstdint>

class CpuX86;

class I387 {
public:
    explicit I387(CpuX86* c) : cpu(c) { reset(); }
    void reset();
    // Execute an ESC instruction (D8-DF) whose ModR/M byte (and effective
    // address, for memory forms) the CPU has decoded.
    void exec(uint8_t op, uint8_t modrm);
    // FWAIT: report any pending unmasked exception.
    void wait();

    typedef long double F;
    uint16_t cw = 0x037F, sw = 0;
    uint8_t tag[8] = {};                 // per physical register: 0 valid, 1 zero, 2 special, 3 empty
    F st[8] = {};
    int top = 0;
    uint32_t fip = 0, fdp = 0; uint16_t fcs = 0, fds = 0, fop = 0;

    void serialize(StateIO& s);
    uint16_t tagWord() const;
    void setTagWord(uint16_t t);
    uint16_t statusWord() const { return uint16_t((sw & ~0x3800) | ((top & 7) << 11)); }

private:
    CpuX86* cpu;
    bool errorSignalled = false;

    F& ST(int i) { return st[(top + i) & 7]; }
    bool empty(int i) const { return tag[(top + i) & 7] == 3; }
    void push(F v);
    void pop();
    void setTag(int phys);
    bool checkPending();
    void raise(uint16_t flags);
    bool underflowCheck(int i);
    F indefinite() const;

    F rdMem(int kind);                   // 0 m32real 1 m32int 2 m64real 3 m16int
    void arith(int op, F& dst, F a, F b);
    void compare(F a, F b, bool quietNan);
    int64_t roundInt(F v);
    F roundToInt(F v);
    void storeInt(int bytes, F v);
    F load80(uint32_t seg, uint32_t off);
    void store80(uint32_t seg, uint32_t off, F v);
    void storeEnv(bool andInit);
    void loadEnv();
    int envSize() const;
    void fxam();
};
