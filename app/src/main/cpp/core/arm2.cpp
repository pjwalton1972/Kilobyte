// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "arm2.h"

namespace {
inline uint32_t ror32(uint32_t v, int n) { n &= 31; return n ? (v >> n) | (v << (32 - n)) : v; }
bool dabort = false;          // the data access in progress was refused
}

void ARM2::reset() {
    setMode(SVC);
    psr = I | F | SVC;
    pc = 0;
    irqLine = fiqLine = false;
}

uint32_t& ARM2::userReg(int n) {
    int m = mode();
    if (n >= 8 && n <= 14) {
        if (m == FIQ) return usrBank[n - 8];
        if (n >= 13 && m != USR) return usrBank[n - 8];
    }
    return r[n];
}

void ARM2::setMode(int m) {
    int old = mode();
    if (m == old) return;
    // Put the outgoing mode's registers away...
    if (old == FIQ) {
        for (int i = 0; i < 7; i++) fiqBank[i] = r[8 + i];
    } else {
        for (int i = 0; i < 5; i++) usrBank[i] = r[8 + i];
        uint32_t* b = old == USR ? usrBank + 5 : old == IRQ ? irqBank : svcBank;
        b[0] = r[13]; b[1] = r[14];
    }
    // ...and bring in the new one's.
    if (m == FIQ) {
        for (int i = 0; i < 7; i++) r[8 + i] = fiqBank[i];
    } else {
        for (int i = 0; i < 5; i++) r[8 + i] = usrBank[i];
        uint32_t* b = m == USR ? usrBank + 5 : m == IRQ ? irqBank : svcBank;
        r[13] = b[0]; r[14] = b[1];
    }
    psr = (psr & ~3u) | uint32_t(m);
}

void ARM2::setR15(uint32_t v, bool withPsr) {
    pc = v & 0x03FFFFFC;
    if (!withPsr) return;
    if (mode() == USR) {
        psr = (psr & 0x0FFFFFFF) | (v & 0xF0000000);
    } else {
        uint32_t np = v & 0xFC000003;
        setMode(int(np & 3));
        psr = np;
    }
}

void ARM2::exception(uint32_t vector, int newMode, bool fiqOff, uint32_t ret) {
    uint32_t old = (ret & 0x03FFFFFC) | psr;
    setMode(newMode);
    r[14] = old;
    psr |= I;
    if (fiqOff) psr |= F;
    pc = vector;
    cyc += 3;
}

bool ARM2::cond(uint32_t op) const {
    bool n = psr & N, z = psr & Z, c = psr & C, v = psr & V;
    switch (op >> 28) {
        case 0: return z;
        case 1: return !z;
        case 2: return c;
        case 3: return !c;
        case 4: return n;
        case 5: return !n;
        case 6: return v;
        case 7: return !v;
        case 8: return c && !z;
        case 9: return !c || z;
        case 10: return n == v;
        case 11: return n != v;
        case 12: return !z && n == v;
        case 13: return z || n != v;
        case 14: return true;
        default: return false;
    }
}

uint32_t ARM2::shiftOp(uint32_t v, int type, int amount, bool byReg, bool& carry) const {
    carry = psr & C;
    switch (type) {
        case 0:                                         // LSL
            if (amount == 0) return v;
            if (amount < 32) { carry = (v >> (32 - amount)) & 1; return v << amount; }
            carry = amount == 32 ? (v & 1) : false;
            return 0;
        case 1:                                         // LSR (#0 means #32)
            if (amount == 0) { if (byReg) return v; amount = 32; }
            if (amount < 32) { carry = (v >> (amount - 1)) & 1; return v >> amount; }
            carry = amount == 32 ? (v >> 31) : false;
            return 0;
        case 2:                                         // ASR (#0 means #32)
            if (amount == 0) { if (byReg) return v; amount = 32; }
            if (amount < 32) { carry = (int32_t(v) >> (amount - 1)) & 1; return uint32_t(int32_t(v) >> amount); }
            carry = v >> 31;
            return (v & 0x80000000u) ? 0xFFFFFFFFu : 0;
        default:                                        // ROR (#0 means RRX)
            if (amount == 0) {
                if (byReg) return v;
                carry = v & 1;
                return (v >> 1) | ((psr & C) ? 0x80000000u : 0);
            }
            amount &= 31;
            if (amount == 0) { carry = v >> 31; return v; }
            carry = (v >> (amount - 1)) & 1;
            return ror32(v, amount);
    }
}

