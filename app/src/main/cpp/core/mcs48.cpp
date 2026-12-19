// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include <cstring>
#include "mcs48.h"

Mcs48::Mcs48(const uint8_t* r, int romSize, int ramSize) : rom(r), romMask(romSize - 1), ramMask(ramSize - 1) {
    reset();
}

void Mcs48::reset() {
    pc = 0; psw = 0x08; A = 0;
    p1 = p2 = bus = 0xFF;
    f1 = mb = tf = timerRun = counterRun = false;
    ibf = obf = ibfIrq = false; sts = 0;
    intEnable = tintEnable = inIrq = timerOvf = false;
    prescale = 0;
    if (p1Out) p1Out(p1);
    if (p2Out) p2Out(p2);
}

void Mcs48::push() {
    int sp = psw & 7;
    ram[8 + sp * 2] = uint8_t(pc);
    ram[9 + sp * 2] = uint8_t(((pc >> 8) & 0x0F) | (psw & 0xF0));
    psw = uint8_t((psw & 0xF8) | ((sp + 1) & 7));
}

void Mcs48::pull(bool restorePsw) {
    int sp = (psw - 1) & 7;
    psw = uint8_t((psw & 0xF8) | sp);
    uint8_t lo = ram[8 + sp * 2], hi = ram[9 + sp * 2];
    pc = uint16_t(((hi & 0x0F) << 8) | lo);
    if (restorePsw) psw = uint8_t((psw & 0x0F) | (hi & 0xF0) | 0x08);
}

void Mcs48::add(uint8_t v, bool carry) {
    int c = carry && (psw & 0x80) ? 1 : 0;
    int r = A + v + c;
    int h = (A & 15) + (v & 15) + c;
    psw = uint8_t((psw & 0x3F) | (r > 0xFF ? 0x80 : 0) | (h > 15 ? 0x40 : 0));
    A = uint8_t(r);
}

void Mcs48::jumpIf(bool cond) {
    uint8_t a = fetch();
    if (cond) pc = uint16_t(((pc - 1) & 0xF00) | a);
}

void Mcs48::tickTimer(int cycles) {
    if (timerRun) {
        prescale += cycles;
        while (prescale >= 32) {
            prescale -= 32;
            if (++timer == 0) { tf = true; timerOvf = true; }
        }
    }
    if (counterRun && t1In) {
        bool t1 = t1In();
        if (lastT1 && !t1 && ++timer == 0) { tf = true; timerOvf = true; }   // falling edge
        lastT1 = t1;
    }
}

