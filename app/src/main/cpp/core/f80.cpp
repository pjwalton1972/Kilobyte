// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// 80-bit extended reals in whole-number arithmetic (see f80.h).
#include "f80.h"
#include <cmath>

typedef F80Ctx C;

// ---------------------------------------------------------------- 128-bit helpers

struct U128 { uint64_t hi, lo; };

static inline int clz64(uint64_t v) {
#if defined(__GNUC__)
    return __builtin_clzll(v);
#else
    int n = 0; while (!(v & F80_ONE)) { v <<= 1; n++; } return n;
#endif
}

static inline U128 mul64(uint64_t a, uint64_t b) {
#if defined(__SIZEOF_INT128__)
    unsigned __int128 p = (unsigned __int128)a * b;
    return { uint64_t(p >> 64), uint64_t(p) };
#else
    uint64_t al = uint32_t(a), ah = a >> 32, bl = uint32_t(b), bh = b >> 32;
    uint64_t ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    uint64_t mid = (ll >> 32) + uint32_t(lh) + uint32_t(hl);
    return { hh + (lh >> 32) + (hl >> 32) + (mid >> 32), (mid << 32) | uint32_t(ll) };
#endif
}
static inline uint64_t mulHi(uint64_t a, uint64_t b) { return mul64(a, b).hi; }

// n / d with n.hi < d: the quotient fits 64 bits.
static inline uint64_t div128(U128 n, uint64_t d, uint64_t& rem) {
#if defined(__SIZEOF_INT128__)
    unsigned __int128 v = ((unsigned __int128)n.hi << 64) | n.lo;
    uint64_t q = uint64_t(v / d);
    rem = uint64_t(v - (unsigned __int128)q * d);
    return q;
#else
    uint64_t q = 0, r = n.hi;
    for (int i = 63; i >= 0; i--) {
        bool top = (r >> 63) != 0;
        r = (r << 1) | ((n.lo >> i) & 1);
        if (top || r >= d) { r -= d; q |= uint64_t(1) << i; }
    }
    rem = r;
    return q;
#endif
}

// Shift right, keeping anything lost as a one in the bottom bit.
static inline U128 shrJam(U128 v, int n) {
    if (n <= 0) return v;
    if (n < 64) return { v.hi >> n, (v.lo >> n) | (v.hi << (64 - n)) | ((v.lo << (64 - n)) != 0) };
    if (n == 64) return { 0, v.hi | (v.lo != 0) };
    if (n < 128) return { 0, (v.hi >> (n - 64)) | (((v.hi << (128 - n)) | v.lo) != 0) };
    return { 0, uint64_t((v.hi | v.lo) != 0) };
}

// ---------------------------------------------------------------- rounding

// Should a magnitude with these bits below the last place be rounded up?
static inline bool roundsUp(int rc, bool neg, bool odd, uint64_t below, bool more, uint64_t half) {
    switch (rc) {
    case 0: return below > half || (below == half && (more || odd));
    case 1: return neg && (below || more);
    case 2: return !neg && (below || more);
    default: return false;
    }
}

