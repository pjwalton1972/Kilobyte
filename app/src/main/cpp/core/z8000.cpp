// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "z8000.h"

void Z8001::reset() {
    halted = nmiPending = segtPending = false;
    fcw = SYS | SEG;
    pcLong = false;
    refresh = 0;
    uint16_t f = mw(2, Z8000Bus::PROGRAM);
    uint32_t p = ml(4, Z8000Bus::PROGRAM);
    fcw = f & 0xF8FC;                           // the banks aren't swapped by a reset
    jumpLong(p);
}

void Z8001::io(StateIO& s) {
    for (uint16_t& x : r) s.v(x);
    s.v(fcw); s.v(refresh); s.v(pc); s.v(psapSeg); s.v(psapOff); s.v(nspSeg); s.v(nspOff);
    s.v(nvi); s.v(vi); s.v(halted); s.v(nmiPending); s.v(segtPending); s.v(pcLong);
}

// Normal mode has its own R15, and its own R14 as well when system mode is
// segmented: out of segmented system mode, R14 is always the normal one.
void Z8001::setFcw(uint16_t v) {
    v &= 0xF8FC;
    if ((v ^ fcw) & SYS) { uint16_t t = r[15]; r[15] = nspOff; nspOff = t; }
    bool was = (fcw & (SYS | SEG)) == (SYS | SEG), is = (v & (SYS | SEG)) == (SYS | SEG);
    if (was != is) { uint16_t t = r[14]; r[14] = nspSeg; nspSeg = t; }
    fcw = v;
}

uint32_t Z8001::address() {
    uint16_t w = fetch();
    if (!segmented()) return (pc & 0x7F0000) | w;
    addrLong = w & 0x8000;
    if (addrLong) { cost += 2; return uint32_t(w & 0x7F00) << 8 | fetch(); }
    return uint32_t(w & 0x7F00) << 8 | (w & 0xFF);
}

Z8001::Ea Z8001::operand(int mode, int n) {
    Ea e;
    if (mode == 2) { e.reg = uint8_t(n); return e; }
    if (mode == 0) {
        if (!n) { e.kind = Ea::IMM; e.imm = fetch(); return e; }
        e.kind = Ea::MEM; e.a = regAddr(n); e.st = spaceOf(n);
        return e;
    }
    // Over the time for @Rn: 2 (3 indexed) plain, 3 with a short segmented address, 5 (6) with a long one.
    e.kind = Ea::MEM; e.st = Z8000Bus::DATA;
    cost += segmented() ? 3 : 2;
    e.a = address();
    if (n) { e.a = plus(e.a, r[n]); if (!segmented() || addrLong) cost++; }
    return e;
}

bool Z8001::cond(int cc) const {
    bool c = fcw & C, z = fcw & Z, s = fcw & S, v = fcw & PV, t = false;
    switch (cc & 7) {
    case 1: t = s != v; break;
    case 2: t = z || s != v; break;
    case 3: t = c || z; break;
    case 4: t = v; break;
    case 5: t = s; break;
    case 6: t = z; break;
    case 7: t = c; break;
    }
    return cc & 8 ? !t : t;
}

// ---- arithmetic ----

uint8_t Z8001::addB(uint8_t a, uint8_t b, int c) {
    int v = a + b + c;
    zsB(uint8_t(v)); flag(C, v > 0xFF); flag(PV, ~(a ^ b) & (a ^ v) & 0x80);
    flag(DA, false); flag(H, (a & 15) + (b & 15) + c > 15);
    return uint8_t(v);
}
uint16_t Z8001::addW(uint16_t a, uint16_t b, int c) {
    int v = a + b + c;
    zsW(uint16_t(v)); flag(C, v > 0xFFFF); flag(PV, ~(a ^ b) & (a ^ v) & 0x8000);
    return uint16_t(v);
}
uint32_t Z8001::addL(uint32_t a, uint32_t b) {
    uint32_t v = a + b;
    zsL(v); flag(C, v < a); flag(PV, (~(a ^ b) & (a ^ v)) >> 31);
    return v;
}
uint8_t Z8001::subB(uint8_t a, uint8_t b, int c, bool compare) {
    int v = a - b - c;
    zsB(uint8_t(v)); flag(C, v < 0); flag(PV, (a ^ b) & (a ^ v) & 0x80);
    if (!compare) { flag(DA, true); flag(H, (a & 15) - (b & 15) - c < 0); }
    return uint8_t(v);
}
uint16_t Z8001::subW(uint16_t a, uint16_t b, int c) {
    int v = a - b - c;
    zsW(uint16_t(v)); flag(C, v < 0); flag(PV, (a ^ b) & (a ^ v) & 0x8000);
    return uint16_t(v);
}
uint32_t Z8001::subL(uint32_t a, uint32_t b) {
    uint32_t v = a - b;
    zsL(v); flag(C, a < b); flag(PV, ((a ^ b) & (a ^ v)) >> 31);
    return v;
}
void Z8001::logicB(uint8_t v) {
    zsB(v);
    v ^= v >> 4; v ^= v >> 2; v ^= v >> 1;
    flag(PV, !(v & 1));
}

