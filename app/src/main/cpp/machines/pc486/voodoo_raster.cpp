// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Voodoo's triangle walker, texture units and pixel pipeline. Spans are
// worked through 64 pixels at a time, one stage of the pipeline after another
// over arrays of 16-bit lanes; each stage picks its inputs once per chunk, so
// any combination of modes runs without per-pixel decisions. referenceSpan
// draws the same thing a pixel at a time straight from the register
// definitions; the tests hold the two against each other.
#include "voodoo_raster.h"
#include "voodoo_simd.h"
#include <algorithm>
#include <cmath>

namespace voodoo {

TexelTable texLo[16], texHi[16];

static const uint8_t DITHER4[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
static const uint8_t DITHER2[16] = { 8, 10, 8, 10, 11, 9, 11, 9, 8, 10, 8, 10, 11, 9, 11, 9 };
alignas(16) static const int16_t ZERO[PLANE] = {};
static int16_t maskRun[CHUNK + PLANE];      // CHUNK lanes on, the rest off

static inline uint64_t lanes(uint32_t a, uint32_t r, uint32_t g, uint32_t b) {
    return (uint64_t(a) << 48) | (uint64_t(r) << 32) | (uint64_t(g) << 16) | b;
}

void buildTables() {
    static bool done = false;
    if (done) return;
    done = true;
    for (int i = 0; i < CHUNK; i++) maskRun[i] = -1;
    // Every 16-bit format's 8-bit components are sums of one part from each byte.
    for (uint32_t v = 0; v < 256; v++) {
        uint32_t r3 = v >> 5, g3 = (v >> 2) & 7, b2 = v & 3;
        uint64_t rgb332 = lanes(0, (r3 << 5) | (r3 << 2) | (r3 >> 1), (g3 << 5) | (g3 << 2) | (g3 >> 1), b2 * 0x55);
        const uint64_t opaque = lanes(0xFF, 0, 0, 0);
        texLo[0].e[v] = rgb332 | opaque;
        texLo[2].e[v] = lanes(v, v, v, v);
        texLo[3].e[v] = lanes(0xFF, v, v, v);
        texLo[4].e[v] = lanes((v >> 4) * 0x11, (v & 15) * 0x11, (v & 15) * 0x11, (v & 15) * 0x11);
        texLo[8].e[v] = rgb332;
        texLo[13].e[v] = lanes(0, v, v, v);
        for (int f : { 8, 9, 13, 14 }) texHi[f].e[v] = lanes(v, 0, 0, 0);
        // RGB565: RRRRRGGG GGGBBBBB
        uint32_t b5 = v & 31, b8 = (b5 << 3) | (b5 >> 2);
        texLo[10].e[v] = lanes(0, 0, (v >> 5) << 2, b8);
        uint32_t r5 = v >> 3, r8 = (r5 << 3) | (r5 >> 2);
        texHi[10].e[v] = lanes(0xFF, r8, ((v & 7) << 5) | ((v & 7) >> 1), 0);
        // ARGB1555: ARRRRRGG GGGBBBBB
        uint32_t gl = v >> 5, gh = v & 3;
        texLo[11].e[v] = lanes(0, 0, (gl << 3) | (gl >> 2), b8);
        r5 = (v >> 2) & 31; r8 = (r5 << 3) | (r5 >> 2);
        texHi[11].e[v] = lanes(v & 0x80 ? 0xFF : 0, r8, (gh << 6) | (gh << 1), 0);
        // ARGB4444
        texLo[12].e[v] = lanes(0, 0, (v >> 4) * 0x11, (v & 15) * 0x11);
        texHi[12].e[v] = lanes((v >> 4) * 0x11, (v & 15) * 0x11, 0, 0);
    }
}

// ---------------------------------------------------------------- numbers

// log2 of a float's bits, 8 fraction bits, without the exponent bias: the top
// eight bits of the fraction with a quadratic correction (good to 1/128)
static inline int log2bits(uint32_t bits) {
    int m = (bits >> 15) & 0xFF;
    return int(bits >> 15) + ((m * (256 - m) * 87) >> 16);
}

int log2fix(double v) {
    if (!(v > 0)) return -(64 << 8);
    int e;
    double m = std::frexp(v, &e);           // 0.5..1
    uint32_t frac = uint32_t(m * 16777216.0) & 0x7FFFFF;
    return log2bits(frac) + ((e - 1) << 8);
}

uint16_t wFloat(int64_t w) {
    if ((uint64_t(w) >> 32) & 0xFFFF) return 0;
    uint32_t t = uint32_t(w);
    if (!(t >> 16)) return 0xFFFF;
    int e = __builtin_clz(t);
    uint32_t r = ((uint32_t(e) << 12) | ((~t >> (19 - e)) & 0xFFF)) + 1;
    return uint16_t(std::min<uint32_t>(r, 0xFFFF));
}

// The iterators run past the ends of their range: small overshoots read as the
// nearest end, the rest wraps.
static inline int clampColour(uint32_t v) {
    v = (v >> 12) & 0xFFF;
    return v == 0xFFF ? 0 : v == 0x100 ? 0xFF : int(v & 0xFF);
}

static inline int clampDepth(uint32_t v) {
    v >>= 12;
    return v == 0xFFFFF ? 0 : v == 0x10000 ? 0xFFFF : int(v & 0xFFFF);
}

static inline int64_t sext(int64_t v, int bits) { return int64_t(uint64_t(v) << (64 - bits)) >> (64 - bits); }
static inline int clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

// ---------------------------------------------------------------- one pixel

static inline int ditherAt(uint32_t fbz, int x, int row) {
    return (fbz & FBZ_DITHER2 ? DITHER2 : DITHER4)[(row & 3) * 4 + (x & 3)];
}

uint16_t ditherPixel(uint32_t fbz, int x, int row, int r, int g, int b) {
    if (!(fbz & FBZ_DITHER)) return uint16_t(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    int d = ditherAt(fbz, x, row);
    auto rb = [d](int v) { return ((v << 1) - (v >> 4) + (v >> 7) + d) >> 4; };
    return uint16_t((rb(r) << 11) | ((((g << 2) - (g >> 4) + (g >> 6) + d) >> 4) << 5) | rb(b));
}

bool stippleOff(const State& s, int x, int row, uint32_t stipple) {
    if (!(s.fbz & FBZ_STIPPAT)) return !(stipple >> 31);
    return !((stipple >> (((row & 3) << 3) | (~x & 7))) & 1);
}

static inline bool compare(int func, int a, int b) { return (func & (a < b ? 1 : a == b ? 2 : 4)) != 0; }

bool depthPass(const State& s, int depth, int stored) {
    if (!(s.fbz & FBZ_DEPTH)) return true;
    return compare((s.fbz >> 5) & 7, s.fbz & FBZ_DEPTHCONST ? int(s.za & 0xFFFF) : depth, stored);
}

bool chromaPass(const State& s, int r, int g, int b) {
    return !(s.fbz & FBZ_CHROMA) || uint32_t((r << 16) | (g << 8) | b) != (s.chroma & 0xFFFFFF);
}

static inline int fogTableAt(const State& s, int w) {
    int i = w >> 10;
    return std::min(255, s.fogBlend[i] + ((s.fogDelta[i] * ((w >> 2) & 0xFF)) >> 10));
}

static int blendFactor(int code, bool src, int sa, int da, int other, int fogless) {
    switch (code) {
    case 1: return sa + 1;
    case 2: return other + 1;
    case 3: return da + 1;
    case 4: return 256;
    case 5: return 256 - sa;
    case 6: return 256 - other;
    case 7: return 256 - da;
    case 15: return src ? std::min(sa, 256 - da) + 1 : fogless + 1;
    default: return 0;
    }
}

void finishPixel(const State& s, Px p, int x, int row, uint16_t* col, uint16_t* aux, Stats& st) {
    if (s.alpha & AM_TEST) {
        if (!compare((s.alpha >> 1) & 7, p.a, s.alpha >> 24)) { st.aFail++; return; }
    }
    int c[3] = { p.r, p.g, p.b };
    const int pre[3] = { p.r, p.g, p.b };
    if (s.fog & FOG_ON) {
        int f = 0;
        if (s.fog & FOG_Z) f = p.fogZ;
        else if (s.fog & FOG_ALPHA) f = p.fogA;
        else {
            int w = p.fogW;
            if (s.fbz & FBZ_BIAS) w = std::max(0, std::min(0xFFFF, w + int16_t(s.za)));
            f = fogTableAt(s, w);
        }
        for (int k = 0; k < 3; k++) {
            int fc = (s.fogColor >> (16 - 8 * k)) & 0xFF;
            int keep = s.fog & FOG_MULT ? 0 : c[k];
            if (s.fog & FOG_CONST) c[k] = clamp255(fc + keep);
            else c[k] = clamp255((((s.fog & FOG_ADD ? 0 : fc) - keep) * (f + 1) >> 8) + keep);
        }
    }
    int a = p.a;
    if (s.alpha & AM_BLEND) {
        uint16_t d = col[x];
        int dc[3] = { (d >> 11) & 31, (d >> 5) & 63, d & 31 };
        dc[0] = (dc[0] << 3) | (dc[0] >> 2); dc[1] = (dc[1] << 2) | (dc[1] >> 4); dc[2] = (dc[2] << 3) | (dc[2] >> 2);
        if ((s.fbz & FBZ_DITHERSUB) && (s.fbz & FBZ_DITHER)) {
            int sub = (15 - ditherAt(s.fbz, x, row)) >> 1;
            dc[0] = std::min(255, dc[0] + sub); dc[1] = std::min(255, dc[1] + (sub >> 1)); dc[2] = std::min(255, dc[2] + sub);
        }
        int da = s.fbz & FBZ_ALPHAPLANES ? aux[x] & 0xFF : 0xFF;
        for (int k = 0; k < 3; k++) {
            int sf = blendFactor((s.alpha >> 8) & 15, true, p.a, da, dc[k], 0);
            int df = blendFactor((s.alpha >> 12) & 15, false, p.a, da, c[k], pre[k]);
            c[k] = std::min(255, (c[k] * sf + dc[k] * df) >> 8);
        }
        a = std::min(255, (((s.alpha >> 16) & 15) == 4 ? p.a : 0) + (((s.alpha >> 20) & 15) == 4 ? da : 0));
    }
    if (s.fbz & FBZ_RGB) col[x] = ditherPixel(s.fbz, x, row, c[0], c[1], c[2]);
    if (s.fbz & FBZ_AUX) aux[x] = uint16_t(s.fbz & FBZ_ALPHAPLANES ? a : p.depth);
    st.out++;
}

// ---------------------------------------------------------------- state

void finishState(State& s) {
    bool wBuffer = (s.fbz & FBZ_WBUF) != 0;
    int rs = s.cp & 3, as = (s.cp >> 2) & 3, m = (s.cp >> 10) & 7, am = (s.cp >> 19) & 7, al = (s.cp >> 5) & 3;
    s.useTex = rs == 1 || as == 1 || (s.cp & CP_OVERRIDE) || m == 4 || am == 4;
    for (int t = 0; t < 2; t++) {
        TexState& x = s.tex[t];
        int cm = (x.mode >> 14) & 7, ca = (x.mode >> 23) & 7;
        x.needOther = !(x.mode & TM_ZERO) || !(x.mode & TM_AZERO) || cm == 2 || ca == 2;
        x.needLocal = (x.mode & (TM_SUB | TM_ASUB | TM_ADDC | TM_ADDA | TM_AADDC | TM_AADDA)) || cm == 1 || cm == 3 || ca == 1 || ca == 3;
        x.replace = (x.mode & (TM_ZERO | TM_SUB | TM_ADDC | TM_ADDA | TM_INV)) == (TM_ZERO | TM_ADDC)
                 && (x.mode & (TM_AZERO | TM_ASUB | TM_AINV)) == TM_AZERO && (x.mode & (TM_AADDC | TM_AADDA));
        if (x.replace) x.needOther = false;
    }
    s.useT0 = s.useTex && s.tex[0].ram;
    s.useT1 = s.useTex && s.tex[1].ram && s.useT0 && s.tex[0].needOther && !s.sendConfig;
    s.needW = wBuffer || ((s.fog & FOG_ON) && !(s.fog & (FOG_CONST | FOG_ALPHA | FOG_Z)));
    s.needIterRgb = rs == 0 || !(s.cp & CP_LOCAL_C0) || (s.cp & CP_OVERRIDE);
    s.needIterA = as == 0 || al == 0 || ((s.fog & (FOG_ON | FOG_CONST | FOG_Z | FOG_ALPHA)) == (FOG_ON | FOG_ALPHA));
    s.needAlpha = (s.alpha & (AM_TEST | AM_BLEND)) || (s.fbz & FBZ_ALPHAPLANES);
    for (int i = 0; i < PLANE; i++)
        for (int k = 0; k < 4; k++) {
            int sh = k == 3 ? 24 : 16 - 8 * k;
            s.k0[k][i] = int16_t((s.c0 >> sh) & 0xFF);
            s.k1[k][i] = int16_t((s.c1 >> sh) & 0xFF);
        }
}

// ---------------------------------------------------------------- texture units

// Texture coordinates (8 fraction bits) and LODs for lanes i0 up to i1 (both
// multiples of 8, on the chunk's grid)
static void coordinates(const TexState& t, const Tmu& m, int lodBase, int x, int row, int64_t dx, int64_t dy, int i0, int i1, Scratch& w, int& lodLo, int& lodHi) {
    dx += i0;
    int64_t s0 = sext(m.s + dy * m.dsdy + dx * m.dsdx, 50), t0 = sext(m.t + dy * m.dtdy + dx * m.dtdx, 50);
    V8 lmin = set8(t.lodMin), lmax = set8(t.lodMax);
    int base = std::max(-16384, std::min(16383, lodBase + t.lodBias));
    alignas(16) int16_t dl[8] = {};
    if (t.mode & TM_LODDITHER) for (int i = 0; i < 8; i++) dl[i] = int16_t(DITHER4[(row & 3) * 4 + ((x + i0 + i) & 3)] << 4);
    V8 lod0 = add8(set8(base), ld8(dl));
    if (!(t.mode & TM_PERSP)) {
        for (int i = i0; i < i1; i++) {
            w.s[i] = int32_t(uint32_t(uint64_t(s0) >> 24)); w.t[i] = int32_t(uint32_t(uint64_t(t0) >> 24));
            s0 += m.dsdx; t0 += m.dtdx;
        }
        V8 l = min8(max8(lod0, lmin), lmax);
        for (int i = i0; i < i1; i += 8) st8(w.lod + i, l);
        lodLo = lodHi = w.lod[i0];
        if (t.mode & TM_LODDITHER) for (int i = 1; i < 4; i++) { lodLo = std::min<int>(lodLo, w.lod[i0 + i]); lodHi = std::max<int>(lodHi, w.lod[i0 + i]); }
        return;
    }
    int64_t w0 = sext(m.w + dy * m.dwdy + dx * m.dwdx, 50);
    double ds = double(m.dsdx), dt = double(m.dtdx), dw = double(m.dwdx);
    VD vs = ramp(double(s0), ds), vt = ramp(double(t0), dt), vw = ramp(double(w0), dw);
    ds *= 4; dt *= 4; dw *= 4;
    const VF scale = setF(4096.0f);
    const V4 half = set4(8), abs = set4(0x7FFFFFFF), byte = set4(0xFF), k256 = set4(256), k87 = set4(87), unbias = set4((127 + 32) << 8);
    const bool clampW = (t.mode & TM_CLAMPW) != 0;
    V8 lo = set8(32767), hi = set8(-32768);
    for (int i = i0; i < i1; i += 8) {
        V4 l[2];
        for (int h = 0; h < 2; h++) {
            VF fw = oneIfZeroF(floatD(vw));
            VF r = divF(scale, fw);
            V4 si = sar4<4>(add4(truncF(mulF(floatD(vs), r)), half));
            V4 ti = sar4<4>(add4(truncF(mulF(floatD(vt), r)), half));
            if (clampW) { V4 n = negF(fw); si = andnot4(n, si); ti = andnot4(n, ti); }
            st4(w.s + i + h * 4, si); st4(w.t + i + h * 4, ti);
            V4 b = shr4<15>(and4(bitsF(fw), abs)), f = and4(b, byte);
            l[h] = add4(sub4(b, unbias), mulhi4(mulsmall4(f, sub4(k256, f)), k87));
            stepD(vs, ds); stepD(vt, dt); stepD(vw, dw);
        }
        V8 v = min8(max8(sub8(lod0, pack4(l[0], l[1])), lmin), lmax);
        st8(w.lod + i, v);
        lo = min8(lo, v); hi = max8(hi, v);
    }
    alignas(16) int16_t e[16];
    st8(e, lo); st8(e + 8, hi);
    lodLo = e[0]; lodHi = e[8];
    for (int i = 1; i < 8; i++) { lodLo = std::min<int>(lodLo, e[i]); lodHi = std::max<int>(lodHi, e[8 + i]); }
}

template <bool WIDE> static inline uint64_t texelAt(const TexState& t, uint32_t base, uint32_t off) {
    if (!WIDE) return t.lo->e[t.ram[(base + off) & t.mask]];
    const uint8_t* p = t.ram + ((base + off * 2) & t.mask);
    return t.lo->e[p[0]] + t.hi->e[p[1]];
}

template <bool WIDE, bool BILINEAR> static inline uint64_t sample(const TexState& t, int lv, int32_t s, int32_t v) {
    const uint32_t base = t.base[lv];
    const int smax = t.smax[lv], tmax = t.tmax[lv], sh = t.sShift[lv];
    s >>= lv; v >>= lv;
    if (!BILINEAR) {
        s >>= 8; v >>= 8;
        if (t.mode & TM_CLAMPS) s = std::max(0, std::min(s, smax));
        if (t.mode & TM_CLAMPT) v = std::max(0, std::min(v, tmax));
        return texelAt<WIDE>(t, base, (uint32_t(v & tmax) << sh) + uint32_t(s & smax));
    }
    s -= 0x80; v -= 0x80;
    uint32_t sf = (s >> 4) & 15, tf = (v >> 4) & 15;
    s >>= 8; v >>= 8;
    int s1 = s + 1, v1 = v + 1;
    if (t.mode & TM_CLAMPS) { s = std::max(0, std::min(s, smax)); s1 = std::max(0, std::min(s1, smax)); }
    if (t.mode & TM_CLAMPT) { v = std::max(0, std::min(v, tmax)); v1 = std::max(0, std::min(v1, tmax)); }
    uint32_t r0 = uint32_t(v & tmax) << sh, r1 = uint32_t(v1 & tmax) << sh;
    s &= smax; s1 &= smax;
    uint32_t w11 = sf * tf, w01 = sf * 16 - w11, w10 = tf * 16 - w11, w00 = 256 - sf * 16 - tf * 16 + w11;
    uint64_t sum = texelAt<WIDE>(t, base, r0 + uint32_t(s)) * w00 + texelAt<WIDE>(t, base, r0 + uint32_t(s1)) * w01
                 + texelAt<WIDE>(t, base, r1 + uint32_t(s)) * w10 + texelAt<WIDE>(t, base, r1 + uint32_t(s1)) * w11;
    return (sum >> 8) & 0x00FF00FF00FF00FFull;
}

template <bool WIDE, bool BILINEAR> static void fetchLevel(const TexState& t, int lv, int i0, int i1, Scratch& w) {
    for (int i = i0; i < i1; i++) w.texel[i] = sample<WIDE, BILINEAR>(t, lv, w.s[i], w.t[i]);
}

static inline uint64_t sampleAny(const TexState& t, int lod, int32_t s, int32_t v) {
    int lv = t.level[lod >> 8];
    bool bi = (t.mode & (lod == t.lodMin ? TM_MAGFILTER : TM_MINFILTER)) != 0;
    return t.wide ? (bi ? sample<true, true>(t, lv, s, v) : sample<true, false>(t, lv, s, v))
                  : (bi ? sample<false, true>(t, lv, s, v) : sample<false, false>(t, lv, s, v));
}

static void fetch(const TexState& t, int lodLo, int lodHi, int i0, int i1, Scratch& w) {
    int lv = t.level[lodLo >> 8];
    bool mag = (t.mode & TM_MAGFILTER) != 0, min = (t.mode & TM_MINFILTER) != 0;
    if (lv == t.level[lodHi >> 8] && (mag == min || lodLo > t.lodMin || lodHi == t.lodMin)) {
        bool bi = lodLo > t.lodMin ? min : mag;
        if (t.wide) { if (bi) fetchLevel<true, true>(t, lv, i0, i1, w); else fetchLevel<true, false>(t, lv, i0, i1, w); }
        else { if (bi) fetchLevel<false, true>(t, lv, i0, i1, w); else fetchLevel<false, false>(t, lv, i0, i1, w); }
        return;
    }
    for (int i = i0; i < i1; i++) w.texel[i] = sampleAny(t, w.lod[i], w.s[i], w.t[i]);
}

static inline int detailAt(const TexState& t, int lod) {
    int d = t.detailBias - lod;
    return d <= 0 ? 0 : std::min(t.detailMax, (d << t.detailScale) >> 8);
}

// ---------------------------------------------------------------- the combine units

// ((o - l) * f + a), clamped and perhaps inverted, on lanes i0 up to i1. A null
// input is zero; f is turned round (255 - f) unless rev. Returns where the
// result is, which can be one of the inputs.
static const int16_t* mix(int16_t* out, const int16_t* o, const int16_t* l, const int16_t* f, bool rev, const int16_t* a, bool inv, int i0, int i1) {
    if (!inv) {
        if (!o && !l) return a ? a : ZERO;
        if (!l && !a && !f && !rev) return o;
    }
    const V8 one = set8(1), flip = set8(rev ? 0 : 255), top = set8(255), none = set8(0), turn = set8(inv ? 255 : 0);
    if (o && !l && !a && f) {
        for (int i = i0; i < i1; i += 8)
            st8(out + i, xor8(scale8(ld8(o + i), add8(xor8(ld8(f + i), flip), one)), turn));
        return out;
    }
    if (!o) o = ZERO;
    if (!l) l = ZERO;
    if (!f) f = ZERO;
    if (!a) a = ZERO;
    for (int i = i0; i < i1; i += 8) {
        V8 v = scale8(sub8(ld8(o + i), ld8(l + i)), add8(xor8(ld8(f + i), flip), one));
        v = min8(max8(add8(v, ld8(a + i)), none), top);
        st8(out + i, xor8(v, turn));
    }
    return out;
}

// One texture unit over a chunk: up is the unit before it (null for none).
static void textureUnit(int n, const Cmd& c, const State& st, const int16_t* const* up, int x, int row, int64_t dx, int64_t dy, int i0, int i1, Scratch& w, const int16_t** out) {
    const TexState& t = st.tex[n];
    const uint32_t mode = t.mode;
    int cm = (mode >> 14) & 7, ca = (mode >> 23) & 7;
    bool needLod = cm >= 4 || ca >= 4 || (mode & TM_TRILINEAR);
    if (t.needLocal || needLod) {
        int lo, hi;
        coordinates(t, c.tmu[n], c.lodBase[n], x, row, dx, dy, i0, i1, w, lo, hi);
        if (t.needLocal) {
            fetch(t, lo, hi, i0, i1, w);
            for (int i = i0; i < i1; i += 8) planes8(w.texel + i, w.tx[n][0] + i, w.tx[n][1] + i, w.tx[n][2] + i, w.tx[n][3] + i);
        }
    }
    const int16_t* local[4] = { w.tx[n][0], w.tx[n][1], w.tx[n][2], w.tx[n][3] };
    if (t.replace) { for (int k = 0; k < 4; k++) out[k] = local[k]; return; }
    if (cm == 4 || ca == 4) for (int i = i0; i < i1; i++) w.det[i] = int16_t(detailAt(t, w.lod[i]));
    if (cm == 5 || ca == 5) for (int i = i0; i < i1; i++) w.lf[i] = int16_t(w.lod[i] & 0xFF);
    for (int k = 0; k < 4; k++) {
        bool al = k == 3;
        const int16_t* o = (mode & (al ? TM_AZERO : TM_ZERO)) || !up ? nullptr : up[k];
        const int16_t* l = mode & (al ? TM_ASUB : TM_SUB) ? local[k] : nullptr;
        const int16_t* f = nullptr;
        switch (al ? ca : cm) {
        case 1: f = local[k]; break;
        case 2: f = up ? up[3] : nullptr; break;
        case 3: f = local[3]; break;
        case 4: f = w.det; break;
        case 5: f = w.lf; break;
        default: break;
        }
        const int16_t* a = nullptr;
        if (al) { if (mode & (TM_AADDC | TM_AADDA)) a = local[3]; }
        else if ((mode & (TM_ADDC | TM_ADDA)) == TM_ADDC) a = local[k];
        else if ((mode & (TM_ADDC | TM_ADDA)) == TM_ADDA) a = local[3];
        bool rev = (mode & (al ? TM_AREV : TM_REV)) != 0;
        int16_t turned[PLANE];
        if ((mode & TM_TRILINEAR) && (o || l)) {
            // Trilinear: at odd LODs the fraction runs the other way.
            for (int i = i0; i < i1; i++) turned[i] = int16_t((f ? f[i] : 0) ^ (((w.lod[i] >> 8) & 1) != int(rev) ? 0 : 255));
            f = turned; rev = true;
        }
        out[k] = mix(w.tm[n][k], o, l, f, rev, a, (mode & (al ? TM_AINV : TM_INV)) != 0, i0, i1);
    }
}

// ---------------------------------------------------------------- spans, by the chunk

static void iterate(int16_t* out, uint32_t v, uint32_t d, int n, int i0, int i1) {
    int64_t a = int64_t(int32_t(v)), b = a + int64_t(int32_t(d)) * (n - 1);
    if (a >= 0 && b >= 0 && a < 0x100000 && b < 0x100000) {
        V4 x = ramp4(v + d * uint32_t(i0), d), s = set4(int32_t(d * 4)), s2 = set4(int32_t(d * 8)), y = add4(x, s);
        for (int i = i0; i < i1; i += 8) {
            st8(out + i, pack4(sar4<12>(x), sar4<12>(y)));
            x = add4(x, s2); y = add4(y, s2);
        }
        return;
    }
    v += d * uint32_t(i0);
    for (int i = i0; i < i1; i++, v += d) out[i] = int16_t(clampColour(v));
}

static void iterateDepth(uint16_t* out, uint32_t v, uint32_t d, int n, int i0, int i1) {
    int64_t a = int64_t(int32_t(v)), b = a + int64_t(int32_t(d)) * (n - 1);
    if (a >= 0 && b >= 0 && a < 0x10000000 && b < 0x10000000) {
        V4 x = ramp4(v + d * uint32_t(i0), d), s = set4(int32_t(d * 4)), s2 = set4(int32_t(d * 8)), y = add4(x, s), off = set4(0x8000);
        for (int i = i0; i < i1; i += 8) {
            st8(out + i, xor8(pack4(sub4(sar4<12>(x), off), sub4(sar4<12>(y), off)), set8(-32768)));
            x = add4(x, s2); y = add4(y, s2);
        }
        return;
    }
    v += d * uint32_t(i0);
    for (int i = i0; i < i1; i++, v += d) out[i] = uint16_t(clampDepth(v));
}

static void iterateW(uint16_t* out, int64_t v, int64_t d, int n) {
    int64_t b = v + d * (n - 1);
    int e = (n + 7) & ~7;
    if (v >= 0 && b >= 0 && v < (int64_t(1) << 32) && b < (int64_t(1) << 32)) {
        // The float conversion finds the exponent. Clearing the bits sixteen
        // below each set one keeps its rounding out of the twelve bits used.
        uint32_t d32 = uint32_t(uint64_t(d));
        V4 x = ramp4(uint32_t(uint64_t(v)), d32), s = set4(int32_t(d32 * 4)), k = set4((158 << 12) - 0x8000);
        for (int i = 0; i < e; i += 8) {
            V4 h[2];
            for (V4& o : h) {
                V4 u = shr4<1>(x);
                u = andnot4(shr4<16>(u), u);
                o = sub4(k, shr4<11>(bitsF(toF(u))));
                x = add4(x, s);
            }
            st8(out + i, xor8(pack4(h[0], h[1]), set8(-32768)));
        }
        return;
    }
    for (int i = 0; i < n; i++, v += d) out[i] = wFloat(v);
}

static inline V8 compare8(int func, V8 a, V8 b) {
    switch (func) {
    case 0: return set8(0);
    case 1: return gt8(b, a);
    case 2: return eq8(a, b);
    case 3: return xor8(gt8(a, b), set8(-1));
    case 4: return gt8(a, b);
    case 5: return xor8(eq8(a, b), set8(-1));
    case 6: return xor8(gt8(b, a), set8(-1));
    default: return set8(-1);
    }
}

static inline uint64_t liveLanes(const int16_t* m, int i0, int i1) {
    uint64_t v = 0;
    for (int i = i0; i < i1; i += 8) v |= uint64_t(bits8(ld8(m + i))) << i;
    return v;
}

struct BlendIn { V8 sa, da; };
// One blending factor (0..256); SF/DF of -1 decide at run time.
template <int CODE, bool SRC> static inline V8 factor8(int code, const BlendIn& b, V8 other, V8 fogless) {
    const V8 one = set8(1), full = set8(256);
    switch (CODE >= 0 ? CODE : code) {
    case 1: return add8(b.sa, one);
    case 2: return add8(other, one);
    case 3: return add8(b.da, one);
    case 4: return full;
    case 5: return sub8(full, b.sa);
    case 6: return sub8(full, other);
    case 7: return sub8(full, b.da);
    case 15: return SRC ? add8(min8(b.sa, sub8(full, b.da)), one) : add8(fogless, one);
    default: return set8(0);
    }
}

template <int SF, int DF> static void blendPlanes(int sfc, int dfc, const int16_t* const* src, const int16_t* const* pre, const int16_t* sa, const int16_t* da, Scratch& w, int i0, int i1) {
    for (int k = 0; k < 3; k++) {
        const int16_t *s = src[k], *d = w.dst[k], *p = pre[k];
        int16_t* o = w.bl[k];
        for (int i = i0; i < i1; i += 8) {
            BlendIn b = { ld8(sa + i), ld8(da + i) };
            V8 sv = ld8(s + i), dv = ld8(d + i), pv = ld8(p + i);
            V8 x = mullo8(sv, factor8<SF, true>(sfc, b, dv, pv)), y = mullo8(dv, factor8<DF, false>(dfc, b, sv, pv));
            st8(o + i, shr8<8>(addsu8(x, y)));
        }
    }
}

static void chunkSpan(const Cmd& c, const State& s, int x, int row, int64_t dx, int64_t dy, int n, uint16_t* col, uint16_t* aux, Scratch& w) {
    // Whole blocks of eight are read and written back, the lanes past the
    // span's end unchanged. Where they'd run into the next row's memory, which
    // can be another worker's, the row is worked on in a copy.
    const bool copied = uint32_t(x + ((n + 7) & ~7)) > s.rowPixels;
    uint16_t *oldC = col + x, *oldZ = aux + x;
    if (copied) {
        memcpy(w.oldC, oldC, size_t(n) * 2); memcpy(w.oldZ, oldZ, size_t(n) * 2);
        oldC = w.oldC; oldZ = w.oldZ;
    }
    const uint32_t fbz = s.fbz, cp = s.cp;
    int e = (n + 7) & ~7, i0 = 0, i1 = e;
    const V8 sign = set8(-32768);
    const int16_t* run = maskRun + CHUNK - n;
    for (int i = 0; i < e; i += 8) st8(w.mask + i, ld8(run + i));
    w.stats.in += unsigned(n);
    uint64_t live = n == 64 ? ~0ull : (1ull << n) - 1;
    if (fbz & FBZ_STIPPLE) {
        if (fbz & FBZ_STIPPAT) {
            int16_t p[8];
            for (int i = 0; i < 8; i++) p[i] = int16_t(stippleOff(s, x + i, row, s.stipple) ? 0 : -1);
            for (int i = 0; i < e; i += 8) st8(w.mask + i, and8(ld8(w.mask + i), ld8(p)));
        } else
            for (int i = 0; i < n; i++) {
                if (!(w.rot >> 31)) w.mask[i] = 0;
                w.rot = (w.rot << 1) | (w.rot >> 31);
            }
        live = liveLanes(w.mask, 0, e);
        if (!live) return;
    }

    // Depth
    if (s.needW) iterateW(w.wf, int64_t(uint64_t(c.w) + uint64_t(dy) * uint64_t(c.wdy) + uint64_t(dx) * uint64_t(c.wdx)), c.wdx, n);
    const bool alphaPlanes = (fbz & FBZ_ALPHAPLANES) != 0;
    const bool storeAux = (fbz & FBZ_AUX) != 0;
    const uint32_t z0 = c.c[4] + uint32_t(dy) * c.cdy[4] + uint32_t(dx) * c.cdx[4];
    const bool testDepth = (fbz & FBZ_DEPTH) != 0;
    if (testDepth || (storeAux && !alphaPlanes)) {
        if (fbz & FBZ_WBUF) memcpy(w.dep, w.wf, size_t(e) * 2);
        else iterateDepth(w.dep, z0, c.cdx[4], n, 0, e);
        if (fbz & FBZ_BIAS) {
            V8 b = set8(int16_t(s.za));
            for (int i = 0; i < e; i += 8) st8(w.dep + i, xor8(addss8(xor8(ld8(w.dep + i), sign), b), sign));
        }
    }
    if (testDepth) {
        int func = (fbz >> 5) & 7;
        int before = __builtin_popcountll(live);
        V8 k = set8(int16_t(uint16_t(s.za ^ 0x8000)));
        const bool constant = (fbz & FBZ_DEPTHCONST) != 0;
        live = 0;
        for (int i = 0; i < e; i += 8) {
            V8 d = constant ? k : xor8(ld8(w.dep + i), sign);
            V8 m = and8(ld8(w.mask + i), compare8(func, d, xor8(ld8(oldZ + i), sign)));
            st8(w.mask + i, m);
            live |= uint64_t(bits8(m)) << i;
        }
        w.stats.zFail += unsigned(before - __builtin_popcountll(live));
    }
    auto narrow = [&] {             // to the blocks that still have something in them
        i0 = __builtin_ctzll(live) & ~7;
        i1 = ((63 - __builtin_clzll(live)) & ~7) + 8;
    };
    if (!live) return;
    narrow();

    // Textures
    const int16_t* tex[4] = { ZERO, ZERO, ZERO, ZERO };
    if (s.useTex) {
        if (s.sendConfig) {
            for (int k = 0; k < 4; k++) {
                V8 v = set8(k == 3 ? 0 : (s.config >> (16 - 8 * k)) & 0xFF);
                for (int i = i0; i < i1; i += 8) st8(w.tm[0][k] + i, v);
                tex[k] = w.tm[0][k];
            }
        } else if (s.useT0) {
            const int16_t* up[4] = { ZERO, ZERO, ZERO, ZERO };
            if (s.useT1) textureUnit(1, c, s, nullptr, x, row, dx, dy, i0, i1, w, up);
            textureUnit(0, c, s, s.useT1 ? up : nullptr, x, row, dx, dy, i0, i1, w, tex);
        }
    }

    // Colour combine unit inputs
    if (s.needIterRgb)
        for (int k = 0; k < 3; k++) iterate(w.it[k], c.c[k] + uint32_t(dy) * c.cdy[k] + uint32_t(dx) * c.cdx[k], c.cdx[k], n, i0, i1);
    if (s.needIterA) iterate(w.it[3], c.c[3] + uint32_t(dy) * c.cdy[3] + uint32_t(dx) * c.cdx[3], c.cdx[3], n, i0, i1);
    const int al = (cp >> 5) & 3;
    const bool fogZ = (s.fog & FOG_ON) && (s.fog & FOG_Z);
    if (al == 2 || fogZ) {
        uint16_t z[PLANE];
        iterateDepth(z, z0, c.cdx[4], n, i0, i1);
        for (int i = i0; i < i1; i += 8) st8(w.za + i, shr8<8>(ld8(z + i)));
    }
    const int16_t *other[4], *local[4];
    for (int k = 0; k < 3; k++) {
        other[k] = (cp & 3) == 0 ? w.it[k] : (cp & 3) == 1 ? tex[k] : (cp & 3) == 2 ? s.k1[k] : ZERO;
        local[k] = cp & CP_LOCAL_C0 ? s.k0[k] : w.it[k];
    }
    if (cp & CP_OVERRIDE)
        for (int k = 0; k < 3; k++) {
            for (int i = i0; i < i1; i += 8) st8(w.loc[k] + i, sel8(gt8(ld8(tex[3] + i), set8(127)), ld8(s.k0[k] + i), ld8(w.it[k] + i)));
            local[k] = w.loc[k];
        }
    int as = (cp >> 2) & 3;
    other[3] = as == 0 ? w.it[3] : as == 1 ? tex[3] : as == 2 ? s.k1[3] : ZERO;
    local[3] = al == 0 ? w.it[3] : al == 1 ? s.k0[3] : al == 2 ? w.za : ZERO;

    if (fbz & FBZ_CHROMA) {
        V8 kr = set8((s.chroma >> 16) & 0xFF), kg = set8((s.chroma >> 8) & 0xFF), kb = set8(s.chroma & 0xFF), all = set8(-1);
        for (int i = i0; i < i1; i += 8) {
            V8 hit = and8(eq8(ld8(other[0] + i), kr), and8(eq8(ld8(other[1] + i), kg), eq8(ld8(other[2] + i), kb)));
            st8(w.mask + i, and8(ld8(w.mask + i), xor8(hit, all)));
        }
        int before = __builtin_popcountll(live);
        live = liveLanes(w.mask, i0, i1);
        w.stats.chromaFail += unsigned(before - __builtin_popcountll(live));
        if (!live) return;
    }
    if (fbz & FBZ_ALPHAMASK) {
        V8 one = set8(1);
        for (int i = i0; i < i1; i += 8) st8(w.mask + i, and8(ld8(w.mask + i), eq8(and8(ld8(other[3] + i), one), one)));
        int before = __builtin_popcountll(live);
        live = liveLanes(w.mask, i0, i1);
        w.stats.aFail += unsigned(before - __builtin_popcountll(live));
        if (!live) return;
    }

    const int16_t* cc[4] = { ZERO, ZERO, ZERO, ZERO };
    if (s.needAlpha) {
        int m = (cp >> 19) & 7;
        const int16_t* f = m == 1 || m == 3 ? local[3] : m == 2 ? other[3] : m == 4 ? tex[3] : nullptr;
        cc[3] = mix(w.cc[3], cp & CP_AZERO ? nullptr : other[3], cp & CP_ASUB ? local[3] : nullptr, f, (cp & CP_AREV) != 0,
                    cp & (CP_AADDC | CP_AADDA) ? local[3] : nullptr, (cp & CP_AINV) != 0, i0, i1);
        if (s.alpha & AM_TEST) {
            int func = (s.alpha >> 1) & 7;
            V8 ref = set8(int(s.alpha >> 24));
            for (int i = i0; i < i1; i += 8) st8(w.mask + i, and8(ld8(w.mask + i), compare8(func, ld8(cc[3] + i), ref)));
            int before = __builtin_popcountll(live);
            live = liveLanes(w.mask, i0, i1);
            w.stats.aFail += unsigned(before - __builtin_popcountll(live));
            if (!live) return;
        }
    }
    narrow();
    w.stats.out += unsigned(__builtin_popcountll(live));
    if (!(fbz & (FBZ_RGB | FBZ_AUX))) return;

    if (fbz & FBZ_RGB) {
        int m = (cp >> 10) & 7;
        for (int k = 0; k < 3; k++) {
            const int16_t* f = m == 1 ? local[k] : m == 2 ? other[3] : m == 3 ? local[3] : m == 4 ? tex[3] : nullptr;
            uint32_t ad = cp & (CP_ADDC | CP_ADDA);
            cc[k] = mix(w.cc[k], cp & CP_ZERO ? nullptr : other[k], cp & CP_SUB ? local[k] : nullptr, f, (cp & CP_REV) != 0,
                        ad == CP_ADDC ? local[k] : ad == CP_ADDA ? local[3] : nullptr, (cp & CP_INV) != 0, i0, i1);
        }
    }

    // Fog
    const int16_t* pre[3] = { cc[0], cc[1], cc[2] };
    if ((s.fog & FOG_ON) && (fbz & FBZ_RGB)) {
        const V8 one = set8(1), none = set8(0), top = set8(255);
        const bool keep = !(s.fog & FOG_MULT);
        if (!(s.fog & FOG_CONST)) {
            if (s.fog & FOG_Z) for (int i = i0; i < i1; i += 8) st8(w.fb + i, add8(ld8(w.za + i), one));
            else if (s.fog & FOG_ALPHA) for (int i = i0; i < i1; i += 8) st8(w.fb + i, add8(ld8(w.it[3] + i), one));
            else if (fbz & FBZ_BIAS) for (int i = i0; i < i1; i++) w.fb[i] = int16_t(fogTableAt(s, std::max(0, std::min(0xFFFF, w.wf[i] + int16_t(s.za)))) + 1);
            else for (int i = i0; i < i1; i++) w.fb[i] = int16_t(fogTableAt(s, w.wf[i]) + 1);
        }
        for (int k = 0; k < 3; k++) {
            int fc = (s.fogColor >> (16 - 8 * k)) & 0xFF;
            const int16_t* in = cc[k];
            int16_t* o = w.fg[k];
            if (s.fog & FOG_CONST) {
                V8 f = set8(fc);
                for (int i = i0; i < i1; i += 8) st8(o + i, keep ? min8(add8(f, ld8(in + i)), top) : f);
            } else {
                V8 f = set8(s.fog & FOG_ADD ? 0 : fc);
                for (int i = i0; i < i1; i += 8) {
                    V8 v = keep ? ld8(in + i) : none;
                    st8(o + i, min8(max8(add8(scale8(sub8(f, v), ld8(w.fb + i)), v), none), top));
                }
            }
            cc[k] = o;
        }
    }

    // Blending with the frame buffer
    if (s.alpha & AM_BLEND) {
        int sf = (s.alpha >> 8) & 15, df = (s.alpha >> 12) & 15;
        const int16_t* sa = cc[3];
        const int16_t* da = w.dst[3];
        if (alphaPlanes) {
            for (int i = i0; i < i1; i += 8) st8(w.dst[3] + i, and8(ld8(oldZ + i), set8(255)));
        } else
            for (int i = i0; i < i1; i += 8) st8(w.dst[3] + i, set8(255));
        if ((fbz & FBZ_RGB) && !(sf == 4 && (df == 0 || (df > 7 && df < 15)))) {
            const V8 m5 = set8(31), m6 = set8(63);
            for (int i = i0; i < i1; i += 8) {
                V8 d = ld8(oldC + i), r = shr8<11>(d), g = and8(shr8<5>(d), m6), b = and8(d, m5);
                st8(w.dst[0] + i, or8(shl8<3>(r), shr8<2>(r)));
                st8(w.dst[1] + i, or8(shl8<2>(g), shr8<4>(g)));
                st8(w.dst[2] + i, or8(shl8<3>(b), shr8<2>(b)));
            }
            if ((fbz & (FBZ_DITHERSUB | FBZ_DITHER)) == (FBZ_DITHERSUB | FBZ_DITHER)) {
                int16_t q[8], h[8];
                for (int i = 0; i < 8; i++) { q[i] = int16_t((15 - ditherAt(fbz, x + i, row)) >> 1); h[i] = int16_t(q[i] >> 1); }
                for (int i = i0; i < i1; i += 8)
                    for (int k = 0; k < 3; k++) st8(w.dst[k] + i, min8(add8(ld8(w.dst[k] + i), ld8(k == 1 ? h : q)), set8(255)));
            }
            switch (sf * 16 + df) {
            case 0x15: blendPlanes<1, 5>(sf, df, cc, pre, sa, da, w, i0, i1); break;
            case 0x14: blendPlanes<1, 4>(sf, df, cc, pre, sa, da, w, i0, i1); break;
            case 0x44: blendPlanes<4, 4>(sf, df, cc, pre, sa, da, w, i0, i1); break;
            case 0x45: blendPlanes<4, 5>(sf, df, cc, pre, sa, da, w, i0, i1); break;
            case 0x20: blendPlanes<2, 0>(sf, df, cc, pre, sa, da, w, i0, i1); break;
            case 0x02: blendPlanes<0, 2>(sf, df, cc, pre, sa, da, w, i0, i1); break;
            case 0x06: blendPlanes<0, 6>(sf, df, cc, pre, sa, da, w, i0, i1); break;
            default: blendPlanes<-1, -1>(sf, df, cc, pre, sa, da, w, i0, i1); break;
            }
            for (int k = 0; k < 3; k++) cc[k] = w.bl[k];
        }
        if (alphaPlanes && storeAux) {
            const bool useS = ((s.alpha >> 16) & 15) == 4, useD = ((s.alpha >> 20) & 15) == 4;
            for (int i = i0; i < i1; i += 8)
                st8(w.bl[3] + i, min8(add8(useS ? ld8(sa + i) : set8(0), useD ? ld8(da + i) : set8(0)), set8(255)));
            cc[3] = w.bl[3];
        }
    }

    // Store
    const uint64_t span = i1 - i0 == 64 ? ~0ull : ((1ull << (i1 - i0)) - 1) << i0;
    const bool whole = live == span;
    auto keep = [&](uint16_t* to, int i, V8 v) { st8(to + i, whole ? v : sel8(ld8(w.mask + i), v, ld8(to + i))); };
    if (fbz & FBZ_RGB) {
        if (fbz & FBZ_DITHER) {
            alignas(16) int16_t q[8];
            for (int i = 0; i < 8; i++) q[i] = int16_t(ditherAt(fbz, x + i, row));
            const V8 d = ld8(q);
            for (int i = i0; i < i1; i += 8) {
                V8 r = ld8(cc[0] + i), g = ld8(cc[1] + i), b = ld8(cc[2] + i);
                r = shr8<4>(add8(add8(sub8(shl8<1>(r), shr8<4>(r)), shr8<7>(r)), d));
                g = shr8<4>(add8(add8(sub8(shl8<2>(g), shr8<4>(g)), shr8<6>(g)), d));
                b = shr8<4>(add8(add8(sub8(shl8<1>(b), shr8<4>(b)), shr8<7>(b)), d));
                keep(oldC, i, or8(shl8<11>(r), or8(shl8<5>(g), b)));
            }
        } else
            for (int i = i0; i < i1; i += 8)
                keep(oldC, i, or8(shl8<11>(shr8<3>(ld8(cc[0] + i))), or8(shl8<5>(shr8<2>(ld8(cc[1] + i))), shr8<3>(ld8(cc[2] + i)))));
        if (copied) memcpy(col + x, w.oldC, size_t(n) * 2);
    }
    if (storeAux) {
        const int16_t* v = alphaPlanes ? cc[3] : reinterpret_cast<const int16_t*>(w.dep);
        for (int i = i0; i < i1; i += 8) keep(oldZ, i, ld8(v + i));
        if (copied) memcpy(aux + x, w.oldZ, size_t(n) * 2);
    }
}

// ---------------------------------------------------------------- spans, by the pixel

struct Rgba { int v[4]; };

static Rgba texturePixel(const State& s, const Cmd& c, int n, Rgba up, int x, int row, int64_t dx, int64_t dy) {
    const TexState& t = s.tex[n];
    const Tmu& m = c.tmu[n];
    int64_t sv = sext(m.s + dy * m.dsdy + dx * m.dsdx, 50), tv = sext(m.t + dy * m.dtdy + dx * m.dtdx, 50);
    int lod = std::max(-16384, std::min(16383, c.lodBase[n] + t.lodBias));
    int32_t si, ti;
    if (t.mode & TM_PERSP) {
        float w = float(double(sext(m.w + dy * m.dwdy + dx * m.dwdx, 50)));
        if (w == 0) w = 1;
        float r = 4096.0f / w;
        auto fix = [r](int64_t v) {
            float q = float(double(v)) * r;
            q = std::max(-1073741824.0f, std::min(1073741824.0f, q));
            return (int32_t(q) + 8) >> 4;
        };
        si = fix(sv); ti = fix(tv);
        if ((t.mode & TM_CLAMPW) && w < 0) si = ti = 0;
        uint32_t bits;
        memcpy(&bits, &w, 4);
        lod -= log2bits(bits & 0x7FFFFFFF) - ((127 + 32) << 8);
    } else {
        si = int32_t(uint32_t(uint64_t(sv) >> 24)); ti = int32_t(uint32_t(uint64_t(tv) >> 24));
    }
    if (t.mode & TM_LODDITHER) lod += DITHER4[(row & 3) * 4 + (x & 3)] << 4;
    lod = std::min(std::max(lod, t.lodMin), t.lodMax);
    uint64_t q = sampleAny(t, lod, si, ti);
    int local[4] = { int((q >> 32) & 0xFFFF), int((q >> 16) & 0xFFFF), int(q & 0xFFFF), int(q >> 48) };
    Rgba out;
    for (int k = 0; k < 4; k++) {
        bool al = k == 3;
        int o = t.mode & (al ? TM_AZERO : TM_ZERO) ? 0 : up.v[k];
        if (t.mode & (al ? TM_ASUB : TM_SUB)) o -= local[k];
        int f = 0;
        switch ((t.mode >> (al ? 23 : 14)) & 7) {
        case 1: f = local[k]; break;
        case 2: f = up.v[3]; break;
        case 3: f = local[3]; break;
        case 4: f = detailAt(t, lod); break;
        case 5: f = lod & 0xFF; break;
        default: break;
        }
        bool rev = (t.mode & (al ? TM_AREV : TM_REV)) != 0;
        if ((t.mode & TM_TRILINEAR) && ((lod >> 8) & 1)) rev = !rev;
        if (!rev) f ^= 0xFF;
        int a = 0;
        if (al) { if (t.mode & (TM_AADDC | TM_AADDA)) a = local[3]; }
        else if ((t.mode & (TM_ADDC | TM_ADDA)) == TM_ADDC) a = local[k];
        else if ((t.mode & (TM_ADDC | TM_ADDA)) == TM_ADDA) a = local[3];
        int v = clamp255((o * (f + 1) >> 8) + a);
        out.v[k] = t.mode & (al ? TM_AINV : TM_INV) ? v ^ 0xFF : v;
    }
    return out;
}

static void referenceSpan(const Cmd& c, const State& s, int x0, int x1, int row, int64_t dx, int64_t dy, uint16_t* col, uint16_t* aux, Scratch& w) {
    const uint32_t cp = s.cp;
    for (int x = x0; x < x1; x++, dx++) {
        w.stats.in++;
        if (s.fbz & FBZ_STIPPLE) {
            bool off = stippleOff(s, x, row, s.fbz & FBZ_STIPPAT ? s.stipple : w.rot);
            if (!(s.fbz & FBZ_STIPPAT)) w.rot = (w.rot << 1) | (w.rot >> 31);
            if (off) continue;
        }
        uint32_t v[5];
        for (int k = 0; k < 5; k++) v[k] = c.c[k] + uint32_t(dy) * c.cdy[k] + uint32_t(dx) * c.cdx[k];
        int wf = wFloat(int64_t(uint64_t(c.w) + uint64_t(dy) * uint64_t(c.wdy) + uint64_t(dx) * uint64_t(c.wdx)));
        int z = clampDepth(v[4]);
        int depth = s.fbz & FBZ_WBUF ? wf : z;
        if (s.fbz & FBZ_BIAS) depth = std::max(0, std::min(0xFFFF, depth + int16_t(s.za)));
        if (!depthPass(s, depth, aux[x])) { w.stats.zFail++; continue; }

        Rgba tex = {};
        if (s.sendConfig) tex = { { int((s.config >> 16) & 0xFF), int((s.config >> 8) & 0xFF), int(s.config & 0xFF), 0 } };
        else if (s.tex[0].ram) {
            if (s.tex[1].ram) tex = texturePixel(s, c, 1, tex, x, row, dx, dy);
            tex = texturePixel(s, c, 0, tex, x, row, dx, dy);
        }
        int it[4], other[4], local[4];
        for (int k = 0; k < 4; k++) it[k] = clampColour(v[k]);
        auto part = [](uint32_t argb, int k) { return int((argb >> (k == 3 ? 24 : 16 - 8 * k)) & 0xFF); };
        bool useC0 = cp & CP_OVERRIDE ? (tex.v[3] & 0x80) != 0 : (cp & CP_LOCAL_C0) != 0;
        for (int k = 0; k < 4; k++) {
            int sel = k == 3 ? (cp >> 2) & 3 : cp & 3;
            other[k] = sel == 0 ? it[k] : sel == 1 ? tex.v[k] : sel == 2 ? part(s.c1, k) : 0;
            local[k] = useC0 ? part(s.c0, k) : it[k];
        }
        int al = (cp >> 5) & 3;
        local[3] = al == 0 ? it[3] : al == 1 ? part(s.c0, 3) : al == 2 ? z >> 8 : 0;
        if (!chromaPass(s, other[0], other[1], other[2])) { w.stats.chromaFail++; continue; }
        if ((s.fbz & FBZ_ALPHAMASK) && !(other[3] & 1)) { w.stats.aFail++; continue; }
        int out[4];
        for (int k = 0; k < 4; k++) {
            bool a = k == 3;
            int o = cp & (a ? CP_AZERO : CP_ZERO) ? 0 : other[k];
            if (cp & (a ? CP_ASUB : CP_SUB)) o -= local[k];
            int f = 0;
            switch ((cp >> (a ? 19 : 10)) & 7) {
            case 1: f = local[k]; break;
            case 2: f = other[3]; break;
            case 3: f = local[3]; break;
            case 4: f = tex.v[3]; break;
            default: break;
            }
            if (!(cp & (a ? CP_AREV : CP_REV))) f ^= 0xFF;
            int ad = 0;
            if (a) { if (cp & (CP_AADDC | CP_AADDA)) ad = local[3]; }
            else if ((cp & (CP_ADDC | CP_ADDA)) == CP_ADDC) ad = local[k];
            else if ((cp & (CP_ADDC | CP_ADDA)) == CP_ADDA) ad = local[3];
            int r = clamp255((o * (f + 1) >> 8) + ad);
            out[k] = cp & (a ? CP_AINV : CP_INV) ? r ^ 0xFF : r;
        }
        finishPixel(s, Px{ out[0], out[1], out[2], out[3], depth, wf, z >> 8, it[3] }, x, row, col, aux, w.stats);
    }
}

// ---------------------------------------------------------------- triangles

static inline int64_t floorDiv(int64_t a, int64_t b) { int64_t q = a / b; return q - ((a % b) < 0); }
// The first row or column whose centre is at or after a 12.4 coordinate
static inline int firstCentre(int v) { return (v + 7) >> 4; }

// Steps down an edge a row at a time: x is the first pixel centre at or to the
// right of it.
struct Edge {
    int64_t x = 0, step = 0;
    int32_t rem = 0, remStep = 0, den = 1;
    void start(int xa, int ya, int xb, int yb, int y) {
        int dx = xb - xa, dy = yb - ya;
        den = 16 * dy;
        int64_t num = int64_t(xa - 8) * dy + int64_t(16 * y + 8 - ya) * dx + den - 1;
        x = floorDiv(num, den);
        rem = int32_t(num - x * den);
        step = floorDiv(int64_t(16) * dx, den);
        remStep = int32_t(int64_t(16) * dx - step * den);
    }
    void next() {
        x += step; rem += remStep;
        if (rem >= den) { rem -= den; x++; }
    }
};

// Where a row's memory is, or scratch where the board has none
static inline uint16_t* rowAt(const State& s, uint32_t off, int row, int x1, uint16_t* nowhere) {
    if (off != ~0u) {
        uint64_t at = uint64_t(off) + uint64_t(row) * s.rowPixels * 2;
        if (at + uint64_t(x1) * 2 <= s.fbBytes) return s.fb + at / 2;
    }
    for (int i = 0; i < x1; i++) nowhere[i] = 0xFFFF;
    return nowhere;
}

void draw(const Cmd& c, Scratch& w, int worker, int workers, bool reference) {
    const State& s = *c.st;
    const bool flip = (s.fbz & FBZ_YORIGIN) != 0;
    int yb = std::max(c.y0, 0), ye = std::min(c.y1, 1024), xl = 0, xr = 1024;
    if ((s.fbz & FBZ_CLIP) || c.kind == Cmd::FILL) {
        yb = std::max(yb, s.clipT); ye = std::min(ye, s.clipB);
        xl = s.clipL; xr = s.clipR;
    }
    if (flip) { ye = std::min(ye, s.yOrigin + 1); yb = std::max(yb, s.yOrigin - 1023); }
    if (yb >= ye || xl >= xr) return;
    auto mine = [&](int row) { return workers == 1 || (row >> BAND) % workers == worker; };

    if (c.kind == Cmd::FILL) {
        for (int y = yb; y < ye; y++) {
            int row = flip ? s.yOrigin - y : y;
            if (!mine(row)) continue;
            if (s.fbz & FBZ_RGB) {
                uint16_t* d = rowAt(s, s.colOff, row, xr, w.voidC);
                const uint16_t* p = s.fill[row & 3];
                int x = xl;
                for (; x < xr && (x & 3); x++) d[x] = p[x & 3];
                for (; x + 4 <= xr; x += 4) memcpy(d + x, p, 8);
                for (; x < xr; x++) d[x] = p[x & 3];
            }
            if (s.fbz & FBZ_AUX) {
                uint16_t* d = rowAt(s, s.auxOff, row, xr, w.voidZ);
                std::fill(d + xl, d + xr, uint16_t(s.za));
            }
            if (s.fbz & (FBZ_RGB | FBZ_AUX)) w.stats.out += unsigned(xr - xl);
        }
        return;
    }

    // The longest edge runs from top to bottom; the other two share its rows.
    int o[3] = { 0, 1, 2 };
    if (c.y[o[1]] < c.y[o[0]]) std::swap(o[0], o[1]);
    if (c.y[o[2]] < c.y[o[1]]) std::swap(o[1], o[2]);
    if (c.y[o[1]] < c.y[o[0]]) std::swap(o[0], o[1]);
    int X[3], Y[3];
    for (int i = 0; i < 3; i++) { X[i] = c.x[o[i]]; Y[i] = c.y[o[i]]; }
    int64_t area = int64_t(X[1] - X[0]) * (Y[2] - Y[0]) - int64_t(X[2] - X[0]) * (Y[1] - Y[0]);
    if (!area) return;
    const bool longLeft = area > 0;
    const int ym = firstCentre(Y[1]);
    Edge lng, shrt;
    bool upper = yb < ym;
    lng.start(X[0], Y[0], X[2], Y[2], yb);
    if (upper) shrt.start(X[0], Y[0], X[1], Y[1], yb);
    const int ax = c.x[0] >> 4, ay = c.y[0] >> 4;
    for (int y = yb; y < ye; y++) {
        if (y >= ym && (upper || y == yb)) { shrt.start(X[1], Y[1], X[2], Y[2], y); upper = false; }
        int row = flip ? s.yOrigin - y : y;
        if (mine(row)) {
            int64_t a = longLeft ? lng.x : shrt.x, b = longLeft ? shrt.x : lng.x;
            int x0 = int(std::max<int64_t>(a, xl)), x1 = int(std::min<int64_t>(b, xr));
            if (x0 < x1) {
                uint16_t* col = rowAt(s, s.colOff, row, x1, w.voidC);
                uint16_t* aux = rowAt(s, s.auxOff, row, x1, w.voidZ);
                if (reference) referenceSpan(c, s, x0, x1, row, x0 - ax, y - ay, col, aux, w);
                else for (int x = x0; x < x1; x += CHUNK) chunkSpan(c, s, x, row, x - ax, y - ay, std::min(CHUNK, x1 - x), col, aux, w);
            }
        }
        lng.next(); shrt.next();
    }
}

} // namespace voodoo
