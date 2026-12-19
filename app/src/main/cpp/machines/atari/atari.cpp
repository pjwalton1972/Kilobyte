// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "atari.h"
#include "../../core/state.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
const int MODE_HEIGHT[16] = {1, 1, 8, 10, 8, 16, 8, 16, 8, 4, 4, 2, 1, 2, 1, 1};
const int MODE_BYTES[16] = {0, 0, 40, 40, 40, 40, 20, 20, 10, 10, 20, 20, 20, 40, 40, 40};  // normal width
const int WIN_START[4] = {0, 64, 48, 32};      // playfield start, colour clocks, per DMACTL width
const int WIN_WIDTH[4] = {0, 128, 160, 192};
const int PM_SIZE[4] = {1, 2, 1, 4};
constexpr uint16_t SIOV = 0xE459;
constexpr uint16_t XEX_TRAP = 0xD7F0;
constexpr uint16_t R_TABLE = 0xD1A0;              // R: handler vectors (no PBI devices here)
constexpr uint16_t R_TRAP = 0xD1C0;               // OPEN, CLOSE, GET, PUT, STATUS, SPECIAL          // never executed by the OS (I/O space)
}

Atari::Atari(const uint8_t* roms, size_t romLen) : cpu(this) {
    memset(os, 0xFF, sizeof os);
    memset(basic, 0xFF, sizeof basic);
    if (romLen >= 0x4000) memcpy(os, roms, 0x4000);
    if (romLen >= 0x6000) memcpy(basic, roms + 0x4000, 0x2000);
    buildPalette();
    powerOn();
}

void Atari::buildPalette() {
    // PAL GTIA: 16 hues x 8 luminances. Hue 0 is grey; hues 1-15 run round the
    // colour wheel from gold through red, purple, blue and green.
    for (int c = 0; c < 256; c++) {
        int hue = c >> 4, lum = (c & 0x0E) >> 1;
        double y = 0.06 + lum / 7.0 * 0.88, u = 0, v = 0;
        if (hue) {
            double a = (163.0 - (hue - 1) * 25.7) * M_PI / 180.0;
            double sat = 0.19;
            u = std::cos(a) * sat; v = std::sin(a) * sat;
        }
        double r = y + 1.14 * v, g = y - 0.395 * u - 0.581 * v, b = y + 2.032 * u;
        auto cl = [](double x) { x = std::pow(std::max(0.0, std::min(1.0, x)), 0.9); return int(x * 255 + 0.5); };
        palette[c] = 0xFF000000u | (cl(r) << 16) | (cl(g) << 8) | cl(b);
    }
}

void Atari::powerOn() {
    memset(&s, 0, sizeof s);
    s.nmist = 0x1F;
    s.irqst = 0xFF;
    s.pbOut = 0xFF;
    s.pactl = s.pbctl = 0x3C;
    s.poly4 = 0xF; s.poly5 = 0x1F; s.poly9 = 0x1FF; s.poly17 = 0x1FFFF;
    s.consolOut = 0x08;
    s.baseDiv = 28;
    for (int i = 0; i < 4; i++) s.cnt[i] = 1;
    cartBank = 0;
    cartOn = cartType != 0;
    noBootFrames = 0;
    cpuDebt = 0;
    wsync = false;
    typeQueue.clear();
    casKeyFrame = -1;
    frameNo = 0;
    cpu.reset();
}

// Reset gives a clean machine at the READY prompt: nothing is booted, though
// the disk stays in the drive (and the tape in the recorder) for BASIC or DOS.
void Atari::reset() {
    xexActive = false;
    casPos = 0;
    casBasic = false;
    casRunDelay = -1;
    holdKeys = 0; holdFrames = 0;
    powerOn();
    cartOn = false;
    noBootFrames = 200;                              // the drive doesn't answer while the OS starts
}

// ------------------------------------------------------------------ memory

int Atari::cartMap(uint16_t a) const {
    if (!cartOn || cart.empty()) return -1;
    size_t n = cart.size();
    switch (cartType) {
        case 1: if (a >= 0xA000) return (a - 0xA000) % n; break;
        case 2: if (a >= 0x8000) return (a - 0x8000) % n; break;
        case 12: case 13: case 14: case 23: case 24: case 25:
        case 33: case 34: case 35: case 36: case 37: case 38: {
            int banks = int(n / 0x2000);
            if (a < 0xA000) return int(((cartBank % banks) * 0x2000 + (a - 0x8000)) % n);
            return int(((banks - 1) * 0x2000 + (a - 0xA000)) % n);
        }
        case 8: case 22: case 41:
            if (a >= 0xA000) return int(((cartBank * 0x2000) + (a - 0xA000)) % n);
            break;
    }
    return -1;
}

void Atari::cartAccess(uint16_t a, uint8_t v, bool isWrite) {
    if (cart.empty()) return;
    int banks = std::max(1, int(cart.size() / 0x2000));
    uint8_t lo = a & 0xFF;
    switch (cartType) {
        case 12: case 13: case 14: case 23: case 24: case 25:
            if (isWrite) cartBank = v % banks;
            break;
        case 33: case 34: case 35: case 36: case 37: case 38:
            if (isWrite) { cartBank = (v & 0x7F) % banks; cartOn = !(v & 0x80); }
            break;
        case 8: case 22:                               // Williams: the address picks the bank
            if (lo < 0x10) { cartOn = !(lo & 8); cartBank = (lo & 7) % banks; }
            break;
        case 41:                                       // Atarimax 128K
            if (lo < 0x20) { cartOn = lo < 0x10; if (lo < 0x10) cartBank = lo % banks; }
            break;
    }
}

uint8_t Atari::dmaRead(uint16_t a) {
    if (a >= 0x8000 && a < 0xC000) {
        int c = cartMap(a);
        if (c >= 0) return cart[c];
        if (a >= 0xA000 && !(pb() & 2)) return basic[a - 0xA000];
        return s.ram[a];
    }
    if (a >= 0xC000 && osOn()) {
        if (a >= 0xD000 && a < 0xD800) return 0xFF;
        return os[a - 0xC000];
    }
    if (a >= 0x5000 && a < 0x5800 && (pb() & 0x81) == 0x01) return os[a - 0x5000 + 0x1000];
    if (a >= 0xD000 && a < 0xD800) return 0xFF;
    return s.ram[a];
}

