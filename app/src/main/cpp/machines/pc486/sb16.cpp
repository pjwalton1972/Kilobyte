// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sound Blaster 16 DSP and mixer.
#include "sb16.h"
#include <algorithm>

void Sb16::reset() {
    resetDsp();
    directLevel = 0;
    memset(mixer, 0, sizeof mixer);
    memset(asp, 0, sizeof asp);
    mixer[0x80] = 0x02; mixer[0x81] = 0x22;            // IRQ 5, DMA 1 and 5
    mixerReset();
    mpuQ.clear(); mpuUart = false;
    opl.reset();
}

// The DSP's own reset (port 226h): what's playing stops; the mixer's left alone.
void Sb16::resetDsp() {
    outQ.clear();
    cmd = 0; need = got = 0;
    resetDelay = 0;
    speaker = false;
    active = paused = autoInit = is16 = stereo = isSigned = exitAuto = false;
    rate = tcRate = 22050; byTc = true; blockLen = left = 0; phase = 0; curL = curR = 0;
    irq8 = irq16 = false; updateIrq();
    blockSize = 0x7FF;
    kind = PLAY; needRef = false; adLevel = 0x80; adStep = 0; adLeft = 0;
}

// Mixer register 0: volumes at about three quarters. The IRQ and DMA selections stay.
void Sb16::mixerReset() {
    const uint8_t irqSel = mixer[0x80], dmaSel = mixer[0x81], index = mixer[0xFE];
    memset(mixer, 0, sizeof mixer);
    mixer[0x80] = irqSel; mixer[0x81] = dmaSel; mixer[0xFE] = index;
    mixer[0x22] = 0xCC; mixer[0x04] = 0xCC; mixer[0x26] = 0xCC; mixer[0x28] = 0xCC; mixer[0x2E] = 0x00;
    for (int i = 0x30; i <= 0x37; i++) mixer[i] = 0xC0;
    mixer[0x3C] = 0x1F; mixer[0x3D] = 0x15; mixer[0x3E] = 0x0B;
    mixer[0x44] = mixer[0x45] = mixer[0x46] = mixer[0x47] = 0x80;
}

int Sb16::irqNumber() const {
    uint8_t v = mixer[0x80];
    return v & 2 ? 5 : v & 4 ? 7 : v & 8 ? 10 : v & 1 ? 9 : 5;
}

// 16-bit sound uses the 16-bit channel, or the 8-bit one if none's chosen.
int Sb16::dmaChannel() const {
    uint8_t v = mixer[0x81];
    if (is16) { if (v & 0x20) return 5; if (v & 0x40) return 6; if (v & 0x80) return 7; }
    return v & 2 ? 1 : v & 1 ? 0 : v & 8 ? 3 : 1;
}

int Sb16::vol(int reg) const { return mixer[reg] >> 3; }   // 0..31

void Sb16::oplWrite(int addrPort, int bank, uint8_t v) {
    if (addrPort) oplAddr[bank] = v;
    else opl.write(bank, oplAddr[bank], v);
}

uint8_t Sb16::read(int port) {
    switch (port) {
    case 0x0: case 0x8: return opl.status();
    case 0x2: return 0xFF;
    case 0x5: {
        uint8_t r = mixer[uint8_t(mixer[0xFE])];
        if (mixer[0xFE] == 0x82) r = uint8_t((irq8 ? 1 : 0) | (irq16 ? 2 : 0) | 0x40);
        return r;
    }
    case 0x4: return mixer[0xFE];
    case 0xA: {
        if (outQ.empty()) return 0xFF;
        uint8_t v = outQ.front(); outQ.pop_front(); return v;
    }
    case 0xC: return 0x7F;            // ready for a command
    case 0xE: irq8 = false; updateIrq(); return uint8_t(outQ.empty() ? 0x7F : 0xFF);
    case 0xF: irq16 = false; updateIrq(); return 0xFF;
    }
    return 0xFF;
}

