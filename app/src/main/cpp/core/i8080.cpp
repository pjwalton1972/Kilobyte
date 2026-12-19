// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "i8080.h"

// S Z 0 AC 0 P 1 C
enum : uint8_t { FC = 0x01, FP = 0x04, FA = 0x10, FZ = 0x40, FS = 0x80 };

static bool parityEven(uint8_t v) { v ^= v >> 4; v ^= v >> 2; v ^= v >> 1; return !(v & 1); }

// Cycles per opcode (conditional calls and returns: not taken; +6 when taken).
static const uint8_t CYC[256] = {
    4,10, 7, 5, 5, 5, 7, 4, 4,10, 7, 5, 5, 5, 7, 4,
    4,10, 7, 5, 5, 5, 7, 4, 4,10, 7, 5, 5, 5, 7, 4,
    4,10,16, 5, 5, 5, 7, 4, 4,10,16, 5, 5, 5, 7, 4,
    4,10,13, 5,10,10,10, 4, 4,10,13, 5, 5, 5, 7, 4,
    5, 5, 5, 5, 5, 5, 7, 5, 5, 5, 5, 5, 5, 5, 7, 5,
    5, 5, 5, 5, 5, 5, 7, 5, 5, 5, 5, 5, 5, 5, 7, 5,
    5, 5, 5, 5, 5, 5, 7, 5, 5, 5, 5, 5, 5, 5, 7, 5,
    7, 7, 7, 7, 7, 7, 7, 7, 5, 5, 5, 5, 5, 5, 7, 5,
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    5,10,10,10,11,11, 7,11, 5,10,10,10,11,17, 7,11,
    5,10,10,10,11,11, 7,11, 5,10,10,10,11,17, 7,11,
    5,10,10,18,11,11, 7,11, 5, 5,10, 4,11,17, 7,11,
    5,10,10, 4,11,11, 7,11, 5, 5,10, 4,11,17, 7,11,
};

I8080::I8080(I8080Bus* b) : bus(b) { reset(); }

void I8080::reset() {
    PC = 0; inte = false; halted = false; eiDelay = false;
}

uint8_t I8080::getR(int r) {
    switch (r) {
        case 0: return B; case 1: return C; case 2: return D; case 3: return E;
        case 4: return H; case 5: return L; case 6: return rd(HL()); default: return A;
    }
}

void I8080::setR(int r, uint8_t v) {
    switch (r) {
        case 0: B = v; break; case 1: C = v; break; case 2: D = v; break; case 3: E = v; break;
        case 4: H = v; break; case 5: L = v; break; case 6: wr(HL(), v); break; default: A = v; break;
    }
}

uint16_t I8080::getRP(int p) const {
    switch (p) { case 0: return BC(); case 1: return DE(); case 2: return HL(); default: return SP; }
}

void I8080::setRP(int p, uint16_t v) {
    switch (p) {
        case 0: B = uint8_t(v >> 8); C = uint8_t(v); break;
        case 1: D = uint8_t(v >> 8); E = uint8_t(v); break;
        case 2: H = uint8_t(v >> 8); L = uint8_t(v); break;
        default: SP = v; break;
    }
}

bool I8080::cond(int c) const {
    switch (c) {
        case 0: return !(F & FZ); case 1: return F & FZ;
        case 2: return !(F & FC); case 3: return F & FC;
        case 4: return !(F & FP); case 5: return F & FP;
        case 6: return !(F & FS); default: return F & FS;
    }
}

void I8080::setSZP(uint8_t v) {
    F = uint8_t((F & (FC | FA)) | 0x02 | (v & FS) | (v == 0 ? FZ : 0) | (parityEven(v) ? FP : 0));
}

