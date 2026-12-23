// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Direct checks of the Cirrus GD5446 card, without a PC round it: display
// modes, page pointers, a state saved in mid-BLT, and speed.
//   g++ -O2 -std=c++17 -Iapp/src/main/cpp tests/cirrustest.cpp app/src/main/cpp/machines/pc486/{cirrus,vga}.cpp
#include "machines/pc486/cirrus.h"
#include <chrono>
#include <cstdio>
#include <memory>

static int bad = 0;
static void check(const char* what, bool ok) { printf("%-44s %s\n", what, ok ? "ok" : "WRONG"); if (!ok) bad++; }
static void sr(Cirrus& c, int i, int v) { c.out(0x3C4, uint8_t(i)); c.out(0x3C5, uint8_t(v)); }
static void gr(Cirrus& c, int i, int v) { c.out(0x3CE, uint8_t(i)); c.out(0x3CF, uint8_t(v)); }
static void cr(Cirrus& c, int i, int v) { c.out(0x3D4, uint8_t(i)); c.out(0x3D5, uint8_t(v)); }
static void hdr(Cirrus& c, int v) { c.in(0x3C8); for (int i = 0; i < 4; i++) c.in(0x3C6); c.out(0x3C6, uint8_t(v)); }

// A packed mode from real timings: pixels and lines, the clock as N, D, P.
static void mode(Cirrus& c, int w, int h, int ht, int vt, int sr7, int dac, int pitch, int n, int d, int p) {
    bool halve = vt >= 1024;
    c.out(0x3C2, 0x2F);                             // colour, clock 3
    sr(c, 1, 1); sr(c, 2, 15); sr(c, 4, 0x0E); sr(c, 7, sr7);
    sr(c, 0x0E, n); sr(c, 0x1E, (d << 1) | p);
    if (halve) { h /= 2; vt /= 2; }
    int vd = h - 1, v = vt - 2, vs = h + 1;
    cr(c, 0x11, 0x03);
    cr(c, 0, ht / 8 - 5); cr(c, 1, w / 8 - 1); cr(c, 6, v); cr(c, 0x12, vd); cr(c, 0x10, vs);
    cr(c, 7, ((v >> 8) & 1) | ((v >> 4) & 0x20) | ((vd >> 7) & 2) | ((vd >> 3) & 0x40) | ((vs >> 6) & 4) | ((vs >> 2) & 0x80) | 0x10);
    cr(c, 9, 0x40); cr(c, 0x18, 0xFF); cr(c, 0x17, halve ? 0xC7 : 0xC3); cr(c, 0x14, 0);
    cr(c, 0x13, pitch / 8); cr(c, 0x1B, 0x22 | ((pitch / 8 >> 4) & 0x10)); cr(c, 0x0C, 0); cr(c, 0x0D, 0); cr(c, 0x1D, 0);
    gr(c, 5, 0x40); gr(c, 6, 5); gr(c, 8, 0xFF); gr(c, 3, 0);
    hdr(c, dac);
}
static double frame(Cirrus& c) { c.beginFrame(); for (int y = 0; y < c.totalLines; y++) c.renderLine(y); return 1 / (c.lineSeconds * c.totalLines); }

