// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Voodoo's pixel engine: what a triangle needs (a snapshot of the
// registers and the iterators' start values) and the functions that draw one
// worker's share of its scanlines. Internal to voodoo.cpp and the tests.
#pragma once
#include <cstdint>

namespace voodoo {

constexpr int CHUNK = 64;           // pixels a span is worked through in at a time
constexpr int PLANE = CHUNK + 8;
constexpr int BAND = 2;             // log2 of the scanlines in one worker's band

// Register fields
enum : uint32_t {
    // fbzMode
    FBZ_CLIP = 1u << 0, FBZ_CHROMA = 1u << 1, FBZ_STIPPLE = 1u << 2, FBZ_WBUF = 1u << 3, FBZ_DEPTH = 1u << 4,
    FBZ_DITHER = 1u << 8, FBZ_RGB = 1u << 9, FBZ_AUX = 1u << 10, FBZ_DITHER2 = 1u << 11, FBZ_STIPPAT = 1u << 12,
    FBZ_ALPHAMASK = 1u << 13, FBZ_BIAS = 1u << 16, FBZ_YORIGIN = 1u << 17, FBZ_ALPHAPLANES = 1u << 18,
    FBZ_DITHERSUB = 1u << 19, FBZ_DEPTHCONST = 1u << 20,
    // fbzColorPath
    CP_LOCAL_C0 = 1u << 4, CP_OVERRIDE = 1u << 7, CP_ZERO = 1u << 8, CP_SUB = 1u << 9, CP_REV = 1u << 13,
    CP_ADDC = 1u << 14, CP_ADDA = 1u << 15, CP_INV = 1u << 16, CP_AZERO = 1u << 17, CP_ASUB = 1u << 18,
    CP_AREV = 1u << 22, CP_AADDC = 1u << 23, CP_AADDA = 1u << 24, CP_AINV = 1u << 25, CP_ADJUST = 1u << 26,
    CP_TEXTURE = 1u << 27,
    // textureMode
    TM_PERSP = 1u << 0, TM_MINFILTER = 1u << 1, TM_MAGFILTER = 1u << 2, TM_CLAMPW = 1u << 3, TM_LODDITHER = 1u << 4,
    TM_NCC1 = 1u << 5, TM_CLAMPS = 1u << 6, TM_CLAMPT = 1u << 7, TM_ZERO = 1u << 12, TM_SUB = 1u << 13,
    TM_REV = 1u << 17, TM_ADDC = 1u << 18, TM_ADDA = 1u << 19, TM_INV = 1u << 20, TM_AZERO = 1u << 21,
    TM_ASUB = 1u << 22, TM_AREV = 1u << 26, TM_AADDC = 1u << 27, TM_AADDA = 1u << 28, TM_AINV = 1u << 29,
    TM_TRILINEAR = 1u << 30, TM_SEQ8 = 1u << 31,
    // fogMode
    FOG_ON = 1u << 0, FOG_ADD = 1u << 1, FOG_MULT = 1u << 2, FOG_ALPHA = 1u << 3, FOG_Z = 1u << 4, FOG_CONST = 1u << 5,
    // alphaMode
    AM_TEST = 1u << 0, AM_BLEND = 1u << 4,
};

struct Stats {
    uint64_t in = 0, chromaFail = 0, zFail = 0, aFail = 0, out = 0;
    void add(const Stats& s) { in += s.in; chromaFail += s.chromaFail; zFail += s.zFail; aFail += s.aFail; out += s.out; }
};

// Texel tables: a texel's colour is lo[low byte] + hi[high byte] in four
// 16-bit lanes (B, G, R, A); 8-bit formats use lo alone.
struct TexelTable { uint64_t e[256]; };

struct TexState {
    const uint8_t* ram;
    uint32_t mask;                  // of addresses
    uint32_t mode;
    const TexelTable *lo, *hi;
    bool wide;                      // 16-bit texels
    int lodMin, lodMax, lodBias;    // 8 fraction bits
    uint8_t level[10];              // the level used for each whole LOD (even/odd splits)
    uint32_t base[9];               // of each level
    int smax[9], tmax[9];
    int sShift[9];                  // log2 of a row
    int detailMax, detailBias, detailScale;
    uint64_t pages;                 // 64K pages the levels in use touch
    // What the combine unit needs
    bool needLocal, needOther, replace;
};

struct State {
    uint32_t cp, fbz, alpha, fog;
    uint32_t c0, c1, fogColor, chroma, za, stipple;
    int clipL, clipR, clipT, clipB;
    uint16_t* fb;
    uint32_t fbBytes, colOff, auxOff, rowPixels;    // auxOff ~0: no such buffer
    int safeRows;                   // rows below this touch no other buffer's memory
    int yOrigin;
    uint8_t fogBlend[64], fogDelta[64];
    TexState tex[2];
    bool useTex, useT0, useT1, sendConfig;
    bool needW, needIterRgb, needIterA, needAlpha;
    uint32_t config;
    int16_t k0[4][PLANE], k1[4][PLANE];     // color0, color1 as planes: R, G, B, A
    uint16_t fill[4][4];            // fastfill's dithered colour
    int target;                     // which colour buffer
};

struct Tmu { int64_t s, t, w, dsdx, dtdx, dwdx, dsdy, dtdy, dwdy; };      // 32 fraction bits

struct Cmd {
    enum Kind : uint8_t { TRIANGLE, FILL } kind;
    const State* st;
    int16_t x[3], y[3];             // 12.4
    int y0, y1;                     // rows covered, before clipping
    uint32_t c[5], cdx[5], cdy[5];  // R, G, B, A (12.12), Z (20.12)
    int64_t w, wdx, wdy;            // 32 fraction bits
    Tmu tmu[2];
    int lodBase[2];                 // 8 fraction bits
};

struct Scratch {
    alignas(16) int16_t mask[PLANE];
    alignas(16) int16_t it[4][PLANE];       // iterated R, G, B, A
    alignas(16) int16_t tx[2][4][PLANE];    // each TMU's texels
    alignas(16) int16_t tm[2][4][PLANE];    // each TMU's output
    alignas(16) int16_t cc[4][PLANE], loc[3][PLANE], za[PLANE];
    alignas(16) int16_t fg[3][PLANE], fb[PLANE];
    alignas(16) int16_t bl[4][PLANE];
    alignas(16) int16_t dst[4][PLANE], fac[4][PLANE];
    alignas(16) uint16_t wf[PLANE], dep[PLANE], oldC[PLANE], oldZ[PLANE];
    alignas(16) int32_t s[PLANE], t[PLANE];
    alignas(16) int16_t lod[PLANE], lf[PLANE], det[PLANE];
    alignas(16) uint64_t texel[PLANE];
    alignas(16) uint16_t voidC[1088], voidZ[1088];
    uint32_t rot = 0;               // the stipple pattern, when it rotates
    Stats stats;
};

void buildTables();
extern TexelTable texLo[16], texHi[16];     // static formats (others come from palettes)
// Works out the parts of a state that depend on its registers.
void finishState(State& s);

// log2 of a positive number, 8 fraction bits
int log2fix(double v);
// The iterated W as the 4.12 floating-point depth
uint16_t wFloat(int64_t w);

// Draws the rows of a command whose band belongs to this worker.
void draw(const Cmd& c, Scratch& w, int worker, int workers, bool reference);

// The end of the pipeline for one pixel (also linear frame buffer writes):
// everything after the colour combine unit.
struct Px {
    int r, g, b, a;
    int depth;                      // to test and store
    int fogW;                       // table fog's index source
    int fogZ, fogA;                 // 8 bits each
};
bool stippleOff(const State& s, int x, int row, uint32_t stipple);
bool depthPass(const State& s, int depth, int stored);
bool chromaPass(const State& s, int r, int g, int b);
void finishPixel(const State& s, Px p, int x, int row, uint16_t* col, uint16_t* aux, Stats& st);
uint16_t ditherPixel(uint32_t fbz, int x, int row, int r, int g, int b);

} // namespace voodoo
