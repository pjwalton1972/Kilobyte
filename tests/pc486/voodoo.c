// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A 3dfx Voodoo in a PCI slot, driven from the bare machine as Glide drives it: found on the
// bus, started up, its memories checked through the CPU, then a lit, fogged, textured room
// with a turning box in it, a few hundred triangles a frame, double-buffered at the retrace.
// voodoorun.cpp also compiles this file for the host (HOST), straight on to a card of its
// own: the sums and picture must come out the same. For that all the arithmetic is in single
// precision, which the FPU is told to round to.
#ifndef HOST
#include "pm.h"
static u32 card;
static void wr(u32 a, u32 v) { *(volatile u32*)(card + a) = v; }
static u32 rd(u32 a) { return *(volatile u32*)(card + a); }
static void wr16(u32 a, u32 v) { *(volatile u16*)(card + a) = (u16)v; }
static u32 rd16(u32 a) { return *(volatile u16*)(card + a); }
static void wr8(u32 a, u32 v) { *(volatile u8*)(card + a) = (u8)v; }
static u32 rd8(u32 a) { return *(volatile u8*)(card + a); }
static void wrf(u32 a, float v) { *(volatile float*)(card + a) = v; }        // FSTP to the card
static void copy(u32 a, const u32* p, u32 n) { a += card; __asm__ volatile("cld; rep movsl" : "+D"(a), "+S"(p), "+c"(n) :: "memory"); }
static u32 copyBack(u32* p, u32 a, u32 n) { u32 s = card + a; __asm__ volatile("cld; rep movsl" : "+D"(p), "+S"(s), "+c"(n) :: "memory"); return 0; }
static void pciw(int reg, u32 v) { cfgw(3, 0, reg, v); }
static u32 clocks(void) { u32 lo; __asm__ volatile("rdtsc" : "=a"(lo) :: "edx"); return lo; }
#endif
enum { STATUS = 0, VX = 8, START = 0x20, TRI = 0x80, FVX = 0x88, FSTART = 0xA0, FTRI = 0x100, CPATH = 0x104, FOGM = 0x108, ALPHAM = 0x10C, FBZ = 0x110,
    LFBM = 0x114, CLIPLR = 0x118, CLIPTB = 0x11C, NOP = 0x120, FILL = 0x124, SWAP = 0x128, FOGC = 0x12C, ZAC = 0x130, C1 = 0x148, FOGT = 0x160,
    INIT4 = 0x200, VRET = 0x204, BPORCH = 0x208, DIMS = 0x20C, INIT0 = 0x210, INIT1 = 0x214, INIT2 = 0x218, INIT3 = 0x21C, HSYNC = 0x220, VSYNC = 0x224,
    CLUT = 0x228, DAC = 0x22C, TMODE = 0x300, TLOD = 0x304, TBASE = 0x30C, TINIT0 = 0x31C, TINIT1 = 0x320, LFB = 0x400000, TEX = 0x800000 };
#ifndef FRAMES
#define FRAMES 300
#endif

static int idle(void) { int n = 0; for (int k = 0; k < 2000000; k++) { if (rd(STATUS) & 0x380) n = 0; else if (++n == 3) return 1; } return 0; }
static void set(u32 r, u32 off, u32 on) { wr(r, (rd(r) & ~off) | on); idle(); }
static void dacw(u32 a, u32 v) { wr(DAC, a << 8 | v); idle(); }
static u32 dacr(u32 a) { wr(DAC, a << 8 | 0x800); idle(); return rd(INIT2) & 0xFF; }
static void clockTo(u32 reg, u32 m, u32 n) {       // one of the RAMDAC's two frequencies
    u32 i1 = rd(INIT1), i2 = rd(INIT2);
    wr(INIT1, i1 | 0x100); wr(INIT2, i2 & ~(1u << 22));
    pciw(0x40, 5);
    dacw(7, 14); u32 c = dacr(5);
    dacw(4, reg); dacw(5, m); dacw(5, n);
    dacw(4, 14); dacw(5, reg ? c & ~0x10u : (c & ~7u) | 0x20);
    pciw(0x40, 3);
    wr(INIT1, i1); wr(INIT2, i2); idle();
}