uint32_t Z8001::shift(uint32_t v, int bits, int count, bool arithmetic) {
    uint32_t top = 1u << (bits - 1), all = top | (top - 1);
    bool c = !count, over = false;              // the real one sets C when there is nothing to shift
    v &= all;
    for (; count > 0; count--) { uint32_t w = v << 1 & all; c = v & top; over |= (v ^ w) & top; v = w; }
    for (; count < 0; count++) {
        uint32_t w = v >> 1 | (arithmetic ? v & top : 0);
        c = v & 1; over |= (v ^ w) & top; v = w;
    }
    flag(C, c); flag(Z, !v); flag(S, v & top); flag(PV, over);
    return v;
}

uint16_t Z8001::rotate(uint16_t v, int bits, bool right, bool carry, bool twice) {
    uint16_t top = uint16_t(1 << (bits - 1)), all = uint16_t(top | (top - 1));
    bool c = fcw & C, over = false;
    for (int i = twice ? 2 : 1; i; i--) {
        uint16_t w;
        if (right) { bool out = v & 1; w = uint16_t(v >> 1 | ((carry ? c : out) ? top : 0)); c = out; }
        else { bool out = v & top; w = uint16_t((v << 1 & all) | (carry ? c : out)); c = out; }
        over |= (v ^ w) & top;
        v = w;
    }
    flag(C, c); flag(Z, !v); flag(S, v & top); flag(PV, over);
    return v;
}

uint32_t Z8001::mulW(uint16_t a, uint16_t b) {
    int32_t v = int32_t(int16_t(a)) * int16_t(b);
    zsL(uint32_t(v)); flag(PV, false); flag(C, v < -0x8000 || v > 0x7FFF);
    if (!b) cost -= 52;
    return uint32_t(v);
}
uint64_t Z8001::mulL(uint32_t a, uint32_t b) {
    int64_t v = int64_t(int32_t(a)) * int32_t(b);
    flag(Z, !v); flag(S, v < 0); flag(PV, false); flag(C, v != int32_t(v));
    if (!b) cost -= 252;
    else for (uint32_t t = a; t; t &= t - 1) cost += 7;
    return uint64_t(v);
}

// The remainder takes the sign of the dividend. A quotient one bit too long
// still comes out, with that bit in S and C set; a longer one is given up on.
uint32_t Z8001::divW(uint32_t a, uint16_t b) {
    flag(C, false); flag(Z, false); flag(S, false); flag(PV, false);
    if (!b) { flag(Z, true); flag(PV, true); cost -= 94; return a; }
    int64_t n = int32_t(a), d = int16_t(b), q = n / d, m = n % d;
    if (q == int16_t(q)) zsW(uint16_t(q));
    else {
        flag(PV, true);
        if (q >= -0x10000 && q <= 0xFFFF) { flag(C, true); flag(S, q < 0); }
        else cost -= 82;
    }
    return uint32_t(uint16_t(m)) << 16 | uint16_t(q);
}
uint64_t Z8001::divL(uint64_t a, uint32_t b) {
    flag(C, false); flag(Z, false); flag(S, false); flag(PV, false);
    if (!b) { flag(Z, true); flag(PV, true); cost -= 714; return a; }
    int64_t n = int64_t(a), d = int32_t(b);
    if (n == INT64_MIN && d == -1) { flag(PV, true); cost -= 693; return 0; }
    int64_t q = n / d, m = n % d;
    if (q == int32_t(q)) zsL(uint32_t(q));
    else {
        flag(PV, true);
        if (q >= -0x100000000LL && q <= 0xFFFFFFFFLL) { flag(C, true); flag(S, q < 0); }
        else cost -= 693;
    }
    return uint64_t(uint32_t(m)) << 32 | uint32_t(q);
}

// ---- input and output ----

uint8_t Z8001::inB(uint16_t p, bool s) {
    uint16_t v = bus->zIn(p, s ? Z8000Bus::SPECIAL_IO : Z8000Bus::IO, false);
    return p & 1 ? uint8_t(v) : uint8_t(v >> 8);
}
void Z8001::outB(uint16_t p, uint8_t v, bool s) { bus->zOut(p, uint16_t(v * 0x101), s ? Z8000Bus::SPECIAL_IO : Z8000Bus::IO, false); }
uint16_t Z8001::inW(uint16_t p, bool s) { return bus->zIn(p, s ? Z8000Bus::SPECIAL_IO : Z8000Bus::IO, true); }
void Z8001::outW(uint16_t p, uint16_t v, bool s) { bus->zOut(p, v, s ? Z8000Bus::SPECIAL_IO : Z8000Bus::IO, true); }

// ---- interrupts and traps ----

