// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sinclair's ZX Printer (and the Alphacom 32 and Timex printers that copied
// it), on port FBh of the ZX81 and the Spectrum: 256 dots a line on 4-inch
// paper, burnt by a stylus the ROM switches as the encoder says each dot
// position comes by. Here the paper is the shared printer's (see printer.h).
//   in  FBh: bit 0 the encoder (high: ready for the next dot), bit 6 low: a
//            printer is there, bit 7 high at the start of a line
//   out FBh: bit 7 the stylus for the dot, bit 2 high stops the motor, bit 1 slow
#pragma once
#include "printer.h"
#include <cstring>

struct ZxPrinter {
    Printer* paper = nullptr;
    int col = -1;                 // the dot the stylus is at, -1 waiting for a line to start
    int returning = 0;            // looks until the next line starts
    bool motor = false;
    uint8_t row[256] = {};

    // (The ROMs write to the port while they wait for a line to start, with
    // whatever is in A, so the motor bit can't be trusted then: here the paper
    // is always ready for the next line, and only whole lines of 256 dots print.)
    uint8_t in() {
        if (col < 0 && returning > 0) { returning--; return 0x3F; }   // the stylus on its way back
        if (col < 0) { col = 0; memset(row, 0, sizeof row); return uint8_t(0x80 | 0x3F); }   // a line starts
        return 0x3F;                                      // ready for the dot
    }
    void out(uint8_t v) {
        motor = !(v & 0x04);
        if (col < 0) return;                              // (waiting for the line: no dot)
        row[col] = v & 0x80;
        if (++col == 256) finishLine();
    }
    void finishLine() {
        if (paper) paper->rasterRow(row, 256, 4 * 72.0);
        col = -1;
        returning = 4;
    }
};
