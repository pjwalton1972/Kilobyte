// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "ns32016.h"
#include <cmath>
#include <cstring>
#ifdef NS_TRACE
#include <cstdio>
#include <cstdlib>
#endif

namespace {
uint32_t maskOf(int s) { return s == 1 ? 0xFFu : s == 2 ? 0xFFFFu : 0xFFFFFFFFu; }
uint32_t signOf(int s) { return s == 1 ? 0x80u : s == 2 ? 0x8000u : 0x80000000u; }
int32_t sext(uint32_t v, int s) { return s == 1 ? int8_t(v) : s == 2 ? int16_t(v) : int32_t(v); }
int sizeOf(int i) { return i == 0 ? 1 : i == 1 ? 2 : i == 3 ? 4 : 0; }
uint32_t bitsF(float v) { uint32_t u; memcpy(&u, &v, 4); return u; }
float asF(uint32_t u) { float v; memcpy(&v, &u, 4); return v; }
uint64_t bitsD(double v) { uint64_t u; memcpy(&u, &v, 8); return u; }
double asD(uint64_t u) { double v; memcpy(&v, &u, 8); return v; }
uint32_t fieldMask(int len) { return len >= 32 ? 0xFFFFFFFFu : (1u << len) - 1; }
int32_t floorDiv8(int32_t v) { return v >= 0 ? v / 8 : -((7 - v) / 8); }
}

#ifdef NS_TRACE
uint64_t nsRing[NS_RING]; uint64_t nsRingPos = 0;
bool nsFrozen = false;
void nsRingMark(uint8_t ch) {
    static uint32_t last = 0;
    if (nsFrozen) return;
    nsRing[nsRingPos++ & (NS_RING - 1)] = 0xFF00000000000000ull | ch;
    last = last << 8 | ch;
    if (last == 0x6661696C) nsFrozen = true;       // "fail"
}
void nsRingDump(const char* f) { FILE* o = fopen(f, "wb"); uint64_t n = nsRingPos < NS_RING ? nsRingPos : NS_RING; for (uint64_t i = nsRingPos - n; i < nsRingPos; i++) fwrite(&nsRing[i & (NS_RING - 1)], 8, 1, o); fclose(o); }
#endif

int Ns32016::allRegisters(uint8_t* p) const {
    uint8_t* q = p;
    auto put = [&](const void* v, size_t n) { memcpy(q, v, n); q += n; };
    put(&pc, 4); put(R, sizeof R); put(sp, sizeof sp); put(&fp, 4); put(&sb, 4); put(&intbase, 4);
    put(&psr, 2); put(&mod, 2); put(&cfg, 1); put(f, sizeof f); put(&fsr, 4);
    put(&nmiPending, 1); put(&waiting, 1); put(&nmiHold, 1);
    return int(q - p);
}

void Ns32016::reset() {
    pc = 0xF00000;              // Pandora's entry, in the ROM
    psr = 0; cfg = 0; fsr = 0;
    nmiPending = false; waiting = false; nmiHold = false;
}

// ---------------------------------------------------------------- memory

uint32_t Ns32016::rd(uint32_t a, int size) {
    clocks += size == 4 ? 8 : 4;
    a &= 0xFFFFFF;
    if (a + 4 <= ramSize) {
        const uint8_t* p = ram + a;
        return size == 4 ? p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24 : size == 2 ? uint32_t(p[0] | p[1] << 8) : p[0];
    }
    uint32_t v = rd8(a);
    if (size > 1) v |= uint32_t(rd8(a + 1)) << 8;
    if (size > 2) v |= uint32_t(rd8(a + 2)) << 16 | uint32_t(rd8(a + 3)) << 24;
    return v;
}

void Ns32016::wr(uint32_t a, uint32_t v, int size) {
    clocks += size == 4 ? 8 : 4;
    a &= 0xFFFFFF;
    if (a + 4 <= ramSize) {
        uint8_t* p = ram + a;
        uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)};
        if (size == 4) { ramChanges += memcmp(p, b, 4) != 0; memcpy(p, b, 4); }
        else if (size == 2) { ramChanges += memcmp(p, b, 2) != 0; memcpy(p, b, 2); }
        else { ramChanges += *p != b[0]; *p = b[0]; }
        return;
    }
    wr8(a, uint8_t(v));
    if (size > 1) wr8(a + 1, uint8_t(v >> 8));
    if (size > 2) { wr8(a + 2, uint8_t(v >> 16)); wr8(a + 3, uint8_t(v >> 24)); }
}

// Displacements: 7, 14 or 30 bits, signed, high byte first.
int32_t Ns32016::disp() {
    uint8_t b = fetch();
    if (!(b & 0x80)) return (b & 0x40) ? int32_t(b | 0xFFFFFF80u) : b;
    if (!(b & 0x40)) {
        uint32_t v = uint32_t(b & 0x3F) << 8 | fetch();
        return (v & 0x2000) ? int32_t(v | 0xFFFFC000u) : int32_t(v);
    }
    uint32_t v = uint32_t(b & 0x3F) << 24;
    v |= uint32_t(fetch()) << 16; v |= uint32_t(fetch()) << 8; v |= fetch();
    return (v & 0x20000000) ? int32_t(v | 0xC0000000u) : int32_t(v);
}