void Sb16::write(int port, uint8_t v) {
    switch (port) {
    case 0x0: case 0x8: oplWrite(1, 0, v); return;
    case 0x1: case 0x9: oplWrite(0, 0, v); return;
    case 0x2: oplWrite(1, 1, v); return;
    case 0x3: oplWrite(0, 1, v); return;
    case 0x4: mixer[0xFE] = v; return;
    case 0x5: {
        uint8_t r = mixer[0xFE];
        if (r == 0x00) { mixerReset(); return; }
        if (r == 0x82 || r >= 0xFE) return;
        mixer[r] = v;
        // SB Pro registers mirror into the SB16 ones.
        auto both = [&](int a, int b) { mixer[a] = uint8_t((v & 0xF0) | 0x08); mixer[b] = uint8_t(((v & 0x0F) << 4) | 0x08); };
        switch (r) {
        case 0x22: both(0x30, 0x31); break;
        case 0x04: both(0x32, 0x33); break;
        case 0x26: both(0x34, 0x35); break;
        case 0x28: both(0x36, 0x37); break;
        case 0x2E: both(0x38, 0x39); break;
        case 0x30: mixer[0x22] = uint8_t((mixer[0x22] & 0x0F) | (v & 0xF0)); break;
        case 0x31: mixer[0x22] = uint8_t((mixer[0x22] & 0xF0) | (v >> 4)); break;
        case 0x32: mixer[0x04] = uint8_t((mixer[0x04] & 0x0F) | (v & 0xF0)); break;
        case 0x33: mixer[0x04] = uint8_t((mixer[0x04] & 0xF0) | (v >> 4)); break;
        case 0x34: mixer[0x26] = uint8_t((mixer[0x26] & 0x0F) | (v & 0xF0)); break;
        case 0x35: mixer[0x26] = uint8_t((mixer[0x26] & 0xF0) | (v >> 4)); break;
        case 0x36: mixer[0x28] = uint8_t((mixer[0x28] & 0x0F) | (v & 0xF0)); break;
        case 0x37: mixer[0x28] = uint8_t((mixer[0x28] & 0xF0) | (v >> 4)); break;
        case 0x38: mixer[0x2E] = uint8_t((mixer[0x2E] & 0x0F) | (v & 0xF0)); break;
        case 0x39: mixer[0x2E] = uint8_t((mixer[0x2E] & 0xF0) | (v >> 4)); break;
        }
        return;
    }
    case 0x6:
        if (v & 1) resetDsp();
        else { resetDelay = 50e-6; }
        return;
    case 0xC:
        if (need > got) { args[got++] = v; if (got >= need) command(); return; }
        cmd = v; got = 0;
        switch (v) {
        case 0x04: case 0x08: case 0x0F: case 0xF9:
        case 0x10: case 0x38: case 0x40: case 0xE0: case 0xE2: case 0xE4: need = 1; break;
        case 0x05: case 0x0E: case 0xFA:
        case 0x14: case 0x15: case 0x16: case 0x17: case 0x24: case 0x41: case 0x42: case 0x48:
        case 0x74: case 0x75: case 0x76: case 0x77: case 0x80: need = 2; break;
        default:
            if ((v & 0xF0) == 0xB0 || (v & 0xF0) == 0xC0) need = 3;
            else need = 0;
            break;
        }
        if (!need) command();
        return;
    }
}

void Sb16::raiseIrq(bool sixteen) {
    if (sixteen) irq16 = true; else irq8 = true;
    updateIrq();
}

void Sb16::startDma(bool sixteen, bool autoinit, bool st, bool sign, uint32_t len, Kind k) {
    is16 = sixteen; autoInit = autoinit; stereo = st; isSigned = sign; kind = k;
    blockLen = len; left = len;
    active = true; paused = false; exitAuto = false;
    phase = 0;
}

// The Sound Blaster and SB Pro commands: 8-bit unsigned, stereo by the mixer's
// register 0Eh, whose time constant then counts both channels' bytes.
void Sb16::startOld(bool autoinit, uint32_t len, Kind k, bool ref) {
    const bool st = (mixer[0x0E] & 2) != 0 && k <= RECORD;
    if (byTc) rate = std::max<uint32_t>(st ? tcRate / 2 : tcRate, 1000);
    startDma(false, autoinit, st, false, len, k);
    adLeft = 0;
    if (ref) { needRef = true; adStep = 0; }
}

