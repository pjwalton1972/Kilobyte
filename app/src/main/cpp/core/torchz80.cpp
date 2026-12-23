// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "torchz80.h"
#include <cstring>

// ---------------------------------------------------------------- 8255

uint8_t Ppi8255::portC() const {
    const uint8_t outs = uint8_t(((ctrl & 0x01) ? 0 : 0x0F) | ((ctrl & 0x08) ? 0 : 0xF0));
    uint8_t v = uint8_t((c & outs) | (inC & ~outs));
    if (modeA1()) {
        v &= ~0xC8;
        if (!(ctrl & 0x10)) v |= (obfA ? 0x80 : 0) | (inteA ? 0x40 : 0);     // output: OBF, INTE (ACK's bit)
        else { v &= ~0x30; v |= (ibfA ? 0x20 : 0) | (inteA ? 0x10 : 0) | (pc6 ? 0x40 : 0) | (c & 0x80); }
        if (intrA) v |= 0x08;
    }
    if (modeB1()) {
        v &= ~0x07;
        v |= (inteB ? 0x04 : 0) | (intrB ? 0x01 : 0);
        v |= (ctrl & 0x02) ? (ibfB ? 0x02 : 0) : (obfB ? 0x02 : 0);
    }
    return v;
}

uint8_t Ppi8255::read(int reg) {
    switch (reg & 3) {
        case 0:
            if (!(ctrl & 0x10)) return a;
            if (modeA1()) { ibfA = false; intrA = false; return latchA; }
            return inA;
        case 1:
            if (!(ctrl & 0x02)) return b;
            if (modeB1()) { ibfB = false; intrB = false; return latchB; }
            return inB;
        case 2: return portC();
        default: return 0xFF;
    }
}

void Ppi8255::write(int reg, uint8_t v) {
    switch (reg & 3) {
        case 0: a = v; if (modeA1() && !(ctrl & 0x10)) { obfA = false; intrA = false; } break;
        case 1: b = v; if (modeB1() && !(ctrl & 0x02)) { obfB = false; intrB = false; } break;
        case 2: c = v; break;
        case 3:
            if (v & 0x80) {                                   // mode set: outputs cleared
                ctrl = v; a = b = c = 0;
                obfA = obfB = true; ibfA = ibfB = false;
                inteA = inteB = intrA = intrB = false;
            } else {                                          // bit set/reset (INTE in mode 1)
                int bit = (v >> 1) & 7; bool on = v & 1;
                if (modeA1() && ((!(ctrl & 0x10) && bit == 6) || ((ctrl & 0x10) && bit == 4))) inteA = on;
                else if (modeB1() && bit == 2) inteB = on;
                else if (on) c |= uint8_t(1 << bit); else c &= uint8_t(~(1 << bit));
            }
            break;
    }
}

void Ppi8255::setPC2(bool level) {
    if (level == pc2) return;
    pc2 = level;
    if (level) inC |= 0x04; else inC &= ~0x04;
    if (!modeB1()) return;
    if (ctrl & 0x02) {                                        // input: STB latches the data
        if (!level) { latchB = inB; ibfB = true; } else if (inteB) intrB = true;
    } else {                                                  // output: ACK empties the buffer
        if (!level) obfB = true; else if (inteB) intrB = true;
    }
}

void Ppi8255::setPC6(bool level) {
    if (level == pc6) return;
    pc6 = level;
    if (level) inC |= 0x40; else inC &= ~0x40;
    if (!modeA1() || (ctrl & 0x10)) return;
    if (!level) obfA = true; else if (inteA) intrA = true;
}

void Ppi8255::setPC4(bool level) {
    if (level == pc4) return;
    pc4 = level;
    if (level) inC |= 0x10; else inC &= ~0x10;
    if (!modeA1() || !(ctrl & 0x10)) return;
    if (!level) { latchA = inA; ibfA = true; } else if (inteA) intrA = true;
}

void Ppi8255::save(StateWriter& w) const {
    w.u8(ctrl); w.u8(a); w.u8(b); w.u8(c); w.u8(latchA); w.u8(latchB);
    w.u8(obfA); w.u8(ibfA); w.u8(obfB); w.u8(ibfB); w.u8(inteA); w.u8(inteB); w.u8(intrA); w.u8(intrB);
    w.u8(pc2); w.u8(pc4); w.u8(pc6); w.u8(inA); w.u8(inB); w.u8(inC);
}

void Ppi8255::load(StateReader& r) {
    ctrl = r.u8(); a = r.u8(); b = r.u8(); c = r.u8(); latchA = r.u8(); latchB = r.u8();
    obfA = r.u8(); ibfA = r.u8(); obfB = r.u8(); ibfB = r.u8(); inteA = r.u8(); inteB = r.u8(); intrA = r.u8(); intrB = r.u8();
    pc2 = r.u8(); pc4 = r.u8(); pc6 = r.u8(); inA = r.u8(); inB = r.u8(); inC = r.u8();
}

