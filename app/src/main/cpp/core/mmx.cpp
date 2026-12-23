// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The MMX operations (see mmx.h).
#include "mmx.h"
#include <type_traits>

typedef uint64_t Q;

// Apply f to each 8, 16 or 32-bit part of a and b.
template <class T, class F> static inline Q each(Q a, Q b, F f) {
    Q r = 0;
    for (unsigned i = 0; i < 64; i += sizeof(T) * 8)
        r |= Q(typename std::make_unsigned<T>::type(f(T(a >> i), T(b >> i)))) << i;
    return r;
}

// Whole-word tricks for the ones games use most: no carries between the parts.
template <int W> static inline Q highBits() { return W == 8 ? 0x8080808080808080ull : W == 16 ? 0x8000800080008000ull : 0x8000000080000000ull; }
template <int W> static Q padd(Q a, Q b) { const Q h = highBits<W>(); return ((a & ~h) + (b & ~h)) ^ ((a ^ b) & h); }
template <int W> static Q psub(Q a, Q b) { const Q h = highBits<W>(); return ((a | h) - (b & ~h)) ^ ((a ^ ~b) & h); }

template <class T, int LO, int HI> static Q paddsat(Q a, Q b) {
    return each<T>(a, b, [](int x, int y) { int v = x + y; return v < LO ? LO : v > HI ? HI : v; });
}
template <class T, int LO, int HI> static Q psubsat(Q a, Q b) {
    return each<T>(a, b, [](int x, int y) { int v = x - y; return v < LO ? LO : v > HI ? HI : v; });
}
template <class T> static Q pcmpeq(Q a, Q b) { return each<T>(a, b, [](T x, T y) { return x == y ? T(-1) : T(0); }); }
template <class T> static Q pcmpgt(Q a, Q b) { return each<T>(a, b, [](T x, T y) { return x > y ? T(-1) : T(0); }); }

static Q pmullw(Q a, Q b) { return each<int16_t>(a, b, [](int x, int y) { return x * y; }); }
static Q pmulhw(Q a, Q b) { return each<int16_t>(a, b, [](int x, int y) { return (x * y) >> 16; }); }
static Q pmaddwd(Q a, Q b) {
    Q r = 0;
    for (int i = 0; i < 64; i += 32) {
        uint32_t v = uint32_t(int(int16_t(a >> i)) * int16_t(b >> i)) + uint32_t(int(int16_t(a >> (i + 16))) * int16_t(b >> (i + 16)));
        r |= Q(v) << i;
    }
    return r;
}

static Q pand(Q a, Q b) { return a & b; }
static Q pandn(Q a, Q b) { return ~a & b; }
static Q por(Q a, Q b) { return a | b; }
static Q pxor(Q a, Q b) { return a ^ b; }

// Interleave the low (or high) halves, a's part first.
template <int W> static Q punpckl(Q a, Q b) {
    const Q m = (Q(1) << W) - 1;
    Q r = 0;
    for (int i = 0; i < 32; i += W) r |= (((a >> i) & m) << (2 * i)) | (((b >> i) & m) << (2 * i + W));
    return r;
}
template <> Q punpckl<32>(Q a, Q b) { return (a & 0xFFFFFFFFu) | (b << 32); }
template <int W> static Q punpckh(Q a, Q b) { return punpckl<W>(a >> 32, b >> 32); }

static inline Q satW(int32_t v, int lo, int hi, Q mask) { return Q(v < lo ? lo : v > hi ? hi : v) & mask; }
template <int LO, int HI> static Q packw(Q a, Q b) {
    Q r = 0;
    for (int i = 0; i < 4; i++) {
        r |= satW(int16_t(a >> (16 * i)), LO, HI, 0xFF) << (8 * i);
        r |= satW(int16_t(b >> (16 * i)), LO, HI, 0xFF) << (8 * i + 32);
    }
    return r;
}
static Q packssdw(Q a, Q b) {
    return satW(int32_t(a), -32768, 32767, 0xFFFF) | satW(int32_t(a >> 32), -32768, 32767, 0xFFFF) << 16
         | satW(int32_t(b), -32768, 32767, 0xFFFF) << 32 | satW(int32_t(b >> 32), -32768, 32767, 0xFFFF) << 48;
}

// Shifts: the whole of the second operand is the count.
template <int W> static Q laneMask(unsigned n, bool left) {
    Q one = left ? (((Q(1) << W) - 1) << n) & ((Q(1) << W) - 1) : ((Q(1) << W) - 1) >> n;
    Q r = 0;
    for (int i = 0; i < 64; i += W) r |= one << i;
    return r;
}
template <int W> static Q psll(Q a, Q n) { return n >= W ? 0 : (a << n) & laneMask<W>(unsigned(n), true); }
template <int W> static Q psrl(Q a, Q n) { return n >= W ? 0 : (a >> n) & laneMask<W>(unsigned(n), false); }
static Q psllq(Q a, Q n) { return n > 63 ? 0 : a << n; }
static Q psrlq(Q a, Q n) { return n > 63 ? 0 : a >> n; }
static Q psraw(Q a, Q n) { int c = n > 15 ? 15 : int(n); return each<int16_t>(a, 0, [c](int x, int) { return x >> c; }); }
static Q psrad(Q a, Q n) { int c = n > 31 ? 31 : int(n); return each<int32_t>(a, 0, [c](int32_t x, int32_t) { return x >> c; }); }

#define N8 nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr
#define N16 N8, N8
const MmxFn mmxFn[256] = {
    N16, N16, N16, N16, N16, N16,
    // 60
    punpckl<8>, punpckl<16>, punpckl<32>, packw<-128, 127>, pcmpgt<int8_t>, pcmpgt<int16_t>, pcmpgt<int32_t>, packw<0, 255>,
    punpckh<8>, punpckh<16>, punpckh<32>, packssdw, nullptr, nullptr, nullptr, nullptr,
    // 70
    nullptr, nullptr, nullptr, nullptr, pcmpeq<int8_t>, pcmpeq<int16_t>, pcmpeq<int32_t>, nullptr, N8,
    N16, N16, N16, N16, N16,
    // D0
    nullptr, psrl<16>, psrl<32>, psrlq, nullptr, pmullw, nullptr, nullptr,
    psubsat<uint8_t, 0, 255>, psubsat<uint16_t, 0, 65535>, nullptr, pand,
    paddsat<uint8_t, 0, 255>, paddsat<uint16_t, 0, 65535>, nullptr, pandn,
    // E0
    nullptr, psraw, psrad, nullptr, nullptr, pmulhw, nullptr, nullptr,
    psubsat<int8_t, -128, 127>, psubsat<int16_t, -32768, 32767>, nullptr, por,
    paddsat<int8_t, -128, 127>, paddsat<int16_t, -32768, 32767>, nullptr, pxor,
    // F0
    nullptr, psll<16>, psll<32>, psllq, nullptr, pmaddwd, nullptr, nullptr,
    psub<8>, psub<16>, psub<32>, nullptr, padd<8>, padd<16>, padd<32>, nullptr,
};

MmxFn mmxShiftFn(uint8_t op, int reg) {
    if (op == 0x73) return reg == 2 ? psrlq : reg == 6 ? psllq : nullptr;
    if (op != 0x71 && op != 0x72) return nullptr;
    bool w = op == 0x71;
    return reg == 2 ? (w ? psrl<16> : psrl<32>) : reg == 4 ? (w ? psraw : psrad) : reg == 6 ? (w ? psll<16> : psll<32>) : nullptr;
}
