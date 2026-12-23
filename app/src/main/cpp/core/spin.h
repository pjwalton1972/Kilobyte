// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A second processor spends most of its time going round a short loop, asking
// its status register whether there's anything for it yet. Once it's back at
// the same instruction with the same registers, and nothing it can see has
// changed, every time round will be the same until something from outside
// changes: so whole times round can be counted off without being emulated.
#pragma once
#include <cstdint>
#include <cstring>

struct Spin {
    uint32_t changes = 0;               // counts everything that changes: memory, the registers between the two sides
    bool asked = false;                 // the instruction read a status register
    bool on = false;                    // going round
    int period = 0;                     // clocks for once round
    uint8_t counted = 0;                // what once round adds to a register that only counts (the Z80's R)

    void forget() { changes++; on = have = false; }
    // After an instruction that took this many clocks; regs(p) puts the program
    // counter (4 bytes) then all the other registers at p, and returns how many bytes.
    template <class F> bool after(int clocks, uint32_t seen, uint8_t counter, F regs) {
        if (on) { asked = false; return false; }
        elapsed += clocks;
        if (!asked) return false;
        asked = false;
        uint8_t now[MOST];
        int n = regs(now);
        if (have && at == seen && elapsed < 2000) {
            if (memcmp(now, was, 4)) return false;               // (somewhere else in the loop, perhaps)
            if (!memcmp(now, was, size_t(n))) { period = elapsed; counted = uint8_t(counter - counterWas); on = period > 0; return on; }
        }
        memcpy(was, now, size_t(n));
        have = true; at = seen; elapsed = 0; counterWas = counter;
        return false;
    }
    bool still(uint32_t seen) const { return on && at == seen; }
    // How many whole times round fit, leaving something to do.
    int rounds(int budget) const { return budget > period ? (budget - 1) / period : 0; }

private:
    static constexpr int MOST = 160;
    uint8_t was[MOST] = {};
    uint32_t at = 0;
    int elapsed = 0;
    uint8_t counterWas = 0;
    bool have = false;
};