// Round and pack a value hi.lo x 2^(e - 16383 - 63), hi's top bit set.
static F80 pack(bool neg, int e, uint64_t hi, uint64_t lo, C& c) {
    c.c1 = false;
    uint64_t unit = uint64_t(1) << (64 - c.bits);    // one in the last place (1 at 64 bits)
    auto round = [&](uint64_t& h, uint64_t l, bool& inexact) -> bool {
        // Returns the carry out of the top.
        bool up;
        if (unit == 1) { inexact = l != 0; up = roundsUp(c.rc, neg, h & 1, l, false, F80_ONE); }
        else {
            uint64_t below = h & (unit - 1);
            inexact = below || l;
            up = roundsUp(c.rc, neg, (h & unit) != 0, below, l != 0, unit >> 1);
            h &= ~(unit - 1);
        }
        c.c1 = up;
        if (!up) return false;
        h += unit;
        return h == 0 || h < unit;
    };
    bool inexact;
    if (e < 1) {
        uint64_t h = hi; bool in2;
        bool carry = round(h, lo, in2);              // as if the exponent had no limit
        bool tiny = e < 0 || !carry;
        if (!(c.masks & C::UE)) {
            if (tiny) {
                c.flags |= C::UE;
                if (in2) c.flags |= C::PE; else c.c1 = false;
                if (carry) { h = F80_ONE; e++; }
                e += 24576;
                if (e < 1) { c.flags |= C::PE; c.c1 = false; return f80Zero(neg); }   // far below even that
                return f80Make(neg, e, h);
            }
        }
        U128 v = shrJam({ hi, lo }, 1 - e);
        h = v.hi;
        round(h, v.lo, inexact);
        if (inexact) { c.flags |= C::PE; if (tiny) c.flags |= C::UE; } else c.c1 = false;
        return f80Make(neg, (h & F80_ONE) ? 1 : 0, h);
    }
    uint64_t h = hi;
    if (round(h, lo, inexact)) { h = F80_ONE; e++; }
    if (e >= 0x7FFF) {
        c.flags |= C::OE;
        if (!(c.masks & C::OE)) {
            if (inexact) c.flags |= C::PE; else c.c1 = false;
            e -= 24576;
            if (e >= 0x7FFF) { c.flags |= C::PE; c.c1 = true; return f80Inf(neg); }
            return f80Make(neg, e, h);
        }
        c.flags |= C::PE;
        bool toInf = c.rc == 0 || (c.rc == 1 && neg) || (c.rc == 2 && !neg);
        c.c1 = toInf;
        return toInf ? f80Inf(neg) : f80Make(neg, 0x7FFE, ~(unit - 1));
    }
    if (inexact) c.flags |= C::PE; else c.c1 = false;
    return f80Make(neg, e, h);
}

// A finite, non-zero value with its mantissa normalised.
struct Num { bool neg; int e; uint64_t m; };
static inline Num norm(const F80& v) {
    Num n{ v.sign(), v.exp(), v.m };
    if (!n.e) n.e = 1;
    if (!(n.m & F80_ONE)) { int s = clz64(n.m); n.m <<= s; n.e -= s; }
    return n;
}

F80 f80PickNan(const F80& a, const F80& b, C& c) {
    bool an = f80IsNan(a), bn = f80IsNan(b), as = f80IsSnan(a), bs = f80IsSnan(b);
    if (as || bs) c.flags |= C::IE;
    F80 r;
    if (an && bn) {
        if (as != bs) r = as ? b : a;                // the quiet one
        else if (a.m != b.m) r = a.m > b.m ? a : b;  // the larger mantissa
        else r = a.se < b.se ? a : b;                // the positive one
    } else r = an ? a : b;
    r.m |= 0x4000000000000000ull;
    return r;
}

static inline F80 invalid(C& c) { c.flags |= C::IE; return f80Indefinite(); }
// A pseudo-denormal (exponent 0 with the integer bit) in its ordinary form.
static inline F80 tidy(F80 a) { if (!a.exp() && (a.m & F80_ONE)) a.se |= 1; return a; }
static inline void denorm(const F80& a, C& c) { if (f80IsDenormal(a)) c.flags |= C::DE; }

// ---------------------------------------------------------------- conversions

F80 f80FromF64(uint64_t b) {
    bool neg = b >> 63; int e = int(b >> 52) & 0x7FF; uint64_t f = b & 0xFFFFFFFFFFFFFull;
    if (e == 0x7FF) return f80Make(neg, 0x7FFF, F80_ONE | (f << 11));
    if (!e) {
        if (!f) return f80Zero(neg);
        int s = clz64(f);
        return f80Make(neg, 16383 - 1022 - (s - 11), f << s);
    }
    return f80Make(neg, e - 1023 + 16383, F80_ONE | (f << 11));
}
F80 f80FromF32(uint32_t b) {
    bool neg = b >> 31; int e = int(b >> 23) & 0xFF; uint64_t f = b & 0x7FFFFF;
    if (e == 0xFF) return f80Make(neg, 0x7FFF, F80_ONE | (f << 40));
    if (!e) {
        if (!f) return f80Zero(neg);
        int s = clz64(f);
        return f80Make(neg, 16383 - 126 - (s - 40), f << s);
    }
    return f80Make(neg, e - 127 + 16383, F80_ONE | (f << 40));
}
F80 f80FromInt(int64_t v) {
    if (!v) return f80Zero(false);
    uint64_t m = v < 0 ? 0 - uint64_t(v) : uint64_t(v);
    int s = clz64(m);
    return f80Make(v < 0, 16383 + 63 - s, m << s);
}

