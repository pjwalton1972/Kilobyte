// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "sn76489.h"

namespace {
// 2 dB steps, full scale shared by the four channels
const int VOL[16] = {8000, 6355, 5048, 4009, 3185, 2530, 2009, 1596, 1268, 1007, 800, 635, 505, 401, 318, 0};
}

void Sn76489::reset() {
    for (int i = 0; i < 4; i++) { period[i] = 1; att[i] = 15; counter[i] = 0; phase[i] = 0; }
    lfsr = 0x4000; noiseCtl = 0; latch = 0; frac = 0; out = 0;
}

void Sn76489::write(uint8_t v) {
    if (v & 0x80) {
        latch = (v >> 4) & 7;
        int ch = latch >> 1;
        if (latch & 1) att[ch] = v & 15;
        else if (ch == 3) { noiseCtl = v & 7; lfsr = 0x4000; }
        else period[ch] = uint16_t((period[ch] & 0x3F0) | (v & 15));
    } else {
        int ch = latch >> 1;
        if (latch & 1) att[ch] = v & 15;
        else if (ch < 3) period[ch] = uint16_t((period[ch] & 0x00F) | ((v & 0x3F) << 4));
        else { noiseCtl = v & 7; lfsr = 0x4000; }
    }
}

// One tick of the divided clock (input / 16).
void Sn76489::tick() {
    for (int i = 0; i < 3; i++) {
        if (--counter[i] <= 0) {
            counter[i] = period[i] ? period[i] : 0x400;
            phase[i] ^= 1;
        }
    }
    if (--counter[3] <= 0) {
        int n = noiseCtl & 3;
        counter[3] = n == 0 ? 0x10 : n == 1 ? 0x20 : n == 2 ? 0x40 : (period[2] ? period[2] : 0x400);
        phase[3] ^= 1;
        if (phase[3]) {                                     // the register shifts at half the rate
            int fb = (noiseCtl & 4) ? ((lfsr ^ (lfsr >> 1)) & 1) : (lfsr & 1);
            lfsr = uint16_t((lfsr >> 1) | (fb << 14));
        }
    }
}

void Sn76489::run(int clocks) {
    frac += clocks;
    while (frac >= 16) { frac -= 16; tick(); }
    int s = 0;
    for (int i = 0; i < 3; i++) {
        // very high tones (period 0/1) sit at a constant level
        int v = VOL[att[i]];
        s += period[i] <= 1 ? v : (phase[i] ? v : -v);
    }
    s += (lfsr & 1) ? VOL[att[3]] : -VOL[att[3]];
    out = s;
}

void Sn76489::save(StateWriter& w) const {
    for (int i = 0; i < 4; i++) { w.u16(period[i]); w.u8(att[i]); w.u32(uint32_t(counter[i])); w.u8(phase[i]); }
    w.u16(lfsr); w.u8(noiseCtl); w.u8(uint8_t(latch));
}

void Sn76489::load(StateReader& r) {
    for (int i = 0; i < 4; i++) { period[i] = r.u16(); att[i] = r.u8(); counter[i] = int(r.u32()); phase[i] = r.u8(); }
    lfsr = r.u16(); noiseCtl = r.u8(); latch = r.u8();
}