int Mcs48::step() {
    // Interrupts: external (/INT low) then timer overflow.
    if (!inIrq && !afterRetr) {
        if (intEnable && (upi ? ibfIrq : intLine)) { ibfIrq = false; push(); pc = 3; inIrq = true; tickTimer(2); return 2; }
        if (tintEnable && timerOvf) { timerOvf = false; push(); pc = 7; inIrq = true; tickTimer(2); return 2; }
    }
    afterRetr = false;
    uint8_t op = fetch();
    int cycles = 1;
    auto port1 = [&]() { return uint8_t(p1In ? (p1In() & p1) : p1); };
    auto port2 = [&]() { return uint8_t(p2In ? (p2In() & p2) : p2); };
    if (upi) {
        bool done = true;
        switch (op) {
            case 0x02: dbbOut = A; obf = true; break;                    // OUT DBB,A
            case 0x22: A = dbbIn; ibf = false; break;                    // IN A,DBB
            case 0x86: jumpIf(obf); cycles = 2; break;                   // JOBF
            case 0xD6: jumpIf(!ibf); cycles = 2; break;                  // JNIBF
            case 0x90: sts = A & 0xF0; break;                            // MOV STS,A
            case 0xE5: case 0xF5: break;                                 // EN DMA, EN FLAGS (not wired)
            default: done = false; break;
        }
        if (done) { tickTimer(cycles); return cycles; }
    }
    switch (op) {
        case 0x00: break;
        case 0x02: bus = A; if (busOut) busOut(A); cycles = 2; break;
        case 0x03: add(fetch(), false); cycles = 2; break;
        case 0x05: intEnable = true; break;
        case 0x07: A--; break;
        case 0x08: A = busIn ? busIn() : bus; cycles = 2; break;
        case 0x09: A = port1(); cycles = 2; break;
        case 0x0A: A = port2(); cycles = 2; break;
        case 0x0C: case 0x0D: case 0x0E: case 0x0F: A = 0x0F; cycles = 2; break;    // MOVD A,Pp: nothing fitted
        case 0x10: case 0x11: ind(op & 1)++; break;
        case 0x13: add(fetch(), true); cycles = 2; break;
        case 0x15: intEnable = false; break;
        case 0x16: jumpIf(tf); tf = false; cycles = 2; break;
        case 0x17: A++; break;
        case 0x20: case 0x21: { uint8_t t = ind(op & 1); ind(op & 1) = A; A = t; break; }
        case 0x23: A = fetch(); cycles = 2; break;
        case 0x25: tintEnable = true; break;
        case 0x26: jumpIf(!(t0In && t0In())); cycles = 2; break;
        case 0x27: A = 0; break;
        case 0x30: case 0x31: { uint8_t& m = ind(op & 1); uint8_t t = m & 15; m = uint8_t((m & 0xF0) | (A & 15)); A = uint8_t((A & 0xF0) | t); break; }
        case 0x35: tintEnable = false; timerOvf = false; break;
        case 0x36: jumpIf(t0In && t0In()); cycles = 2; break;
        case 0x37: A = uint8_t(~A); break;
        case 0x39: p1 = A; if (p1Out) p1Out(A); cycles = 2; break;
        case 0x3A: p2 = A; if (p2Out) p2Out(A); cycles = 2; break;
        case 0x3C: case 0x3D: case 0x3E: case 0x3F: if (expanderOut) expanderOut(op & 3, A & 15); cycles = 2; break;
        case 0x40: case 0x41: A |= ind(op & 1); break;
        case 0x42: A = timer; break;
        case 0x43: A |= fetch(); cycles = 2; break;
        case 0x45: counterRun = true; timerRun = false; lastT1 = t1In && t1In(); break;
        case 0x46: jumpIf(!(t1In && t1In())); cycles = 2; break;
        case 0x47: A = uint8_t((A << 4) | (A >> 4)); break;
        case 0x50: case 0x51: A &= ind(op & 1); break;
        case 0x53: A &= fetch(); cycles = 2; break;
        case 0x55: timerRun = true; counterRun = false; prescale = 0; break;
        case 0x56: jumpIf(t1In && t1In()); cycles = 2; break;
        case 0x57: {                                                         // DA A
            int a = A;
            if ((a & 15) > 9 || (psw & 0x40)) { a += 6; if (a > 0xFF) psw |= 0x80; }
            if (((a >> 4) & 15) > 9 || (psw & 0x80)) { a += 0x60; psw |= 0x80; }
            A = uint8_t(a);
            break;
        }
        case 0x60: case 0x61: add(ind(op & 1), false); break;
        case 0x62: timer = A; break;
        case 0x65: timerRun = counterRun = false; break;
        case 0x67: { bool c = psw & 0x80; psw = uint8_t((psw & 0x7F) | ((A & 1) ? 0x80 : 0)); A = uint8_t((A >> 1) | (c ? 0x80 : 0)); break; }
        case 0x70: case 0x71: add(ind(op & 1), true); break;
        case 0x75: break;                                                    // ENT0 CLK
        case 0x76: jumpIf(f1); cycles = 2; break;
        case 0x77: A = uint8_t((A >> 1) | (A << 7)); break;
        case 0x80: case 0x81: A = movxIn ? movxIn(reg(op & 1)) : 0xFF; cycles = 2; break;   // MOVX A,@Rr
        case 0x83: pull(false); cycles = 2; break;
        case 0x85: psw &= ~0x20; break;
        case 0x86: jumpIf(intLine); cycles = 2; break;
        case 0x88: bus |= fetch(); if (busOut) busOut(bus); cycles = 2; break;
        case 0x89: p1 |= fetch(); if (p1Out) p1Out(p1); cycles = 2; break;
        case 0x8A: p2 |= fetch(); if (p2Out) p2Out(p2); cycles = 2; break;
        case 0x8C: case 0x8D: case 0x8E: case 0x8F: cycles = 2; break;
        case 0x90: case 0x91: if (movxOut) movxOut(reg(op & 1), A); cycles = 2; break;     // MOVX @Rr,A
        case 0x93: pull(true); inIrq = false; afterRetr = true; cycles = 2; break;
        case 0x95: psw ^= 0x20; break;
        case 0x96: jumpIf(A != 0); cycles = 2; break;
        case 0x97: psw &= ~0x80; break;
        case 0x98: bus &= fetch(); if (busOut) busOut(bus); cycles = 2; break;
        case 0x99: p1 &= fetch(); if (p1Out) p1Out(p1); cycles = 2; break;
        case 0x9A: p2 &= fetch(); if (p2Out) p2Out(p2); cycles = 2; break;
        case 0x9C: case 0x9D: case 0x9E: case 0x9F: cycles = 2; break;
        case 0xA0: case 0xA1: ind(op & 1) = A; break;
        case 0xA3: A = rom[((pc & 0xF00) | A) & romMask]; cycles = 2; break;
        case 0xA5: f1 = false; break;
        case 0xA7: psw ^= 0x80; break;
        case 0xB0: case 0xB1: ind(op & 1) = fetch(); cycles = 2; break;
        case 0xB3: pc = uint16_t((pc & 0xF00) | rom[((pc & 0xF00) | A) & romMask]); cycles = 2; break;
        case 0xB5: f1 = !f1; break;
        case 0xB6: jumpIf(psw & 0x20); cycles = 2; break;
        case 0xC5: psw &= ~0x10; break;
        case 0xC6: jumpIf(A == 0); cycles = 2; break;
        case 0xC7: A = uint8_t(psw | 0x08); break;
        case 0xD0: case 0xD1: A ^= ind(op & 1); break;
        case 0xD3: A ^= fetch(); cycles = 2; break;
        case 0xD5: psw |= 0x10; break;
        case 0xD7: psw = uint8_t(A | 0x08); break;
        case 0xE3: A = rom[(0x300 | A) & romMask]; cycles = 2; break;
        case 0xE5: mb = false; break;
        case 0xE6: jumpIf(!(psw & 0x80)); cycles = 2; break;
        case 0xE7: A = uint8_t((A << 1) | (A >> 7)); break;
        case 0xF0: case 0xF1: A = ind(op & 1); break;
        case 0xF5: mb = true; break;
        case 0xF6: jumpIf(psw & 0x80); cycles = 2; break;
        case 0xF7: { bool c = psw & 0x80; psw = uint8_t((psw & 0x7F) | ((A & 0x80) ? 0x80 : 0)); A = uint8_t((A << 1) | (c ? 1 : 0)); break; }
        default:
            switch (op & 0x1F) {
                case 0x04: { uint8_t a = fetch(); pc = uint16_t((mb ? 0x800 : 0) | ((op & 0xE0) << 3) | a); cycles = 2; break; }
                case 0x14: { uint8_t a = fetch(); push(); pc = uint16_t((mb ? 0x800 : 0) | ((op & 0xE0) << 3) | a); cycles = 2; break; }
                case 0x12: jumpIf(A & (1 << (op >> 5))); cycles = 2; break;
                default:
                    if (op >= 0x08 && (op & 0xF8) != 0) {
                        int n = op & 7;
                        switch (op & 0xF8) {
                            case 0x18: reg(n)++; break;
                            case 0x28: { uint8_t t = reg(n); reg(n) = A; A = t; break; }
                            case 0x48: A |= reg(n); break;
                            case 0x58: A &= reg(n); break;
                            case 0x68: add(reg(n), false); break;
                            case 0x78: add(reg(n), true); break;
                            case 0xA8: reg(n) = A; break;
                            case 0xB8: reg(n) = fetch(); cycles = 2; break;
                            case 0xC8: reg(n)--; break;
                            case 0xD8: A ^= reg(n); break;
                            case 0xE8: { uint8_t a = fetch(); if (--reg(n) != 0) pc = uint16_t(((pc - 1) & 0xF00) | a); cycles = 2; break; }
                            case 0xF8: A = reg(n); break;
                            default: break;
                        }
                    }
                    break;
            }
            break;
    }
    tickTimer(cycles);
    return cycles;
}