uint64_t Ns32016::immediate(int size) {
    uint64_t v = 0;
    for (int i = 0; i < size; i++) v = v << 8 | fetch();
    return v;
}

// ---------------------------------------------------------------- operands

Ns32016::Op Ns32016::gen(int g, uint8_t idx, int size, bool flt) {
    Op o;
    if (g < 8) { o.k = flt ? Op::FREG : Op::REG; o.r = uint8_t(g); return o; }
    o.k = Op::MEM;
    if (g < 16) { o.a = R[g - 8] + disp(); return o; }
    switch (g) {
        case 16: case 17: case 18: {          // memory relative: disp2(disp1(FP/SP/SB))
            int32_t d1 = disp(), d2 = disp();
            uint32_t base = g == 16 ? fp : g == 17 ? SP() : sb;
            o.a = rd(base + d1, 4) + d2;
            return o;
        }
        case 20: o.k = Op::IMM; o.imm = immediate(size); return o;
        case 21: o.a = uint32_t(disp()); return o;
        case 22: {                             // external: EXT(disp1) + disp2
            int32_t d1 = disp(), d2 = disp();
            uint32_t link = rd(mod + 4, 4);
            o.a = rd(link + d1 * 4, 4) + d2;
            return o;
        }
        case 23: o.k = Op::TOS; o.a = SP(); return o;
        case 24: o.a = fp + disp(); return o;
        case 25: o.a = SP() + disp(); return o;
        case 26: o.a = sb + disp(); return o;
        case 27: o.a = startPc + disp(); return o;
        case 28: case 29: case 30: case 31: {  // scaled index: base[Rn:b/w/d/q]
            int base = idx >> 3;
            if (base == 20 || base >= 28) { trap(UND); o.k = Op::NONE; return o; }
            Op b = gen(base, 0, size, false);
            uint32_t ea = b.k == Op::REG ? R[b.r] : b.a;
            o.a = ea + uint32_t(int32_t(R[idx & 7]) * (1 << (g - 28)));
            return o;
        }
    }
    trap(UND);                                 // 19: reserved
    o.k = Op::NONE;
    return o;
}

uint32_t Ns32016::read(const Op& o, int size) {
    switch (o.k) {
        case Op::REG: return R[o.r] & maskOf(size);
        case Op::FREG: return f[o.r];
        case Op::MEM: return rd(o.a, size);
        case Op::TOS: return pop(size);
        case Op::IMM: return uint32_t(o.imm) & maskOf(size);
        default: return 0;
    }
}

uint64_t Ns32016::read64(const Op& o) {
    switch (o.k) {
        case Op::REG: return R[o.r & 6] | uint64_t(R[(o.r & 6) + 1]) << 32;
        case Op::FREG: return f[o.r & 6] | uint64_t(f[(o.r & 6) + 1]) << 32;
        case Op::MEM: return rd64(o.a);
        case Op::TOS: { uint64_t v = rd64(SP()); SP() += 8; return v; }
        case Op::IMM: return o.imm;
        default: return 0;
    }
}

void Ns32016::write(const Op& o, uint32_t v, int size) {
    switch (o.k) {
        case Op::REG: { uint32_t m = maskOf(size); R[o.r] = (R[o.r] & ~m) | (v & m); break; }
        case Op::FREG: f[o.r] = v; break;
        case Op::MEM: wr(o.a, v, size); break;
        case Op::TOS: push(v, size); break;
        default: break;                        // an immediate destination: ignored
    }
}

void Ns32016::write64(const Op& o, uint64_t v) {
    switch (o.k) {
        case Op::REG: R[o.r & 6] = uint32_t(v); R[(o.r & 6) + 1] = uint32_t(v >> 32); break;
        case Op::FREG: f[o.r & 6] = uint32_t(v); f[(o.r & 6) + 1] = uint32_t(v >> 32); break;
        case Op::MEM: wr64(o.a, v); break;
        case Op::TOS: SP() -= 8; wr64(SP(), v); break;
        default: break;
    }
}

uint32_t Ns32016::address(const Op& o) {
    if (o.k == Op::REG) return R[o.r];
    return o.a;
}

float Ns32016::readF(const Op& o) { return asF(read(o, 4)); }
double Ns32016::readD(const Op& o) { return asD(read64(o)); }
void Ns32016::writeF(const Op& o, float v) { write(o, bitsF(v), 4); }
void Ns32016::writeD(const Op& o, double v) { write64(o, bitsD(v)); }

// ---------------------------------------------------------------- traps

void Ns32016::enter(uint32_t desc) {
    mod = uint16_t(desc);
    sb = rd(mod, 4);
    pc = rd(mod + 8u, 4) + (desc >> 16);
}

void Ns32016::trap(Vec v) {
    if (trapped) return;
    trapped = true;
#ifdef NS_TRACE
    if (v != SVC) fprintf(stderr, "trap %d at %06X op %02X %02X %02X\n", int(v), startPc, rd8(startPc), rd8(startPc + 1), rd8(startPc + 2));
#endif
    uint16_t old = psr;
    psr &= ~(T | U | S | P);
    push(uint32_t(old) << 16 | mod);
    push(startPc);
    enter(rd(intbase + v * 4, 4));
}

