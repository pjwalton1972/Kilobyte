// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "ay8912.h"
#include <cstring>

// Measured AY output levels for volumes 0..15 (logarithmic, normalised).
static const float VOLUME[16] = {
    0.0000f, 0.0137f, 0.0205f, 0.0291f, 0.0423f, 0.0618f, 0.0847f, 0.1369f,
    0.1691f, 0.2647f, 0.3527f, 0.4499f, 0.5704f, 0.6873f, 0.8482f, 1.0000f,
};

void AY8912::reset() {
    memset(regs, 0, sizeof regs);
    regs[7] = 0xFF;   // everything off
    sel = 0;
    for (int i = 0; i < 3; i++) { toneCnt[i] = 0; toneOut[i] = false; }
    noiseCnt = 0; rng = 1; noiseOut = false;
    envCnt = 0; envStep = 0; envAttack = false; envHold = false; envHoldVol = 0;
    tickAcc = 0; last = 0;
}

void AY8912::setClock(double clockHz, int sampleRate) {
    // Tone, noise and envelope counters all advance at clock / 16.
    ticksPerSample = clockHz / 16.0 / sampleRate;
}

void AY8912::writeReg(int reg, uint8_t v) {
    static const uint8_t mask[16] = {0xFF, 0x0F, 0xFF, 0x0F, 0xFF, 0x0F, 0x1F, 0xFF,
                                     0x1F, 0x1F, 0x1F, 0xFF, 0xFF, 0x0F, 0xFF, 0xFF};
    reg &= 0x0F;
    regs[reg] = v & mask[reg];
    if (reg == 13) {              // writing the shape restarts the envelope
        envAttack = (v & 4) != 0;
        envStep = 0;
        envCnt = 0;
        envHold = false;
    }
}

int AY8912::envVolume() const {
    if (envHold) return envHoldVol;
    return envAttack ? envStep : 15 - envStep;
}

void AY8912::tick() {
    for (int ch = 0; ch < 3; ch++) {
        int period = regs[ch * 2] | (regs[ch * 2 + 1] << 8);
        if (period == 0) period = 1;
        // The tone counter runs at clock / 8, i.e. two steps per tick here.
        toneCnt[ch] += 2;
        while (toneCnt[ch] >= period) { toneCnt[ch] -= period; toneOut[ch] = !toneOut[ch]; }
    }
    int np = regs[6] ? regs[6] : 1;
    if (++noiseCnt >= np) {
        noiseCnt = 0;
        // 17-bit LFSR, taps at bits 0 and 3.
        rng = (rng >> 1) | (((rng ^ (rng >> 3)) & 1) << 16);
        noiseOut = rng & 1;
    }
    int ep = regs[11] | (regs[12] << 8);
    if (ep == 0) ep = 1;
    if (++envCnt >= ep) {
        envCnt = 0;
        if (!envHold && ++envStep >= 16) {
            uint8_t shape = regs[13];
            bool cont = shape & 8, alt = shape & 2, hold = shape & 1;
            if (!cont) {
                envHold = true; envHoldVol = 0;
            } else if (hold) {
                envHold = true; envHoldVol = (envAttack != alt) ? 15 : 0;
            } else {
                if (alt) envAttack = !envAttack;
                envStep = 0;
            }
            if (envHold) envStep = 15;
        }
    }
}

float AY8912::level() const {
    float sum = 0;
    uint8_t mix = regs[7];
    for (int ch = 0; ch < 3; ch++) {
        bool tone = toneOut[ch] || (mix & (1 << ch));
        bool noise = noiseOut || (mix & (8 << ch));
        if (tone && noise) {
            uint8_t v = regs[8 + ch];
            sum += VOLUME[(v & 0x10) ? envVolume() : (v & 0x0F)];
        }
    }
    return sum / 3.0f;
}

float AY8912::sample() {
    tickAcc += ticksPerSample;
    int n = (int)tickAcc;
    tickAcc -= n;
    if (n <= 0) return last;
    float sum = 0;
    for (int i = 0; i < n; i++) { tick(); sum += level(); }
    last = sum / n;
    return last;
}
