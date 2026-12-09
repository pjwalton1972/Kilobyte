// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// YMF262 (OPL3) FM synthesiser.
//
// Each operator is a phase generator (fnum, block, multiplier, vibrato), a
// waveform looked up as a logarithmic sine and turned into a level through an
// exponential table, and an envelope generator (attack/decay/sustain/release
// with key scaling), plus total level, key scale level and tremolo. Two
// operators make a channel (FM or additive, with feedback on the first); in
// OPL3 mode pairs of channels can join into four-operator voices, and rhythm
// mode turns the last three channels into five percussion sounds.
#include "opl3.h"
#include <cmath>
#include <cstring>

namespace {

constexpr double CHIP_RATE = 14318180.0 / 288.0;   // 49716 Hz

uint16_t logsinTab[256];
uint16_t expTab[256];
bool tablesReady = false;

void initTables() {
    if (tablesReady) return;
    for (int i = 0; i < 256; i++) {
        double s = std::sin((i + 0.5) * M_PI / 512.0);
        logsinTab[i] = uint16_t(std::lround(-std::log2(s) * 256.0));
        expTab[i] = uint16_t(std::lround((std::pow(2.0, (255 - i) / 256.0) - 1.0) * 1024.0));
    }
    tablesReady = true;
}

// Level for an attenuation in log units (256 per factor of two): 0..4095.
inline int expLevel(int att) {
    if (att > 0x1FFF) return 0;
    return ((expTab[att & 0xFF] + 1024) << 1) >> (att >> 8);
}

// Waveform: log attenuation and sign for a 10-bit phase.
inline int wave(int ws, int ph, bool& neg) {
    ph &= 1023;
    neg = false;
    auto ls = [](int p) -> int { return (p & 256) ? logsinTab[~p & 255] : logsinTab[p & 255]; };
    switch (ws) {
    case 0: neg = ph & 512; return ls(ph);
    case 1: if (ph & 512) return 0x1000; return ls(ph);
    case 2: return ls(ph);
    case 3: if (ph & 256) return 0x1000; return ls(ph);
    case 4: if (ph & 512) return 0x1000; neg = ph & 256; return ls(ph << 1);
    case 5: if (ph & 512) return 0x1000; return ls(ph << 1);
    case 6: neg = ph & 512; return 0;
    default: {
        neg = ph & 512;
        int p = (ph & 512) ? (~ph & 511) : (ph & 511);
        return p << 3;
    }
    }
}

const int multX2[16] = { 1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30 };
const int kslRom[16] = { 0, 32, 40, 45, 48, 51, 53, 55, 56, 58, 59, 60, 61, 62, 63, 64 };
const int kslShift[4] = { 8, 1, 2, 0 };
const uint8_t egSteps[4][8] = {
    { 0, 1, 0, 1, 0, 1, 0, 1 }, { 0, 1, 0, 1, 1, 1, 0, 1 }, { 0, 1, 1, 1, 0, 1, 1, 1 }, { 0, 1, 1, 1, 1, 1, 1, 1 }
};
// Register offset (low 5 bits of 0x20-0xF5) to operator slot within a bank.
const int slotOf[32] = { 0, 1, 2, 3, 4, 5, -1, -1, 6, 7, 8, 9, 10, 11, -1, -1,
                         12, 13, 14, 15, 16, 17, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };

}

Opl3::Opl3() { initTables(); reset(); }

void Opl3::reset() {
    memset(regs, 0, sizeof regs);
    for (auto& o : op) o = Op();
    for (auto& c : ch) c = Ch();
    opl3 = false; fourOp = 0; rhythm = false; depthAm = depthVib = nts = false; rhythmKeys = 0;
    waveformSelect = 0;
    stat = 0; timer1 = timer2 = 0; timerCtl = 0; t1Acc = t2Acc = 0;
    egCounter = 0; tremoloPos = 0; vibratoPos = 0; noise = 1;
    resamplePhase = 0; lastL = lastR = prevL = prevR = 0;
}

int Opl3::opIndex(int bank, int slot) const { return bank * 18 + slot; }

// Operator n (0, 1) of channel c (0-17).
int Opl3::chanOp(int c, int n) const {
    int bank = c / 9, cc = c % 9;
    int slot = (cc % 3) + (cc / 3) * 6 + n * 3;
    return bank * 18 + slot;
}