static int startUp(void) {
    pciw(0xE0, 0); pciw(0x40, 1);
    set(INIT1, 0, 0x100); set(INIT0, 0, 6); set(INIT0, 4, 0); set(INIT0, 2, 0);
    wr(INIT0, 0x410); wr(INIT1, 0x201102); wr(INIT2, 0x80000040); wr(INIT3, 0x1E4000); wr(INIT4, 1); idle();
    eq("init registers", rd(INIT1), 0x201102);
    // The RAMDAC, by the clocks it wakes up with
    pciw(0x40, 5); wr(INIT2, rd(INIT2));
    dacw(7, 11); u32 a = dacr(5); dacr(5); dacw(7, 1); u32 b = dacr(5); dacr(5); dacw(7, 7); u32 c = dacr(5); dacr(5);
    pciw(0x40, 3); wr(INIT2, 0x80000040);
    eq("RAMDAC", a << 16 | b << 8 | c, 0x795571);
    wr(TINIT0, 0x5441); wr(TINIT1, 0xF420); idle();
    set(INIT1, 2, 8); set(INIT4, 0, 2); set(INIT2, 0x1FFu << 23, 0x30u << 23 | 1u << 22 | 0xA0 | 1 << 21);
    set(INIT2, 0x1FFu << 11, 150 << 11); set(INIT1, 0xF0, 10 << 4); set(INIT3, 0x3FFu << 22, 479u << 22 | 1);
    // 640 x 480, 60 Hz: 25.2 MHz (102 / 29 / 2 of 14.318)
    wr(HSYNC, 704 << 16 | 96); wr(VSYNC, 523 << 16 | 2); wr(BPORCH, 25 << 16 | 38); wr(DIMS, 480 << 16 | 639);
    set(INIT0, 0x7FFFFFC0, 0x430 << 14 | 13 << 6 | 54u << 25 | 1 << 13 | 3 << 11);
    set(INIT1, 0x7E7FFE00, 0x1E000 | 3 << 20 | 2 << 27);
    clockTo(10, 0x36, 2 << 5 | 2); clockTo(0, 100, 1 << 5 | 27);
    wr(INIT1, rd(INIT1) & ~0x100u);
    for (u32 i = 0; i < 32; i++) wr(CLUT, i << 24 | (i * 8) * 0x010101u);
    wr(CLUT, 32u << 24 | 0xFFFFFF);
    int ok = idle();
    wr(CLIPLR, 640); wr(CLIPTB, 480); wr(C1, 0); wr(ZAC, 0xFFFF);
    wr(FBZ, 0x600); wr(FILL, 0); wr(FBZ, 0x4600); wr(FILL, 0); wr(NOP, 1);
    set(INIT0, 0, 1); set(INIT1, 1 << 12, 0);          // the monitor's ours
    return ok && idle();
}

// Bytes, words, unaligned words and strings, out to the frame buffer and back
static u32 buf[128], back[128];
static void bufferCheck(void) {
    wr(FBZ, 0x200); wr(LFBM, 1 << 4 | 1 << 6);          // 565, the back buffer
    u32 a = LFB + 100 * 2048;
    wr(a, 0x12345678); wr16(a + 4, 0x9ABC); wr16(a + 6, 0xDEF0); eq("pixels", rd(a), 0x12345678); eq("pixel pairs", rd(a + 4), 0xDEF09ABC);
    eq("one pixel", rd16(a + 2), 0x1234); eq("one byte", rd8(a + 5), 0x9A);
    wr8(a + 8, 0x21); wr8(a + 9, 0x43); wr16(a + 10, 0x8765); eq("bytes", rd(a + 8), 0x87654321);
    wr(a + 14, 0x55667788); eq("across words", rd(a + 14), 0x55667788); eq("in its place", rd16(a + 16), 0x5566);
    for (u32 i = 0; i < 128; i++) buf[i] = i * 0x01230457u ^ 0xA5C3;
    copy(a + 2048, buf, 128); copyBack(back, a + 2048, 128);
    u32 bad = 0; for (u32 i = 0; i < 128; i++) bad += back[i] != buf[i];
    eq("a string of them", bad, 0);
    wr(LFBM, 15 | 2 << 6); wr(a, 0x0BADF00D); eq("depth", rd(a), 0x0BADF00D);
}

