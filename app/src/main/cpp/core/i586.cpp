// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// What the Pentium MMX adds to the 486: model-specific registers, debug
// registers that work, CR4, CMPXCHG8B, virtual-8086 interrupts, the MMX
// instructions' decoding, and its clock counts. Part of CpuX86 (i386.h).
#include "i386.h"
#include "mmx.h"

// ---------------------------------------------------------------- one instruction with extras

// Breakpoints, alignment checks and the resume flag; otherwise as execute().
int CpuX86::execSpecial() {
    if (dbgOn && !(eflags & RF)) {
        uint32_t lin = seg[CS].base + eip, hit = 0;
        for (int i = 0; i < 4; i++)
            if (((dr[7] >> (2 * i)) & 3) && !((dr[7] >> (16 + 4 * i)) & 3) && dr[i] == lin) hit |= 1u << i;
        if (hit) { dr[6] |= hit; faultNoErr(1); }
    }
    eflags &= ~uint32_t(RF);             // it lasts one instruction (IRET may set it again)
    acOn = (eflags & AC) && (cr0 & CR0_AM) && cpl == 3;
    int c = execute();
    acOn = false;
    return c;
}

void CpuX86::restartIfIntr() {
    if (!(eflags & IF) || !bus->intr()) return;
    excDepth = -2;                       // step() puts everything back
    throw Fault{ 0, false, 0 };
}

// ---------------------------------------------------------------- debug registers

void CpuX86::updateDebug() {
    bool old = dataBp;
    dbgOn = model >= M586 && (dr[7] & 0xFF);
    dataBp = false;
    if (dbgOn)
        for (int i = 0; i < 4; i++)
            if (((dr[7] >> (2 * i)) & 3) && ((dr[7] >> (16 + 4 * i)) & 1)) dataBp = true;   // 01 writes, 11 both
    if (dataBp || old) flushTlb();
}

static inline bool overlaps(uint32_t a, int alen, uint32_t bp, uint32_t len) {
    static const uint8_t size[4] = { 1, 2, 8, 4 };   // 10 is undefined here
    uint32_t n = size[len & 3];
    if (n == 8) n = 1;
    bp &= ~(n - 1);
    return a < bp + n && a + uint32_t(alen) > bp;
}

void CpuX86::watchMem(uint32_t lin, int size, bool write) {
    for (int i = 0; i < 4; i++) {
        uint32_t c = dr[7] >> (16 + 4 * i);
        if (!((dr[7] >> (2 * i)) & 3) || !(c & 1) || (!write && (c & 3) != 3)) continue;
        if (overlaps(lin, size, dr[i], c >> 2)) dbgPend |= 1u << i;
    }
}

void CpuX86::watchIo(uint16_t port, int size) {
    if (!(cr4 & CR4_DE)) return;
    for (int i = 0; i < 4; i++) {
        uint32_t c = dr[7] >> (16 + 4 * i);
        if (((dr[7] >> (2 * i)) & 3) && (c & 3) == 2 && overlaps(port, size, dr[i], c >> 2)) dbgPend |= 1u << i;
    }
}

void CpuX86::moveDebugReg(bool write) {
    int n = reg;
    if (n == 4 || n == 5) {
        if (cr4 & CR4_DE) faultNoErr(6);
        n += 2;
    }
    if (dr[7] & 0x2000) {                // DR7.GD: the debugger guards its registers
        dr[7] &= ~0x2000u;
        dr[6] |= 0x2000;
        faultNoErr(1);
    }
    if (!write) { r[rm] = dr[n]; return; }
    uint32_t v = r[rm];
    if (n == 6) v = (v & 0x0000E00Fu) | 0xFFFF0FF0u;
    if (n == 7) v = (v & 0xFFFF23FFu) | 0x400;
    dr[n] = v;
    updateDebug();
}

// ---------------------------------------------------------------- control and model-specific registers