// The program status area: eight bytes for each, holding a spare word, the new
// FCW and the new program counter. Vectored interrupts share one FCW, with a
// table of program counters after it.
void Z8001::enter(int entry, uint16_t id) {
    uint16_t old = fcw;
    setFcw(fcw | SYS | SEG);
    pushL(14, pcAsLong());
    pushW(14, old);
    pushW(14, id);
    uint32_t area = uint32_t(psapSeg & 0x7F00) << 8 | (psapOff & 0xFF00);
    uint32_t at = plus(area, entry);
    uint16_t f = mw(plus(at, 2), Z8000Bus::DATA);
    uint32_t p = ml(entry == 0x38 ? plus(area, 0x3C + (id & 0xFF) * 2) : plus(at, 4), Z8000Bus::DATA);
    setFcw(f);
    jumpLong(p);
}

bool Z8001::privileged() {
    if (fcw & SYS) return true;
    enter(0x10, op);
    cost = 39;
    return false;
}

void Z8001::undefined() { enter(0x10, op); cost = 39; }

int Z8001::step() {
    if (nmiPending) { nmiPending = halted = false; enter(0x28, bus->zAck(Z8000Bus::NMI_ACK)); return 39; }
    if (segtPending) { segtPending = halted = false; enter(0x20, bus->zAck(Z8000Bus::SEGT_ACK)); return 39; }
    if (vi && fcw & VIE) { halted = false; enter(0x38, bus->zAck(Z8000Bus::VI_ACK)); return 39; }
    if (nvi && fcw & NVIE) { halted = false; enter(0x30, bus->zAck(Z8000Bus::NVI_ACK)); return 39; }
    if (halted) return 3;
    op = mw(pc, Z8000Bus::FIRST);
    pc = plus(pc, 2);
    cost = 0;
    execute();
    return cost;
}

// ---- instructions ----

void Z8001::execute() {
    int hi = op >> 8;
    switch (hi >> 6) {
    case 0: if (hi < 0x30) common(0); else relative(); return;
    case 1: if (hi < 0x70) common(1); else indexed(); return;
    case 2: if (hi < 0xB0) common(2); else registers(); return;
    }
    switch (hi >> 4) {
    case 0xC: rb(hi & 15, uint8_t(op)); cost = 5; return;                              // LDB Rbd,#
    case 0xD: {                                                                        // CALR
        int d = (op & 0x7FF) - (op & 0x800);
        cost = segmented() ? 15 : 10;
        pushPc();
        pc = plus(pc, -2 * d);
        return;
    }
    case 0xE: cost = 6; if (cond(hi & 15)) pc = plus(pc, 2 * int8_t(op)); return;      // JR
    default: {                                                                         // DBJNZ, DJNZ
        bool go;
        cost = 11;
        if (op & 0x80) go = --r[hi & 15] != 0;
        else { uint8_t v = uint8_t(rb(hi & 15) - 1); rb(hi & 15, v); go = v; }
        if (go) pc = plus(pc, -2 * (op & 0x7F));
    }
    }
}