static void quad(int x, int y, int size) {              // a texel to a pixel, from the texture's corner
    wr(CPATH, 0x08000001); wr(FBZ, 0x4200); wr(ALPHAM, 0); wr(FOGM, 0);
    for (int i = 0; i < 6; i++) { wr(START + 0x14 + (u32)(i >> 1) * 0x20 + (u32)(i & 1) * 4, i == 2 || i == 5 ? 1 << 18 : 0); wr(START + 0x1C + (u32)(i >> 1) * 0x20, 0); }
    wr(VX, (u32)x * 16); wr(VX + 4, (u32)y * 16); wr(VX + 8, (u32)(x + size) * 16); wr(VX + 12, (u32)y * 16); wr(VX + 16, (u32)x * 16); wr(VX + 20, (u32)(y + size) * 16); wr(TRI, 0);
}
static void textureCheck(void) {
    static const u32 words[4] = { 0x07E0F800, 0xFFFF001F, 0x12345678, 0x9ABCDEF0 };
    wr(TBASE, 0x100000 >> 3); wr(TLOD, 0); wr(TMODE, 10 << 8 | 1 << 12 | 1 << 18 | 1 << 21 | 1 << 27);
    for (u32 y = 0; y < 8; y++) { copy(TEX | y << 9, words, 4); wr(TEX | y << 9, words[0] + y); }
    quad(16, 16, 16); wr(LFBM, 1 << 6);
    u32 bad = 0;
    for (u32 y = 0; y < 8; y++) for (u32 x = 0; x < 4; x++) bad += rd(LFB + (16 + y) * 2048 + 32 + x * 4) != words[x] + (x ? 0 : y);
    eq("texture memory", bad, 0);
}

// ---- the picture

// Sines from their series, so every machine gets the same ones
static float sine(float x) {
    while (x > 3.1415927f) x -= 6.2831853f;
    while (x < -3.1415927f) x += 6.2831853f;
    float q = x * x, r = 1.0f - q / 110.0f;
    r = 1.0f - q / 72.0f * r; r = 1.0f - q / 42.0f * r; r = 1.0f - q / 20.0f * r; r = 1.0f - q / 6.0f * r;
    return x * r;
}
static float cosine(float x) { return sine(x + 1.5707963f); }

static u16 texel[256 * 256];
static u16 shade(int r, int g, int b) {
    r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
    return (u16)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
}
static void mipmaps(u32 base) {
    wr(TBASE, base >> 3); wr(TLOD, 0); wr(TMODE, 10 << 8);
    for (u32 l = 0, n = 256; l <= 8; l++, n >>= 1) {
        for (u32 y = 0; y < n; y++) {
            if (n > 1) copy(TEX | l << 17 | y << 9, (const u32*)(const void*)(texel + y * n), n / 2);
            else wr(TEX | l << 17, texel[0]);
        }
        for (u32 y = 0; y < n / 2; y++) for (u32 x = 0; x < n / 2; x++) {
            u32 p[4] = { texel[2 * y * n + 2 * x], texel[2 * y * n + 2 * x + 1], texel[(2 * y + 1) * n + 2 * x], texel[(2 * y + 1) * n + 2 * x + 1] }, r = 0, g = 0, b = 0;
            for (int i = 0; i < 4; i++) { r += p[i] >> 11; g += (p[i] >> 5) & 63; b += p[i] & 31; }
            texel[y * (n / 2) + x] = (u16)((r / 4) << 11 | (g / 4) << 5 | b / 4);
        }
    }
}
static void textures(void) {
    u32 s = 1;
    for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++) {      // stone blocks
        s = s * 1103515245 + 12345;
        int g = (int)(s >> 16 & 31) - 16, bx = (x + (y >> 6 & 1) * 32) & 63, by = y & 63, edge = bx < 3 || by < 3;
        int t = edge ? 60 : 120 + ((x + (y >> 6 & 1) * 32) >> 6) * 9 % 30 + (y >> 6) * 11 % 24;
        texel[y * 256 + x] = shade(t + g + 20, t + g + 8, t + g - 10);
    }
    mipmaps(0);
    for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++) {      // a crate's squares
        int e = x < 16 || y < 16 || x >= 240 || y >= 240, k = (x >> 5 ^ y >> 5) & 1;
        texel[y * 256 + x] = e ? shade(230, 180, 60) : k ? shade(200, 60, 40) : shade(240, 230, 210);
    }
    mipmaps(0x40000);
}

