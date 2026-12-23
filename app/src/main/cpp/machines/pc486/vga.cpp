// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// VGA + Bochs VBE (dispi).
#include "vga.h"
#include <algorithm>

enum {
    DISPI_ID = 0, DISPI_XRES, DISPI_YRES, DISPI_BPP, DISPI_ENABLE, DISPI_BANK, DISPI_VIRT_WIDTH,
    DISPI_VIRT_HEIGHT, DISPI_X_OFFSET, DISPI_Y_OFFSET, DISPI_VIDEO_MEMORY_64K
};

Vga::Vga(uint32_t vramBytes, int maxWidth, int maxHeight)
    : fb(size_t(maxWidth) * maxHeight), limitW(maxWidth), limitH(maxHeight), mem(vramBytes) { Vga::reset(); }

void Vga::reset() {
    std::fill(mem.begin(), mem.end(), 0);
    misc = 0x67;
    memset(seq, 0, sizeof seq); memset(crtc, 0, sizeof crtc); memset(gc, 0, sizeof gc); memset(attr, 0, sizeof attr);
    // A sane 80x25 text start so something shows before the BIOS sets a mode.
    seq[1] = 0x00; seq[2] = 0x03; seq[3] = 0x00; seq[4] = 0x02;
    static const uint8_t c3[25] = { 0x5F,0x4F,0x50,0x82,0x55,0x81,0xBF,0x1F,0x00,0x4F,0x0D,0x0E,0x00,0x00,0x00,0x00,
                                    0x9C,0x8E,0x8F,0x28,0x1F,0x96,0xB9,0xA3,0xFF };
    memcpy(crtc, c3, sizeof c3);
    gc[5] = 0x10; gc[6] = 0x0E; gc[7] = 0x0F; gc[8] = 0xFF;
    for (int i = 0; i < 16; i++) attr[i] = uint8_t(i < 8 ? i : i + 0x30);
    attr[0x10] = 0x0C; attr[0x12] = 0x0F;
    dacMask = 0xFF;
    for (int i = 0; i < 256; i++) { dac[i][0] = dac[i][1] = dac[i][2] = 0; dacUpdate(i); }
    memset(dispi, 0, sizeof dispi);
    dispi[DISPI_ID] = 0xB0C5;
    dispi[DISPI_VIDEO_MEMORY_64K] = uint16_t(VRAM_SIZE >> 16);
    dispiIndex = 0;
    attrFlip = false;
    frameCount = 0;
}

void Vga::dacUpdate(int i) {
    auto e = [](uint8_t v) { return uint32_t((v << 2) | (v >> 4)); };
    palette[i] = 0xFF000000u | (e(dac[i][0]) << 16) | (e(dac[i][1]) << 8) | e(dac[i][2]);
}

// ---------------------------------------------------------------- ports

uint8_t Vga::in(uint16_t port) {
    bool mono = !(misc & 1);
    if ((port >= 0x3B0 && port <= 0x3BF && !mono && port != 0x3BA) || (port >= 0x3D0 && port <= 0x3DF && mono && port != 0x3DA)) return 0xFF;
    switch (port) {
    case 0x3C0: return attrIndex;
    case 0x3C1: return attr[attrIndex & 0x1F];
    case 0x3C2:
        if (ega) {
            // the switch selected by the clock select bits, read through the sense line
            int sw = (misc & 0x10) ? 0 : (egaSwitches >> (3 - ((misc >> 2) & 3))) & 1;
            return uint8_t(0x6F | (sw << 4));
        }
        return 0x10;            // switch sense: a colour monitor
    case 0x3C3: return 1;
    case 0x3C4: return seqIndex;
    case 0x3C5: return seq[seqIndex & 7];
    case 0x3C6: return dacMask;
    case 0x3C7: return dacState;
    case 0x3C8: return dacWriteIndex;
    case 0x3C9: {
        uint8_t v = dac[dacReadIndex][dacComp];
        if (++dacComp == 3) { dacComp = 0; dacReadIndex++; }
        return v;
    }
    case 0x3CA: return featureCtl;
    case 0x3CC: return misc;
    case 0x3CE: return gcIndex;
    case 0x3CF: return gc[gcIndex & 15];
    case 0x3B4: case 0x3D4: return crtcIndex;
    case 0x3B5: case 0x3D5: return crtcIndex < 25 ? crtc[crtcIndex] : 0xFF;
    case 0x3BA: case 0x3DA: {
        attrFlip = false;
        bool vr = beamLine >= vrStart && beamLine < vrEnd;
        bool blank = beamLine >= visibleLines || beamFrac >= hDisplayFraction;
        return uint8_t((vr ? 0x08 : 0) | (blank ? 0x01 : 0));
    }
    }
    return 0xFF;
}

