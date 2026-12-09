// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "m6809.h"

void M6809::reset() {
    CC = CC_I | CC_F;
    DP = 0;
    nmiPending = false;
    nmiArmed = false;
    waiting = syncing = false;
    PC = rd16(0xFFFE);
}

void M6809::pushAll() {
    CC |= CC_E;
    push16(S, PC);
    push16(S, U);
    push16(S, Y);
    push16(S, X);
    push8(S, DP);
    push8(S, B);
    push8(S, A);
    push8(S, CC);
}

int M6809::interrupts() {
    if (nmiPending && nmiArmed) {
        nmiPending = false;
        if (!waiting) pushAll();
        waiting = syncing = false;
        CC |= CC_I | CC_F;
        PC = rd16(0xFFFC);
        return 19;
    }
    if (firqLine && !(CC & CC_F)) {
        if (!waiting) {
            CC &= ~CC_E;
            push16(S, PC);
            push8(S, CC);
        }
        waiting = syncing = false;
        CC |= CC_I | CC_F;
        PC = rd16(0xFFF6);
        return 10;
    }
    if (irqLine && !(CC & CC_I)) {
        if (!waiting) pushAll();
        waiting = syncing = false;
        CC |= CC_I;
        PC = rd16(0xFFF8);
        return 19;
    }
    return 0;
}

int M6809::step() {
    int n = interrupts();
    if (n) return n;
    if (syncing) {
        // SYNC ends on any interrupt line, taken or not.
        if (irqLine || firqLine || nmiPending) syncing = false;
        else return 1;
    }
    if (waiting) return 1;
    cycles = 0;
    uint8_t op = fetch();
    if (op == 0x10) return page2(fetch()) + cycles;
    if (op == 0x11) return page3(fetch()) + cycles;
    return page0(op) + cycles;
}

// ------------------------------------------------------------------ helpers

uint16_t& M6809::indexReg(uint8_t post) {
    switch ((post >> 5) & 3) {
        case 0: return X;
        case 1: return Y;
        case 2: return U;
        default: return S;
    }
}

uint16_t M6809::eaIndexed() {
    uint8_t post = fetch();
    uint16_t& r = indexReg(post);
    if (!(post & 0x80)) {
        int off = post & 0x1F;
        if (off & 0x10) off -= 0x20;
        cycles += 1;
        return uint16_t(r + off);
    }
    uint16_t ea;
    switch (post & 0x0F) {
        case 0x0: ea = r; r += 1; cycles += 2; break;
        case 0x1: ea = r; r += 2; cycles += 3; break;
        case 0x2: r -= 1; ea = r; cycles += 2; break;
        case 0x3: r -= 2; ea = r; cycles += 3; break;
        case 0x4: ea = r; break;
        case 0x5: ea = uint16_t(r + int8_t(B)); cycles += 1; break;
        case 0x6: ea = uint16_t(r + int8_t(A)); cycles += 1; break;
        case 0x8: { int8_t o = int8_t(fetch()); ea = uint16_t(r + o); cycles += 1; break; }
        case 0x9: { uint16_t o = fetch16(); ea = uint16_t(r + o); cycles += 4; break; }
        case 0xB: ea = uint16_t(r + D()); cycles += 4; break;
        case 0xC: { int8_t o = int8_t(fetch()); ea = uint16_t(PC + o); cycles += 1; break; }
        case 0xD: { uint16_t o = fetch16(); ea = uint16_t(PC + o); cycles += 5; break; }
        case 0xF: ea = fetch16(); cycles += 5; break;
        default: ea = r; break;
    }
    if (post & 0x10) { ea = rd16(ea); cycles += 3; }
    return ea;
}

uint8_t M6809::add8(uint8_t a, uint8_t b, int carry) {
    unsigned r = unsigned(a) + b + carry;
    uint8_t res = uint8_t(r);
    CC &= ~(CC_H | CC_V | CC_C);
    if ((a ^ b ^ res) & 0x10) CC |= CC_H;
    if ((~(a ^ b) & (a ^ res)) & 0x80) CC |= CC_V;
    if (r & 0x100) CC |= CC_C;
    nz8(res);
    return res;
}