typedef struct { float x, y, z, s, t, l; } Point;       // l: light, 0-255
typedef struct { float v[9]; } Corner;                  // x, y, then red, green, blue, alpha, 1/z, s/z, t/z
static float cosY, sinY, cosP, sinP, ex, ey, ez;
static u32 drawn;

static void send(const Corner* a, const Corner* b, const Corner* c, int fixed) {
    float dx1 = b->v[0] - a->v[0], dy1 = b->v[1] - a->v[1], dx2 = c->v[0] - a->v[0], dy2 = c->v[1] - a->v[1], area = dx1 * dy2 - dx2 * dy1;
    if (area == 0.0f) return;
    float over = 1.0f / area;
    static const u32 where[7] = { 0, 4, 8, 0x10, 0x1C, 0x14, 0x18 };
    drawn++;
    if (fixed) {                                        // the integer registers, the box
        const Corner* k[3]; k[0] = a; k[1] = b; k[2] = c;
        for (u32 i = 0; i < 3; i++) { wr(VX + i * 8, (u32)(int)(k[i]->v[0] * 16.0f)); wr(VX + 4 + i * 8, (u32)(int)(k[i]->v[1] * 16.0f)); }
    } else {
        wrf(FVX, a->v[0]); wrf(FVX + 4, a->v[1]); wrf(FVX + 8, b->v[0]); wrf(FVX + 12, b->v[1]); wrf(FVX + 16, c->v[0]); wrf(FVX + 20, c->v[1]);
    }
    for (int i = 0; i < 7; i++) {
        float v = a->v[i + 2], e = b->v[i + 2] - v, g = c->v[i + 2] - v, gx = (e * dy2 - g * dy1) * over, gy = (g * dx1 - e * dx2) * over;
        if (fixed) {
            float m = i < 4 ? 4096.0f : i == 4 ? 1073741824.0f : 262144.0f;
            wr(START + where[i], (u32)(int)(v * m)); wr(START + 0x20 + where[i], (u32)(int)(gx * m)); wr(START + 0x40 + where[i], (u32)(int)(gy * m));
        } else { wrf(FSTART + where[i], v); wrf(FSTART + 0x20 + where[i], gx); wrf(FSTART + 0x40 + where[i], gy); }
    }
    if (fixed) wr(TRI, over < 0.0f ? 0x80000000u : 0); else wrf(FTRI, area);
}

// Through the camera, clipped to the view and drawn as a fan
static void polygon(const Point* p, int n, int fixed) {
    static const float plane[5][4] = { { 0, 0, 1, -0.2f }, { 1, 0, 0.8f, 0 }, { -1, 0, 0.8f, 0 }, { 0, 1, 0.6f, 0 }, { 0, -1, 0.6f, 0 } };
    static Point a[2][12];
    static Corner c[12];
    int w = 0;
    for (int i = 0; i < n; i++) {
        float x = p[i].x - ex, y = p[i].y - ey, z = p[i].z - ez, q = x * cosY - z * sinY, r = x * sinY + z * cosY;
        a[0][i] = p[i]; a[0][i].x = q; a[0][i].y = y * cosP - r * sinP; a[0][i].z = y * sinP + r * cosP;
    }
    for (int k = 0; k < 5; k++, w ^= 1) {
        int m = 0;
        for (int i = 0; i < n; i++) {
            const Point *u = &a[w][i], *v = &a[w][i + 1 == n ? 0 : i + 1];
            float du = u->x * plane[k][0] + u->y * plane[k][1] + u->z * plane[k][2] + plane[k][3], dv = v->x * plane[k][0] + v->y * plane[k][1] + v->z * plane[k][2] + plane[k][3];
            if (du >= 0.0f) a[w ^ 1][m++] = *u;
            if ((du >= 0.0f) != (dv >= 0.0f)) {
                float f = du / (du - dv); Point* o = &a[w ^ 1][m++];
                o->x = u->x + (v->x - u->x) * f; o->y = u->y + (v->y - u->y) * f; o->z = u->z + (v->z - u->z) * f;
                o->s = u->s + (v->s - u->s) * f; o->t = u->t + (v->t - u->t) * f; o->l = u->l + (v->l - u->l) * f;
            }
        }
        n = m;
        if (n < 3) return;
    }
    for (int i = 0; i < n; i++) {
        const Point* u = &a[w][i];
        float o = 0.2f / u->z;
        c[i].v[0] = (float)(int)((320.0f + u->x * o * 2000.0f) * 16.0f) * 0.0625f; c[i].v[1] = (float)(int)((240.0f - u->y * o * 2000.0f) * 16.0f) * 0.0625f;
        c[i].v[2] = u->l; c[i].v[3] = u->l * 0.9f; c[i].v[4] = u->l * 0.75f; c[i].v[5] = 255.0f; c[i].v[6] = o; c[i].v[7] = u->s * o; c[i].v[8] = u->t * o;
    }
    for (int i = 1; i + 1 < n; i++) send(&c[0], &c[i], &c[i + 1], fixed);
}