uint8_t Atari::read(uint16_t a) {
    if (a >= 0xD000 && a < 0xD800) {
        switch (a >> 8) {
            case 0xD0: return gtiaRead(a & 0x1F);
            case 0xD2: return pokeyRead(a & 0x0F);
            case 0xD3: {
                uint8_t r = a & 3;
                if (r == 0) {
                    if (!(s.pactl & 4)) return s.paDdr;
                    uint8_t stick = 0xFF;
                    if (joy & JOY_UP) stick &= ~1;
                    if (joy & JOY_DOWN) stick &= ~2;
                    if (joy & JOY_LEFT) stick &= ~4;
                    if (joy & JOY_RIGHT) stick &= ~8;
                    return uint8_t((s.paOut & s.paDdr) | (stick & ~s.paDdr));
                }
                if (r == 1) return (s.pbctl & 4) ? pb() : s.pbDdr;
                return r == 2 ? s.pactl : s.pbctl;
            }
            case 0xD4: return antic(a & 0x0F);
            case 0xD5: cartAccess(a, 0, false); return 0xFF;
            case 0xD1:
                if (serial.enabled && a >= R_TABLE && a < R_TABLE + 15) {
                    int i = a - R_TABLE;
                    if (i >= 12) return i == 12 ? 0x60 : 0;            // the init vector: RTS
                    uint16_t v = uint16_t(R_TRAP + (i >> 1) * 2 - 1);   // CIO calls vector + 1
                    return (i & 1) ? uint8_t(v >> 8) : uint8_t(v);
                }
                if (serial.enabled && a == R_TABLE + 15) return 0x60;   // RTS for the JMP target
                return 0xFF;
            default: return 0xFF;
        }
    }
    return dmaRead(a);
}

void Atari::write(uint16_t a, uint8_t v) {
    if (a >= 0xD000 && a < 0xD800) {
        switch (a >> 8) {
            case 0xD0: gtiaWrite(a & 0x1F, v); break;
            case 0xD2: pokeyWrite(a & 0x0F, v); break;
            case 0xD3: {
                uint8_t r = a & 3;
                if (r == 0) { if (s.pactl & 4) s.paOut = v; else s.paDdr = v; }
                else if (r == 1) { if (s.pbctl & 4) s.pbOut = v; else s.pbDdr = v; }
                else if (r == 2) s.pactl = v;
                else s.pbctl = v;
                break;
            }
            case 0xD4: anticWrite(a & 0x0F, v); break;
            case 0xD5: cartAccess(a, v, true); break;
            default: break;
        }
        return;
    }
    if (a >= 0x8000 && a < 0xC000) {
        if (cartMap(a) >= 0) return;
        if (a >= 0xA000 && !(pb() & 2)) return;
    } else if (a >= 0xC000 && osOn()) {
        return;
    } else if (a >= 0x5000 && a < 0x5800 && (pb() & 0x81) == 0x01) {
        return;
    }
    s.ram[a] = v;
}

// ------------------------------------------------------------------ GTIA

uint8_t Atari::gtiaRead(uint8_t r) {
    if (r < 4) return s.mpf[r];
    if (r < 8) return s.ppf[r - 4];
    if (r < 12) return s.mpl[r - 8];
    if (r < 16) return s.ppl[r - 12];
    switch (r) {
        case 0x10: return (joy & JOY_FIRE) ? 0 : 1;
        case 0x11: case 0x12: return 1;
        case 0x13: return cartMap(0xA000) >= 0 ? 1 : 0;
        case 0x14: return 0x01;                        // PAL
        case 0x1F: return uint8_t(0x08 | (~(s.consoleKeys | holdKeys) & 7));
        default: return 0x0F;
    }
}

void Atari::gtiaWrite(uint8_t r, uint8_t v) {
    if (r < 4) { s.hposp[r] = v; return; }
    if (r < 8) { s.hposm[r - 4] = v; return; }
    if (r < 12) { s.sizep[r - 8] = v; return; }
    switch (r) {
        case 0x0C: s.sizem = v; break;
        case 0x0D: case 0x0E: case 0x0F: case 0x10: s.grafp[r - 0x0D] = v; break;
        case 0x11: s.grafm = v; break;
        case 0x12: case 0x13: case 0x14: case 0x15: s.colpm[r - 0x12] = v & 0xFE; break;
        case 0x16: case 0x17: case 0x18: case 0x19: s.colpf[r - 0x16] = v & 0xFE; break;
        case 0x1A: s.colbk = v & 0xFE; break;
        case 0x1B: s.prior = v; break;
        case 0x1C: s.vdelay = v; break;
        case 0x1D: s.gractl = v; break;
        case 0x1E:
            memset(s.mpf, 0, 4); memset(s.ppf, 0, 4); memset(s.mpl, 0, 4); memset(s.ppl, 0, 4);
            break;
        case 0x1F: s.consolOut = v; level = pokeyLevel(); break;
    }
}

// ------------------------------------------------------------------ ANTIC

uint8_t Atari::antic(uint8_t r) {
    switch (r) {
        case 0x0B: return uint8_t(s.line >> 1);
        case 0x0F: return s.nmist;
        default: return 0xFF;
    }
}

void Atari::anticWrite(uint8_t r, uint8_t v) {
    switch (r) {
        case 0x00: s.dmactl = v; break;
        case 0x01: s.chactl = v; break;
        case 0x02: s.dlist = (s.dlist & 0xFF00) | v; break;
        case 0x03: s.dlist = (s.dlist & 0x00FF) | (v << 8); break;
        case 0x04: s.hscrol = v & 15; break;
        case 0x05: s.vscrol = v & 15; break;
        case 0x07: s.pmbase = v; break;
        case 0x09: s.chbase = v; break;
        case 0x0A: wsync = true; break;
        case 0x0E: s.nmien = v; break;
        case 0x0F: s.nmist = 0x1F; break;
    }
}

