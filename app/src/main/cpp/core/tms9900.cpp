// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "tms9900.h"

// Clock counts follow the TMS9900 data manual: a base count per instruction
// plus the addressing-mode additions (table A); the bus adds wait states.

void Tms9900::reset() {
    st = 0;
    idle = false;
    intLevel = -1;
    cyc = 0;
    wp = bus->read16(0x0000);
    pc = bus->read16(0x0002);
    noInt = true;
}

void Tms9900::wrB(uint16_t a, uint8_t v) {
    uint16_t w = rd(a);
    if (a & 1) w = uint16_t((w & 0xFF00) | v);
    else w = uint16_t((w & 0x00FF) | (v << 8));
    wr(a, w);
}

void Tms9900::lae(uint16_t v) {
    st &= uint16_t(~(LGT | AGT | EQ));
    if (v) st |= LGT;
    if (int16_t(v) > 0) st |= AGT;
    if (!v) st |= EQ;
}

void Tms9900::laeB(uint8_t v) {
    lae(uint16_t(v << 8));
    parity(v);
}

void Tms9900::parity(uint8_t v) {
    int n = 0;
    for (int i = 0; i < 8; i++) n += (v >> i) & 1;
    setf(OP, n & 1);
}

// Compare a (source) with b (destination).
void Tms9900::cmp(uint16_t a, uint16_t b) {
    st &= uint16_t(~(LGT | AGT | EQ));
    if (a > b) st |= LGT;
    if (int16_t(a) > int16_t(b)) st |= AGT;
    if (a == b) st |= EQ;
}

// Effective address of a general operand (T = mode, r = register).
uint16_t Tms9900::ea(int t, int r, bool byte) {
    uint16_t ra = uint16_t(wp + 2 * r);
    switch (t) {
        case 0: return ra;
        case 1: cyc += 4; return rd(ra);
        case 2: {
            cyc += 8;
            uint16_t d = fetch();
            return r ? uint16_t(d + rd(ra)) : d;
        }
        default: {
            cyc += byte ? 6 : 8;
            uint16_t a = rd(ra);
            wr(ra, uint16_t(a + (byte ? 1 : 2)));
            return a;
        }
    }
}

void Tms9900::context(uint16_t vector, bool xop, uint16_t xopEa) {
    uint16_t nwp = rd(vector), npc = rd(uint16_t(vector + 2));
    uint16_t owp = wp, opc = pc, ost = st;
    wp = nwp;
    wr(uint16_t(wp + 26), owp);
    wr(uint16_t(wp + 28), opc);
    wr(uint16_t(wp + 30), ost);
    if (xop) { wr(uint16_t(wp + 22), xopEa); st |= XOPB; }
    pc = npc;
    noInt = true;
}

int Tms9900::step() {
    cyc = 0;
    bus->wait = 0;
    if (intLevel >= 0 && intLevel <= (st & 15) && !noInt) {
        uint16_t lvl = uint16_t(intLevel);
        idle = false;
        context(uint16_t(lvl * 4));
        st = uint16_t((st & 0xFFF0) | ((lvl ? lvl - 1 : 0) & 15));
        return 22 + bus->wait;
    }
    noInt = false;
    if (idle) return 4;
    uint16_t ir = fetch();
    exec(ir);
    return cyc + bus->wait;
}