// Round to a shorter format: fbits of fraction, exponent bias, top exponent.
static uint64_t shorten(const F80& v, C& c, int fbits, int bias, int emax) {
    uint64_t sign = v.sign() ? uint64_t(1) << (fbits + (fbits == 52 ? 11 : 8)) : 0;
    uint64_t inf = uint64_t(emax) << fbits;
    c.c1 = false;
    if (f80Unsupported(v)) { c.flags |= C::IE; return (uint64_t(1) << (fbits + (fbits == 52 ? 11 : 8))) | inf | (uint64_t(1) << (fbits - 1)); }
    if (v.exp() == 0x7FFF) {
        if (!(v.m << 1)) return sign | inf;
        if (f80IsSnan(v)) c.flags |= C::IE;
        return sign | inf | (((v.m | 0x4000000000000000ull) << 1) >> (64 - fbits));
    }
    if (!v.m) return sign;
    Num n = norm(v);
    int e = n.e - 16383 + bias;
    int sh = 63 - fbits;                             // bits to drop
    auto round = [&](uint64_t m, int drop, bool sticky, bool& inexact) -> uint64_t {
        uint64_t below = m & ((uint64_t(1) << drop) - 1), q = m >> drop;
        inexact = below || sticky;
        bool up = roundsUp(c.rc, n.neg, q & 1, below, sticky, uint64_t(1) << (drop - 1));
        c.c1 = up;
        return q + up;
    };
    bool inexact;
    if (e < 1) {
        bool in2;
        bool tiny = e < 0 || (round(n.m, sh, false, in2) >> (fbits + 1)) == 0;
        U128 s = shrJam({ n.m, 0 }, 1 - e);
        uint64_t q = round(s.hi, sh, s.lo != 0, inexact);
        if (tiny && !(c.masks & C::UE)) { c.flags |= C::UE; return sign | q; }   // not stored
        if (inexact) c.flags |= C::PE | (tiny ? C::UE : 0);
        return sign | q;
    }
    uint64_t q = round(n.m, sh, false, inexact);
    if (q >> (fbits + 1)) { q >>= 1; e++; }
    if (e >= emax) {
        c.flags |= C::OE | ((c.masks & C::OE) ? C::PE : 0);
        bool toInf = c.rc == 0 || (c.rc == 1 && n.neg) || (c.rc == 2 && !n.neg);
        c.c1 = toInf;
        return sign | (toInf ? inf : inf - 1);
    }
    if (inexact) c.flags |= C::PE;
    return sign | (uint64_t(e) << fbits) | (q & ((uint64_t(1) << fbits) - 1));
}
uint64_t f80ToF64(const F80& v, C& c) { return shorten(v, c, 52, 1023, 0x7FF); }
uint32_t f80ToF32(const F80& v, C& c) { return uint32_t(shorten(v, c, 23, 127, 0xFF)); }
double f80Nearest(const F80& v) { C c; return f64From(f80ToF64(v, c)); }

bool f80IsF64(const F80& v, double& d) {
    int e = v.exp();
    uint64_t sign = uint64_t(v.sign()) << 63;
    if (!(v.m & F80_ONE)) { if (v.m || e) return false; d = f64From(sign); return true; }
    if (v.m & 0x7FF) return false;
    uint64_t f = (v.m << 1) >> 12;
    if (e == 0x7FFF) {
        if (f && !(f >> 51)) return false;           // a signalling NaN stays as it is
        d = f64From(sign | 0x7FF0000000000000ull | f); return true;
    }
    int de = e - 16383 + 1023;
    if (de < 1 || de > 2046) return false;
    d = f64From(sign | (uint64_t(de) << 52) | f);
    return true;
}