uint32_t ARM2::load32(uint32_t a) {
    if (a & 0xFC000000u) { dabort = true; return 0; }   // address exception: treated as an abort
    cyc += 1;
    bus->abort = false;
    uint32_t v = bus->read32(a & 0x03FFFFFF);   // the bus aligns (the MEMC sees A0-A1 on a CAM write)
    if (bus->abort) dabort = true;
    return v;
}

uint8_t ARM2::load8(uint32_t a) {
    if (a & 0xFC000000u) { dabort = true; return 0; }
    cyc += 1;
    bus->abort = false;
    uint8_t v = bus->read8(a & 0x03FFFFFF);
    if (bus->abort) dabort = true;
    return v;
}

void ARM2::store32(uint32_t a, uint32_t v) {
    if (a & 0xFC000000u) { dabort = true; return; }
    cyc += 1;
    bus->abort = false;
    bus->write32(a & 0x03FFFFFF, v);
    if (bus->abort) dabort = true;
}

void ARM2::store8(uint32_t a, uint8_t v) {
    if (a & 0xFC000000u) { dabort = true; return; }
    cyc += 1;
    bus->abort = false;
    bus->write8(a & 0x03FFFFFF, v);
    if (bus->abort) dabort = true;
}

int ARM2::step() {
    cyc = 0;
    if (fiqLine && !(psr & F)) { exception(0x1C, FIQ, true, pc + 4); return cyc; }
    if (irqLine && !(psr & I)) { exception(0x18, IRQ, false, pc + 4); return cyc; }
    instrAddr = pc;
    bus->user = mode() == USR;
    bus->abort = false;
    uint32_t op = bus->fetch(pc);
    cyc += 1;
    if (bus->abort) { exception(0x0C, SVC, false, pc + 4); return cyc; }    // prefetch abort
    pc = (pc + 4) & 0x03FFFFFC;
    if (!cond(op)) return cyc;
    dabort = false;
    switch ((op >> 25) & 7) {
        case 0:
            if ((op & 0x0FC000F0) == 0x00000090) { multiply(op); break; }
            if ((op & 0x90) == 0x90) { exception(0x04, SVC, false, instrAddr + 4); break; }   // SWP etc: not on the ARM2
            dataProc(op);
            break;
        case 1:
            dataProc(op);
            break;
        case 2:
            singleTransfer(op);
            break;
        case 3:
            if (op & 0x10) { exception(0x04, SVC, false, instrAddr + 4); break; }          // undefined
            singleTransfer(op);
            break;
        case 4:
            blockTransfer(op);
            break;
        case 5: {                                           // B, BL
            int32_t off = int32_t(op << 8) >> 6;
            if (op & 0x01000000) r[14] = r15();             // the return address with the PSR
            pc = (instrAddr + 8 + uint32_t(off)) & 0x03FFFFFC;
            cyc += 2;
            break;
        }
        case 6:                                             // coprocessor transfers: no coprocessors here
            exception(0x04, SVC, false, instrAddr + 4);
            break;
        default:
            if (op & 0x01000000) exception(0x08, SVC, false, instrAddr + 4);   // SWI
            else exception(0x04, SVC, false, instrAddr + 4);                    // CDP, MRC, MCR
            break;
    }
    if (dabort) {
        dabort = false;
        exception(0x10, SVC, false, instrAddr + 8);
    }
    return cyc;
}