uint8_t M6809::sub8(uint8_t a, uint8_t b, int carry) {
    unsigned r = unsigned(a) - b - carry;
    uint8_t res = uint8_t(r);
    CC &= ~(CC_V | CC_C);
    if (((a ^ b) & (a ^ res)) & 0x80) CC |= CC_V;
    if (r & 0x100) CC |= CC_C;
    nz8(res);
    return res;
}

uint16_t M6809::add16(uint16_t a, uint16_t b) {
    uint32_t r = uint32_t(a) + b;
    uint16_t res = uint16_t(r);
    CC &= ~(CC_V | CC_C);
    if ((~(a ^ b) & (a ^ res)) & 0x8000) CC |= CC_V;
    if (r & 0x10000) CC |= CC_C;
    nz16(res);
    return res;
}

uint16_t M6809::sub16(uint16_t a, uint16_t b) {
    uint32_t r = uint32_t(a) - b;
    uint16_t res = uint16_t(r);
    CC &= ~(CC_V | CC_C);
    if (((a ^ b) & (a ^ res)) & 0x8000) CC |= CC_V;
    if (r & 0x10000) CC |= CC_C;
    nz16(res);
    return res;
}

uint8_t M6809::rmw(int op, uint8_t v) {
    uint8_t r = v;
    switch (op) {
        case 0x0: case 0x1:                                     // NEG
            r = uint8_t(-v);
            CC &= ~(CC_V | CC_C);
            if (v == 0x80) CC |= CC_V;
            if (v) CC |= CC_C;
            nz8(r); break;
        case 0x3:                                               // COM
            r = uint8_t(~v);
            CC = uint8_t((CC & ~CC_V) | CC_C);
            nz8(r); break;
        case 0x4:                                               // LSR
            CC = uint8_t((CC & ~CC_C) | (v & 1 ? CC_C : 0));
            r = uint8_t(v >> 1);
            nz8(r); break;
        case 0x6:                                               // ROR
            r = uint8_t((v >> 1) | (CC & CC_C ? 0x80 : 0));
            CC = uint8_t((CC & ~CC_C) | (v & 1 ? CC_C : 0));
            nz8(r); break;
        case 0x7:                                               // ASR
            CC = uint8_t((CC & ~CC_C) | (v & 1 ? CC_C : 0));
            r = uint8_t((v >> 1) | (v & 0x80));
            nz8(r); break;
        case 0x8:                                               // ASL / LSL
            r = uint8_t(v << 1);
            CC = uint8_t((CC & ~(CC_C | CC_V)) | (v & 0x80 ? CC_C : 0) | ((v ^ r) & 0x80 ? CC_V : 0));
            nz8(r); break;
        case 0x9:                                               // ROL
            r = uint8_t((v << 1) | (CC & CC_C ? 1 : 0));
            CC = uint8_t((CC & ~(CC_C | CC_V)) | (v & 0x80 ? CC_C : 0) | ((v ^ r) & 0x80 ? CC_V : 0));
            nz8(r); break;
        case 0xA:                                               // DEC
            r = uint8_t(v - 1);
            CC = uint8_t((CC & ~CC_V) | (v == 0x80 ? CC_V : 0));
            nz8(r); break;
        case 0xC:                                               // INC
            r = uint8_t(v + 1);
            CC = uint8_t((CC & ~CC_V) | (v == 0x7F ? CC_V : 0));
            nz8(r); break;
        case 0xD:                                               // TST
            CC &= ~CC_V;
            nz8(v); break;
        case 0xF:                                               // CLR
            r = 0;
            CC = uint8_t((CC & ~(CC_N | CC_V | CC_C)) | CC_Z); break;
        default: break;
    }
    return r;
}

bool M6809::cond(int c) const {
    bool C = CC & CC_C, Z = CC & CC_Z, N = CC & CC_N, V = CC & CC_V;
    switch (c & 15) {
        case 0x0: return true;
        case 0x1: return false;
        case 0x2: return !(C || Z);
        case 0x3: return C || Z;
        case 0x4: return !C;
        case 0x5: return C;
        case 0x6: return !Z;
        case 0x7: return Z;
        case 0x8: return !V;
        case 0x9: return V;
        case 0xA: return !N;
        case 0xB: return N;
        case 0xC: return N == V;
        case 0xD: return N != V;
        case 0xE: return !Z && N == V;
        default: return Z || N != V;
    }
}