// ---------------------------------------------------------------- arithmetic

F80 f80Add(F80 a, F80 b, bool sub, C& c) {
    c.c1 = false;
    if (f80Unsupported(a) || f80Unsupported(b)) return invalid(c);
    if (f80IsNan(a) || f80IsNan(b)) return f80PickNan(a, b, c);
    if (sub) b.se ^= 0x8000;
    if (f80IsInf(a) || f80IsInf(b)) {
        if (f80IsInf(a) && f80IsInf(b) && a.sign() != b.sign()) return invalid(c);
        denorm(a, c); denorm(b, c);
        return f80IsInf(a) ? a : b;
    }
    denorm(a, c); denorm(b, c);
    if (!a.m || !b.m) {
        if (!a.m && !b.m) return a.sign() == b.sign() ? a : f80Zero(c.rc == 1);
        Num n = norm(a.m ? a : b);
        return pack(n.neg, n.e, n.m, 0, c);
    }
    Num x = norm(a), y = norm(b);
    if (x.e < y.e || (x.e == y.e && x.m < y.m)) { Num t = x; x = y; y = t; }
    U128 v = shrJam({ y.m, 0 }, x.e - y.e);
    if (x.neg == y.neg) {
        uint64_t hi = x.m + v.hi;
        if (hi < x.m) {
            v = shrJam({ hi, v.lo }, 1);
            return pack(x.neg, x.e + 1, v.hi | F80_ONE, v.lo, c);
        }
        return pack(x.neg, x.e, hi, v.lo, c);
    }
    uint64_t lo = 0 - v.lo, hi = x.m - v.hi - (v.lo != 0);
    if (!hi && !lo) return f80Zero(c.rc == 1);
    int e = x.e;
    if (!hi) { hi = lo; lo = 0; e -= 64; }
    int s = clz64(hi);
    if (s) { hi = (hi << s) | (lo >> (64 - s)); lo <<= s; e -= s; }
    return pack(x.neg, e, hi, lo, c);
}

F80 f80Mul(F80 a, F80 b, C& c) {
    c.c1 = false;
    if (f80Unsupported(a) || f80Unsupported(b)) return invalid(c);
    if (f80IsNan(a) || f80IsNan(b)) return f80PickNan(a, b, c);
    bool neg = a.sign() != b.sign();
    if (f80IsInf(a) || f80IsInf(b)) {
        if (f80IsZero(a) || f80IsZero(b)) return invalid(c);
        denorm(a, c); denorm(b, c);
        return f80Inf(neg);
    }
    denorm(a, c); denorm(b, c);
    if (!a.m || !b.m) return f80Zero(neg);
    Num x = norm(a), y = norm(b);
    U128 p = mul64(x.m, y.m);
    int e = x.e + y.e - 16383 + 1;
    if (!(p.hi & F80_ONE)) { p.hi = (p.hi << 1) | (p.lo >> 63); p.lo <<= 1; e--; }
    return pack(neg, e, p.hi, p.lo, c);
}

F80 f80Div(F80 a, F80 b, C& c) {
    c.c1 = false;
    if (f80Unsupported(a) || f80Unsupported(b)) return invalid(c);
    if (f80IsNan(a) || f80IsNan(b)) return f80PickNan(a, b, c);
    bool neg = a.sign() != b.sign();
    if (f80IsInf(a)) { if (f80IsInf(b)) return invalid(c); denorm(b, c); return f80Inf(neg); }
    if (f80IsInf(b)) { denorm(a, c); return f80Zero(neg); }
    if (!b.m) {
        if (!a.m) return invalid(c);
        c.flags |= C::ZE;
        return f80Inf(neg);
    }
    denorm(a, c); denorm(b, c);
    if (!a.m) return f80Zero(neg);
    Num x = norm(a), y = norm(b);
    int e = x.e - y.e + 16383;
    U128 n;
    if (x.m >= y.m) n = { x.m >> 1, x.m << 63 }; else { n = { x.m, 0 }; e--; }
    uint64_t r, r2;
    uint64_t q = div128(n, y.m, r);
    uint64_t lo = div128({ r, 0 }, y.m, r2);
    return pack(neg, e, q, lo | (r2 != 0), c);
}

