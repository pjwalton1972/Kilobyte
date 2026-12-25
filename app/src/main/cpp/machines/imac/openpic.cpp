// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The OpenPIC interrupt controller as KeyLargo has it.
#include "imac.h"

// The indexes after the 64 sources: the 4 timers, then the 4 interprocessor interrupts.
void OpenPic::reset() {
    for (int i = 0; i < ALL; i++) { vpr[i] = 0x80000000u; dest[i] = i < SOURCES ? 0 : 1; level[i] = pending[i] = active[i] = false; }
    ctpr = 15; spurious = 0xFF; gcr = 0; tfrr = 4166666; stack.clear(); out = false;
    for (int i = 0; i < TIMERS; i++) { tbase[i] = 0x80000000u; tstart[i] = 0; }
}

int OpenPic::best() const {
    int b = -1, p = 0;
    for (int i = 0; i < ALL; i++) {
        if (!pending[i] || active[i] || (vpr[i] & 0x80000000u)) continue;
        const int q = int(vpr[i] >> 16 & 15);
        if (q > p) { p = q; b = i; }
    }
    return b;
}

void OpenPic::update() {
    const int b = best();
    const int p = b < 0 ? 0 : int(vpr[b] >> 16 & 15);
    out = b >= 0 && p > int(ctpr) && p > current();
}

void OpenPic::set(int src, bool on) {
    const bool levelSensed = src < SOURCES && (vpr[src] & 0x400000);
    if (level[src] == on && (!levelSensed || pending[src] == on)) return;
    if (levelSensed) pending[src] = on; else if (on && !level[src]) pending[src] = true;
    level[src] = on;
    update();
}

uint32_t OpenPic::ack() {
    const int b = best();
    if (b < 0 || int(vpr[b] >> 16 & 15) <= int(ctpr) || int(vpr[b] >> 16 & 15) <= current()) return spurious;
    active[b] = true; stack.push_back(uint8_t(b));
    if (!(b < SOURCES && (vpr[b] & 0x400000))) pending[b] = false;
    update();
    return vpr[b] & 0xFF;
}

void OpenPic::eoi() {
    if (stack.empty()) return;
    const int s = stack.back(); stack.pop_back();
    active[s] = false; update();
}

uint32_t OpenPic::read(uint32_t r, uint64_t ticks) {
    if (r >= 0x20000) r &= 0xFFF;
    if (r < 0x1000) {
        switch (r & 0xFF0) { case 0x80: return ctpr; case 0x90: return 0; case 0xA0: return ack(); default: return 0; }
    }
    auto source = [&](int i, bool d) { return d ? dest[i] : vpr[i] | (active[i] ? 0x40000000u : 0); };
    if (r >= 0x10000) { const int i = int(r - 0x10000) >> 5; return i < SOURCES ? source(i, r & 0x10) : 0; }
    if (r >= 0x1100 && r < 0x1200) {
        const int t = int(r - 0x1100) >> 6;
        switch (r & 0x30) {
        case 0: {
            if (tbase[t] & 0x80000000u) return tbase[t] & 0x7FFFFFFF;
            const uint64_t n = uint64_t(tbase[t] & 0x7FFFFFFF) + 1, d = ticks - tstart[t];
            return uint32_t(n - 1 - d % n) | (d / n & 1 ? 0x80000000u : 0);
        }
        case 0x10: return tbase[t];
        default: return source(SOURCES + t, r & 0x10);
        }
    }
    switch (r) {
    case 0x1000: return uint32_t(SOURCES - 1) << 16 | 2;
    case 0x1020: return gcr;
    case 0x10A0: case 0x10B0: case 0x10C0: case 0x10D0: return source(SOURCES + TIMERS + int(r - 0x10A0) / 16, false);
    case 0x10E0: return spurious; case 0x10F0: return tfrr;
    default: return 0;
    }
}

void OpenPic::write(uint32_t r, uint32_t v, uint64_t ticks) {
    if (r >= 0x20000) r &= 0xFFF;
    if (r < 0x1000) {
        switch (r & 0xFF0) {
        case 0x40: case 0x50: case 0x60: case 0x70: if (v & 1) { pending[SOURCES + TIMERS + ((r - 0x40) >> 4 & 3)] = true; update(); } return;
        case 0x80: ctpr = v & 15; update(); return;
        case 0xB0: eoi(); return;
        default: return;
        }
    }
    auto source = [&](int i, bool d) {
        if (d) { dest[i] = v & 1; return; }
        vpr[i] = v & (i < SOURCES ? 0x80CF00FFu : 0x800F00FFu);
        if (i < SOURCES && (v & 0x400000)) pending[i] = level[i];
        update();
    };
    if (r >= 0x10000) { const int i = int(r - 0x10000) >> 5; if (i < SOURCES) source(i, r & 0x10); return; }
    if (r >= 0x1100 && r < 0x1200) {
        const int t = int(r - 0x1100) >> 6;
        if ((r & 0x30) == 0x10) { if ((tbase[t] & 0x80000000u) && !(v & 0x80000000u)) tstart[t] = ticks; tbase[t] = v; }
        else if (r & 0x20) source(SOURCES + t, r & 0x10);
        return;
    }
    switch (r) {
    case 0x1020: if (v & 0x80000000u) reset(); else gcr = v; return;
    case 0x10A0: case 0x10B0: case 0x10C0: case 0x10D0: source(SOURCES + TIMERS + int(r - 0x10A0) / 16, false); return;
    case 0x10E0: spurious = v & 0xFF; return; case 0x10F0: tfrr = v; return;
    default: return;
    }
}

uint64_t OpenPic::next(uint64_t ticks) const {
    uint64_t n = ~0ull;
    for (int t = 0; t < TIMERS; t++) {
        if ((tbase[t] & 0x80000000u) || (vpr[SOURCES + t] & 0x80000000u)) continue;
        const uint64_t p = uint64_t(tbase[t] & 0x7FFFFFFF) + 1, at = tstart[t] + p;
        n = std::min(n, std::max(at, ticks));
    }
    return n;
}

void OpenPic::tick(uint64_t ticks) {
    for (int t = 0; t < TIMERS; t++) {
        if ((tbase[t] & 0x80000000u) || (vpr[SOURCES + t] & 0x80000000u)) continue;
        const uint64_t p = uint64_t(tbase[t] & 0x7FFFFFFF) + 1;
        if (ticks - tstart[t] >= p) { tstart[t] += (ticks - tstart[t]) / p * p; pending[SOURCES + t] = true; update(); }
    }
}

void OpenPic::serialize(StateIO& s) {
    s.arr(vpr); s.arr(dest); s.arr(level); s.arr(pending); s.arr(active); s.v(ctpr); s.v(spurious); s.v(gcr); s.v(tfrr); s.arr(tbase); s.arr(tstart);
    s.bytes(stack, ALL);
    if (!s.saving) { for (auto& i : stack) if (i >= ALL) i = 0; update(); }
}
