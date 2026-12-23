// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "hd6303.h"

static const uint8_t CYCLES[256] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 4, 1, 1, 1, 1, 1,
    3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    1, 1, 3, 3, 1, 1, 4, 4, 4, 5, 1,10, 5, 7, 9,12,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    6, 7, 7, 6, 6, 7, 6, 6, 6, 6, 6, 5, 6, 4, 3, 5,
    6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 4, 6, 4, 3, 5,
    2, 2, 2, 3, 2, 2, 2, 1, 2, 2, 2, 2, 3, 5, 3, 1,
    3, 3, 3, 4, 3, 3, 3, 3, 3, 3, 3, 3, 4, 5, 4, 4,
    4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,
    4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 4, 4, 5, 6, 5, 5,
    2, 2, 2, 3, 2, 2, 2, 1, 2, 2, 2, 2, 3, 1, 3, 1,
    3, 3, 3, 4, 3, 3, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4,
    4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,
    4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,
};

// ------------------------------------------------------------------ the registers inside

void Hd6303::reset() {
    memset(io, 0, sizeof io);
    io[0x14] = 0xC0;
    frc = 0; ocr = 0xFFFF; icr = 0; flagsSeen = 0;
    timerOut = nmiPending = waiting = sleeping = false;
    rdrf = rdrfSeen = orfe = false; rxWait = 0;
    cc = 0xD0;
    bus->spPort1Out(0xFF);
    pc = rd16(0xFFFE);
}

uint8_t Hd6303::regRead(int r) {
    switch (r) {
        case 0x00: case 0x01: return 0xFF;
        case 0x02: return uint8_t((io[2] & io[0]) | (bus->spPort1() & ~io[0]));
        case 0x03: return uint8_t((io[3] & io[1] & 0x1F) | (((pin ? 1 : 0) | 0x1E) & ~io[1] & 0x1F) | 0x40);
        case 0x08: flagsSeen = io[8] & 0xE0; return io[8];
        case 0x09: if (flagsSeen & 0x20) { io[8] &= uint8_t(~0x20); flagsSeen &= uint8_t(~0x20); } return uint8_t(frc >> 8);
        case 0x0A: return uint8_t(frc);
        case 0x0B: return uint8_t(ocr >> 8);
        case 0x0C: return uint8_t(ocr);
        case 0x0D: if (flagsSeen & 0x80) { io[8] &= uint8_t(~0x80); flagsSeen &= uint8_t(~0x80); } return uint8_t(icr >> 8);
        case 0x0E: return uint8_t(icr);
        case 0x11: if (rdrf || orfe) rdrfSeen = true; return uint8_t((io[0x11] & 0x1F) | 0x20 | (rdrf ? 0x80 : 0) | (orfe ? 0x40 : 0));
        case 0x12: if (rdrfSeen) { rdrf = orfe = rdrfSeen = false; } return rdr;
        default: return io[r];
    }
}

void Hd6303::regWrite(int r, uint8_t v) {
    switch (r) {
        case 0x00: case 0x02: io[r] = v; bus->spPort1Out(uint8_t(io[2] | ~io[0])); break;
        case 0x08: io[8] = uint8_t((io[8] & 0xE0) | (v & 0x1F)); break;
        case 0x09: io[9] = v; frc = 0xFFF8; break;
        case 0x0A: frc = uint16_t(io[9] << 8 | v); break;       // (only a sixteen-bit store sets the count)
        case 0x0B: ocr = uint16_t((ocr & 0xFF) | v << 8); if (flagsSeen & 0x40) { io[8] &= uint8_t(~0x40); flagsSeen &= uint8_t(~0x40); } break;
        case 0x0C: ocr = uint16_t((ocr & 0xFF00) | v); if (flagsSeen & 0x40) { io[8] &= uint8_t(~0x40); flagsSeen &= uint8_t(~0x40); } break;
        case 0x0D: case 0x0E: case 0x12: break;
        default: io[r] = v; break;
    }
}

void Hd6303::capturePin(bool level) {
    if (level == pin) return;
    pin = level;
    if (level == bool(io[8] & 2)) { icr = frc; io[8] |= 0x80; }
}