F80 f80Sqrt(F80 a, C& c) {
    c.c1 = false;
    if (f80Unsupported(a)) return invalid(c);
    if (f80IsNan(a)) return f80PickNan(a, a, c);
    if (f80IsZero(a)) return a;
    if (a.sign()) return invalid(c);
    if (f80IsInf(a)) return a;
    denorm(a, c);
    Num x = norm(a);
    int e = x.e - 16383;
    // The root of a 128-bit whole number with an even power of two outside.
    U128 n;
    if (e & 1) n = { x.m, 0 }; else n = { x.m >> 1, x.m << 63 };
    int re = (e - (e & 1)) / 2;
    double est = std::sqrt(double(n.hi)) * 4294967296.0;
    uint64_t r = est >= 18446744073709551615.0 ? ~uint64_t(0) : uint64_t(est);
    if (n.hi == ~uint64_t(0)) r = n.hi;
    else {
        if (r <= n.hi) r = n.hi + 1;
        uint64_t rem;
        uint64_t q = div128(n, r, rem);              // one Newton step doubles the good bits
        r = (r >> 1) + (q >> 1) + (r & q & 1);
        if (!(r & F80_ONE)) r = F80_ONE;
    }
    // Put it right to the last place: r*r <= n < (r+1)*(r+1).
    U128 sq = mul64(r, r);
    while (sq.hi > n.hi || (sq.hi == n.hi && sq.lo > n.lo)) { r--; sq = mul64(r, r); }
    U128 d{ n.hi - sq.hi - (n.lo < sq.lo), n.lo - sq.lo };
    while (d.hi > 1 || (d.hi == 1 && d.lo > (r << 1))) {   // more than 2r
        r++; sq = mul64(r, r);
        d = { n.hi - sq.hi - (n.lo < sq.lo), n.lo - sq.lo };
    }
    // Above half way when the remainder is more than r (it is never exactly half).
    uint64_t lo = !(d.hi | d.lo) ? 0 : (d.hi || d.lo > r) ? 0xC000000000000000ull : 0x4000000000000000ull;
    return pack(false, re + 16383, r, lo, c);
}

F80 f80RoundInt(F80 a, C& c) {
    c.c1 = false;
    if (f80Unsupported(a)) return invalid(c);
    if (f80IsNan(a)) return f80PickNan(a, a, c);
    if (f80IsZero(a) || f80IsInf(a)) return a;
    denorm(a, c);
    int e = a.exp() - 16383;
    if (e >= 63) return a;
    if (e < -1) {
        c.flags |= C::PE;
        bool up = (c.rc == 1 && a.sign()) || (c.rc == 2 && !a.sign());
        c.c1 = up;
        return up ? f80Make(a.sign(), 16383, F80_ONE) : f80Zero(a.sign());
    }
    int drop = 63 - e;                               // 1 to 64
    uint64_t q = drop == 64 ? 0 : a.m >> drop;
    uint64_t below = drop == 64 ? a.m : a.m & ((uint64_t(1) << drop) - 1);
    if (!below) return a;
    c.flags |= C::PE;
    bool up = roundsUp(c.rc, a.sign(), q & 1, below, false, uint64_t(1) << (drop - 1));
    c.c1 = up;
    q += up;
    if (!q) return f80Zero(a.sign());
    int s = clz64(q);
    return f80Make(a.sign(), 16383 + 63 - s, q << s);
}