void Vga::out(uint16_t port, uint8_t v) {
    bool mono = !(misc & 1);
    if ((port >= 0x3B0 && port <= 0x3BF && !mono) || (port >= 0x3D0 && port <= 0x3DF && mono)) {
        if (port != 0x3BA && port != 0x3DA) return;
    }
    switch (port) {
    case 0x3C0:
        if (!attrFlip) attrIndex = v;
        else {
            int i = attrIndex & 0x1F;
            // Palette registers are locked while the screen is on.
            if (i >= 0x10 || !(attrIndex & 0x20)) attr[i] = v;
        }
        attrFlip = !attrFlip;
        return;
    case 0x3C2: misc = v; return;
    case 0x3C4: seqIndex = v; return;
    case 0x3C5: if ((seqIndex & 7) < 5) seq[seqIndex & 7] = v; return;
    case 0x3C6: dacMask = v; return;
    case 0x3C7: dacReadIndex = v; dacComp = 0; dacState = 0; return;
    case 0x3C8: dacWriteIndex = v; dacComp = 0; dacState = 3; return;
    case 0x3C9:
        dac[dacWriteIndex][dacComp] = v & 0x3F;
        if (++dacComp == 3) { dacUpdate(dacWriteIndex); dacComp = 0; dacWriteIndex++; }
        return;
    case 0x3BA: case 0x3DA: featureCtl = v; return;
    case 0x3CE: gcIndex = v; return;
    case 0x3CF: if ((gcIndex & 15) < 9) gc[gcIndex & 15] = v; return;
    case 0x3B4: case 0x3D4: crtcIndex = v; return;
    case 0x3B5: case 0x3D5:
        if (crtcIndex >= 25) return;
        // Registers 0-7 are write-protected by bit 7 of register 0x11 (bit 4 of 7 stays writable).
        if ((crtc[0x11] & 0x80) && crtcIndex <= 7) {
            if (crtcIndex == 7) crtc[7] = uint8_t((crtc[7] & ~0x10) | (v & 0x10));
            return;
        }
        crtc[crtcIndex] = v;
        return;
    }
}

uint16_t Vga::dispiRead() {
    int i = dispiIndex;
    if (i > 10) return 0;
    if (i == DISPI_ENABLE && (dispi[DISPI_ENABLE] & 2)) {}
    if ((dispi[DISPI_ENABLE] & 2) && (i == DISPI_XRES || i == DISPI_YRES || i == DISPI_BPP)) {
        // GETCAPS: report the maximums.
        if (i == DISPI_XRES) return MAX_W;
        if (i == DISPI_YRES) return MAX_H;
        return 32;
    }
    return dispi[i];
}

