// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Checks AY pitch: channel A at period 254 should give 1773400/(16*254) = 436.4 Hz.
#include "../app/src/main/cpp/core/ay8912.h"
#include <cstdio>
#include <cmath>
int main() {
    AY8912 ay; ay.reset(); ay.setClock(1773450, 44100);
    ay.writeReg(0, 254); ay.writeReg(1, 0); ay.writeReg(7, 0x3E); ay.writeReg(8, 15);
    int crossings = 0; float prev = 0; const int N = 44100;
    float mean = 0; static float buf[44100];
    for (int i = 0; i < N; i++) { buf[i] = ay.sample(); mean += buf[i]; }
    mean /= N;
    for (int i = 0; i < N; i++) { float x = buf[i] - mean; if (prev <= 0 && x > 0) crossings++; prev = x; }
    printf("tone: %d Hz (expect ~436)\n", crossings);
    // envelope: shape 8 (repeating saw down), period 100 -> 1773450/(256*100) = 69.3 Hz
    ay.reset(); ay.writeReg(7, 0x3F); ay.writeReg(8, 0x10); ay.writeReg(11, 100); ay.writeReg(12, 0); ay.writeReg(13, 8);
    mean = 0; for (int i = 0; i < N; i++) { buf[i] = ay.sample(); mean += buf[i]; } mean /= N;
    crossings = 0; prev = 0;
    for (int i = 0; i < N; i++) { float x = buf[i] - mean; if (prev <= 0 && x > 0) crossings++; prev = x; }
    printf("envelope: %d Hz (expect ~69)\n", crossings);
}