void CpuX86::loadCr4(uint32_t v) {
    if (v & ~uint32_t(CR4_VME | CR4_PVI | CR4_TSD | CR4_DE | CR4_PSE | CR4_MCE | CR4_PCE)) fault(13, 0);
    uint32_t old = cr4;
    cr4 = v;
    if ((old ^ v) & CR4_PSE) flushTlb();
}

void CpuX86::flushPage(uint32_t lin) {
    if (tlb4M) { flushTlb(); tlb4M = false; return; }
    int i = (lin >> 12) & (TLB_SIZE - 1);
    tlbR[i].tag = tlbW[i].tag = 0;
    fetchCodePageTag = 1; fetchHost = nullptr;
    if (jit) X86Jit::flushPage(jit, lin);
}

// The event counters count clocks if told to; other events stay at zero.
uint64_t CpuX86::readCtr(int i) const {
    uint32_t c = cesr >> (16 * i);
    bool on = ((c >> 6) & 4) && ((c >> 6) & 3);
    return (ctr[i] + (on ? tsc() - ctrStart[i] : 0)) & 0xFFFFFFFFFFull;
}

void CpuX86::rdmsr() {
    if (pmode() && cpl != 0) fault(13, 0);
    uint64_t v;
    switch (r[ECX]) {
    case 0x00: v = mcAddr; break;
    case 0x01: v = mcType; mcType &= ~uint64_t(1); break;
    case 0x02: case 0x04: case 0x05: case 0x06: case 0x07: case 0x08: case 0x09:
    case 0x0B: case 0x0C: case 0x0D: case 0x0E: v = 0; break;    // cache, TLB and branch test registers
    case 0x10: v = tsc(); break;
    case 0x11: v = cesr; break;
    case 0x12: case 0x13: v = readCtr(int(r[ECX] - 0x12)); break;
    default: fault(13, 0);
    }
    r[EAX] = uint32_t(v); r[EDX] = uint32_t(v >> 32);
}

void CpuX86::wrmsr() {
    if (pmode() && cpl != 0) fault(13, 0);
    uint64_t v = (uint64_t(r[EDX]) << 32) | r[EAX];
    switch (r[ECX]) {
    case 0x00: mcAddr = v; break;
    case 0x01: mcType = v; break;
    case 0x02: case 0x04: case 0x05: case 0x06: case 0x07: case 0x08: case 0x09:
    case 0x0B: case 0x0C: case 0x0D: case 0x0E: break;
    case 0x10: tscBase += v - tsc(); break;
    case 0x11: {
        uint64_t a = readCtr(0), b = readCtr(1);
        cesr = uint32_t(v) & 0x03FF03FFu;
        ctr[0] = a; ctr[1] = b; ctrStart[0] = ctrStart[1] = tsc();
        break;
    }
    case 0x12: case 0x13: ctr[r[ECX] - 0x12] = v & 0xFFFFFFFFFFull; ctrStart[r[ECX] - 0x12] = tsc(); break;
    default: fault(13, 0);
    }
}

void CpuX86::cmpxchg8b() {
    modrm();
    if (mod == 3 || reg != 1) faultNoErr(6);
    uint64_t m = rd64(eaSeg, eaOff), a = (uint64_t(r[EDX]) << 32) | r[EAX];
    if (m == a) { wr64(eaSeg, eaOff, (uint64_t(r[ECX]) << 32) | r[EBX]); eflags |= ZF; return; }
    wr64(eaSeg, eaOff, m);               // it always writes
    r[EAX] = uint32_t(m); r[EDX] = uint32_t(m >> 32);
    eflags &= ~uint32_t(ZF);
}

// ---------------------------------------------------------------- virtual-8086 interrupts