void ARM2::dataProc(uint32_t op) {
    int opc = (op >> 21) & 15;
    bool s = op & 0x00100000;
    int rn = (op >> 16) & 15, rd = (op >> 12) & 15;
    bool carry = psr & C;
    uint32_t op2;
    bool regShift = false;
    if (op & 0x02000000) {
        int rot = int((op >> 8) & 15) * 2;
        op2 = ror32(op & 0xFF, rot);
        if (rot) carry = op2 >> 31;
    } else {
        int rm = op & 15, type = (op >> 5) & 3;
        regShift = op & 0x10;
        uint32_t vm = rm == 15 ? ((instrAddr + (regShift ? 12 : 8)) & 0x03FFFFFC) | psr : r[rm];
        int amount;
        if (regShift) {
            int rs = (op >> 8) & 15;
            amount = int((rs == 15 ? instrAddr + 12 : r[rs]) & 0xFF);
            cyc += 1;
        } else {
            amount = int((op >> 7) & 31);
        }
        op2 = shiftOp(vm, type, amount, regShift, carry);
    }
    uint32_t vn = rn == 15 ? ((instrAddr + (regShift ? 12 : 8)) & 0x03FFFFFC) : r[rn];
    uint32_t res = 0;
    bool logical = false, write = true;
    uint64_t wide;
    bool cOut = carry, vOut = psr & V;
    auto addc = [&](uint32_t a, uint32_t b, uint32_t cin) {
        wide = uint64_t(a) + b + cin;
        uint32_t rr = uint32_t(wide);
        cOut = wide >> 32;
        vOut = ((a ^ rr) & (b ^ rr)) >> 31;
        return rr;
    };
    switch (opc) {
        case 0x0: res = vn & op2; logical = true; break;                       // AND
        case 0x1: res = vn ^ op2; logical = true; break;                       // EOR
        case 0x2: res = addc(vn, ~op2, 1); break;                              // SUB
        case 0x3: res = addc(op2, ~vn, 1); break;                              // RSB
        case 0x4: res = addc(vn, op2, 0); break;                               // ADD
        case 0x5: res = addc(vn, op2, (psr & C) ? 1 : 0); break;               // ADC
        case 0x6: res = addc(vn, ~op2, (psr & C) ? 1 : 0); break;              // SBC
        case 0x7: res = addc(op2, ~vn, (psr & C) ? 1 : 0); break;              // RSC
        case 0x8: res = vn & op2; logical = true; write = false; break;        // TST
        case 0x9: res = vn ^ op2; logical = true; write = false; break;        // TEQ
        case 0xA: res = addc(vn, ~op2, 1); write = false; break;               // CMP
        case 0xB: res = addc(vn, op2, 0); write = false; break;                // CMN
        case 0xC: res = vn | op2; logical = true; break;                       // ORR
        case 0xD: res = op2; logical = true; break;                            // MOV
        case 0xE: res = vn & ~op2; logical = true; break;                      // BIC
        default: res = ~op2; logical = true; break;                            // MVN
    }
    if (!write) {
        if (!s) return;                                 // not a real instruction on the ARM2
        if (rd == 15) { setR15(pc | (res & 0xFC000003), true); return; }    // TSTP, TEQP...: the PSR from the result
    }
    if (rd == 15 && write) {
        if (s) setR15(res, true);
        else pc = res & 0x03FFFFFC;
        cyc += 2;
        return;
    }
    if (write) r[rd] = res;
    if (s) {
        uint32_t f = psr & ~(N | Z | C | V);
        if (res & 0x80000000u) f |= N;
        if (res == 0) f |= Z;
        if (logical) { if (carry) f |= C; if (psr & V) f |= V; }
        else { if (cOut) f |= C; if (vOut) f |= V; }
        psr = f;
    }
}

void ARM2::multiply(uint32_t op) {
    int rd = (op >> 16) & 15, rn = (op >> 12) & 15, rs = (op >> 8) & 15, rm = op & 15;
    uint32_t vs = r[rs];
    uint32_t res = r[rm] * vs;
    if (op & 0x00200000) res += r[rn];
    // Two bits of the multiplier a cycle, stopping when the rest are zero.
    int m = 1;
    for (uint32_t t = vs; t && m < 16; t >>= 2) m++;
    cyc += m;
    if (rd != 15) r[rd] = res;
    if (op & 0x00100000) {
        psr &= ~(N | Z);
        if (res & 0x80000000u) psr |= N;
        if (res == 0) psr |= Z;
    }
}

