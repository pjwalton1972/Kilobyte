// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// 80-bit extended reals in whole-number arithmetic: the exact half of the
// Pentium's FPU (i587.cpp). Results are the same bits on every host.
// Rounding, precision control, denormals, NaN rules and the exception flags
// follow the x87; each operation returns its flags through F80Ctx.
#pragma once
#include <cstdint>
#include <cstring>

struct F80 {
    uint64_t m = 0;                      // mantissa, with its explicit integer bit
    uint16_t se = 0;                     // sign and 15-bit exponent (bias 16383)
    bool sign() const { return (se & 0x8000) != 0; }
    int exp() const { return se & 0x7FFF; }
};

struct F80Ctx {
    enum { IE = 1, DE = 2, ZE = 4, OE = 8, UE = 16, PE = 32 };
    int rc = 0;                          // rounding: 0 nearest, 1 down, 2 up, 3 towards zero
    int bits = 64;                       // precision: 24, 53 or 64
    uint16_t masks = 0x3F;               // a set bit masks that exception
    uint16_t flags = 0;                  // exceptions raised (gathered)
    bool c1 = false;                     // the last rounding made the magnitude bigger
    static F80Ctx of(uint16_t cw) {
        static const uint8_t b[4] = { 24, 64, 53, 64 };
        F80Ctx c; c.rc = (cw >> 10) & 3; c.bits = b[(cw >> 8) & 3]; c.masks = cw & 0x3F; return c;
    }
};

inline constexpr uint64_t F80_ONE = 0x8000000000000000ull;
inline F80 f80Make(bool neg, int e, uint64_t m) { F80 v; v.m = m; v.se = uint16_t((neg ? 0x8000 : 0) | e); return v; }
inline F80 f80Indefinite() { return f80Make(true, 0x7FFF, 0xC000000000000000ull); }
inline F80 f80Zero(bool neg) { return f80Make(neg, 0, 0); }
inline F80 f80Inf(bool neg) { return f80Make(neg, 0x7FFF, F80_ONE); }
inline bool f80IsZero(const F80& v) { return !v.m && !v.exp(); }
inline bool f80IsInf(const F80& v) { return v.exp() == 0x7FFF && v.m == F80_ONE; }
// Encodings the 387 onwards refuse: a non-zero exponent without the integer bit.
inline bool f80Unsupported(const F80& v) { return v.exp() && !(v.m & F80_ONE); }
inline bool f80IsNan(const F80& v) { return v.exp() == 0x7FFF && (v.m & F80_ONE) && (v.m << 1); }
inline bool f80IsSnan(const F80& v) { return f80IsNan(v) && !(v.m & 0x4000000000000000ull); }
inline bool f80IsDenormal(const F80& v) { return !v.exp() && v.m; }

inline uint64_t f64Bits(double d) { uint64_t b; memcpy(&b, &d, 8); return b; }
inline double f64From(uint64_t b) { double d; memcpy(&d, &b, 8); return d; }

F80 f80FromF64(uint64_t bits);                       // exact; flags are the caller's (denormal, SNaN)
F80 f80FromF32(uint32_t bits);
F80 f80FromInt(int64_t v);
uint64_t f80ToF64(const F80& v, F80Ctx& c);          // rounds by c.rc; range errors by c.masks
uint32_t f80ToF32(const F80& v, F80Ctx& c);
double f80Nearest(const F80& v);                     // nearest double, no flags
// The value as a double if it is one exactly (normal, zero, infinity or quiet NaN).
bool f80IsF64(const F80& v, double& d);

F80 f80Add(F80 a, F80 b, bool subtract, F80Ctx& c);
F80 f80Mul(F80 a, F80 b, F80Ctx& c);
F80 f80Div(F80 a, F80 b, F80Ctx& c);
F80 f80Sqrt(F80 a, F80Ctx& c);
F80 f80RoundInt(F80 a, F80Ctx& c);                   // FRNDINT
F80 f80Scale(F80 a, F80 b, F80Ctx& c);               // FSCALE
// To a signed whole number of 16, 32 or 64 bits; out of range raises IE and
// gives the "integer indefinite".
int64_t f80ToInt(F80 a, int bits, F80Ctx& c);
// FPREM (nearest false) and FPREM1; returns C0-C3 bits of the status word.
F80 f80Rem(F80 a, F80 b, bool nearest, F80Ctx& c, uint16_t& cc);
// -1 less, 0 equal, 1 greater, 2 unordered. No flags; the caller looks for NaNs.
int f80Compare(const F80& a, const F80& b);
// NaN operands: the x87's choice of result (IE if one is signalling).
F80 f80PickNan(const F80& a, const F80& b, F80Ctx& c);

// Transcendentals to about 62 bits, exceptions for special operands included.
F80 f80Exp2m1(F80 x, F80Ctx& c);                     // F2XM1
F80 f80Yl2x(F80 y, F80 x, F80Ctx& c);                // FYL2X
F80 f80Yl2xp1(F80 y, F80 x, F80Ctx& c);              // FYL2XP1
