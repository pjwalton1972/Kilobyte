// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// AmigaDOS tracks and MFM cells (see amigamfm.h).
#include "amigamfm.h"
#include <cstring>

namespace amigamfm {

namespace {
constexpr uint32_t DATA = 0x55555555;
constexpr size_t LONGS_AFTER_SYNC = 2 + 8 + 2 + 2 + 256;       // info, label, two checksums, data
}

void decode(const Cells& c, int tr, Track& t) {
    auto lng = [&](size_t p) { uint32_t v = 0; for (int i = 0; i < 32; i++) v = v << 1 | c[p + size_t(i)]; return v; };
    uint32_t sr = 0;
    for (size_t i = 0; i < c.size(); i++) {
        sr = sr << 1 | c[i];
        if (sr != 0x44894489) continue;
        const size_t p = i + 1;
        if (p + LONGS_AFTER_SYNC * 32 > c.size()) return;
        auto at = [&](size_t n) { return lng(p + n * 32) & DATA; };
        auto pair = [&](size_t n) { return at(n) << 1 | at(n + 1); };
        uint32_t sum = 0;
        for (size_t n = 0; n < 10; n++) sum ^= at(n);
        if (sum != pair(10)) continue;
        const uint32_t info = pair(0);
        const int s = (info >> 8) & 0xFF;
        if (info >> 24 != 0xFF || s >= Track::SECTORS) continue;
        if (int((info >> 16) & 0xFF) != tr) { t.others++; continue; }
        if (t.ok[s]) continue;
        uint8_t data[512];
        sum = 0;
        for (size_t k = 0; k < 128; k++) {
            const uint32_t o = at(14 + k), e = at(14 + 128 + k), v = o << 1 | e;
            sum ^= o ^ e;
            for (int b = 0; b < 4; b++) data[k * 4 + size_t(b)] = uint8_t(v >> (24 - 8 * b));
        }
        const bool good = sum == pair(12);
        t.found[s] = true;
        t.ok[s] = good;
        memcpy(t.data[s], data, 512);
        for (size_t k = 0; k < 4; k++) {
            const uint32_t v = at(2 + k) << 1 | at(6 + k);
            for (int b = 0; b < 4; b++) t.label[s][k * 4 + size_t(b)] = uint8_t(v >> (24 - 8 * b));
        }
    }
}

Cells encode(const Track& t, int tr, size_t total) {
    Cells c;
    c.reserve(total + 1100 * 8);
    // 32 cells whose data bits are v's; the clocks between follow from them and what came before
    auto put = [&](uint32_t v) {
        for (int i = 15; i >= 0; i--) {
            const uint8_t d = (v >> (2 * i)) & 1, last = c.empty() ? 0 : c.back();
            c.push_back(!last && !d);
            c.push_back(d);
        }
    };
    auto pair = [&](uint32_t v) { put(v >> 1 & DATA); put(v & DATA); };
    for (int i = 0; i < 16; i++) put(0);
    int last = 0;
    for (bool f : t.found) last += f;
    for (int s = 0; s < Track::SECTORS; s++) {
        if (!t.found[s]) continue;
        auto be = [](const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; };
        put(0);
        for (int k = 0; k < 2; k++) for (int i = 15; i >= 0; i--) c.push_back((0x4489 >> i) & 1);
        const uint32_t info = 0xFF000000u | uint32_t(tr) << 16 | uint32_t(s) << 8 | uint32_t(last--);
        uint32_t sum = (info >> 1 & DATA) ^ (info & DATA);
        for (int k = 0; k < 4; k++) { const uint32_t v = be(t.label[s] + 4 * k); sum ^= (v >> 1 & DATA) ^ (v & DATA); }
        pair(info);
        for (int k = 0; k < 4; k++) put(be(t.label[s] + 4 * k) >> 1 & DATA);
        for (int k = 0; k < 4; k++) put(be(t.label[s] + 4 * k) & DATA);
        pair(sum);
        sum = 0;
        for (int k = 0; k < 128; k++) { const uint32_t v = be(t.data[s] + 4 * k); sum ^= (v >> 1 & DATA) ^ (v & DATA); }
        pair(t.ok[s] ? sum : sum ^ DATA);
        for (int k = 0; k < 128; k++) put(be(t.data[s] + 4 * k) >> 1 & DATA);
        for (int k = 0; k < 128; k++) put(be(t.data[s] + 4 * k) & DATA);
    }
    while (c.size() < total) put(0);
    c.resize(total);
    return c;
}

}   // namespace amigamfm
