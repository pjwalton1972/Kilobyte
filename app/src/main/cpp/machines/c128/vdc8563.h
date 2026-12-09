// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// MOS 8563 VDC: the Commodore 128's 80-column video chip, with 16K of its own
// RAM reached through an address/data register pair ($D600/$D601).
// Text (with attributes, blink, underline, reverse, two character sets) and
// bitmap modes, the hardware cursor, and the block fill / copy engine.
#pragma once
#include <cstdint>
#include "../../core/state.h"

class Vdc8563 {
public:
    void reset();
    uint8_t readStatus() const { return uint8_t(0x80 | (vblank ? 0x20 : 0) | 0x02); }
    void writeAddress(uint8_t v) { sel = v & 0x3F; }
    uint8_t readData();
    void writeData(uint8_t v);
    void setVblank(bool on) { vblank = on; }
    // Draws the screen into out (stride pixels per line), w x h pixels, picture centred.
    void render(uint32_t* out, int stride, int w, int h, int frame);
    uint8_t peekRam(uint16_t a) const { return ram[a & 0x3FFF]; }
    uint16_t screenStart() const { return uint16_t((reg[12] << 8) | reg[13]); }
    void save(StateWriter& w) const;
    void load(StateReader& r);

private:
    uint8_t reg[64] = {};
    uint8_t ram[0x4000] = {};
    uint8_t sel = 0;
    bool vblank = false;
    uint16_t update() const { return uint16_t((reg[18] << 8) | reg[19]); }
    void setUpdate(uint16_t a) { reg[18] = uint8_t(a >> 8); reg[19] = uint8_t(a); }
};
