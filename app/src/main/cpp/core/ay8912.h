// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// General Instrument AY-3-8912 / AY-3-8910 sound chip (also close enough to
// the Yamaha YM2149 for the Atari ST later). Used by the Spectrum 128K and,
// in future, the Amstrad CPC and MSX.
#pragma once
#include <cstdint>

class AY8912 {
public:
    void reset();
    // clockHz: the chip's input clock (1.7734 MHz on the Spectrum 128K).
    void setClock(double clockHz, int sampleRate);

    void select(uint8_t reg) { sel = reg & 0x0F; }
    uint8_t selected() const { return sel; }
    uint8_t read() const { return regs[sel]; }
    void write(uint8_t v) { writeReg(sel, v); }
    void writeReg(int reg, uint8_t v);

    // Generate one output sample (mono mix of A, B and C, range 0..1).
    float sample();

    uint8_t regs[16] = {0};

private:
    uint8_t sel = 0;
    int toneCnt[3] = {0, 0, 0};
    bool toneOut[3] = {false, false, false};
    int noiseCnt = 0;
    uint32_t rng = 1;
    bool noiseOut = false;
    int envCnt = 0;
    int envStep = 0;
    bool envAttack = false;
    bool envHold = false;
    int envHoldVol = 0;
    double ticksPerSample = 0, tickAcc = 0;
    float last = 0;

    void tick();
    int envVolume() const;
    float level() const;
};
