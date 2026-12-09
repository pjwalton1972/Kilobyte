// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "sid6581.h"
#include <cmath>
#include <cstring>

// Cycles per envelope step for each rate setting.
static const int RATE[16] = {9, 32, 63, 95, 149, 220, 267, 313, 392, 977, 1954, 3126, 3907, 11720, 19532, 31251};

void Sid6581::reset() {
    memset(regs, 0, sizeof regs);
    for (auto& x : v) x = Voice();
    low = band = 0;
}

void Sid6581::setClock(double clockHz, int sampleRate) {
    cyclesPerSample = clockHz / sampleRate;
}

void Sid6581::write(int reg, uint8_t val) {
    reg &= 0x1F;
    if (reg > 0x18) return;
    regs[reg] = val;
    int i = reg / 7;
    if (i < 3 && reg % 7 == 4) {                    // control register
        Voice& vc = v[i];
        bool g = val & 1;
        if (g && !vc.gate) { vc.state = 0; vc.rateCnt = 0; }
        else if (!g && vc.gate) { vc.state = 2; }
        vc.gate = g;
        if (val & 8) { vc.acc = 0; vc.lfsr = 0x7FFFF8; }   // test bit
    }
}

uint8_t Sid6581::read(int reg) {
    switch (reg & 0x1F) {
        case 0x19: case 0x1A: return 0xFF;           // paddles
        case 0x1B: return v[2].out >> 4;              // OSC3
        case 0x1C: return (uint8_t)v[2].env;          // ENV3
        default: return 0;
    }
}

uint16_t Sid6581::waveform(int i, uint32_t ringSrc) {
    const uint8_t* r = regs + i * 7;
    uint8_t ctrl = r[4];
    Voice& vc = v[i];
    uint16_t out = 0xFFF;
    bool any = false;
    if (ctrl & 0x10) {                               // triangle
        uint32_t msb = vc.acc & 0x800000;
        if (ctrl & 0x04) msb ^= ringSrc & 0x800000;  // ring modulation
        uint16_t t = ((msb ? ~vc.acc : vc.acc) >> 11) & 0xFFF;
        out &= t; any = true;
    }
    if (ctrl & 0x20) { out &= (vc.acc >> 12) & 0xFFF; any = true; }          // sawtooth
    if (ctrl & 0x40) {                                                         // pulse
        uint16_t pw = r[2] | ((r[3] & 0x0F) << 8);
        uint16_t p = ((ctrl & 0x08) || ((vc.acc >> 12) >= pw)) ? 0xFFF : 0;
        out &= p; any = true;
    }
    if (ctrl & 0x80) {                                                         // noise
        uint32_t l = vc.lfsr;
        uint16_t n = (((l >> 22) & 1) << 11) | (((l >> 20) & 1) << 10) | (((l >> 16) & 1) << 9) |
                     (((l >> 13) & 1) << 8) | (((l >> 11) & 1) << 7) | (((l >> 7) & 1) << 6) |
                     (((l >> 4) & 1) << 5) | (((l >> 2) & 1) << 4);
        out &= n; any = true;
    }
    return any ? out : 0;
}

void Sid6581::envelope(int i, double cycles) {
    Voice& vc = v[i];
    if (vc.state == 3) return;
    const uint8_t* r = regs + i * 7;
    int rate = vc.state == 0 ? (r[5] >> 4) : vc.state == 1 ? (r[5] & 0x0F) : (r[6] & 0x0F);
    int sustain = (r[6] >> 4) * 17;
    vc.rateCnt += cycles;
    int period = RATE[rate];
    while (vc.rateCnt >= period) {
        vc.rateCnt -= period;
        if (vc.state == 0) {
            if (++vc.env >= 255) { vc.env = 255; vc.state = 1; vc.expCnt = 0; }
            continue;
        }
        // Decay and release fall exponentially.
        int e = vc.env;
        int expPeriod = e >= 93 ? 1 : e >= 54 ? 2 : e >= 26 ? 4 : e >= 14 ? 8 : e >= 6 ? 16 : 30;
        if (++vc.expCnt < expPeriod) continue;
        vc.expCnt = 0;
        if (vc.state == 1) { if (vc.env > sustain) vc.env--; }
        else if (vc.env > 0) vc.env--;
        if (vc.state == 2 && vc.env == 0) { vc.state = 3; break; }
    }
}

