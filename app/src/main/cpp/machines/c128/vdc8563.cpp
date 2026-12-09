// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "vdc8563.h"
#include <cstring>

namespace {
// RGBI colours.
const uint32_t RGBI[16] = {0xFF000000, 0xFF555555, 0xFF0000AA, 0xFF5555FF, 0xFF00AA00, 0xFF55FF55, 0xFF00AAAA, 0xFF55FFFF,
                           0xFFAA0000, 0xFFFF5555, 0xFFAA00AA, 0xFFFF55FF, 0xFFAA5500, 0xFFFFFF55, 0xFFAAAAAA, 0xFFFFFFFF};
}

void Vdc8563::reset() {
    memset(reg, 0, sizeof reg);
    reg[1] = 80; reg[6] = 25; reg[9] = 7; reg[22] = 0x78; reg[23] = 8; reg[26] = 0xF0; reg[28] = 0x20;
    sel = 0;
}

uint8_t Vdc8563::readData() {
    if (sel == 31) {
        uint16_t a = update();
        uint8_t v = ram[a & 0x3FFF];
        setUpdate(uint16_t(a + 1));
        return v;
    }
    if (sel < 37) return reg[sel];
    return 0xFF;
}

void Vdc8563::writeData(uint8_t v) {
    if (sel >= 37) return;
    if (sel == 31) {
        uint16_t a = update();
        ram[a & 0x3FFF] = v;
        reg[31] = v;
        setUpdate(uint16_t(a + 1));
        return;
    }
    reg[sel] = v;
    if (sel == 30) {
        // Block write: fill with the last data byte, or copy from the block start (R32/R33).
        int n = v ? v : 256;
        uint16_t a = update(), src = uint16_t((reg[32] << 8) | reg[33]);
        for (int i = 0; i < n; i++) {
            if (reg[24] & 0x80) { reg[31] = ram[src & 0x3FFF]; src++; }
            ram[a & 0x3FFF] = reg[31];
            a++;
        }
        setUpdate(a);
        if (reg[24] & 0x80) { reg[32] = uint8_t(src >> 8); reg[33] = uint8_t(src); }
    }
}

void Vdc8563::render(uint32_t* out, int stride, int w, int h, int frame) {
    int cols = reg[1] ? reg[1] : 80, rows = reg[6] ? reg[6] : 25;
    int charH = (reg[9] & 31) + 1;
    if (charH > 16) charH = 16;
    int charW = (reg[22] >> 4) + 1;
    if (charW > 8 || charW < 1) charW = 8;
    uint32_t bg = RGBI[reg[26] & 15], fgDefault = RGBI[reg[26] >> 4];
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) out[y * stride + x] = bg;
    int pw = cols * 8, ph = rows * charH;
    int ox = (w - pw) / 2, oy = (h - ph) / 2;
    if (ox < 0) ox = 0;
    if (oy < 0) oy = 0;
    bool bitmap = reg[25] & 0x80, attrs = reg[25] & 0x40, rvsAll = reg[24] & 0x40;
    uint16_t scr = screenStart(), atr = uint16_t((reg[20] << 8) | reg[21]);
    uint16_t chars = uint16_t((reg[28] & 0xE0) << 8);
    int cursor = (reg[14] << 8) | reg[15];
    int curMode = (reg[10] >> 5) & 3;
    bool curOn = curMode == 0 || (curMode == 2 && (frame & 16)) || (curMode == 3 && (frame & 32));
    int curStart = reg[10] & 31, curEnd = reg[11] & 31;
    bool blinkOn = frame & 32;
    for (int row = 0; row < rows; row++) {
        for (int line = 0; line < charH; line++) {
            int y = oy + row * charH + line;
            if (y >= h) break;
            uint32_t* o = out + y * stride + ox;
            for (int col = 0; col < cols && (col + 1) * 8 + ox <= w; col++) {
                int pos = row * cols + col;
                uint8_t a = attrs ? ram[(atr + pos) & 0x3FFF] : 0;
                uint32_t fg = attrs ? RGBI[a & 15] : fgDefault;
                uint8_t bits;
                if (bitmap) {
                    bits = ram[(scr + (row * charH + line) * cols + col) & 0x3FFF];
                } else {
                    uint8_t ch = ram[(scr + pos) & 0x3FFF];
                    int set = (a & 0x80) ? 0x1000 : 0;
                    bits = line < 16 ? ram[(chars + set + ch * 16 + line) & 0x3FFF] : 0;
                    if (charW < 8) bits &= uint8_t(0xFF << (8 - charW));
                    if ((a & 0x20) && line == (reg[29] & 31)) bits = 0xFF;          // underline
                    if ((a & 0x10) && !blinkOn) bits = 0;                             // blink
                    if (a & 0x40) bits = uint8_t(~bits);                              // reverse
                    if (pos == cursor - scr && curOn && line >= curStart && line <= curEnd) bits = uint8_t(~bits);
                }
                if (rvsAll) bits = uint8_t(~bits);
                for (int k = 0; k < 8; k++) o[col * 8 + k] = (bits & (0x80 >> k)) ? fg : bg;
            }
        }
    }
}

void Vdc8563::save(StateWriter& w) const {
    w.bytes(reg, sizeof reg);
    w.bytes(ram, sizeof ram);
    w.u8(sel);
}

void Vdc8563::load(StateReader& r) {
    r.bytes(reg, sizeof reg);
    r.bytes(ram, sizeof ram);
    sel = r.u8();
}