// ADD ADC SUB SBB ANA XRA ORA CMP
void I8080::alu(int op, uint8_t v) {
    uint8_t a = A, res;
    bool cy, ac;
    switch (op) {
        case 0: case 1: {
            int c = op == 1 && (F & FC) ? 1 : 0;
            int r = a + v + c;
            res = uint8_t(r); cy = r > 0xFF; ac = ((a & 0xF) + (v & 0xF) + c) > 0xF;
            break;
        }
        case 2: case 3: case 7: {
            // subtraction is addition of the complement: the auxiliary carry is its carry out of bit 3
            int c = op == 3 && (F & FC) ? 0 : 1;
            uint8_t n = uint8_t(~v);
            int r = a + n + c;
            res = uint8_t(r); cy = r <= 0xFF; ac = ((a & 0xF) + (n & 0xF) + c) > 0xF;
            break;
        }
        case 4: res = a & v; cy = false; ac = ((a | v) & 0x08) != 0; break;
        case 5: res = a ^ v; cy = false; ac = false; break;
        default: res = a | v; cy = false; ac = false; break;
    }
    F = uint8_t((cy ? FC : 0) | (ac ? FA : 0));
    setSZP(res);
    if (op != 7) A = res;
}

int I8080::interrupt(uint8_t opcode) {
    if (!inte || eiDelay) return 0;
    inte = false;
    halted = false;
    // (the instruction on the bus: an RST, or any other single-byte one)
    if ((opcode & 0xC7) == 0xC7) { push(PC); PC = uint16_t(opcode & 0x38); t += 11; return 11; }
    int c = exec(opcode);
    t += c;
    return c;
}

int I8080::step() {
    eiDelay = false;
    if (halted) { t += 4; return 4; }
    uint8_t op = fetch();
    int c = exec(op);
    t += c;
    return c;
}