void Opl3::write(int bank, uint8_t reg, uint8_t v) {
    if (!opl3 && bank == 1 && reg != 0x05) bank = 0;   // OPL2 mode mirrors the first bank
    regs[bank][reg] = v;
    if (bank == 0) {
        switch (reg) {
        case 0x01: waveformSelect = (v & 0x20) != 0; return;
        case 0x02: timer1 = v; return;
        case 0x03: timer2 = v; return;
        case 0x04:
            if (v & 0x80) { stat = 0; return; }
            timerCtl = v;
            if (v & 1) t1Acc = 0;
            if (v & 2) t2Acc = 0;
            return;
        case 0x08: nts = (v & 0x40) != 0; for (int c = 0; c < 18; c++) updateChannel(c); return;
        case 0xBD: {
            depthAm = (v & 0x80) != 0; depthVib = (v & 0x40) != 0;
            bool r = (v & 0x20) != 0;
            uint8_t keys = r ? (v & 0x1F) : 0;
            // Rhythm keys: BD ch6 both ops, SD slot 16, TOM slot 14, CY slot 17, HH slot 13.
            auto rk = [&](int bit, int o) { bool on = keys & bit, was = rhythmKeys & bit; if (on && !was) keyOn(o); else if (!on && was) keyOff(o); };
            rk(0x10, 12); rk(0x10, 15);
            rk(0x08, 16); rk(0x04, 14); rk(0x02, 17); rk(0x01, 13);
            rhythmKeys = keys;
            rhythm = r;
            return;
        }
        }
    } else {
        if (reg == 0x04) { fourOp = v & 0x3F; return; }
        if (reg == 0x05) { opl3 = v & 1; return; }
    }
    if ((reg >= 0x20 && reg < 0xA0) || reg >= 0xE0) { writeOp(bank, reg, v); return; }
    int cc = reg & 0x0F;
    if (cc > 8) return;
    int c = bank * 9 + cc;
    switch (reg & 0xF0) {
    case 0xA0: ch[c].fnum = (ch[c].fnum & 0x300) | v; updateChannel(c); break;
    case 0xB0: {
        ch[c].fnum = (ch[c].fnum & 0xFF) | ((v & 3) << 8);
        ch[c].block = (v >> 2) & 7;
        bool key = (v & 0x20) != 0;
        if (key != ch[c].key) {
            ch[c].key = key;
            for (int n = 0; n < 2; n++) { int o = chanOp(c, n); if (key) keyOn(o); else keyOff(o); }
        }
        updateChannel(c);
        break;
    }
    case 0xC0:
        ch[c].fb = (v >> 1) & 7;
        ch[c].cnt = v & 1;
        ch[c].left = !opl3 || (v & 0x10);
        ch[c].right = !opl3 || (v & 0x20);
        break;
    }
}

void Opl3::writeOp(int bank, uint8_t reg, uint8_t v) {
    int s = slotOf[reg & 0x1F];
    if (s < 0) return;
    Op& o = op[opIndex(bank, s)];
    switch (reg & 0xE0) {
    case 0x20: o.am = v & 0x80; o.vib = v & 0x40; o.egt = v & 0x20; o.ksr = v & 0x10; o.mult = v & 15; break;
    case 0x40: o.ksl = v >> 6; o.tl = v & 63; break;
    case 0x60: o.ar = v >> 4; o.dr = v & 15; break;
    case 0x80: o.sl = v >> 4; o.rr = v & 15; break;
    case 0xE0: o.ws = opl3 ? (v & 7) : (waveformSelect ? (v & 3) : 0); break;
    }
    // Refresh the channel that owns it.
    int cc = (s % 3) + (s / 6) * 3;
    updateChannel(bank * 9 + cc);
}

void Opl3::updateChannel(int c) {
    Ch& h = ch[c];
    for (int n = 0; n < 2; n++) {
        Op& o = op[chanOp(c, n)];
        o.inc = uint32_t(((h.fnum << h.block) * multX2[o.mult]) >> 1);
        int ksl = (kslRom[h.fnum >> 6] << 2) - ((8 - h.block) << 5);
        o.kslAtt = ksl < 0 ? 0 : (ksl >> kslShift[o.ksl]);
        int ksv = (h.block << 1) | ((h.fnum >> (nts ? 8 : 9)) & 1);
        o.rof = o.ksr ? ksv : (ksv >> 2);
    }
}

void Opl3::keyOn(int o) {
    Op& p = op[o];
    if (p.key) return;
    p.key = true;
    p.stage = Op::ATTACK;
    p.phase = 0;
}