void Vga::dispiWrite(uint16_t v) {
    int i = dispiIndex;
    switch (i) {
    case DISPI_ID: if (v >= 0xB0C0 && v <= 0xB0C5) dispi[0] = v; return;
    case DISPI_XRES: case DISPI_YRES: case DISPI_BPP:
        if (dispi[DISPI_ENABLE] & 1) return;
        if (i == DISPI_BPP && v == 0) v = 8;
        dispi[i] = v;
        return;
    case DISPI_ENABLE: {
        bool was = dispi[DISPI_ENABLE] & 1;
        dispi[DISPI_ENABLE] = v;
        if ((v & 1) && !was) {
            int bpp = dispi[DISPI_BPP];
            if (dispi[DISPI_XRES] > MAX_W) dispi[DISPI_XRES] = MAX_W;
            if (dispi[DISPI_YRES] > MAX_H) dispi[DISPI_YRES] = MAX_H;
            dispi[DISPI_VIRT_WIDTH] = dispi[DISPI_XRES];
            dispi[DISPI_VIRT_HEIGHT] = uint16_t(std::min<uint32_t>(65535, VRAM_SIZE / std::max(1u, uint32_t(dispi[DISPI_XRES]) * ((bpp + 7) / 8))));
            dispi[DISPI_X_OFFSET] = dispi[DISPI_Y_OFFSET] = 0;
            if (!(v & 0x80)) std::fill(mem.begin(), mem.begin() + std::min<size_t>(VRAM_SIZE, size_t(dispi[DISPI_XRES]) * dispi[DISPI_YRES] * 4), 0);
            // Like QEMU: graphics mode, chain-4 memory, 64K window at A0000.
            gc[6] = uint8_t((gc[6] & ~0x0C) | 0x05);
            seq[4] |= 0x08;
            attr[0x10] |= 0x01;
            bankChanged = true;
        }
        if (!(v & 1) && was) bankChanged = true;
        return;
    }
    case DISPI_BANK:
        if (uint32_t(v) << 16 < VRAM_SIZE) { dispi[DISPI_BANK] = v; bankChanged = true; }
        return;
    case DISPI_VIRT_WIDTH: {
        int bpp = std::max(1, (dispi[DISPI_BPP] + 7) / 8);
        if (v < dispi[DISPI_XRES]) v = dispi[DISPI_XRES];
        dispi[DISPI_VIRT_WIDTH] = v;
        dispi[DISPI_VIRT_HEIGHT] = uint16_t(std::min<uint32_t>(65535, VRAM_SIZE / (uint32_t(v) * bpp)));
        return;
    }
    case DISPI_X_OFFSET: case DISPI_Y_OFFSET: dispi[i] = v; return;
    default: return;
    }
}

// ---------------------------------------------------------------- memory

int Vga::mapOffset(uint32_t addr, uint32_t& off) const {
    switch ((gc[6] >> 2) & 3) {
    case 0: off = addr - 0xA0000; return 1;
    case 1: if (addr >= 0xB0000) return 0; off = addr - 0xA0000; return 1;
    case 2: if (addr < 0xB0000 || addr >= 0xB8000) return 0; off = addr - 0xB0000; return 1;
    default: if (addr < 0xB8000) return 0; off = addr - 0xB8000; return 1;
    }
}

uint8_t* Vga::bankedPage(uint32_t addr) {
    if (!vbeEnabled() || addr < 0xA0000 || addr >= 0xB0000) return nullptr;
    uint32_t off = (uint32_t(dispi[DISPI_BANK]) << 16) + (addr - 0xA0000);
    if (off + 4096 > VRAM_SIZE) return nullptr;
    return mem.data() + (off & ~0xFFFu);
}

uint8_t Vga::memRead(uint32_t addr) {
    if (vbeEnabled()) {
        if (addr >= 0xB0000) return 0xFF;
        uint32_t off = (uint32_t(dispi[DISPI_BANK]) << 16) + (addr - 0xA0000);
        return off < VRAM_SIZE ? mem[off] : 0xFF;
    }
    uint32_t off;
    if (!mapOffset(addr, off)) return 0xFF;
    uint32_t p;
    if (seq[4] & 0x08) {            // chain 4
        p = off & 3; off &= ~3u;
    } else if (!(seq[4] & 0x04)) {  // odd/even
        p = (off & 1) | (gc[4] & 2); off &= ~1u;
        if (!(gc[6] & 2)) {}
    } else p = gc[4] & 3;
    off &= planeOffsetMask;
    const uint8_t* q = &mem[size_t(off) * 4];
    latch[0] = q[0]; latch[1] = q[1]; latch[2] = q[2]; latch[3] = q[3];
    if (!(gc[5] & 0x08)) return latch[p & 3];
    // Read mode 1: colour compare.
    uint8_t res = 0;
    for (int b = 0; b < 8; b++) {
        bool match = true;
        for (int pl = 0; pl < 4; pl++) {
            if (!(gc[7] & (1 << pl))) continue;
            int bit = (latch[pl] >> b) & 1;
            if (bit != ((gc[2] >> pl) & 1)) { match = false; break; }
        }
        if (match) res |= uint8_t(1 << b);
    }
    return res;
}