uint16_t M6809::getReg(int r) const {
    switch (r) {
        case 0x0: return D();
        case 0x1: return X;
        case 0x2: return Y;
        case 0x3: return U;
        case 0x4: return S;
        case 0x5: return PC;
        case 0x8: return uint16_t(0xFF00 | A);
        case 0x9: return uint16_t(0xFF00 | B);
        case 0xA: return uint16_t(0xFF00 | CC);
        case 0xB: return uint16_t(0xFF00 | DP);
        default: return 0xFFFF;
    }
}

void M6809::setReg(int r, uint16_t v) {
    switch (r) {
        case 0x0: setD(v); break;
        case 0x1: X = v; break;
        case 0x2: Y = v; break;
        case 0x3: U = v; break;
        case 0x4: S = v; nmiArmed = true; break;
        case 0x5: PC = v; break;
        case 0x8: A = uint8_t(v); break;
        case 0x9: B = uint8_t(v); break;
        case 0xA: CC = uint8_t(v); break;
        case 0xB: DP = uint8_t(v); break;
        default: break;
    }
}

// ------------------------------------------------------------------ page 0

int M6809::page0(uint8_t op) {
    int hi = op >> 4, lo = op & 15;
    // Read-modify-write group: direct, A, B, indexed, extended.
    if (hi == 0x0 || hi == 0x6 || hi == 0x7) {
        uint16_t ea = hi == 0x0 ? eaDirect() : hi == 0x6 ? eaIndexed() : eaExtended();
        int base = hi == 0x0 ? 6 : hi == 0x6 ? 6 : 7;
        if (lo == 0xE) { PC = ea; return base - 3; }                 // JMP
        uint8_t v = rd(ea);
        uint8_t r = rmw(lo, v);
        if (lo != 0xD) wr(ea, r);
        return base;
    }
    if (hi == 0x4) { if (lo != 0xE) A = rmw(lo, A); return 2; }
    if (hi == 0x5) { if (lo != 0xE) B = rmw(lo, B); return 2; }
    if (hi == 0x2) {                                                  // short branches
        int8_t off = int8_t(fetch());
        if (cond(lo)) PC = uint16_t(PC + off);
        return 3;
    }
    if (hi >= 0x8) {
        bool bSide = hi >= 0xC;
        int mode = hi & 3;                                            // 0 imm, 1 dir, 2 idx, 3 ext
        bool wide = lo == 0x3 || lo == 0xC || lo == 0xE || lo == 0xF || (bSide && lo == 0xD);
        // BSR / JSR
        if (!bSide && lo == 0xD) {
            if (mode == 0) {
                int8_t off = int8_t(fetch());
                push16(S, PC);
                PC = uint16_t(PC + off);
                return 7;
            }
            uint16_t ea = mode == 1 ? eaDirect() : mode == 2 ? eaIndexed() : eaExtended();
            push16(S, PC);
            PC = ea;
            return mode == 3 ? 8 : 7;
        }
        bool store = lo == 0x7 || (lo == 0xF) || (bSide && lo == 0xD);
        int cyc;
        if (mode == 0) cyc = wide ? (lo == 0x3 || (!bSide && lo == 0xC) ? 4 : 3) : 2;
        else {
            cyc = mode == 3 ? 5 : 4;
            if (wide) cyc += (lo == 0x3 || (!bSide && lo == 0xC)) ? 2 : 1;
        }
        uint16_t ea = 0;
        if (mode == 1) ea = eaDirect();
        else if (mode == 2) ea = eaIndexed();
        else if (mode == 3) ea = eaExtended();
        if (store) {
            if (mode == 0) return cyc;                                // invalid immediate store
            CC &= ~CC_V;
            if (wide) {
                uint16_t v = bSide ? (lo == 0xD ? D() : U) : X;
                wr16(ea, v); nz16(v);
            } else {
                uint8_t v = bSide ? B : A;
                wr(ea, v); nz8(v);
            }
            return cyc;
        }
        if (wide) {
            uint16_t m = mode == 0 ? fetch16() : rd16(ea);
            switch (lo) {
                case 0x3: if (bSide) setD(add16(D(), m)); else setD(sub16(D(), m)); break;
                case 0xC: if (bSide) { setD(m); CC &= ~CC_V; nz16(m); } else sub16(X, m); break;
                case 0xE: CC &= ~CC_V; nz16(m); if (bSide) U = m; else X = m; break;
            }
            return cyc;
        }
        uint8_t m = mode == 0 ? fetch() : rd(ea);
        uint8_t& r = bSide ? B : A;
        switch (lo) {
            case 0x0: r = sub8(r, m, 0); break;
            case 0x1: sub8(r, m, 0); break;
            case 0x2: r = sub8(r, m, CC & CC_C ? 1 : 0); break;
            case 0x4: r &= m; CC &= ~CC_V; nz8(r); break;
            case 0x5: CC &= ~CC_V; nz8(uint8_t(r & m)); break;
            case 0x6: r = m; CC &= ~CC_V; nz8(r); break;
            case 0x8: r ^= m; CC &= ~CC_V; nz8(r); break;
            case 0x9: r = add8(r, m, CC & CC_C ? 1 : 0); break;
            case 0xA: r |= m; CC &= ~CC_V; nz8(r); break;
            case 0xB: r = add8(r, m, 0); break;
        }
        return cyc;
    }
    // 0x10-0x3F
    switch (op) {
        case 0x12: return 2;                                          // NOP
        case 0x13: syncing = true; return 2;                          // SYNC
        case 0x16: { uint16_t off = fetch16(); PC = uint16_t(PC + off); return 5; }
        case 0x17: { uint16_t off = fetch16(); push16(S, PC); PC = uint16_t(PC + off); return 9; }
        case 0x19: {                                                  // DAA
            uint8_t cf = 0, lsn = A & 0x0F, msn = A >> 4;
            if ((CC & CC_H) || lsn > 9) cf |= 0x06;
            if ((CC & CC_C) || msn > 9 || (msn > 8 && lsn > 9)) cf |= 0x60;
            unsigned r = unsigned(A) + cf;
            A = uint8_t(r);
            if (r & 0x100) CC |= CC_C;
            CC &= ~CC_V;
            nz8(A);
            return 2;
        }
        case 0x1A: CC |= fetch(); return 3;                           // ORCC
        case 0x1C: CC &= fetch(); return 3;                           // ANDCC
        case 0x1D: A = (B & 0x80) ? 0xFF : 0x00; nz16(D()); CC &= ~CC_V; return 2;   // SEX
        case 0x1E: {                                                  // EXG
            uint8_t p = fetch();
            uint16_t a = getReg(p >> 4), b = getReg(p & 15);
            setReg(p >> 4, b); setReg(p & 15, a);
            return 8;
        }
        case 0x1F: { uint8_t p = fetch(); setReg(p & 15, getReg(p >> 4)); return 6; }   // TFR
        case 0x30: X = eaIndexed(); CC = uint8_t((CC & ~CC_Z) | (X ? 0 : CC_Z)); return 4;
        case 0x31: Y = eaIndexed(); CC = uint8_t((CC & ~CC_Z) | (Y ? 0 : CC_Z)); return 4;
        case 0x32: S = eaIndexed(); nmiArmed = true; return 4;
        case 0x33: U = eaIndexed(); return 4;
        case 0x34: case 0x36: {                                       // PSHS / PSHU
            uint8_t p = fetch();
            bool sys = op == 0x34;
            uint16_t& sp = sys ? S : U;
            int c = 5;
            if (p & 0x80) { push16(sp, PC); c += 2; }
            if (p & 0x40) { push16(sp, sys ? U : S); c += 2; }
            if (p & 0x20) { push16(sp, Y); c += 2; }
            if (p & 0x10) { push16(sp, X); c += 2; }
            if (p & 0x08) { push8(sp, DP); c++; }
            if (p & 0x04) { push8(sp, B); c++; }
            if (p & 0x02) { push8(sp, A); c++; }
            if (p & 0x01) { push8(sp, CC); c++; }
            return c;
        }
        case 0x35: case 0x37: {                                       // PULS / PULU
            uint8_t p = fetch();
            bool sys = op == 0x35;
            uint16_t& sp = sys ? S : U;
            int c = 5;
            if (p & 0x01) { CC = pull8(sp); c++; }
            if (p & 0x02) { A = pull8(sp); c++; }
            if (p & 0x04) { B = pull8(sp); c++; }
            if (p & 0x08) { DP = pull8(sp); c++; }
            if (p & 0x10) { X = pull16(sp); c += 2; }
            if (p & 0x20) { Y = pull16(sp); c += 2; }
            if (p & 0x40) { if (sys) U = pull16(sp); else { S = pull16(sp); nmiArmed = true; } c += 2; }
            if (p & 0x80) { PC = pull16(sp); c += 2; }
            return c;
        }
        case 0x39: PC = pull16(S); return 5;                          // RTS
        case 0x3A: X = uint16_t(X + B); return 3;                     // ABX
        case 0x3B: {                                                  // RTI
            CC = pull8(S);
            int c = 6;
            if (CC & CC_E) {
                A = pull8(S); B = pull8(S); DP = pull8(S);
                X = pull16(S); Y = pull16(S); U = pull16(S);
                c = 15;
            }
            PC = pull16(S);
            return c;
        }
        case 0x3C: CC &= fetch(); pushAll(); waiting = true; return 20;   // CWAI
        case 0x3D: {                                                  // MUL
            uint16_t r = uint16_t(A * B);
            setD(r);
            CC = uint8_t((CC & ~(CC_Z | CC_C)) | (r ? 0 : CC_Z) | (r & 0x80 ? CC_C : 0));
            return 11;
        }
        case 0x3F: pushAll(); CC |= CC_I | CC_F; PC = rd16(0xFFFA); return 19;   // SWI
        default: return 2;                                            // undefined
    }
}