void Opl3::keyOff(int o) {
    Op& p = op[o];
    if (!p.key) return;
    p.key = false;
    p.stage = Op::RELEASE;
}

void Opl3::envelope(Op& o) {
    int rate;
    switch (o.stage) {
    case Op::ATTACK: rate = o.ar; break;
    case Op::DECAY: rate = o.dr; break;
    case Op::SUSTAIN: rate = o.egt ? 0 : o.rr; break;
    default: rate = o.rr; break;
    }
    if (o.stage == Op::DECAY && o.env >= (o.sl == 15 ? 0x1F0 : o.sl << 4)) o.stage = Op::SUSTAIN;
    if (!rate) return;
    int r = rate * 4 + o.rof;
    if (r > 63) r = 63;
    int hi = r >> 2, lo = r & 3;
    int inc;
    if (hi < 12) {
        int sh = 12 - hi;
        if (egCounter & ((1u << sh) - 1)) return;
        inc = egSteps[lo][(egCounter >> sh) & 7];
    } else {
        inc = egSteps[lo][egCounter & 7] << (hi - 12);
        if (hi == 15) inc = 4;
        if (!inc) inc = hi >= 13 ? 1 << (hi - 12) : 0;
    }
    if (o.stage == Op::ATTACK) {
        if (r >= 60) o.env = 0;
        else if (inc) o.env += ((~o.env) * inc) >> 3;
        if (o.env <= 0) { o.env = 0; o.stage = Op::DECAY; }
    } else {
        o.env += inc;
        if (o.env >= 511) o.env = 511;
    }
}

int Opl3::opOutput(Op& o, int mod, int trem) {
    int att = o.env + (o.tl << 2) + o.kslAtt + (o.am ? trem : 0);
    if (att > 511) att = 511;
    bool neg;
    int l = wave(o.ws, int(o.phase >> 10) + mod, neg);
    int v = expLevel(l + (att << 3));
    return neg ? -v - 1 : v;
}