void Vga::memWrite(uint32_t addr, uint8_t v) {
    if (vbeEnabled()) {
        if (addr >= 0xB0000) return;
        uint32_t off = (uint32_t(dispi[DISPI_BANK]) << 16) + (addr - 0xA0000);
        if (off < VRAM_SIZE) mem[off] = v;
        return;
    }
    uint32_t off;
    if (!mapOffset(addr, off)) return;
    uint8_t planes = seq[2] & 0x0F;
    if (seq[4] & 0x08) { planes &= uint8_t(1 << (off & 3)); off &= ~3u; }
    else if (!(seq[4] & 0x04)) { planes &= uint8_t((off & 1) ? 0x0A : 0x05); off &= ~1u; }
    off &= planeOffsetMask;
    if (!planes) return;
    uint8_t* q = &mem[size_t(off) * 4];
    if (!(gc[5] & 3) && gc[8] == 0xFF && !(gc[3] & 0x1F) && !(gc[1] & 15)) {     // the byte as it is, to the planes chosen
        static const uint32_t M[16] = { 0, 0xFF, 0xFF00, 0xFFFF, 0xFF0000, 0xFF00FF, 0xFFFF00, 0xFFFFFF, 0xFF000000, 0xFF0000FF, 0xFF00FF00, 0xFF00FFFF, 0xFFFF0000, 0xFFFF00FF, 0xFFFFFF00, 0xFFFFFFFF };
        uint8_t m[4]; uint32_t w, k = M[planes], x = v * 0x01010101u;
        for (int p = 0; p < 4; p++) m[p] = uint8_t(k >> (8 * p));
        memcpy(&k, m, 4); memcpy(&w, q, 4);
        w = (w & ~k) | (x & k);
        memcpy(q, &w, 4);
        return;
    }
    int wm = gc[5] & 3;
    uint8_t rot = gc[3] & 7, fn = (gc[3] >> 3) & 3;
    uint8_t mask = gc[8];
    uint8_t d[4];
    switch (wm) {
    case 0: {
        uint8_t x = uint8_t((v >> rot) | (v << (8 - rot)));
        for (int p = 0; p < 4; p++) d[p] = (gc[1] & (1 << p)) ? ((gc[0] & (1 << p)) ? 0xFF : 0) : x;
        break;
    }
    case 1:
        for (int p = 0; p < 4; p++) if (planes & (1 << p)) q[p] = latch[p];
        return;
    case 2:
        for (int p = 0; p < 4; p++) d[p] = (v & (1 << p)) ? 0xFF : 0;
        break;
    default: {
        uint8_t x = uint8_t((v >> rot) | (v << (8 - rot)));
        mask &= x;
        for (int p = 0; p < 4; p++) d[p] = (gc[0] & (1 << p)) ? 0xFF : 0;
        break;
    }
    }
    for (int p = 0; p < 4; p++) {
        if (!(planes & (1 << p))) continue;
        uint8_t r = d[p];
        if (wm != 1) {
            switch (fn) {
            case 1: r &= latch[p]; break;
            case 2: r |= latch[p]; break;
            case 3: r ^= latch[p]; break;
            default: break;
            }
        }
        q[p] = uint8_t((r & mask) | (latch[p] & ~mask));
    }
}

// ---------------------------------------------------------------- frame setup