void Ns32016::interrupt(Vec v) {
    uint16_t old = psr;
    psr &= ~(T | U | S | P | I);
    push(uint32_t(old) << 16 | mod);
    push(pc);
    enter(rd(intbase + v * 4, 4));
}

bool Ns32016::condition(int c) const {
    switch (c & 15) {
        case 0: return flag(Z);
        case 1: return !flag(Z);
        case 2: return flag(C);
        case 3: return !flag(C);
        case 4: return flag(L);
        case 5: return !flag(L);
        case 6: return flag(N);
        case 7: return !flag(N);
        case 8: return flag(F);
        case 9: return !flag(F);
        case 10: return !flag(Z) && !flag(L);   // LO
        case 11: return flag(Z) || flag(L);     // HS
        case 12: return !flag(Z) && !flag(N);   // LT
        case 13: return flag(Z) || flag(N);     // GE
        case 14: return true;
        default: return false;
    }
}

// Flags for "a compared with b": the first operand against the second.
void Ns32016::compare(uint32_t a, uint32_t b, int size) {
    uint32_t m = maskOf(size);
    a &= m; b &= m;
    setFlag(Z, a == b);
    setFlag(N, sext(a, size) > sext(b, size));
    setFlag(L, a > b);
}

uint32_t Ns32016::add(uint32_t a, uint32_t b, bool c, int size) {
    uint32_t m = maskOf(size);
    uint64_t r = uint64_t(a & m) + (b & m) + (c ? 1 : 0);
    setFlag(C, r > m);
    setFlag(F, ((a ^ uint32_t(r)) & (b ^ uint32_t(r)) & signOf(size)) != 0);
    return uint32_t(r) & m;
}

uint32_t Ns32016::sub(uint32_t a, uint32_t b, bool c, int size) {
    uint32_t m = maskOf(size);
    a &= m; b &= m;
    uint32_t r = (a - b - (c ? 1 : 0)) & m;
    setFlag(C, uint64_t(a) < uint64_t(b) + (c ? 1 : 0));
    setFlag(F, ((a ^ b) & (a ^ r) & signOf(size)) != 0);
    return r;
}

// A bit's base: a register (32 bits) or memory from the byte the offset
// reaches. Leaves base as the operand to read and write and its size.
bool Ns32016::bitBase(Op& base, int32_t offset, int& bit, int& size) {
    if (base.k == Op::REG || base.k == Op::IMM) { bit = offset & 31; size = 4; return true; }
    if (base.k == Op::NONE) return false;
    base.a = (base.k == Op::TOS ? SP() : base.a) + floorDiv8(offset);
    base.k = Op::MEM;
    bit = offset & 7; size = 1;
    return true;
}

// ---------------------------------------------------------------- execute

int Ns32016::step() {
    clocks = 0;
    if (nmiHold && (psr & I)) nmiHold = false;
    if (nmiPending && !nmiHold) { nmiPending = false; waiting = false; interrupt(NMI); return clocks + 20; }
    if (irqLine && (psr & I)) { waiting = false; interrupt(NVI); return clocks + 20; }
    if (waiting) return 8;
    trapped = false;
    startPc = pc;
    try {
        return execute();
    } catch (const Bus32016::Wait&) {
        // Put back what the instruction changed before its bus access waited.
        pc = startPc;
        memcpy(R, saved.R, sizeof R);
        sp[0] = saved.sp0; sp[1] = saved.sp1; fp = saved.fp; sb = saved.sb; psr = saved.psr; mod = saved.mod;
        return 0;
    }
}

int Ns32016::execute() {
    memcpy(saved.R, R, sizeof R);
    saved.sp0 = sp[0]; saved.sp1 = sp[1]; saved.fp = fp; saved.sb = sb; saved.psr = psr; saved.mod = mod;
#ifdef NS_TRACE
    extern bool nsFrozen;
    if (!nsFrozen) nsRing[nsRingPos++ & (NS_RING - 1)] = uint64_t(pc) | uint64_t(mod) << 24 | uint64_t(psr) << 40;
#endif
    uint8_t b0 = fetch();
    switch (b0 & 15) {
        case 0x0A: format0(b0); return clocks + 4;
        case 0x02: format1(b0); return clocks + 4;
        case 0x0C: case 0x0D: case 0x0F: {
            uint16_t op = uint16_t(b0 | fetch() << 8);
            if ((b0 & 0x70) != 0x70) format2(op); else format3(op);
            return clocks + 4;
        }
    }
    if ((b0 & 3) != 2) { format4(uint16_t(b0 | fetch() << 8)); return clocks + 4; }
    auto three = [&]() { uint32_t b1 = fetch(); uint32_t b2 = fetch();
        return uint32_t(b0) | b1 << 8 | b2 << 16; };
    switch (b0) {
        case 0x0E: format5(three()); break;
        case 0x4E: format6(three()); break;
        case 0xCE: format7(three()); break;
        case 0x2E: case 0x6E: case 0xAE: case 0xEE: format8(three()); break;
        case 0x3E: format9(three()); break;
        case 0xBE: format11(three()); break;
        default: trap(UND); break;            // MMU, 32381 and the gaps
    }
    return clocks + 6;
}

