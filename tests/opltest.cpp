// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "opl3.h"
#include <cstdio>
#include <cmath>
int main() {
    Opl3 o;
    // A simple FM instrument on channel 0: modulator slot 0, carrier slot 3, 440 Hz.
    o.write(0, 0x01, 0x20);
    o.write(0, 0x20, 0x01); o.write(0, 0x40, 0x3F); o.write(0, 0x60, 0xF0); o.write(0, 0x80, 0x77);
    o.write(0, 0x23, 0x01); o.write(0, 0x43, 0x00); o.write(0, 0x63, 0xF0); o.write(0, 0x83, 0x77);
    o.write(0, 0xC0, 0x30 | 0x00);
    int fnum = int(440.0 * (1 << 20) / 49716.0 / (1 << 4));   // block 4
    o.write(0, 0xA0, fnum & 0xFF); o.write(0, 0xB0, 0x20 | (4 << 2) | (fnum >> 8));
    double sum = 0; int zc = 0; int32_t prev = 0; int peak = 0;
    FILE* w = fopen("/tmp/p486/opl.raw", "wb");
    for (int i = 0; i < 44100; i++) {
        int32_t l = 0, r = 0; o.sample(l, r);
        sum += double(l) * l; if ((l >= 0) != (prev >= 0)) zc++; prev = l; if (std::abs(l) > peak) peak = std::abs(l);
        int16_t s = int16_t(l); fwrite(&s, 2, 1, w);
    }
    fclose(w);
    printf("rms %.0f peak %d freq ~%.1f Hz (fnum %d)\n", std::sqrt(sum / 44100), peak, zc / 2.0, fnum);
    // Key off and check it decays
    o.write(0, 0xB0, (4 << 2) | (fnum >> 8));
    double s2 = 0; for (int i = 0; i < 44100; i++) { int32_t l = 0, r = 0; o.sample(l, r); if (i > 30000) s2 += double(l) * l; }
    printf("after release rms %.0f\n", std::sqrt(s2 / 14100));
}