static float glow(float x, float y, float z) { float d = x * x + (y - 1.0f) * (y - 1.0f) + z * z, l = 40.0f + 900.0f / (3.0f + d); return l > 255.0f ? 255.0f : l; }
static Point at(float x, float y, float z, float s, float t) { Point p; p.x = x; p.y = y; p.z = z; p.s = s; p.t = t; p.l = glow(x, y, z); return p; }

static void frame(int f) {
    float a = (float)f * 0.02f;
    cosY = cosine(a); sinY = sine(a); cosP = cosine(0.12f); sinP = sine(0.12f);
    ex = sine(a) * -4.0f; ez = cosine(a) * -4.0f; ey = 1.2f;       // round the box, looking at it
    wr(C1, 0x202838); wr(ZAC, 0xFFFF); wr(FBZ, 0x4600 | 1); wr(FILL, 0);
    wr(CPATH, 0x08002401); wr(ALPHAM, 0); wr(FOGC, 0x202838); wr(FOGM, 1);
    wr(FBZ, 0x4000 | 0x700 | 0x18 | 3 << 5 | 1);           // W buffer, dithered
    wr(TLOD, 8 << 2 << 6); wr(TMODE, 10 << 8 | 1 << 12 | 1 << 18 | 1 << 21 | 1 << 27 | 0xF); wr(TBASE, 0);
    // The room, 12 x 12 x 5, in 2 x 2 (2 x 2.5) panels
    for (int i = -3; i < 3; i++) for (int j = -3; j < 3; j++) {
        float x = (float)i * 2.0f, z = (float)j * 2.0f, u = (float)(i + 3) * 128.0f, v = (float)(j + 3) * 128.0f;
        Point p[4];
        for (int k = 0; k < 2; k++) {
            float y = k ? 4.0f : -1.0f;
            p[0] = at(x, y, z, u, v); p[1] = at(x + 2.0f, y, z, u + 128.0f, v); p[2] = at(x + 2.0f, y, z + 2.0f, u + 128.0f, v + 128.0f); p[3] = at(x, y, z + 2.0f, u, v + 128.0f);
            polygon(p, 4, 0);
        }
        if (j < -1) {
            float y = (float)(j + 3) * 2.5f - 1.0f, h = y + 2.5f, t = (float)(j + 3) * 160.0f;
            for (int k = 0; k < 4; k++) {
                float w = k & 1 ? 6.0f : -6.0f;
                p[0] = k < 2 ? at(x, y, w, u, t) : at(w, y, x, u, t); p[1] = k < 2 ? at(x + 2.0f, y, w, u + 128.0f, t) : at(w, y, x + 2.0f, u + 128.0f, t);
                p[2] = k < 2 ? at(x + 2.0f, h, w, u + 128.0f, t + 160.0f) : at(w, h, x + 2.0f, u + 128.0f, t + 160.0f); p[3] = k < 2 ? at(x, h, w, u, t + 160.0f) : at(w, h, x, u, t + 160.0f);
                polygon(p, 4, 0);
            }
        }
    }
    // The box: each face in 16, turning the other way
    wr(TBASE, 0x40000 >> 3);
    float c = cosine(a * 2.5f), s = sine(a * 2.5f);
    for (int q = 0; q < 6; q++) for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) {
        Point p[4];
        for (int k = 0; k < 4; k++) {
            float u = (float)(i + (k == 1 || k == 2)) * 0.5f - 1.0f, v = (float)(j + (k > 1)) * 0.5f - 1.0f, w = q & 1 ? 1.0f : -1.0f, x, y, z;
            if (q < 2) { x = u; y = v; z = w; } else if (q < 4) { x = w; y = v; z = u; } else { x = u; y = w; z = v; }
            p[k] = at(x * c - z * s, y * 0.8f + 0.4f, x * s + z * c, (u + 1.0f) * 128.0f, (v + 1.0f) * 128.0f);
            p[k].l = 120.0f + 60.0f * (x * 0.6f + y * 0.5f + z * 0.4f);
        }
        polygon(p, 4, 1);
    }
}
static u32 sum(void) {              // of the back buffer
    u32 h = 0;
    idle(); wr(LFBM, 1 << 6);
    for (u32 y = 0; y < 480; y += 3) { copyBack(back, LFB + y * 2048 + (y & 7) * 96, 128); for (u32 x = 0; x < 128; x++) h = (h << 5 | h >> 27) ^ back[x]; }
    return h;
}