void Hd6303::tick(int n) {
    int toMatch = uint16_t(ocr - frc);
    if (toMatch == 0) toMatch = 0x10000;
    if (n >= toMatch) { io[8] |= 0x40; timerOut = io[8] & 1; }
    if (frc + n > 0xFFFF) io[8] |= 0x20;
    frc = uint16_t(frc + n);
    if (rxWait > 0) rxWait -= n;
    else if (!rx.empty() && (io[0x11] & 8) && !rdrf) {
        rdr = rx.front(); rx.pop_front();
        rdrf = true; rdrfSeen = false;
        rxWait = rxPeriod;
    }
}

// ------------------------------------------------------------------ arithmetic

uint8_t Hd6303::add8(uint8_t l, uint8_t r, int c) {
    int s = l + r + c;
    flag(H, (l ^ r ^ s) & 0x10); flag(C, s > 255); flag(V, ~(l ^ r) & (l ^ s) & 0x80);
    nz8(uint8_t(s));
    return uint8_t(s);
}
uint8_t Hd6303::sub8(uint8_t l, uint8_t r, int c) {
    int s = l - r - c;
    flag(C, s < 0); flag(V, (l ^ r) & (l ^ s) & 0x80);
    nz8(uint8_t(s));
    return uint8_t(s);
}
uint16_t Hd6303::add16(uint16_t l, uint16_t r) {
    uint32_t s = uint32_t(l) + r;
    flag(C, s > 0xFFFF); flag(V, ~(l ^ r) & (l ^ s) & 0x8000);
    nz16(uint16_t(s));
    return uint16_t(s);
}
uint16_t Hd6303::sub16(uint16_t l, uint16_t r) {
    int s = l - r;
    flag(C, s < 0); flag(V, (l ^ r) & (l ^ s) & 0x8000);
    nz16(uint16_t(s));
    return uint16_t(s);
}

uint8_t Hd6303::modify(int op, uint8_t v) {
    uint8_t r = v;
    bool c;
    auto shifted = [&](bool carry) { nz8(r); flag(C, carry); flag(V, bool(cc & N) != carry); };
    switch (op) {
        case 0x0: r = uint8_t(-v); nz8(r); flag(V, r == 0x80); flag(C, r != 0); break;                     // NEG
        case 0x3: r = uint8_t(~v); nz8(r); flag(V, false); flag(C, true); break;                           // COM
        case 0x4: c = v & 1; r = uint8_t(v >> 1); shifted(c); break;                                       // LSR
        case 0x6: c = v & 1; r = uint8_t(v >> 1 | (cc & C ? 0x80 : 0)); shifted(c); break;                 // ROR
        case 0x7: c = v & 1; r = uint8_t(v >> 1 | (v & 0x80)); shifted(c); break;                          // ASR
        case 0x8: c = v & 0x80; r = uint8_t(v << 1); shifted(c); break;                                    // ASL
        case 0x9: c = v & 0x80; r = uint8_t(v << 1 | (cc & C)); shifted(c); break;                         // ROL
        case 0xA: r = uint8_t(v - 1); nz8(r); flag(V, v == 0x80); break;                                   // DEC
        case 0xC: r = uint8_t(v + 1); nz8(r); flag(V, v == 0x7F); break;                                   // INC
        case 0xD: nz8(v); flag(V, false); flag(C, false); break;                                           // TST
        case 0xF: r = 0; nz8(0); flag(V, false); flag(C, false); break;                                    // CLR
    }
    return r;
}

// ------------------------------------------------------------------ interrupts

void Hd6303::stackAll() { push16(pc); push16(x); push(a); push(b); push(uint8_t(cc | 0xC0)); }

void Hd6303::interrupt(uint16_t vector) {
    if (!waiting) stackAll();
    waiting = sleeping = false;
    cc |= I;
    pc = rd16(vector);
}

bool Hd6303::pending(uint16_t& v) {
    if (nmiPending) { v = 0xFFFC; return true; }
    uint8_t t = io[8], s = io[0x11];
    if (irq1) v = 0xFFF8;
    else if ((t & 0x90) == 0x90) v = 0xFFF6;
    else if ((t & 0x48) == 0x48) v = 0xFFF4;
    else if ((t & 0x24) == 0x24) v = 0xFFF2;
    else if (((rdrf || orfe) && (s & 0x10)) || (s & 0x04)) v = 0xFFF0;
    else return false;
    return true;
}