// ------------------------------------------------------------------ page 2 (0x10)

int M6809::page2(uint8_t op) {
    if (op >= 0x21 && op <= 0x2F) {
        uint16_t off = fetch16();
        if (cond(op & 15)) { PC = uint16_t(PC + off); return 6; }
        return 5;
    }
    if (op == 0x3F) { pushAll(); PC = rd16(0xFFF4); return 20; }      // SWI2
    int hi = op >> 4, lo = op & 15;
    if (hi < 0x8) return 2;
    int mode = hi & 3;
    uint16_t ea = 0;
    if (mode == 1) ea = eaDirect();
    else if (mode == 2) ea = eaIndexed();
    else if (mode == 3) ea = eaExtended();
    bool sSide = hi >= 0xC;
    // stores
    if (lo == 0xF) {
        if (mode == 0) return 4;
        uint16_t v = sSide ? S : Y;
        wr16(ea, v); CC &= ~CC_V; nz16(v);
        return mode == 3 ? 7 : 6;
    }
    uint16_t m = mode == 0 ? fetch16() : rd16(ea);
    switch (lo) {
        case 0x3: if (!sSide) sub16(D(), m); return mode == 0 ? 5 : mode == 3 ? 8 : 7;    // CMPD
        case 0xC: if (!sSide) sub16(Y, m); return mode == 0 ? 5 : mode == 3 ? 8 : 7;      // CMPY
        case 0xE:                                                                          // LDY / LDS
            CC &= ~CC_V; nz16(m);
            if (sSide) { S = m; nmiArmed = true; } else Y = m;
            return mode == 0 ? 4 : mode == 3 ? 7 : 6;
    }
    return 2;
}

// ------------------------------------------------------------------ page 3 (0x11)

int M6809::page3(uint8_t op) {
    if (op == 0x3F) { pushAll(); PC = rd16(0xFFF2); return 20; }      // SWI3
    int hi = op >> 4, lo = op & 15;
    if (hi < 0x8 || hi >= 0xC) return 2;
    int mode = hi & 3;
    uint16_t ea = 0;
    if (mode == 1) ea = eaDirect();
    else if (mode == 2) ea = eaIndexed();
    else if (mode == 3) ea = eaExtended();
    uint16_t m = mode == 0 ? fetch16() : rd16(ea);
    if (lo == 0x3) sub16(U, m);                                       // CMPU
    else if (lo == 0xC) sub16(S, m);                                  // CMPS
    return mode == 0 ? 5 : mode == 3 ? 8 : 7;
}