int Atari::beginLine() {
    int stolen = 9;                                   // memory refresh
    int L = s.line;
    lineMode = 0;
    lineRow = 0;
    if (L == 8) { s.dlActive = true; s.modeRow = s.modeRows = 0; s.prevVs = 0; }
    bool display = L >= 8 && L < 248;
    if (display && s.dlActive && (s.dmactl & 0x20) && (s.dmactl & 3)) {
        if (s.modeRow >= s.modeRows) {
            uint8_t ins = dmaRead(s.dlist);
            s.dlist = (s.dlist & 0xFC00) | ((s.dlist + 1) & 0x3FF);
            stolen++;
            s.modeIns = ins;
            s.mode = ins & 15;
            s.modeRow = 0;
            s.modeStart = 0;
            if (s.mode == 0) {
                s.modeRows = ((ins >> 4) & 7) + 1;
                s.prevVs = 0;
            } else if (s.mode == 1) {
                uint8_t lo = dmaRead(s.dlist);
                uint8_t hi = dmaRead((s.dlist & 0xFC00) | ((s.dlist + 1) & 0x3FF));
                stolen += 2;
                s.dlist = lo | (hi << 8);
                s.modeRows = 1;
                if (ins & 0x40) s.dlActive = false;   // JVB: wait for the next frame
                s.prevVs = 0;
            } else {
                if (ins & 0x40) {
                    uint8_t lo = dmaRead(s.dlist);
                    uint8_t hi = dmaRead((s.dlist & 0xFC00) | ((s.dlist + 1) & 0x3FF));
                    s.dlist = (s.dlist & 0xFC00) | ((s.dlist + 2) & 0x3FF);
                    stolen += 2;
                    s.msc = lo | (hi << 8);
                }
                int h = MODE_HEIGHT[s.mode];
                bool vs = ins & 0x20;
                int start = 0, end = h - 1;
                if (vs && !s.prevVs) start = s.vscrol;
                if (!vs && s.prevVs) end = s.vscrol;
                s.prevVs = vs;
                s.modeStart = start;
                s.modeRows = ((end - start) & 15) + 1;
                // The line's data: wider when scrolling sideways.
                int w = s.dmactl & 3;
                if (ins & 0x10) w = std::min(w + 1, 3);
                int n = MODE_BYTES[s.mode] * WIN_WIDTH[w] / 160;
                s.modeBytes = n;
                for (int i = 0; i < n; i++)
                    s.lineData[i] = dmaRead((s.msc & 0xF000) | ((s.msc + i) & 0x0FFF));
                s.msc = (s.msc & 0xF000) | ((s.msc + n) & 0x0FFF);
                stolen += n;
            }
        }
        lineMode = s.mode;
        lineRow = (s.modeStart + s.modeRow) & 15;
        if (lineMode >= 2 && lineMode <= 7) stolen += s.modeBytes;   // character shapes, every line
        if (s.modeRow == s.modeRows - 1 && (s.modeIns & 0x80)) {
            s.nmist = 0x9F;
            if (s.nmien & 0x80) cpu.nmi();
        }
        s.modeRow++;
    }
    // Players and missiles.
    if (display) {
        bool single = s.dmactl & 0x10;
        uint16_t base = single ? ((s.pmbase & 0xF8) << 8) : ((s.pmbase & 0xFC) << 8);
        int y = single ? L : L >> 1;
        if ((s.dmactl & 0x0C) && (s.gractl & 1)) {
            s.grafm = dmaRead(base + (single ? 0x300 : 0x180) + y);
            stolen++;
        }
        if ((s.dmactl & 0x08) && (s.gractl & 2)) {
            for (int n = 0; n < 4; n++) s.grafp[n] = dmaRead(base + (single ? 0x400 + n * 0x100 : 0x200 + n * 0x80) + y);
            stolen += 4;
        }
    }
    if (L == 248) {
        s.nmist = 0x5F;
        if (s.nmien & 0x40) cpu.nmi();
    }
    return std::max(4, LINE_CYCLES - stolen);
}