void Mcs48::save(std::vector<uint8_t>& out) const {
    out.push_back(A); out.push_back(psw); out.push_back(p1); out.push_back(p2); out.push_back(bus); out.push_back(timer);
    out.push_back(uint8_t(pc)); out.push_back(uint8_t(pc >> 8));
    out.insert(out.end(), ram, ram + 128);
    bool flags[12] = {f1, mb, tf, timerRun, counterRun, intEnable, tintEnable, inIrq, intLine, timerOvf, lastT1, false};
    for (bool f : flags) out.push_back(f);
    for (int i = 0; i < 4; i++) out.push_back(uint8_t(prescale >> (8 * i)));
}

bool Mcs48::load(const uint8_t* p, size_t n) {
    if (n < STATE_SIZE) return false;
    A = p[0]; psw = p[1]; p1 = p[2]; p2 = p[3]; bus = p[4]; timer = p[5];
    pc = uint16_t(p[6] | (p[7] << 8));
    memcpy(ram, p + 8, 128);
    const uint8_t* f = p + 136;
    f1 = f[0]; mb = f[1]; tf = f[2]; timerRun = f[3]; counterRun = f[4]; intEnable = f[5]; tintEnable = f[6];
    inIrq = f[7]; intLine = f[8]; timerOvf = f[9]; lastT1 = f[10];
    prescale = int(p[148] | (p[149] << 8) | (p[150] << 16) | (uint32_t(p[151]) << 24));
    return true;
}