void Ns32016::format0(uint8_t b0) {
    int32_t d = disp();
    if (condition(b0 >> 4)) pc = startPc + d;
}

void Ns32016::format1(uint8_t b0) {
    switch (b0 >> 4) {
        case 0x0: { int32_t d = disp(); push(pc); pc = startPc + d; break; }                 // BSR
        case 0x1: { int32_t d = disp(); pc = pop(); SP() += d; break; }                      // RET
        case 0x2: {                                                                          // CXP
            int32_t d = disp();
            uint32_t desc = rd(rd(mod + 4u, 4) + d * 4, 4);
            push(mod); push(pc);
            enter(desc);
            break;
        }
        case 0x3: { int32_t d = disp(); pc = pop(); mod = uint16_t(pop()); SP() += d; sb = rd(mod, 4); break; }   // RXP
        case 0x4: case 0x5: {                                                                // RETT, RETI
            int32_t d = (b0 >> 4) == 4 ? disp() : 0;
            if (psr & U) { trap(ILL); break; }
            pc = pop(); mod = uint16_t(pop(2)); psr = uint16_t(pop(2));
            SP() += d;
            sb = rd(mod, 4);
            break;
        }
        case 0x6: { uint8_t m = fetch(); for (int c = 0; c < 8; c++) if (m & (1 << c)) push(R[c]); break; }       // SAVE
        case 0x7: { uint8_t m = fetch(); for (int c = 0; c < 8; c++) if (m & (1 << c)) R[7 - c] = pop(); break; } // RESTORE
        case 0x8: {                                                                          // ENTER
            uint8_t m = fetch(); int32_t d = disp();
            push(fp); fp = SP(); SP() -= d;
            for (int c = 0; c < 8; c++) if (m & (1 << c)) push(R[c]);
            break;
        }
        case 0x9: {                                                                          // EXIT
            uint8_t m = fetch();
            for (int c = 0; c < 8; c++) if (m & (1 << c)) R[7 - c] = pop();
            SP() = fp; fp = pop();
            break;
        }
        case 0xA: break;                                                                     // NOP
        case 0xB: waiting = true; break;                                                     // WAIT
        case 0xC: pc = startPc; waiting = true; break;                                       // DIA
        case 0xD: if (psr & F) trap(FLG); break;                                             // FLAG
        case 0xE: trap(SVC); break;
        case 0xF: trap(BPT); break;
    }
}

void Ns32016::format2(uint16_t op) {
    int size = sizeOf(op & 3);
    if (!size) { trap(UND); return; }
    int q4 = (op >> 7) & 15;
    int32_t q = (q4 & 8) ? q4 - 16 : q4;
    int g = op >> 11; uint8_t idx = 0;
    genIndex(g, idx);
    int o = (op >> 4) & 7;
    Op d = gen(g, idx, size, false);
    if (trapped) return;
    switch (o) {
        case 0: write(d, add(read(d, size), uint32_t(q), false, size), size); break;        // ADDQ
        case 1: compare(uint32_t(q), read(d, size), size); break;                           // CMPQ
        case 2: {                                                                            // SPR
            uint32_t v;
            if ((psr & U) && (q4 == 13 || q4 == 14)) { trap(ILL); return; }
            switch (q4) {
                case 0: v = psr & 0xFF; break;
                case 8: v = fp; break;
                case 9: v = SP(); break;
                case 10: v = sb; break;
                case 11: v = sp[1]; break;
                case 12: v = cfg; break;
                case 13: v = psr; break;
                case 14: v = intbase; break;
                case 15: v = mod; break;
                default: trap(UND); return;
            }
            write(d, v, size);
            break;
        }
        case 3: write(d, condition(q4) ? 1 : 0, size); break;                               // Scond
        case 4: {                                                                            // ACB
            uint32_t v = (read(d, size) + uint32_t(q)) & maskOf(size);
            int32_t dd = disp();
            write(d, v, size);
            if (v) pc = startPc + dd;
            break;
        }
        case 5: write(d, uint32_t(q), size); break;                                         // MOVQ
        case 6: {                                                                            // LPR
            uint32_t v = read(d, size);
            if ((psr & U) && (q4 == 13 || q4 == 14)) { trap(ILL); return; }
            switch (q4) {
                case 0: psr = uint16_t((psr & 0xFF00) | (v & 0xFF)); break;
                case 8: fp = v; break;
                case 9: SP() = v; break;
                case 10: sb = v; break;
                case 11: sp[1] = v; break;
                case 12: cfg = uint8_t(v & 15); break;
                case 13: psr = size == 1 ? uint16_t((psr & 0xFF00) | (v & 0xFF)) : uint16_t(v & 0x0FFF); break;
                case 14: intbase = v; break;
                case 15: mod = uint16_t(v); break;
                default: trap(UND); return;
            }
            break;
        }
        default: trap(UND); break;
    }
}

