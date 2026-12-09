// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sound Blaster 16 DSP and mixer.
#include "sb16.h"
#include <algorithm>

void Sb16::reset() {
    outQ.clear();
    cmd = 0; need = got = 0;
    resetDelay = 0;
    speaker = false;
    active = paused = autoInit = is16 = stereo = isSigned = exitAuto = false;
    rate = 22050; blockLen = left = 0; phase = 0; curL = curR = 0; directLevel = 0;
    irq8 = irq16 = false; updateIrq();
    blockSize = 0x7FF;
    memset(mixer, 0, sizeof mixer);
    // Volumes at about three quarters; IRQ 5, DMA 1 and 5.
    mixer[0x22] = 0xCC; mixer[0x04] = 0xCC; mixer[0x26] = 0xCC; mixer[0x28] = 0xCC; mixer[0x2E] = 0x00;
    mixer[0x30] = mixer[0x31] = 0xC0; mixer[0x32] = mixer[0x33] = 0xC0; mixer[0x34] = mixer[0x35] = 0xC0;
    mixer[0x36] = mixer[0x37] = 0xC0; mixer[0x38] = mixer[0x39] = 0x00; mixer[0x3A] = 0;
    mixer[0x3B] = 0; mixer[0x3C] = 0x1F; mixer[0x3D] = 0x15; mixer[0x3E] = 0x0B;
    mixer[0x41] = mixer[0x42] = 0; mixer[0x43] = 0; mixer[0x44] = mixer[0x45] = 0x80; mixer[0x46] = mixer[0x47] = 0x80;
    mixer[0x80] = 0x02; mixer[0x81] = 0x22;
    opl.reset();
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
        int i = mixer[0xFF & 0];
        (void)i;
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
        if (r == 0x00) { uint8_t i = mixer[0xFE]; reset(); mixer[0xFE] = i; return; }
        if (r == 0x82) return;
        mixer[r] = v;
        // SB Pro registers mirror into the SB16 ones.
        auto both = [&](int a, int b) { mixer[a] = uint8_t((v & 0xF0) | 0x08); mixer[b] = uint8_t(((v & 0x0F) << 4) | 0x08); };
        switch (r) {
        case 0x22: both(0x30, 0x31); break;
        case 0x04: both(0x32, 0x33); break;
        case 0x26: both(0x34, 0x35); break;
        case 0x28: both(0x36, 0x37); break;
        case 0x30: mixer[0x22] = uint8_t((mixer[0x22] & 0x0F) | (v & 0xF0)); break;
        case 0x31: mixer[0x22] = uint8_t((mixer[0x22] & 0xF0) | (v >> 4)); break;
        case 0x32: mixer[0x04] = uint8_t((mixer[0x04] & 0x0F) | (v & 0xF0)); break;
        case 0x33: mixer[0x04] = uint8_t((mixer[0x04] & 0xF0) | (v >> 4)); break;
        case 0x34: mixer[0x26] = uint8_t((mixer[0x26] & 0x0F) | (v & 0xF0)); break;
        case 0x35: mixer[0x26] = uint8_t((mixer[0x26] & 0xF0) | (v >> 4)); break;
        }
        return;
    }
    case 0x6:
        if (v & 1) { active = false; irq8 = irq16 = false; updateIrq(); outQ.clear(); need = got = 0; cmd = 0; }
        else { resetDelay = 50e-6; }
        return;
    case 0xC:
        if (need > got) { args[got++] = v; if (got >= need) command(); return; }
        cmd = v; got = 0;
        switch (v) {
        case 0x10: case 0x40: case 0xE0: case 0xE4: case 0x38: need = 1; break;
        case 0x14: case 0x16: case 0x17: case 0x24: case 0x41: case 0x42: case 0x48: case 0x74: case 0x75: case 0x76: case 0x77: case 0x80: need = 2; break;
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

void Sb16::startDma(bool sixteen, bool autoinit, bool st, bool sign, uint32_t len) {
    is16 = sixteen; autoInit = autoinit; stereo = st; isSigned = sign;
    blockLen = len; left = len;
    active = true; paused = false; exitAuto = false;
    phase = 0;
}

void Sb16::command() {
    need = got = 0;
    uint8_t c = cmd;
    switch (c) {
    case 0x10: directLevel = int16_t((int(args[0]) - 128) << 8); return;
    case 0x14: case 0x16: case 0x17: case 0x74: case 0x75: case 0x76: case 0x77:
        startDma(false, false, (mixer[0x0E] & 2) != 0, false, uint32_t(args[0] | (args[1] << 8)) + 1); return;
    case 0x1C: case 0x1F: case 0x7D: case 0x7F:
        startDma(false, true, (mixer[0x0E] & 2) != 0, false, blockSize + 1); return;
    case 0x90: startDma(false, true, (mixer[0x0E] & 2) != 0, false, blockSize + 1); return;
    case 0x91: startDma(false, false, (mixer[0x0E] & 2) != 0, false, blockSize + 1); return;
    case 0x24: case 0x2C: case 0x98: case 0x99:
        // Recording: nothing to record; finish straight away.
        raiseIrq(false); return;
    case 0x40: rate = uint32_t(1000000 / std::max(1, 256 - args[0])); if (mixer[0x0E] & 2) rate /= 2; return;
    case 0x41: case 0x42: rate = uint32_t((args[0] << 8) | args[1]); if (rate < 4000) rate = 4000; if (rate > 48000) rate = 48000; return;
    case 0x48: blockSize = uint32_t(args[0] | (args[1] << 8)); return;
    case 0x80: return;   // silence block
    case 0xD0: paused = true; return;
    case 0xD4: paused = false; return;
    case 0xD5: paused = true; return;
    case 0xD6: paused = false; return;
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
    case 0xFB: case 0xFC: case 0xFD: outQ.push_back(0); return;
    case 0xA0: case 0xA8: return;
    default:
        if ((c & 0xF0) == 0xB0 || (c & 0xF0) == 0xC0) {
            bool sixteen = (c & 0xF0) == 0xB0;
            if (c & 0x08) { raiseIrq(sixteen); return; }   // recording
            uint8_t mode = args[0];
            uint32_t len = uint32_t(args[1] | (args[2] << 8)) + 1;
            startDma(sixteen, (c & 0x04) != 0, (mode & 0x20) != 0, (mode & 0x10) != 0, len);
        }
        return;
    }
}

void Sb16::fetchFrame() {
    int ch = is16 ? 5 : 1;
    int chans = stereo ? 2 : 1;
    int bytes = (is16 ? 2 : 1) * chans;
    uint8_t b[4] = { 0, 0, 0, 0 };
    int n = dma->transfer(ch, b, bytes, false);
    if (n < bytes) { curL = curR = 0; return; }
    int16_t s[2];
    for (int i = 0; i < chans; i++) {
        if (is16) {
            uint16_t v = uint16_t(b[2 * i] | (b[2 * i + 1] << 8));
            s[i] = isSigned ? int16_t(v) : int16_t(v ^ 0x8000);
        } else {
            uint8_t v = b[i];
            s[i] = isSigned ? int16_t(int8_t(v) << 8) : int16_t((int(v) - 128) << 8);
        }
    }
    curL = s[0]; curR = chans == 2 ? s[1] : s[0];
    // Count samples (both channels) to the end of the block.
    uint32_t used = uint32_t(is16 ? chans : bytes);
    if (!is16) used = uint32_t(bytes);
    if (left <= used) {
        raiseIrq(is16);
        if (autoInit && !exitAuto) left = blockLen;
        else { active = false; left = 0; }
    } else left -= used;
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
    l += ((dl * voiceL / 31 + fl * fmL / 31) * masterL) / 31;
    r += ((dr * voiceR / 31 + fr * fmR / 31) * masterR) / 31;
}