void Atari::renderLine() {
    static uint8_t cls[W], lit[W], dir[W], pm[W];
    memset(cls, 0, W); memset(lit, 0, W); memset(pm, 0, W);
    int mode = lineMode;
    int w = s.dmactl & 3;
    bool hires = false;
    int gtia = (mode == 15) ? (s.prior & 0xC0) : 0;
    if (mode >= 2 && w) {
        int winL = WIN_START[w] * 2, winR = (WIN_START[w] + WIN_WIDTH[w]) * 2;
        hires = (mode == 2 || mode == 3 || (mode == 15 && !gtia));
        for (int x = std::max(0, winL - 64); x < std::min(W, winR - 64); x++) cls[x] = hires ? 3 : 0;
        int fw = w;
        int start = WIN_START[w];
        if (s.modeIns & 0x10) { fw = std::min(w + 1, 3); start = WIN_START[fw] + s.hscrol; }
        int n = s.modeBytes;
        int ccb = 160 / MODE_BYTES[mode];          // colour clocks per byte
        auto put = [&](int h2, int c, int l) {      // h2: position in half colour clocks
            if (h2 < winL || h2 >= winR) return;
            int x = h2 - 64;
            if (x < 0 || x >= W) return;
            cls[x] = uint8_t(c); lit[x] = uint8_t(l);
        };
        int row = lineRow;
        uint16_t chb1k = (s.chbase << 8) & 0xFC00, chb512 = (s.chbase << 8) & 0xFE00;
        for (int i = 0; i < n; i++) {
            uint8_t d = s.lineData[i];
            int cc = start + i * ccb;
            switch (mode) {
                case 2: case 3: {
                    int r = row & 15, code = d & 0x7F;
                    uint8_t g = 0;
                    bool blank = false;
                    if (mode == 3) {
                        if (code >= 0x60) { if (r < 2) blank = true; else if (r >= 8) r -= 8; }
                        else if (r >= 8) blank = true;
                    }
                    r &= 7;
                    if (s.chactl & 4) r = 7 - r;
                    if (!blank) g = dmaRead(chb1k + code * 8 + r);
                    if (d & 0x80) { if (s.chactl & 1) g = 0; if (s.chactl & 2) g ^= 0xFF; }
                    for (int b = 0; b < 8; b++) put(cc * 2 + b, 3, (g >> (7 - b)) & 1);
                    break;
                }
                case 4: case 5: {
                    int r = (mode == 5 ? row >> 1 : row) & 7;
                    if (s.chactl & 4) r = 7 - r;
                    uint8_t g = dmaRead(chb1k + (d & 0x7F) * 8 + r);
                    for (int p = 0; p < 4; p++) {
                        int v = (g >> (6 - p * 2)) & 3;
                        int c = v == 3 ? ((d & 0x80) ? 4 : 3) : v;
                        put((cc + p) * 2, c, 0); put((cc + p) * 2 + 1, c, 0);
                    }
                    break;
                }
                case 6: case 7: {
                    int r = (mode == 7 ? row >> 1 : row) & 7;
                    if (s.chactl & 4) r = 7 - r;
                    uint8_t g = dmaRead(chb512 + (d & 0x3F) * 8 + r);
                    int c = 1 + (d >> 6);
                    for (int b = 0; b < 8; b++) {
                        int v = (g >> (7 - b)) & 1 ? c : 0;
                        put((cc + b) * 2, v, 0); put((cc + b) * 2 + 1, v, 0);
                    }
                    break;
                }
                case 8: case 10: case 13: case 14: {
                    int pw = ccb / 4;                    // colour clocks per pixel
                    for (int p = 0; p < 4; p++) {
                        int v = (d >> (6 - p * 2)) & 3;
                        for (int k = 0; k < pw * 2; k++) put((cc + p * pw) * 2 + k, v, 0);
                    }
                    break;
                }
                case 9: case 11: case 12: {
                    int pw = ccb / 8;
                    for (int b = 0; b < 8; b++) {
                        int v = (d >> (7 - b)) & 1;
                        for (int k = 0; k < pw * 2; k++) put((cc + b * pw) * 2 + k, v, 0);
                    }
                    break;
                }
                case 15:
                    if (!gtia) {
                        for (int b = 0; b < 8; b++) put(cc * 2 + b, 3, (d >> (7 - b)) & 1);
                    } else {
                        for (int p = 0; p < 2; p++) {
                            int nib = (d >> (4 - p * 4)) & 15;
                            uint8_t col;
                            if (gtia == 0x40) col = uint8_t((s.colbk & 0xF0) | (nib & 0x0E));
                            else if (gtia == 0xC0) col = uint8_t((nib << 4) | (s.colbk & 0x0E));
                            else col = nib < 4 ? s.colpm[nib] : nib < 8 ? s.colpf[nib - 4] : s.colbk;
                            for (int k = 0; k < 4; k++) {
                                int h2 = (cc + p * 2) * 2 + k;
                                if (h2 < winL || h2 >= winR) continue;
                                int x = h2 - 64;
                                if (x >= 0 && x < W) { cls[x] = 6; dir[x] = col; }
                            }
                        }
                    }
                    break;
            }
        }
    }
    // Players and missiles.
    for (int n = 0; n < 4; n++) {
        uint8_t g = s.grafp[n];
        if (!g) continue;
        int pw = PM_SIZE[s.sizep[n] & 3];
        for (int b = 0; b < 8; b++) {
            if (!((g >> (7 - b)) & 1)) continue;
            for (int k = 0; k < pw * 2; k++) {
                int x = (s.hposp[n] + b * pw) * 2 + k - 64;
                if (x >= 0 && x < W) pm[x] |= 1 << n;
            }
        }
    }
    if (s.grafm) {
        for (int n = 0; n < 4; n++) {
            int bits = (s.grafm >> (n * 2)) & 3;
            if (!bits) continue;
            int pw = PM_SIZE[(s.sizem >> (n * 2)) & 3];
            for (int b = 0; b < 2; b++) {
                if (!((bits >> (1 - b)) & 1)) continue;
                for (int k = 0; k < pw * 2; k++) {
                    int x = (s.hposm[n] + b * pw) * 2 + k - 64;
                    if (x >= 0 && x < W) pm[x] |= 0x10 << n;
                }
            }
        }
    }
    // Combine: priorities, collisions, colours.
    uint32_t* out = fb + (s.line - 8) * W;
    uint8_t pri = s.prior & 0x0F;
    bool fifth = s.prior & 0x10, multi = s.prior & 0x20;
    uint8_t hiLit = uint8_t((s.colpf[2] & 0xF0) | (s.colpf[1] & 0x0E));
    for (int x = 0; x < W; x++) {
        int c = cls[x];
        uint8_t m = pm[x];
        uint8_t col;
        if (!m) {
            col = c == 0 ? s.colbk : c == 6 ? dir[x] : (hires && c == 3 && lit[x]) ? hiLit : s.colpf[c - 1];
            out[x] = palette[col];
            continue;
        }
        int pl = m & 15, ms = m >> 4;
        int coll = hires ? (lit[x] && c == 3 ? 3 : 0) : (c >= 1 && c <= 4 ? c : 0);
        for (int n = 0; n < 4; n++) {
            if (pl & (1 << n)) { if (coll) s.ppf[n] |= 1 << (coll - 1); s.ppl[n] |= pl & ~(1 << n); }
            if (ms & (1 << n)) { if (coll) s.mpf[n] |= 1 << (coll - 1); s.mpl[n] |= pl; }
        }
        bool litPix = hires && c == 3 && lit[x];
        if (fifth && ms) { c = 4; litPix = false; }
        else pl |= ms;
        if (!pl) {
            col = c == 0 ? s.colbk : c == 6 ? dir[x] : litPix ? hiLit : s.colpf[c - 1];
            out[x] = palette[col];
            continue;
        }
        int top = (pl & 3) ? ((pl & 1) ? 0 : 1) : ((pl & 4) ? 2 : 3);
        bool win = true;
        if (c >= 1 && c <= 4 && !(hires && c == 3 && !lit[x] && false)) {
            if (pri & 1) win = true;
            else if (pri & 2) win = top < 2;
            else if (pri & 4) win = false;
            else if (pri & 8) win = c >= 3;
        }
        if (win) {
            col = s.colpm[top];
            if (multi) {
                if (top < 2 && (pl & 3) == 3) col = s.colpm[0] | s.colpm[1];
                else if (top >= 2 && (pl & 12) == 12) col = s.colpm[2] | s.colpm[3];
            }
        } else {
            col = c == 6 ? dir[x] : litPix ? hiLit : s.colpf[c - 1];
        }
        out[x] = palette[col];
    }
}

// ------------------------------------------------------------------ POKEY

uint8_t Atari::pokeyRead(uint8_t r) {
    switch (r) {
        case 0x08: return 0;                              // ALLPOT
        case 0x09: return s.kbcode;
        case 0x0A: return uint8_t(((s.audctl & 0x80) ? s.poly9 : s.poly17) & 0xFF);
        case 0x0D: return 0xFF;
        case 0x0E: return s.irqst;
        case 0x0F: {
            uint8_t v = 0xFF;
            if (s.keyDown) v &= ~0x04;
            if (s.shiftDown) v &= ~0x08;
            return v;
        }
        default: return r < 8 ? 228 : 0xFF;              // paddles: centred/unused
    }
}

int Atari::period(int ch) const {
    bool j12 = s.audctl & 0x10, j34 = s.audctl & 0x08;
    bool f1 = s.audctl & 0x40, f3 = s.audctl & 0x20;
    switch (ch) {
        case 0: return s.audf[0] + (f1 ? 4 : 1);
        case 1: return j12 ? (s.audf[0] + 256 * s.audf[1] + (f1 ? 7 : 1)) : s.audf[1] + 1;
        case 2: return s.audf[2] + (f3 ? 4 : 1);
        default: return j34 ? (s.audf[2] + 256 * s.audf[3] + (f3 ? 7 : 1)) : s.audf[3] + 1;
    }
}

void Atari::pokeyWrite(uint8_t r, uint8_t v) {
    switch (r) {
        case 0: case 2: case 4: case 6: s.audf[r >> 1] = v; break;
        case 1: case 3: case 5: case 7: s.audc[r >> 1] = v; break;
        case 0x08: s.audctl = v; break;
        case 0x09:                                        // STIMER
            for (int i = 0; i < 4; i++) { s.cnt[i] = period(i); }
            break;
        case 0x0E:
            s.irqen = v;
            s.irqst |= ~v;
            updateIrq();
            break;
        case 0x0F: s.skctl = v; break;
    }
    level = pokeyLevel();
}

