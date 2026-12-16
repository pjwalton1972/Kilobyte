// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "mcs51.h"
#include <cstring>

void Mcs51::reset() {
    memset(sfr, 0, sizeof sfr);
    sfr[SP] = 7;
    sfr[P0] = sfr[P1] = sfr[P2] = sfr[P3] = 0xFF;
    pc = 0;
    inService = 0;
    for (int p = 0; p < 4; p++) bus->portOut(p, 0xFF);
}

uint8_t Mcs51::readDirect(uint8_t a) {
    if (a < 128) return iram[a];
    uint8_t s = uint8_t(a - 128);
    switch (s) {
        // the pins, as the bus reports them (as MAME's core does)
        case P0: return bus->portIn(0);
        case P1: return bus->portIn(1);
        case P2: return bus->portIn(2);
        case P3: return bus->portIn(3);
        default: return sfr[s];
    }
}

uint8_t Mcs51::readDirectLatch(uint8_t a) { return a < 128 ? iram[a] : sfr[a - 128]; }

void Mcs51::writeDirect(uint8_t a, uint8_t v) {
    if (a < 128) { iram[a] = v; return; }
    uint8_t s = uint8_t(a - 128);
    sfr[s] = v;
    if (s == P0) bus->portOut(0, v);
    else if (s == P1) bus->portOut(1, v);
    else if (s == P2) bus->portOut(2, v);
    else if (s == P3) bus->portOut(3, v);
    else if (s == PSW) parity();
}

bool Mcs51::readBit(uint8_t b, bool latch) {
    uint8_t a = b < 128 ? uint8_t(0x20 + (b >> 3)) : uint8_t(b & 0xF8);
    uint8_t v = latch ? readDirectLatch(a) : readDirect(a);
    return (v >> (b & 7)) & 1;
}

void Mcs51::writeBit(uint8_t b, bool on) {
    uint8_t a = b < 128 ? uint8_t(0x20 + (b >> 3)) : uint8_t(b & 0xF8);
    uint8_t v = readDirectLatch(a);
    v = on ? uint8_t(v | (1 << (b & 7))) : uint8_t(v & ~(1 << (b & 7)));
    writeDirect(a, v);
}

void Mcs51::parity() {
    uint8_t a = sfr[ACC];
    a ^= a >> 4; a ^= a >> 2; a ^= a >> 1;
    sfr[PSW] = uint8_t((sfr[PSW] & 0xFE) | (a & 1));
}

void Mcs51::add(uint8_t v, bool carry) {
    int c = carry && cy() ? 1 : 0;
    int a = sfr[ACC];
    int r = a + v + c;
    uint8_t p = uint8_t(sfr[PSW] & ~(0x80 | 0x40 | 0x04));
    if (r > 0xFF) p |= 0x80;
    if (((a & 0x0F) + (v & 0x0F) + c) > 0x0F) p |= 0x40;
    if (((a ^ r) & (v ^ r) & 0x80)) p |= 0x04;
    sfr[PSW] = p;
    sfr[ACC] = uint8_t(r);
}

void Mcs51::subb(uint8_t v) {
    int c = cy() ? 1 : 0;
    int a = sfr[ACC];
    int r = a - v - c;
    uint8_t p = uint8_t(sfr[PSW] & ~(0x80 | 0x40 | 0x04));
    if (r < 0) p |= 0x80;
    if (((a & 0x0F) - (v & 0x0F) - c) < 0) p |= 0x40;
    if (((a ^ v) & (a ^ r) & 0x80)) p |= 0x04;
    sfr[PSW] = p;
    sfr[ACC] = uint8_t(r);
}