// INT n in virtual-8086 mode with IOPL below 3 or the extensions on: a bitmap
// below the TSS's I/O map says which go straight to the 8086 program's own
// handler, through the vectors at address 0.
void CpuX86::softIntV86(uint8_t vec) {
    bool direct = false;
    if (vme()) {
        if (tr.limit < 0x67) fault(13, 0);
        uint32_t off = uint32_t(srd16(tr.base + 0x66)) - 32 + (vec >> 3);
        if (off > tr.limit) fault(13, 0);
        direct = !((srd8(tr.base + off) >> (vec & 7)) & 1);
    }
    if (!direct) {
        if (iopl() < 3) fault(13, 0);
        interrupt(vec, INT_SOFT, false, 0, eip);
        return;
    }
    uint32_t v = lrd32(uint32_t(vec) * 4);
    uint32_t fl = readFlags();
    bool virt = iopl() < 3;
    if (virt) fl = (fl & ~uint32_t(IF)) | IOPL | ((eflags & VIF) ? uint32_t(IF) : 0u);
    uint32_t s0 = sp();
    wr16(SS, (s0 - 2) & 0xFFFF, uint16_t(fl));
    wr16(SS, (s0 - 4) & 0xFFFF, seg[CS].sel);
    wr16(SS, (s0 - 6) & 0xFFFF, uint16_t(eip));
    setSp(s0 - 6);
    loadSeg(CS, uint16_t(v >> 16));
    eip = v & 0xFFFF;
    eflags &= ~uint32_t(TF | NT | (virt ? VIF : IF));
    tookInt = true;
}

// ---------------------------------------------------------------- MMX

int CpuX86::mmxOp(uint8_t op) {
    if (op == 0x77) {
        if (cr0 & CR0_EM) faultNoErr(6);
        if (cr0 & CR0_TS) faultNoErr(7);
        fpu5->wait();
        fpu5->emms();
        return 1;
    }
    modrm();
    if (cr0 & CR0_EM) faultNoErr(6);
    MmxFn shift = nullptr;
    if (op >= 0x71 && op <= 0x73) {
        shift = mod == 3 ? mmxShiftFn(op, reg) : nullptr;
        if (!shift) faultNoErr(6);
    }
    if (cr0 & CR0_TS) faultNoErr(7);
    fpu5->wait();
    // A memory operand that faults must leave the FPU's state alone, so the
    // change to MMX registers comes after it is read.
    if (shift) {
        uint64_t n = fetch8();
        if (!x87.mmx) fpu5->enterMmx();
        setMM(rm, shift(x87.man[rm], n));
        return 1;
    }
    if (op == 0x7E || op == 0x7F) {
        uint64_t v = x87.mmx ? x87.man[reg] : fpu5->get(reg).m;
        if (mod != 3) { if (op == 0x7E) wr32(eaSeg, eaOff, uint32_t(v)); else wr64(eaSeg, eaOff, v); }
        if (!x87.mmx) fpu5->enterMmx();
        if (mod == 3) { if (op == 0x7E) r[rm] = uint32_t(v); else setMM(rm, v); }
        return 1;
    }
    uint64_t b = 0;
    if (op == 0x6E) b = getRM(4);
    else if (mod != 3) b = op <= 0x62 ? rd32(eaSeg, eaOff) : rd64(eaSeg, eaOff);
    if (!x87.mmx) fpu5->enterMmx();
    if (mod == 3 && op != 0x6E) b = x87.man[rm];
    setMM(reg, op == 0x6E || op == 0x6F ? b : mmxFn[op](x87.man[reg], b));
    return 1;
}

// ---------------------------------------------------------------- state

void CpuX86::serialize586(StateIO& s) {
    fpu5->serialize(s);
    s.v(tscBase); s.v(mcAddr); s.v(mcType); s.v(cesr); s.arr(ctr); s.arr(ctrStart);
    if (!s.saving) updateDebug();
}

// ---------------------------------------------------------------- clocks