void Sb16::command() {
    need = got = 0;
    const uint8_t c = cmd;
    const uint32_t word = uint32_t(args[0] | (args[1] << 8));
    switch (c) {
    // The ASP/CSP chip's registers: they hold what's written, but its version says there isn't one.
    case 0x04: case 0x05: return;
    case 0x08: outQ.push_back(0x00); return;
    case 0x0E: asp[args[0]] = args[1]; return;
    case 0x0F: outQ.push_back(0x00); return;
    case 0x10: directLevel = int16_t((int(args[0]) - 128) << 8); return;
    case 0x14: case 0x15: startOld(false, word + 1); return;
    case 0x16: case 0x17: startOld(false, word + 1, ADPCM2, c & 1); return;
    case 0x74: case 0x75: startOld(false, word + 1, ADPCM4, c & 1); return;
    case 0x76: case 0x77: startOld(false, word + 1, ADPCM26, c & 1); return;
    case 0x1C: case 0x90: startOld(true, blockSize + 1); return;
    case 0x91: startOld(false, blockSize + 1); return;
    case 0x1F: startOld(true, blockSize + 1, ADPCM2, true); return;
    case 0x7D: startOld(true, blockSize + 1, ADPCM4, true); return;
    case 0x7F: startOld(true, blockSize + 1, ADPCM26, true); return;
    case 0x20: outQ.push_back(0x80); return;           // the input: silence
    case 0x24: startOld(false, word + 1, RECORD); return;
    case 0x2C: case 0x98: startOld(true, blockSize + 1, RECORD); return;
    case 0x99: startOld(false, blockSize + 1, RECORD); return;
    case 0x30: case 0x31: case 0x34: case 0x35: case 0x36: case 0x37: case 0x38: return;   // MIDI: nothing's there
    case 0x40: tcRate = uint32_t(1000000 / std::max(1, 256 - args[0])); rate = tcRate; byTc = true; return;
    case 0x41: case 0x42: rate = uint32_t((args[0] << 8) | args[1]); if (rate < 4000) rate = 4000; if (rate > 48000) rate = 48000; byTc = false; return;
    case 0x45: case 0x47: if (active) { autoInit = true; exitAuto = false; } return;   // carry on automatically
    case 0x48: blockSize = word; return;
    case 0x80: startOld(false, word + 1, SILENCE); return;
    case 0xD0: if (!is16) paused = true; return;
    case 0xD4: if (!is16) paused = false; return;
    case 0xD5: if (is16) paused = true; return;
    case 0xD6: if (is16) paused = false; return;
    case 0xD9: case 0xDA: exitAuto = true; return;
    case 0xD1: speaker = true; return;
    case 0xD3: speaker = false; return;
    case 0xD8: outQ.push_back(speaker ? 0xFF : 0x00); return;
    case 0xE0: outQ.push_back(uint8_t(~args[0])); return;
    case 0xE1: outQ.push_back(4); outQ.push_back(5); return;
    case 0xE3: for (const char* s = "COPYRIGHT (C) CREATIVE TECHNOLOGY LTD, 1992."; ; s++) { outQ.push_back(uint8_t(*s)); if (!*s) break; } return;
    case 0xE4: testReg = args[0]; return;
    case 0xE8: outQ.push_back(testReg); return;
    case 0xF2: raiseIrq(false); return;
    case 0xF3: raiseIrq(true); return;
    case 0xF8: case 0xF9: case 0xFB: case 0xFC: case 0xFD: outQ.push_back(0); return;
    default:
        if ((c & 0xF0) == 0xB0 || (c & 0xF0) == 0xC0) {
            // Bxh 16-bit, Cxh 8-bit: bit 3 recording, bit 2 auto-initialise
            const uint8_t mode = args[0];
            const uint32_t len = uint32_t(args[1] | (args[2] << 8)) + 1;
            startDma((c & 0xF0) == 0xB0, (c & 0x04) != 0, (mode & 0x20) != 0, (mode & 0x10) != 0, len, c & 0x08 ? RECORD : PLAY);
        }
        return;
    }
}

// n more of the block has gone: at its end, interrupt.
void Sb16::used(uint32_t n) {
    if (left > n) { left -= n; return; }
    raiseIrq(is16);
    if (autoInit && !exitAuto) left = blockLen;
    else { active = false; left = 0; }
}

bool Sb16::fetchByte(uint8_t& b) {
    if (dma->transfer(dmaChannel(), &b, 1, false) != 1) return false;
    used(1);
    return true;
}