void Z8001::common(int mode) {
    int f = op >> 8 & 0x3F, s = op >> 4 & 15, d = op & 15;
    if (f < 0x0C) {
        cost = mode == 2 ? 4 : 7;
        Ea e = operand(mode, s);
        if (f & 1) {
            uint16_t b = getW(e);
            switch (f >> 1) {
            case 0: r[d] = addW(r[d], b, 0); return;
            case 1: r[d] = subW(r[d], b, 0); return;
            case 2: zsW(r[d] |= b); return;
            case 3: zsW(r[d] &= b); return;
            case 4: zsW(r[d] ^= b); return;
            default: subW(r[d], b, 0); return;
            }
        }
        uint8_t b = getB(e), v;
        switch (f >> 1) {
        case 0: rb(d, addB(rb(d), b, 0)); return;
        case 1: rb(d, subB(rb(d), b, 0)); return;
        case 2: v = rb(d) | b; break;
        case 3: v = rb(d) & b; break;
        case 4: v = rb(d) ^ b; break;
        default: subB(rb(d), b, 0, true); return;
        }
        rb(d, v); logicB(v);
        return;
    }
    switch (f) {
    case 0x0C: case 0x0D: unary(mode, f & 1); return;
    case 0x0E: case 0x0F:                                                              // extended instructions
        // With nothing fitted to do them they are left to a trap; allowed, they are passed over.
        if (fcw & EPA) { fetch(); if (mode == 1) address(); cost = 14; return; }
        enter(0x08, op); cost = 39;
        return;
    case 0x10: cost = mode == 2 ? 8 : 14 - mode; { Ea e = operand(mode, s); subL(rl(d), getL(e)); } return;
    case 0x12: cost = mode == 2 ? 8 : 14 - mode; { Ea e = operand(mode, s); uint32_t b = getL(e); rl(d, subL(rl(d), b)); } return;
    case 0x16: cost = mode == 2 ? 8 : 14 - mode; { Ea e = operand(mode, s); uint32_t b = getL(e); rl(d, addL(rl(d), b)); } return;
    case 0x14: cost = mode == 2 ? 5 : 11 - mode; { Ea e = operand(mode, s); rl(d, getL(e)); } return;
    case 0x11: case 0x13: {                                                            // PUSHL, PUSH
        bool l = f == 0x11;
        if (!s) break;
        if (mode == 2) { cost = l ? 12 : 9; if (l) pushL(s, rl(d)); else pushW(s, r[d]); return; }
        if (mode == 0 && !d) break;
        cost = l ? 20 : 13;
        if (mode == 1) cost = l ? 19 : 12;                                             // plus the address: 21 and 14
        Ea e = operand(mode, d);
        if (mode == 1 && d && (!segmented() || addrLong)) cost--;
        if (l) { uint32_t v = getL(e); pushL(s, v); } else { uint16_t v = getW(e); pushW(s, v); }
        return;
    }
    case 0x15: case 0x17: {                                                            // POPL, POP
        bool l = f == 0x15;
        if (!s) break;
        if (mode == 2) { cost = l ? 12 : 8; if (l) { uint32_t v = popL(s); rl(d, v); } else { uint16_t v = popW(s); r[d] = v; } return; }
        if (mode == 0 && !d) break;
        cost = l ? 19 : 12;
        if (mode == 1) cost = l ? 21 : 14;                                             // 23 and 16
        Ea e = operand(mode, d);
        if (mode == 1 && d && (!segmented() || addrLong)) cost--;
        if (l) { uint32_t v = popL(s); ml(e.a, v, e.st); } else { uint16_t v = popW(s); mw(e.a, v, e.st); }
        return;
    }
    case 0x18: cost = mode == 1 ? 281 : 282; { Ea e = operand(mode, s); uint32_t b = getL(e); rq(d, mulL(uint32_t(rq(d)), b)); } return;
    case 0x19: cost = mode == 1 ? 69 : 70; { Ea e = operand(mode, s); uint16_t b = getW(e); rl(d, mulW(uint16_t(rl(d)), b)); } return;
    case 0x1A: cost = mode == 1 ? 743 : 744; { Ea e = operand(mode, s); uint32_t b = getL(e); rq(d, divL(rq(d), b)); } return;
    case 0x1B: cost = mode == 1 ? 106 : 107; { Ea e = operand(mode, s); uint16_t b = getW(e); rl(d, divW(rl(d), b)); } return;
    case 0x1C: {
        if (d == 8) {                                                                  // TESTL
            if (mode == 0 && !s) break;
            cost = mode == 0 ? 13 : mode == 1 ? 14 : 13;
            Ea e = operand(mode, s); zsL(getL(e));
            return;
        }
        if ((d != 1 && d != 9) || mode == 2 || (mode == 0 && !s)) break;
        uint16_t w = fetch();                                                          // LDM
        int n = (w & 15) + 1, g = w >> 8 & 15;
        cost = (mode == 1 ? 12 : 11) + 3 * n;
        Ea e = operand(mode, s);
        for (uint32_t a = e.a; n--; a = plus(a, 2), g = (g + 1) & 15)
            if (d == 1) r[g] = mw(a, e.st); else mw(a, r[g], e.st);
        return;
    }
    case 0x1D: {                                                                       // LDL to memory
        if (mode == 2 || (mode == 0 && !s)) break;
        cost = mode ? 12 : 11;
        Ea e = operand(mode, s); ml(e.a, rl(d), e.st);
        return;
    }
    case 0x1E: {
        if (mode == 2) {                                                               // RET
            if (s) break;
            bool go = cond(d);
            cost = !go ? 7 : segmented() ? 13 : 10;
            if (!go) return;
            if (segmented()) jumpLong(popL(14)); else pc = (pc & 0x7F0000) | popW(15);
            return;
        }
        if (mode == 0) {                                                               // JP @
            if (!s) break;
            bool go = cond(d);
            cost = !go ? 7 : segmented() ? 15 : 10;
            if (go) { if (segmented()) jumpLong(rl(s)); else pc = (pc & 0x7F0000) | r[s]; }
            return;
        }
        cost = 5;
        Ea e = operand(1, s);
        if (cond(d)) jump(e.a);
        return;
    }
    case 0x1F: {                                                                       // CALL
        if (mode == 2 || d || (mode == 0 && !s)) break;
        if (mode == 0) {
            cost = segmented() ? 15 : 10;
            uint32_t to = segmented() ? rl(s) : r[s];
            pushPc();
            if (segmented()) jumpLong(to); else pc = (pc & 0x7F0000) | to;
            return;
        }
        cost = segmented() ? 15 : 10;
        Ea e = operand(1, s);
        pushPc();
        jump(e.a);
        return;
    }
    case 0x20: cost = mode == 2 ? 3 : 7; { Ea e = operand(mode, s); rb(d, getB(e)); } return;
    case 0x21: cost = mode == 2 ? 3 : 7; { Ea e = operand(mode, s); r[d] = getW(e); } return;
    case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: {                // RES, SET, BIT
        bool w = f & 1;
        int bit = d;
        Ea e;
        if (mode == 0 && !s) {                                                         // the bit's number is in a register
            uint16_t x = fetch();
            bit = r[d]; cost = 10;
            e.reg = x >> 8 & 15;
        } else {
            cost = mode == 2 ? 4 : f < 0x26 ? 11 : 8;
            e = operand(mode, s);
        }
        uint16_t m = uint16_t(1 << (bit & (w ? 15 : 7)));
        uint16_t v = w ? getW(e) : getB(e);
        if (f >= 0x26) { flag(Z, !(v & m)); return; }
        v = f < 0x24 ? uint16_t(v & ~m) : uint16_t(v | m);
        if (w) putW(e, v); else putB(e, uint8_t(v));
        return;
    }
    case 0x28: case 0x29: case 0x2A: case 0x2B: {                                      // INC, DEC
        if (mode == 0 && !s) break;
        cost = mode == 2 ? 4 : 11;
        Ea e = operand(mode, s);
        int n = f < 0x2A ? d + 1 : -(d + 1);
        if (f & 1) {
            uint16_t a = getW(e), v = uint16_t(a + n);
            zsW(v); flag(PV, n > 0 ? ~a & v & 0x8000 : a & ~v & 0x8000);
            putW(e, v);
        } else {
            uint8_t a = getB(e), v = uint8_t(a + n);
            zsB(v); flag(PV, n > 0 ? ~a & v & 0x80 : a & ~v & 0x80);
            putB(e, v);
        }
        return;
    }
    case 0x2C: { if (mode == 0 && !s) break; cost = mode == 2 ? 6 : mode ? 13 : 12; Ea e = operand(mode, s); uint8_t v = getB(e), w = rb(d); if (mode == 2) { rb(d, v); rb(s, w); } else { mb(e.a, w, e.st); rb(d, v); } return; }
    case 0x2D: { if (mode == 0 && !s) break; cost = mode == 2 ? 6 : mode ? 13 : 12; Ea e = operand(mode, s); uint16_t v = getW(e), w = r[d]; putW(e, w); r[d] = v; return; }
    case 0x2E: { if (mode == 2) { cost = 5; if (cond(d)) rb(s, rb(s) | 1); return; } if (mode == 0 && !s) break; cost = mode ? 9 : 8; Ea e = operand(mode, s); mb(e.a, rb(d), e.st); return; }
    case 0x2F: { if (mode == 2) { cost = 5; if (cond(d)) r[s] |= 1; return; } if (mode == 0 && !s) break; cost = mode ? 9 : 8; Ea e = operand(mode, s); mw(e.a, r[d], e.st); return; }
    }
    undefined();
}