int64_t f80ToInt(F80 a, int bits, C& c) {
    int64_t bad = int64_t(~uint64_t(0) << (bits - 1));
    c.c1 = false;
    if (f80Unsupported(a) || a.exp() == 0x7FFF || a.exp() - 16383 > 63) { c.flags |= C::IE; return bad; }
    C t = c; t.flags = 0;
    F80 r = f80RoundInt(a, t);
    uint64_t m = f80IsZero(r) ? 0 : r.m >> (63 - (r.exp() - 16383));
    uint64_t lim = uint64_t(1) << (bits - 1);
    if (r.exp() - 16383 > 63 || m > lim || (m == lim && !a.sign())) { c.flags |= C::IE; return bad; }
    c.flags |= t.flags & C::PE;                      // no denormal exception from FIST
    c.c1 = t.c1;
    return a.sign() ? int64_t(0 - m) : int64_t(m);
}

F80 f80Scale(F80 a, F80 b, C& c) {
    c.c1 = false;
    if (f80Unsupported(a) || f80Unsupported(b)) return invalid(c);
    if (f80IsNan(a) || f80IsNan(b)) return f80PickNan(a, b, c);
    if (f80IsInf(b)) {
        if (b.sign()) { if (f80IsInf(a)) return invalid(c); denorm(a, c); return f80Zero(a.sign()); }
        if (f80IsZero(a)) return invalid(c);
        denorm(a, c);
        return f80Inf(a.sign());
    }
    if (f80IsInf(a)) { denorm(b, c); return a; }
    if (f80IsZero(a)) { denorm(b, c); return a; }
    denorm(a, c); denorm(b, c);
    if (f80IsZero(b)) return tidy(a);
    int n = 0;
    int be = b.exp() - 16383;
    if (b.m && be >= 0) n = be > 15 ? 0x10000 : int(b.m >> (63 - be));
    if (b.sign()) n = -n;
    Num x = norm(a);
    C t = c; t.bits = 64;                            // precision control doesn't apply
    F80 r = pack(x.neg, x.e + n, x.m, 0, t);
    c.flags = t.flags; c.c1 = t.c1;
    return r;
}

int f80Compare(const F80& a, const F80& b) {
    if (f80Unsupported(a) || f80Unsupported(b) || f80IsNan(a) || f80IsNan(b)) return 2;
    if (!a.m && !b.m) return 0;
    if (!a.m) return b.sign() ? 1 : -1;
    if (!b.m) return a.sign() ? -1 : 1;
    if (a.sign() != b.sign()) return a.sign() ? -1 : 1;
    int r;
    int ae = a.exp() ? a.exp() : 1, be = b.exp() ? b.exp() : 1;
    if (ae != be) r = ae < be ? -1 : 1;
    else r = a.m == b.m ? 0 : a.m < b.m ? -1 : 1;
    return a.sign() ? -r : r;
}

F80 f80Rem(F80 a, F80 b, bool nearest, C& c, uint16_t& cc) {
    cc = 0;
    c.c1 = false;
    if (f80Unsupported(a) || f80Unsupported(b)) return invalid(c);
    if (f80IsNan(a) || f80IsNan(b)) return f80PickNan(a, b, c);
    if (f80IsInf(a) || f80IsZero(b)) return invalid(c);
    denorm(a, c); denorm(b, c);
    if (f80IsZero(a)) return a;
    if (f80IsInf(b)) return tidy(a);
    Num x = norm(a), y = norm(b);
    int d = x.e - y.e;
    if (d < -1 || (d < 0 && !nearest)) {
        C t = c; t.bits = 64;
        F80 v = pack(x.neg, x.e, x.m, 0, t);
        c.flags = t.flags;
        return v;
    }
    // Long division, a bit of the quotient at a time.
    uint64_t q = 0, r = x.m;
    int e = y.e;
    bool partial = d >= 64;
    int steps = d;
    if (partial) { steps = (d & 31) | 32; e = x.e - steps; }
    bool half = false;                               // d == -1: the remainder is r / 2
    if (d < 0) half = true;
    else {
        bool top = false;
        for (int i = 0; ; i++) {
            q <<= 1;
            if (top || r >= y.m) { r -= y.m; q |= 1; }
            if (i == steps) break;
            top = (r >> 63) != 0;
            r <<= 1;
        }
    }
    bool neg = x.neg;
    if (partial) {
        cc = 0x400;                                  // C2: not finished
        if (!r) return f80Zero(neg);
    } else {
        if (nearest) {
            // Take one more if that brings the remainder closer to zero.
            if (half) {
                // |a| = r/2 units of b's last place: more than half of b?
                if (r > y.m) {                       // y - r/2 = (2y - r) / 2
                    uint64_t t = y.m - (r - y.m);
                    q = 1; neg = !neg; r = t;
                }
                e--;
            } else {
                uint64_t rest = y.m - r;
                if (r > rest || (r == rest && (q & 1))) { r = rest; q++; neg = !neg; }
            }
        }
        if (q & 1) cc |= 0x200;
        if (q & 2) cc |= 0x4000;
        if (q & 4) cc |= 0x100;
        if (!r) return f80Zero(x.neg);
    }
    int s = clz64(r);
    C t = c; t.bits = 64;
    F80 v = pack(neg, e - s, r << s, 0, t);
    c.flags = t.flags;
    return v;
}

