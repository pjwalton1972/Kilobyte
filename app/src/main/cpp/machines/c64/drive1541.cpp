// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "drive1541.h"
#include <cstring>

Drive1541::Drive1541(const uint8_t* r) : cpu(this) {
    memcpy(rom, r, sizeof rom);
    tracks.assign(85, std::vector<uint8_t>());
    reset();
}

bool Drive1541::hasDisk() const {
    for (auto& t : tracks) if (!t.empty()) return true;
    return false;
}

void Drive1541::reset() {
    memset(ram, 0, sizeof ram);
    via1.reset();
    via2.reset();
    motor = led = false;
    phase = 0;
    bitAcc = 0;
    readShift = 0;
    bitCounter = 0;
    sync = false;
    cpu.reset();
}

// ---------------------------------------------------------------- bus

void Drive1541::updateVia1Inputs() {
    // Port B: PB0 DATA in, PB2 CLK in, PB7 ATN in (all inverted: 1 = line low),
    // PB5/PB6 device number jumpers (00 = device 8).
    bool atn = c64 && c64->atn;
    bool clk = (c64 && c64->clk) || pullsClk();
    bool data = (c64 && c64->data) || pullsData();
    via1.inB = (data ? 0x01 : 0) | (clk ? 0x04 : 0) | (atn ? 0x80 : 0) | 0x1A;
    via1.inB &= ~0x60;
}

void Drive1541::atnChanged() {
    via1.setCA1(c64 && c64->atn);
    updateVia1Inputs();
    cpu.irqLine = via1.irq() || via2.irq();
}

void Drive1541::updateVia2Inputs() {
    // PB7 SYNC (0 = sync found), PB4 write protect (1 = writable).
    via2.inB = (sync ? 0x00 : 0x80) | 0x10 | 0x6F;
}

uint8_t Drive1541::read(uint16_t a) {
    if (a < 0x1800) return ram[a & 0x7FF];
    if (a < 0x1C00) { updateVia1Inputs(); return via1.read(a & 15); }
    if (a < 0x2000) { updateVia2Inputs(); return via2.read(a & 15); }
    if (a >= 0x8000) return rom[a & 0x3FFF];
    return a >> 8;                            // open bus
}

void Drive1541::write(uint16_t a, uint8_t v) {
    if (a < 0x1800) { ram[a & 0x7FF] = v; return; }
    if (a < 0x1C00) { via1.write(a & 15, v); return; }
    if (a < 0x2000) {
        via2.write(a & 15, v);
        if ((a & 15) == 0 || (a & 15) == 2) via2PortBWritten();
    }
}

void Drive1541::via2PortBWritten() {
    uint8_t pb = via2.orb | ~via2.ddrb;
    bool m = pb & 0x04;
    if (m != motor) motor = m;
    led = pb & 0x08;
    int ph = pb & 3;
    if (ph != phase) {
        int old = halftrack;
        if (ph == ((phase + 1) & 3) && halftrack < 84) halftrack++;
        else if (ph == ((phase - 1) & 3) && halftrack > 2) halftrack--;
        phase = ph;
        if (old != halftrack) {
            // Keep the same angular position on the new track.
            size_t oldBits = tracks[old].size() * 8, newBits = tracks[halftrack].size() * 8;
            bitPos = (oldBits && newBits) ? size_t(double(bitPos) * newBits / oldBits) % newBits : 0;
        }
    }
}

// ---------------------------------------------------------------- disk

void Drive1541::byteReady() {
    if (via2.ca2High()) cpu.setOverflow();   // SOE: byte ready sets V
    via2.flagCA1();
}

void Drive1541::nextBit() {
    std::vector<uint8_t>& tr = tracks[halftrack];
    size_t bits = tr.size() * 8;
    if (via2.cb2High()) {                    // read mode
        int bit = (tr[bitPos >> 3] >> (7 - (bitPos & 7))) & 1;
        bitPos = (bitPos + 1) % bits;
        // Weak bits: with no flux reversal for more than a couple of bit
        // cells the read amplifier turns up the gain and picks up noise, so
        // unformatted areas and "weak" sectors read differently every time
        // (copy protections check for this).
        if (bit) zeroRun = 0;
        else if (++zeroRun > 2) {
            noise ^= noise << 13; noise ^= noise >> 17; noise ^= noise << 5;
            bit = (noise >> 7) & 1;
        }
        readShift = ((readShift << 1) | bit) & 0x3FF;
        if (readShift == 0x3FF) { sync = true; bitCounter = 0; return; }
        sync = false;
        if (++bitCounter == 8) {
            bitCounter = 0;
            via2.inA = readShift & 0xFF;
            byteReady();
        }
    } else {                                 // write mode
        if (bitCounter == 0) writeShift = via2.ora | ~via2.ddra;
        int bit = (writeShift >> 7) & 1;
        writeShift <<= 1;
        uint8_t mask = 0x80 >> (bitPos & 7);
        if (bit) tr[bitPos >> 3] |= mask; else tr[bitPos >> 3] &= ~mask;
        bitPos = (bitPos + 1) % bits;
        modified = true;
        sync = false;
        readShift = 0;
        if (++bitCounter == 8) { bitCounter = 0; byteReady(); }
    }
}

void Drive1541::mechanics(int cycles) {
    if (!motor) return;
    std::vector<uint8_t>& tr = tracks[halftrack];
    if (tr.empty()) { sync = false; return; }   // no data: just noise, never a sync
    // One revolution (300 rpm) is 200,000 cycles at 1 MHz.
    double cyclesPerBit = 200000.0 / (tr.size() * 8.0);
    bitAcc += cycles;
    while (bitAcc >= cyclesPerBit) {
        bitAcc -= cyclesPerBit;
        nextBit();
    }
}

int Drive1541::step() {
    int c = cpu.step();
    via1.tick(c);
    via2.tick(c);
    mechanics(c);
    cpu.irqLine = via1.irq() || via2.irq();
    return c;
}

// ---------------------------------------------------------------- state

void Drive1541::save(StateWriter& w) const {
    w.u8(cpu.A); w.u8(cpu.X); w.u8(cpu.Y); w.u8(cpu.S); w.u8(cpu.P); w.u16(cpu.PC);
    w.u8(cpu.irqLine); w.u8(cpu.nmiPending);
    w.bytes(ram, sizeof ram);
    via1.save(w); via2.save(w);
    w.u8(halftrack); w.u8(phase); w.u8(motor); w.u8(led);
    w.u32((uint32_t)bitPos); w.u16(readShift); w.u8(writeShift); w.u8(bitCounter); w.u8(sync);
}

void Drive1541::load(StateReader& r) {
    cpu.A = r.u8(); cpu.X = r.u8(); cpu.Y = r.u8(); cpu.S = r.u8(); cpu.P = r.u8(); cpu.PC = r.u16();
    cpu.irqLine = r.u8(); cpu.nmiPending = r.u8();
    r.bytes(ram, sizeof ram);
    via1.load(r); via2.load(r);
    halftrack = r.u8(); phase = r.u8(); motor = r.u8(); led = r.u8();
    bitPos = r.u32(); readShift = r.u16(); writeShift = r.u8(); bitCounter = r.u8(); sync = r.u8();
    if (halftrack < 2 || halftrack > 84) halftrack = 36;
    size_t bits = tracks[halftrack].size() * 8;
    if (bits) bitPos %= bits; else bitPos = 0;
}
