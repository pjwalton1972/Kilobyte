// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A BBC Micro's Mode 7 screen as 25 lines of text, and the cursor's row:
// the consoles of the servers that run on an emulated BBC.
#pragma once
#include "../../app/src/main/cpp/machines/bbc/bbc.h"
#include <string>
#include <vector>

inline std::vector<std::string> mode7Text(Bbc& b, int* cursorRow = nullptr) {
    const uint8_t* c6 = b.crtcForTest();
    auto addr = [](int hi, int lo) { return ((((hi & 0x3F) ^ 0x20) + 0x74) << 8 | lo) & 0xFFFF; };
    int start = addr(c6[12], c6[13]), cur = addr(c6[14], c6[15]);
    if (cursorRow) {
        int off = cur - start;
        if (off < 0) off += 0x400;
        *cursorRow = off / 40 < 25 ? off / 40 : 24;
    }
    std::vector<std::string> lines;
    for (int y = 0; y < 25; y++) {
        std::string ln;
        for (int x = 0; x < 40; x++) {
            int ad = start + y * 40 + x;
            if (ad >= 0x8000) ad -= 0x400;
            int c = b.peek(uint16_t(ad)) & 0x7F;
            ln += c >= 32 && c < 127 ? char(c) : ' ';
        }
        ln.erase(ln.find_last_not_of(' ') + 1);
        lines.push_back(ln);
    }
    return lines;
}