int I8080::exec(uint8_t op) {
    int c = CYC[op];
    if (op >= 0x40 && op < 0x80) {
        if (op == 0x76) { halted = true; return 7; }
        setR((op >> 3) & 7, getR(op & 7));
        return c;
    }
    if (op >= 0x80 && op < 0xC0) { alu((op >> 3) & 7, getR(op & 7)); return c; }
    int r = (op >> 3) & 7, p = (op >> 4) & 3;
    switch (op) {
        case 0x00: case 0x08: case 0x10: case 0x18: case 0x20: case 0x28: case 0x30: case 0x38: return c;
        case 0x01: case 0x11: case 0x21: case 0x31: setRP(p, fetch16()); return c;
        case 0x02: wr(BC(), A); return c;
        case 0x12: wr(DE(), A); return c;
        case 0x0A: A = rd(BC()); return c;
        case 0x1A: A = rd(DE()); return c;
        case 0x22: wr16(fetch16(), HL()); return c;
        case 0x2A: setRP(2, rd16(fetch16())); return c;
        case 0x32: wr(fetch16(), A); return c;
        case 0x3A: A = rd(fetch16()); return c;
        case 0x03: case 0x13: case 0x23: case 0x33: setRP(p, uint16_t(getRP(p) + 1)); return c;
        case 0x0B: case 0x1B: case 0x2B: case 0x3B: setRP(p, uint16_t(getRP(p) - 1)); return c;
        case 0x09: case 0x19: case 0x29: case 0x39: {
            uint32_t s = uint32_t(HL()) + getRP(p);
            setRP(2, uint16_t(s));
            F = uint8_t((F & ~FC) | (s > 0xFFFF ? FC : 0));
            return c;
        }
        case 0x04: case 0x0C: case 0x14: case 0x1C: case 0x24: case 0x2C: case 0x34: case 0x3C: {
            uint8_t v = uint8_t(getR(r) + 1);
            setR(r, v);
            F = uint8_t((F & FC) | ((v & 0xF) == 0 ? FA : 0));
            setSZP(v);
            return c;
        }
        case 0x05: case 0x0D: case 0x15: case 0x1D: case 0x25: case 0x2D: case 0x35: case 0x3D: {
            uint8_t v = uint8_t(getR(r) - 1);
            setR(r, v);
            F = uint8_t((F & FC) | ((v & 0xF) == 0xF ? 0 : FA));
            setSZP(v);
            return c;
        }
        case 0x06: case 0x0E: case 0x16: case 0x1E: case 0x26: case 0x2E: case 0x36: case 0x3E: setR(r, fetch()); return c;
        case 0x07: F = uint8_t((F & ~FC) | (A >> 7)); A = uint8_t(A << 1 | A >> 7); return c;
        case 0x0F: F = uint8_t((F & ~FC) | (A & 1)); A = uint8_t(A >> 1 | A << 7); return c;
        case 0x17: { uint8_t cy = F & FC; F = uint8_t((F & ~FC) | (A >> 7)); A = uint8_t(A << 1 | cy); return c; }
        case 0x1F: { uint8_t cy = F & FC; F = uint8_t((F & ~FC) | (A & 1)); A = uint8_t(A >> 1 | cy << 7); return c; }
        case 0x27: {   // DAA
            uint8_t add = 0;
            bool cy = F & FC;
            if ((A & 0xF) > 9 || (F & FA)) add = 0x06;
            if ((A >> 4) > 9 || cy || ((A >> 4) >= 9 && (A & 0xF) > 9)) { add |= 0x60; cy = true; }
            alu(0, add);
            F = uint8_t((F & ~FC) | (cy ? FC : 0));
            return c;
        }
        case 0x2F: A = uint8_t(~A); return c;
        case 0x37: F |= FC; return c;
        case 0x3F: F ^= FC; return c;
        case 0xC6: case 0xCE: case 0xD6: case 0xDE: case 0xE6: case 0xEE: case 0xF6: case 0xFE: alu(r, fetch()); return c;
        case 0xC3: case 0xCB: PC = fetch16(); return c;
        case 0xC2: case 0xCA: case 0xD2: case 0xDA: case 0xE2: case 0xEA: case 0xF2: case 0xFA: {
            uint16_t a = fetch16();
            if (cond(r)) PC = a;
            return c;
        }
        case 0xCD: case 0xDD: case 0xED: case 0xFD: { uint16_t a = fetch16(); push(PC); PC = a; return c; }
        case 0xC4: case 0xCC: case 0xD4: case 0xDC: case 0xE4: case 0xEC: case 0xF4: case 0xFC: {
            uint16_t a = fetch16();
            if (cond(r)) { push(PC); PC = a; return c + 6; }
            return c;
        }
        case 0xC9: case 0xD9: PC = pop(); return c;
        case 0xC0: case 0xC8: case 0xD0: case 0xD8: case 0xE0: case 0xE8: case 0xF0: case 0xF8:
            if (cond(r)) { PC = pop(); return c + 6; }
            return c;
        case 0xC7: case 0xCF: case 0xD7: case 0xDF: case 0xE7: case 0xEF: case 0xF7: case 0xFF: push(PC); PC = uint16_t(op & 0x38); return c;
        case 0xC5: case 0xD5: case 0xE5: push(getRP(p)); return c;
        case 0xF5: push(uint16_t(A << 8 | ((F & 0xD7) | 0x02))); return c;
        case 0xC1: case 0xD1: case 0xE1: setRP(p, pop()); return c;
        case 0xF1: { uint16_t v = pop(); A = uint8_t(v >> 8); F = uint8_t((v & 0xD7) | 0x02); return c; }
        case 0xE3: { uint16_t v = rd16(SP); wr16(SP, HL()); setRP(2, v); return c; }
        case 0xE9: PC = HL(); return c;
        case 0xF9: SP = HL(); return c;
        case 0xEB: { uint8_t h = H, l = L; H = D; L = E; D = h; E = l; return c; }
        case 0xD3: { uint8_t port = fetch(); busAddr = uint16_t(port << 8 | port); busData = A; bus->out(port, A); return c; }
        case 0xDB: { uint8_t port = fetch(); busAddr = uint16_t(port << 8 | port); A = busData = bus->in(port); return c; }
        case 0xF3: inte = false; return c;
        case 0xFB: inte = true; eiDelay = true; return c;
    }
    return c;
}
