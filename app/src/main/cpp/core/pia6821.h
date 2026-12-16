// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Motorola 6821 PIA: two 8-bit ports with data direction registers, and the
// CA1/CB1 interrupt inputs (the control lines CA2/CB2 as outputs only).
#pragma once
#include <cstdint>

struct Pia6821 {
    uint8_t ora = 0, ddra = 0, cra = 0, orb = 0, ddrb = 0, crb = 0;
    uint8_t inA = 0xFF, inB = 0xFF;
    bool ca1 = true, cb1 = true;

    uint8_t read(int r) {
        switch (r & 3) {
            case 0:
                if (!(cra & 0x04)) return ddra;
                cra &= 0x3F;                                    // reading the data clears the flags
                return uint8_t((ora & ddra) | (inA & ~ddra));
            case 1: return cra;
            case 2:
                if (!(crb & 0x04)) return ddrb;
                crb &= 0x3F;
                return uint8_t((orb & ddrb) | (inB & ~ddrb));
            default: return crb;
        }
    }
    void write(int r, uint8_t v) {
        switch (r & 3) {
            case 0: if (cra & 0x04) ora = v; else ddra = v; break;
            case 1: cra = uint8_t((cra & 0xC0) | (v & 0x3F)); break;
            case 2: if (crb & 0x04) orb = v; else ddrb = v; break;
            default: crb = uint8_t((crb & 0xC0) | (v & 0x3F)); break;
        }
    }
    void setCA1(bool level) {
        if (level != ca1 && level == bool(cra & 0x02)) cra |= 0x80;   // active edge per CRA bit 1
        ca1 = level;
    }
    void setCB1(bool level) {
        if (level != cb1 && level == bool(crb & 0x02)) crb |= 0x80;
        cb1 = level;
    }
    bool irqA() const { return (cra & 0x80) && (cra & 0x01); }
    bool irqB() const { return (crb & 0x80) && (crb & 0x01); }
    bool irq() const { return irqA() || irqB(); }
    bool ca2() const { return (cra & 0x30) == 0x30 ? (cra & 0x08) != 0 : true; }
    bool cb2() const { return (crb & 0x30) == 0x30 ? (crb & 0x08) != 0 : true; }
    uint8_t outA() const { return uint8_t((ora & ddra) | ~ddra); }
    uint8_t outB() const { return uint8_t((orb & ddrb) | ~ddrb); }
};
