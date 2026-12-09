// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "v9938.h"
#include <algorithm>
#include <cstring>

namespace {

const uint32_t TMS_PAL[16] = {
    0xFF000000, 0xFF000000, 0xFF21C842, 0xFF5EDC78, 0xFF5455ED, 0xFF7D76FC, 0xFFD4524D, 0xFF42EBF5,
    0xFFFC5554, 0xFFFF7978, 0xFFD4C154, 0xFFE6CE80, 0xFF21B03B, 0xFFC95BBA, 0xFFCCCCCC, 0xFFFFFFFF,
};
// The V9938's power-on palette (3-bit R, G, B), close to the TMS9918's colours.
const uint8_t DEFAULT_PAL[16][3] = {
    {0, 0, 0}, {0, 0, 0}, {1, 6, 1}, {3, 7, 3}, {1, 1, 7}, {2, 3, 7}, {5, 1, 1}, {2, 6, 7},
    {7, 1, 1}, {7, 3, 3}, {6, 6, 1}, {6, 6, 4}, {1, 4, 1}, {6, 2, 5}, {5, 5, 5}, {7, 7, 7},
};
inline uint32_t rgb3(int r, int g, int b) {
    return 0xFF000000u | uint32_t(r * 255 / 7) << 16 | uint32_t(g * 255 / 7) << 8 | uint32_t(b * 255 / 7);
}

}  // namespace

void V9938::reset() {
    memset(vram, 0, sizeof vram);
    memset(r, 0, sizeof r);
    memset(s, 0, sizeof s);
    for (int i = 0; i < 16; i++) {
        pal[i] = uint16_t(DEFAULT_PAL[i][0] << 6 | DEFAULT_PAL[i][1] << 3 | DEFAULT_PAL[i][2]);
        updatePalette(i);
    }
    addr = 0; latch = 0; buffer = 0; second = palSecond = false;
    transfer = false; cmd = 0;
    for (auto& p : fb) p = 0xFF000000;
}

void V9938::updatePalette(int i) {
    palRgb[i] = rgb3((pal[i] >> 6) & 7, (pal[i] >> 3) & 7, pal[i] & 7);
}

uint32_t V9938::colour(int c) const { return tms ? TMS_PAL[c & 15] : palRgb[c & 15]; }

uint32_t V9938::g7Colour(uint8_t b) const {
    static const int B2[4] = {0, 2, 4, 7};
    return rgb3((b >> 2) & 7, (b >> 5) & 7, B2[b & 3]);
}

int V9938::mode() const {
    int m1 = (r[1] >> 4) & 1, m2 = (r[1] >> 3) & 1, m3 = (r[0] >> 1) & 1;
    if (tms) return m1 ? 0 : m2 ? 2 : (m3 && !noBitmap) ? 4 : 3;
    int m = m1 | (m2 << 1) | ((r[0] << 1) & 0x1C);
    switch (m) {
        case 0x01: return 0;
        case 0x09: return 1;
        case 0x02: return 2;
        case 0x04: return 4;
        case 0x08: return 5;
        case 0x0C: return 6;
        case 0x10: return 7;
        case 0x14: return 8;
        case 0x1C: return 9;
        default: return 3;
    }
}

// ------------------------------------------------------------------ CPU ports

uint8_t V9938::readData() {
    uint8_t v = buffer;
    buffer = vram[addr];
    addr = (addr + 1) & vmask();
    if (!tms) r[14] = uint8_t((addr >> 14) & 7);
    second = false;
    return v;
}

void V9938::writeData(uint8_t v) {
    vram[addr] = v;
    buffer = v;
    addr = (addr + 1) & vmask();
    if (!tms) r[14] = uint8_t((addr >> 14) & 7);
    second = false;
}

void V9938::writeCtrl(uint8_t v) {
    if (!second) { latch = v; second = true; addr = (addr & ~0xFFu) | v; return; }
    second = false;
    if (v & 0x80) { setReg(v & (tms ? 7 : 0x3F), latch); return; }
    addr = ((tms ? 0 : (r[14] & 7)) << 14) | ((v & 0x3F) << 8) | latch;
    if (!(v & 0x40)) { buffer = vram[addr]; addr = (addr + 1) & vmask(); }
}