// From Intel's Pentium manual (volume 3, appendix F), for cache hits. An entry
// is the clocks with a register operand and what a memory operand adds; 0 in
// the first keeps the clocks execute() gave.
struct P5Clocks {
    uint8_t reg[512], mem[512];
    void set(int op, int n, int m = 0) { reg[op] = uint8_t(n); mem[op] = uint8_t(m); }
    void range(int a, int b, int n, int m = 0) { for (int i = a; i <= b; i++) set(i, n, m); }
    P5Clocks() {
        for (int i = 0; i < 512; i++) { reg[i] = 1; mem[i] = 0; }
        for (int i = 0; i < 0x40; i += 8) {
            mem[i + 2] = mem[i + 3] = 1;
            set(i, 1, i == 0x38 ? 1 : 2); set(i + 1, 1, i == 0x38 ? 1 : 2);
            set(i + 6, 1); set(i + 7, 3);
        }
        range(0x27, 0x27, 3); range(0x2F, 0x2F, 3); range(0x37, 0x37, 3); range(0x3F, 0x3F, 3);
        set(0x60, 5); set(0x61, 5); set(0x62, 8); set(0x63, 7);
        set(0x69, 10); set(0x6B, 10);
        range(0x6C, 0x6F, 0);
        range(0x80, 0x83, 1, 2);
        set(0x84, 1, 1); set(0x85, 1, 1);
        set(0x86, 3); set(0x87, 3); set(0x8C, 1); set(0x8D, 1); set(0x8E, 2, 1); set(0x8F, 3);
        range(0x91, 0x97, 2); set(0x98, 3); set(0x99, 2); set(0x9A, 4); set(0x9C, 4); set(0x9D, 6); set(0x9E, 2); set(0x9F, 2);
        range(0xA4, 0xA7, 0); range(0xAA, 0xAF, 0);
        set(0xC0, 1, 2); set(0xC1, 1, 2); set(0xC2, 3); set(0xC3, 2); set(0xC4, 4); set(0xC5, 4); set(0xC8, 11); set(0xC9, 3);
        set(0xCA, 4); set(0xCB, 4); set(0xCC, 13); set(0xCD, 16); set(0xCE, 4); set(0xCF, 8);
        set(0xD0, 1, 2); set(0xD1, 1, 2); set(0xD2, 4); set(0xD3, 4); set(0xD4, 18); set(0xD5, 10); set(0xD7, 4);
        range(0xD8, 0xDF, 0);
        set(0xE0, 5); set(0xE1, 5); set(0xE2, 5); set(0xE3, 5);
        range(0xE4, 0xE7, 0); range(0xEC, 0xEF, 0); set(0xEA, 3);
        set(0xF4, 4); set(0xF5, 2); set(0xF8, 2); set(0xF9, 2); set(0xFA, 7); set(0xFB, 7); set(0xFC, 2); set(0xFD, 2);
        range(0xF6, 0xF7, 0); set(0xFE, 1, 2); set(0xFF, 0);
        for (int i : { 0x100, 0x101, 0x102, 0x103 }) set(i, 6);
        set(0x106, 10); set(0x108, 15); set(0x109, 200); set(0x120, 4); set(0x121, 11); set(0x122, 12); set(0x123, 12);
        set(0x130, 35); set(0x131, 6); set(0x132, 22); set(0x133, 10);
        range(0x190, 0x19F, 1, 1);
        set(0x1A1, 3); set(0x1A9, 3); set(0x1A2, 14);
        set(0x1A3, 4, 5); set(0x1AB, 7, 6); set(0x1B3, 7, 6); set(0x1BB, 7, 6); set(0x1BA, 4, 4);
        for (int i : { 0x1A4, 0x1A5, 0x1AC, 0x1AD }) set(i, 4);
        set(0x1AF, 10); set(0x1B0, 5, 1); set(0x1B1, 5, 1); set(0x1B2, 4); set(0x1B4, 4); set(0x1B5, 4);
        for (int i : { 0x1B6, 0x1B7, 0x1BE, 0x1BF }) set(i, 3);
        set(0x1BC, 0); set(0x1BD, 0); set(0x1C0, 3, 1); set(0x1C1, 3, 1); set(0x1C7, 10);
        range(0x1D1, 0x1FE, 1, 0); range(0x160, 0x177, 1, 0); set(0x17E, 1); set(0x17F, 1);
    }
};
static const P5Clocks p5;