// Creative's ADPCM: the top bit of each code is the sign, the rest the size, shifted by
// a step that grows after big codes and shrinks after a zero.
void Sb16::fetchAdpcm() {
    if (needRef) {
        uint8_t b;
        if (!fetchByte(b)) return;
        adLevel = b; needRef = false;
        if (!active) return;
    }
    if (!adLeft) {
        if (!fetchByte(adByte)) return;
        adLeft = kind == ADPCM4 ? 2 : kind == ADPCM26 ? 3 : 4;
    }
    int bits = kind == ADPCM4 ? 4 : kind == ADPCM2 ? 2 : adLeft == 1 ? 2 : 3;
    int code = adByte >> (8 - bits);
    adByte = uint8_t(adByte << bits);
    adLeft--;
    int size = code & ((1 << (bits - 1)) - 1);
    int delta = size << (adStep + (kind == ADPCM2 ? 2 : 0));
    adLevel = uint8_t(std::max(0, std::min(255, adLevel + (code >> (bits - 1) ? -delta : delta))));
    if (size >= 2 * bits - 3) { if (adStep < 3) adStep++; }
    else if (!size && adStep) adStep--;
    curL = curR = int16_t((int(adLevel) - 128) << 8);
}

void Sb16::fetchFrame() {
    if (kind == SILENCE) { curL = curR = 0; used(1); return; }
    if (kind >= ADPCM4) { fetchAdpcm(); return; }
    const int chans = stereo ? 2 : 1;
    const int bytes = (is16 ? 2 : 1) * chans;
    uint8_t b[4] = { 0, 0, 0, 0 };
    if (kind == RECORD) {
        for (int i = 0; i < bytes; i++) b[i] = isSigned ? 0 : is16 ? (i & 1 ? 0x80 : 0) : 0x80;
        curL = curR = 0;
        if (dma->transfer(dmaChannel(), b, bytes, true) == bytes) used(uint32_t(chans));
        return;
    }
    if (dma->transfer(dmaChannel(), b, bytes, false) < bytes) { curL = curR = 0; return; }
    int16_t s[2] = {};
    for (int i = 0; i < chans; i++) {
        if (is16) {
            uint16_t v = uint16_t(b[2 * i] | (b[2 * i + 1] << 8));
            s[i] = isSigned ? int16_t(v) : int16_t(v ^ 0x8000);
        } else {
            uint8_t v = b[i];
            s[i] = isSigned ? int16_t(int8_t(v) * 256) : int16_t((int(v) - 128) * 256);
        }
    }
    curL = s[0]; curR = chans == 2 ? s[1] : s[0];
    used(uint32_t(chans));             // the length counts both channels' samples
}

// ---------------------------------------------------------------- MPU-401

uint8_t Sb16::mpuRead(int port) {
    if (port & 1) return uint8_t(mpuQ.empty() ? 0x80 : 0x00);      // bit 7 nothing to read, bit 6 can't write
    if (mpuQ.empty()) return 0xFF;
    uint8_t v = mpuQ.front(); mpuQ.pop_front(); return v;
}

void Sb16::mpuWrite(int port, uint8_t v) {
    if (!(port & 1)) return;                         // MIDI out: nobody's listening
    if (v == 0xFF) { mpuQ.clear(); mpuUart = false; mpuQ.push_back(0xFE); }
    else if (!mpuUart) { if (v == 0x3F) mpuUart = true; mpuQ.push_back(0xFE); }
}

void Sb16::mix(int32_t& l, int32_t& r) {
    int32_t dl = 0, dr = 0;
    if (active && !paused) {
        phase += double(rate) / 44100.0;
        while (phase >= 1.0 && active) { phase -= 1.0; fetchFrame(); }
        dl = curL; dr = curR;
    } else if (directLevel) {
        dl = dr = directLevel;
    }
    int voiceL = vol(0x32), voiceR = vol(0x33), masterL = vol(0x30), masterR = vol(0x31);
    int32_t fl = 0, fr = 0;
    opl.sample(fl, fr);
    int fmL = vol(0x34), fmR = vol(0x35);
    const int gainL = mixer[0x41] >> 6, gainR = mixer[0x42] >> 6;      // x1, 2, 4 or 8
    l += ((dl * voiceL / 31 + fl * fmL / 31) * masterL) / 31 * (1 << gainL);
    r += ((dr * voiceR / 31 + fr * fmR / 31) * masterR) / 31 * (1 << gainR);
}