int Atari::pokeyLevel() const {
    int lv = 0;
    for (int i = 0; i < 4; i++) {
        int vol = s.audc[i] & 15;
        if (!vol) continue;
        if (s.audc[i] & 0x10) { lv += vol; continue; }
        bool o = s.out[i];
        if (i == 0 && (s.audctl & 4)) o ^= s.hp[0];
        if (i == 1 && (s.audctl & 2)) o ^= s.hp[1];
        if (o) lv += vol;
    }
    if (!(s.consolOut & 8)) lv += 12;                   // console speaker (key click)
    return lv;
}

void Atari::pokeyEvent(int ch) {
    s.cnt[ch] = period(ch);
    uint8_t c = s.audc[ch];
    if ((c & 0x80) || (s.poly5 & 1)) {
        if (c & 0x20) s.out[ch] = !s.out[ch];
        else if (c & 0x40) s.out[ch] = s.poly4 & 1;
        else s.out[ch] = ((s.audctl & 0x80) ? s.poly9 : s.poly17) & 1;
    }
    if (ch == 2 && (s.audctl & 4)) s.hp[0] = s.out[0];
    if (ch == 3 && (s.audctl & 2)) s.hp[1] = s.out[1];
    static const uint8_t IRQBIT[4] = {0x01, 0x02, 0x00, 0x04};
    uint8_t b = IRQBIT[ch];
    if (b && (s.irqen & b)) { s.irqst &= ~b; updateIrq(); }
    level = pokeyLevel();
}

void Atari::pokeyRun(int cycles) {
    const double cps = double(CLOCK) / SAMPLE_RATE;
    bool j12 = s.audctl & 0x10, j34 = s.audctl & 0x08;
    bool f1 = s.audctl & 0x40, f3 = s.audctl & 0x20;
    for (int i = 0; i < cycles; i++) {
        s.poly4 = ((s.poly4 << 1) | (((s.poly4 >> 3) ^ (s.poly4 >> 2)) & 1)) & 0xF;
        s.poly5 = ((s.poly5 << 1) | (((s.poly5 >> 4) ^ (s.poly5 >> 2)) & 1)) & 0x1F;
        s.poly9 = ((s.poly9 << 1) | (((s.poly9 >> 8) ^ (s.poly9 >> 4)) & 1)) & 0x1FF;
        s.poly17 = ((s.poly17 << 1) | (((s.poly17 >> 16) ^ (s.poly17 >> 11)) & 1)) & 0x1FFFF;
        bool base = false;
        if (--s.baseDiv <= 0) { s.baseDiv = (s.audctl & 1) ? 114 : 28; base = true; }
        if (f1 || base) {
            if (j12) { if (--s.cnt[1] <= 0) pokeyEvent(1); }
            else if (--s.cnt[0] <= 0) pokeyEvent(0);
        }
        if (base && !j12 && --s.cnt[1] <= 0) pokeyEvent(1);
        if (f3 || base) {
            if (j34) { if (--s.cnt[3] <= 0) pokeyEvent(3); }
            else if (--s.cnt[2] <= 0) pokeyEvent(2);
        }
        if (base && !j34 && --s.cnt[3] <= 0) pokeyEvent(3);
        levelSum += level;
        levelCount++;
        sampleAcc += 1.0;
        if (sampleAcc >= cps) {
            sampleAcc -= cps;
            double x = double(levelSum) / levelCount * 380.0;
            levelSum = levelCount = 0;
            double y = x - dcIn + 0.995 * dcOut;           // remove the DC offset
            dcIn = x; dcOut = y;
            if (audioOut && audioN < audioMax) audioOut[audioN++] = int16_t(std::max(-32000.0, std::min(32000.0, y)));
        }
    }
}

// ------------------------------------------------------------------ keyboard

void Atari::setKey(int key, bool down) {
    if (key < 64) {
        if (down) {
            heldKeys++;
            s.kbcode = uint8_t(key | (s.shiftDown ? 0x40 : 0) | (s.ctrlDown ? 0x80 : 0));
            s.keyDown = true;
            if (s.irqen & 0x40) { s.irqst &= ~0x40; updateIrq(); }
        } else {
            heldKeys = std::max(0, heldKeys - 1);
            s.keyDown = heldKeys > 0;
        }
        return;
    }
    switch (key) {
        case KEY_SHIFT: s.shiftDown = down; break;
        case KEY_CTRL: s.ctrlDown = down; break;
        case KEY_BREAK: if (down && (s.irqen & 0x80)) { s.irqst &= ~0x80; updateIrq(); } break;
        case KEY_START: s.consoleKeys = down ? (s.consoleKeys | 1) : (s.consoleKeys & ~1); break;
        case KEY_SELECT: s.consoleKeys = down ? (s.consoleKeys | 2) : (s.consoleKeys & ~2); break;
        case KEY_OPTION: s.consoleKeys = down ? (s.consoleKeys | 4) : (s.consoleKeys & ~4); break;
        case KEY_RESET: if (down) cpu.reset(); break;
    }
}

static int charCode(char ch, bool& shift) {
    static const char* LETTERS = "LJ;\0\0K+*O\0PU\nI-=V\0C\0\0BXZ4\0" "36\x1b" "52" "1, .N\0M/\0R\0EY\tTWQ9\0" "07\b8<>FHD\0\0GSA";
    shift = false;
    if (ch == '"') { shift = true; return 0x1E; }
    if (ch == ':') { shift = true; return 0x02; }
    static const char SHIFTED[] = "!\"#$%&'@()";       // Shift + 1 ... 0 (" is handled above)
    if (ch != '"' && ch) for (int d = 0; d < 10; d++) if (SHIFTED[d] == ch) { char dig = d == 9 ? '0' : char('1' + d); bool unused; int c = charCode(dig, unused); shift = true; return c; }
    if (ch >= 'a' && ch <= 'z') ch -= 32;
    for (int i = 0; i < 64; i++) if (LETTERS[i] == ch && ch) return i;
    return -1;
}

void Atari::typeForTest(const std::string& str) { typeText(str); }

void Atari::typeText(const std::string& str) {
    for (char ch : str) {
        bool sh;
        int c = charCode(ch, sh);
        if (c >= 0) typeQueue.push_back({c, sh ? 1 : 0});
    }
}

void Atari::typeStep() {
    if (typeQueue.empty()) return;
    if (typeDelay > 0) { typeDelay--; return; }
    auto [c, sh] = typeQueue.front();
    if (typeTimer == 0) {
        if (sh) setKey(KEY_SHIFT, true);
        setKey(c, true);
    } else if (typeTimer == 3) {
        setKey(c, false);
        if (sh) setKey(KEY_SHIFT, false);
    }
    if (++typeTimer >= 6) { typeTimer = 0; typeQueue.erase(typeQueue.begin()); }
}