// ---------------------------------------------------------------- transcendentals

static const uint64_t LN2_M = 0xB17217F7D1CF79ACull;     // ln 2 = this x 2^-64
static const uint64_t LOG2E2_M = 0xB8AA3B295C17F0BCull;  // 2 / ln 2 = this x 2^-62

static C plainCtx() { C c; return c; }

// e^t - 1 over t, for |t| < 0.7: t as x 2^-64, result x 2^-63.
static uint64_t expm1Series(uint64_t t, bool neg) {
    // Horner on 1 + t/2 (1 + t/3 (1 + ...
    uint64_t h = F80_ONE;
    int n = 22;
    int lz = t ? clz64(t) : 64;                      // small t needs fewer terms
    if (lz > 2) n = 64 / (lz + 2) + 2;
    if (n > 22) n = 22;
    for (int k = n; k >= 2; k--) {
        uint64_t u = mulHi(t, h) / uint64_t(k);
        h = neg ? F80_ONE - u : F80_ONE + u;
    }
    return h;
}

F80 f80Exp2m1(F80 x, C& c) {
    c.c1 = false;
    if (f80Unsupported(x)) return invalid(c);
    if (f80IsNan(x)) return f80PickNan(x, x, c);
    if (f80IsZero(x)) return x;
    if (f80IsInf(x)) return x.sign() ? f80Make(true, 16383, F80_ONE) : x;
    denorm(x, c);
    c.flags |= C::PE;
    c.bits = 64;                                     // precision control doesn't apply
    int e = x.exp() - 16383;
    if (e >= 0) {
        if (e == 0 && x.m == F80_ONE) { c.flags &= ~C::PE; return x.sign() ? f80Make(true, 16382, F80_ONE) : x; }
        return f80FromF64(f64Bits(std::exp2(f80Nearest(x)) - 1.0));   // undefined on the real thing
    }
    C p = plainCtx();
    F80 t = f80Mul(x, f80Make(false, 16382, LN2_M), p);
    int te = 16382 - t.exp();
    if (te > 66) {
        // Tiny: x ln 2, with the exceptions for a result that small.
        F80 v = f80Mul(x, f80Make(false, 16382, LN2_M), c);
        c.flags |= C::PE | (v.exp() ? 0 : C::UE);
        return v;
    }
    uint64_t fix = te >= 64 ? 0 : t.m >> te;
    uint64_t h = expm1Series(fix, x.sign());
    int s = clz64(h);
    return f80Mul(t, f80Make(false, 16383 - s, h << s), p);
}