void ARM2::singleTransfer(uint32_t op) {
    bool pre = op & 0x01000000, up = op & 0x00800000, byte = op & 0x00400000, wb = op & 0x00200000, load = op & 0x00100000;
    int rn = (op >> 16) & 15, rd = (op >> 12) & 15;
    uint32_t off;
    if (op & 0x02000000) {
        int rm = op & 15;
        bool carry;
        uint32_t vm = rm == 15 ? ((instrAddr + 8) & 0x03FFFFFC) | psr : r[rm];
        off = shiftOp(vm, (op >> 5) & 3, int((op >> 7) & 31), false, carry);
    } else {
        off = op & 0xFFF;
    }
    uint32_t base = rn == 15 ? ((instrAddr + 8) & 0x03FFFFFC) : r[rn];
    uint32_t moved = up ? base + off : base - off;
    uint32_t addr = pre ? moved : base;
    bool userMode = mode() == USR || (!pre && wb);      // LDRT/STRT: user mode access
    bus->user = userMode;
    bool writeBack = (!pre || wb) && rn != 15;
    cyc += 2;
    if (load) {
        uint32_t v;
        if (byte) v = load8(addr);
        else v = ror32(load32(addr), int(addr & 3) * 8);   // the ARM2 rotates a misaligned word
        bus->user = mode() == USR;
        if (writeBack) r[rn] = moved;
        if (dabort) return;
        if (rd == 15) { pc = v & 0x03FFFFFC; cyc += 2; }
        else r[rd] = v;
    } else {
        uint32_t v = rd == 15 ? ((instrAddr + 12) & 0x03FFFFFC) | psr : r[rd];
        if (byte) store8(addr, uint8_t(v));
        else store32(addr, v);
        bus->user = mode() == USR;
        if (writeBack) r[rn] = moved;
    }
}

void ARM2::blockTransfer(uint32_t op) {
    bool pre = op & 0x01000000, up = op & 0x00800000, sBit = op & 0x00400000, wb = op & 0x00200000, load = op & 0x00100000;
    int rn = (op >> 16) & 15;
    uint32_t list = op & 0xFFFF;
    int n = 0;
    for (uint32_t t = list; t; t &= t - 1) n++;
    uint32_t base = r[rn];
    uint32_t addr, wbVal;
    if (up) { addr = pre ? base + 4 : base; wbVal = base + uint32_t(n) * 4; }
    else { addr = base - uint32_t(n) * 4 + (pre ? 0 : 4); wbVal = base - uint32_t(n) * 4; }
    if (n == 0) return;
    cyc += n + 1;
    bool userBank = sBit && !(load && (list & 0x8000));    // ^ without R15 loaded: the user registers
    bool first = true;
    if (load) {
        uint32_t loaded[16];
        int got = 0;
        for (int i = 0; i < 16; i++) {
            if (!(list & (1u << i))) continue;
            loaded[i] = load32(addr);
            addr += 4;
            if (dabort) break;
            got |= 1 << i;
        }
        if (wb && rn != 15) r[rn] = wbVal;
        if (dabort) return;
        for (int i = 0; i < 15; i++) {
            if (!(got & (1 << i))) continue;
            if (userBank) userReg(i) = loaded[i];
            else r[i] = loaded[i];
        }
        if (got & 0x8000) {
            setR15(loaded[15], sBit);
            cyc += 2;
        }
    } else {
        for (int i = 0; i < 16; i++) {
            if (!(list & (1u << i))) continue;
            uint32_t v;
            if (i == 15) v = ((instrAddr + 12) & 0x03FFFFFC) | psr;
            else v = userBank ? userReg(i) : r[i];
            store32(addr, v);
            addr += 4;
            // The base is written back after the first transfer, so a later store of it sees the new value.
            if (first && wb && rn != 15) r[rn] = wbVal;
            first = false;
            if (dabort) break;
        }
    }
}