// ------------------------------------------------------------------ frame

void Atari::runCpu(int cycles) {
    int budget = cycles - cpuDebt;
    int used = 0;
    while (used < budget) {
        if (cpu.PC == SIOV && osOn()) { sioTrap(); used += 20; continue; }
        if ((cpu.PC & 0xFF00) == 0xD100 && serial.enabled && rTrap()) { used += 20; continue; }
        if (cpu.PC == XEX_TRAP && xexActive) { xexTrap(); used += 20; continue; }
        // The cassette handler waits ~10 s for the tape leader: skip it.
        if (cpu.PC == 0xFD1B && !cas.empty() && osOn() && (s.ram[0x21C] | s.ram[0x21D]) > 1) { s.ram[0x21C] = 1; s.ram[0x21D] = 0; }
        used += cpu.step();
        if (wsync) {
            wsync = false;
            wsyncHit = true;
            cpuDebt = 0;
            return;
        }
    }
    cpuDebt = used - budget;
}

int Atari::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    audioOut = audio; audioN = 0; audioMax = maxSamples;
    if (serial.enabled) rInstall();
    // Start-up help: console keys held while the OS starts, a key for cassette boot.
    if (holdFrames > 0 && --holdFrames == 0) holdKeys = 0;
    if (noBootFrames > 0) noBootFrames--;
    if (casKeyFrame >= 0 && frameNo == casKeyFrame) setKey(0x21, true);
    if (casKeyFrame >= 0 && frameNo == casKeyFrame + 4) { setKey(0x21, false); casKeyFrame = -1; }
    if (casBasic && !cas.empty() && casPos >= cas.size() && typeQueue.empty() && casRunDelay < 0) casRunDelay = 50;
    if (casRunDelay > 0 && --casRunDelay == 0) { typeText("RUN\n"); casBasic = false; }
    typeStep();
    for (int L = 0; L < LINES; L++) {
        s.line = L;
        int budget = beginLine();
        int first = std::min(budget, 14);
        wsyncHit = false;
        runCpu(first);
        if (L >= 8 && L < 248) renderLine();
        if (!wsyncHit) runCpu(budget - first);
        wsyncHit = false;
        pokeyRun(LINE_CYCLES);
    }
    frameNo++;
    memcpy(pixels, fb, sizeof fb);
    audioOut = nullptr;
    return audioN;
}

// ------------------------------------------------------------------ SIO: disk, cassette

int Atari::atrSectorSize(int sector) const {
    int ss = atr[4] | (atr[5] << 8);
    if (ss != 256 && ss != 512) ss = 128;
    return (ss == 256 && sector <= 3) ? 128 : ss;
}

long Atari::atrOffset(int sector) const {
    int ss = atr[4] | (atr[5] << 8);
    if (ss == 256) return sector <= 3 ? 16 + (sector - 1) * 128L : 16 + 384 + (sector - 4) * 256L;
    if (ss == 512) return 16 + (sector - 1) * 512L;
    return 16 + (sector - 1) * 128L;
}

int Atari::atrSectors() const {
    if (atr.size() < 16) return 0;
    int ss = atr[4] | (atr[5] << 8);
    long data = long(atr.size()) - 16;
    if (ss == 256) return data <= 384 ? int(data / 128) : int(3 + (data - 384) / 256);
    if (ss == 512) return int(data / 512);
    return int(data / 128);
}

// Puts R: into the OS's handler table (HATABS) if a reset has cleared it.
void Atari::rInstall() {
    if (!osOn()) return;
    int freeAt = -1;
    for (int i = 0; i < 12; i++) {
        uint16_t e = uint16_t(0x31A + i * 3);
        if (s.ram[e] == 'R') return;
        if (s.ram[e] == 0 && freeAt < 0) freeAt = e;
    }
    if (freeAt < 0 || s.ram[0x31A] == 0) return;        // the OS hasn't built it yet
    s.ram[freeAt] = 'R'; s.ram[freeAt + 1] = uint8_t(R_TABLE); s.ram[freeAt + 2] = uint8_t(R_TABLE >> 8);
    rConcurrent = false; rTrans = 0;
}

// The R: handler, as the 850's own does it for one port: XIO 36 (baud) and
// 34 (handshake lines) are accepted, XIO 38 sets translation, XIO 40 starts
// concurrent mode; STATUS gives the buffer count or the line states.
bool Atari::rTrap() {
    int op = cpu.PC - R_TRAP;
    if (op < 0 || op > 10 || (op & 1)) return false;
    op >>= 1;
    uint8_t y = 1, aux1 = s.ram[0x2A];
    switch (op) {
        case 0: rConcurrent = false; rTrans = 0; break;                       // OPEN
        case 1: rConcurrent = false; break;                                   // CLOSE
        case 2: {                                                             // GET
            if (!serial.pending()) {
                if (s.irqst & 0x80) return true;                              // wait for a byte
                s.irqst |= 0x80; updateIrq();                                 // BREAK stops the wait
                y = 128;
                break;
            }
            uint8_t b = serial.take();
            if (rTrans != 2) { b &= 0x7F; if (b == 0x0D) b = 0x9B; }
            cpu.A = b;
            break;
        }
        case 3: {                                                             // PUT
            uint8_t b = cpu.A;
            if (rTrans != 2) { if (b == 0x9B) b = 0x0D; else b &= 0x7F; }
            serial.send(b);
            if (b == 0x0D && rTrans != 2 && (rTrans & 4)) serial.send(0x0A);
            break;
        }
        case 4: {                                                             // STATUS
            if (rConcurrent) {
                size_t n = std::min<size_t>(serial.toMachine.size(), 0xFFFF);
                s.ram[0x2EA] = 0; s.ram[0x2EB] = uint8_t(n); s.ram[0x2EC] = uint8_t(n >> 8); s.ram[0x2ED] = 0;
            } else {
                s.ram[0x2EA] = 0;
                s.ram[0x2EB] = uint8_t(0xF0 | (serial.carrier ? 0x0C : 0));  // DSR, CTS, carrier
                s.ram[0x2EC] = 0; s.ram[0x2ED] = 0;
            }
            break;
        }
        case 5:                                                               // XIO
            switch (s.ram[0x22]) {
                case 38: rTrans = uint8_t(((aux1 >> 4) & 3) | ((aux1 & 0x40) ? 4 : 0)); break;
                case 40: rConcurrent = true; break;
                default: break;
            }
            break;
    }
    // return from the handler: RTS, status in Y with N set for an error
    cpu.Y = y;
    cpu.P = uint8_t((cpu.P & ~0x82) | (y & 0x80) | (y == 0 ? 0x02 : 0));
    uint8_t lo = s.ram[0x100 | uint8_t(cpu.S + 1)], hi = s.ram[0x100 | uint8_t(cpu.S + 2)];
    cpu.S = uint8_t(cpu.S + 2);
    cpu.PC = uint16_t(((hi << 8) | lo) + 1);
    return true;
}