void Ns32016::format3(uint16_t op) {
    int size = sizeOf(op & 3);
    if (!size) { trap(UND); return; }
    int g = op >> 11; uint8_t idx = 0;
    genIndex(g, idx);
    int o = (op >> 7) & 15;
    Op s = gen(g, idx, size, false);
    if (trapped) return;
    switch (o) {
        case 0x0: { uint32_t desc = rd(address(s), 4); push(mod); push(pc); enter(desc); break; }   // CXPD
        case 0x2: case 0x6: {                                                                        // BICPSR, BISPSR
            if ((psr & U) && size > 1) { trap(ILL); return; }
            uint32_t v = read(s, size);
            if (o == 2) psr &= uint16_t(~v); else psr |= uint16_t(v & 0x0FFF);
            break;
        }
        case 0x4: pc = address(s); break;                                                            // JUMP
        case 0xA: SP() -= uint32_t(sext(read(s, size), size)); break;                               // ADJSP
        case 0xC: { uint32_t a = address(s); push(pc); pc = a; break; }                             // JSR
        case 0xE: pc = startPc + uint32_t(sext(read(s, size), size)); break;                        // CASE
        default: trap(UND); break;
    }
}

void Ns32016::format4(uint16_t op) {
    int size = sizeOf(op & 3);
    if (!size) { trap(UND); return; }
    int g1 = op >> 11, g2 = (op >> 6) & 31; uint8_t i1 = 0, i2 = 0;
    genIndex(g1, i1); genIndex(g2, i2);
    int o = (op >> 2) & 15;
    Op s = gen(g1, i1, size, false);
    if (trapped) return;
    Op d = gen(g2, i2, size, false);
    if (trapped) return;
    switch (o) {
        case 0x0: { uint32_t a = read(s, size); write(d, add(read(d, size), a, false, size), size); break; }          // ADD
        case 0x1: { uint32_t a = read(s, size); compare(a, read(d, size), size); break; }                            // CMP
        case 0x2: { uint32_t a = read(s, size); write(d, read(d, size) & ~a, size); break; }                         // BIC
        case 0x4: { uint32_t a = read(s, size); write(d, add(read(d, size), a, psr & C, size), size); break; }        // ADDC
        case 0x5: write(d, read(s, size), size); break;                                                               // MOV
        case 0x6: { uint32_t a = read(s, size); write(d, read(d, size) | a, size); break; }                          // OR
        case 0x8: { uint32_t a = read(s, size); write(d, sub(read(d, size), a, false, size), size); break; }          // SUB
        case 0x9: write(d, s.k == Op::TOS ? SP() : address(s), size); break;                                          // ADDR
        case 0xA: { uint32_t a = read(s, size); write(d, read(d, size) & a, size); break; }                          // AND
        case 0xC: { uint32_t a = read(s, size); write(d, sub(read(d, size), a, psr & C, size), size); break; }        // SUBC
        case 0xD: {                                                                                                   // TBIT
            int32_t off = sext(read(s, size), size);
            int bit, bs;
            if (!bitBase(d, off, bit, bs)) return;
            setFlag(F, (read(d, bs) >> bit) & 1);
            break;
        }
        case 0xE: { uint32_t a = read(s, size); write(d, read(d, size) ^ a, size); break; }                          // XOR
        default: trap(UND); break;
    }
}

void Ns32016::format5(uint32_t op) {
    int o = (op >> 10) & 15;
    if (o == 2) {                                                                // SETCFG
        if (psr & U) { trap(ILL); return; }
        cfg = uint8_t((op >> 15) & 15);
        return;
    }
    int size = sizeOf((op >> 8) & 3);
    if (!size || o > 3) { trap(UND); return; }
    bool translate = op & (1 << 15), back = op & (1 << 16);
    int opts = (op >> 17) & 3;
    if (translate) size = 1;
    // One element per pass: the instruction runs again until it is done, so
    // interrupts are taken between elements as on the real processor.
    if (R[0] == 0) { setFlag(F, false); if (o == 1) setFlag(Z, true); return; }
    uint32_t v = rd(R[1], size);
    if (translate) v = rd8(R[3] + v);
    uint32_t key = R[4] & maskOf(size);
    if ((opts == 1 && v != key) || (opts == 3 && v == key)) { setFlag(F, true); return; }
    if (o == 0) wr(R[2], v, size);                                                // MOVS
    if (o == 1) {                                                                 // CMPS
        uint32_t w = rd(R[2], size);
        compare(v, w, size);
        if (v != w) { setFlag(F, false); return; }
    }
    int32_t step = back ? -size : size;
    R[1] += uint32_t(step);
    if (o != 3) R[2] += uint32_t(step);
    R[0]--;
    pc = startPc;
}