void V9938::setReg(int n, uint8_t v) {
    if (n >= 47) return;
    r[n] = v;
    switch (n) {
        case 14: addr = (addr & 0x3FFF) | ((v & 7) << 14); break;
        case 16: palSecond = false; break;
        case 44: if (transfer) transferByte(v); break;
        case 46: command(v); break;
    }
}

void V9938::writeIndirect(uint8_t v) {
    int n = r[17] & 0x3F;
    if (n != 17) setReg(n, v);
    if (!(r[17] & 0x80)) r[17] = uint8_t((r[17] & 0xC0) | ((n + 1) & 0x3F));
}

void V9938::writePalette(uint8_t v) {
    if (tms) return;
    if (!palSecond) { palLatch = v; palSecond = true; return; }
    int i = r[16] & 15;
    pal[i] = uint16_t(((palLatch >> 4) & 7) << 6 | (v & 7) << 3 | (palLatch & 7));
    updatePalette(i);
    r[16] = uint8_t((i + 1) & 15);
    palSecond = false;
}

uint8_t V9938::readStatus() {
    second = false;
    int n = tms ? 0 : (r[15] & 15);
    uint8_t v;
    switch (n) {
        case 0: v = s[0]; s[0] &= 0x1F; return v;
        case 1: v = uint8_t(s[1] & 0x01); s[1] &= ~1; return v;       // FH, ID 0 = V9938
        case 2:
            hrToggle = !hrToggle;
            return uint8_t(0x0C | (transfer ? 0x81 : 0) | (s[2] & 0x50) | (hrToggle ? 0x20 : 0));
        case 7:
            v = s[7];
            if (transfer && cmd == 0xA) {
                // LMCM: the next pixel is ready.
                cx++;
                if (cx >= cnx) { cx = 0; cy++; }
                if (cy >= cny) transfer = false;
                else {
                    int dix = (r[45] & 4) ? -1 : 1, diy = (r[45] & 8) ? -1 : 1;
                    s[7] = getPixel(sx() + cx * dix, sy() + cy * diy);
                }
            }
            return v;
        case 3: case 4: case 5: case 6: case 8: case 9: return s[n];
        default: return 0xFF;
    }
}

// ------------------------------------------------------------------ display

void V9938::sprites(int y, uint8_t* col, bool mode2) {
    bool big = r[1] & 2, mag = r[1] & 1;
    int h = (big ? 16 : 8) * (mag ? 2 : 1);
    uint32_t sat, ct = 0;
    int term, limit;
    if (mode2) {
        sat = (uint32_t((r[11] & 3)) << 15) | (uint32_t(r[5] & 0xFC) << 7);
        ct = sat - 0x200;
        term = 216; limit = 8;
    } else {
        sat = (tms ? 0 : (uint32_t(r[11] & 3) << 15)) | (uint32_t(r[5] & 0x7F) << 7);
        term = 208; limit = 4;
    }
    uint32_t pg = uint32_t(r[6] & (tms ? 7 : 0x3F)) << 11;
    uint8_t drawn[256] = {};
    int count = 0, last = 0;
    for (int i = 0; i < 32; i++) {
        const uint32_t a = (sat + i * 4) & vmask();
        last = i;
        if (vram[a] == term) break;
        int dy = (y - (vram[a] + 1)) & 0xFF;
        if (dy >= h) continue;
        if (++count > limit) {
            if (!(s[0] & 0x40)) s[0] = uint8_t((s[0] & 0xA0) | 0x40 | i);
            break;
        }
        int row = dy / (mag ? 2 : 1);
        int pat = big ? (vram[(a + 2) & vmask()] & 0xFC) : vram[(a + 2) & vmask()];
        uint8_t cb = mode2 ? vram[(ct + i * 16 + row) & vmask()] : vram[(a + 3) & vmask()];
        uint32_t pa = pg + pat * 8 + row;
        uint16_t bits = uint16_t(vram[pa & vmask()] << 8);
        if (big) bits |= vram[(pa + 16) & vmask()];
        int x0 = vram[(a + 1) & vmask()] - ((cb & 0x80) ? 32 : 0);
        int c = cb & 15;
        bool cc = mode2 && (cb & 0x40), ic = mode2 && (cb & 0x20);
        for (int k = 0; k < (big ? 16 : 8); k++) {
            if (!(bits & (0x8000 >> k))) continue;
            for (int m = 0; m < (mag ? 2 : 1); m++) {
                int x = x0 + k * (mag ? 2 : 1) + m;
                if (x < 0 || x > 255) continue;
                if (drawn[x]) {
                    if (cc) col[x] = uint8_t(0x80 | ((col[x] | c) & 15));
                    else if (!ic) s[0] |= 0x20;
                    continue;
                }
                if (cc) continue;                       // CC sprites only colour over earlier ones
                drawn[x] = 1;
                if (c || (r[8] & 0x20)) col[x] = uint8_t(0x80 | c);
            }
        }
    }
    if (!(s[0] & 0x40)) s[0] = uint8_t((s[0] & 0xE0) | last);
}