void Z8001::unary(int mode, bool word) {
    int s = op >> 4 & 15, k = op & 15;
    if (mode == 0 && !s) { undefined(); return; }
    if (mode == 2) {
        if (k == 1 && !word) { rb(s, fcw & 0xFC); cost = 7; return; }                  // LDCTLB
        if (k == 9 && !word) { fcw = uint16_t((fcw & 0xFF03) | (rb(s) & 0xFC)); cost = 7; return; }
        if (word && k == 1) { fcw |= uint16_t(s << 4); cost = 7; return; }             // SETFLG
        if (word && k == 3) { fcw &= uint16_t(~(s << 4)); cost = 7; return; }          // RESFLG
        if (word && k == 5) { fcw ^= uint16_t(s << 4 | H); cost = 7; return; }         // COMFLG, which turns H over too
        if (word && k == 7) { cost = 7; return; }                                      // NOP
        if (k & 1) { undefined(); return; }
    }
    if (word && k == 9 && mode == 0) { uint16_t v = fetch(); cost = 12; pushW(s, v); return; }     // PUSH #
    static const uint8_t memory[9] = { 12, 11, 12, 0, 8, 7, 11, 0, 8 };
    if (k > 8 || k == 3 || k == 7) { undefined(); return; }
    cost = mode == 2 ? 7 : memory[k];
    if (word && k == 5) cost = 11;
    if (mode == 1) cost += k == 4 || k == 8 ? 1 : k == 5 && !word ? 5 : 1;             // over @Rn, less the address's own
    Ea e = operand(mode, s);
    if (word) {
        switch (k) {
        case 0: { uint16_t v = uint16_t(~getW(e)); zsW(v); putW(e, v); return; }       // COM
        case 1: { uint16_t b = fetch(); subW(getW(e), b, 0); return; }                 // CP #
        case 2: { uint16_t v = uint16_t(-getW(e)); zsW(v); flag(C, v); flag(PV, v == 0x8000); putW(e, v); return; }
        case 4: zsW(getW(e)); return;                                                  // TEST
        case 5: { uint16_t b = fetch(); putW(e, b); return; }                          // LD #
        case 6: { uint16_t v = getW(e); flag(S, v & 0x8000); putW(e, 0xFFFF); return; }     // TSET
        default: putW(e, 0); return;                                                   // CLR
        }
    }
    switch (k) {
    case 0: { uint8_t v = uint8_t(~getB(e)); logicB(v); putB(e, v); return; }
    case 1: { uint8_t b = uint8_t(fetch()); subB(getB(e), b, 0, true); return; }
    case 2: { uint8_t v = uint8_t(-getB(e)); zsB(v); flag(C, v); flag(PV, v == 0x80); putB(e, v); return; }
    case 4: logicB(getB(e)); return;
    case 5: { uint8_t b = uint8_t(fetch()); putB(e, b); return; }
    case 6: { uint8_t v = getB(e); flag(S, v & 0x80); putB(e, 0xFF); return; }
    default: putB(e, 0); return;
    }
}