void Mcs51::timers(int cycles) {
    uint8_t tcon = sfr[TCON], tmod = sfr[TMOD];
    for (int t = 0; t < 2; t++) {
        bool run = tcon & (t ? 0x40 : 0x10);
        int mode = (tmod >> (t * 4)) & 3;
        if (!run) continue;
        if (tmod & (t ? 0x40 : 0x04)) continue;    // counter mode: no pulses on T0/T1
        uint8_t& tl = sfr[t ? TL1 : TL0];
        uint8_t& th = sfr[t ? TH1 : TH0];
        uint8_t tf = t ? 0x80 : 0x20;
        for (int k = 0; k < cycles; k++) {
            switch (mode) {
                case 0: {
                    int v = ((th << 5) | (tl & 0x1F)) + 1;
                    if (v >= 0x2000) { v = 0; sfr[TCON] |= tf; }
                    th = uint8_t(v >> 5); tl = uint8_t((tl & 0xE0) | (v & 0x1F));
                    break;
                }
                case 1: {
                    int v = ((th << 8) | tl) + 1;
                    if (v >= 0x10000) { v = 0; sfr[TCON] |= tf; }
                    th = uint8_t(v >> 8); tl = uint8_t(v);
                    break;
                }
                case 2:
                    if (++tl == 0) { tl = th; sfr[TCON] |= tf; }
                    break;
                default:
                    if (t == 0) {
                        if (++tl == 0) sfr[TCON] |= 0x20;
                        if ((tcon & 0x40) && ++th == 0) sfr[TCON] |= 0x80;
                    }
                    break;
            }
        }
    }
}

bool Mcs51::interrupts() {
    // external interrupts from P3.2 and P3.3 (edge: falling)
    bool i0 = int0Pin, i1 = int1Pin;
    if (sfr[TCON] & 0x01) { if (p3int0Last && !i0) sfr[TCON] |= 0x02; }
    else { if (!i0) sfr[TCON] |= 0x02; else sfr[TCON] &= ~0x02; }
    if (sfr[TCON] & 0x04) { if (p3int1Last && !i1) sfr[TCON] |= 0x08; }
    else { if (!i1) sfr[TCON] |= 0x08; else sfr[TCON] &= ~0x08; }
    p3int0Last = i0; p3int1Last = i1;

    uint8_t ie = sfr[IE];
    if (!(ie & 0x80)) return false;
    struct Src { uint8_t ieBit, flagReg, flagBit; uint16_t vec; bool clear; } srcs[5] = {
        {0x01, TCON, 0x02, 0x03, true}, {0x02, TCON, 0x20, 0x0B, true},
        {0x04, TCON, 0x08, 0x13, true}, {0x08, TCON, 0x80, 0x1B, true},
        {0x10, SCON, 0x03, 0x23, false},
    };
    for (int level = 2; level >= 1; level--) {
        if (inService >= level) return false;
        for (auto& s : srcs) {
            bool hi = sfr[IP] & s.ieBit;
            if ((level == 2) != hi) continue;
            if (!(ie & s.ieBit) || !(sfr[s.flagReg] & s.flagBit)) continue;
            // edge-triggered externals and timers clear their flag on entry
            if (s.clear && !(s.flagBit == 0x02 && !(sfr[TCON] & 0x01)) && !(s.flagBit == 0x08 && !(sfr[TCON] & 0x04)))
                sfr[s.flagReg] &= uint8_t(~s.flagBit);
            push(uint8_t(pc)); push(uint8_t(pc >> 8));
            pc = s.vec;
            inService = level;
            return true;
        }
    }
    return false;
}