float Sid6581::sample() {
    double cyc = cyclesPerSample;
    uint32_t oldAcc[3];
    for (int i = 0; i < 3; i++) oldAcc[i] = v[i].acc;
    // Advance the oscillators.
    for (int i = 0; i < 3; i++) {
        const uint8_t* r = regs + i * 7;
        if (r[4] & 0x08) continue;                   // test bit holds the oscillator
        uint32_t freq = r[0] | (r[1] << 8);
        uint32_t add = (uint32_t)(freq * cyc);
        uint32_t before = v[i].acc;
        v[i].acc = (before + add) & 0xFFFFFF;
        // Noise is clocked by bit 19 of the accumulator.
        // Rising edges of bit 19 between the old and new accumulator values.
        uint64_t after = uint64_t(before) + add;
        uint32_t clocks = uint32_t(((after + 0x80000) >> 20) - ((uint64_t(before) + 0x80000) >> 20));
        if (clocks > 32) clocks = 32;
        for (uint32_t k = 0; k < clocks; k++) {
            uint32_t l = v[i].lfsr;
            uint32_t bit = ((l >> 22) ^ (l >> 17)) & 1;
            v[i].lfsr = ((l << 1) | bit) & 0x7FFFFF;
        }
    }
    // Hard sync: a voice restarts when its source oscillator wraps.
    for (int i = 0; i < 3; i++) {
        int src = (i + 2) % 3;
        if ((regs[i * 7 + 4] & 0x02) && v[src].acc < oldAcc[src]) v[i].acc = 0;
    }
    float direct = 0, filtIn = 0;
    uint8_t route = regs[0x17];
    for (int i = 0; i < 3; i++) {
        envelope(i, cyc);
        uint16_t w = waveform(i, v[(i + 2) % 3].acc);
        v[i].out = w;
        float s = (float(w) - 2048.0f) * (v[i].env / 255.0f) / 2048.0f;
        if (route & (1 << i)) filtIn += s;
        else if (!(i == 2 && (regs[0x18] & 0x80))) direct += s;   // voice 3 off
    }
    // State-variable filter.
    int fc = (regs[0x15] & 7) | (regs[0x16] << 3);
    float cutoff = 30.0f + fc * 5.8f;                               // ~30 Hz .. 12 kHz
    float f = 2.0f * std::sin(3.14159265f * cutoff / 44100.0f);
    if (f > 0.99f) f = 0.99f;
    float res = (regs[0x17] >> 4) / 15.0f;
    float q = 1.4f - res * 1.1f;
    float high = filtIn - low - q * band;
    band += f * high;
    low += f * band;
    uint8_t mode = regs[0x18];
    float filtered = 0;
    if (mode & 0x10) filtered += low;
    if (mode & 0x20) filtered += band;
    if (mode & 0x40) filtered += high;
    float vol = (mode & 0x0F) / 15.0f;
    // The 6581's volume register also shifts a DC level: that's how
    // "digi" sample playback works, so keep a little of it.
    return (direct + filtered) * vol / 3.0f + vol * 0.25f;
}

void Sid6581::save(StateWriter& w) const {
    w.bytes(regs, 32);
    for (const Voice& x : v) {
        w.u32(x.acc); w.u32(x.lfsr); w.u8(x.env); w.u8(x.state); w.u8(x.gate);
    }
}

void Sid6581::load(StateReader& r) {
    r.bytes(regs, 32);
    for (Voice& x : v) {
        x.acc = r.u32(); x.lfsr = r.u32(); x.env = r.u8(); x.state = r.u8(); x.gate = r.u8();
        x.rateCnt = 0; x.expCnt = 0;
    }
}