int Hd6303::step() {
    uint16_t v;
    int n;
    if (pending(v)) {
        if (v == 0xFFFC || !(cc & I)) {
            if (v == 0xFFFC) nmiPending = false;
            n = waiting ? 4 : 12;
            interrupt(v);
            tick(n);
            return n;
        }
        sleeping = false;                                        // masked: SLP just carries on
    }
    if (waiting || sleeping) { tick(4); return 4; }
    uint8_t op = fetch();
    n = CYCLES[op];
    execute(op);
    tick(n);
    return n;
}

// ------------------------------------------------------------------ instructions

void Hd6303::execute(uint8_t op) {
    if (op >= 0x80) {
        // two banks of sixteen operations (A then B) in four addressing modes
        const bool bBank = op & 0x40;
        const int mode = (op >> 4) & 3, o = op & 15;
        uint8_t& r = bBank ? b : a;
        const bool wide = o == 3 || o == 0xC || o == 0xE;
        uint16_t ea = 0;
        if (op == 0x8D) { int8_t rel = int8_t(fetch()); push16(pc); pc = uint16_t(pc + rel); return; }     // BSR
        switch (mode) {
            case 0: ea = pc; if (o == 7 || o == 0xF || op == 0xCD) { trap(); return; }
                    pc = uint16_t(pc + (wide ? 2 : 1)); break;
            case 1: ea = fetch(); break;
            case 2: ea = uint16_t(x + fetch()); break;
            default: ea = fetch16(); break;
        }
        uint16_t w;
        switch (o) {
            case 0x0: r = sub8(r, rd(ea), 0); break;
            case 0x1: sub8(r, rd(ea), 0); break;
            case 0x2: r = sub8(r, rd(ea), cc & C); break;
            case 0x3: setD(bBank ? add16(d(), rd16(ea)) : sub16(d(), rd16(ea))); break;
            case 0x4: r &= rd(ea); nz8(r); flag(V, false); break;
            case 0x5: nz8(r & rd(ea)); flag(V, false); break;
            case 0x6: r = rd(ea); nz8(r); flag(V, false); break;
            case 0x7: wr(ea, r); nz8(r); flag(V, false); break;
            case 0x8: r ^= rd(ea); nz8(r); flag(V, false); break;
            case 0x9: r = add8(r, rd(ea), cc & C); break;
            case 0xA: r |= rd(ea); nz8(r); flag(V, false); break;
            case 0xB: r = add8(r, rd(ea), 0); break;
            case 0xC: if (bBank) { w = rd16(ea); setD(w); nz16(w); flag(V, false); } else sub16(x, rd16(ea)); break;       // LDD / CPX
            case 0xD: if (bBank) { wr16(ea, d()); nz16(d()); flag(V, false); } else { push16(pc); pc = ea; } break;       // STD / JSR
            case 0xE: w = rd16(ea); (bBank ? x : sp) = w; nz16(w); flag(V, false); break;
            case 0xF: w = bBank ? x : sp; wr16(ea, w); nz16(w); flag(V, false); break;
        }
        return;
    }
    if (op >= 0x40) {
        const int o = op & 15, mode = (op >> 4) & 3;
        if (o == 1 || o == 2 || o == 5 || o == 0xB) {                     // Hitachi's bit operations on memory
            if (mode < 2) { trap(); return; }
            uint8_t m = fetch();
            uint16_t ea = mode == 2 ? uint16_t(x + fetch()) : fetch();
            uint8_t v = rd(ea);
            v = o == 1 ? v & m : o == 2 ? v | m : o == 5 ? v ^ m : v & m;
            nz8(v); flag(V, false);
            if (o != 0xB) wr(ea, v);
            return;
        }
        if (mode < 2) {
            if (o == 0xE) { trap(); return; }
            uint8_t& r = mode ? b : a;
            uint8_t v = modify(o, r);
            if (o != 0xD) r = v;
            return;
        }
        uint16_t ea = mode == 2 ? uint16_t(x + fetch()) : fetch16();
        if (o == 0xE) { pc = ea; return; }                                // JMP
        uint8_t v = modify(o, o == 0xF ? 0 : rd(ea));
        if (o != 0xD) wr(ea, v);
        return;
    }
    if ((op & 0xF0) == 0x20) {                                            // branches
        int8_t rel = int8_t(fetch());
        bool n = cc & N, z = cc & Z, v = cc & V, c = cc & C, t = true;
        switch ((op >> 1) & 7) {
            case 0: t = true; break;
            case 1: t = !(c || z); break;
            case 2: t = !c; break;
            case 3: t = !z; break;
            case 4: t = !v; break;
            case 5: t = !n; break;
            case 6: t = n == v; break;
            case 7: t = !z && n == v; break;
        }
        if (op & 1) t = !t;
        if (t) pc = uint16_t(pc + rel);
        return;
    }
    uint16_t w;
    switch (op) {
        case 0x01: break;
        case 0x04: w = d(); flag(C, w & 1); w >>= 1; setD(w); nz16(w); flag(V, cc & C); break;             // LSRD
        case 0x05: w = d(); flag(C, w & 0x8000); w = uint16_t(w << 1); setD(w); nz16(w); flag(V, bool(cc & N) != bool(cc & C)); break;
        case 0x06: cc = uint8_t(a | 0xC0); break;
        case 0x07: a = uint8_t(cc | 0xC0); break;
        case 0x08: x++; flag(Z, x == 0); break;
        case 0x09: x--; flag(Z, x == 0); break;
        case 0x0A: flag(V, false); break;
        case 0x0B: flag(V, true); break;
        case 0x0C: flag(C, false); break;
        case 0x0D: flag(C, true); break;
        case 0x0E: flag(I, false); break;
        case 0x0F: flag(I, true); break;
        case 0x10: a = sub8(a, b, 0); break;
        case 0x11: sub8(a, b, 0); break;
        case 0x16: b = a; nz8(b); flag(V, false); break;
        case 0x17: a = b; nz8(a); flag(V, false); break;
        case 0x18: w = d(); setD(x); x = w; break;                                                        // XGDX
        case 0x19: {                                                                                      // DAA
            int f = 0, lo = a & 15;
            if (lo > 9 || (cc & H)) f |= 6;
            if (a > 0x99 || (cc & C) || (a > 0x8F && lo > 9)) f |= 0x60;
            int s = a + f;
            a = uint8_t(s); nz8(a); flag(V, false); if (s > 255) flag(C, true);
            break;
        }
        case 0x1A: sleeping = true; break;                                                                // SLP
        case 0x1B: a = add8(a, b, 0); break;
        case 0x30: x = uint16_t(sp + 1); break;
        case 0x31: sp++; break;
        case 0x32: a = pull(); break;
        case 0x33: b = pull(); break;
        case 0x34: sp--; break;
        case 0x35: sp = uint16_t(x - 1); break;
        case 0x36: push(a); break;
        case 0x37: push(b); break;
        case 0x38: x = pull16(); break;
        case 0x39: pc = pull16(); break;
        case 0x3A: x = uint16_t(x + b); break;
        case 0x3B: cc = uint8_t(pull() | 0xC0); b = pull(); a = pull(); x = pull16(); pc = pull16(); break;
        case 0x3C: push16(x); break;
        case 0x3D: w = uint16_t(a * b); setD(w); flag(C, w & 0x80); break;
        case 0x3E: stackAll(); waiting = true; break;                                                     // WAI
        case 0x3F: stackAll(); cc |= I; pc = rd16(0xFFFA); break;                                         // SWI
        default: trap(); break;
    }
}

// An undefined instruction.
void Hd6303::trap() { pc--; stackAll(); cc |= I; pc = rd16(0xFFEE); }

void Hd6303::io_(StateIO& s) {
    s.v(pc); s.v(sp); s.v(x); s.v(a); s.v(b); s.v(cc); s.v(irq1); s.v(timerOut);
    s.deque(rx); s.arr(io); s.arr(ram); s.v(frc); s.v(ocr); s.v(icr); s.v(flagsSeen);
    s.v(pin); s.v(nmiPending); s.v(waiting); s.v(sleeping); s.v(rdr); s.v(rdrf); s.v(rdrfSeen); s.v(orfe); s.v(rxWait);
}
