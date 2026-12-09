// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// TI SN76489 / TMS9919 sound generator: three square-wave tones and a noise
// channel (15-bit shift register), each with a 2 dB-step attenuator.
#pragma once
#include <cstdint>
#include "state.h"

class Sn76489 {
public:
    void reset();
    void write(uint8_t v);
    // Runs `clocks` input clocks (the chip divides by 16 internally) and returns
    // the mixed output (-32768..32767 range, roughly).
    void run(int clocks);
    int output() const { return out; }
    void save(StateWriter& w) const;
    void load(StateReader& r);

private:
    uint16_t period[4] = {1, 1, 1, 1};
    uint8_t att[4] = {15, 15, 15, 15};
    int counter[4] = {};
    uint8_t phase[4] = {};
    uint16_t lfsr = 0x4000;
    uint8_t noiseCtl = 0;
    int latch = 0;
    int frac = 0;
    int out = 0;
    void tick();
};