int Mcs51::step() {
    if (interrupts()) { timers(2); return 2; }
    uint8_t op = fetch();
    int cyc = 1;
    auto rel = [&](uint8_t d) { pc = uint16_t(pc + int8_t(d)); };
    auto src = [&](uint8_t o, uint8_t& direct) -> uint8_t {
        // operand for opcodes x4-xF: #imm, direct, @R0, @R1, R0-R7
        int lo = o & 0x0F;
        if (lo == 4) return fetch();
        if (lo == 5) { direct = fetch(); return readDirect(direct); }
        if (lo == 6 || lo == 7) return readIndirect(R(lo - 6));
        return R(lo - 8);
    };
    switch (op) {
        case 0x00: break;                                                       // NOP
        case 0x01: case 0x21: case 0x41: case 0x61: case 0x81: case 0xA1: case 0xC1: case 0xE1: {   // AJMP
            uint8_t lo = fetch(); pc = uint16_t((pc & 0xF800) | ((op & 0xE0) << 3) | lo); cyc = 2; break;
        }
        case 0x11: case 0x31: case 0x51: case 0x71: case 0x91: case 0xB1: case 0xD1: case 0xF1: {   // ACALL
            uint8_t lo = fetch(); push(uint8_t(pc)); push(uint8_t(pc >> 8));
            pc = uint16_t((pc & 0xF800) | ((op & 0xE0) << 3) | lo); cyc = 2; break;
        }
        case 0x02: { uint16_t a = uint16_t(fetch() << 8); a |= fetch(); pc = a; cyc = 2; break; }          // LJMP
        case 0x12: { uint16_t a = uint16_t(fetch() << 8); a |= fetch(); push(uint8_t(pc)); push(uint8_t(pc >> 8)); pc = a; cyc = 2; break; }  // LCALL
        case 0x22: { uint16_t h = pop(); pc = uint16_t((h << 8) | pop()); cyc = 2; break; }                  // RET
        case 0x32: { uint16_t h = pop(); pc = uint16_t((h << 8) | pop()); if (inService) inService--; cyc = 2; break; }  // RETI
        case 0x03: A() = uint8_t((A() >> 1) | (A() << 7)); break;                                           // RR A
        case 0x13: { bool c = A() & 1; A() = uint8_t((A() >> 1) | (cy() ? 0x80 : 0)); setCy(c); break; }   // RRC A
        case 0x23: A() = uint8_t((A() << 1) | (A() >> 7)); break;                                           // RL A
        case 0x33: { bool c = A() & 0x80; A() = uint8_t((A() << 1) | (cy() ? 1 : 0)); setCy(c); break; }   // RLC A
        case 0x04: A()++; break;
        case 0x14: A()--; break;
        case 0x05: { uint8_t d = fetch(); writeDirect(d, uint8_t(readDirectLatch(d) + 1)); break; }
        case 0x15: { uint8_t d = fetch(); writeDirect(d, uint8_t(readDirectLatch(d) - 1)); break; }
        case 0x06: case 0x07: { uint8_t a = R(op & 1); writeIndirect(a, uint8_t(readIndirect(a) + 1)); break; }
        case 0x16: case 0x17: { uint8_t a = R(op & 1); writeIndirect(a, uint8_t(readIndirect(a) - 1)); break; }
        case 0x10: { uint8_t b = fetch(), d = fetch(); if (readBit(b, true)) { writeBit(b, false); rel(d); } cyc = 2; break; }   // JBC
        case 0x20: { uint8_t b = fetch(), d = fetch(); if (readBit(b)) rel(d); cyc = 2; break; }           // JB
        case 0x30: { uint8_t b = fetch(), d = fetch(); if (!readBit(b)) rel(d); cyc = 2; break; }          // JNB
        case 0x40: { uint8_t d = fetch(); if (cy()) rel(d); cyc = 2; break; }                               // JC
        case 0x50: { uint8_t d = fetch(); if (!cy()) rel(d); cyc = 2; break; }                              // JNC
        case 0x60: { uint8_t d = fetch(); if (!A()) rel(d); cyc = 2; break; }                               // JZ
        case 0x70: { uint8_t d = fetch(); if (A()) rel(d); cyc = 2; break; }                                // JNZ
        case 0x80: { uint8_t d = fetch(); rel(d); cyc = 2; break; }                                         // SJMP
        case 0x73: pc = uint16_t(A() + dptr()); cyc = 2; break;                                            // JMP @A+DPTR
        case 0x83: { uint16_t a = uint16_t(A() + pc); A() = bus->code(a); cyc = 2; break; }                // MOVC A,@A+PC
        case 0x93: A() = bus->code(uint16_t(A() + dptr())); cyc = 2; break;                                // MOVC A,@A+DPTR
        case 0x42: { uint8_t d = fetch(); writeDirect(d, readDirectLatch(d) | A()); break; }               // ORL d,A
        case 0x43: { uint8_t d = fetch(), i = fetch(); writeDirect(d, readDirectLatch(d) | i); cyc = 2; break; }
        case 0x52: { uint8_t d = fetch(); writeDirect(d, readDirectLatch(d) & A()); break; }
        case 0x53: { uint8_t d = fetch(), i = fetch(); writeDirect(d, readDirectLatch(d) & i); cyc = 2; break; }
        case 0x62: { uint8_t d = fetch(); writeDirect(d, readDirectLatch(d) ^ A()); break; }
        case 0x63: { uint8_t d = fetch(), i = fetch(); writeDirect(d, readDirectLatch(d) ^ i); cyc = 2; break; }
        case 0x72: { uint8_t b = fetch(); setCy(cy() || readBit(b)); cyc = 2; break; }                     // ORL C,bit
        case 0xA0: { uint8_t b = fetch(); setCy(cy() || !readBit(b)); cyc = 2; break; }
        case 0x82: { uint8_t b = fetch(); setCy(cy() && readBit(b)); cyc = 2; break; }                     // ANL C,bit
        case 0xB0: { uint8_t b = fetch(); setCy(cy() && !readBit(b)); cyc = 2; break; }
        case 0x74: A() = fetch(); break;                                                                    // MOV A,#
        case 0x75: { uint8_t d = fetch(), i = fetch(); writeDirect(d, i); cyc = 2; break; }                 // MOV d,#
        case 0x76: case 0x77: writeIndirect(R(op & 1), fetch()); break;
        case 0x84: {                                                                                        // DIV AB
            uint8_t b = sfr[B];
            uint8_t p = uint8_t(sfr[PSW] & ~0x84);
            if (b == 0) p |= 0x04;
            else { uint8_t q = uint8_t(A() / b), r = uint8_t(A() % b); A() = q; sfr[B] = r; }
            sfr[PSW] = p; cyc = 4; break;
        }
        case 0xA4: {                                                                                        // MUL AB
            uint16_t r = uint16_t(A() * sfr[B]);
            A() = uint8_t(r); sfr[B] = uint8_t(r >> 8);
            sfr[PSW] = uint8_t((sfr[PSW] & ~0x84) | (r > 0xFF ? 0x04 : 0)); cyc = 4; break;
        }
        case 0x85: { uint8_t s = fetch(), d = fetch(); writeDirect(d, readDirect(s)); cyc = 2; break; }    // MOV d,d (src first)
        case 0x86: case 0x87: { uint8_t d = fetch(); writeDirect(d, readIndirect(R(op & 1))); cyc = 2; break; }
        case 0x90: { uint16_t v = uint16_t(fetch() << 8); v |= fetch(); setDptr(v); cyc = 2; break; }       // MOV DPTR,#
        case 0x92: { uint8_t b = fetch(); writeBit(b, cy()); cyc = 2; break; }                              // MOV bit,C
        case 0xA2: { uint8_t b = fetch(); setCy(readBit(b)); break; }                                       // MOV C,bit
        case 0xA3: setDptr(uint16_t(dptr() + 1)); cyc = 2; break;
        case 0xA5: break;                                                                                   // reserved
        case 0xA6: case 0xA7: { uint8_t d = fetch(); writeIndirect(R(op & 1), readDirect(d)); cyc = 2; break; }
        case 0xB2: { uint8_t b = fetch(); writeBit(b, !readBit(b, true)); break; }                          // CPL bit
        case 0xB3: setCy(!cy()); break;
        case 0xB4: case 0xB5: case 0xB6: case 0xB7: {                                                       // CJNE
            uint8_t v1, v2, d;
            if (op == 0xB4) { v1 = A(); v2 = fetch(); }
            else if (op == 0xB5) { v1 = A(); v2 = readDirect(fetch()); }
            else { v1 = readIndirect(R(op & 1)); v2 = fetch(); }
            d = fetch();
            setCy(v1 < v2);
            if (v1 != v2) rel(d);
            cyc = 2; break;
        }
        case 0xC0: { uint8_t d = fetch(); push(readDirect(d)); cyc = 2; break; }                            // PUSH
        case 0xD0: { uint8_t d = fetch(); writeDirect(d, pop()); cyc = 2; break; }                          // POP
        case 0xC2: { uint8_t b = fetch(); writeBit(b, false); break; }                                      // CLR bit
        case 0xC3: setCy(false); break;
        case 0xD2: { uint8_t b = fetch(); writeBit(b, true); break; }                                       // SETB bit
        case 0xD3: setCy(true); break;
        case 0xC4: A() = uint8_t((A() << 4) | (A() >> 4)); break;                                           // SWAP
        case 0xC5: { uint8_t d = fetch(); uint8_t t = readDirectLatch(d); writeDirect(d, A()); A() = t; break; }   // XCH A,d
        case 0xC6: case 0xC7: { uint8_t a = R(op & 1); uint8_t t = readIndirect(a); writeIndirect(a, A()); A() = t; break; }
        case 0xD4: {                                                                                        // DA A
            int a = A();
            if ((a & 0x0F) > 9 || (sfr[PSW] & 0x40)) a += 6;
            if (a > 0xFF) setCy(true);
            if (((a >> 4) & 0x1F) > 9 || cy()) a += 0x60;
            if (a > 0xFF) setCy(true);
            A() = uint8_t(a); break;
        }
        case 0xD5: { uint8_t d = fetch(), r = fetch(); uint8_t v = uint8_t(readDirectLatch(d) - 1); writeDirect(d, v); if (v) rel(r); cyc = 2; break; }  // DJNZ d
        case 0xD6: case 0xD7: {                                                                             // XCHD
            uint8_t a = R(op & 1); uint8_t t = readIndirect(a);
            writeIndirect(a, uint8_t((t & 0xF0) | (A() & 0x0F))); A() = uint8_t((A() & 0xF0) | (t & 0x0F)); break;
        }
        case 0xE0: A() = bus->xread(dptr()); cyc = 2; break;                                                // MOVX A,@DPTR
        case 0xE2: case 0xE3: A() = bus->xread(uint16_t((sfr[P2] << 8) | R(op & 1))); cyc = 2; break;     // MOVX A,@Ri
        case 0xF0: bus->xwrite(dptr(), A()); cyc = 2; break;
        case 0xF2: case 0xF3: bus->xwrite(uint16_t((sfr[P2] << 8) | R(op & 1)), A()); cyc = 2; break;
        case 0xE4: A() = 0; break;                                                                          // CLR A
        case 0xE5: { uint8_t d = fetch(); A() = readDirect(d); break; }                                     // MOV A,d
        case 0xE6: case 0xE7: A() = readIndirect(R(op & 1)); break;
        case 0xF4: A() = uint8_t(~A()); break;                                                              // CPL A
        case 0xF5: { uint8_t d = fetch(); writeDirect(d, A()); break; }                                     // MOV d,A
        case 0xF6: case 0xF7: writeIndirect(R(op & 1), A()); break;
        default: {
            int hi = op >> 4, lo = op & 0x0F;
            uint8_t direct = 0;
            if (lo >= 8) {
                int r = lo - 8;
                switch (hi) {
                    case 0x0: R(r)++; break;
                    case 0x1: R(r)--; break;
                    case 0x2: add(R(r), false); break;
                    case 0x3: add(R(r), true); break;
                    case 0x4: A() |= R(r); break;
                    case 0x5: A() &= R(r); break;
                    case 0x6: A() ^= R(r); break;
                    case 0x7: R(r) = fetch(); break;
                    case 0x8: { uint8_t d = fetch(); writeDirect(d, R(r)); cyc = 2; break; }
                    case 0x9: subb(R(r)); break;
                    case 0xA: R(r) = readDirect(fetch()); cyc = 2; break;
                    case 0xB: { uint8_t i = fetch(), d = fetch(); setCy(R(r) < i); if (R(r) != i) rel(d); cyc = 2; break; }
                    case 0xC: { uint8_t t = R(r); R(r) = A(); A() = t; break; }
                    case 0xD: { uint8_t d = fetch(); if (--R(r)) rel(d); cyc = 2; break; }
                    case 0xE: A() = R(r); break;
                    case 0xF: R(r) = A(); break;
                }
            } else if (lo >= 4) {
                // A-register ALU forms: #imm, direct, @R0, @R1
                uint8_t v = src(op, direct);
                if (lo == 5) cyc = 1;
                switch (hi) {
                    case 0x2: add(v, false); break;
                    case 0x3: add(v, true); break;
                    case 0x4: A() |= v; break;
                    case 0x5: A() &= v; break;
                    case 0x6: A() ^= v; break;
                    case 0x9: subb(v); break;
                    default: break;
                }
            }
            break;
        }
    }
    parity();
    timers(cyc);
    return cyc;
}
