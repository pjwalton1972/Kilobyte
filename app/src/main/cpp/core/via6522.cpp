// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "via6522.h"

void Via6522::reset() {
    ora = orb = ddra = ddrb = pcr = acr = ifr = ier = sr = 0;
    t1 = t2 = 0xFFFF;
    t1latch = 0xFFFF;
    t2latchLo = 0xFF;
    t1armed = t2armed = false;
    ca2Out = cb2Out = true;
}

uint8_t Via6522::read(int reg) {
    switch (reg & 15) {
        case 0: ifr &= ((pcr & 0xA0) == 0x20) ? ~0x10 : ~0x18; return (orb & ddrb) | (inB & ~ddrb);
        case 1: ifr &= ((pcr & 0x0A) == 0x02) ? ~0x02 : ~0x03; portAHandshake(); return (ora & ddra) | (inA & ~ddra);
        case 2: return ddrb;
        case 3: return ddra;
        case 4: ifr &= ~0x40; return t1Count() & 0xFF;
        case 5: return (t1Count() >> 8) & 0xFF;
        case 6: return t1latch & 0xFF;
        case 7: return t1latch >> 8;
        case 8: ifr &= ~0x20; return t2 & 0xFF;
        case 9: return (t2 >> 8) & 0xFF;
        case 10: ifr &= ~0x04; srCount = 0; return sr;
        case 11: return acr;
        case 12: return pcr;
        case 13: return ifr | (irq() ? 0x80 : 0);
        case 14: return ier | 0x80;
        default: return (ora & ddra) | (inA & ~ddra);       // no handshake
    }
}

void Via6522::write(int reg, uint8_t v) {
    switch (reg & 15) {
        case 0: {
            orb = v; ifr &= ((pcr & 0xA0) == 0x20) ? ~0x10 : ~0x18;
            int m = (pcr >> 5) & 7;
            if (m == 4 || m == 5) cb2Out = false;
            break;
        }
        case 1: ora = v; ifr &= ((pcr & 0x0A) == 0x02) ? ~0x02 : ~0x03; portAHandshake(); break;
        case 2: ddrb = v; break;
        case 3: ddra = v; break;
        case 4: case 6: t1latch = (t1latch & 0xFF00) | v; break;
        case 5:
            t1latch = (t1latch & 0x00FF) | (v << 8);
            t1 = t1latch + 1;             // (loaded in the next cycle, which counts nothing)
            ifr &= ~0x40;
            t1armed = true;
            break;
        case 7: t1latch = (t1latch & 0x00FF) | (v << 8); ifr &= ~0x40; break;
        case 8: t2latchLo = v; break;
        case 9: t2 = ((v << 8) | t2latchLo) + (acr & 0x20 ? 0 : 1); ifr &= ~0x20; t2armed = true; break;
        case 10: sr = v; ifr &= ~0x04; srCount = 0; break;
        case 11: acr = v; break;
        case 12: pcr = v; break;
        case 13: ifr &= ~(v & 0x7F); break;
        case 14: if (v & 0x80) ier |= v & 0x7F; else ier &= ~(v & 0x7F); break;
        default: ora = v; break;
    }
}

void Via6522::tick(int n) {
    if (((pcr >> 1) & 7) == 5) ca2Out = true;               // pulses last a cycle
    if (((pcr >> 5) & 7) == 5) cb2Out = true;
    t1 -= n;
    while (t1 < 0) {
        if (t1armed) {
            ifr |= 0x40;
            if (!(acr & 0x40)) t1armed = false;       // one-shot
        }
        t1 += t1latch + 2;                            // from the latch in either mode: 0, FFFF, then the count
    }
    if (!(acr & 0x20)) {
        t2 -= n;
        while (t2 < 0) {
            if (t2armed) { ifr |= 0x20; t2armed = false; }
            t2 += 0x10000;
        }
    }
}

void Via6522::setCA1(bool level) {
    if (level != ca1) {
        bool positive = pcr & 1;
        if ((positive && level) || (!positive && !level)) {
            ifr |= 0x02;
            if (((pcr >> 1) & 7) == 4) ca2Out = true;         // the handshake answered
        }
        ca1 = level;
    }
}

// CA2/CB2 as inputs: PCR control 0xx, bit 1 (of the 3) chooses the positive edge.
void Via6522::setCA2(bool level) {
    if (level != ca2) {
        if (!(pcr & 0x08)) {
            bool positive = pcr & 0x04;
            if (positive == level) ifr |= 0x01;
        }
        ca2 = level;
    }
}

void Via6522::setCB1(bool level) {
    // Shift register, shift in under external CB1 clock: a bit from CB2 on each rising edge.
    if (level && !cb1 && (acr & 0x1C) == 0x0C) {
        sr = uint8_t((sr << 1) | (cb2 ? 1 : 0));
        if (++srCount == 8) { srCount = 0; ifr |= 0x04; }
    }
    if (level != cb1) {
        bool positive = pcr & 0x10;
        if (positive == level) {
            ifr |= 0x10;
            if (((pcr >> 5) & 7) == 4) cb2Out = true;
        }
        cb1 = level;
    }
}

void Via6522::setCB2(bool level) {
    if (level != cb2) {
        if (!(pcr & 0x80)) {
            bool positive = pcr & 0x40;
            if (positive == level) ifr |= 0x08;
        }
        cb2 = level;
    }
}

void Via6522::save(StateWriter& w) const {
    w.u8(ora); w.u8(orb); w.u8(ddra); w.u8(ddrb); w.u8(pcr); w.u8(acr); w.u8(ifr); w.u8(ier); w.u8(sr);
    w.u32((uint32_t)t1); w.u32((uint32_t)t2); w.u16(t1latch); w.u8(t2latchLo);
    w.u8(t1armed); w.u8(t2armed); w.u8(ca1);
    w.u8(inA); w.u8(inB);
}

void Via6522::load(StateReader& r) {
    ora = r.u8(); orb = r.u8(); ddra = r.u8(); ddrb = r.u8(); pcr = r.u8(); acr = r.u8(); ifr = r.u8(); ier = r.u8(); sr = r.u8();
    t1 = (int32_t)r.u32(); t2 = (int32_t)r.u32(); t1latch = r.u16(); t2latchLo = r.u8();
    t1armed = r.u8(); t2armed = r.u8(); ca1 = r.u8();
    inA = r.u8(); inB = r.u8();
}