int main() {
    auto card = std::make_unique<Cirrus>(); Cirrus& c = *card;
    uint8_t* m = c.vram();
    uint32_t seed = 1; auto rnd = [&] { seed = seed * 1664525u + 1013904223u; return seed >> 8; };

    mode(c, 800, 600, 1056, 628, 0x19, 0xC5, 3200, 0x5B, 0x17, 0);      // 40 MHz wants 14.318 * 65 / 23
    sr(c, 0x0E, 65);
    for (uint32_t i = 0; i < Cirrus::VRAM; i++) m[i] = uint8_t(rnd());
    double hz = frame(c);
    bool ok = c.outW == 800 && c.outH == 600;
    for (int y = 0; y < 600; y += 7) for (int x = 0; x < 800; x++) { const uint8_t* p = m + y * 3200 + x * 4; if (c.fb[size_t(y) * 800 + x] != (0xFF000000u | p[2] << 16 | p[1] << 8 | p[0])) ok = false; }
    printf("800x600x32 at %.2f Hz\n", hz);
    check("32-bit pixels", ok && hz > 60 && hz < 61.5);
    cr(c, 0x0C, 0x34); cr(c, 0x0D, 0x56); cr(c, 0x1B, 0x22 | 0x01 | 0x04 | 0x10); cr(c, 0x1D, 0x80);
    frame(c);
    uint32_t a = (0x3456u | 0x10000 | 0x20000 | 0x80000) * 4 + 5 * 3200 + 8 * 4;
    check("start address and pitch extensions", c.fb[5 * 800 + 8] == (0xFF000000u | m[(a + 2) & 0x3FFFFF] << 16 | m[(a + 1) & 0x3FFFFF] << 8 | m[a & 0x3FFFFF]));

    mode(c, 1280, 1024, 1688, 1066, 0x11, 0x00, 1280, 0x71, 0x0F, 0);   // 14.318 * 113 / 15 = 107.9 MHz
    hz = frame(c); printf("1280x1024x8 at %.2f Hz\n", hz);
    check("1280x1024, lines counted by twos", c.outW == 1280 && c.outH == 1024 && c.totalLines == 1066 && hz > 59 && hz < 61);
    c.out(0x3C8, 7); c.out(0x3C9, 1); c.out(0x3C9, 1); c.out(0x3C9, 1);
    memset(m, 7, 1280 * 1024);
    c.beginFrame();
    for (int y = 0; y < c.totalLines; y++) { if (y == 500) { c.out(0x3C8, 7); c.out(0x3C9, 63); c.out(0x3C9, 0); c.out(0x3C9, 0); } c.renderLine(y); }
    check("a palette change half way down", c.fb[499 * 1280] == 0xFF040404u && c.fb[500 * 1280] == 0xFFFF0000u);
    mode(c, 640, 1024, 844, 1066, 0x17, 0xCA, 1280, 0x71, 0x1E, 0);     // half of everything across
    hz = frame(c);
    check("clock-doubled 8-bit pixels", c.outW == 1280 && c.bitsPerPixel() == 8 && hz > 59 && hz < 61);
    mode(c, 1024, 384, 1264, 408, 0x11, 0, 1024, 0x1C, 0x09, 0); cr(c, 0x1A, 1);
    frame(c); check("interlaced 1024x768 drawn whole", c.outW == 1024 && c.outH == 768); cr(c, 0x1A, 0);

    // Page pointers against the slow way, and when they go stale
    mode(c, 1024, 768, 1344, 806, 0x11, 0, 1024, 0x3B, 0x0D, 0);
    c.bankChanged = false;
    gr(c, 9, 0x25);
    check("bank window pointer", c.bankedPage(0xA3000) == m + 0x28000 && c.bankedPage(0xAF000) == m + 0x34000);
    gr(c, 9, 0x26); check("a new bank makes it stale", c.bankChanged); c.bankChanged = false;
    check("linear pointer", c.lfbPage(0x123000, true) == m + 0x123000 && !c.lfbPage(0x400000, false) && !c.lfbPage(0x1000000, true));
    sr(c, 0x17, 0x44); check("register page is not memory", !c.lfbPage(0x3FF000, true) && c.lfbPage(0x3FE000, true) == m + 0x3FE000); sr(c, 0x17, 0);
    c.bankChanged = false; c.lfbPage(0, true);
    gr(c, 0x0B, 4); gr(c, 5, 0x44); check("extended write mode takes it away", c.bankChanged && !c.lfbPage(0, true)); gr(c, 5, 0x40); gr(c, 0x0B, 0);
    c.bankChanged = false; c.lfbPage(0, true);
    auto host = [&](uint32_t w, uint32_t h, uint32_t dst) {
        c.mmioWrite16(0x108, uint16_t(w - 1)); c.mmioWrite16(0x10A, uint16_t(h - 1)); c.mmioWrite32(0x10C, 1024); c.mmioWrite32(0x114, 0);
        c.mmioWrite32(0x118, 0x000D0004); c.mmioWrite32(0x110, dst); c.mmioWrite8(0x140, 2);
    };
    host(16, 2, 0x50000);
    check("so does a BLT waiting for data", c.bankChanged && !c.lfbPage(0, true) && (c.mmioRead8(0x140) & 1));
    c.lfbWrite32(0, 0x11111111); c.lfbWrite32(0, 0x22222222); c.lfbWrite32(0, 0x33333333);
    std::vector<uint8_t> st; { StateIO s(st); c.serialize(s); }
    auto other = std::make_unique<Cirrus>(); { StateIO s(st.data(), st.size()); other->serialize(s); check("state read back", s.ok && s.pos == st.size()); }
    for (Cirrus* q : { &c, other.get() }) {
        for (uint32_t i = 4; i <= 8; i++) q->lfbWrite32(0, i * 0x11111111u);
        const uint8_t* v = q->vram();
        check("a BLT finished, saved half way or not", v[0x50000] == 0x11 && v[0x5000C] == 0x44 && v[0x50400] == 0x55 && v[0x5040C] == 0x88 && !(q->mmioRead8(0x140) & 1) && q->lfbPage(0, true));
    }
    check("same memory in both", !memcmp(c.vram(), other->vram(), Cirrus::VRAM));

    // Speed
    auto time = [&](const char* what, int n, double mb, auto f) {
        auto t = std::chrono::steady_clock::now(); for (int i = 0; i < n; i++) f();
        double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
        printf("%-44s %8.0f a second, %.0f MB/s\n", what, n / s, n * mb / s);
    };
    auto blt = [&](uint32_t w, uint32_t h, uint32_t s, uint32_t d, uint32_t modeRop) {
        c.mmioWrite32(0x108, (w - 1) | ((h - 1) << 16)); c.mmioWrite32(0x10C, 1024 | (1024 << 16)); c.mmioWrite32(0x114, s); c.mmioWrite32(0x118, modeRop); c.mmioWrite32(0x110, d); c.mmioWrite8(0x140, 2);
    };
    time("whole-screen scroll", 2000, 0.77, [&] { blt(1024, 752, 16 * 1024, 0, 0x000D0000); });
    time("whole-screen fill", 2000, 0.79, [&] { blt(1024, 768, 0, 0, 0x040D00C0); });
    time("whole-screen XOR copy", 1000, 0.79, [&] { blt(1024, 768, 0x100000, 0, 0x00590000); });
    time("8x16 letters from the CPU", 500000, 0, [&] { blt(8, 16, 0, 0x4000, 0x000D008C); for (int i = 0; i < 4; i++) c.lfbWrite32(0, 0x3C66C3FF); });
    time("1024x768x8 picture", 500, 0, [&] { frame(c); });
    printf("%d wrong\n", bad);
    return bad != 0;
}