void V9938::renderLine(int y, uint32_t* out) {
    int m = mode();
    uint32_t bd = m == 9 ? g7Colour(r[7]) : colour(r[7] & 15);
    for (int x = 0; x < BORDER_X; x++) { out[x] = bd; out[W - 1 - x] = bd; }
    uint32_t* p = out + BORDER_X;
    if (!(r[1] & 0x40)) { for (int x = 0; x < 512; x++) p[x] = bd; return; }
    int vy = tms ? y : (y + r[23]) & 0xFF;
    uint8_t idx[512];
    int width = 256;
    bool tp = !tms && (r[8] & 0x20);
    auto put = [&](int x, uint8_t c) { idx[x] = c; };
    uint32_t vm = vmask();
    uint32_t nt = uint32_t(r[2] & (tms ? 0x0F : 0x7F)) << 10;
    switch (m) {
        case 0: {                                           // TEXT1: 40 x 24
            uint32_t pg = uint32_t(r[4] & (tms ? 7 : 0x3F)) << 11;
            uint8_t fg = r[7] >> 4;
            for (int x = 0; x < 256; x++) idx[x] = r[7] & 15;
            for (int c = 0; c < 40; c++) {
                uint8_t ch = vram[(nt + (vy >> 3) * 40 + c) & vm];
                uint8_t b = vram[(pg + ch * 8 + (vy & 7)) & vm];
                for (int k = 0; k < 6; k++) if (b & (0x80 >> k)) idx[8 + c * 6 + k] = fg;
            }
            break;
        }
        case 1: {                                           // TEXT2: 80 x 24 (26.5)
            width = 512;
            uint32_t nt2 = uint32_t(r[2] & 0x7C) << 10;
            uint32_t pg = uint32_t(r[4] & 0x3F) << 11;
            uint8_t fg = r[7] >> 4;
            for (int x = 0; x < 512; x++) idx[x] = r[7] & 15;
            for (int c = 0; c < 80; c++) {
                uint8_t ch = vram[(nt2 + (vy >> 3) * 80 + c) & vm];
                uint8_t b = vram[(pg + ch * 8 + (vy & 7)) & vm];
                for (int k = 0; k < 6; k++) if (b & (0x80 >> k)) idx[16 + c * 6 + k] = fg;
            }
            break;
        }
        case 2: {                                           // MULTICOLOR
            uint32_t pg = uint32_t(r[4] & (tms ? 7 : 0x3F)) << 11;
            for (int c = 0; c < 32; c++) {
                uint8_t ch = vram[(nt + (vy >> 3) * 32 + c) & vm];
                uint8_t b = vram[(pg + ch * 8 + ((vy >> 3) & 3) * 2 + ((vy >> 2) & 1)) & vm];
                for (int k = 0; k < 8; k++) put(c * 8 + k, k < 4 ? (b >> 4) : (b & 15));
            }
            break;
        }
        case 3: {                                           // GRAPHIC 1
            uint32_t pg = uint32_t(r[4] & (tms ? 7 : 0x3F)) << 11;
            uint32_t ct = (tms ? 0 : (uint32_t(r[10] & 7) << 14)) | (uint32_t(r[3]) << 6);
            for (int c = 0; c < 32; c++) {
                uint8_t ch = vram[(nt + (vy >> 3) * 32 + c) & vm];
                uint8_t b = vram[(pg + ch * 8 + (vy & 7)) & vm];
                uint8_t col = vram[(ct + (ch >> 3)) & vm];
                for (int k = 0; k < 8; k++) put(c * 8 + k, (b & (0x80 >> k)) ? (col >> 4) : (col & 15));
            }
            break;
        }
        case 4: case 5: {                                   // GRAPHIC 2 / 3
            uint32_t pgBase = uint32_t(r[4] & (tms ? 4 : 0x3C)) << 11;
            uint32_t ctBase = (tms ? 0 : (uint32_t(r[10] & 7) << 14)) | (uint32_t(r[3] & 0x80) << 6);
            int pgMask = ((r[4] & 3) << 8) | 0xFF, ctMask = ((r[3] & 0x7F) << 3) | 7;
            int third = (vy >> 6) << 8;
            for (int c = 0; c < 32; c++) {
                int ch = vram[(nt + (vy >> 3) * 32 + c) & vm] + third;
                uint8_t b = vram[(pgBase + (ch & pgMask) * 8 + (vy & 7)) & vm];
                uint8_t col = vram[(ctBase + (ch & ctMask) * 8 + (vy & 7)) & vm];
                for (int k = 0; k < 8; k++) put(c * 8 + k, (b & (0x80 >> k)) ? (col >> 4) : (col & 15));
            }
            break;
        }
        case 6: {                                           // GRAPHIC 4 (SCREEN 5): 256 x 16 colours
            uint32_t base = (uint32_t(r[2] & 0x60) << 10) + vy * 128;
            for (int x = 0; x < 128; x++) { uint8_t b = vram[(base + x) & vm]; idx[2 * x] = b >> 4; idx[2 * x + 1] = b & 15; }
            break;
        }
        case 7: {                                           // GRAPHIC 5 (SCREEN 6): 512 x 4 colours
            width = 512;
            uint32_t base = (uint32_t(r[2] & 0x60) << 10) + vy * 128;
            for (int x = 0; x < 128; x++) {
                uint8_t b = vram[(base + x) & vm];
                for (int k = 0; k < 4; k++) idx[4 * x + k] = (b >> (6 - 2 * k)) & 3;
            }
            break;
        }
        case 8: {                                           // GRAPHIC 6 (SCREEN 7): 512 x 16 colours
            width = 512;
            uint32_t base = (uint32_t(r[2] & 0x20) << 11) + vy * 256;
            for (int x = 0; x < 256; x++) { uint8_t b = vram[(base + x) & vm]; idx[2 * x] = b >> 4; idx[2 * x + 1] = b & 15; }
            break;
        }
        case 9: {                                           // GRAPHIC 7 (SCREEN 8): 256 x 256 colours
            uint32_t base = (uint32_t(r[2] & 0x20) << 11) + vy * 256;
            for (int x = 0; x < 256; x++) idx[x] = vram[(base + x) & vm];
            break;
        }
    }
    uint8_t sc[256] = {};
    bool spritesOn = m != 0 && m != 1 && !(!tms && (r[8] & 2));
    if (spritesOn) sprites(vy, sc, !tms && m >= 5);
    // Compose: 256-wide modes are doubled to fill the 512-pixel line.
    for (int x = 0; x < 512; x++) {
        int sx = x >> 1;
        if (spritesOn && sc[sx]) { p[x] = colour(sc[sx] & 15); continue; }
        int c = width == 512 ? idx[x] : idx[sx];
        if (m == 9) p[x] = g7Colour(uint8_t(c));
        else p[x] = (c || tp) ? colour(c) : bd;
    }
}

