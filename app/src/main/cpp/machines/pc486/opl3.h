// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Yamaha YMF262 (OPL3) FM synthesiser, also running OPL2 (YM3812) software:
// 18 two-operator channels (or 6 four-operator + 6 two-operator), 8
// waveforms, rhythm mode, vibrato/tremolo, and the two timers AdLib
// detection relies on. Runs at the chip's 49716 Hz and is resampled.
#pragma once
#include "../../core/stateio.h"
#include <cstdint>

class Opl3 {
public:
    Opl3();
    void reset();
    void serialize(StateIO& s);
    void write(int bank, uint8_t reg, uint8_t v);
    uint8_t status() const { return stat; }
    void tick(double seconds);
    // One 44.1 kHz stereo frame, added to l/r.
    void sample(int32_t& l, int32_t& r);

private:
    struct Op {
        // registers
        bool am = false, vib = false, egt = false, ksr = false;
        int mult = 0, ksl = 0, tl = 0, ar = 0, dr = 0, sl = 0, rr = 0, ws = 0;
        // state
        uint32_t phase = 0;
        int env = 511;                  // attenuation, 0 (loud) .. 511 (silent)
        enum { ATTACK, DECAY, SUSTAIN, RELEASE } stage = RELEASE;
        bool key = false;
        int out = 0, prev = 0;          // last two outputs (feedback)
        int kslAtt = 0;
        uint32_t inc = 0;
        int rof = 0;
    };
    struct Ch {
        int fnum = 0, block = 0, fb = 0;
        bool cnt = false;               // connection
        bool left = true, right = true;
        bool key = false;
    };
    Op op[36];
    Ch ch[18];
    uint8_t regs[2][256] = {};
    bool opl3 = false;
    uint8_t fourOp = 0;
    bool rhythm = false, depthAm = false, depthVib = false, nts = false;
    uint8_t rhythmKeys = 0;
    int waveformSelect = 0;
    uint8_t stat = 0;
    uint8_t timer1 = 0, timer2 = 0, timerCtl = 0;
    double t1Acc = 0, t2Acc = 0;
    // generator
    uint32_t egCounter = 0;
    int tremoloPos = 0, vibratoPos = 0;
    uint32_t noise = 1;
    double resamplePhase = 0;
    int32_t lastL = 0, lastR = 0, prevL = 0, prevR = 0;

    void writeOp(int bank, uint8_t reg, uint8_t v);
    void updateChannel(int c);
    void keyOn(int o);
    void keyOff(int o);
    int opIndex(int bank, int slot) const;
    void clock(int32_t& l, int32_t& r);
    int opOutput(Op& o, int phaseMod, int tremolo);
    void envelope(Op& o);
    int chanOp(int c, int n) const;
};
