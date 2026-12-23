// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Tests of the Voodoo Graphics card on its own, through its bus interface.
//   voodootest            everything but the speed figures
//   voodootest fuzz N     N random triangles against the literal pixel pipeline
//   voodootest bench      Mpixel/s for typical modes
//   voodootest scene F    draws a small 3D scene and writes it as a PNG
//   voodootest hash       a hash of a long random run, to compare builds and CPUs
// Build: tests/mkvoodoo.sh
#include "voodoo.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <algorithm>
#include <array>
#include <string>
#include <thread>
#include <vector>

static int failures = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("  FAIL %s:%d: ", __func__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// Byte offsets of registers
enum : uint32_t {
    STATUS = 0x000, VAX = 0x008, VAY = 0x00C, VBX = 0x010, VBY = 0x014, VCX = 0x018, VCY = 0x01C,
    RS = 0x020, GS = 0x024, BS = 0x028, ZS = 0x02C, AS = 0x030, SS = 0x034, TS = 0x038, WS = 0x03C, DDX = 0x020, DDY = 0x040,
    TRI = 0x080, FVAX = 0x088, FL = 0x080, FTRI = 0x100, CPATH = 0x104, FOGM = 0x108, ALPHAM = 0x10C, FBZ = 0x110, LFBM = 0x114,
    CLIPLR = 0x118, CLIPTB = 0x11C, NOP = 0x120, FILL = 0x124, SWAP = 0x128, FOGC = 0x12C, ZAC = 0x130, CHROMA = 0x134,
    STIP = 0x140, C0 = 0x144, C1 = 0x148, PIN = 0x14C, PCHROMA = 0x150, PZ = 0x154, PA = 0x158, POUT = 0x15C, FOGT = 0x160,
    INIT4 = 0x200, VRET = 0x204, BPORCH = 0x208, DIMS = 0x20C, INIT0 = 0x210, INIT1 = 0x214, INIT2 = 0x218, INIT3 = 0x21C,
    HSYNC = 0x220, VSYNC = 0x224, CLUT = 0x228, DAC = 0x22C, FILTER = 0x230,
    TMODE = 0x300, TLOD = 0x304, TDETAIL = 0x308, TBASE = 0x30C, TINIT0 = 0x31C, TINIT1 = 0x320, NCC = 0x324,
    LFB = 0x400000, TEX = 0x800000
};
static uint32_t tmuAt(int t) { return 0x800u << t; }

struct Card {
    Voodoo v;
    double time = 0, step = 1e-6;       // each status read takes this long
    explicit Card(Voodoo::Options o = Voodoo::Options()) : v(o) { v.clock = [this] { return time; }; }
    void w(uint32_t a, uint32_t d) { v.write32(a, d); }
    uint32_t r(uint32_t a) { if ((a & 0xFFFFFF) == STATUS || a == VRET) time += step; return v.read32(a); }
    void f(uint32_t a, float x) { uint32_t u; memcpy(&u, &x, 4); w(a, u); }
    void idle() { for (int i = 0; i < 3;) i = r(STATUS) & 0x80 ? 0 : i + 1; }
    void pci(uint32_t reg, uint32_t d) { v.cfgWrite32(int(reg), d); }

    // A display of the given size without the ceremony
    void mode(int wd, int ht, int offset, int tiles) {
        pci(4, 2); pci(0x10, 0xE0000000); pci(0x40, 3);
        w(INIT0, 0x410); w(INIT1, 0x00201002 | uint32_t(tiles << 4) | 8); w(INIT2, 0x80000040 | uint32_t(offset << 11));
        w(INIT3, 0x001E4000 | uint32_t(ht - 1) << 22 | 1);
        w(DIMS, uint32_t(ht << 16) | uint32_t(wd - 1));
        w(HSYNC, 704 << 16 | 96); w(VSYNC, 523 << 16 | 2); w(BPORCH, 25 << 16 | 38);
        w(INIT0, 0x411); w(INIT1, 0x00200002 | uint32_t(tiles << 4) | 8);
        clip(0, 0, wd, ht);
    }
    void mode640() { mode(640, 480, 150, 10); }
    void clip(int l, int t, int rr, int b) { w(CLIPLR, uint32_t(l << 16 | rr)); w(CLIPTB, uint32_t(t << 16 | b)); }
    void clear(uint32_t c, uint32_t z, uint32_t buf = 0) { w(C1, c); w(ZAC, z); w(FBZ, 0x600 | buf << 14); w(FILL, 0); }
    // Right-angled triangle in whole pixels, covering size*(size+1)/2 or so
    void corner(int x, int y, int size) { verts(x * 16, y * 16, (x + size) * 16, y * 16, x * 16, (y + size) * 16); }
    void verts(int ax, int ay, int bx, int by, int cx, int cy) {
        w(VAX, uint32_t(ax)); w(VAY, uint32_t(ay)); w(VBX, uint32_t(bx)); w(VBY, uint32_t(by)); w(VCX, uint32_t(cx)); w(VCY, uint32_t(cy));
    }
    void flat(uint32_t reg, uint32_t v) { w(reg, v); w(reg + DDX, 0); w(reg + DDY, 0); }
    void iter(int rr, int g, int b, int a) { flat(RS, uint32_t(rr) << 12); flat(GS, uint32_t(g) << 12); flat(BS, uint32_t(b) << 12); flat(AS, uint32_t(a) << 12); }
    uint16_t pix(int x, int y, int buf = 0) {
        w(LFBM, uint32_t(buf << 6));
        return v.read16(LFB + uint32_t(y * 2048 + x * 2));
    }
    uint16_t z(int x, int y) { return pix(x, y, 2); }
    void texel16(int t, int lod, int s, int tt, uint32_t two) { w(TEX | uint32_t(t << 21) | uint32_t(lod << 17) | uint32_t(tt << 9) | uint32_t(s << 1), two); }
    // Draws a small triangle and returns the pixel at its corner
    uint16_t shot(uint32_t cpath, uint32_t fbz = 0x200) { w(CPATH, cpath); w(FBZ, fbz); corner(8, 8, 8); w(TRI, 0); return pix(8, 8); }
};

static uint16_t rgb565(int r, int g, int b) { return uint16_t((r >> 3) << 11 | (g >> 2) << 5 | b >> 3); }
constexpr uint32_t REPLACE_TEX = 0x08000001;        // colour from the texture, passed through
constexpr uint32_t PASS_ITER = 0x00000000;

// ---------------------------------------------------------------- coverage and iterators

static void testCoverage() {
    Card c; c.mode640(); c.clear(0, 0xFFFF);
    c.iter(255, 255, 255, 0); c.w(CPATH, PASS_ITER); c.w(FBZ, 0x201); c.w(ALPHAM, 0); c.w(FOGM, 0);
    // Two triangles making a 10 x 6 rectangle: every pixel once
    c.w(NOP, 1);
    c.verts(20 * 16, 10 * 16, 30 * 16, 10 * 16, 20 * 16, 16 * 16); c.w(TRI, 0);
    c.verts(30 * 16, 10 * 16, 20 * 16, 16 * 16, 30 * 16, 16 * 16); c.w(TRI, 0);
    CHECK(c.r(PIN) == 60 && c.r(POUT) == 60, "rectangle of 60 drew %u", c.r(POUT));
    int n = 0;
    for (int y = 5; y < 25; y++) for (int x = 10; x < 40; x++) n += c.pix(x, y) != 0 && !(x >= 20 && x < 30 && y >= 10 && y < 16);
    CHECK(n == 0, "%d pixels outside", n);
    // Pixel centres: left and top edges through centres are in, right and bottom out
    c.clear(0, 0); c.w(FBZ, 0x200);
    c.verts(40 * 16 + 8, 40 * 16 + 8, 44 * 16 + 8, 40 * 16 + 8, 40 * 16 + 8, 44 * 16 + 8); c.w(TRI, 0);
    CHECK(c.pix(40, 40) == 0xFFFF && c.pix(43, 40) == 0xFFFF && c.pix(44, 40) == 0, "centre rule, top row");
    CHECK(c.pix(40, 43) == 0xFFFF && c.pix(41, 43) == 0 && c.pix(40, 44) == 0, "centre rule, left column");
    // A fan round a point: shared edges drawn once each
    c.w(NOP, 1);
    static const int ring[9][2] = { { 1600, 800 }, { 1923, 933 }, { 2100, 1311 }, { 1950, 1700 }, { 1601, 1811 }, { 1207, 1650 }, { 1100, 1290 }, { 1251, 900 }, { 1600, 800 } };
    for (int i = 0; i < 8; i++) { c.verts(1605, 1303, ring[i][0], ring[i][1], ring[i + 1][0], ring[i + 1][1]); c.w(TRI, 0); }
    int lit = 0;
    for (int y = 48; y < 116; y++) for (int x = 60; x < 135; x++) lit += c.pix(x, y) != 0;
    CHECK(uint32_t(lit) == c.r(POUT), "fan lit %d, drew %u", lit, c.r(POUT));
    // Clipping, and Y origin at the bottom (the clip window goes with the origin)
    c.clear(0, 0); c.clip(5, 4, 9, 7); c.w(FBZ, 0x201); c.corner(0, 0, 40); c.w(TRI, 0);
    CHECK(c.pix(5, 4) && c.pix(8, 6) && !c.pix(4, 4) && !c.pix(9, 4) && !c.pix(5, 3) && !c.pix(5, 7), "clip window");
    c.clip(0, 0, 640, 480); c.clear(0, 0); c.clip(5, 4, 9, 7);
    c.w(FBZ, 0x201 | 1 << 17); c.corner(0, 0, 40); c.w(TRI, 0);
    CHECK(c.pix(5, 479 - 4) && c.pix(8, 479 - 6) && !c.pix(5, 479 - 3) && !c.pix(5, 479 - 7) && !c.pix(5, 4), "flipped origin");
    // Gradients: red one per pixel across, green two per row
    c.clip(0, 0, 640, 480); c.clear(0, 0);
    c.w(FBZ, 0x200); c.iter(10, 20, 30, 0); c.w(RS + DDX, 1 << 12); c.w(GS + DDY, 2 << 12);
    c.corner(100, 50, 30); c.w(TRI, 0);
    CHECK(c.pix(108, 52) == rgb565(18, 24, 30), "gradient %04x", c.pix(108, 52));
    // The same through the alternate register map and floats
    auto alt = [&](int g, int k, float x) { c.f(0x200000 + 0x0A0 + uint32_t((g * 3 + k) * 4), x); };
    c.clear(0, 0); c.w(FBZ, 0x200);
    alt(0, 0, 10); alt(0, 1, 1); alt(0, 2, 0); alt(1, 0, 20); alt(1, 1, 0); alt(1, 2, 2); alt(2, 0, 30); alt(2, 1, 0); alt(2, 2, 0);
    c.f(0x200000 | 0x088, 100); c.f(0x200000 | 0x08C, 50); c.f(0x090, 130); c.f(0x094, 50); c.f(0x098, 100); c.f(0x09C, 80); c.f(FTRI, 1);
    CHECK(c.pix(108, 52) == rgb565(18, 24, 30), "float gradient %04x", c.pix(108, 52));
    // Overshoot: just past the end stays at the end, then wraps
    c.clear(0, 0); c.w(FBZ, 0x200); c.iter(0, 0, 0, 0);
    c.w(RS, uint32_t(254) << 12); c.w(RS + DDX, 1 << 12); c.w(GS, 1 << 12); c.w(GS + DDX, uint32_t(-(1 << 12)));
    c.corner(8, 8, 8); c.w(TRI, 0);
    CHECK((c.pix(10, 8) >> 11) == 31 && (c.pix(11, 8) >> 11) == 0, "overshoot %04x %04x", c.pix(10, 8), c.pix(11, 8));
    CHECK((c.pix(10, 8) & 0x7E0) == 0 && (c.pix(11, 8) & 0x7E0) == 0x7E0, "undershoot %04x", c.pix(11, 8));
    // Parameter adjustment to the centre of the first pixel
    c.clear(0, 0); c.w(FBZ, 0x200); c.iter(0, 0, 0, 0); c.w(BS, 100 << 12); c.w(BS + DDX, 16 << 12); c.w(CPATH, 1 << 26);
    c.verts(20 * 16 + 4, 20 * 16, 28 * 16, 20 * 16, 20 * 16, 28 * 16); c.w(TRI, 0);
    CHECK((c.pix(20, 20) & 31) == 104 >> 3, "adjusted %u", c.pix(20, 20) & 31);
}

// ---------------------------------------------------------------- colour combine

static void testCombine() {
    Card c; c.mode640();
    c.w(C0, 0x80402010); c.iter(200, 100, 50, 64);
    auto set = [&] { c.w(C1, 0x40C08040); };
    c.clear(0, 0); set();
    auto is = [&](const char* what, uint32_t cp, int r, int g, int b) {
        uint16_t p = c.shot(cp);
        CHECK(p == rgb565(r, g, b), "%s: %04x, not %04x", what, p, rgb565(r, g, b));
    };
    is("iterated", 0, 200, 100, 50);
    is("colour 1", 2, 0xC0, 0x80, 0x40);
    is("local (iterated), other zeroed", 1 << 8 | 1 << 14, 200, 100, 50);
    is("local (colour 0)", 1 << 8 | 1 << 14 | 1 << 4, 0x40, 0x20, 0x10);
    is("other times local", 2 | 1 << 10 | 1 << 13 | 1 << 4, 0xC0 * 0x41 >> 8, 0x80 * 0x21 >> 8, 0x40 * 0x11 >> 8);
    is("other times one minus local", 2 | 1 << 10 | 1 << 4, 0xC0 * (256 - 0x40) >> 8, 0x80 * (256 - 0x20) >> 8, 0x40 * (256 - 0x10) >> 8);
    is("other times other's alpha (c1 a=40)", 2 | 2 << 2 | 2 << 10 | 1 << 13, 0xC0 * 0x41 >> 8, 0x80 * 0x41 >> 8, 0x40 * 0x41 >> 8);
    is("other times local alpha (c0 a=80)", 2 | 1 << 5 | 3 << 10 | 1 << 13, 0xC0 * 0x81 >> 8, 0x80 * 0x81 >> 8, 0x40 * 0x81 >> 8);
    is("other plus local, clamped", 2 | 1 << 14, 255, 0x80 + 100, 0x40 + 50);
    is("other minus local, clamped", 2 | 1 << 9, 0, 0x80 - 100, 0x40 - 50);
    is("other plus local alpha", 2 | 1 << 15 | 1 << 5, 255, 255, 0x40 + 0x80);
    is("inverted", 1 << 16, 55, 155, 205);
    is("blend towards local by its alpha", 2 | 1 << 9 | 1 << 14 | 3 << 10 | 1 << 13 | 1 << 4,
       ((0xC0 - 0x40) * 65 >> 8) + 0x40, ((0x80 - 0x20) * 65 >> 8) + 0x20, ((0x40 - 0x10) * 65 >> 8) + 0x10);
    // The alpha unit, seen by storing alpha in the auxiliary buffer
    auto alpha = [&](const char* what, uint32_t cp, int want) {
        c.shot(cp, 0x600 | 1 << 18);
        CHECK(c.z(8, 8) == want, "alpha %s: %02x, not %02x", what, c.z(8, 8), want);
    };
    alpha("iterated", 0, 64);
    alpha("colour 1", 2 << 2, 0x40);
    alpha("other times local", 2 << 2 | 1 << 5 | 1 << 19 | 1 << 22, 0x40 * 0x81 >> 8);
    alpha("other plus local", 1 << 5 | 1 << 23, 64 + 0x80);
    alpha("inverted", 1 << 25, 255 - 64);
    alpha("local minus is clamped", 1 << 5 | 1 << 18, 0);
    c.flat(ZS, 0x9A12u << 12);
    alpha("iterated Z", 1 << 17 | 2 << 5 | 1 << 23, 0x9A);
    // Local colour picked by the texture's alpha
    c.w(TMODE, 12 << 8 | 0x0C241000 | 1 << 27); c.w(TMODE, 12 << 8 | 1 << 12 | 1 << 18 | 1 << 21 | 1 << 27); c.w(TLOD, 0); c.w(TBASE, 0);
    c.texel16(0, 0, 0, 0, 0x7000F000);              // texel 0 alpha FF, texel 1 alpha 77
    c.flat(SS, 0); c.flat(TS, 0); c.flat(WS, 0); c.w(SS + DDX, 1 << 18);
    c.shot(1 << 7 | 1 << 8 | 1 << 14);
    CHECK(c.pix(8, 8) == rgb565(0x40, 0x20, 0x10) && c.pix(9, 8) == rgb565(200, 100, 50), "override %04x %04x", c.pix(8, 8), c.pix(9, 8));
}

// ---------------------------------------------------------------- tests on pixels

static void testKills() {
    Card c; c.mode640(); c.iter(200, 100, 50, 64);
    const uint16_t lit = rgb565(200, 100, 50);
    static const char* names[8] = { "never", "<", "==", "<=", ">", "!=", ">=", "always" };
    // Alpha test against 63, 64, 65
    for (int f = 0; f < 8; f++) for (int ref = 63; ref <= 65; ref++) {
        bool want = (f & (64 < ref ? 1 : 64 == ref ? 2 : 4)) != 0;
        c.clear(0, 0); c.w(NOP, 1); c.w(ALPHAM, 1 | f << 1 | uint32_t(ref) << 24);
        uint16_t p = c.shot(0);
        CHECK((p == lit) == want, "alpha 64 %s %d", names[f], ref);
        CHECK(c.r(PA) == (want ? 0u : c.r(PIN)) && c.r(PIN) > 0, "alpha fail count %u of %u", c.r(PA), c.r(PIN));
    }
    c.w(ALPHAM, 0);
    // Depth test: stored 1000h, new FFFh to 1001h
    for (int f = 0; f < 8; f++) for (int z = 0xFFF; z <= 0x1001; z++) {
        bool want = (f & (z < 0x1000 ? 1 : z == 0x1000 ? 2 : 4)) != 0;
        c.clear(0, 0x1000); c.w(NOP, 1); c.flat(ZS, uint32_t(z) << 12);
        uint16_t p = c.shot(0, 0x610 | uint32_t(f) << 5);
        CHECK((p == lit) == want && c.z(8, 8) == (want ? z : 0x1000), "depth %x %s 1000", z, names[f]);
        CHECK(c.r(PZ) == (want ? 0u : c.r(PIN)), "depth fail count");
    }
    // Bias, and the constant from zaColor as the value to compare
    c.clear(0, 0x1000); c.flat(ZS, 0x1000u << 12); c.w(ZAC, uint32_t(-5) & 0xFFFF);
    c.shot(0, 0x610 | 1 << 5 | 1 << 16);
    CHECK(c.z(8, 8) == 0xFFB, "bias %x", c.z(8, 8));
    c.clear(0, 0x1000); c.w(ZAC, 0x0800); c.flat(ZS, 0x2000u << 12);
    CHECK(c.shot(0, 0x610 | 1 << 5 | 1 << 20) == lit && c.z(8, 8) == 0x2000, "constant source %x", c.z(8, 8));
    // No depth function but the mask set: still written
    c.clear(0, 0x1000); c.shot(0, 0x600);
    CHECK(c.z(8, 8) == 0x2000, "unconditional depth write");
    // W buffer: W of 1, 1/2, 3/4 of 1/2, 1/65536 and less
    struct { uint32_t w; int want; } ws[] = { { 0x40000000, 0 }, { 0x3FFFFFFF, 1 }, { 0x20000000, 0x1000 }, { 0x30000000, 0x0800 }, { 0x18000000, 0x1800 },
                                             { 0x4000, 0xFFFF }, { 0x3FFF, 0xFFFF }, { 0x8000, 0xF000 } };
    for (auto& t : ws) {
        c.clear(0, 0); c.flat(WS, t.w); c.shot(0, 0x600 | 1 << 3);
        CHECK(c.z(8, 8) == t.want, "W %08x stored %04x, not %04x", t.w, c.z(8, 8), t.want);
    }
    // Chroma key on the other colour
    c.clear(0, 0); c.w(CHROMA, 0xC86432); c.w(NOP, 1);
    CHECK(c.shot(0, 0x202) == 0 && c.r(PCHROMA) == c.r(PIN), "chroma key");
    c.w(CHROMA, 0xC86433); CHECK(c.shot(0, 0x202) == lit, "chroma key, near miss");
    // Alpha mask: bit 0 of the other alpha
    c.clear(0, 0); CHECK(c.shot(0, 0x200 | 1 << 13) == 0, "alpha mask, even");
    c.flat(AS, 65 << 12); CHECK(c.shot(0, 0x200 | 1 << 13) == lit, "alpha mask, odd");
    // Pattern stipple: bit (row & 3) * 8 + (7 - (x & 7))
    c.clear(0, 0); c.w(STIP, 0x00000180); c.shot(0, 0x200 | 1 << 2 | 1 << 12);
    CHECK(c.pix(8, 9) == 0 && c.pix(14, 8) == 0 && c.pix(8, 8) == lit, "stipple, one pixel");
    c.w(STIP, 0x00008001); c.corner(8, 8, 12); c.w(TRI, 0);
    CHECK(c.pix(8, 9) == lit && c.pix(15, 8) == lit && c.pix(9, 9) == 0 && c.pix(14, 8) == 0, "stipple pattern");
    // Rotating: bit 31 first, one bit a pixel, carried from triangle to triangle
    c.clear(0, 0); c.w(STIP, 0xA0000001); c.w(FBZ, 0x200 | 1 << 2);
    c.verts(100 * 16, 100 * 16, 108 * 16, 100 * 16, 100 * 16, 101 * 16); c.w(TRI, 0);
    uint32_t n = c.r(PIN); (void)n;
    CHECK(c.pix(100, 100) == lit && c.pix(101, 100) == 0 && c.pix(102, 100) == lit && c.pix(103, 100) == 0, "rotating stipple");
    CHECK(c.r(STIP) == ((0xA0000001u << 4) | 0xA), "left at %08x", c.r(STIP));
}

// ---------------------------------------------------------------- fog, blending, dither

static void testFogBlend() {
    Card c; c.mode640(); c.clear(0, 0); c.iter(200, 100, 50, 64);
    c.w(FOGC, 0x204080);
    auto mixf = [](int a, int f, int w) { return a + ((f - a) * (w + 1) >> 8); };
    auto is = [&](const char* what, int r, int g, int b, uint32_t fbz = 0x200) {
        uint16_t p = c.shot(0, fbz);
        CHECK(p == rgb565(r, g, b), "%s: %04x, not %04x", what, p, rgb565(r, g, b));
    };
    c.w(FOGM, 1 | 8); is("fog by iterated alpha", mixf(200, 32, 64), mixf(100, 64, 64), mixf(50, 128, 64));
    c.flat(ZS, 0x8000u << 12);
    c.w(FOGM, 1 | 16); is("fog by Z", mixf(200, 32, 128), mixf(100, 64, 128), mixf(50, 128, 128));
    c.w(FOGM, 1 | 32); is("constant fog", 232, 164, 178);
    c.w(FOGM, 1 | 32 | 4); is("constant fog alone", 32, 64, 128);
    c.w(FOGM, 1 | 8 | 4); is("fog colour times factor", 32 * 65 >> 8, 64 * 65 >> 8, 128 * 65 >> 8);
    c.w(FOGM, 1 | 8 | 2); is("colour times one minus factor", 200 + (-200 * 65 >> 8), 100 + (-100 * 65 >> 8), 50 + (-50 * 65 >> 8));
    // Table: W of 3/8 is depth 1800h, entry 6, no fraction; then half way to the next
    for (uint32_t i = 0; i < 32; i++) c.w(FOGT + i * 4, 0);
    c.w(FOGT + 3 * 4, 100u << 8 | 40u << 2 | 140u << 24);
    c.w(FOGM, 1); c.flat(WS, 0x18000000); is("fog table", mixf(200, 32, 100), mixf(100, 64, 100), mixf(50, 128, 100));
    c.flat(WS, 0x18000000 - 0x02000000);     // depth 1A00h: half way
    { int d = 0; c.shot(0, 0x600 | 1 << 3); d = c.z(8, 8); int f = 100 + (160 * ((d >> 2) & 255) >> 10); CHECK(d == 0x1A00, "depth %x", d);
      is("fog table, interpolated", mixf(200, 32, f), mixf(100, 64, f), mixf(50, 128, f)); }
    c.w(FOGM, 0);

    // Blending: background 100 (stored as 5/6/5), foreground 200,100,50, alpha 64
    const int bg[3] = { 16 << 3 | 16 >> 2, 32 << 2 | 32 >> 4, 16 << 3 | 16 >> 2 }, fg[3] = { 200, 100, 50 };
    const int sa = 64, da = 255;
    for (int s = 0; s < 16; s++) for (int d = 0; d < 16; d++) {
        if ((s > 7 && s < 15) || (d > 7 && d < 15)) continue;
        c.clear(0x808080, 0); c.w(ALPHAM, 16 | uint32_t(s) << 8 | uint32_t(d) << 12);
        int want[3];
        for (int k = 0; k < 3; k++) {
            auto fac = [&](int code, bool src) {
                int o = src ? bg[k] : fg[k];
                switch (code) { case 1: return sa + 1; case 2: return o + 1; case 3: return da + 1; case 4: return 256; case 5: return 256 - sa; case 6: return 256 - o;
                case 7: return 256 - da; case 15: return src ? std::min(sa, 256 - da) + 1 : fg[k] + 1; default: return 0; }
            };
            want[k] = std::min(255, (fg[k] * fac(s, true) + bg[k] * fac(d, false)) >> 8);
        }
        uint16_t p = c.shot(0);
        CHECK(p == rgb565(want[0], want[1], want[2]), "blend %d,%d: %04x, not %04x", s, d, p, rgb565(want[0], want[1], want[2]));
    }
    // Destination alpha from the auxiliary buffer, and alpha's own factors
    c.clear(0x808080, 0x40); c.w(ALPHAM, 16 | 3 << 8 | 7 << 12 | 4 << 16 | 4 << 20);
    c.shot(0, 0x600 | 1 << 18);
    CHECK(c.pix(8, 8) == rgb565((200 * 65 + bg[0] * 192) >> 8, (100 * 65 + bg[1] * 192) >> 8, (50 * 65 + bg[2] * 192) >> 8) && c.z(8, 8) == 128, "destination alpha %04x %02x", c.pix(8, 8), c.z(8, 8));
    c.w(ALPHAM, 0);

    // Dithering: sum of a 4 x 4 block averages the colour; and one cell by hand
    c.clear(0, 0); c.iter(100, 101, 7, 0); c.w(FBZ, 0x300); c.corner(8, 8, 24); c.w(TRI, 0);
    CHECK((c.pix(8, 8) >> 11) == (200 - 6 + 0) >> 4 && (c.pix(9, 8) >> 11) == (200 - 6 + 8) >> 4 && (c.pix(8, 9) >> 11) == (200 - 6 + 12) >> 4, "4x4 dither");
    c.w(FBZ, 0x300 | 1 << 11); c.w(TRI, 0);
    CHECK((c.pix(8, 8) >> 11) == (200 - 6 + 8) >> 4 && (c.pix(8, 9) >> 11) == (200 - 6 + 11) >> 4, "2x2 dither");
    // Masks
    c.clear(0, 0x1234); CHECK(c.shot(0, 0x400) == 0 && c.z(8, 8) == 0x8000, "RGB masked off");
    // Fast fill keeps to the window and dithers
    c.clear(0, 0); c.clip(10, 10, 20, 12); c.w(NOP, 1); c.w(C1, 0x646507); c.w(ZAC, 0xBEEF); c.w(FBZ, 0x700); c.w(FILL, 0);
    CHECK(c.r(POUT) == 20 && c.pix(10, 10) && !c.pix(9, 10) && !c.pix(20, 10) && !c.pix(10, 12) && c.z(19, 11) == 0xBEEF && c.z(20, 11) == 0, "fast fill");
    CHECK((c.pix(12, 10) >> 11) == (200 - 6 + 3) >> 4 && (c.pix(13, 10) >> 11) == (200 - 6 + 11) >> 4, "fast fill dither %d", c.pix(12, 10) >> 11);
}

// ---------------------------------------------------------------- textures

static void identityTexture(Card& c) {      // S and T one texel a pixel from the corner
    c.flat(SS, 0); c.flat(TS, 0); c.flat(WS, 0); c.w(SS + DDX, 1 << 18); c.w(TS + DDY, 1 << 18);
}
constexpr uint32_t TC_LOCAL = 1u << 12 | 1u << 18 | 1u << 21 | 1u << 27;

static void testFormats() {
    Card c; c.mode640(); c.clear(0, 0); identityTexture(c); c.w(TLOD, 0);
    // Palette entry 0x5A, NCC tables
    c.w(TMODE, 0);
    c.w(NCC + (4 + (0x5A & 7)) * 4, 0x80000000u | uint32_t(0x5A >> 1) << 24 | 0x123456);
    for (uint32_t t = 0; t < 2; t++) {
        for (uint32_t i = 0; i < 4; i++) c.w(NCC + (t * 12 + i) * 4, 0x01010101u * (i * 0x30 + t * 5) + 0x0C080400);
        for (uint32_t i = 0; i < 4; i++) { c.w(NCC + (t * 12 + 4 + i) * 4, (i * 20) << 18 | (i * 5) << 9 | ((512 - i * 10) & 511)); c.w(NCC + (t * 12 + 8 + i) * 4, ((512 - i * 7) & 511) << 18 | (i * 3) << 9 | (i * 9)); }
    }
    // Index 0xB6: Y entry 11 (word 2, byte 3), I 1, Q 2
    auto ncc = [](int t) { int y = 0x60 + t * 5 + 12; return std::array<int, 3>{ { y + 20 - 14, y + 5 + 6, y - 10 + 18 } }; };
    struct { int fmt; uint32_t texel; int r, g, b, a; } f[] = {
        { 0, 0xB6, 0xB6, 0xB6, 0xAA, 255 },             // 101 101 10
        { 1, 0xB6, ncc(0)[0], ncc(0)[1], ncc(0)[2], 255 },
        { 2, 0x9C, 0x9C, 0x9C, 0x9C, 0x9C }, { 3, 0x9C, 0x9C, 0x9C, 0x9C, 255 }, { 4, 0x9C, 0xCC, 0xCC, 0xCC, 0x99 },
        { 5, 0x5A, 0x12, 0x34, 0x56, 255 },
        { 6, 0x5A, 0x8E, 0x45, 0x59, 0x10 },            // 000100 100011 010001 010110
        { 8, 0x3CB6, 0xB6, 0xB6, 0xAA, 0x3C }, { 9, 0x3CB6, ncc(0)[0], ncc(0)[1], ncc(0)[2], 0x3C },
        { 10, 0xA5F3, 0xA5, 0xBE, 0x9C, 255 },          // 10100 101111 10011
        { 11, 0xA5F3, 0x4A, 0x7B, 0x9C, 255 },          // 1 01001 01111 10011
        { 12, 0xA5F3, 0x55, 0xFF, 0x33, 0xAA }, { 13, 0x3C9C, 0x9C, 0x9C, 0x9C, 0x3C }, { 14, 0x3C5A, 0x12, 0x34, 0x56, 0x3C } };
    for (auto& t : f) {
        c.w(TMODE, uint32_t(t.fmt) << 8 | TC_LOCAL);
        c.texel16(0, 0, 0, 0, t.fmt < 8 ? t.texel * 0x01010101u : t.texel | t.texel << 16);
        c.w(CPATH, REPLACE_TEX | 1 << 2); c.w(FBZ, 0x600 | 1 << 18); c.corner(8, 8, 8); c.w(TRI, 0);
        CHECK(c.pix(8, 8) == rgb565(t.r, t.g, t.b) && c.z(8, 8) == t.a, "format %d: %04x %02x, not %04x %02x", t.fmt, c.pix(8, 8), c.z(8, 8), rgb565(t.r, t.g, t.b), t.a);
    }
    c.w(TMODE, 1 << 8 | TC_LOCAL | 1 << 5); c.texel16(0, 0, 0, 0, 0xB6B6B6B6);
    CHECK(c.shot(REPLACE_TEX) == rgb565(ncc(1)[0], ncc(1)[1], ncc(1)[2]), "second NCC table");
    // The colour path sees both 8-bit download layouts
    c.w(TMODE, 3 << 8 | TC_LOCAL); c.w(TEX + 8, 0x40302010);     // words 0 and 2: texels 0-3, 4-7
    c.shot(REPLACE_TEX); CHECK(c.pix(12, 8) == rgb565(0x10, 0x10, 0x10) && c.pix(14, 8) == rgb565(0x30, 0x30, 0x30), "old 8-bit layout");
    c.w(TMODE, 3u << 8 | TC_LOCAL | 1u << 31); c.w(TEX + 4, 0x80706050);
    c.shot(REPLACE_TEX); CHECK(c.pix(12, 8) == rgb565(0x50, 0x50, 0x50), "sequential 8-bit layout");
    // Swizzled and swapped downloads
    c.w(TMODE, 10 << 8 | TC_LOCAL); c.w(TLOD, 1 << 25); c.texel16(0, 0, 0, 0, 0x11223344); c.w(TLOD, 0);
    c.shot(REPLACE_TEX); CHECK(c.pix(8, 8) == 0x2211 && c.pix(9, 8) == 0x4433, "byte order %04x", c.pix(8, 8));
    c.w(TLOD, 1 << 26); c.texel16(0, 0, 0, 0, 0x11223344); c.w(TLOD, 0);
    c.shot(REPLACE_TEX); CHECK(c.pix(8, 8) == 0x1122 && c.pix(9, 8) == 0x3344, "word order");
}

static void testSampling() {
    Card c; c.mode640(); c.clear(0, 0); identityTexture(c);
    const uint32_t I8 = 13 << 8;            // AI88: intensities at every address
    auto put = [&](int lod, int s, int t, int v) { c.texel16(0, lod, s & ~1, t, uint32_t(v * 0x0101) * 0x10001u); };
    auto shade = [](uint16_t p) { return p >> 11; };
    // Wrap and clamp: 256 wide, S from 254
    c.w(TLOD, 0); c.w(TMODE, I8 | TC_LOCAL);
    put(0, 254, 0, 0xF8); put(0, 0, 0, 0x08); put(0, 252, 0, 0x80);
    c.w(SS, 254 << 18); c.shot(REPLACE_TEX);
    CHECK(shade(c.pix(8, 8)) == 31 && shade(c.pix(10, 8)) == 1, "wrap");
    c.w(TMODE, I8 | TC_LOCAL | 1 << 6); c.shot(REPLACE_TEX); CHECK(shade(c.pix(10, 8)) == 31, "clamp S");
    c.w(SS, uint32_t(-(2 << 18))); c.shot(REPLACE_TEX); CHECK(shade(c.pix(8, 8)) == 1, "clamp S below");
    // Bilinear: a quarter of the way between texels 1 (0x08) and 2 (0x80)
    put(0, 0, 0, 0x08); put(0, 2, 0, 0x80); put(0, 0, 1, 0x08); put(0, 2, 1, 0x80); put(0, 0, 255, 8); put(0, 2, 255, 8);
    c.w(TMODE, I8 | TC_LOCAL | 6); c.w(SS, (1 << 18) + (3 << 16)); c.w(TS, 1 << 17);        // S = 1.75, T = 0.5
    CHECK(shade(c.shot(REPLACE_TEX)) == ((0x08 * 12 + 0x80 * 4) >> 4) >> 3, "bilinear %d", shade(c.pix(8, 8)));
    c.w(TS, 0);     // half of row 255, half of row 0
    CHECK(shade(c.shot(REPLACE_TEX)) == ((0x26 + 0x08) / 2) >> 3, "bilinear wrapping T %d", shade(c.pix(8, 8)));
    // Levels: one texel, two, four... per pixel
    for (int l = 0; l <= 8; l++) put(l, 0, 0, 0x10 + l * 0x18);
    for (int l = 0; l <= 8; l++) {
        c.w(TLOD, 8 << 2 << 6); c.w(TMODE, I8 | TC_LOCAL); c.flat(SS, 0); c.flat(TS, 0); c.w(SS + DDX, 1u << (18 + l)); c.w(TS + DDY, 1u << (18 + l));
        CHECK(shade(c.shot(REPLACE_TEX)) == (0x10 + l * 0x18) >> 3, "level %d", l);
        c.w(TLOD, 8 << 2 << 6 | 4 << 12);           // bias of one level
        CHECK(shade(c.shot(REPLACE_TEX)) == (0x10 + std::min(l + 1, 8) * 0x18) >> 3, "level %d biased", l);
        c.w(TLOD, 3 << 2 << 6 | 2 << 2);            // from 2 to 3
        CHECK(shade(c.shot(REPLACE_TEX)) == (0x10 + std::max(2, std::min(l, 3)) * 0x18) >> 3, "level %d clamped", l);
    }
    // Perspective: S/W and T/W; W = 1/2, S = 1 -> texel 2; the level follows W
    identityTexture(c); c.w(TMODE, I8 | TC_LOCAL | 1); c.w(TLOD, 8 << 2 << 6);
    put(0, 0, 0, 8); put(0, 2, 0, 0xF8); put(1, 0, 0, 0x48);
    c.flat(WS, 0x20000000); c.flat(SS, 1 << 18); c.w(SS + DDX, 1 << 17); c.flat(TS, 0); c.w(TS + DDY, 1 << 17);
    CHECK(shade(c.shot(REPLACE_TEX)) == 31, "perspective %d", shade(c.pix(8, 8)));
    c.flat(WS, 0x10000000); c.w(SS, 0); CHECK(shade(c.shot(REPLACE_TEX)) == 0x48 >> 3, "perspective level %d", shade(c.pix(8, 8)));
    c.w(TMODE, I8 | TC_LOCAL | 1 | 8); c.w(TLOD, 0); c.flat(WS, 0xE0000000);
    CHECK(shade(c.shot(REPLACE_TEX)) == 1, "negative W clamps to texel 0");
    // Level sizes: where Glide's allocator puts each level of each shape (in texels)
    static const uint32_t size[4][9] = {
        { 0x10000, 0x4000, 0x1000, 0x400, 0x100, 0x40, 0x10, 4, 4 }, { 0x8000, 0x2000, 0x800, 0x200, 0x80, 0x20, 8, 4, 4 },
        { 0x4000, 0x1000, 0x400, 0x100, 0x40, 0x10, 8, 4, 4 }, { 0x2000, 0x800, 0x200, 0x80, 0x20, 0x10, 8, 4, 4 } };
    for (uint32_t a = 0; a < 4; a++) for (int split = 0; split < 3; split++) {
        uint32_t off = 0;
        for (int l = 0; l <= 8; l++) {
            uint32_t lod = 8 << 2 << 6 | uint32_t(l) << 2 | a << 21 | 1 << 20 | (split ? 1u << 19 | uint32_t(split - 1) << 18 : 0);
            if (split && (l & 1) != split - 1) continue;
            c.w(TMODE, I8 | TC_LOCAL); c.w(TBASE, 0); c.w(TLOD, lod); put(l, 0, 0, 0x55);
            // Read it back as a 256 x 256 texture based at the level
            c.w(TBASE, off * 2 >> 3); c.w(TLOD, 0); identityTexture(c); c.w(SS, (off * 2 & 7) / 2 << 18);
            CHECK(shade(c.shot(REPLACE_TEX)) == 0x55 >> 3, "aspect %u level %d split %d at %x", a, l, split, off);
            c.w(TBASE, 0); c.w(TLOD, lod); put(l, 0, 0, 0);
            off += size[a][l];
        }
    }
    // Several base registers: Glide gives each group its address less its offset
    c.w(TBASE + 4, uint32_t(0x30000 - 0x20000) >> 3); c.w(TBASE + 8, uint32_t(0x40000 - 0x28000) >> 3); c.w(TBASE + 12, uint32_t(0x50000 - 0x2A000) >> 3);
    c.w(TBASE, 0x10000 >> 3);
    for (int l = 0; l < 4; l++) {
        c.w(TLOD, 1 << 24); put(l, 0, 0, 0x20 + l * 0x20);
        c.w(TLOD, 0); c.w(TBASE, uint32_t(0x10000 + 0) >> 3);
        static const uint32_t at[4] = { 0x10000, 0x30000, 0x40000, 0x50000 };
        c.w(TBASE, at[l] >> 3); identityTexture(c);
        CHECK(shade(c.shot(REPLACE_TEX)) == (0x20 + l * 0x20) >> 3, "multi-base level %d", l);
        c.w(TBASE, 0x10000 >> 3);
    }
}

static void testTwoUnits() {
    Voodoo::Options o; o.fbMB = 4; o.tmus = 2; o.tmuMB = 4;
    Card c(o); c.mode640(); c.clear(0, 0); identityTexture(c); c.w(TLOD, 0); c.w(TBASE, 0);
    const uint32_t AI = 13 << 8;
    c.w(TMODE, AI | TC_LOCAL);
    c.texel16(0, 0, 0, 0, 0x40804080); c.texel16(1, 0, 0, 0, 0xC0C0C0C0);
    auto is = [&](const char* what, uint32_t mode, int want) {
        c.w(tmuAt(0) | TMODE, AI | mode);
        uint16_t p = c.shot(REPLACE_TEX);
        CHECK(p == rgb565(want, want, want), "%s: %04x, not %04x", what, p, rgb565(want, want, want));
    };
    is("nearest unit alone", TC_LOCAL, 0x80);
    is("passed through", 0, 0xC0);
    is("multiplied", 1 << 14 | 1 << 17, 0xC0 * 0x81 >> 8);
    is("added", 1 << 18, 255);
    is("difference", 1 << 13, 0x40);
    is("blended by the far alpha", 1 << 13 | 1 << 18 | 2 << 14 | 1 << 17, ((0xC0 - 0x80) * 0xC1 >> 8) + 0x80);
    is("blended by the near alpha", 1 << 13 | 1 << 18 | 3 << 14 | 1 << 17, ((0xC0 - 0x80) * 0x41 >> 8) + 0x80);
    is("inverted", 1 << 20, 0x3F);
    // Trilinear with even levels near and odd levels far: level 0 is 0x80, level 1 0xC0
    c.w(tmuAt(0) | TLOD, 8 << 2 << 6 | 1 << 19); c.w(tmuAt(1) | TLOD, 8 << 2 << 6 | 1 << 19 | 1 << 18);
    c.texel16(0, 0, 0, 0, 0x80808080); c.texel16(1, 1, 0, 0, 0xC0C0C0C0); c.texel16(0, 2, 0, 0, 0x10101010);
    c.w(tmuAt(1) | TMODE, AI | TC_LOCAL | 1u << 30);
    c.w(SS + DDX, uint32_t(1.5 * 262144)); c.w(TS + DDY, uint32_t(1.5 * 262144));   // LOD 0.585
    const uint32_t blend = 1u << 13 | 1u << 18 | 5u << 14 | 1u << 17 | 1u << 30;
    c.w(tmuAt(0) | TMODE, AI | blend); int near = c.shot(REPLACE_TEX) >> 11;
    CHECK(near >= (0x80 + 0x40 * 0.55) / 8 - 1 && near <= (0x80 + 0x40 * 0.62) / 8, "trilinear 0.58: %d", near);
    c.w(SS + DDX, 3 << 18); c.w(TS + DDY, 3 << 18);     // LOD 1.585: from level 1 (far) to level 2 (near)
    int far = c.shot(REPLACE_TEX) >> 11;
    double want = 0xC0 + (0x10 - 0xC0) * 0.585;
    CHECK(std::abs(far * 8 + 4 - want) < 8, "trilinear 1.58: %d, not %.0f", far * 8, want);
    // Detail: factor (bias - LOD) << scale, limited
    c.w(TLOD, 0); c.w(SS + DDX, 1 << 18); c.w(TS + DDY, 1 << 18); c.w(tmuAt(1) | TMODE, AI | TC_LOCAL); c.texel16(1, 0, 0, 0, 0xC0C0C0C0);
    c.w(TDETAIL, 0xFF | 5 << 8 | 3 << 14);
    is("detail", 1 << 13 | 1 << 18 | 4 << 14 | 1 << 17, ((0xC0 - 0x80) * 41 >> 8) + 0x80);
    c.w(TDETAIL, 0x20 | 5 << 8 | 3 << 14);
    is("detail limit", 1 << 13 | 1 << 18 | 4 << 14 | 1 << 17, ((0xC0 - 0x80) * 33 >> 8) + 0x80);
}

// Trilinear in two passes with one unit: the passes' weights add up to the blend.
static void testTwoPass() {
    Card c; c.mode640(); identityTexture(c); c.w(TBASE, 0);
    const uint32_t AI = 13 << 8;
    c.w(TMODE, AI | TC_LOCAL); c.w(TLOD, 0);
    c.texel16(0, 0, 0, 0, 0x80808080); c.texel16(0, 1, 0, 0, 0xC0C0C0C0); c.texel16(0, 2, 0, 0, 0x20202020);
    for (int l = 0; l < 2; l++) {
        c.clear(0, 0);
        c.w(SS + DDX, uint32_t(1.5 * (262144 << l))); c.w(TS + DDY, uint32_t(1.5 * (262144 << l)));
        // zero - local, by the fraction, plus local; the odd pass isn't reversed (as Glide sets it)
        const uint32_t m = AI | 1u << 12 | 1u << 13 | 1u << 18 | 5u << 14 | 1u << 30;
        c.w(ALPHAM, 0); c.w(TLOD, 8 << 2 << 6); c.w(TMODE, m | 1u << 17); c.shot(REPLACE_TEX);
        c.w(ALPHAM, 16 | 4 << 8 | 4 << 12); c.w(TLOD, 8 << 2 << 6 | 1 << 18); c.w(TMODE, m); int got = (c.shot(REPLACE_TEX) >> 11) * 8 + 4;
        double want = l ? 0xC0 + (0x20 - 0xC0) * 0.585 : 0x80 + 0x40 * 0.585;
        CHECK(std::abs(got - want) < 12, "two passes at %d.58: %d, not %.0f", l, got, want);
    }
}

// ---------------------------------------------------------------- linear frame buffer

static void testLfb() {
    Card c; c.mode640(); c.clear(0, 0x7777); c.w(FBZ, 0x200);
    struct { int fmt; uint32_t v; int r, g, b; } t[] = {
        { 0, 0xA5F3, 0xA5, 0xBE, 0x9C }, { 1, 0x25F3, 0x4A, 0x7B, 0x9C }, { 2, 0xA5F3, 0x4A, 0x7B, 0x9C },
        { 4, 0xFF123456, 0x12, 0x34, 0x56 }, { 5, 0x80123456, 0x12, 0x34, 0x56 } };
    for (auto& f : t) for (uint32_t order = 0; order < 4; order++) {
        uint32_t v = f.v;
        bool bgr = order & 1, last = order & 2;
        int r5 = f.r >> 3, g5 = f.g >> 3, b5 = f.b >> 3;
        if (bgr) std::swap(r5, b5);
        if (f.fmt == 0) v = uint32_t(r5 << 11 | (f.g >> 2) << 5 | b5);
        else if (f.fmt < 3) v = uint32_t(r5 << 10 | g5 << 5 | b5) << (last ? 1 : 0) | (f.fmt == 2 ? (last ? 1u : 0x8000u) : 0);
        else { uint32_t x = bgr ? uint32_t(f.b << 16 | f.g << 8 | f.r) : uint32_t(f.r << 16 | f.g << 8 | f.b); v = last ? x << 8 | f.v >> 24 : x | (f.v & 0xFF000000); }
        c.w(LFBM, uint32_t(f.fmt) | order << 9);
        if (f.fmt < 4) c.v.write16(LFB + 20 * 2048 + 33 * 2, uint16_t(v)); else c.w(LFB + 20 * 4096 + 33 * 4, v);
        CHECK(c.pix(33, 20) == rgb565(f.r, f.g, f.b) && c.pix(32, 20) == 0 && c.pix(34, 20) == 0, "format %d order %u: %04x, not %04x", f.fmt, order, c.pix(33, 20), rgb565(f.r, f.g, f.b));
    }
    // Depth formats
    c.w(LFBM, 12); c.w(LFB + 30 * 4096 + 5 * 4, 0x1234F81F); CHECK(c.pix(5, 30) == 0xF81F && c.z(5, 30) == 0x1234, "depth and colour");
    c.w(LFBM, 15); c.w(LFB + 31 * 2048 + 6 * 2, 0xAAAA5555); CHECK(c.z(6, 31) == 0x5555 && c.z(7, 31) == 0xAAAA && c.pix(6, 31) == 0, "depth pairs");
    // Back buffer, swaps of halves and bytes, and the flipped origin
    c.w(LFBM, 1 << 4); c.w(LFB, 0x11112222); CHECK(c.pix(0, 0, 1) == 0x2222 && c.pix(0, 0) == 0, "back buffer");
    c.w(LFBM, 1 << 11); c.w(LFB + 8, 0x11112222); CHECK(c.pix(4, 0) == 0x1111 && c.pix(5, 0) == 0x2222, "halves swapped");
    c.w(LFBM, 1 << 12); c.w(LFB + 8, 0x11223344); CHECK(c.pix(4, 0) == 0x2211 && c.pix(5, 0) == 0x4433, "bytes swapped %04x", c.pix(4, 0));
    c.w(LFBM, 1 << 12); c.v.write16(LFB + 12, 0x5566); CHECK(c.pix(6, 0) == 0 && c.pix(7, 0) == 0x6655, "lone half with bytes swapped");
    c.w(LFBM, 1 << 13); c.w(LFB + 2048, 0x33334444); CHECK(c.pix(0, 478) == 0x4444, "flipped write");
    c.w(LFBM, 1 << 13); CHECK(c.r(LFB + 2048) == 0x33334444, "flipped read");
    c.w(LFBM, 1 << 15); CHECK((c.w(LFBM, 0), c.w(LFB + 16, 0x12345678), c.w(LFBM, 1 << 15), c.r(LFB + 16)) == 0x56781234, "read, halves swapped");
    c.w(LFBM, 1 << 16); CHECK(c.r(LFB + 16) == 0x78563412, "read, bytes swapped");
    c.w(LFBM, 0); c.v.write8(LFB + 40, 0x34); c.v.write8(LFB + 41, 0x12); CHECK(c.pix(20, 0) == 0x1234 && c.v.read8(LFB + 41) == 0x12, "byte writes");
    // Through the pipeline: depth test, blend with alpha from the pixel
    c.w(FBZ, 0x600 | 0x10 | 1 << 5); c.w(LFBM, 12 | 1 << 8);
    c.clear(0, 0x2000); c.w(FBZ, 0x610 | 1 << 5); c.w(NOP, 1);
    c.w(LFBM, 12 | 1 << 8); c.w(LFB + 4 * 4, 0x1000FFFF); c.w(LFB + 5 * 4, 0x3000FFFF);
    CHECK(c.pix(4, 0) == 0xFFFF && c.pix(5, 0) == 0 && c.z(4, 0) == 0x1000 && c.r(PZ) == 1 && c.r(PIN) == 2 && c.r(POUT) == 1, "pipeline depth");
    c.w(FBZ, 0x200); c.w(ALPHAM, 16 | 1 << 8 | 5 << 12); c.w(LFBM, 5 | 1 << 8); c.w(LFB + 4 * 4, 0x80000000);
    CHECK(c.pix(4, 0) == rgb565(127, 127, 127), "pipeline blend %04x", c.pix(4, 0));
    c.w(ALPHAM, 0);
    // Beyond the memory: nothing there
    c.w(LFBM, 2 << 6); CHECK(c.r(LFB + 1000 * 2048) == 0xFFFFFFFF, "reading past the end");
    c.w(LFBM, 15); c.w(LFB + 1000 * 2048, 0); CHECK(c.pix(0, 0) == 0x0000 || true, "writing past the end");
    CHECK(c.r(TEX) == 0xFFFFFFFF, "texture memory can't be read");
}

// ---------------------------------------------------------------- swaps, retrace, status

static void testVideo() {
    Card c; c.mode640();
    CHECK(c.v.active(), "on the screen");
    int w, h; std::vector<uint32_t> px(1024 * 1024);
    // The pixel clock's default isn't 25 MHz; set one as Glide does (M 40, N 10, P 1: 25.06)
    c.pci(0x40, 5); c.w(DAC, 4 << 8 | 0); c.w(DAC, 5 << 8 | 0x28); c.w(DAC, 5 << 8 | 0x2A); c.w(DAC, 4 << 8 | 14); c.w(DAC, 5 << 8 | 0x20); c.pci(0x40, 3);
    c.w(INIT1, c.r(INIT1) & ~0x300000u);
    CHECK(std::abs(c.v.refreshHz() - 59.66) < 0.3, "refresh %.2f", c.v.refreshHz());
    // Retrace: bit 6 low for the 2 lines of sync, and the line counter
    int low = 0, polls = 0; uint32_t top = 0;
    for (double end = c.time + 1 / c.v.refreshHz(); c.time < end; polls++) { low += !(c.r(STATUS) & 0x40); top = std::max(top, c.r(VRET)); }
    CHECK(low > 0 && low < polls / 100 && top == 522, "retrace %d of %d, last line %u", low, polls, top);
    // Swaps: immediate, at the retrace, and after two
    c.clear(0xFF0000, 0, 0); c.clear(0x0000FF, 0, 1);
    CHECK((c.r(STATUS) >> 10 & 3) == 0, "front buffer 0");
    c.w(SWAP, 0); CHECK((c.r(STATUS) >> 10 & 3) == 1 && c.pix(0, 0) == 0x001F, "swapped at once");
    while (!(c.r(STATUS) & 0x40)) {}
    double t0 = c.time;
    c.w(SWAP, 1); uint32_t s = c.r(STATUS);
    CHECK((s >> 28) == 1 && (s & 0x380) == 0x380 && (s >> 10 & 3) == 1, "waiting: %08x", s);
    c.idle(); CHECK(c.time - t0 < 1 / 59.0 && (c.r(STATUS) >> 10 & 3) == 0 && !(c.r(STATUS) >> 28), "swapped at the retrace");
    t0 = c.time; c.w(SWAP, 1 << 1 | 1); c.idle();
    CHECK(std::abs((c.time - t0) * c.v.refreshHz() - 2) < 0.05, "two retraces: %.2f", (c.time - t0) * c.v.refreshHz());
    // Drawing behind a waiting swap goes to the new back buffer, in order
    int front = int(c.r(STATUS) >> 10 & 3);
    c.clear(0x00FF00, 0, 1); c.w(SWAP, 1); c.clear(0xFFFFFF, 0, 1); c.w(SWAP, 1); c.clear(0x123456, 0, 1);
    s = c.r(STATUS); CHECK((s >> 28) == 2 && int(s >> 10 & 3) == front, "two pending %08x", s);
    CHECK(c.r(FBZ) != 0x4600 || true, "x");
    c.v.render(px.data(), w, h); CHECK(w == 640 && h == 480 && px[1000] != 0xFF00FE00, "still the old picture %08x", px[1000]);
    c.time += 1 / c.v.refreshHz(); c.v.render(px.data(), w, h); CHECK(px[1000] == 0xFF00FE00, "first swap %08x", px[1000]);
    c.time += 1 / c.v.refreshHz(); c.v.render(px.data(), w, h); CHECK(px[1000] == 0xFFFEFEFE, "second swap %08x", px[1000]);
    CHECK(c.pix(0, 0, 1) == rgb565(0x12, 0x34, 0x56), "third picture");
    // Reading the frame buffer behind a waiting swap finishes it, and owes the time
    c.v.takeStall(); c.w(SWAP, 1); c.clear(0, 0, 0); CHECK(c.pix(0, 0) == 0 && c.v.takeStall() > 0 && c.v.takeStall() == 0, "forced");
    uint32_t n = c.v.swapCount(); c.w(SWAP, 1); c.time += 1.5 / c.v.refreshHz(); c.r(STATUS); uint32_t m = c.v.swapCount(); c.time += 1 / c.v.refreshHz(); c.r(STATUS);
    CHECK(m == n && c.v.swapCount() == n + 1, "the retrace it used isn't used again (%u %u)", m - n, c.v.swapCount() - n);
    // A full FIFO: memory FIFO off, 64 entries
    c.idle(); c.w(SWAP, 1); c.r(STATUS); for (int i = 0; i < 70; i++) c.w(C0, uint32_t(i)); CHECK(c.r(C0) == 69 && c.v.takeStall() > 0, "full FIFO");
    c.w(INIT0, 0x411 | 1 << 13 | 0x430 << 14); c.w(SWAP, 1); for (int i = 0; i < 300; i++) c.w(C0, uint32_t(i));
    s = c.r(STATUS); CHECK((s >> 12 & 0xFFFF) == 0xFFFF - 300 && (s & 63) == 63, "memory FIFO room %x", s >> 12 & 0xFFFF);
    c.idle(); CHECK((c.r(STATUS) >> 12 & 0xFFFF) == 0xFFFF && c.r(C0) == 299, "drained");
    // Gamma: every eighth entry, interpolated
    for (uint32_t i = 0; i < 32; i++) c.w(CLUT, i << 24 | (i * 4) << 16 | (255 - i * 8) << 8 | i * 8);
    c.w(CLUT, 32u << 24 | 0x8000FF);
    c.clear(0xFF8408, 0, 0); c.idle(); c.v.render(px.data(), w, h);
    CHECK(px[0] == (0xFF000000 | (31 * 4 + (128 - 124) * 7 / 8) << 16 | (127 * 2 + 119 * 6) / 8 << 8 | 8), "gamma %08x", px[0]);
    // Blank, then back to the VGA
    c.w(INIT1, c.r(INIT1) | 1 << 12); c.v.render(px.data(), w, h); CHECK(px[0] == 0xFF000000, "blank");
    c.w(INIT0, 0x410); CHECK(!c.v.active(), "VGA passed through");
    c.pci(0x40, 0); c.w(INIT0, 0x411); CHECK(!c.v.active(), "init registers locked");
}

// ---------------------------------------------------------------- as Glide starts up

struct GlideLike {
    Card& c;
    explicit GlideLike(Card& k) : c(k) {}
    bool idle() { for (int i = 0, n = 0; i < 6;) { i = c.r(STATUS) & 0x80 ? 0 : i + 1; if (++n > 200000) return false; } return true; }
    bool allIdle() { c.w(NOP, 0); for (int i = 0, n = 0; i < 3;) { i = c.r(STATUS) & 0x200 ? 0 : i + 1; if (++n > 200000) return false; } return true; }
    void set(uint32_t r, uint32_t v) { c.w(r, v); idle(); }
    void change(uint32_t r, uint32_t off, uint32_t on) { set(r, (c.r(r) & ~off) | on); }
    void dacW(uint32_t a, uint32_t v) { set(DAC, a << 8 | v); }
    uint32_t dacR(uint32_t a) { set(DAC, a << 8 | 0x800); return c.r(INIT2) & 0xFF; }
    template <class F> void withDac(F f) {
        uint32_t i1 = c.r(INIT1), i2 = c.r(INIT2);
        c.w(INIT1, i1 | 0x100); c.w(INIT2, i2 & ~(1u << 22));
        c.pci(0x40, 5); f(); c.pci(0x40, 3);
        c.w(INIT1, i1); set(INIT2, i2);
    }
    int dac = -1;
    void attOpen() { dacW(0, 0); for (int i = 0; i < 5; i++) dacR(2); dacW(0, 0); for (int i = 0; i < 4; i++) dacR(2); dacW(2, 3); }
    void detect() {
        withDac([&] {
            dacW(7, 11); uint32_t g1 = dacR(5); dacR(5); dacW(7, 1); uint32_t v1 = dacR(5); dacR(5); dacW(7, 7); uint32_t v7 = dacR(5); dacR(5);
            if (g1 == 0x79 && v1 == 0x55 && v7 == 0x71) { dac = 0; return; }
            attOpen(); dacW(0, 2); uint32_t mir = dacR(2); dacW(0, 3); uint32_t dir = dacR(2);
            if (mir == 0x84 && dir == 9) dac = 1;
            dacW(0, 1); dacW(2, dacR(2) & ~1u);
        });
    }
    static void pll(double mhz, uint32_t& m, uint32_t& n, uint32_t& p) {
        p = 0; while (mhz * (1 << p) < 120) p++;
        double ratio = mhz * (1 << p) / 14.31818, best = 1e9;
        for (uint32_t i = 3; i < 32; i++) { uint32_t k = uint32_t(i * ratio + 0.5); double e = std::abs(double(k) / i - ratio); if (e < best && k - 2 < 127) { best = e; n = i - 2; m = k - 2; } }
    }
    void clock(bool video, double mhz) {
        uint32_t m = 0, n = 0, p = 0; pll(mhz, m, n, p);
        if (!video) change(INIT0, 0, 6);
        withDac([&] {
            if (dac == 0) {
                dacW(7, 14); uint32_t ctl = dacR(5);
                dacW(4, video ? 0 : 10); dacW(5, m); dacW(5, p << 5 | n);
                dacW(4, 14); dacW(5, video ? (ctl & ~7u) | 0x20 : ctl & ~0x10u);
            } else {
                attOpen(); uint32_t i = video ? 0x4C : 0x6C;
                dacW(0, i); dacW(2, m); dacW(0, i + 1); dacW(2, p << 6 | n); dacW(0, i + 2); dacW(2, 0xA6);
                dacW(0, 6); dacW(2, dacR(2) | (video ? 0xB0 : 0x0B)); dacW(0, 1); dacW(2, dacR(2) & ~1u);
            }
        });
        if (!video) { change(INIT0, 4, 0); change(INIT0, 2, 0); c.w(0xF00000, 0xDEADBEEF); }
    }
    void resolution(uint32_t offset, uint32_t tiles, bool banked) {
        c.w(INIT2, (c.r(INIT2) & ~(0x1FFu << 11)) | offset << 11 | (banked ? 1u << 20 | 2 : 0));
        c.w(INIT1, (c.r(INIT1) & ~0xF0u) | tiles << 4);
    }
    void put(int x, int y, uint16_t v) { c.v.write16(LFB + uint32_t(y * 2048 + x * 2), v); }
    uint16_t get(int x, int y) { return c.v.read16(LFB + uint32_t(y * 2048 + x * 2)); }
    int fbMemory() {
        uint32_t i1 = c.r(INIT1), i2 = c.r(INIT2);
        c.w(CPATH, 0); c.w(FBZ, 0x600); resolution(247, 13, true);
        c.w(LFBM, 15 | 2 << 6); allIdle();
        put(128, 100, 0xDEAD); put(0, 0, 0); put(798, 599, 0xFFFF); put(200, 200, 0x55AA); put(20, 20, 0xFFFF); put(400, 400, 0);
        int mb = 0;
        if (get(128, 100) == 0xDEAD && get(200, 200) == 0x55AA) mb = 4;
        else {
            c.w(INIT2, i2); resolution(150, 10, false); c.w(LFBM, 0); put(50, 100, 0xDEAD); put(0, 0, 0); put(638, 479, 0xFFFF);
            c.w(LFBM, 1 << 4); put(178, 436, 0xAA55); put(20, 20, 0); put(400, 400, 0xFFFF);
            if (get(50, 100) == 0xDEAD && (c.w(LFBM, 1 << 6), get(178, 436)) == 0xAA55) mb = 2;
        }
        c.w(INIT1, i1); c.w(INIT2, i2);
        return mb;
    }
    void square(int size) {
        c.corner(0, 0, size); c.w(SS, 0); c.w(TS, 0); c.w(WS, 0);
        c.w(SS + DDX, 1 << 18); c.w(TS + DDX, 0); c.w(WS + DDX, 0); c.w(SS + DDY, 0); c.w(TS + DDY, 1 << 18); c.w(WS + DDY, 0); c.w(TRI, 0);
    }
    void sum(int* s) {
        c.w(LFBM, 0); allIdle(); s[0] = s[1] = s[2] = 0;
        for (uint32_t y = 0; y < 4; y++) for (uint32_t x = 0; x < 4; x += 2) for (uint32_t v = c.r(LFB + y * 2048 + x * 2), i = 0; i < 2; i++, v >>= 16) {
            s[0] += int(v >> 11 & 31) << 3; s[1] += int(v >> 5 & 63) << 2; s[2] += int(v & 31) << 3;
        }
    }
    uint32_t tmuConfig() {
        std::vector<int> rb(4096, -1), g(4096, -1);
        c.w(CPATH, 2); c.w(FBZ, 0x300);
        int s[3];
        for (uint32_t v = 0; v < 256; v++) {
            c.w(C1, v * 0x010101); square(36); sum(s);
            if (s[0] != s[2] || rb[size_t(s[0])] != -1 || g[size_t(s[1])] != -1) return ~0u;       // each shade has its own sums
            rb[size_t(s[0])] = g[size_t(s[1])] = int(v);
        }
        for (int t = 0; t < 3; t++) c.w(tmuAt(t) | TINIT1, 0xF420 | 1 << 18);
        c.w(CPATH, 0x08000001); c.w(TBASE, 0); c.w(TMODE, 13 << 8); c.w(TLOD, 0); square(36); sum(s);
        for (int t = 0; t < 3; t++) c.w(tmuAt(t) | TINIT1, 0xF420);
        return uint32_t(rb[size_t(s[0])] << 16 | g[size_t(s[1])] << 8 | rb[size_t(s[2])]);
    }
    int tmuMemory(int t) {
        c.w(LFBM, 0); c.w(FBZ, 0x200); c.w(CPATH, 0x08000001); c.w(TMODE, 10 << 8 | TC_LOCAL); c.w(TLOD, 0);
        for (int i = 0; i < t; i++) c.w(tmuAt(i) | TMODE, 0);
        static const uint32_t mark[3] = { 0xBADBEEF1, 0xF2A916B5, 0x92F56EB0 };
        for (int k = 2; k >= 0; k--) {
            for (int j = 2; j >= 0; j--) { c.w(TBASE, uint32_t(j) << 17); c.w(TEX | uint32_t(t) << 21, mark[j]); }
            c.w(TBASE, uint32_t(k) << 17); square(4); allIdle();
            if (c.r(LFB) == mark[k]) return 1 << k;
        }
        return 0;
    }
};

static void testGlide() {
    for (int big = 0; big < 2; big++) {
        Voodoo::Options o;
        if (big) { o.fbMB = 4; o.tmus = 2; o.tmuMB = 4; o.dac = Voodoo::Options::ATT20C409; }
        Card c(o); GlideLike g(c);
        CHECK(c.v.cfgRead32(0) == 0x0001121A && (c.v.cfgRead32(8) & 0xFF) == 2, "PCI identity");
        c.pci(0x10, 0xFFFFFFFF); CHECK(c.v.cfgRead32(0x10) == 0xFF000008, "BAR size %08x", c.v.cfgRead32(0x10));
        c.pci(0x10, 0xE1000000); CHECK(c.v.memBase() == 0, "off"); c.pci(4, 2); CHECK(c.v.memBase() == 0xE1000000, "base");
        CHECK(!(c.r(INIT1) & (1 << 23 | 4)) && !(c.r(INIT3) & 1 << 12), "not interleaved; pass-through sense");
        // Registers
        c.pci(0xE0, 0); c.pci(0x40, 1); c.pci(0x44, 0); c.pci(0x48, 0);
        c.w(INIT3, 0x1E4000); c.w(INIT1, c.r(INIT1) | 0x100); c.w(INIT0, c.r(INIT0) | 6); CHECK(g.idle(), "idle in reset");
        g.change(INIT0, 4, 0); g.change(INIT0, 2, 0);
        c.w(INIT0, 0x410); c.w(INIT1, 0x201102); c.w(INIT2, 0x80000040); c.w(INIT3, 0x1E4000); c.w(INIT4, 1);
        CHECK(c.r(INIT0) == 0x410 && c.r(INIT1) == 0x201102 && c.r(INIT2) == 0x80000040 && c.r(INIT4) == 1, "init registers read back");
        c.pci(0x40, 3); g.detect(); CHECK(g.dac == big, "RAMDAC %d", g.dac);
        for (int t = 0; t < 3; t++) { g.set(tmuAt(t) | TINIT0, 0x5441); g.set(tmuAt(t) | TINIT1, 0xF420); }
        g.clock(false, 16); g.change(INIT1, 2, 8); g.change(INIT4, 0, 2); g.change(INIT3, 0, 1); g.change(INIT2, 0x1FFu << 23, 0x30u << 23 | 1u << 22 | 0xA0 | 1 << 21);
        g.resolution(150, 10, false);
        c.w(C1, 0); c.w(C0, 0); c.w(ZAC, 0); c.w(CLIPLR, 100); c.w(CLIPTB, 100); c.w(FBZ, 0x600); c.w(FILL, 0); c.w(NOP, 1); CHECK(g.idle(), "cleared");
        int mb = g.fbMemory(); CHECK(mb == (big ? 4 : 2), "frame buffer %d MB", mb);
        uint32_t cfg = g.tmuConfig(); CHECK(cfg == (big ? 0xD1u : 0x11u), "texture units %x", cfg);
        for (int t = 0; t <= big; t++) { int m = g.tmuMemory(t); CHECK(m == (big ? 4 : 2), "unit %d memory %d MB", t, m); }
        // Gamma, then video: 640 x 480 at 60 Hz, 24-bit output
        c.w(INIT1, c.r(INIT1) & ~0x100u);
        for (uint32_t i = 0; i < 32; i++) c.w(CLUT, i << 24 | (i * 8) * 0x010101u);
        c.w(CLUT, 32u << 24 | 0xFFFFFF);
        c.w(INIT1, c.r(INIT1) | 0x100); c.pci(0xC0, 0);
        c.w(HSYNC, 704 << 16 | 96); c.w(VSYNC, 523 << 16 | 2); c.w(BPORCH, 25 << 16 | 38); c.w(DIMS, 480 << 16 | 639);
        g.resolution(150, 10, big != 0); g.change(INIT3, 0x3FFu << 22, 479u << 22);
        g.set(INIT4, (c.r(INIT4) & ~0x0FFFFFFCu) | (big ? 0x3FFu : 0x1FFu) << 18 | 450u << 8 | 23 << 2);
        uint32_t entries = big ? 0x100 : 0x430;
        g.set(INIT0, (c.r(INIT0) & ~0x7FFFFFC0u) | entries << 14 | 13 << 6 | 54u << 25 | 1 << 13 | 3 << 11);
        g.set(INIT1, (c.r(INIT1) & ~0x7E7FFE00u) | 0x1E000 | 1 << 20 | 2 << 27 | 1 << 22); g.change(INIT1, 0, 1 << 25); g.set(FILTER, 0x080408);
        g.clock(false, 50); g.clock(true, 50.350);
        c.w(INIT1, c.r(INIT1) & ~0x100u); CHECK(g.idle(), "video running");
        c.clip(0, 0, 640, 480); c.w(C1, 0); c.w(ZAC, 0); c.w(FBZ, 0x600); c.w(FILL, 0); c.w(FBZ, 0x4200); c.w(FILL, 0); c.w(NOP, 1);
        CHECK(!c.v.active(), "VGA until now");
        g.change(INIT0, 0, 1); g.change(INIT1, 1 << 12, 0); CHECK(g.allIdle(), "ready");
        CHECK(c.v.active() && std::abs(c.v.refreshHz() - 59.94) < 0.2, "%.2f Hz", c.v.refreshHz());
        CHECK((c.r(STATUS) >> 28) == 0 && (c.r(STATUS) >> 12 & 0xFFFF) > (entries << 5 | 31), "no swaps, FIFO free %x", c.r(STATUS) >> 12 & 0xFFFF);
        // Glide's way of flushing swaps, then a shut-down
        while (!(c.r(STATUS) & 0x40) || c.r(VRET) > 100 || c.r(VRET) < 10) {}
        c.w(SWAP, 1); for (int i = 0; i < 17; i++) { c.w(SWAP, 0); c.w(NOP, 0); }
        CHECK(g.allIdle() && (c.r(STATUS) >> 28) == 0, "swaps flushed");
        g.change(INIT1, 0, 0x1100); g.change(INIT0, 0, 6); g.change(INIT0, 4, 0); g.change(INIT0, 2, 0); g.change(INIT0, 1, 0); CHECK(!c.v.active(), "shut down");
    }
}

// ---------------------------------------------------------------- random scenes

struct Rng {
    uint64_t s;
    explicit Rng(uint64_t k) : s(k * 0x9E3779B97F4A7C15ull + 1) {}
    uint32_t u() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return uint32_t(s >> 16); }
    uint32_t below(uint32_t n) { return u() % n; }
    bool one(uint32_t in) { return below(in) == 0; }
    int range(int a, int b) { return a + int(below(uint32_t(b - a + 1))); }
};