// log2((1 + s) / (1 - s)), s small.
static F80 log2Series(F80 s) {
    C p = plainCtx();
    F80 z = f80Mul(s, s, p);
    int ze = 16382 - z.exp();
    uint64_t zf = ze >= 64 || !z.m ? 0 : z.m >> ze;      // x 2^-64
    static uint64_t inv[24];
    if (!inv[0]) for (int k = 23; k >= 0; k--) inv[k] = uint64_t(F80_ONE / uint64_t(2 * k + 1));
    int n = 14;
    if (ze > 8) n = 64 / ze + 1;
    uint64_t h = inv[n];
    for (int k = n - 1; k >= 0; k--) h = inv[k] + mulHi(zf, h);
    // h x 2^-63 is in [1, 1.011)
    F80 r = f80Mul(s, f80Make(false, 16383, h), p);
    return f80Mul(r, f80Make(false, 16384, LOG2E2_M), p);
}

static F80 log2of(const Num& x) {
    int e = x.e - 16383;
    F80 m = f80Make(false, 16383, x.m);
    if (x.m > 0xB504F333F9DE6484ull) { m.se = 16382; e++; }
    C p = plainCtx();
    F80 one = f80Make(false, 16383, F80_ONE);
    F80 num = f80Add(m, one, true, p);
    F80 l = f80Zero(false);
    if (num.m) l = log2Series(f80Div(num, f80Add(m, one, false, p), p));
    return f80Add(f80FromInt(e), l, false, p);
}

F80 f80Yl2x(F80 y, F80 x, C& c) {
    c.c1 = false;
    if (f80Unsupported(x) || f80Unsupported(y)) return invalid(c);
    if (f80IsNan(x) || f80IsNan(y)) return f80PickNan(x, y, c);
    if (f80IsZero(x)) {
        if (f80IsZero(y)) return invalid(c);
        if (f80IsInf(y)) return f80Inf(!y.sign());
        c.flags |= C::ZE;
        return f80Inf(!y.sign());
    }
    if (x.sign()) return invalid(c);
    bool one = x.exp() == 16383 && x.m == F80_ONE;
    if (f80IsInf(x)) { if (f80IsZero(y)) return invalid(c); denorm(y, c); return f80Inf(y.sign()); }
    if (f80IsInf(y)) {
        if (one) return invalid(c);
        denorm(x, c);
        return f80Inf((x.exp() < 16383) != y.sign());
    }
    denorm(x, c); denorm(y, c);
    if (one) return f80Zero(y.sign());
    if (f80IsZero(y)) return f80Zero((x.exp() < 16383) != y.sign());
    C p = plainCtx();
    p.masks = c.masks;
    F80 r = f80Mul(log2of(norm(x)), y, p);
    c.flags |= p.flags | C::PE | (r.exp() ? 0 : C::UE);
    c.c1 = p.c1;
    return r;
}

F80 f80Yl2xp1(F80 y, F80 x, C& c) {
    c.c1 = false;
    if (f80Unsupported(x) || f80Unsupported(y)) return invalid(c);
    if (f80IsNan(x) || f80IsNan(y)) return f80PickNan(x, y, c);
    if (f80IsInf(x)) {
        if (x.sign() || f80IsZero(y)) return invalid(c);
        denorm(y, c);
        return f80Inf(y.sign());
    }
    if (f80IsInf(y)) {
        if (f80IsZero(x)) return invalid(c);
        denorm(x, c);
        return f80Inf(x.sign() != y.sign());
    }
    denorm(x, c); denorm(y, c);
    if (f80IsZero(x) || f80IsZero(y)) return f80Zero(x.sign() != y.sign());
    C p = plainCtx();
    F80 one = f80Make(false, 16383, F80_ONE), l;
    if (x.exp() >= 16381) {
        // A quarter or more: 1 + x loses nothing that matters.
        F80 t = f80Add(x, one, false, p);
        if (t.sign() || f80IsZero(t)) return x;
        l = log2of(norm(t));
    } else {
        F80 two = f80Make(false, 16384, F80_ONE);
        l = log2Series(f80Div(x, f80Add(x, two, false, p), p));
    }
    p = plainCtx();
    p.masks = c.masks;
    F80 r = f80Mul(l, y, p);
    c.flags |= p.flags | C::PE | (r.exp() ? 0 : C::UE);
    c.c1 = p.c1;
    return r;
}