void Z8001::relative() {
    int f = op >> 8 & 15, s = op >> 4 & 15, d = op & 15;
    switch (f) {
    case 0: case 1: case 2: case 3: case 4: case 5: case 7: {                          // LDR, or a base and a displacement
        int16_t by = int16_t(fetch());
        uint32_t a = s ? plus(regAddr(s), by) : plus(pc, by);
        uint8_t st = s ? spaceOf(s) : uint8_t(Z8000Bus::PROGRAM);
        cost = f == 4 ? 15 : f >= 5 ? 17 : 14;
        switch (f) {
        case 0: rb(d, mb(a, st)); return;
        case 1: r[d] = mw(a, st); return;
        case 2: mb(a, rb(d), st); return;
        case 3: mw(a, r[d], st); return;
        case 5: rl(d, ml(a, st)); return;
        case 7: ml(a, rl(d), st); return;
        }
        if (!segmented()) { r[d] = uint16_t(a); return; }                              // LDA, LDAR
        uint32_t v = s ? rl(s) : pcAsLong();
        rl(d, (v & 0xFFFF0000) | (a & 0xFFFF));
        return;
    }
    case 9: {                                                                          // LDPS @
        if (d || !s) break;
        if (!privileged()) return;
        uint32_t a = regAddr(s);
        uint8_t st = spaceOf(s);
        cost = segmented() ? 16 : 12;
        if (segmented()) { uint16_t v = mw(plus(a, 2), st); uint32_t p = ml(plus(a, 4), st); setFcw(v); jumpLong(p); }
        else { uint16_t v = mw(a, st), p = mw(plus(a, 2), st); setFcw(v); pc = (pc & 0x7F0000) | p; }
        return;
    }
    case 10: case 11: if (d > 11) break; if (privileged()) blockIo(f & 1); return;
    case 12: if (privileged()) { rb(d, inB(r[s], false)); cost = 10; } return;
    case 13: if (privileged()) { r[d] = inW(r[s], false); cost = 10; } return;
    case 14: if (privileged()) { outB(r[s], rb(d), false); cost = 10; } return;
    case 15: if (privileged()) { outW(r[s], r[d], false); cost = 10; } return;
    }
    undefined();
}

// A repeated instruction does one round and goes back to itself, so that an
// interrupt can come between.
void Z8001::blockIo(bool word) {
    int s = op >> 4 & 15, k = op & 15, by = word ? 2 : 1;
    bool special = k & 1;
    if ((k & 6) >= 4) {                                                                // IN and OUT with a port number
        uint16_t p = fetch();
        cost = 12;
        if (k & 2) { if (word) outW(p, r[s], special); else outB(p, rb(s), special); }
        else if (word) r[s] = inW(p, special);
        else rb(s, inB(p, special));
        return;
    }
    uint16_t w = fetch();
    int n = w >> 8 & 15, d = w >> 4 & 15;
    if (k & 8) by = -by;
    if (k & 2) {
        uint32_t a = regAddr(s);
        uint16_t v = word ? mw(a, spaceOf(s)) : mb(a, spaceOf(s));
        bump(s, by);
        if (word) outW(r[d], v, special); else outB(r[d], uint8_t(v), special);
    } else {
        uint32_t a = regAddr(d);
        if (word) mw(a, inW(r[s], special), spaceOf(d)); else mb(a, inB(r[s], special), spaceOf(d));
        bump(d, by);
    }
    bool last = !--r[n];
    flag(PV, last); flag(Z, last);
    cost = 21;
    if (!last && !(w & 8)) { pc = plus(pc, -4); cost = 10; }
}