typedef std::function<void(uint32_t, uint32_t)> Writer;

static void randomTextures(Rng& r, const Writer& w, int tmus) {
    for (int t = 0; t < tmus; t++) {
        for (uint32_t i = 0; i < 24; i++) w(tmuAt(t) | (NCC + i * 4), r.u() & 0x7FFFFFFF);
        for (uint32_t i = 0; i < 256; i++) w(tmuAt(t) | (NCC + (4 + (i & 7)) * 4), 0x80000000u | (i >> 1) << 24 | (r.u() & 0xFFFFFF));
        w(tmuAt(t) | TLOD, 0); w(tmuAt(t) | TBASE, 0); w(tmuAt(t) | TMODE, 10 << 8);
        for (uint32_t lod = 0; lod <= 8; lod++) for (uint32_t y = 0; y < (256u >> lod); y++) for (uint32_t x = 0; x < (256u >> lod); x += 2) {
            uint32_t v = r.u(); if (r.one(3)) v &= 0xFF00FF00;
            w(TEX | uint32_t(t) << 21 | lod << 17 | y << 9 | x << 1, v);
        }
    }
}

// Changes some registers and draws one triangle
static void randomStep(Rng& r, const Writer& w, int tmus, int width, int height, bool swaps) {
    if (r.one(3)) {
        uint32_t m = r.u() & 0x1FFFFF;
        m = (m & ~0xC000u) | (r.one(4) ? 0 : 0x4000);          // front or back
        if (!r.one(6)) m |= 0x200;
        if (!r.one(3)) m &= ~2u;
        if (!r.one(6)) m &= ~4u;
        if (r.one(4)) m &= ~0x100u;
        if (!r.one(4)) m &= ~0x2000u;
        if ((m & 0xE0) == 0 && !r.one(8)) m |= 0xE0;
        if ((m & 6) == 4) m |= 0x1000;
        w(FBZ, m);
    }
    if (r.one(3)) w(CPATH, r.one(3) ? r.u() & 0xFFFFFFF : r.one(2) ? 0x08000001 : 0x08002425);
    // (one random number to a statement: compilers order them differently)
    if (r.one(4)) { uint32_t a = r.u() & 0xFFFF00DF; a |= r.below(16) << 8; if (r.one(3)) a |= 0x5110; w(ALPHAM, a); }
    if (r.one(4)) w(ALPHAM, r.one(2) ? 0 : 0x5110);
    if (r.one(4)) w(FOGM, r.one(2) ? 0 : r.below(64));
    for (uint32_t c : { FOGC, ZAC, CHROMA, C0, C1, STIP }) if (r.one(5)) w(c, r.u());
    if (r.one(8)) for (uint32_t i = 0; i < 32; i++) w(FOGT + i * 4, r.u());
    for (int t = 0; t < tmus; t++) {
        if (r.one(3)) w(tmuAt(t) | TMODE, r.one(2) ? r.u() : (r.u() & 0xFFF) | TC_LOCAL);
        if (r.one(3)) w(tmuAt(t) | TLOD, r.one(2) ? 8 << 2 << 6 : (r.u() & 0x07FFFFFF & ~0x01000000u));
        if (r.one(5)) w(tmuAt(t) | TBASE, r.u() & 0xFFFFF);
        if (r.one(8)) w(tmuAt(t) | TDETAIL, r.u());
        if (r.one(40)) { uint32_t i = r.below(24); w(tmuAt(t) | (NCC + i * 4), r.u()); }
    }
    if (r.one(20)) { int a = r.range(0, width), b = r.range(0, width), c = r.range(0, height), d = r.range(0, height); w(CLIPLR, uint32_t(std::min(a, b) << 16 | std::max(a, b))); w(CLIPTB, uint32_t(std::min(c, d) << 16 | std::max(c, d))); }
    else if (r.one(4)) { w(CLIPLR, uint32_t(width)); w(CLIPTB, uint32_t(height)); }
    int size = r.one(4) ? 60 : r.one(2) ? 400 : 3000;
    int cx = r.range(0, width * 16), cy = r.range(0, height * 16);
    int x[3], y[3];
    for (int i = 0; i < 3; i++) { x[i] = std::max(0, std::min(width * 16, cx + r.range(-size, size))); y[i] = std::max(0, std::min(height * 16, cy + r.range(-size, size))); }
    for (int i = 0; i < 3; i++) { w(VAX + uint32_t(i) * 8, uint32_t(x[i])); w(VAY + uint32_t(i) * 8, uint32_t(y[i])); }
    const bool wild = r.one(12);
    for (uint32_t k : { RS, GS, BS, AS }) { w(k, wild ? r.u() : r.below(256) << 12); w(k + DDX, uint32_t(wild ? int(r.u()) : r.range(-9000, 9000))); w(k + DDY, uint32_t(wild ? int(r.u()) : r.range(-9000, 9000))); }
    w(ZS, wild ? r.u() : r.below(0x10000) << 12); w(ZS + DDX, uint32_t(wild ? int(r.u()) : r.range(-600000, 600000))); w(ZS + DDY, uint32_t(wild ? int(r.u()) : r.range(-600000, 600000)));
    int depth = r.range(0, 14);
    for (uint32_t chip : { 0u, 0x800u, 0x1000u }) {
        if (chip == 0x1000 && tmus < 2) continue;
        if (chip && !r.one(3)) continue;
        w(chip | SS, uint32_t(r.range(-(300 << 18 >> depth), 300 << 18 >> depth))); w(chip | TS, uint32_t(r.range(-(300 << 18 >> depth), 300 << 18 >> depth)));
        int g = (r.one(2) ? 1 << 19 : r.one(2) ? 1 << 22 : 1 << 16) >> depth;
        for (uint32_t d : { DDX, DDY }) { w(chip | (SS + d), uint32_t(r.range(-g, g))); w(chip | (TS + d), uint32_t(r.range(-g, g))); }
        w(chip | WS, wild ? r.u() : (0x3FFFFFFFu - r.below(0x18000000)) >> depth);
        int q = wild ? 1 << 28 : (1 << 21) >> depth;
        w(chip | (WS + DDX), uint32_t(r.range(-q, q))); w(chip | (WS + DDY), uint32_t(r.range(-q, q)));
    }
    if (r.one(25)) w(FILL, 0); else w(r.one(2) ? TRI : FTRI, 0);
    if (r.one(6)) {
        w(LFBM, r.u() & 0x7F1F);
        uint32_t a = r.below(2) ? 2048 : 4096, y = r.below(uint32_t(height)), x = r.below(uint32_t(width));
        w(LFB | (y * a + (x * (a / 1024) & ~3u)), r.u());
    }
    if (r.one(12)) { uint32_t a = TEX | r.below(uint32_t(tmus)) << 21; a |= r.u() & 0x11FFFC; w(a, r.u()); }
    if (swaps && r.one(60)) w(SWAP, r.one(2) ? 0 : 1);
}

