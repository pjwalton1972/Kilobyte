// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The few vector operations the Voodoo's span functions need: eight 16-bit
// lanes, four 32-bit lanes, four floats and two 64-bit values, on SSE2 (every
// x86-64), NEON (every ARM64) or plain loops. All three give identical results.
#pragma once
#include <cstdint>
#include <cstring>

#if !defined(VOODOO_NO_SIMD) && (defined(__SSE2__) || defined(_M_X64))
#define VOODOO_SSE2 1
#include <emmintrin.h>
#elif !defined(VOODOO_NO_SIMD) && defined(__aarch64__) && defined(__ARM_NEON)
#define VOODOO_NEON 1
#include <arm_neon.h>
#endif

namespace voodoo {

#if defined(VOODOO_SSE2)

typedef __m128i V8;     // 8 x int16
typedef __m128i V4;     // 4 x int32
typedef __m128 VF;      // 4 x float
struct VD { __m128d a, b; };    // 4 x double, only ever holding whole numbers below 2^53

inline V8 ld8(const void* p) { return _mm_loadu_si128(static_cast<const __m128i*>(p)); }
inline void st8(void* p, V8 v) { _mm_storeu_si128(static_cast<__m128i*>(p), v); }
inline V8 set8(int v) { return _mm_set1_epi16(short(v)); }
inline V8 add8(V8 a, V8 b) { return _mm_add_epi16(a, b); }
inline V8 sub8(V8 a, V8 b) { return _mm_sub_epi16(a, b); }
inline V8 addsu8(V8 a, V8 b) { return _mm_adds_epu16(a, b); }
inline V8 addss8(V8 a, V8 b) { return _mm_adds_epi16(a, b); }
inline V8 mullo8(V8 a, V8 b) { return _mm_mullo_epi16(a, b); }
// (d * f) >> 8 with the sign kept, for d in -256..255 and f in 0..511
inline V8 scale8(V8 d, V8 f) { return _mm_mulhi_epi16(_mm_slli_epi16(d, 7), _mm_slli_epi16(f, 1)); }
inline V8 min8(V8 a, V8 b) { return _mm_min_epi16(a, b); }
inline V8 max8(V8 a, V8 b) { return _mm_max_epi16(a, b); }
inline V8 and8(V8 a, V8 b) { return _mm_and_si128(a, b); }
inline V8 or8(V8 a, V8 b) { return _mm_or_si128(a, b); }
inline V8 xor8(V8 a, V8 b) { return _mm_xor_si128(a, b); }
template <int N> inline V8 shl8(V8 a) { return _mm_slli_epi16(a, N); }
template <int N> inline V8 shr8(V8 a) { return _mm_srli_epi16(a, N); }
inline V8 gt8(V8 a, V8 b) { return _mm_cmpgt_epi16(a, b); }
inline V8 eq8(V8 a, V8 b) { return _mm_cmpeq_epi16(a, b); }
inline V8 sel8(V8 m, V8 a, V8 b) { return _mm_or_si128(_mm_and_si128(m, a), _mm_andnot_si128(m, b)); }
inline int bits8(V8 m) { return _mm_movemask_epi8(_mm_packs_epi16(m, m)) & 0xFF; }     // one bit per lane of a mask

inline V4 set4(int32_t v) { return _mm_set1_epi32(v); }
// v, v + d, v + 2d, v + 3d
inline V4 ramp4(uint32_t v, uint32_t d) { return _mm_set_epi32(int32_t(v + 3 * d), int32_t(v + 2 * d), int32_t(v + d), int32_t(v)); }
inline V4 ld4(const void* p) { return _mm_loadu_si128(static_cast<const __m128i*>(p)); }
inline void st4(void* p, V4 v) { _mm_storeu_si128(static_cast<__m128i*>(p), v); }
inline V4 add4(V4 a, V4 b) { return _mm_add_epi32(a, b); }
inline V4 sub4(V4 a, V4 b) { return _mm_sub_epi32(a, b); }
inline V4 and4(V4 a, V4 b) { return _mm_and_si128(a, b); }
inline V4 andnot4(V4 a, V4 b) { return _mm_andnot_si128(a, b); }     // ~a & b
template <int N> inline V4 shl4(V4 a) { return _mm_slli_epi32(a, N); }
template <int N> inline V4 shr4(V4 a) { return _mm_srli_epi32(a, N); }
template <int N> inline V4 sar4(V4 a) { return _mm_srai_epi32(a, N); }
inline V8 pack4(V4 a, V4 b) { return _mm_packs_epi32(a, b); }
inline V4 mulsmall4(V4 a, V4 b) { return _mm_mullo_epi16(a, b); }    // operands and product below 65536
inline V4 mulhi4(V4 a, V4 b) { return _mm_mulhi_epu16(a, b); }       // (a * b) >> 16 for operands below 65536
inline VF toF(V4 a) { return _mm_cvtepi32_ps(a); }
inline V4 bitsF(VF a) { return _mm_castps_si128(a); }
inline VF setF(float f) { return _mm_set1_ps(f); }
inline VF divF(VF a, VF b) { return _mm_div_ps(a, b); }
inline VF mulF(VF a, VF b) { return _mm_mul_ps(a, b); }
inline V4 truncF(VF a) { return _mm_cvttps_epi32(_mm_min_ps(_mm_max_ps(a, _mm_set1_ps(-1073741824.0f)), _mm_set1_ps(1073741824.0f))); }
inline VF oneIfZeroF(VF a) { __m128 z = _mm_cmpeq_ps(a, _mm_setzero_ps()); return _mm_or_ps(_mm_and_ps(z, _mm_set1_ps(1.0f)), _mm_andnot_ps(z, a)); }
inline V4 negF(VF a) { return _mm_castps_si128(_mm_cmplt_ps(a, _mm_setzero_ps())); }

inline VD ramp(double s, double d) {
    VD v;
    v.a = _mm_set_pd(s + d, s);
    v.b = _mm_add_pd(v.a, _mm_set1_pd(d + d));
    return v;
}
inline void stepD(VD& v, double d4) { __m128d q = _mm_set1_pd(d4); v.a = _mm_add_pd(v.a, q); v.b = _mm_add_pd(v.b, q); }
inline VF floatD(const VD& v) { return _mm_movelh_ps(_mm_cvtpd_ps(v.a), _mm_cvtpd_ps(v.b)); }

// Eight texels, each four 16-bit lanes (B, G, R, A), into planes
inline void planes8(const uint64_t* t, int16_t* r, int16_t* g, int16_t* b, int16_t* a) {
    __m128i x0 = ld8(t), x1 = ld8(t + 2), x2 = ld8(t + 4), x3 = ld8(t + 6);
    __m128i u0 = _mm_unpacklo_epi16(x0, x1), u1 = _mm_unpackhi_epi16(x0, x1);
    __m128i u2 = _mm_unpacklo_epi16(x2, x3), u3 = _mm_unpackhi_epi16(x2, x3);
    __m128i v0 = _mm_unpacklo_epi16(u0, u1), v1 = _mm_unpackhi_epi16(u0, u1);
    __m128i w0 = _mm_unpacklo_epi16(u2, u3), w1 = _mm_unpackhi_epi16(u2, u3);
    st8(b, _mm_unpacklo_epi64(v0, w0)); st8(g, _mm_unpackhi_epi64(v0, w0));
    st8(r, _mm_unpacklo_epi64(v1, w1)); st8(a, _mm_unpackhi_epi64(v1, w1));
}

#elif defined(VOODOO_NEON)

typedef int16x8_t V8;
typedef int32x4_t V4;
typedef float32x4_t VF;
struct VD { float64x2_t a, b; };

inline V8 ld8(const void* p) { return vreinterpretq_s16_u8(vld1q_u8(static_cast<const uint8_t*>(p))); }
inline void st8(void* p, V8 v) { vst1q_u8(static_cast<uint8_t*>(p), vreinterpretq_u8_s16(v)); }
inline V8 set8(int v) { return vdupq_n_s16(int16_t(v)); }
inline V8 add8(V8 a, V8 b) { return vaddq_s16(a, b); }
inline V8 sub8(V8 a, V8 b) { return vsubq_s16(a, b); }
inline V8 addsu8(V8 a, V8 b) { return vreinterpretq_s16_u16(vqaddq_u16(vreinterpretq_u16_s16(a), vreinterpretq_u16_s16(b))); }
inline V8 addss8(V8 a, V8 b) { return vqaddq_s16(a, b); }
inline V8 mullo8(V8 a, V8 b) { return vmulq_s16(a, b); }
inline V8 scale8(V8 d, V8 f) { return vqdmulhq_s16(vshlq_n_s16(d, 7), f); }     // doubles, then takes the high half
inline V8 min8(V8 a, V8 b) { return vminq_s16(a, b); }
inline V8 max8(V8 a, V8 b) { return vmaxq_s16(a, b); }
inline V8 and8(V8 a, V8 b) { return vandq_s16(a, b); }
inline V8 or8(V8 a, V8 b) { return vorrq_s16(a, b); }
inline V8 xor8(V8 a, V8 b) { return veorq_s16(a, b); }
template <int N> inline V8 shl8(V8 a) { return vshlq_n_s16(a, N); }
template <int N> inline V8 shr8(V8 a) { return vreinterpretq_s16_u16(vshrq_n_u16(vreinterpretq_u16_s16(a), N)); }
inline V8 gt8(V8 a, V8 b) { return vreinterpretq_s16_u16(vcgtq_s16(a, b)); }
inline V8 eq8(V8 a, V8 b) { return vreinterpretq_s16_u16(vceqq_s16(a, b)); }
inline V8 sel8(V8 m, V8 a, V8 b) { return vbslq_s16(vreinterpretq_u16_s16(m), a, b); }
inline int bits8(V8 m) {
    static const uint16_t w[8] = { 1, 2, 4, 8, 16, 32, 64, 128 };
    return vaddvq_u16(vandq_u16(vreinterpretq_u16_s16(m), vld1q_u16(w)));
}

inline V4 set4(int32_t v) { return vdupq_n_s32(v); }
inline V4 ramp4(uint32_t v, uint32_t d) {
    static const uint32_t n[4] = { 0, 1, 2, 3 };
    return vreinterpretq_s32_u32(vmlaq_n_u32(vdupq_n_u32(v), vld1q_u32(n), d));
}
inline V4 ld4(const void* p) { return vreinterpretq_s32_u8(vld1q_u8(static_cast<const uint8_t*>(p))); }
inline void st4(void* p, V4 v) { vst1q_u8(static_cast<uint8_t*>(p), vreinterpretq_u8_s32(v)); }
inline V4 add4(V4 a, V4 b) { return vaddq_s32(a, b); }
inline V4 sub4(V4 a, V4 b) { return vsubq_s32(a, b); }
inline V4 and4(V4 a, V4 b) { return vandq_s32(a, b); }
inline V4 andnot4(V4 a, V4 b) { return vbicq_s32(b, a); }
template <int N> inline V4 shl4(V4 a) { return vshlq_n_s32(a, N); }
template <int N> inline V4 shr4(V4 a) { return vreinterpretq_s32_u32(vshrq_n_u32(vreinterpretq_u32_s32(a), N)); }
template <int N> inline V4 sar4(V4 a) { return vshrq_n_s32(a, N); }
inline V8 pack4(V4 a, V4 b) { return vcombine_s16(vqmovn_s32(a), vqmovn_s32(b)); }
inline V4 mulsmall4(V4 a, V4 b) { return vmulq_s32(a, b); }
inline V4 mulhi4(V4 a, V4 b) { return shr4<16>(vmulq_s32(a, b)); }
inline VF toF(V4 a) { return vcvtq_f32_s32(a); }
inline V4 bitsF(VF a) { return vreinterpretq_s32_f32(a); }
inline VF setF(float f) { return vdupq_n_f32(f); }
inline VF divF(VF a, VF b) { return vdivq_f32(a, b); }
inline VF mulF(VF a, VF b) { return vmulq_f32(a, b); }
inline V4 truncF(VF a) { return vcvtq_s32_f32(vminq_f32(vmaxq_f32(a, vdupq_n_f32(-1073741824.0f)), vdupq_n_f32(1073741824.0f))); }
inline VF oneIfZeroF(VF a) { return vbslq_f32(vceqq_f32(a, vdupq_n_f32(0.0f)), vdupq_n_f32(1.0f), a); }
inline V4 negF(VF a) { return vreinterpretq_s32_u32(vcltq_f32(a, vdupq_n_f32(0.0f))); }

inline VD ramp(double s, double d) {
    const double i[2] = { s, s + d };
    VD v;
    v.a = vld1q_f64(i);
    v.b = vaddq_f64(v.a, vdupq_n_f64(d + d));
    return v;
}
inline void stepD(VD& v, double d4) { float64x2_t q = vdupq_n_f64(d4); v.a = vaddq_f64(v.a, q); v.b = vaddq_f64(v.b, q); }
inline VF floatD(const VD& v) { return vcombine_f32(vcvt_f32_f64(v.a), vcvt_f32_f64(v.b)); }

inline void planes8(const uint64_t* t, int16_t* r, int16_t* g, int16_t* b, int16_t* a) {
    int16x8x4_t q = vld4q_s16(reinterpret_cast<const int16_t*>(t));
    vst1q_s16(b, q.val[0]); vst1q_s16(g, q.val[1]); vst1q_s16(r, q.val[2]); vst1q_s16(a, q.val[3]);
}

#else   // plain loops

struct V8 { int16_t v[8]; };
struct V4 { int32_t v[4]; };
struct VF { float v[4]; };
struct VD { double v[4]; };
#define VOODOO_L8(expr) V8 o; for (int i = 0; i < 8; i++) o.v[i] = int16_t(expr); return o
#define VOODOO_L4(expr) V4 o; for (int i = 0; i < 4; i++) o.v[i] = int32_t(expr); return o
#define VOODOO_LF(expr) VF o; for (int i = 0; i < 4; i++) o.v[i] = (expr); return o

inline V8 ld8(const void* p) { V8 o; memcpy(&o, p, 16); return o; }
inline void st8(void* p, const V8& v) { memcpy(p, &v, 16); }
inline V8 set8(int v) { VOODOO_L8(v); }
inline V8 add8(const V8& a, const V8& b) { VOODOO_L8(a.v[i] + b.v[i]); }
inline V8 sub8(const V8& a, const V8& b) { VOODOO_L8(a.v[i] - b.v[i]); }
inline V8 addsu8(const V8& a, const V8& b) { V8 o; for (int i = 0; i < 8; i++) { uint32_t s = uint32_t(uint16_t(a.v[i])) + uint16_t(b.v[i]); o.v[i] = int16_t(uint16_t(s > 0xFFFF ? 0xFFFF : s)); } return o; }
inline V8 addss8(const V8& a, const V8& b) { V8 o; for (int i = 0; i < 8; i++) { int s = a.v[i] + b.v[i]; o.v[i] = int16_t(s > 32767 ? 32767 : s < -32768 ? -32768 : s); } return o; }
inline V8 mullo8(const V8& a, const V8& b) { VOODOO_L8(uint16_t(uint32_t(uint16_t(a.v[i])) * uint16_t(b.v[i]))); }
inline V8 scale8(const V8& d, const V8& f) { VOODOO_L8((int32_t(d.v[i]) * f.v[i]) >> 8); }
inline V8 min8(const V8& a, const V8& b) { VOODOO_L8(a.v[i] < b.v[i] ? a.v[i] : b.v[i]); }
inline V8 max8(const V8& a, const V8& b) { VOODOO_L8(a.v[i] > b.v[i] ? a.v[i] : b.v[i]); }
inline V8 and8(const V8& a, const V8& b) { VOODOO_L8(a.v[i] & b.v[i]); }
inline V8 or8(const V8& a, const V8& b) { VOODOO_L8(a.v[i] | b.v[i]); }
inline V8 xor8(const V8& a, const V8& b) { VOODOO_L8(a.v[i] ^ b.v[i]); }
template <int N> inline V8 shl8(const V8& a) { VOODOO_L8(uint16_t(uint16_t(a.v[i]) << N)); }
template <int N> inline V8 shr8(const V8& a) { VOODOO_L8(uint16_t(a.v[i]) >> N); }
inline V8 gt8(const V8& a, const V8& b) { VOODOO_L8(a.v[i] > b.v[i] ? -1 : 0); }
inline V8 eq8(const V8& a, const V8& b) { VOODOO_L8(a.v[i] == b.v[i] ? -1 : 0); }
inline V8 sel8(const V8& m, const V8& a, const V8& b) { VOODOO_L8((m.v[i] & a.v[i]) | (~m.v[i] & b.v[i])); }
inline int bits8(const V8& m) { int r = 0; for (int i = 0; i < 8; i++) if (m.v[i] < 0) r |= 1 << i; return r; }

inline V4 set4(int32_t v) { VOODOO_L4(v); }
inline V4 ramp4(uint32_t v, uint32_t d) { VOODOO_L4(v + d * uint32_t(i)); }
inline V4 ld4(const void* p) { V4 o; memcpy(&o, p, 16); return o; }
inline void st4(void* p, const V4& v) { memcpy(p, &v, 16); }
inline V4 add4(const V4& a, const V4& b) { VOODOO_L4(uint32_t(a.v[i]) + uint32_t(b.v[i])); }
inline V4 sub4(const V4& a, const V4& b) { VOODOO_L4(uint32_t(a.v[i]) - uint32_t(b.v[i])); }
inline V4 and4(const V4& a, const V4& b) { VOODOO_L4(a.v[i] & b.v[i]); }
inline V4 andnot4(const V4& a, const V4& b) { VOODOO_L4(~a.v[i] & b.v[i]); }
template <int N> inline V4 shl4(const V4& a) { VOODOO_L4(uint32_t(a.v[i]) << N); }
template <int N> inline V4 shr4(const V4& a) { VOODOO_L4(uint32_t(a.v[i]) >> N); }
template <int N> inline V4 sar4(const V4& a) { VOODOO_L4(a.v[i] >> N); }
inline V8 pack4(const V4& a, const V4& b) {
    V8 o;
    for (int i = 0; i < 8; i++) { int32_t x = i < 4 ? a.v[i] : b.v[i - 4]; o.v[i] = int16_t(x > 32767 ? 32767 : x < -32768 ? -32768 : x); }
    return o;
}
inline V4 mulsmall4(const V4& a, const V4& b) { VOODOO_L4(a.v[i] * b.v[i]); }
inline V4 mulhi4(const V4& a, const V4& b) { VOODOO_L4((uint32_t(a.v[i]) * uint32_t(b.v[i])) >> 16); }
inline VF toF(const V4& a) { VOODOO_LF(float(a.v[i])); }
inline V4 bitsF(const VF& a) { V4 o; memcpy(&o, &a, 16); return o; }
inline VF setF(float f) { VOODOO_LF(f); }
inline VF divF(const VF& a, const VF& b) { VOODOO_LF(a.v[i] / b.v[i]); }
inline VF mulF(const VF& a, const VF& b) { VOODOO_LF(a.v[i] * b.v[i]); }
inline V4 truncF(const VF& a) { VOODOO_L4(a.v[i] < -1073741824.0f ? -1073741824.0f : a.v[i] > 1073741824.0f ? 1073741824.0f : a.v[i]); }
inline VF oneIfZeroF(const VF& a) { VOODOO_LF(a.v[i] == 0.0f ? 1.0f : a.v[i]); }
inline V4 negF(const VF& a) { VOODOO_L4(a.v[i] < 0.0f ? -1 : 0); }

inline VD ramp(double s, double d) { VD o; for (int i = 0; i < 4; i++) o.v[i] = s + i * d; return o; }
inline void stepD(VD& v, double d4) { for (double& x : v.v) x += d4; }
inline VF floatD(const VD& v) { VOODOO_LF(float(v.v[i])); }

inline void planes8(const uint64_t* t, int16_t* r, int16_t* g, int16_t* b, int16_t* a) {
    for (int i = 0; i < 8; i++) {
        b[i] = int16_t(t[i] & 0xFFFF); g[i] = int16_t((t[i] >> 16) & 0xFFFF);
        r[i] = int16_t((t[i] >> 32) & 0xFFFF); a[i] = int16_t((t[i] >> 48) & 0xFFFF);
    }
}
#undef VOODOO_L8
#undef VOODOO_L4
#undef VOODOO_LF
#endif

} // namespace voodoo