void Vga::beginFrame() {
    frameCount++;
    blinkOn = (frameCount & 32) != 0;
    cursorOn = (frameCount & 16) != 0;
    if (vbeEnabled()) {
        kind = VBE;
        outW = std::max(1, std::min<int>(dispi[DISPI_XRES], MAX_W));
        outH = std::max(1, std::min<int>(dispi[DISPI_YRES], MAX_H));
        visibleLines = outH;
        totalLines = outH + std::max(20, outH / 20);
        vrStart = outH + 2; vrEnd = vrStart + 3;
        lineSeconds = 1.0 / (60.0 * totalLines);
        hDisplayFraction = 0.8;
        rep = 1;
        aspect = (4.0 / 3.0) / (double(outW) / outH);
        if (outW * 3 > outH * 5 || outW * 3 < outH * 3) aspect = 1.0;
        return;
    }
    int htotal = crtc[0] + (ega ? 2 : 5);
    int hdisp = crtc[1] + 1;
    int ov = ega ? (crtc[7] & 0x1F) : crtc[7];        // the EGA has no ninth bits
    int vtotal = (crtc[6] | ((ov & 1) << 8) | ((ov & 0x20) << 4)) + 2;
    int vdisp = (crtc[0x12] | ((ov & 2) << 7) | ((ov & 0x40) << 3)) + 1;
    int vrs = crtc[0x10] | ((ov & 4) << 6) | ((ov & 0x80) << 2);
    int vre = (vrs & ~15) | (crtc[0x11] & 15);
    if (vre <= vrs) vre += 16;
    bool text = !(attr[0x10] & 1);
    charW = text ? ((seq[1] & 1) ? 8 : 9) : 8;
    int dots = charW * ((seq[1] & 8) ? 2 : 1);
    double clock = ega ? (((misc >> 2) & 3) == 1 ? 16.257e6 : 14.318e6)
                       : ((misc >> 2) & 3) == 1 ? 28.322e6 : 25.175e6;
    if (htotal < hdisp + 2 || htotal > 400) htotal = hdisp + 20;
    if (vtotal < vdisp + 2 || vtotal > 2048) vtotal = vdisp + 49;
    if (vdisp < 50 || vdisp > 1200) vdisp = 400;
    totalLines = vtotal;
    visibleLines = vdisp;
    vrStart = std::min(vrs, vtotal - 1); vrEnd = std::min(vre, vtotal);
    if (vrStart < vdisp) { vrStart = vdisp + 2; vrEnd = vrStart + 2; }
    lineSeconds = htotal * dots / clock;
    if (lineSeconds < 10e-6 || lineSeconds > 100e-6) lineSeconds = 31.778e-6;
    hDisplayFraction = double(hdisp) / htotal;
    hChars = std::min(hdisp, 200);
    int msl = crtc[9] & 31;
    bool dbl = !ega && (crtc[9] & 0x80) != 0;
    if (ega) {
        // The monitor tells the modes apart: 200 lines take RGBI (with the
        // monitor's brown), 350 lines the full rgbRGB.
        bool lo = vdisp <= 260;
        for (int i = 0; i < 64; i++) {
            int r, g, b;
            if (lo) {
                int in = (i & 0x10) ? 1 : 0;
                r = ((i & 4) ? 2 : 0) + in; g = ((i & 2) ? 2 : 0) + in; b = ((i & 1) ? 2 : 0) + in;
                if ((i & 0x17) == 6) g = 1;
            } else {
                r = ((i & 4) ? 2 : 0) + ((i & 0x20) ? 1 : 0);
                g = ((i & 2) ? 2 : 0) + ((i & 0x10) ? 1 : 0);
                b = ((i & 1) ? 2 : 0) + ((i & 0x08) ? 1 : 0);
            }
            palette[i] = 0xFF000000u | uint32_t(r * 0x55) << 16 | uint32_t(g * 0x55) << 8 | uint32_t(b * 0x55);
        }
    }
    if (text) {
        kind = TEXT;
        charH = msl + 1;
        rep = dbl ? 2 : 1;
        outW = hChars * charW;
        outH = vdisp / rep;
    } else {
        if (gc[5] & 0x40) kind = CHUNKY;
        else if (gc[5] & 0x20) kind = CGA4;
        else kind = PLANAR;
        bool subst = !(crtc[0x17] & 1) || !(crtc[0x17] & 2);
        rep = (dbl ? 2 : 1) * (subst ? 1 : (msl + 1));
        outW = kind == CHUNKY ? hChars * 4 : hChars * 8;
        outH = vdisp / std::max(1, rep);
    }
    outW = std::max(8, std::min(outW, limitW));
    outH = std::max(8, std::min(outH, limitH));
    aspect = (4.0 / 3.0) / (double(outW) / outH);
}

uint32_t Vga::memAddr(uint32_t ma, int rowScan) const {
    uint32_t a;
    if (crtc[0x14] & 0x40) a = (ma << 2) | ((ma >> 14) & 3);
    else if (!(crtc[0x17] & 0x40)) a = (ma << 1) | ((ma >> ((crtc[0x17] & 0x20) ? 15 : 13)) & 1);
    else a = ma;
    if (!(crtc[0x17] & 1)) a = (a & ~0x2000u) | ((rowScan & 1) << 13);
    if (!(crtc[0x17] & 2)) a = (a & ~0x4000u) | ((rowScan & 2) << 13);
    return a & displayMask;
}

uint32_t Vga::colour(int index) const {
    uint8_t p = attr[index & 15];
    int c;
    if (ega) return palette[p & 0x3F];
    if (attr[0x10] & 0x80) c = (p & 0x0F) | ((attr[0x14] & 0x0F) << 4);
    else c = (p & 0x3F) | ((attr[0x14] & 0x0C) << 4);
    return palette[c & dacMask];
}