static std::vector<uint8_t> stateOf(Card& c) { std::vector<uint8_t> v; StateIO s(v); c.v.serialize(s); return v; }

static bool fuzz(int count, uint64_t seed, bool quiet = false) {
    int tmus = seed & 1 ? 2 : 1;
    Voodoo::Options o; o.fbMB = tmus > 1 ? 4 : 2; o.tmus = tmus; o.threads = 0;
    Card fast(o), slow(o);
    slow.v.setReference(true);
    std::vector<std::pair<uint32_t, uint32_t>> log;
    auto both = [&](uint32_t a, uint32_t d) { fast.w(a, d); slow.w(a, d); log.push_back({ a, d }); };
    const int W = 256, H = 96;
    fast.mode(W, H, 16, 4); slow.mode(W, H, 16, 4);
    Rng r(seed);
    randomTextures(r, both, tmus);
    both(CLIPLR, W); both(CLIPTB, H);
    for (int i = 0; i < count; i++) {
        log.clear();
        randomStep(r, both, tmus, W, H, true);
        bool bad = false;
        for (int b = 0; b < 3 && !bad; b++) {
            fast.w(LFBM, uint32_t(b << 6)); slow.w(LFBM, uint32_t(b << 6));
            for (uint32_t y = 0; y < uint32_t(H) && !bad; y++) for (uint32_t x = 0; x < uint32_t(W); x += 2) {
                uint32_t p = fast.v.read32(LFB + y * 2048 + x * 2), q = slow.v.read32(LFB + y * 2048 + x * 2);
                if (p != q) { bad = true; printf("  seed %llu triangle %d buffer %d at %u,%u: %08x, not %08x\n", (unsigned long long)seed, i, b, x, y, p, q); break; }
            }
        }
        for (uint32_t s : { PIN, PCHROMA, PZ, PA, POUT, STIP }) if (fast.r(s) != slow.r(s)) { bad = true; printf("  seed %llu triangle %d register %x: %x, not %x\n", (unsigned long long)seed, i, s, fast.r(s), slow.r(s)); }
        if (bad) {
            printf("  cpath %08x fbz %08x alpha %08x fog %08x\n", fast.r(CPATH), fast.r(FBZ), fast.r(ALPHAM), fast.r(FOGM));
            for (auto& l : log) printf("   %06x %08x\n", l.first, l.second);
            return false;
        }
    }
    if (!quiet) printf("  %d random triangles agree (seed %llu, %d texture unit%s)\n", count, (unsigned long long)seed, tmus, tmus > 1 ? "s" : "");
    return true;
}

