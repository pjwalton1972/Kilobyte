// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Yamaha V9938 (MSX2) video processor, also standing in for the TMS9918A of
// the MSX1 (tms = true: 16K VRAM, eight registers, fixed palette).
// Modes: TEXT1/2, MULTICOLOR, GRAPHIC 1-7 (SCREEN 0-8), sprite modes 1 and 2,
// 512-colour palette, vertical scroll, line and frame interrupts, and the
// command engine (HMMC, YMMM, HMMM, HMMV, LMMC, LMCM, LMMM, LMMV, LINE, SRCH,
// PSET, POINT) completing at once, with CPU transfers through R44 / S7.
#pragma once
#include <cstdint>
#include "state.h"

class V9938 {
public:
    static constexpr int BORDER_X = 16;
    static constexpr int W = 512 + 2 * BORDER_X, H = 240;
    bool tms = false;
    bool noBitmap = false;      // the original TMS9918 (TI-99/4): no Graphics II bitmap mode

    void reset();
    uint8_t readData();
    void writeData(uint8_t v);
    uint8_t readStatus();
    void writeCtrl(uint8_t v);
    void writePalette(uint8_t v);
    void writeIndirect(uint8_t v);

    // Called once per scanline (0..312) with the line counted from the first displayed line.
    void scanline(int line);
    void endFrame();
    bool irq() const { return ((s[0] & 0x80) && (r[1] & 0x20)) || ((s[1] & 0x01) && (r[0] & 0x10)); }
    int activeLines() const { return (!tms && (r[9] & 0x80)) ? 212 : 192; }
    int topBorder() const { return (H - activeLines()) / 2; }

    uint32_t fb[W * H];

    void save(StateWriter& w) const;
    void load(StateReader& rd);

private:
    uint8_t vram[0x20000];
    uint8_t r[64] = {};
    uint8_t s[10] = {};
    uint16_t pal[16] = {};
    uint32_t palRgb[16] = {};
    uint32_t addr = 0;
    uint8_t latch = 0, buffer = 0;
    bool second = false, palSecond = false;
    uint8_t palLatch = 0;
    bool hrToggle = false;

    uint32_t vmask() const { return tms ? 0x3FFF : 0x1FFFF; }
    int mode() const;   // 0 TEXT1, 1 TEXT2, 2 MC, 3 G1, 4 G2, 5 G3, 6 G4, 7 G5, 8 G6, 9 G7
    void setReg(int n, uint8_t v);
    void updatePalette(int i);
    uint32_t colour(int c) const;
    uint32_t g7Colour(uint8_t b) const;
    void renderLine(int y, uint32_t* out);
    void sprites(int y, uint8_t* col, bool mode2);

    // Command engine
    int cmd = 0, lop = 0;
    int cx = 0, cy = 0, cnx = 0, cny = 0, cxStart = 0;   // CPU transfers in progress
    bool transfer = false;
    void command(uint8_t v);
    int cmdMode() const;                                  // 6..9 (G4..G7), else G7 layout
    int widthPx() const;
    int ppb() const;
    uint32_t pixAddr(int x, int y) const;
    uint8_t getPixel(int x, int y) const;
    void setPixel(int x, int y, uint8_t c, int op);
    uint8_t logic(uint8_t dst, uint8_t src, int op) const;
    void transferByte(uint8_t v);
    int nx() const { int n = r[40] | ((r[41] & 3) << 8); return n ? n : 512; }
    int ny() const { int n = r[42] | ((r[43] & 3) << 8); return n ? n : 1024; }
    int sx() const { return r[32] | ((r[33] & 1) << 8); }
    int sy() const { return r[34] | ((r[35] & 3) << 8); }
    int dx() const { return r[36] | ((r[37] & 1) << 8); }
    int dy() const { return r[38] | ((r[39] & 3) << 8); }
};