void V9938::scanline(int line) {
    int active = activeLines();
    if (line < active) renderLine(line, fb + (topBorder() + line) * W);
    if (!tms && line == ((r[19] - r[23]) & 0xFF)) s[1] |= 1;   // line interrupt
    if (line == active) { s[0] |= 0x80; s[2] |= 0x40; }            // frame interrupt, VR
    if (line == 0) s[2] &= ~0x40;
}

void V9938::endFrame() {
    int m = mode();
    uint32_t bd = m == 9 ? g7Colour(r[7]) : colour(r[7] & 15);
    int top = topBorder(), active = activeLines();
    for (int y = 0; y < H; y++) {
        if (y >= top && y < top + active) continue;
        for (int x = 0; x < W; x++) fb[y * W + x] = bd;
    }
}

// ------------------------------------------------------------------ command engine

int V9938::cmdMode() const { int m = mode(); return m >= 6 ? m : 9; }
int V9938::widthPx() const { int m = cmdMode(); return (m == 7 || m == 8) ? 512 : 256; }
int V9938::ppb() const { switch (cmdMode()) { case 6: return 2; case 7: return 4; case 8: return 2; default: return 1; } }

uint32_t V9938::pixAddr(int x, int y) const {
    int m = cmdMode();
    int bpl = (m == 6 || m == 7) ? 128 : 256;
    return (uint32_t(y & 1023) * bpl + uint32_t((x & (widthPx() - 1)) / ppb())) & 0x1FFFF;
}