// ---------------------------------------------------------------- the board

void TorchZ80::reset() {
    memset(ram, 0xFF, sizeof ram);
    via.reset();
    ppi.reset();
    z80.reset();
    romOn = true;
    budget = 0;
    spin.forget();
    sync();
}

void TorchZ80::sync() {
    ppi.inB = uint8_t(via.outB() | ~via.ddrb);
    via.inA = ppi.outA();
    ppi.setPC2(via.cb2High());
    ppi.setPC6(via.ca2High());
    const uint8_t pc = ppi.portC();
    via.setCA1(pc & 0x80);
    via.setCB1(pc & 0x02);
    uint32_t now = uint32_t(pc) | uint32_t(ppi.inB) << 8;
    if (now != lines) { lines = now; spin.changes++; }
}

uint8_t TorchZ80::hostRead(int offset) {
    if (offset & 0x10) return 0xFF;
    spin.forget();
    uint8_t v = via.read(offset & 15);
    sync();
    return v;
}

void TorchZ80::hostWrite(int offset, uint8_t v) {
    spin.forget();
    if (offset & 0x10) { z80.reset(); romOn = true; }       // the reset latch
    via.write(offset & 15, v);
    sync();
}

uint8_t TorchZ80::in(uint16_t port) {
    if (port & 0xF8) return 0xFF;
    if (romOn != !(port & 4)) { romOn = !romOn; spin.changes++; }
    if ((port & 3) == 2) spin.asked = true; else spin.changes++;
    uint8_t v = ppi.read(port & 3);
    sync();
    return v;
}

void TorchZ80::out(uint16_t port, uint8_t v) {
    if (port & 0xF8) return;
    spin.changes++;
    ppi.write(port & 3, v);
    sync();
}

int TorchZ80::registers(uint8_t* p) const {
    uint8_t* q = p;
    auto put = [&](const auto& v) { memcpy(q, &v, sizeof v); q += sizeof v; };
    const Z80& z = z80;
    put(uint32_t(z.PC));                                // (R counts instructions: see run)
    put(z.A); put(z.F); put(z.BC); put(z.DE); put(z.HL); put(z.A_); put(z.F_); put(z.BC_); put(z.DE_); put(z.HL_);
    put(z.IX); put(z.IY); put(z.SP); put(z.WZ); put(z.I); put(z.iff1); put(z.iff2); put(z.halted); put(z.im); put(z.eiDelay);
    return int(q - p);
}

void TorchZ80::run(int hostCycles) {
    if (!hasRom()) return;
    budget += hostCycles * 2;                                 // 4 MHz against 2 MHz
    auto passTime = [this] {
        int n = spin.rounds(budget);
        budget -= n * spin.period;
        z80.R = uint8_t((z80.R & 0x80) | ((z80.R + n * spin.counted) & 0x7F));
    };
    if (spin.on) { if (spinning()) passTime(); else spin.forget(); }
    while (budget > 0) {
        int c = z80.step();
        budget -= c;
        if (spin.after(c, spin.changes, z80.R, [this](uint8_t* p) { return registers(p); })) passTime();
    }
    via.tick(hostCycles);
    sync();
}

void TorchZ80::save(StateWriter& w) const {
    const Z80& z = z80;
    w.u8(z.A); w.u8(z.F); w.u16(z.BC); w.u16(z.DE); w.u16(z.HL);
    w.u8(z.A_); w.u8(z.F_); w.u16(z.BC_); w.u16(z.DE_); w.u16(z.HL_);
    w.u16(z.IX); w.u16(z.IY); w.u16(z.SP); w.u16(z.PC); w.u16(z.WZ);
    w.u8(z.I); w.u8(z.R); w.u8(z.iff1); w.u8(z.iff2); w.u8(z.halted); w.u8(z.im); w.u8(z.eiDelay);
    via.save(w); ppi.save(w);
    w.bytes(ram, sizeof ram);
    w.u8(romOn); w.u32(uint32_t(budget));
}

void TorchZ80::load(StateReader& r) {
    Z80& z = z80;
    z.A = r.u8(); z.F = r.u8(); z.BC = r.u16(); z.DE = r.u16(); z.HL = r.u16();
    z.A_ = r.u8(); z.F_ = r.u8(); z.BC_ = r.u16(); z.DE_ = r.u16(); z.HL_ = r.u16();
    z.IX = r.u16(); z.IY = r.u16(); z.SP = r.u16(); z.PC = r.u16(); z.WZ = r.u16();
    z.I = r.u8(); z.R = r.u8(); z.iff1 = r.u8(); z.iff2 = r.u8(); z.halted = r.u8(); z.im = r.u8(); z.eiDelay = r.u8();
    via.load(r); ppi.load(r);
    r.bytes(ram, sizeof ram);
    romOn = r.u8(); budget = int32_t(r.u32());
    spin.forget();
}
