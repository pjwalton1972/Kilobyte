// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// MOS 6581 SID sound chip: three oscillators (triangle, sawtooth, pulse,
// noise, ring modulation, sync), ADSR envelopes, multimode filter.
#pragma once
#include <cstdint>
#include "state.h"

class Sid6581 {
public:
    void reset();
    void setClock(double clockHz, int sampleRate);
    void write(int reg, uint8_t v);
    uint8_t read(int reg);
    float sample();                  // one output sample, roughly -1..1

    void save(StateWriter& w) const;
    void load(StateReader& r);

    uint8_t regs[32] = {0};

private:
    struct Voice {
        uint32_t acc = 0;            // 24-bit phase accumulator
        uint32_t lfsr = 0x7FFFF8;    // 23-bit noise shift register
        int env = 0;                 // 0..255
        int state = 3;               // 0 attack, 1 decay/sustain, 2 release, 3 idle
        double rateCnt = 0;
        int expCnt = 0;
        bool gate = false;
        uint16_t out = 0;            // last 12-bit waveform output
    };
    Voice v[3];
    double cyclesPerSample = 22.34;
    float low = 0, band = 0;

    uint16_t waveform(int i, uint32_t ringSrc);
    void envelope(int i, double cycles);
};