int main(void) {
    str("Voodoo Graphics\n");
#ifndef HOST
    u16 cw = 0x007F; __asm__ volatile("fninit; fldcw %0" :: "m"(cw));       // round to single precision
    eq("identity", cfgr(3, 0, 0), 0x0001121A); eq("revision and class", cfgr(3, 0, 8), 0x04000002);
    u32 bar = cfgr(3, 0, 0x10);
    cfgw(3, 0, 0x10, 0xFFFFFFFF); eq("16 MB", cfgr(3, 0, 0x10), 0xFF000008); cfgw(3, 0, 0x10, bar);
    check("placed", bar >= 0x80000000u && (cfgr(3, 0, 4) & 2)); card = bar & ~15u;
#endif
    check("started", startUp());
    bufferCheck();
    textureCheck();
    textures();
    for (u32 i = 0; i < 64; i += 2) {           // fog, thickening with distance
        u32 e[3];
        for (u32 k = 0; k < 3; k++) { u32 n = i + k; float d = (float)(1u << (n >> 2 > 15 ? 15 : n >> 2)) * (1.0f + (float)(n & 3) * 0.25f) * 0.012f; float g = d / (1.0f + d) * 300.0f; e[k] = g > 255.0f ? 255 : (u32)(int)g; }
        wr(FOGT + i * 2, e[1] << 24 | ((e[2] - e[1]) << 2 & 0xFF) << 16 | e[0] << 8 | ((e[1] - e[0]) << 2 & 0xFF));
    }
    u32 swaps = 0;
    str("drawing\n");
    u32 t0 = clocks();
    for (int f = 0; f < FRAMES; f++) {
        frame(f);
        if (f == 0 || f == 100 || f == 200) { str("frame "); hex((u32)f, 3); ch(' '); hex(drawn, 6); ch(' '); hex(sum(), 8); ch('\n'); }
        while ((rd(STATUS) >> 28 & 7) > 1) {}
        wr(SWAP, 1); swaps++;
    }
    check("idle", idle());
    u32 each = (clocks() - t0) / swaps;
    str("drawn\n");
#ifndef HOST
    str("clocks a frame "); hex(each, 8); ch('\n');
    // Two retraces apart, and the beam between them
    wr(SWAP, 1); idle(); t0 = clocks(); wr(SWAP, 3); idle(); u32 two = clocks() - t0;
    check("retrace rate", two > 2 * 3800000 && two < 2 * 3960000);          // 59.9 Hz at 233 MHz
    // Reading behind a waiting swap holds the processor until it's done
    wr(LFBM, 1 << 6); wr(SWAP, 1); idle(); t0 = clocks();
    for (int i = 0; i < 4; i++) { wr(SWAP, 1); rd(LFB); }
    two = clocks() - t0; check("held at the retrace", two > 4 * 3700000 && two < 4 * 4000000);
    if (two <= 4 * 3700000 || two >= 4 * 4000000) { hex(two, 8); ch('\n'); }
    frame(FRAMES - 1); wr(SWAP, 1); idle();
#else
    (void)each; frame(FRAMES - 1); wr(SWAP, 1); idle();
#endif
    return 0;
}