void Atari::sioTrap() {
    uint8_t dev = s.ram[0x300], unit = s.ram[0x301], cmd = s.ram[0x302];
    uint16_t buf = s.ram[0x304] | (s.ram[0x305] << 8);
    int len = s.ram[0x308] | (s.ram[0x309] << 8);
    int aux = s.ram[0x30A] | (s.ram[0x30B] << 8);
    uint8_t st = 0x8A;                                    // timeout: nothing there
    if (dev == 0x31 && unit == 1 && xexActive) {
        if (cmd == 'S') {
            const uint8_t stat[4] = {0x10, 0xFF, 0xE0, 0x00};
            for (int i = 0; i < std::min(len, 4); i++) write(uint16_t(buf + i), stat[i]);
            st = 1;
        } else if (cmd == 'R') {
            // A boot sector that jumps to the loader trap.
            uint8_t boot[128] = {0x00, 0x01, 0x00, 0x07, 0x09, 0x07, 0x4C, uint8_t(XEX_TRAP & 0xFF), uint8_t(XEX_TRAP >> 8), 0x60};
            if (aux == 1) {
                for (int i = 0; i < std::min(len, 128); i++) write(uint16_t(buf + i), boot[i]);
                st = 1;
                xexPos = 0;
                xexFirst = 0;
                write(0x2E0, 0); write(0x2E1, 0);
            } else st = 0x90;
        } else st = 0x8B;
    } else if (dev == 0x31 && unit == 1 && atr.size() >= 16 && noBootFrames == 0) {
        int n = atrSectors();
        switch (cmd) {
            case 'S': {
                int ss = atr[4] | (atr[5] << 8);
                uint8_t stat[4] = {uint8_t(0x10 | (ss == 256 ? 0x20 : 0)), 0xFF, 0xE0, 0x00};
                for (int i = 0; i < std::min(len, 4); i++) write(uint16_t(buf + i), stat[i]);
                st = 1;
                break;
            }
            case 'R':
                if (aux >= 1 && aux <= n) {
                    long off = atrOffset(aux);
                    int ss = atrSectorSize(aux);
                    for (int i = 0; i < len; i++) write(uint16_t(buf + i), i < ss && off + i < long(atr.size()) ? atr[off + i] : 0);
                    st = 1;
                } else st = 0x90;
                break;
            case 'W': case 'P':
                if (aux >= 1 && aux <= n) {
                    long off = atrOffset(aux);
                    int ss = atrSectorSize(aux);
                    for (int i = 0; i < std::min(len, ss); i++) if (off + i < long(atr.size())) atr[off + i] = dmaRead(uint16_t(buf + i));
                    diskDirty = true;
                    st = 1;
                } else st = 0x90;
                break;
            case '!': case '"':
                std::fill(atr.begin() + 16, atr.end(), 0);
                for (int i = 0; i < len; i++) write(uint16_t(buf + i), 0xFF);
                diskDirty = true;
                st = 1;
                break;
            default: st = 0x8B; break;
        }
    } else if (dev == 0x40) {
        // a printer (P:, the 820 and its kind): 'W' sends a 40-byte record, ending
        // at the first EOL (9Bh); 'S' gives its status
        if (cmd == 'W' || cmd == 'P') {
            for (int i = 0; i < len; i++) {
                uint8_t b = dmaRead(uint16_t(buf + i));
                if (b == 0x9B) { printer.put(0x0D); printer.put(0x0A); break; }
                printer.put(b & 0x7F);
            }
            st = 1;
        } else if (cmd == 'S') {
            const uint8_t stat[4] = {0x00, 0x00, 0x10, 0x00};
            for (int i = 0; i < std::min(len, 4); i++) write(uint16_t(buf + i), stat[i]);
            st = 1;
        } else st = 0x8B;
    } else if (dev == 0x60 && (cmd == 'W' || cmd == 'P')) {
        // a cassette record: 55 55, the control byte, 128 bytes, and the checksum SIO adds
        std::vector<uint8_t> rec;
        unsigned sum = 0;
        for (int i = 0; i < len; i++) { uint8_t b = dmaRead(uint16_t(buf + i)); rec.push_back(b); sum += b; if (sum > 255) sum = (sum & 0xFF) + 1; }
        rec.push_back(uint8_t(sum));
        cas.push_back(rec);
        casPos = cas.size();
        casDirty = true;
        st = 1;
    } else if (dev == 0x60 && !cas.empty()) {
        if (cmd == 'R') {
            if (casPos < cas.size()) {
                const auto& rec = cas[casPos++];
                for (int i = 0; i < len; i++) write(uint16_t(buf + i), i < int(rec.size()) ? rec[i] : 0);
                st = 1;
            } else st = 0x8C;
        } else st = 1;
    }
    s.ram[0x303] = st;
    cpu.Y = st;
    cpu.P = uint8_t((cpu.P & ~(M6502::FN | M6502::FZ | M6502::FC)) | (st & 0x80 ? M6502::FN : 0));
    // RTS
    uint8_t lo = s.ram[0x100 | uint8_t(cpu.S + 1)], hi = s.ram[0x100 | uint8_t(cpu.S + 2)];
    cpu.S += 2;
    cpu.PC = uint16_t((lo | (hi << 8)) + 1);
}

// The tape as a .CAS: 600 baud records, a long leader before the first.
std::vector<uint8_t> Atari::tapeImage() {
    if (!casDirty) return {};
    std::vector<uint8_t> o = {'F', 'U', 'J', 'I', 0, 0, 0, 0, 'b', 'a', 'u', 'd', 0, 0, 0x58, 0x02};
    for (size_t i = 0; i < cas.size(); i++) {
        const auto& r = cas[i];
        uint16_t gap = i == 0 ? 20000 : 250;
        o.insert(o.end(), {'d', 'a', 't', 'a', uint8_t(r.size()), uint8_t(r.size() >> 8), uint8_t(gap), uint8_t(gap >> 8)});
        o.insert(o.end(), r.begin(), r.end());
    }
    return o;
}