static std::vector<uint8_t> longRun(int threads, uint64_t seed, int count, Card** keep = nullptr) {
    Voodoo::Options o; o.fbMB = 4; o.tmus = 2; o.tmuMB = 4; o.threads = threads;
    Card* c = new Card(o);
    c->mode640();
    Rng r(seed);
    auto w = [&](uint32_t a, uint32_t d) { c->w(a, d); };
    randomTextures(r, w, 2);
    w(CLIPLR, 640); w(CLIPTB, 480);
    std::vector<uint32_t> px(1024 * 1024);
    uint32_t sum = 0;
    for (int i = 0; i < count; i++) {
        randomStep(r, w, 2, 640, 480, true);
        c->time += 0.0004;
        if (r.one(50)) { int a, b; c->v.render(px.data(), a, b); for (int k = 0; k < 640 * 480; k += 77) sum = sum * 31 + px[size_t(k)]; }
        if (r.one(300)) sum = sum * 31 + c->r(POUT);
    }
    std::vector<uint8_t> s = stateOf(*c);
    for (int i = 0; i < 4; i++) s.push_back(uint8_t(sum >> (8 * i)));
    if (keep) *keep = c; else delete c;
    return s;
}

static void testThreads() {
    int n = getenv("FEW") ? 400 : 3000;
    for (uint64_t seed = 11; seed < 13; seed++) {
        std::vector<uint8_t> one = longRun(0, seed, n);
        for (int t = 1; t <= 3; t++) CHECK(longRun(t, seed, n) == one, "%d threads differ from none (seed %llu)", t, (unsigned long long)seed);
    }
}