void Ns32016::format6(uint32_t op) {
    int size = sizeOf((op >> 8) & 3);
    if (!size) { trap(UND); return; }
    int o = (op >> 10) & 15;
    int g1 = (op >> 19) & 31, g2 = (op >> 14) & 31; uint8_t i1 = 0, i2 = 0;
    genIndex(g1, i1); genIndex(g2, i2);
    bool shift = o == 0 || o == 1 || o == 5;
    int s1 = shift ? 1 : size;
    Op s = gen(g1, i1, s1, false);
    if (trapped) return;
    Op d = gen(g2, i2, size, false);
    if (trapped) return;
    uint32_t m = maskOf(size);
    int bits = size * 8;
    switch (o) {
        case 0x0: {                                                               // ROT
            int n = int8_t(read(s, 1));
            uint32_t v = read(d, size);
            n = ((n % bits) + bits) % bits;
            if (n) v = ((v << n) | (v >> (bits - n))) & m;
            write(d, v, size);
            break;
        }
        case 0x1: {                                                               // ASH
            int n = int8_t(read(s, 1));
            int32_t v = sext(read(d, size), size);
            if (n >= 0) v = n >= bits ? 0 : int32_t(uint32_t(v) << n);
            else v = -n >= bits ? (v < 0 ? -1 : 0) : v >> -n;
            write(d, uint32_t(v), size);
            break;
        }
        case 0x5: {                                                               // LSH
            int n = int8_t(read(s, 1));
            uint32_t v = read(d, size);
            if (n >= 0) v = n >= bits ? 0 : v << n;
            else v = -n >= bits ? 0 : v >> -n;
            write(d, v & m, size);
            break;
        }
        case 0x2: case 0x3: case 0x6: case 0x7: case 0xE: {                       // CBIT(I), SBIT(I), IBIT
            int32_t off = sext(read(s, size), size);
            int bit, bs;
            if (!bitBase(d, off, bit, bs)) return;
            uint32_t v = read(d, bs);
            setFlag(F, (v >> bit) & 1);
            if (o == 2 || o == 3) v &= ~(1u << bit);
            else if (o == 6 || o == 7) v |= 1u << bit;
            else v ^= 1u << bit;
            write(d, v, bs);
            break;
        }
        case 0x8: write(d, sub(0, read(s, size), false, size), size); break;     // NEG
        case 0x9: write(d, read(s, size) ^ 1, size); break;                       // NOT
        case 0xB: case 0xF: {                                                     // SUBP, ADDP
            uint32_t a = read(s, size), b = read(d, size), r = 0;
            int c = (psr & C) ? 1 : 0;
            for (int i = 0; i < size * 2; i++) {
                int x = int((b >> (i * 4)) & 15), y = int((a >> (i * 4)) & 15);
                int dgt = o == 0xF ? x + y + c : x - y - c;
                if (o == 0xF) { c = dgt > 9; if (c) dgt -= 10; }
                else { c = dgt < 0; if (c) dgt += 10; }
                r |= uint32_t(dgt) << (i * 4);
            }
            setFlag(C, c); setFlag(F, false);
            write(d, r, size);
            break;
        }
        case 0xC: {                                                               // ABS
            uint32_t v = read(s, size);
            bool most = v == signOf(size);
            setFlag(F, most);
            if (v & signOf(size)) v = (0u - v) & m;
            write(d, v, size);
            break;
        }
        case 0xD: write(d, ~read(s, size) & m, size); break;                      // COM
        default: trap(UND); break;
    }
}