void Z8001::indexed() {
    int f = op >> 8 & 15, s = op >> 4 & 15, d = op & 15;
    switch (f) {
    case 0: case 1: case 2: case 3: case 4: case 5: case 7: {
        if (!s) break;
        int x = r[fetch() >> 8 & 15];
        uint32_t a = plus(regAddr(s), x);
        uint8_t st = spaceOf(s);
        cost = f == 4 ? 15 : f >= 5 ? 17 : 14;
        switch (f) {
        case 0: rb(d, mb(a, st)); return;
        case 1: r[d] = mw(a, st); return;
        case 2: mb(a, rb(d), st); return;
        case 3: mw(a, r[d], st); return;
        case 4: if (segmented()) rl(d, (rl(s) & 0xFFFF0000) | (a & 0xFFFF)); else r[d] = uint16_t(a); return;
        case 5: rl(d, ml(a, st)); return;
        default: ml(a, rl(d), st); return;
        }
    }
    case 6: {                                                                          // LDA
        if (!segmented()) { uint16_t v = uint16_t(fetch() + (s ? r[s] : 0)); r[d] = v; cost = s ? 13 : 12; return; }
        uint16_t w = fetch();
        uint32_t v = w & 0x8000 ? uint32_t(w) << 16 | fetch() : uint32_t(w) << 16 | (w & 0xFF);
        cost = w & 0x8000 ? (s ? 16 : 15) : 13;
        if (s) v = (v & 0xFFFF0000) | ((v + r[s]) & 0xFFFF);
        rl(d, v);
        return;
    }
    case 9: {                                                                          // LDPS
        if (d) break;
        if (!privileged()) return;
        cost = segmented() ? 17 : 14;
        Ea e = operand(1, s);
        if (segmented()) { uint16_t v = mw(plus(e.a, 2), e.st); uint32_t p = ml(plus(e.a, 4), e.st); setFcw(v); jumpLong(p); }
        else { uint16_t v = mw(e.a, e.st), p = mw(plus(e.a, 2), e.st); setFcw(v); pc = (pc & 0x7F0000) | p; }
        return;
    }
    case 10: if (op & 0xFF) break; if (privileged()) { halted = true; cost = 8; } return;
    case 11:
        if (op == 0x7B00) {                                                            // IRET
            if (!privileged()) return;
            cost = segmented() ? 16 : 13;
            popW(sp());
            uint16_t v = popW(sp());
            if (segmented()) jumpLong(popL(14)); else pc = (pc & 0x7F0000) | popW(15);
            setFcw(v);
            return;
        }
        if (op == 0x7B08 || op == 0x7B09) { if (privileged()) cost = 5; return; }      // MSET, MRES
        if (op == 0x7B0A) { if (privileged()) { flag(S, true); cost = 7; } return; }   // MBIT: nothing pulls the pin low
        if (d == 13) { if (privileged()) { flag(Z, true); flag(S, false); cost = 12 + 7 * (r[s] ? r[s] : 65536); r[s] = 0; } return; }     // MREQ
        break;
    case 12:                                                                           // DI, EI: a 0 picks the interrupt
        if (op & 0xF8) break;
        if (!privileged()) return;
        cost = 7;
        { uint16_t m = uint16_t((op & 2 ? 0 : VIE) | (op & 1 ? 0 : NVIE)); if (op & 4) fcw |= m; else fcw &= uint16_t(~m); }
        return;
    case 13:                                                                           // LDCTL
        if ((d & 7) < 2) break;
        if (!privileged()) return;
        cost = 7;
        if (d & 8) switch (d & 7) {
            case 2: setFcw(r[s]); return;
            case 3: refresh = r[s]; return;
            case 4: psapSeg = r[s] & 0xFF00; return;
            case 5: psapOff = r[s] & 0xFF00; return;
            case 6: nspSeg = r[s]; return;
            default: nspOff = r[s]; return;
        }
        switch (d) {
        case 2: r[s] = fcw; return;
        case 3: r[s] = refresh; return;
        case 4: r[s] = psapSeg; return;
        case 5: r[s] = psapOff; return;
        case 6: r[s] = nspSeg; return;
        default: r[s] = nspOff; return;
        }
    case 15: enter(0x18, op); cost = segmented() ? 39 : 33; return;                    // SC
    }
    undefined();
}