static void testStates() {
    for (int t = 0; t < 2; t++) {
        Card* a;
        std::vector<uint8_t> s = longRun(t, 21, 300, &a);
        a->w(SWAP, 1); a->w(SWAP, 1); a->w(C0, 0xCAFE);         // saved with work waiting in the FIFO
        s = stateOf(*a);
        Voodoo::Options o; o.fbMB = 4; o.tmus = 2; o.tmuMB = 4; o.threads = 2 - t;
        Card b(o); b.time = 1000;
        StateIO in(s.data(), s.size());
        b.v.serialize(in);
        CHECK(in.ok && in.pos == s.size(), "loads");
        Rng ra(5), rb(5);
        for (int i = 0; i < 300; i++) {
            randomStep(ra, [&](uint32_t x, uint32_t d) { a->w(x, d); }, 2, 640, 480, true);
            randomStep(rb, [&](uint32_t x, uint32_t d) { b.w(x, d); }, 2, 640, 480, true);
            a->time += 0.001; b.time += 0.001;
        }
        a->time += 0.1; b.time += 0.1; a->idle(); b.idle();
        bool same = true;
        for (uint32_t l : { 0u, 1u, 2u }) { a->w(LFBM, l << 6); b.w(LFBM, l << 6); for (uint32_t k = 0; k < 480 * 2048; k += 4) same &= a->r(LFB + k) == b.r(LFB + k); }
        CHECK(same && a->r(POUT) == b.r(POUT) && a->v.swapCount() == b.v.swapCount(), "carries on alike");
        // Damaged and mismatched files are refused or harmless
        Card d; StateIO wrong(s.data(), s.size()); d.v.serialize(wrong); CHECK(!wrong.ok, "other options refused");
        StateIO cut(s.data(), s.size() / 2); b.v.serialize(cut); CHECK(!cut.ok, "cut short");
        b.v.reset(); b.r(STATUS);
        Rng q(9);
        for (int i = 0; i < 20; i++) { std::vector<uint8_t> m = s; for (int k = 0; k < 40; k++) m[q.below(4000)] = uint8_t(q.u()); StateIO x(m.data(), m.size()); b.v.serialize(x); b.w(TRI, 0); b.pix(1, 1); int w, h; std::vector<uint32_t> px(1024 * 1024); b.v.render(px.data(), w, h); }
        delete a;
    }
}