void Atari::xexTrap() {
    for (;;) {
        if (xexPos + 1 < xex.size() && xex[xexPos] == 0xFF && xex[xexPos + 1] == 0xFF) xexPos += 2;
        if (xexPos + 4 > xex.size()) {
            xexActive = false;
            uint16_t run = s.ram[0x2E0] | (s.ram[0x2E1] << 8);
            cpu.PC = run ? run : xexFirst;
            return;
        }
        uint16_t start = xex[xexPos] | (xex[xexPos + 1] << 8);
        uint16_t end = xex[xexPos + 2] | (xex[xexPos + 3] << 8);
        xexPos += 4;
        if (end < start) { xexPos = xex.size(); continue; }
        if (!xexFirst) xexFirst = start;
        s.ram[0x2E2] = s.ram[0x2E3] = 0;
        for (uint32_t a = start; a <= end && xexPos < xex.size(); a++) write(uint16_t(a), xex[xexPos++]);
        uint16_t init = s.ram[0x2E2] | (s.ram[0x2E3] << 8);
        if (init) {
            // JSR to the init routine, returning to the trap.
            uint16_t ret = XEX_TRAP - 1;
            s.ram[0x100 | cpu.S] = ret >> 8; cpu.S--;
            s.ram[0x100 | cpu.S] = ret & 0xFF; cpu.S--;
            cpu.PC = init;
            return;
        }
    }
}

// ------------------------------------------------------------------ loading

bool Atari::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "atr") {
        if (len < 16 || data[0] != 0x96 || data[1] != 0x02) { err = "That isn't an ATR disk image"; return false; }
        atr.assign(data, data + len);
        diskDirty = false;
        if (autoStart) {
            xex.clear(); xexActive = false;
            cart.clear(); cartType = 0;
            cas.clear();
            powerOn();
            holdKeys = 4; holdFrames = 60;           // OPTION: no BASIC
        }
        return true;
    }
    if (ext == "xex" || ext == "com" || ext == "exe") {
        if (len < 6 || data[0] != 0xFF || data[1] != 0xFF) { err = "That isn't an Atari program (XEX) file"; return false; }
        xex.assign(data, data + len);
        atr.clear(); cart.clear(); cartType = 0; cas.clear();
        powerOn();
        xexPos = 0; xexActive = true;
        holdKeys = 4; holdFrames = 60;
        return true;
    }
    if (ext == "car" || ext == "rom") {
        int type = 0;
        const uint8_t* d = data;
        size_t n = len;
        if (len >= 16 && memcmp(data, "CART", 4) == 0) {
            type = (data[4] << 24) | (data[5] << 16) | (data[6] << 8) | data[7];
            d += 16; n -= 16;
        } else {
            type = n == 8192 ? 1 : n == 16384 ? 2 : n == 32768 ? 12 : n == 65536 ? 13 : n == 131072 ? 14 :
                   n == 262144 ? 23 : n == 524288 ? 24 : n == 1048576 ? 25 : 0;
        }
        static const int OK[] = {1, 2, 8, 12, 13, 14, 22, 23, 24, 25, 33, 34, 35, 36, 37, 38, 41};
        if (!std::count(std::begin(OK), std::end(OK), type) || n < 8192) {
            err = "This cartridge type isn't supported yet";
            return false;
        }
        cart.assign(d, d + n);
        cartType = type;
        atr.clear(); xex.clear(); xexActive = false; cas.clear();
        powerOn();
        return true;
    }
    if (ext == "cas") {
        if (len < 8 || memcmp(data, "FUJI", 4) != 0) { err = "That isn't a CAS tape image"; return false; }
        cas.clear();
        size_t p = 0;
        while (p + 8 <= len) {
            size_t clen = data[p + 4] | (data[p + 5] << 8);
            if (memcmp(data + p, "data", 4) == 0 && p + 8 + clen <= len && clen >= 3)
                cas.emplace_back(data + p + 8, data + p + 8 + clen);
            p += 8 + clen;
        }
        if (cas.empty()) { err = "That tape has no data on it"; return false; }
        casPos = 0;
        casDirty = false;
        if (autoStart) {
            atr.clear(); xex.clear(); xexActive = false; cart.clear(); cartType = 0;
            powerOn();
            // A boot tape's first record holds a load and an init address; a BASIC
            // program (CSAVE) doesn't look like that.
            const auto& r = cas[0];
            uint16_t load = r.size() > 7 ? (r[5] | (r[6] << 8)) : 0;
            casBasic = !(r.size() > 8 && r[3] == 0 && r[4] > 0 && load >= 0x0400 && load < 0xC000);
            if (casBasic) {
                typeDelay = 150;
                typeText("CLOAD\n");
                casKeyFrame = 230;
                casRunDelay = -1;
            } else {
                holdKeys = 5; holdFrames = 200;      // START (cassette boot) + OPTION (no BASIC)
                casKeyFrame = 240;
            }
        }
        return true;
    }
    err = "Unsupported file type: ." + ext;
    return false;
}

std::vector<uint8_t> Atari::diskImage() { return atr; }

void Atari::diskEject() { atr.clear(); diskDirty = false; }

void Atari::setOption(int id, int value) {
    if (id == OPT_DISK_MODIFIED) diskDirty = value != 0;
}

int Atari::getOption(int id) const {
    if (id == OPT_TAPE_MODIFIED) return casDirty ? 1 : 0;
    switch (id) {
        case OPT_MODEL: return 64;
        case OPT_DISK_LOADED: return atr.empty() ? 0 : 1;
        case OPT_DISK_MODIFIED: return diskDirty ? 1 : 0;
        default: return 0;
    }
}

// ------------------------------------------------------------------ snapshots

std::vector<uint8_t> Atari::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_ATARI);
    w.u8(cpu.A); w.u8(cpu.X); w.u8(cpu.Y); w.u8(cpu.S); w.u8(cpu.P); w.u16(cpu.PC);
    w.u8(cpu.irqLine); w.u8(cpu.nmiPending);
    w.bytes(reinterpret_cast<const uint8_t*>(&s), sizeof s);
    w.u8(uint8_t(cartBank)); w.u8(cartOn);
    w.u8(xexActive); w.u32(uint32_t(xexPos)); w.u16(xexFirst);
    w.u32(uint32_t(casPos));
    return w.v;
}

bool Atari::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_ATARI) return false;
    cpu.A = r.u8(); cpu.X = r.u8(); cpu.Y = r.u8(); cpu.S = r.u8(); cpu.P = r.u8(); cpu.PC = r.u16();
    cpu.irqLine = r.u8(); cpu.nmiPending = r.u8();
    r.bytes(reinterpret_cast<uint8_t*>(&s), sizeof s);
    cartBank = r.u8(); cartOn = r.u8();
    xexActive = r.u8(); xexPos = r.u32(); xexFirst = r.u16();
    casPos = r.u32();
    if (xexActive && xex.empty()) xexActive = false;
    s.keyDown = false; heldKeys = 0;
    holdKeys = 0; holdFrames = 0;
    typeQueue.clear();
    level = pokeyLevel();
    return r.ok;
}