void Opl3::clock(int32_t& outL, int32_t& outR) {
    egCounter++;
    // Tremolo: a triangle 0..26 over 210 steps, one step per 64 samples.
    if (!(egCounter & 63)) tremoloPos = (tremoloPos + 1) % 210;
    int tri = tremoloPos < 105 ? tremoloPos : 209 - tremoloPos;
    int trem = tri >> 2;
    if (!depthAm) trem >>= 2;
    // Vibrato: 8 positions, one per 1024 samples.
    if (!(egCounter & 1023)) vibratoPos = (vibratoPos + 1) & 7;
    noise = (noise >> 1) | ((((noise) ^ (noise >> 14)) & 1) << 22);

    int bank1 = opl3 ? 18 : 9;
    // Phase and envelope for every operator.
    for (int c = 0; c < bank1; c++) {
        Ch& h = ch[c];
        for (int n = 0; n < 2; n++) {
            Op& o = op[chanOp(c, n)];
            envelope(o);
            uint32_t inc = o.inc;
            if (o.vib) {
                int range = (h.fnum >> 7) & 7;
                int pos = vibratoPos & 3;
                int d = pos == 0 ? 0 : (pos == 2 ? range : range >> 1);
                if (!depthVib) d >>= 1;
                if (vibratoPos & 4) d = -d;
                int fn = h.fnum + d;
                if (fn < 0) fn = 0;
                inc = uint32_t(((fn << h.block) * multX2[o.mult]) >> 1);
            }
            o.phase = (o.phase + inc) & 0xFFFFF;
        }
    }

    int32_t L = 0, R = 0;
    auto emit = [&](const Ch& h, int v) { if (h.left) L += v; if (h.right) R += v; };
    for (int c = 0; c < bank1; c++) {
        Ch& h = ch[c];
        if (rhythm && c >= 6 && c <= 8) continue;
        int cc = c % 9;
        bool four = opl3 && cc < 3 && (fourOp & (1 << (cc + (c >= 9 ? 3 : 0))));
        bool secondOfPair = opl3 && cc >= 3 && cc < 6 && (fourOp & (1 << (cc - 3 + (c >= 9 ? 3 : 0))));
        if (secondOfPair) continue;
        Op& o1 = op[chanOp(c, 0)];
        Op& o2 = op[chanOp(c, 1)];
        int fbm = h.fb ? (o1.out + o1.prev) >> (9 - h.fb) : 0;
        int a = opOutput(o1, fbm, trem);
        o1.prev = o1.out; o1.out = a;
        if (!four) {
            if (h.cnt) { int b = opOutput(o2, 0, trem); emit(h, a + b); }
            else { int b = opOutput(o2, a, trem); emit(h, b); }
            continue;
        }
        Ch& h2 = ch[c + 3];
        Op& o3 = op[chanOp(c + 3, 0)];
        Op& o4 = op[chanOp(c + 3, 1)];
        int out;
        if (!h.cnt && !h2.cnt) { int b = opOutput(o2, a, trem); int x = opOutput(o3, b, trem); out = opOutput(o4, x, trem); }
        else if (h.cnt && !h2.cnt) { int b = opOutput(o2, 0, trem); int x = opOutput(o3, b, trem); out = a + opOutput(o4, x, trem); }
        else if (!h.cnt && h2.cnt) { int b = opOutput(o2, a, trem); int x = opOutput(o3, 0, trem); out = b + opOutput(o4, x, trem); }
        else { int b = opOutput(o2, 0, trem); int x = opOutput(o3, b, trem); out = a + x + opOutput(o4, 0, trem); }
        emit(h, out);
    }
    if (rhythm) {
        // Bass drum: channel 6 as a normal two-operator voice, twice as loud.
        Ch& h6 = ch[6];
        Op& b1 = op[12]; Op& b2 = op[15];
        int fbm = h6.fb ? (b1.out + b1.prev) >> (9 - h6.fb) : 0;
        int a = opOutput(b1, fbm, trem);
        b1.prev = b1.out; b1.out = a;
        int bd = h6.cnt ? opOutput(b2, 0, trem) : opOutput(b2, a, trem);
        emit(h6, bd * 2);
        // Hi-hat, snare and cymbal take their phase from operators 13 and 17 and the noise.
        uint32_t p13 = op[13].phase >> 10, p17 = op[17].phase >> 10;
        int b2b = (p13 >> 2) & 1, b3 = (p13 >> 3) & 1, b7 = (p13 >> 7) & 1, c3 = (p17 >> 3) & 1, c5 = (p17 >> 5) & 1;
        int res = (b2b ^ b7) | (b3 ^ c5) | (c3 ^ c5);
        int nb = noise & 1;
        Op& hh = op[13]; Op& sd = op[16]; Op& tom = op[14]; Op& cy = op[17];
        auto level = [&](Op& o, int ph) {
            int att = o.env + (o.tl << 2) + o.kslAtt + (o.am ? trem : 0);
            if (att > 511) att = 511;
            bool neg; int l = wave(o.ws, ph, neg);
            int v = expLevel(l + (att << 3));
            return neg ? -v - 1 : v;
        };
        int hhPh = (res << 9) | ((res ^ nb) ? 0xD0 : 0x34);
        int b8 = (p13 >> 8) & 1;
        int sdPh = (b8 << 9) | ((b8 ^ nb) << 8);
        int cyPh = (res << 9) | 0x100;
        emit(ch[7], (level(hh, hhPh) + level(sd, sdPh)) * 2);
        emit(ch[8], (opOutput(tom, 0, trem) + level(cy, cyPh)) * 2);
    }
    outL = L; outR = R;
}

void Opl3::tick(double s) {
    if (timerCtl & 1) {
        double p = (256 - timer1) * 80e-6;
        t1Acc += s;
        if (t1Acc >= p) { t1Acc = std::fmod(t1Acc, p); if (!(timerCtl & 0x40)) stat |= 0xC0; }
    }
    if (timerCtl & 2) {
        double p = (256 - timer2) * 320e-6;
        t2Acc += s;
        if (t2Acc >= p) { t2Acc = std::fmod(t2Acc, p); if (!(timerCtl & 0x20)) stat |= 0xA0; }
    }
}

void Opl3::sample(int32_t& l, int32_t& r) {
    // Run the chip at its own rate and interpolate down to 44.1 kHz.
    resamplePhase += CHIP_RATE / 44100.0;
    while (resamplePhase >= 1.0) {
        resamplePhase -= 1.0;
        prevL = lastL; prevR = lastR;
        clock(lastL, lastR);
    }
    double f = resamplePhase;
    l += int32_t(prevL + (lastL - prevL) * f);
    r += int32_t(prevR + (lastR - prevR) * f);
}