void Ns32016::format7(uint32_t op) {
    int size = sizeOf((op >> 8) & 3);
    if (!size) { trap(UND); return; }
    int o = (op >> 10) & 15;
    int g1 = (op >> 19) & 31, g2 = (op >> 14) & 31; uint8_t i1 = 0, i2 = 0;
    genIndex(g1, i1); genIndex(g2, i2);
    int s1 = size, s2 = size;
    if (o == 4 || o == 5) { s1 = 1; s2 = 2; }
    if (o == 6 || o == 7) s2 = 4;
    Op s = gen(g1, i1, s1, false);
    if (trapped) return;
    Op d = gen(g2, i2, s2, false);
    if (trapped) return;
    switch (o) {
        case 0x0: {                                                               // MOVM
            uint32_t a = address(s), b = address(d);
            int32_t n = (disp() / size + 1) * size;                   // (the length counts whole elements)
            for (int32_t i = 0; i < n; i++) wr8(b + uint32_t(i), rd8(a + uint32_t(i)));
            clocks += n * 4;
            break;
        }
        case 0x1: {                                                               // CMPM
            uint32_t a = address(s), b = address(d);
            int32_t n = disp() / size + 1;
            setFlag(Z, true); setFlag(N, false); setFlag(L, false);
            for (int32_t i = 0; i < n; i++) {
                uint32_t x = rd(a, size), y = rd(b, size);
                compare(x, y, size);
                if (x != y) break;
                a += uint32_t(size); b += uint32_t(size);
            }
            break;
        }
        case 0x2: {                                                               // INSS
            uint8_t ib = fetch();
            int off = ib >> 5, len = (ib & 31) + 1;
            uint32_t v = read(s, size);
            int bs = d.k == Op::REG ? 4 : 4;
            uint32_t base = read(d, bs);
            uint64_t fm = uint64_t(fieldMask(len)) << off;
            base = uint32_t((base & ~fm) | ((uint64_t(v) << off) & fm));
            write(d, base, bs);
            break;
        }
        case 0x3: {                                                               // EXTS
            uint8_t ib = fetch();
            int off = ib >> 5, len = (ib & 31) + 1;
            uint32_t base = read(s, 4);
            write(d, (base >> off) & fieldMask(len), size);
            break;
        }
        case 0x4: write(d, uint32_t(int8_t(read(s, 1))) & 0xFFFF, 2); break;     // MOVXBW
        case 0x5: write(d, read(s, 1), 2); break;                                 // MOVZBW
        case 0x6: write(d, read(s, size), 4); break;                              // MOVZiD
        case 0x7: write(d, uint32_t(sext(read(s, size), size)), 4); break;        // MOVXiD
        case 0x8: { uint32_t a = read(s, size); write(d, a * read(d, size), size); break; }   // MUL
        case 0x9: case 0xB: {                                                     // MEI, DEI
            uint32_t a = read(s, size);
            int bits = size * 8;
            uint64_t m = maskOf(size);
            uint32_t lo, hi;
            Op dh = d;
            if (d.k == Op::REG) dh.r = uint8_t(d.r ^ 1); else dh.a = d.a + 4;     // (each half in its own double word, as in the register pair)
            if (o == 0x9) {
                uint64_t p = uint64_t(read(d, size)) * a;
                lo = uint32_t(p & m); hi = uint32_t((p >> bits) & m);
            } else {
                if (!a) { trap(DVZ); return; }
                uint64_t n = uint64_t(read(d, size)) | uint64_t(read(dh, size)) << bits;
                lo = uint32_t((n % a) & m); hi = uint32_t((n / a) & m);
            }
            write(d, lo, size);
            write(dh, hi, size);
            break;
        }
        case 0xC: case 0xD: case 0xE: case 0xF: {                                 // QUO, REM, MOD, DIV
            int64_t a = sext(read(s, size), size);
            int64_t b = sext(read(d, size), size);
            if (!a) { trap(DVZ); return; }
            int64_t q = b / a, r = b % a;
            if ((o == 0xE || o == 0xF) && r && ((r < 0) != (a < 0))) { q -= 1; r += a; }
            write(d, uint32_t(o == 0xC || o == 0xF ? q : r), size);
            break;
        }
        default: trap(UND); break;
    }
}

void Ns32016::format8(uint32_t op) {
    int size = sizeOf((op >> 8) & 3);
    if (!size) { trap(UND); return; }
    int o;
    if (op & 0x400) {
        if (op & 0x80) {
            switch (op & 0x3CC0) {
                case 0x0C80: o = 6; break;     // MOVUS
                case 0x1C80: o = 7; break;     // MOVSU
                default: trap(UND); return;
            }
        } else o = (op & 0x40) ? 5 : 4;        // FFS, INDEX
    } else o = (op >> 6) & 3;                  // EXT, CVTP, INS, CHECK
    int reg = (op >> 11) & 7;
    int g1 = (op >> 19) & 31, g2 = (op >> 14) & 31; uint8_t i1 = 0, i2 = 0;
    genIndex(g1, i1); genIndex(g2, i2);
    int s1 = size, s2 = size;
    if (o == 1) s1 = s2 = 4;
    if (o == 5) s2 = 1;
    Op s = gen(g1, i1, s1, false);
    if (trapped) return;
    Op d = gen(g2, i2, s2, false);
    if (trapped) return;
    switch (o) {
        case 0: {                                                                 // EXT
            int32_t off = int32_t(R[reg]);
            int32_t len = disp();
            int bit, bs;
            if (!bitBase(s, off, bit, bs)) return;
            uint32_t v = read(s, 4) >> bit;
            write(d, v & fieldMask(len < 1 ? 1 : len), size);
            break;
        }
        case 1: write(d, address(s) * 8 + R[reg], 4); break;                     // CVTP
        case 2: {                                                                 // INS
            int32_t off = int32_t(R[reg]);
            int32_t len = disp();
            uint32_t v = read(s, size);
            int bit, bs;
            if (!bitBase(d, off, bit, bs)) return;
            uint32_t base = read(d, 4);
            uint64_t fm = uint64_t(fieldMask(len < 1 ? 1 : len)) << bit;
            base = uint32_t((base & ~fm) | ((uint64_t(v) << bit) & fm));
            write(d, base, 4);
            break;
        }
        case 3: {                                                                 // CHECK
            uint32_t a = address(s);
            int32_t hi = sext(rd(a, size), size), lo = sext(rd(a + uint32_t(size), size), size);
            int32_t x = sext(read(d, size), size);
            if (x >= lo && x <= hi) { R[reg] = uint32_t(x - lo); setFlag(F, false); }
            else setFlag(F, true);
            break;
        }
        case 4: {                                                                 // INDEX
            int32_t len = sext(read(s, size), size), x = sext(read(d, size), size);
            R[reg] = R[reg] * uint32_t(len + 1) + uint32_t(x);
            break;
        }
        case 5: {                                                                 // FFS
            uint32_t v = read(s, size);
            uint32_t off = read(d, 1);
            int bits = size * 8;
            while (int(off) < bits && !((v >> off) & 1)) off++;
            if (int(off) < bits) { setFlag(F, false); write(d, off, 1); }
            else { setFlag(F, true); write(d, 0, 1); }
            break;
        }
        case 6: case 7: {                                                         // MOVUS, MOVSU
            if (psr & U) { trap(ILL); return; }
            uint32_t v = rd(address(s), size);
            wr(address(d), v, size);
            break;
        }
    }
}