uint8_t V9938::getPixel(int x, int y) const {
    uint8_t b = vram[pixAddr(x, y)];
    switch (cmdMode()) {
        case 6: case 8: return (x & 1) ? (b & 15) : (b >> 4);
        case 7: return (b >> ((3 - (x & 3)) * 2)) & 3;
        default: return b;
    }
}

uint8_t V9938::logic(uint8_t dst, uint8_t src, int op) const {
    switch (op & 7) {
        case 0: return src;
        case 1: return dst & src;
        case 2: return dst | src;
        case 3: return dst ^ src;
        case 4: return uint8_t(~src);
        default: return src;
    }
}

void V9938::setPixel(int x, int y, uint8_t c, int op) {
    int m = cmdMode();
    uint8_t mask = m == 9 ? 0xFF : m == 7 ? 3 : 15;
    c &= mask;
    if ((op & 8) && c == 0) return;
    uint32_t a = pixAddr(x, y);
    uint8_t v = logic(getPixel(x, y), c, op) & mask;
    uint8_t& b = vram[a];
    switch (m) {
        case 6: case 8: b = (x & 1) ? uint8_t((b & 0xF0) | v) : uint8_t((b & 0x0F) | (v << 4)); break;
        case 7: { int sh = (3 - (x & 3)) * 2; b = uint8_t((b & ~(3 << sh)) | (v << sh)); break; }
        default: b = v; break;
    }
}

void V9938::transferByte(uint8_t v) {
    int dix = (r[45] & 4) ? -1 : 1, diy = (r[45] & 8) ? -1 : 1;
    if (cmd == 0xB) setPixel(dx() + cx * dix, dy() + cy * diy, v, lop);
    else if (cmd == 0xF) {
        int p = ppb();
        vram[pixAddr(dx() + cx * dix * p, dy() + cy * diy)] = v;
    } else return;
    if (++cx >= cnx) { cx = 0; if (++cy >= cny) transfer = false; }
}