// ---------------------------------------------------------------- rendering

void Vga::renderLine(int y) {
    if (y < 0 || y >= visibleLines) return;
    if (rep > 1 && (y % rep) != 0) return;
    int oy = y / rep;
    if (oy >= outH) return;
    uint32_t* line = &fb[size_t(oy) * outW];
    if (seq[1] & 0x20) { std::fill(line, line + outW, 0xFF000000u); return; }   // screen off
    switch (kind) {
    case TEXT: renderText(y, line); break;
    case VBE: renderVbe(oy, line); break;
    default: renderGraphics(y, line); break;
    }
}

void Vga::renderText(int y, uint32_t* line) {
    int lc = crtc[0x18] | ((crtc[7] & 0x10) << 4) | ((crtc[9] & 0x40) << 3);
    uint32_t start = displayStart();
    int yy = y / ((crtc[9] & 0x80) ? 2 : 1);
    if (y > lc) { start = 0; yy = (y - lc - 1) / ((crtc[9] & 0x80) ? 2 : 1); }
    int row = yy / charH, scan = yy % charH;
    uint32_t rowStart = start + uint32_t(row) * displayPitch();
    uint32_t cursor = (uint32_t(crtc[0x0E]) << 8) | crtc[0x0F];
    int cs = crtc[0x0A] & 31, ce = crtc[0x0B] & 31;
    bool cursorShown = !(crtc[0x0A] & 0x20) && cursorOn && scan >= cs && scan <= ce;
    int sel = seq[3];
    uint32_t mapA = uint32_t(((sel >> 5) & 1) | ((sel >> 1) & 6)) , mapB = uint32_t(((sel >> 4) & 1) | ((sel << 1) & 6));
    auto fontBase = [](uint32_t m) { static const uint32_t b[8] = { 0, 0x4000, 0x8000, 0xC000, 0x2000, 0x6000, 0xA000, 0xE000 }; return b[m & 7]; };
    uint32_t baseA = fontBase(mapA), baseB = fontBase(mapB);
    bool blinkMode = (attr[0x10] & 0x08) != 0;
    bool lineGfx = (attr[0x10] & 0x04) != 0;
    int pan = attr[0x13] & 15;
    if (charW == 9) pan = pan >= 8 ? 0 : pan + 1; else pan &= 7;
    if ((attr[0x10] & 0x20) && y > lc) pan = 0;
    int x = -pan;
    for (int col = 0; col <= hChars && x < outW; col++) {
        uint32_t ma = rowStart + uint32_t(col);
        uint32_t a = memAddr(ma, scan);
        uint8_t ch = mem[size_t(a) * 4 + 0];
        uint8_t at = mem[size_t(a) * 4 + 1];
        uint32_t fbase = (at & 0x08) ? baseB : baseA;
        uint8_t bits = mem[size_t(fbase + uint32_t(ch) * 32 + uint32_t(scan)) * 4 + 2];
        int fg = at & 15, bg = at >> 4;
        if (blinkMode) { bg &= 7; if ((at & 0x80) && !blinkOn) fg = bg; }
        if (cursorShown && ma == cursor) bits = 0xFF;
        uint32_t cf = colour(fg), cb = colour(bg);
        for (int i = 0; i < charW; i++, x++) {
            if (x < 0 || x >= outW) continue;
            bool on;
            if (i < 8) on = (bits >> (7 - i)) & 1;
            else on = lineGfx && ch >= 0xC0 && ch <= 0xDF ? (bits & 1) : false;
            if (i == 8 && cursorShown && ma == cursor) on = true;
            line[x] = on ? cf : cb;
        }
    }
}