void Tms9900::exec(uint16_t ir) {
    // cyc collects the addressing-mode clocks (in ea()) and each instruction's base count.
    auto EA = [&](int t, int r, bool byte) { return ea(t, r, byte); };
    int clocks = 0;
    if (ir >= 0x4000) {
        // Format I: two general operands
        int op = ir >> 12;
        bool byte = (op & 1) != 0;
        int td = (ir >> 10) & 3, d = (ir >> 6) & 15, ts = (ir >> 4) & 3, s = ir & 15;
        uint16_t sa = EA(ts, s, byte);
        uint16_t sv = byte ? uint16_t(rdB(sa) << 8) : rd(sa);
        uint16_t da = EA(td, d, byte);
        clocks = 14;
        int kind = op >> 1;   // 2 SZC, 3 S, 4 C, 5 A, 6 MOV, 7 SOC
        if (kind == 4) {      // C / CB
            uint16_t dv = byte ? uint16_t(rdB(da) << 8) : rd(da);
            cmp(sv, dv);
            if (byte) parity(uint8_t(sv >> 8));
        } else {
            uint16_t dv = 0;
            if (kind != 6) dv = byte ? uint16_t(rdB(da) << 8) : rd(da);
            uint32_t r = 0;
            switch (kind) {
                case 2: r = dv & uint16_t(~sv); break;
                case 3: r = uint32_t(dv) + uint16_t(~sv) + 1;
                        setf(C, r & 0x10000); setf(OV, ((dv ^ sv) & (dv ^ r) & 0x8000) != 0); break;
                case 5: r = uint32_t(dv) + sv;
                        setf(C, r & 0x10000); setf(OV, ((r ^ dv) & (r ^ sv) & 0x8000) != 0); break;
                case 6: r = sv; break;
                case 7: r = dv | sv; break;
            }
            uint16_t res = uint16_t(r);
            if (byte) { laeB(uint8_t(res >> 8)); wrB(da, uint8_t(res >> 8)); }
            else {
                lae(res);
                if (kind == 6) { rd(da); }             // the 9900 reads the destination first
                wr(da, res);
            }
        }
    } else if (ir >= 0x2000) {
        int op = (ir >> 10) & 7;   // 0 COC 1 CZC 2 XOR 3 XOP 4 LDCR 5 STCR 6 MPY 7 DIV
        int d = (ir >> 6) & 15, ts = (ir >> 4) & 3, s = ir & 15;
        switch (op) {
            case 0: case 1: case 2: {
                uint16_t sv = rd(EA(ts, s, false));
                uint16_t ra = uint16_t(wp + 2 * d);
                uint16_t dv = rd(ra);
                if (op == 0) setf(EQ, (sv & dv) == sv);
                else if (op == 1) setf(EQ, (sv & dv) == 0);
                else { uint16_t r = uint16_t(sv ^ dv); lae(r); wr(ra, r); }
                clocks = 14;
                break;
            }
            case 3: {
                uint16_t a = EA(ts, s, false);
                context(uint16_t(0x40 + 4 * d), true, a);
                clocks = 36;
                break;
            }
            case 4: {   // LDCR
                int n = d ? d : 16;
                uint16_t a = EA(ts, s, n <= 8);
                uint16_t v;
                if (n <= 8) { uint8_t b = rdB(a); v = b; laeB(b); }
                else { v = rd(a); lae(v); }
                uint16_t base12 = uint16_t(reg(12) >> 1);
                for (int i = 0; i < n; i++) bus->cruOut(uint16_t((base12 + i) & 0xFFF), (v >> i) & 1);
                clocks = 20 + 2 * n;
                break;
            }
            case 5: {   // STCR
                int n = d ? d : 16;
                uint16_t a = EA(ts, s, n <= 8);
                uint16_t base12 = uint16_t(reg(12) >> 1);
                uint16_t v = 0;
                for (int i = 0; i < n; i++) if (bus->cruIn(uint16_t((base12 + i) & 0xFFF))) v |= uint16_t(1 << i);
                if (n <= 8) { laeB(uint8_t(v)); wrB(a, uint8_t(v)); }
                else { lae(v); rd(a); wr(a, v); }
                clocks = n <= 7 ? 42 : n == 8 ? 44 : n < 16 ? 58 : 60;
                break;
            }
            case 6: {   // MPY
                uint16_t sv = rd(EA(ts, s, false));
                uint16_t ra = uint16_t(wp + 2 * d);
                uint32_t r = uint32_t(sv) * rd(ra);
                wr(ra, uint16_t(r >> 16));
                wr(uint16_t(ra + 2), uint16_t(r));
                clocks = 52;
                break;
            }
            default: {  // DIV
                uint16_t sv = rd(EA(ts, s, false));
                uint16_t ra = uint16_t(wp + 2 * d);
                uint16_t hi = rd(ra);
                if (hi >= sv) { st |= OV; clocks = 16; break; }
                st &= uint16_t(~OV);
                uint32_t dvd = uint32_t(hi) << 16 | rd(uint16_t(ra + 2));
                wr(ra, uint16_t(dvd / sv));
                wr(uint16_t(ra + 2), uint16_t(dvd % sv));
                clocks = 108;
                break;
            }
        }
    } else if (ir >= 0x1000) {
        // Jumps and single CRU bits
        int8_t disp = int8_t(ir & 0xFF);
        int op = (ir >> 8) & 15;
        if (op >= 0xD) {
            uint16_t bit = uint16_t(((reg(12) >> 1) + disp) & 0xFFF);
            if (op == 0xD) bus->cruOut(bit, 1);
            else if (op == 0xE) bus->cruOut(bit, 0);
            else setf(EQ, bus->cruIn(bit) != 0);
            clocks = 12;
        } else {
            bool lgt = st & LGT, agt = st & AGT, eq = st & EQ, c = st & C, ov = st & OV, opf = st & OP;
            bool j = false;
            switch (op) {
                case 0x0: j = true; break;                 // JMP
                case 0x1: j = !agt && !eq; break;          // JLT
                case 0x2: j = !lgt || eq; break;           // JLE
                case 0x3: j = eq; break;                   // JEQ
                case 0x4: j = lgt || eq; break;            // JHE
                case 0x5: j = agt; break;                  // JGT
                case 0x6: j = !eq; break;                  // JNE
                case 0x7: j = !c; break;                   // JNC
                case 0x8: j = c; break;                    // JOC
                case 0x9: j = !ov; break;                  // JNO
                case 0xA: j = !lgt && !eq; break;          // JL
                case 0xB: j = lgt && !eq; break;           // JH
                case 0xC: j = opf; break;                  // JOP
            }
            if (j) { pc = uint16_t(pc + 2 * disp); clocks = 10; }
            else clocks = 8;
        }
    } else if (ir >= 0x0800 && ir < 0x0C00) {
        // Shifts
        int op = (ir >> 8) & 3;   // 0 SRA 1 SRL 2 SLA 3 SRC
        int n = (ir >> 4) & 15, w = ir & 15;
        clocks = 12;
        if (!n) { n = reg(0) & 15; if (!n) n = 16; clocks = 20; }
        clocks += 2 * n;
        uint16_t ra = uint16_t(wp + 2 * w);
        uint16_t v = rd(ra);
        bool carry = false, ovf = false;
        for (int i = 0; i < n; i++) {
            switch (op) {
                case 0: carry = v & 1; v = uint16_t((v >> 1) | (v & 0x8000)); break;
                case 1: carry = v & 1; v = uint16_t(v >> 1); break;
                case 2: { carry = v & 0x8000; uint16_t nv = uint16_t(v << 1); if ((nv ^ v) & 0x8000) ovf = true; v = nv; break; }
                default: carry = v & 1; v = uint16_t((v >> 1) | (carry ? 0x8000 : 0)); break;
            }
        }
        setf(C, carry);
        if (op == 2) setf(OV, ovf);
        lae(v);
        wr(ra, v);
    } else if (ir >= 0x0400 && ir < 0x0800) {
        // Format VI: one general operand
        int op = (ir >> 6) & 15;
        int ts = (ir >> 4) & 3, s = ir & 15;
        uint16_t a = EA(ts, s, false);
        switch (op) {
            case 0x0: {  // BLWP
                uint16_t nwp = rd(a), npc = rd(uint16_t(a + 2));
                uint16_t owp = wp;
                wp = nwp;
                wr(uint16_t(wp + 26), owp);
                wr(uint16_t(wp + 28), pc);
                wr(uint16_t(wp + 30), st);
                pc = npc;
                noInt = true;
                clocks = 26;
                break;
            }
            case 0x1: pc = a; clocks = 8; break;                                   // B
            case 0x2: {                                                            // X
                uint16_t xi = rd(a);
                exec(xi);
                clocks = 8;
                break;
            }
            case 0x3: rd(a); wr(a, 0); clocks = 10; break;                          // CLR
            case 0x4: { uint16_t v = rd(a); uint32_t r = uint32_t(uint16_t(~v)) + 1;   // NEG
                        lae(uint16_t(r)); setf(C, r & 0x10000); setf(OV, v == 0x8000); wr(a, uint16_t(r)); clocks = 12; break; }
            case 0x5: { uint16_t v = uint16_t(~rd(a)); lae(v); wr(a, v); clocks = 10; break; }   // INV
            case 0x6: case 0x7: case 0x8: case 0x9: {                               // INC INCT DEC DECT
                uint16_t v = rd(a);
                uint32_t add = op == 6 ? 1 : op == 7 ? 2 : op == 8 ? 0xFFFF : 0xFFFE;
                uint32_t r = v + add;
                uint16_t sign = op >= 8 ? 0x8000 : 0;
                lae(uint16_t(r));
                setf(C, r & 0x10000);
                setf(OV, (v & 0x8000) == sign && (r & 0x8000) != sign);
                wr(a, uint16_t(r));
                clocks = 10;
                break;
            }
            case 0xA: wr(uint16_t(wp + 22), pc); pc = a; clocks = 12; break;        // BL
            case 0xB: { uint16_t v = rd(a); wr(a, uint16_t(v << 8 | v >> 8)); clocks = 10; break; }   // SWPB
            case 0xC: rd(a); wr(a, 0xFFFF); clocks = 10; break;                     // SETO
            case 0xD: {                                                             // ABS
                uint16_t v = rd(a);
                lae(v);
                setf(OV, v == 0x8000);
                st &= uint16_t(~C);
                if (v & 0x8000) { wr(a, uint16_t(-v)); clocks = 14; }
                else clocks = 12;
                break;
            }
            default: clocks = 6; break;                                             // illegal
        }
    } else if (ir >= 0x0200 && ir < 0x0400) {
        // Format VIII and the control instructions
        int op = (ir >> 5) & 15, w = ir & 15;
        uint16_t ra = uint16_t(wp + 2 * w);
        switch (op) {
            case 0x0: { uint16_t v = fetch(); lae(v); wr(ra, v); clocks = 12; break; }        // LI
            case 0x1: { uint16_t v = fetch(), d = rd(ra); uint32_t r = uint32_t(d) + v;     // AI
                        setf(C, r & 0x10000); setf(OV, ((r ^ d) & (r ^ v) & 0x8000) != 0);
                        lae(uint16_t(r)); wr(ra, uint16_t(r)); clocks = 14; break; }
            case 0x2: { uint16_t v = uint16_t(fetch() & rd(ra)); lae(v); wr(ra, v); clocks = 14; break; }   // ANDI
            case 0x3: { uint16_t v = uint16_t(fetch() | rd(ra)); lae(v); wr(ra, v); clocks = 14; break; }   // ORI
            case 0x4: { uint16_t v = fetch(); cmp(rd(ra), v); clocks = 14; break; }          // CI
            case 0x5: wr(ra, wp); clocks = 8; break;                                         // STWP
            case 0x6: wr(ra, st); clocks = 8; break;                                         // STST
            case 0x7: wp = fetch(); clocks = 10; break;                                      // LWPI
            case 0x8: { uint16_t v = fetch(); st = uint16_t((st & 0xFFF0) | (v & 15)); clocks = 16; break; }   // LIMI
            case 0xA: idle = true; clocks = 12; break;                                      // IDLE
            case 0xB: st &= 0xFFF0; clocks = 12; break;                                      // RSET
            case 0xC: {                                                                      // RTWP
                uint16_t nst = rd(uint16_t(wp + 30)), npc = rd(uint16_t(wp + 28)), nwp = rd(uint16_t(wp + 26));
                st = nst; pc = npc; wp = nwp;
                clocks = 14;
                break;
            }
            default: clocks = 12; break;                                                     // CKON CKOF LREX
        }
    } else {
        clocks = 6;   // illegal opcodes below >0200: do nothing
    }
    cyc += clocks;
}

void Tms9900::save(StateWriter& w) const {
    w.u16(pc); w.u16(wp); w.u16(st); w.u8(idle); w.u8(noInt);
}

void Tms9900::load(StateReader& r) {
    pc = r.u16(); wp = r.u16(); st = r.u16(); idle = r.u8(); noInt = r.u8();
}