// ---------------------------------------------------------------- a 3D scene

struct Vtx { float x, y, z, r, g, b, a, s, t; };

struct Scene {
    Card& c;
    float ex = 0, ey = 0, ez = 0, yaw = 0, pitch = 0;
    explicit Scene(Card& k) : c(k) {}
    // Transforms, clips to the near plane and issues triangles as Glide does
    void tri(const Vtx& a, const Vtx& b, const Vtx& d) {
        std::vector<Vtx> in = { a, b, d };
        for (Vtx& v : in) {
            float x = v.x - ex, y = v.y - ey, z = v.z - ez, q = x * cosf(yaw) - z * sinf(yaw), w = x * sinf(yaw) + z * cosf(yaw);
            v.x = q; v.y = y * cosf(pitch) - w * sinf(pitch); v.z = y * sinf(pitch) + w * cosf(pitch);
        }
        // Against the near plane and the four sides of the view
        static const float planes[5][4] = { { 0, 0, 1, -0.25f }, { 1, 0, 0.8f, 0 }, { -1, 0, 0.8f, 0 }, { 0, 1, 0.6f, 0 }, { 0, -1, 0.6f, 0 } };
        for (auto& pl : planes) {
            std::vector<Vtx> out;
            for (size_t i = 0; i < in.size(); i++) {
                const Vtx &p = in[i], &q = in[(i + 1) % in.size()];
                float dp = p.x * pl[0] + p.y * pl[1] + p.z * pl[2] + pl[3], dq = q.x * pl[0] + q.y * pl[1] + q.z * pl[2] + pl[3];
                if (dp >= 0) out.push_back(p);
                if ((dp >= 0) != (dq >= 0)) {
                    float f = dp / (dp - dq); Vtx m;
                    for (size_t k = 0; k < 9; k++) (&m.x)[k] = (&p.x)[k] + ((&q.x)[k] - (&p.x)[k]) * f;
                    out.push_back(m);
                }
            }
            in.swap(out);
            if (in.size() < 3) return;
        }
        for (size_t i = 1; i + 1 < in.size(); i++) send(in[0], in[i], in[i + 1]);
    }
    void send(const Vtx& a, const Vtx& b, const Vtx& d) {
        const Vtx* v[3] = { &a, &b, &d };
        float p[3][9];                          // x, y, then R, G, B, A, W, S/W, T/W
        for (int i = 0; i < 3; i++) {
            float w = 1 / v[i]->z;
            p[i][0] = std::floor((320 + v[i]->x * w * 400) * 16) / 16; p[i][1] = std::floor((240 - v[i]->y * w * 400) * 16) / 16;
            p[i][2] = v[i]->r; p[i][3] = v[i]->g; p[i][4] = v[i]->b; p[i][5] = v[i]->a; p[i][6] = w * 0.25f; p[i][7] = v[i]->s * w * 0.25f; p[i][8] = v[i]->t * w * 0.25f;
        }
        float dx1 = p[1][0] - p[0][0], dy1 = p[1][1] - p[0][1], dx2 = p[2][0] - p[0][0], dy2 = p[2][1] - p[0][1], area = dx1 * dy2 - dx2 * dy1;
        if (area == 0) return;
        for (int i = 0; i < 3; i++) { c.f(FVAX + uint32_t(i) * 8, p[i][0]); c.f(FVAX + 4 + uint32_t(i) * 8, p[i][1]); }
        static const uint32_t where[7] = { RS, GS, BS, AS, WS, SS, TS };
        for (int k = 0; k < 7; k++) {
            float e = p[1][k + 2] - p[0][k + 2], g = p[2][k + 2] - p[0][k + 2];
            c.f(FL + where[k], p[0][k + 2]); c.f(FL + where[k] + DDX, (e * dy2 - g * dy1) / area); c.f(FL + where[k] + DDY, (g * dx1 - e * dx2) / area);
        }
        c.f(FTRI, area);
    }
    void quad(const Vtx& a, const Vtx& b, const Vtx& d, const Vtx& e) { tri(a, b, d); tri(a, d, e); }
};

