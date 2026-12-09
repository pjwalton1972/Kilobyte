// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Recording what a computer sends to its cassette: the times between level
// changes on the cassette output line, turned into tape files (.TZX/.CDT CSW
// blocks, Commodore .TAP).
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

struct TapeRecorder {
    bool active = false, level = false;
    int64_t lastT = 0;
    std::vector<uint32_t> pulses;           // clock ticks between changes
    bool firstLevel = false;                // the level before the first change

    void edge(bool lvl, int64_t t) {
        if (!active) { active = true; lastT = t; level = lvl; firstLevel = lvl; return; }
        if (lvl == level) return;
        pulses.push_back(uint32_t(std::min<int64_t>(std::max<int64_t>(t - lastT, 1), 0xFFFFFFFF)));
        lastT = t; level = lvl;
    }
    // A recording worth keeping (not just the line being set once).
    bool hasData() const { return pulses.size() > 64; }
    std::vector<uint32_t> take() { std::vector<uint32_t> p; p.swap(pulses); active = false; return p; }
};

namespace tapefile {

inline std::vector<uint8_t> tzxHeader() {
    return {'Z', 'X', 'T', 'a', 'p', 'e', '!', 0x1A, 1, 20};
}

inline void put32(std::vector<uint8_t>& o, uint32_t v) { for (int i = 0; i < 4; i++) o.push_back(uint8_t(v >> (8 * i))); }

// A TZX CSW recording block (ID 18), the pulses counted at `rate` per second.
inline void tzxAppendCsw(std::vector<uint8_t>& tzx, const std::vector<uint32_t>& pulses, uint32_t rate, uint16_t pauseMs = 1000) {
    std::vector<uint8_t> rle;
    for (uint32_t p : pulses) {
        if (p > 0 && p < 256) rle.push_back(uint8_t(p));
        else { rle.push_back(0); put32(rle, p); }
    }
    tzx.push_back(0x18);
    put32(tzx, uint32_t(10 + rle.size()));
    tzx.push_back(uint8_t(pauseMs)); tzx.push_back(uint8_t(pauseMs >> 8));
    tzx.push_back(uint8_t(rate)); tzx.push_back(uint8_t(rate >> 8)); tzx.push_back(uint8_t(rate >> 16));
    tzx.push_back(1);                                    // RLE
    put32(tzx, uint32_t(pulses.size()));
    tzx.insert(tzx.end(), rle.begin(), rle.end());
}

// Commodore .TAP (version 1): a value per full cycle of the signal, in
// clock cycles / 8 (0 + three bytes for long ones). `halfPulses` are the
// times between level changes, so cycles are pairs of them.
inline std::vector<uint8_t> cbmTapHeader(const char* machine = "C64-TAPE-RAW", uint8_t platform = 0) {
    std::vector<uint8_t> h(machine, machine + 12);
    h.push_back(1); h.push_back(platform); h.push_back(0); h.push_back(0);
    put32(h, 0);
    return h;
}

inline void cbmTapAppend(std::vector<uint8_t>& tap, const std::vector<uint32_t>& halfPulses, bool firstLevel) {
    // a cycle (as the KERNAL writes it) runs from one rising edge to the next
    size_t start = firstLevel ? 1 : 0;              // index of the first rising change
    for (size_t i = start + 1; i + 1 < halfPulses.size(); i += 2) {
        uint32_t c = halfPulses[i] + halfPulses[i + 1];
        uint32_t v = c / 8;
        if (v >= 1 && v < 256) tap.push_back(uint8_t(v));
        else { tap.push_back(0); tap.push_back(uint8_t(c)); tap.push_back(uint8_t(c >> 8)); tap.push_back(uint8_t(c >> 16)); }
    }
    // a pause after the recording (about a second at 1 MHz)
    tap.push_back(0); tap.push_back(0x40); tap.push_back(0x42); tap.push_back(0x0F);
    uint32_t n = uint32_t(tap.size() - 20);
    tap[16] = uint8_t(n); tap[17] = uint8_t(n >> 8); tap[18] = uint8_t(n >> 16); tap[19] = uint8_t(n >> 24);
}

}  // namespace tapefile