void Z8001::registers() {
    int f = op >> 8 & 15, s = op >> 4 & 15, d = op & 15;
    switch (f) {
    case 0: {                                                                          // DAB
        if (d) break;
        uint8_t v = rb(s);
        bool sub = fcw & DA, high = fcw & C || v > 0x99;
        if (fcw & H || (v & 15) > 9) v = uint8_t(sub ? v - 6 : v + 6);
        if (high) v = uint8_t(sub ? v - 0x60 : v + 0x60);
        zsB(v); flag(C, high);
        rb(s, v); cost = 5;
        return;
    }
    case 1:                                                                            // EXTS
        cost = 11;
        if (d == 0) { r[s] = uint16_t(int16_t(int8_t(r[s]))); return; }
        if (d == 10) { r[s & 14] = r[s | 1] & 0x8000 ? 0xFFFF : 0; return; }
        if (d == 7) { rl(s & 12, r[(s & 12) + 2] & 0x8000 ? 0xFFFFFFFF : 0); return; }
        break;
    case 2: case 3: {
        bool w = f & 1;
        int bits = w ? 16 : 8;
        if (!(d & 1)) {                                                                // rotates
            uint16_t v = rotate(w ? r[s] : rb(s), bits, d & 4, d & 8, d & 2);
            if (w) r[s] = v; else rb(s, uint8_t(v));
            cost = d & 2 ? 7 : 6;
            return;
        }
        bool lng = d & 4, dynamic = d & 2;
        if (lng && !w) break;
        uint16_t x = fetch();
        int n = int8_t(dynamic ? r[x >> 8 & 15] : x);
        int steps = n < 0 ? -n : n;
        cost = (dynamic ? 15 : 13) + 3 * steps;
        bool arith = d & 8;
        if (lng) rl(s, shift(rl(s), 32, n, arith));
        else if (w) r[s] = uint16_t(shift(r[s], 16, n, arith));
        else rb(s, uint8_t(shift(rb(s), 8, n, arith)));
        return;
    }
    case 4: cost = 5; rb(d, addB(rb(d), rb(s), fcw & C ? 1 : 0)); return;
    case 5: cost = 5; r[d] = addW(r[d], r[s], fcw & C ? 1 : 0); return;
    case 6: cost = 5; rb(d, subB(rb(d), rb(s), fcw & C ? 1 : 0)); return;
    case 7: cost = 5; r[d] = subW(r[d], r[s], fcw & C ? 1 : 0); return;
    case 8: if (d & 1 || !s) break; translate(); return;
    case 10: case 11: if (((d & 7) != 1 && d & 1) || !s) break; blockMove(f & 1); return;
    case 12: {                                                                         // RRDB
        uint8_t a = rb(s), b = rb(d);
        rb(s, uint8_t(a >> 4 | b << 4)); rb(d, uint8_t((rb(d) & 0xF0) | (a & 15)));
        zsB(rb(d)); cost = 9;
        return;
    }
    case 13: r[s] = uint16_t(d); cost = 5; return;                                     // LDK
    case 14: {                                                                         // RLDB
        uint8_t a = rb(s), b = rb(d);
        rb(s, uint8_t(a << 4 | (b & 15))); rb(d, uint8_t((rb(d) & 0xF0) | a >> 4));
        zsB(rb(d)); cost = 9;
        return;
    }
    }
    undefined();
}

void Z8001::blockMove(bool word) {
    int s = op >> 4 & 15, k = op & 15, by = (word ? 2 : 1) * (k & 8 ? -1 : 1);
    uint16_t w = fetch();
    int n = w >> 8 & 15, d = w >> 4 & 15, cc = w & 15;
    if (k & 1) {                                                                       // LDI, LDD and repeats
        uint16_t v = word ? mw(regAddr(s), spaceOf(s)) : mb(regAddr(s), spaceOf(s));
        bump(s, by);
        if (word) mw(regAddr(d), v, spaceOf(d)); else mb(regAddr(d), uint8_t(v), spaceOf(d));
        bump(d, by);
        bool last = !--r[n];
        flag(PV, last); flag(Z, last);
        cost = 20;
        if (!last && !(cc & 8)) { pc = plus(pc, -4); cost = 9; }
        return;
    }
    bool strings = k & 2, repeat = k & 4;                                              // CPI, CPSI and the rest
    uint32_t from = regAddr(s), to = regAddr(d);
    if (word) { uint16_t b = mw(from, spaceOf(s)); subW(strings ? mw(to, spaceOf(d)) : r[d], b, 0); }
    else { uint8_t b = mb(from, spaceOf(s)); subB(strings ? mb(to, spaceOf(d)) : rb(d), b, 0, true); }
    bool met = cond(cc);
    flag(Z, met);
    bump(s, by);
    if (strings) bump(d, by);
    bool last = !--r[n];
    flag(PV, last);
    cost = strings ? 25 : 20;
    if (repeat && !last && !met) { pc = plus(pc, -4); cost = strings ? 14 : 9; }
}

void Z8001::translate() {
    int d = op >> 4 & 15, k = op & 15, by = k & 8 ? -1 : 1;
    uint16_t w = fetch();
    int n = w >> 8 & 15, t = w >> 4 & 15;
    uint32_t a = regAddr(d);
    uint8_t v = mb(plus(regAddr(t), mb(a, spaceOf(d))), spaceOf(t));
    bool test = k & 2, repeat = k & 4;
    if (!test) mb(a, v, spaceOf(d));
    bump(d, by);
    rb(1, v);
    bool last = !--r[n];
    flag(PV, last); flag(Z, !v);
    cost = 25;
    if (repeat && !last && !(test && v)) { pc = plus(pc, -4); cost = 14; }
}
