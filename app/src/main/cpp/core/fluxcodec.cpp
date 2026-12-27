// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// FM/MFM tracks to and from flux (see fluxcodec.h).
#include "fluxcodec.h"
#include <algorithm>
#include <cmath>

namespace flux {

uint16_t crc16(const uint8_t* d, size_t n, uint16_t crc) {
    for (size_t i = 0; i < n; i++) {
        crc ^= uint16_t(d[i]) << 8;
        for (int b = 0; b < 8; b++) crc = (crc & 0x8000) ? uint16_t((crc << 1) ^ 0x1021) : uint16_t(crc << 1);
    }
    return crc;
}

namespace {

// Flux durations to a stream of half-cells (1 = a flux change), through a
// phase-locked loop as the Greaseweazle's own tools have it: each flux change
// pulls the cell window most of the way into line (phase), and nudges the clock
// a little (frequency) while it's in step. That rides out the peak shift of the
// inner tracks, where flux changes crowd and push each other about.
std::vector<uint8_t> toCells(const std::vector<uint32_t>& flux, double h, double periodAdj = 0.05, double phaseAdj = 0.60,
                             const std::vector<uint32_t>* marks = nullptr, std::vector<size_t>* starts = nullptr) {
    std::vector<uint8_t> bits;
    uint64_t now = 0;
    size_t mark = 0;
    bits.reserve(flux.size() * 3);
    const double cmin = h * 0.90, cmax = h * 1.10;
    double clock = h, ticks = 0;
    for (uint32_t x : flux) {
        now += x;
        if (marks) while (mark < marks->size() && (*marks)[mark] <= now) { starts->push_back(bits.size()); mark++; }
        ticks += x;
        if (ticks < clock / 2) continue;
        int zeros = 0;
        for (;;) {
            ticks -= clock;
            if (ticks < clock / 2) break;
            zeros++;
            bits.push_back(0);
        }
        bits.push_back(1);
        double newTicks = ticks * (1 - phaseAdj);
        if (zeros <= 3) clock += ticks * periodAdj;          // in step: follow the disc's speed
        else clock += (h - clock) * periodAdj;               // lost: drift back to the nominal clock
        clock = std::min(std::max(clock, cmin), cmax);
        ticks = newTicks;
    }
    return bits;
}

uint8_t byteAt(const std::vector<uint8_t>& b, size_t pos) {      // data bits are the second of each pair
    uint8_t v = 0;
    for (int i = 0; i < 8; i++) v = uint8_t(v << 1 | (pos + 2 * i + 1 < b.size() ? b[pos + 2 * i + 1] : 0));
    return v;
}

}   // namespace

namespace {
void decodeCells(const std::vector<uint8_t>& b, bool mfm, std::vector<Sector>& out);
}

// Each track is decoded with the usual loop settings and, if any sector is
// missing or bad, with a slower, steadier loop too; the good copy of each
// sector is kept.
std::vector<Sector> decode(const std::vector<uint32_t>& fl, uint32_t freq, bool mfm) {
    std::vector<Sector> out;
    double h = freq * (mfm ? 2e-6 : 4e-6);
    decodeCells(toCells(fl, h), mfm, out);
    bool allGood = !out.empty();
    for (auto& s : out) if (!s.ok) allGood = false;
    if (!allGood) {
        decodeCells(toCells(fl, h, 0.02, 0.30), mfm, out);
        decodeCells(toCells(fl, h, 0.10, 0.80), mfm, out);
    }
    return out;
}

namespace {
void decodeCells(const std::vector<uint8_t>& b, bool mfm, std::vector<Sector>& out) {
    struct Id { uint8_t c, h, r, n; size_t end; bool valid = false; } id{};
    uint64_t sr = 0;
    for (size_t i = 0; i < b.size(); i++) {
        sr = sr << 1 | b[i];
        uint8_t mark = 0;
        size_t pos = i + 1;                               // the mark's byte, or the byte after it
        std::vector<uint8_t> pre;
        if (mfm) {
            if ((sr & 0xFFFFFFFFFFFFull) != 0x448944894489ull) continue;
            mark = byteAt(b, pos);
            pos += 16;
            pre = {0xA1, 0xA1, 0xA1, mark};
        } else {
            uint16_t w = uint16_t(sr);
            if (w == 0xF57E) mark = 0xFE;
            else if (w == 0xF56F) mark = 0xFB;
            else if (w == 0xF56E) mark = 0xFA;
            else if (w == 0xF56B) mark = 0xF9;
            else if (w == 0xF56A) mark = 0xF8;
            else continue;
            pre = {mark};
        }
        if (mark == 0xFE) {
            uint8_t d[6];
            for (int k = 0; k < 6; k++) d[k] = byteAt(b, pos + 16 * k);
            uint16_t crc = crc16(d, 4, crc16(pre.data(), pre.size()));
            if (crc == uint16_t(d[4] << 8 | d[5])) {
                id = {d[0], d[1], d[2], d[3], pos + 16 * 6, true};
                i = pos + 16 * 6 - 1;
            }
        } else if (mark >= 0xF8 && mark <= 0xFB) {
            if (!id.valid || pos - id.end > (mfm ? 1100u : 700u)) continue;
            id.valid = false;
            int size = 128 << std::min(id.n & 7, 3);
            if (pos + size_t(size + 2) * 16 > b.size()) continue;
            Sector s;
            s.c = id.c; s.h = id.h; s.r = id.r; s.n = id.n;
            s.deleted = mark == 0xF8 || mark == 0xF9;
            s.data.resize(size);
            for (int k = 0; k < size; k++) s.data[k] = byteAt(b, pos + 16 * k);
            uint8_t c0 = byteAt(b, pos + 16 * size), c1 = byteAt(b, pos + 16 * (size + 1));
            s.ok = crc16(s.data.data(), size, crc16(pre.data(), pre.size())) == uint16_t(c0 << 8 | c1);
            i = pos + 16 * size_t(size + 2) - 1;
            auto it = std::find_if(out.begin(), out.end(), [&](const Sector& o) { return o.c == s.c && o.h == s.h && o.r == s.r; });
            if (it == out.end()) out.push_back(std::move(s));
            else if (!it->ok && s.ok) *it = std::move(s);
        }
    }
}
}   // namespace

std::vector<uint8_t> cells(const std::vector<uint32_t>& fl, double h, Pll pll, const std::vector<uint32_t>* marks, std::vector<size_t>* starts) {
    if (pll == Pll::Steady) return toCells(fl, h, 0.02, 0.30, marks, starts);
    if (pll == Pll::Quick) return toCells(fl, h, 0.10, 0.80, marks, starts);
    return toCells(fl, h, 0.05, 0.60, marks, starts);
}

std::vector<uint32_t> fromCells(const std::vector<uint8_t>& c, double h, double precomp) {
    std::vector<size_t> at;
    for (size_t i = 0; i < c.size(); i++) if (c[i]) at.push_back(i + 1);
    std::vector<uint32_t> fl;
    long long last = 0;
    for (size_t k = 0; k < at.size(); k++) {
        const size_t before = k ? at[k] - at[k - 1] : 4, after = k + 1 < at.size() ? at[k + 1] - at[k] : 4;
        double t = double(at[k]) * h;
        if (before == 2 && after > 2) t -= precomp;         // it will read late: write it early
        else if (before > 2 && after == 2) t += precomp;
        const long long v = std::llround(t);
        fl.push_back(uint32_t(v - last));
        last = v;
    }
    return fl;
}

std::vector<uint32_t> encode(const std::vector<Sector>& secs, uint32_t freq, bool mfm, double rpm) {
    std::vector<uint8_t> raw;
    bool prev = false;
    auto byte = [&](uint8_t v, uint8_t clock = 0xFF) {
        for (int i = 7; i >= 0; i--) {
            bool d = (v >> i) & 1;
            if (mfm) raw.push_back(!prev && !d);
            else raw.push_back((clock >> i) & 1);
            raw.push_back(d);
            prev = d;
        }
    };
    auto bytes = [&](uint8_t v, int n) { for (int i = 0; i < n; i++) byte(v); };
    auto sync = [&]() { for (int i = 15; i >= 0; i--) raw.push_back((0x4489 >> i) & 1); prev = true; };
    auto mark = [&](uint8_t m, std::vector<uint8_t>& pre) {
        if (mfm) { bytes(0x00, 12); sync(); sync(); sync(); byte(m); pre = {0xA1, 0xA1, 0xA1, m}; }
        else { bytes(0x00, 6); byte(m, 0xC7); pre = {m}; }
    };
    uint8_t gapByte = mfm ? 0x4E : 0xFF;
    double rate = mfm ? 250000.0 : 125000.0;
    int capacity = int(rate * 60.0 / rpm / 8.0);         // bytes a revolution
    int gap1 = mfm ? 60 : 16, gap2 = mfm ? 22 : 11;
    int used = gap1;
    for (auto& s : secs) used += (mfm ? 62 : 33) + int(s.data.size());
    int gap3 = secs.empty() ? 0 : (int(capacity * 0.97) - used) / int(secs.size());
    gap3 = std::max(4, std::min(mfm ? 54 : 24, gap3));
    bytes(gapByte, gap1);
    for (auto& s : secs) {
        std::vector<uint8_t> pre;
        mark(0xFE, pre);
        uint8_t idb[4] = {s.c, s.h, s.r, s.n};
        for (uint8_t v : idb) byte(v);
        uint16_t crc = crc16(idb, 4, crc16(pre.data(), pre.size()));
        byte(uint8_t(crc >> 8)); byte(uint8_t(crc));
        bytes(gapByte, gap2);
        mark(s.deleted ? 0xF8 : 0xFB, pre);
        for (uint8_t v : s.data) byte(v);
        crc = crc16(s.data.data(), s.data.size(), crc16(pre.data(), pre.size()));
        byte(uint8_t(crc >> 8)); byte(uint8_t(crc));
        bytes(gapByte, gap3);
    }
    while (int(raw.size() / 16) < capacity * 103 / 100) byte(gapByte);   // the write stops at the index
    // half-cells to flux durations
    double h = freq * (mfm ? 2e-6 : 4e-6);
    std::vector<uint32_t> fl;
    long long last = 0;
    for (size_t i = 0; i < raw.size(); i++) {
        if (!raw[i]) continue;
        long long t = std::llround((i + 1) * h);
        fl.push_back(uint32_t(t - last));
        last = t;
    }
    return fl;
}

}   // namespace flux