void Ns32016::format9(uint32_t op) {
    if (!(cfg & 2)) { trap(UND); return; }
    int isz = sizeOf((op >> 8) & 3);
    bool single = op & (1 << 10);
    int fsz = single ? 4 : 8;
    int o = (op >> 11) & 7;
    int g1 = (op >> 19) & 31, g2 = (op >> 14) & 31; uint8_t i1 = 0, i2 = 0;
    genIndex(g1, i1); genIndex(g2, i2);
    Op s, d;
    switch (o) {
        case 0:                                                                   // MOVif
            if (!isz) { trap(UND); return; }
            s = gen(g1, i1, isz, false); if (trapped) return;
            d = gen(g2, i2, fsz, true); if (trapped) return;
            if (single) writeF(d, float(sext(read(s, isz), isz)));
            else writeD(d, double(sext(read(s, isz), isz)));
            break;
        case 1:                                                                   // LFSR
            s = gen(g1, i1, 4, false); if (trapped) return;
            fsr = read(s, 4);
            break;
        case 2:                                                                   // MOVLF
            s = gen(g1, i1, 8, true); if (trapped) return;
            d = gen(g2, i2, 4, true); if (trapped) return;
            writeF(d, float(readD(s)));
            break;
        case 3:                                                                   // MOVFL
            s = gen(g1, i1, 4, true); if (trapped) return;
            d = gen(g2, i2, 8, true); if (trapped) return;
            writeD(d, double(readF(s)));
            break;
        case 4: case 5: case 7: {                                                 // ROUND, TRUNC, FLOOR
            if (!isz) { trap(UND); return; }
            s = gen(g1, i1, fsz, true); if (trapped) return;
            d = gen(g2, i2, isz, false); if (trapped) return;
            double v = single ? double(readF(s)) : readD(s);
            double r = o == 4 ? std::nearbyint(v) : o == 5 ? std::trunc(v) : std::floor(v);
            write(d, uint32_t(int32_t(int64_t(r))), isz);
            break;
        }
        case 6:                                                                   // SFSR
            d = gen(g2, i2, 4, false); if (trapped) return;
            write(d, fsr, 4);
            break;
    }
}

void Ns32016::format11(uint32_t op) {
    if (!(cfg & 2)) { trap(UND); return; }
    bool single = op & (1 << 8);
    int fsz = single ? 4 : 8;
    int o = (op >> 10) & 15;
    int g1 = (op >> 19) & 31, g2 = (op >> 14) & 31; uint8_t i1 = 0, i2 = 0;
    genIndex(g1, i1); genIndex(g2, i2);
    Op s = gen(g1, i1, fsz, true);
    if (trapped) return;
    Op d = gen(g2, i2, fsz, true);
    if (trapped) return;
    double a = single ? double(readF(s)) : readD(s);
    auto put = [&](double v) { if (single) writeF(d, float(v)); else writeD(d, v); };
    auto dst = [&]() { return single ? double(readF(d)) : readD(d); };
    switch (o) {
        case 0x0: put(dst() + a); break;                                          // ADDf
        case 0x1: put(a); break;                                                  // MOVf
        case 0x2: {                                                               // CMPf
            double b = dst();
            setFlag(Z, a == b); setFlag(N, a > b); setFlag(L, false);
            break;
        }
        case 0x4: put(dst() - a); break;                                          // SUBf
        case 0x5: put(-a); break;                                                 // NEGf
        case 0x8: put(dst() / a); break;                                          // DIVf
        case 0xC: put(dst() * a); break;                                          // MULf
        case 0xD: put(std::fabs(a)); break;                                       // ABSf
        default: trap(UND); break;
    }
}

// ---------------------------------------------------------------- state

void Ns32016::save(StateWriter& w) const {
    for (uint32_t v : R) w.u32(v);
    w.u32(pc); w.u32(sp[0]); w.u32(sp[1]); w.u32(fp); w.u32(sb); w.u32(intbase);
    w.u16(psr); w.u16(mod); w.u8(cfg);
    for (uint32_t v : f) w.u32(v);
    w.u32(fsr); w.u8(nmiPending); w.u8(waiting); w.u8(irqLine);
}

void Ns32016::load(StateReader& r) {
    for (uint32_t& v : R) v = r.u32();
    pc = r.u32(); sp[0] = r.u32(); sp[1] = r.u32(); fp = r.u32(); sb = r.u32(); intbase = r.u32();
    psr = r.u16(); mod = r.u16(); cfg = r.u8();
    for (uint32_t& v : f) v = r.u32();
    fsr = r.u32(); nmiPending = r.u8(); waiting = r.u8(); irqLine = r.u8(); nmiHold = false;
}