// Throughput rather than latency for the pipelined operations.
static int fpuClocks(uint8_t op, int mod, int reg, int rm) {
    if (mod == 3 && op == 0xD9) {
        switch (0xC0 | reg << 3 | rm) {
        case 0xE4: return 1; case 0xE5: return 17;
        case 0xE8: case 0xEE: return 2; case 0xE9: case 0xEA: case 0xEB: case 0xEC: case 0xED: return 5;
        case 0xF0: return 40; case 0xF1: return 90; case 0xF2: return 100; case 0xF3: return 100; case 0xF4: return 13;
        case 0xF5: return 40; case 0xF8: return 40; case 0xF9: return 100; case 0xFA: return 70; case 0xFB: return 90;
        case 0xFC: return 9; case 0xFD: return 20; case 0xFE: case 0xFF: return 65;
        }
        return 1;
    }
    bool arith = op == 0xD8 || op == 0xDC || op == 0xDA || op == 0xDE;
    if (arith) {
        int n = reg == 1 ? 2 : reg >= 6 ? 39 : 1;
        return n + (mod != 3 && (op == 0xDA || op == 0xDE) ? 3 : 0);
    }
    if (mod == 3) return op == 0xDB ? (rm == 3 ? 12 : 9) : op == 0xDF ? 2 : 1;
    switch (op) {
    case 0xD9: return reg == 0 ? 1 : reg <= 3 ? 2 : reg == 4 ? 32 : reg == 5 ? 7 : reg == 6 ? 48 : 2;
    case 0xDB: return reg == 0 ? 3 : reg <= 3 ? 6 : 3;
    case 0xDD: return reg == 0 ? 1 : reg <= 3 ? 2 : reg == 4 ? 70 : reg == 6 ? 124 : 2;
    default: return reg == 0 || reg == 5 ? 3 : reg == 4 ? 48 : reg == 6 ? 148 : 6;
    }
}

int CpuX86::p5Cycles(int c) {
    int op = curOp;
    if (p5.reg[op]) {
        // Conditional and near jumps are taken as predicted.
        if (op != 0xC8) cyc = 0;         // ENTER's levels stay
        return p5.reg[op] + (mod != 3 ? p5.mem[op] : 0);
    }
    switch (op) {
    case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF:
        return fpuClocks(uint8_t(op), mod, reg, rm);
    case 0xF6: case 0xF7: {
        bool b = op == 0xF6;
        cyc = 0;
        switch (reg) {
        case 0: case 1: return mod == 3 ? 1 : 2;
        case 2: case 3: return mod == 3 ? 1 : 3;
        case 4: case 5: return b || !os32 ? 11 : 10;
        case 6: return b ? 17 : os32 ? 41 : 25;
        default: return b ? 22 : os32 ? 46 : 30;
        }
    }
    case 0xFF:
        cyc = 0;
        switch (reg) {
        case 0: case 1: return mod == 3 ? 1 : 3;
        case 2: case 4: return 2;
        case 3: return 5;
        case 5: return 4;
        default: return mod == 3 ? 1 : 2;
        }
    case 0x1BC: case 0x1BD: cyc = 0; return c;
    // Strings: execute() left 5 plus so many a turn in cyc for the REP forms.
    case 0xA4: case 0xA5: cyc = rep ? 13 + (cyc - 5) / 3 : 4; return 0;
    case 0xA6: case 0xA7: cyc = rep ? 9 + (cyc - 5) / 5 * 4 : 5; return 0;
    case 0xAA: case 0xAB: cyc = rep ? 9 + (cyc - 5) / 2 : 3; return 0;
    case 0xAC: case 0xAD: cyc = rep ? 7 + (cyc - 5) : 2; return 0;
    case 0xAE: case 0xAF: cyc = rep ? 8 + (cyc - 5) : 4; return 0;
    }
    return c;
}