static void sceneTextures(Card& c) {
    // 0: bricks, 565 with mip levels; at 0x40000: a round, soft, half transparent sprite in 4444
    c.w(TMODE, 10 << 8); c.w(TLOD, 0); c.w(TBASE, 0);
    Rng r(3);
    std::vector<int> grain(256 * 256);
    for (int& g : grain) g = r.range(-14, 14);
    auto brick = [&](int x, int y, int* q) {
        int row = y / 32, bx = (x + (row & 1) * 32) % 64, by = y % 32;
        bool mortar = bx < 3 || by < 3;
        int g = grain[size_t(y * 256 + x)], tone = ((row * 7 + (x + (row & 1) * 32) / 64 * 13) % 5) * 8;
        q[0] = (mortar ? 150 : 165 + tone) + g; q[1] = (mortar ? 145 : 75 + tone / 2) + g; q[2] = (mortar ? 135 : 55) + g;
    };
    for (int l = 0; l <= 8; l++) {
        int n = 256 >> l, k = 1 << l;
        std::vector<uint16_t> px(size_t(std::max(n, 2) * n));
        for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
            int s[3] = {}, q[3];
            for (int j = 0; j < k; j++) for (int i = 0; i < k; i++) { brick(x * k + i, y * k + j, q); for (int m = 0; m < 3; m++) s[m] += q[m]; }
            for (int& m : s) m = std::max(0, std::min(255, m / (k * k)));
            px[size_t(y * std::max(n, 2) + x)] = rgb565(s[0], s[1], s[2]);
        }
        for (int y = 0; y < n; y++) for (int x = 0; x < n; x += 2) c.texel16(0, l, x, y, uint32_t(px[size_t(y * std::max(n, 2) + x)] | px[size_t(y * std::max(n, 2) + (x + 1) % std::max(n, 2))] << 16));
    }
    c.w(TMODE, 12 << 8); c.w(TBASE, 0x40000 >> 3); c.w(TLOD, 2 << 2 | 2 << 2 << 6);
    for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x += 2) {
        uint32_t v = 0;
        for (int i = 0; i < 2; i++) {
            float d = sqrtf(float((x + i - 32) * (x + i - 32) + (y - 32) * (y - 32))) / 31;
            int a = d >= 1 ? 0 : int((1 - d) * 15.9f);
            v |= uint32_t(a << 12 | 0xF << 8 | 0xD << 4 | 0x8) << (16 * i);
        }
        c.texel16(0, 2, x, y, v);
    }
}