void V9938::command(uint8_t v) {
    cmd = v >> 4; lop = v & 15;
    int dix = (r[45] & 4) ? -1 : 1, diy = (r[45] & 8) ? -1 : 1;
    int p = ppb();
    transfer = false;
    switch (cmd) {
        case 0x4: s[7] = getPixel(sx(), sy()); break;                                  // POINT
        case 0x5: setPixel(dx(), dy(), r[44], lop); break;                             // PSET
        case 0x6: {                                                                    // SRCH
            int x = sx(), w = widthPx();
            bool found = false, eq = r[45] & 2;
            uint8_t want = r[44] & (cmdMode() == 9 ? 0xFF : cmdMode() == 7 ? 3 : 15);
            while (x >= 0 && x < w) {
                if ((getPixel(x, sy()) == want) != eq) { found = true; break; }
                x += dix;
            }
            s[2] = uint8_t((s[2] & ~0x10) | (found ? 0x10 : 0));
            s[8] = uint8_t(x); s[9] = uint8_t(0xFE | ((x >> 8) & 1));
            break;
        }
        case 0x7: {                                                                    // LINE
            int nl = r[40] | ((r[41] & 3) << 8), ns = r[42] | ((r[43] & 3) << 8);
            int x = dx(), y = dy();
            int acc = nl > 0 ? (nl - 1) >> 1 : 0;
            bool ymaj = r[45] & 1;
            for (int i = 0; i <= nl; i++) {
                setPixel(x, y, r[44], lop);
                if (ymaj) y += diy; else x += dix;
                acc -= ns;
                if (acc < 0) { acc += nl; if (ymaj) x += dix; else y += diy; }
            }
            break;
        }
        case 0x8:                                                                      // LMMV
            for (int y = 0; y < ny(); y++) for (int x = 0; x < nx(); x++) setPixel(dx() + x * dix, dy() + y * diy, r[44], lop);
            break;
        case 0x9:                                                                      // LMMM
            for (int y = 0; y < ny(); y++)
                for (int x = 0; x < nx(); x++)
                    setPixel(dx() + x * dix, dy() + y * diy, getPixel(sx() + x * dix, sy() + y * diy), lop);
            break;
        case 0xA:                                                                      // LMCM
            cnx = nx(); cny = ny(); cx = 0; cy = 0;
            s[7] = getPixel(sx(), sy());
            transfer = true;
            break;
        case 0xB:                                                                      // LMMC
            cnx = nx(); cny = ny(); cx = 0; cy = 0;
            transfer = true;
            transferByte(r[44]);
            break;
        case 0xC: {                                                                    // HMMV
            int nb = std::max(1, nx() / p);
            for (int y = 0; y < ny(); y++) for (int x = 0; x < nb; x++) vram[pixAddr(dx() + x * dix * p, dy() + y * diy)] = r[44];
            break;
        }
        case 0xD: {                                                                    // HMMM
            int nb = std::max(1, nx() / p);
            for (int y = 0; y < ny(); y++)
                for (int x = 0; x < nb; x++)
                    vram[pixAddr(dx() + x * dix * p, dy() + y * diy)] = vram[pixAddr(sx() + x * dix * p, sy() + y * diy)];
            break;
        }
        case 0xE: {                                                                    // YMMM
            int w = widthPx();
            int nb = dix > 0 ? (w - dx()) / p : dx() / p + 1;
            for (int y = 0; y < ny(); y++)
                for (int x = 0; x < nb; x++)
                    vram[pixAddr(dx() + x * dix * p, dy() + y * diy)] = vram[pixAddr(dx() + x * dix * p, sy() + y * diy)];
            break;
        }
        case 0xF:                                                                      // HMMC
            cnx = std::max(1, nx() / p); cny = ny(); cx = 0; cy = 0;
            transfer = true;
            transferByte(r[44]);
            break;
        default: break;                                                                // STOP
    }
    // Block commands leave DY (and SY) on the line after the last.
    if (cmd >= 0x8 && cmd != 0xA && cmd != 0xB && cmd != 0xF) {
        int ndy = dy() + ny() * diy, nsy = sy() + ny() * diy;
        r[38] = uint8_t(ndy); r[39] = uint8_t((ndy >> 8) & 3);
        if (cmd == 0x9 || cmd == 0xD || cmd == 0xE) { r[34] = uint8_t(nsy); r[35] = uint8_t((nsy >> 8) & 3); }
    }
}

// ------------------------------------------------------------------ state

void V9938::save(StateWriter& w) const {
    w.bytes(vram, tms ? 0x4000 : sizeof vram);
    w.bytes(r, sizeof r); w.bytes(s, sizeof s);
    for (auto p : pal) w.u16(p);
    w.u32(addr); w.u8(latch); w.u8(buffer); w.u8(second); w.u8(palSecond); w.u8(palLatch);
}

void V9938::load(StateReader& rd) {
    rd.bytes(vram, tms ? 0x4000 : sizeof vram);
    rd.bytes(r, sizeof r); rd.bytes(s, sizeof s);
    for (int i = 0; i < 16; i++) { pal[i] = rd.u16(); updatePalette(i); }
    addr = rd.u32(); latch = rd.u8(); buffer = rd.u8(); second = rd.u8(); palSecond = rd.u8(); palLatch = rd.u8();
    transfer = false;
}