void Vga::renderGraphics(int y, uint32_t* line) {
    int lc = crtc[0x18] | ((crtc[7] & 0x10) << 4) | ((crtc[9] & 0x40) << 3);
    uint32_t start = displayStart();
    int yy = y;
    bool split = y > lc;
    if (split) { start = 0; yy = y - lc - 1; }
    int dbl = (crtc[9] & 0x80) ? 2 : 1;
    int msl = (crtc[9] & 31) + 1;
    yy /= dbl;
    int row = yy / msl, scan = yy % msl;
    uint32_t rowStart = start + uint32_t(row) * displayPitch();
    int pan = attr[0x13] & 7;
    if ((attr[0x10] & 0x20) && split) pan = 0;
    uint8_t enable = attr[0x12] & 0x0F;
    if (kind == CHUNKY) {
        pan >>= 1;
        int x = -pan;
        for (int col = 0; col <= hChars && x < outW; col++) {
            uint32_t a = memAddr(rowStart + uint32_t(col), scan);
            const uint8_t* q = &mem[size_t(a) * 4];
            for (int p = 0; p < 4; p++, x++) if (x >= 0 && x < outW) line[x] = palette[q[p] & dacMask];
        }
        return;
    }
    int x = -pan;
    for (int col = 0; col <= hChars && x < outW; col++) {
        uint32_t a = memAddr(rowStart + uint32_t(col), scan);
        const uint8_t* q = &mem[size_t(a) * 4];
        if (kind == CGA4) {
            for (int i = 0; i < 8; i++, x++) {
                if (x < 0 || x >= outW) continue;
                uint8_t b = i < 4 ? q[0] : q[1];
                int sh = 6 - 2 * (i & 3);
                int c = (b >> sh) & 3;
                uint8_t b2 = i < 4 ? q[2] : q[3];
                c |= ((b2 >> sh) & 3) << 2;
                line[x] = colour(c & enable);
            }
        } else {
            for (int i = 0; i < 8; i++, x++) {
                if (x < 0 || x >= outW) continue;
                int b = 7 - i;
                int c = ((q[0] >> b) & 1) | (((q[1] >> b) & 1) << 1) | (((q[2] >> b) & 1) << 2) | (((q[3] >> b) & 1) << 3);
                line[x] = colour(c & enable);
            }
        }
    }
}

void Vga::renderVbe(int y, uint32_t* line) {
    int bpp = dispi[DISPI_BPP];
    int bytes = (bpp + 7) / 8;
    uint32_t stride = uint32_t(dispi[DISPI_VIRT_WIDTH]) * (bpp == 4 ? 1 : bytes);
    if (bpp == 4) stride = dispi[DISPI_VIRT_WIDTH] / 2;
    uint64_t base = uint64_t(dispi[DISPI_Y_OFFSET] + y) * stride + uint64_t(dispi[DISPI_X_OFFSET]) * bytes;
    const uint8_t* p = mem.data();
    for (int x = 0; x < outW; x++) {
        uint64_t o = base + uint64_t(x) * bytes;
        if (o + bytes > VRAM_SIZE) { line[x] = 0xFF000000u; continue; }
        switch (bpp) {
        case 8: line[x] = palette[p[o] & dacMask]; break;
        case 15: { uint16_t v = uint16_t(p[o] | (p[o + 1] << 8));
            uint32_t r = (v >> 10) & 31, g = (v >> 5) & 31, b = v & 31;
            line[x] = 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 3) | (g >> 2)) << 8) | ((b << 3) | (b >> 2)); break; }
        case 16: { uint16_t v = uint16_t(p[o] | (p[o + 1] << 8));
            uint32_t r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
            line[x] = 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2)); break; }
        case 24: line[x] = 0xFF000000u | (uint32_t(p[o + 2]) << 16) | (uint32_t(p[o + 1]) << 8) | p[o]; break;
        case 32: line[x] = 0xFF000000u | (uint32_t(p[o + 2]) << 16) | (uint32_t(p[o + 1]) << 8) | p[o]; break;
        default: line[x] = 0xFF000000u; break;
        }
    }
}

void Vga::serialize(StateIO& s) {
    s.sparse(mem.data(), mem.size());
    s.v(misc); s.v(seqIndex); s.arr(seq); s.v(crtcIndex); s.arr(crtc); s.v(gcIndex); s.arr(gc);
    s.v(attrIndex); s.arr(attr); s.v(attrFlip);
    s.v(dacMask); s.v(dacReadIndex); s.v(dacWriteIndex); s.v(dacState); s.v(dacComp);
    s.raw(dac, sizeof dac);
    s.v(featureCtl); s.arr(latch); s.arr(dispi); s.v(dispiIndex); s.v(frameCount);
    if (!s.saving) { for (int i = 0; i < 256; i++) dacUpdate(i); bankChanged = true; }
}