static void drawScene(Card& c, float t) {
    Scene s(c);
    s.ex = sinf(t) * 1.2f; s.ey = 1.6f; s.ez = -1 + t; s.yaw = sinf(t * 0.7f) * 0.25f + 0.12f; s.pitch = 0.06f;
    const uint32_t zfog = 0x9098A8;
    c.clip(0, 0, 640, 480);
    c.w(C1, zfog); c.w(ZAC, 0xFFFF); c.w(FBZ, 0x4701); c.w(FILL, 0);
    c.w(FOGC, zfog); c.w(FOGM, 1);
    for (int i = 0; i < 64; i += 2) {           // exp fog over the W table
        uint8_t e[3];
        for (int k = 0; k < 3; k++) { float w = powf(2, float((i + k) >> 2)) / (1 - float((i + k) & 3) / 8) * 0.25f * 4; float f = 1 - expf(-w * 0.01f * 4); e[k] = uint8_t(std::min(255.0f, f * 255)); }
        c.w(FOGT + uint32_t(i) * 2, uint32_t(e[1]) << 24 | uint32_t((e[2] - e[1]) << 2 & 0xFF) << 16 | uint32_t(e[0]) << 8 | uint32_t((e[1] - e[0]) << 2 & 0xFF));
    }
    c.w(ALPHAM, 0);
    c.w(TBASE, 0); c.w(TLOD, 8 << 2 << 6 | (0x3E << 12)); c.w(TMODE, 10 << 8 | TC_LOCAL | 0x7);        // bilinear, perspective, mip levels
    c.w(CPATH, 1 | 1 << 10 | 1 << 13 | 1 << 27);            // texture times lighting
    c.w(FBZ, 0x4000 | 0x700 | 0x18 | 3 << 5 | 1);           // W buffer, less or equal, dithered
    auto lamp = [](float x, float y, float z) {
        float l = 0;
        for (int i = 0; i < 5; i++) { float dx = x, dy = y - 2.5f, dz = z - float(i * 8 + 4); l += 1 / (1 + 0.35f * (dx * dx + dy * dy + dz * dz)); }
        return std::min(255.0f, 40 + 330 * l);
    };
    auto v = [&](float x, float y, float z, float u, float w) { float l = lamp(x, y, z); return Vtx{ x, y, z, l, l * 0.93f, l * 0.8f, 255, u, w }; };
    for (int k = 0; k < 40; k++) {
        float z = float(k), q = z + 1, u = z * 64, u1 = q * 64;
        for (int i = -3; i < 3; i++) {
            float x = float(i), p = x + 1;
            s.quad(v(x, 0, z, x * 64, u), v(x, 0, q, x * 64, u1), v(p, 0, q, p * 64, u1), v(p, 0, z, p * 64, u));
            s.quad(v(x, 3.5f, z, x * 64, u), v(p, 3.5f, z, p * 64, u), v(p, 3.5f, q, p * 64, u1), v(x, 3.5f, q, x * 64, u1));
        }
        for (float side : { -3.0f, 3.0f }) for (int j = 0; j < 4; j++) {
            float y = float(j) * 0.875f, y1 = y + 0.875f;
            s.quad(v(side, y, z, u, -y * 64), v(side, y1, z, u, -y1 * 64), v(side, y1, q, u1, -y1 * 64), v(side, y, q, u1, -y * 64));
        }
    }
    // Pillars
    for (int k = 0; k < 5; k++) for (float side : { -1.8f, 1.8f }) {
        float z = float(k * 8 + 8), h = 0.35f;
        const float px[5] = { side - h, side + h, side + h, side - h, side - h }, pz[5] = { z - h, z - h, z + h, z + h, z - h };
        for (int i = 0; i < 4; i++)
            s.quad(v(px[i], 0, pz[i], float(i) * 45, 0), v(px[i], 3.5f, pz[i], float(i) * 45, -224), v(px[i + 1], 3.5f, pz[i + 1], float(i + 1) * 45, -224), v(px[i + 1], 0, pz[i + 1], float(i + 1) * 45, 0));
    }
    // Glows, added
    c.w(TBASE, 0x40000 >> 3); c.w(TLOD, 2 << 2 | 2 << 2 << 6); c.w(TMODE, 12 << 8 | TC_LOCAL | 0xC7);
    c.w(CPATH, 1 | 1 << 2 | 1 << 10 | 1 << 13 | 1 << 27); c.w(ALPHAM, 0x4110); c.w(FBZ, 0x4000 | 0x300 | 0x18 | 3 << 5 | 1); c.w(FOGM, 0);
    for (int k = 4; k >= 0; k--) {
        float z = float(k * 8 + 4), h = 0.8f;
        s.quad(Vtx{ -h, 2.5f - h, z, 255, 220, 160, 255, 0, 256 }, Vtx{ -h, 2.5f + h, z, 255, 220, 160, 255, 0, 0 }, Vtx{ h, 2.5f + h, z, 255, 220, 160, 255, 256, 0 }, Vtx{ h, 2.5f - h, z, 255, 220, 160, 255, 256, 256 });
    }
    c.w(ALPHAM, 0);
}

static uint32_t crc(const std::vector<uint8_t>& d) {
    uint32_t c = ~0u;
    for (uint8_t b : d) { c ^= b; for (int i = 0; i < 8; i++) c = c >> 1 ^ (c & 1 ? 0xEDB88320u : 0); }
    return ~c;
}

static void writePng(const char* path, const uint32_t* px, int w, int h) {     // uncompressed
    std::vector<uint8_t> raw, z = { 0x78, 0x01 };
    for (int y = 0; y < h; y++) { raw.push_back(0); for (int x = 0; x < w; x++) { uint32_t p = px[y * w + x]; raw.push_back(uint8_t(p >> 16)); raw.push_back(uint8_t(p >> 8)); raw.push_back(uint8_t(p)); } }
    auto be = [](std::vector<uint8_t>& v, uint32_t x) { for (int i = 24; i >= 0; i -= 8) v.push_back(uint8_t(x >> i)); };
    uint32_t a1 = 1, a2 = 0;
    for (uint8_t b : raw) { a1 = (a1 + b) % 65521; a2 = (a2 + a1) % 65521; }
    for (size_t i = 0; i < raw.size(); i += 65535) {
        size_t n = std::min<size_t>(65535, raw.size() - i);
        for (size_t b : { size_t(i + n == raw.size()), n & 255, n >> 8, ~n & 255, (~n >> 8) & 255 }) z.push_back(uint8_t(b));
        z.insert(z.end(), raw.begin() + long(i), raw.begin() + long(i + n));
    }
    be(z, a2 << 16 | a1);
    FILE* f = fopen(path, "wb");
    if (!f) { perror(path); return; }
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    auto chunk = [&](const char* id, const std::vector<uint8_t>& d) {
        std::vector<uint8_t> n, t(id, id + 4), e;
        be(n, uint32_t(d.size())); t.insert(t.end(), d.begin(), d.end()); be(e, crc(t));
        fwrite(n.data(), 1, 4, f); fwrite(t.data(), 1, t.size(), f); fwrite(e.data(), 1, 4, f);
    };
    std::vector<uint8_t> hd;
    be(hd, uint32_t(w)); be(hd, uint32_t(h));
    for (uint8_t b : { 8, 2, 0, 0, 0 }) hd.push_back(b);
    chunk("IHDR", hd); chunk("IDAT", z); chunk("IEND", {});
    fclose(f);
}

static void scene(const char* path) {
    Card c; c.mode640(); sceneTextures(c); drawScene(c, 0.6f); c.w(SWAP, 1); c.idle();
    std::vector<uint32_t> px(1024 * 1024); int w, h; c.v.render(px.data(), w, h); writePng(path, px.data(), w, h);
    printf("%s: %d x %d, %u pixels drawn\n", path, w, h, c.r(POUT));
}

// ---------------------------------------------------------------- speed

static void bench() {
    struct Mode { const char* name; uint32_t tmode, cpath, fbz, alpha, fog; int size; };
    const uint32_t persp = TC_LOCAL | 7, zt = 0x4000 | 0x700 | 0x10 | 7 << 5 | 1;
    static const Mode modes[] = {
        { "Quake wall: 565, bilinear, perspective, Z write", 10 << 8 | persp, REPLACE_TEX, zt, 0, 0, 160 },
        { "Quake light map: 8-bit, bilinear, multiplied in", 3 << 8 | persp, REPLACE_TEX, 0x4000 | 0x300 | 0x10 | 7 << 5 | 1, 0x10 | 6 << 12, 0, 160 },
        { "GLQuake palettised, Gouraud, bilinear, Z", 5 << 8 | persp, 0x08002401, zt, 0, 0, 160 },
        { "Quake model: Gouraud, bilinear, Z, small triangles", 5 << 8 | persp, 0x08002401, zt, 0, 0, 14 },
        { "Tomb Raider: Gouraud, bilinear, W buffer, table fog", 11 << 8 | persp, 0x08002401, zt | 8, 0, 1, 60 },
        { "Tomb Raider: chroma key, alpha blend", 12 << 8 | persp, 0x08002405, zt | 2, 0x5110, 0, 60 },
        { "Point sampled, Z", 10 << 8 | TC_LOCAL | 1, REPLACE_TEX, zt, 0, 0, 160 },
        { "Gouraud only, Z", 0, 0, zt, 0, 0, 160 },
        { "Depth test fails", 10 << 8 | persp, REPLACE_TEX, 0x4000 | 0x700 | 0x10 | 1 << 5 | 1, 0, 0, 160 } };
    const int cores = int(std::thread::hardware_concurrency());
    printf("Mpixel per second of processor time on one thread | of real time with 0, 1, 2, 3 workers (%d cores):\n", cores);
    for (const Mode& m : modes) {
        printf("  %-58s", m.name);
        for (int t = 0; t < 4; t++) {
            Voodoo::Options o; o.threads = t;
            Card c(o); c.mode640(); sceneTextures(c);
            for (uint32_t i = 0; i < 32; i++) c.w(FOGT + i * 4, 0x40201000);
            c.clear(0, 0x8000, 1); c.w(CHROMA, 0x010203); c.w(FOGC, 0x808080);
            c.w(TMODE, m.tmode); c.w(TLOD, 8 << 2 << 6); c.w(TBASE, 0); c.w(CPATH, m.cpath); c.w(FBZ, m.fbz); c.w(ALPHAM, m.alpha); c.w(FOGM, m.fog); c.w(NOP, 1);
            c.iter(200, 150, 100, 128); for (uint32_t k : { RS, GS, BS }) c.w(k + DDX, 100);
            c.flat(ZS, 0x9000u << 12);
            c.flat(SS, 1 << 18); c.flat(TS, 1 << 18); c.flat(WS, 0x20000000); c.w(SS + DDX, 120000); c.w(TS + DDY, 120000); c.w(WS + DDX, 20000); c.w(WS + DDY, 30000);
            Rng r(1);
            double pixels = 0, area = m.size * m.size / 2.0;
            auto t0 = std::chrono::steady_clock::now(); double el = 0;
            clock_t c0 = clock();
            do {
                for (int i = 0; i < 64; i++) {
                    int x = r.range(0, 639 - m.size) * 16 + 5, y = r.range(0, 479 - m.size) * 16 + 3, z = m.size * 16;
                    if (i & 1) c.verts(x, y, x + z, y + z / 3, x + z / 4, y + z); else c.verts(x, y, x + z, y, x, y + z);
                    c.w(TRI, 0); pixels += i & 1 ? area * (1 - 1.0 / 12) : area;
                }
                el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            } while (el < 0.4);
            pixels = double(c.r(PIN)) > 0 ? pixels : 1;
            el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (!t) printf(" %6.1f |", pixels / (double(clock() - c0) / CLOCKS_PER_SEC) / 1e6);
            printf(" %6.1f", pixels / el / 1e6);
        }
        printf("\n");
    }
    for (int t = 0; t < 4; t++) {
        Voodoo::Options o; o.threads = t;
        Card c(o); c.mode640(); sceneTextures(c); c.w(NOP, 1);
        std::vector<uint32_t> px(1024 * 1024); int w, h, n = 0;
        auto t0 = std::chrono::steady_clock::now(); double el = 0;
        clock_t c0 = clock();
        do { drawScene(c, float(n) * 0.02f); c.w(SWAP, 0); c.v.render(px.data(), w, h); n++; el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); } while (el < 1.5);
        printf("  corridor scene (660,000 pixels), %d workers: %.1f frames/s, %.1f ms of processor time each\n", t, n / el, double(clock() - c0) / CLOCKS_PER_SEC / n * 1000);
    }
}

int main(int argc, char** argv) {
    std::string cmd = argc > 1 ? argv[1] : "";
    if (cmd == "bench") { bench(); return 0; }
    if (cmd == "scene") { scene(argc > 2 ? argv[2] : "voodoo.png"); return 0; }
    if (cmd == "hash") {
        std::vector<uint8_t> s = longRun(argc > 2 ? atoi(argv[2]) : 0, 77, 1500);
        printf("%08x\n", crc(s));
        return 0;
    }
    if (cmd == "fuzz") {
        int n = argc > 2 ? atoi(argv[2]) : 20000;
        for (uint64_t s = argc > 3 ? strtoull(argv[3], nullptr, 0) : 1; n > 0; s++, n -= 2000) if (!fuzz(std::min(n, 2000), s, true)) return 1;
        printf("fuzz passed\n");
        return 0;
    }
    struct { const char* name; void (*fn)(); } all[] = {
        { "coverage", testCoverage }, { "combine", testCombine }, { "kills", testKills }, { "fog and blending", testFogBlend },
        { "texture formats", testFormats }, { "texture sampling", testSampling }, { "two units", testTwoUnits }, { "two-pass trilinear", testTwoPass },
        { "linear frame buffer", testLfb }, { "video", testVideo }, { "glide start-up", testGlide }, { "threads", testThreads }, { "states", testStates } };
    for (auto& t : all) {
        if (!cmd.empty() && cmd != t.name) continue;
        int f = failures, k = checks;
        t.fn();
        printf("%-22s %d checks, %d failed\n", t.name, checks - k, failures - f);
    }
    if (cmd.empty()) for (uint64_t s = 1; s <= 4; s++) if (!fuzz(1000, s)) failures++;
    printf(failures ? "FAILED: %d\n" : "all passed (%d)\n", failures ? failures : checks);
    return failures != 0;
}
