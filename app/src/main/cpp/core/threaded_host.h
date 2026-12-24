// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A "host" for the translators on systems that don't let an app make machine
// code (iPhone, iPad): the same operations as x86jit_x64.h and x86jit_a64.h,
// but what comes out is data, a list of small functions compiled into the app
// with their operands, each going straight on to the next. Nothing here knows
// what kind of processor is being emulated.
//
// Registers live in Regs, which the functions' first argument points at; state
// is reached by offsets from the object given to setBase().
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

struct ThreadedRegs {
    uint32_t r[16];                      // 0-7 the guest's, 8-11 T0-T3, 12 CCD, 13 CCS
    double x[4];
    uint64_t adj;                        // what probe() found: host address less guest address
    const uint64_t* back;                // where call() returns to
    uint32_t why;                        // the value run() returns
};

// Each function must hand over to the next with a jump, or the stack would
// grow; compilers without a promise of that return to a loop instead.
#if defined(__clang__) && defined(__has_cpp_attribute)
#if __has_cpp_attribute(clang::musttail) && !defined(KILOBYTE_NO_TAILCALL)
#define TH_TAIL 1
#endif
#endif

class AsmHost {
public:
    typedef int Reg;
    typedef uint64_t W;
    typedef const W* (*Fn)(ThreadedRegs*, const W*);
    static constexpr Reg T0 = 8, T1 = 9, T2 = 10, T3 = 11, CCD = 12, CCS = 13, BASE = 15;
    static Reg guest(int i) { return i; }
    enum Cond { EQ = 0, NE, ULT, UGE, ULE, UGT, SLT, SGE, SLE, SGT };
    static Cond invert(Cond c) { return Cond(c ^ 1); }

    uint8_t* p = nullptr;
    struct Label { uint8_t* at = nullptr; std::vector<uint8_t*> refs; };
    int32_t bias = 0;                    // offsets are given from the object, used from the registers
    void setBase(const void* object, const ThreadedRegs* regs) { bias = int32_t(reinterpret_cast<const char*>(object) - reinterpret_cast<const char*>(regs)); }

    // ------------------------------------------------ the functions
#ifdef TH_TAIL
#define TH_GO(q) do { const W* q_ = (q); [[clang::musttail]] return reinterpret_cast<Fn>(uintptr_t(*q_))(v, q_); } while (0)
#else
#define TH_GO(q) return (q)
#endif
#define TH_FN(name) static const W* name(ThreadedRegs* v, const W* p)
#define TH_NEXT(n) TH_GO(p + (n))
    // Operands: up to three register numbers in the first word's low bytes, a 32-bit number in its top half.
#define A_ v->r[p[1] & 15]
#define B_ v->r[(p[1] >> 8) & 15]
#define C_ v->r[(p[1] >> 16) & 15]
#define N_ uint32_t(p[1] >> 32)
#define M32_ (*reinterpret_cast<uint32_t*>(reinterpret_cast<char*>(v) + int32_t(N_)))
#define AT_(T, o) (*reinterpret_cast<T*>(reinterpret_cast<char*>(v) + int32_t(o)))
#define TO_(k) reinterpret_cast<const W*>(uintptr_t(p[k]))

    static bool test(int c, uint32_t a, uint32_t b) {
        switch (c) {
        case EQ: return a == b; case NE: return a != b; case ULT: return a < b; case UGE: return a >= b; case ULE: return a <= b; case UGT: return a > b;
        case SLT: return int32_t(a) < int32_t(b); case SGE: return int32_t(a) >= int32_t(b); case SLE: return int32_t(a) <= int32_t(b); default: return int32_t(a) > int32_t(b);
        }
    }
    template <int D, int S> TH_FN(fMovRR) { v->r[D] = v->r[S]; TH_NEXT(1); }
    template <int D> TH_FN(fMovI) { v->r[D] = uint32_t(p[1]); TH_NEXT(2); }
#define TH_BIN(name, expr) TH_FN(name) { const uint32_t b = B_, c = C_; A_ = uint32_t(expr); TH_NEXT(2); }
#define TH_BINI(name, expr) TH_FN(name) { const uint32_t b = B_, n = N_; A_ = uint32_t(expr); TH_NEXT(2); }
    TH_BIN(fAdd, b + c) TH_BIN(fSub, b - c) TH_BIN(fAnd, b & c) TH_BIN(fOr, b | c) TH_BIN(fXor, b ^ c) TH_BIN(fMul, b * c)
    TH_BIN(fShlV, b << (c & 31)) TH_BIN(fShrV, b >> (c & 31)) TH_BIN(fSarV, int32_t(b) >> (c & 31)) TH_BIN(fRorV, (b >> (c & 31)) | (b << ((32 - (c & 31)) & 31)))
    TH_BINI(fAddI, b + n) TH_BINI(fAndI, b & n) TH_BINI(fOrI, b | n) TH_BINI(fXorI, b ^ n)
    TH_BINI(fShlI, b << n) TH_BINI(fShrI, b >> n) TH_BINI(fSarI, int32_t(b) >> n) TH_BINI(fRorI, (b >> n) | (b << (32 - n)))
    TH_BINI(fUbfx8, ((b >> 8) & 0xFF) + 0 * n) TH_BINI(fSxtb, int32_t(int8_t(b)) + int32_t(0 * n)) TH_BINI(fSxth, int32_t(int16_t(b)) + int32_t(0 * n))
    TH_BINI(fNeg, 0u - b + 0 * n) TH_BINI(fNot, ~b + 0 * n)
    // d = d op s, with both registers known when this was compiled
    enum { O_ADD, O_SUB, O_AND, O_OR, O_XOR };
    template <int O> static uint32_t alu(uint32_t a, uint32_t b) { return O == O_ADD ? a + b : O == O_SUB ? a - b : O == O_AND ? a & b : O == O_OR ? a | b : a ^ b; }
    template <int O, int D, int S> TH_FN(fOp2) { v->r[D] = alu<O>(v->r[D], v->r[S]); TH_NEXT(1); }
    template <int O, int D> TH_FN(fOp2I) { v->r[D] = alu<O>(v->r[D], uint32_t(p[1])); TH_NEXT(2); }

    TH_FN(fIns8) { uint32_t& d = A_; d = (d & 0xFFFFFF00u) | (B_ & 0xFF); TH_NEXT(2); }
    TH_FN(fIns8h) { uint32_t& d = A_; d = (d & 0xFFFF00FFu) | ((B_ & 0xFF) << 8); TH_NEXT(2); }
    TH_FN(fIns16) { uint32_t& d = A_; d = (d & 0xFFFF0000u) | (B_ & 0xFFFF); TH_NEXT(2); }
    TH_FN(fMulU) { const uint64_t x = uint64_t(v->r[T0]) * A_; v->r[T0] = uint32_t(x); v->r[T2] = uint32_t(x >> 32); TH_NEXT(2); }
    TH_FN(fMulS) { const int64_t x = int64_t(int32_t(v->r[T0])) * int32_t(A_); v->r[T0] = uint32_t(x); v->r[T2] = uint32_t(uint64_t(x) >> 32); TH_NEXT(2); }
    TH_FN(fBswap) { uint32_t& d = A_; d = __builtin_bswap32(d); TH_NEXT(2); }
    TH_FN(fCtz) { A_ = uint32_t(__builtin_ctz(B_)); TH_NEXT(2); }
    TH_FN(fBsr) { A_ = 31u - uint32_t(__builtin_clz(B_)); TH_NEXT(2); }
    template <int S> TH_FN(fLea) { A_ = B_ + (C_ << S) + N_; TH_NEXT(2); }
    template <int S> TH_FN(fLeaX) { A_ = (C_ << S) + N_; TH_NEXT(2); }

    TH_FN(fLd32) { A_ = M32_; TH_NEXT(2); }
    TH_FN(fSt32) { M32_ = A_; TH_NEXT(2); }
    TH_FN(fStI32) { AT_(uint32_t, p[1]) = uint32_t(p[1] >> 32); TH_NEXT(2); }
    TH_FN(fAddM) { A_ += M32_; TH_NEXT(2); }
    TH_FN(fOrM) { AT_(uint32_t, p[1]) |= uint32_t(p[1] >> 32); TH_NEXT(2); }
    TH_FN(fAndM) { AT_(uint32_t, p[1]) &= uint32_t(p[1] >> 32); TH_NEXT(2); }
    TH_FN(fLdAbs) { uint32_t x; memcpy(&x, TO_(2), 4); A_ = x; TH_NEXT(3); }
    TH_FN(fStB) { AT_(uint8_t, p[1]) = uint8_t(p[1] >> 32); TH_NEXT(2); }
    TH_FN(fCharge) { int32_t& c = AT_(int32_t, p[1]); c -= int32_t(p[1] >> 32); if (c < 0) TH_GO(TO_(2)); TH_NEXT(3); }

    template <int C> TH_FN(fCbr) { if (test(C, A_, B_)) TH_GO(TO_(2)); TH_NEXT(3); }
    template <int C> TH_FN(fCbrI) { if (test(C, A_, N_)) TH_GO(TO_(2)); TH_NEXT(3); }
    template <int C> TH_FN(fCset) { A_ = test(C, B_, C_) ? 1 : 0; TH_NEXT(2); }
    template <int C> TH_FN(fCsetI) { A_ = test(C, B_, N_) ? 1 : 0; TH_NEXT(2); }
    template <int C> TH_FN(fCbrM) { if (test(C, AT_(uint32_t, p[1]), uint32_t(p[1] >> 32))) TH_GO(TO_(2)); TH_NEXT(3); }
    template <int C> TH_FN(fCbrB) { if (test(C, AT_(uint8_t, p[1]), uint32_t(p[1] >> 32))) TH_GO(TO_(2)); TH_NEXT(3); }
    TH_FN(fTbr) { if (A_ & N_) TH_GO(TO_(2)); TH_NEXT(3); }
    TH_FN(fTbz) { if (!(A_ & N_)) TH_GO(TO_(2)); TH_NEXT(3); }
    TH_FN(fTbrB) { if (AT_(uint8_t, p[1]) & uint8_t(p[1] >> 32)) TH_GO(TO_(2)); TH_NEXT(3); }
    TH_FN(fTbzB) { if (!(AT_(uint8_t, p[1]) & uint8_t(p[1] >> 32))) TH_GO(TO_(2)); TH_NEXT(3); }
    TH_FN(fAdjZ) { if (!v->adj) TH_GO(TO_(1)); TH_NEXT(2); }
    TH_FN(fJmp) { TH_GO(TO_(1)); }
    TH_FN(fCall) { v->back = p + 2; TH_GO(TO_(1)); }
    TH_FN(fRet) { (void)p; TH_GO(v->back); }
    TH_FN(fLeave) { (void)p; v->why = v->r[T0]; return nullptr; }

    // The page table: entries of { tagR, tagW, adj }. p[1]: its offset, tag field, size and index bits; p[2]: where to go on a miss.
    struct Page { uint32_t tag[2]; uint64_t adj; };
    static const Page& page(ThreadedRegs* v, uint64_t k, uint32_t at) { return reinterpret_cast<const Page*>(reinterpret_cast<const char*>(v) + int32_t(k))[(at >> 12) & uint32_t(k >> 48)]; }
    template <int S, int WR> static bool lookup(ThreadedRegs* v, uint64_t k) {
        const uint32_t at = v->r[T0]; const Page& e = page(v, k, at);
        if (((at + uint32_t(S - 1)) & 0xFFFFF000u) != e.tag[WR]) return false;
        v->adj = e.adj; return true;
    }
    template <int S, int WR> TH_FN(fProbe) { if (!lookup<S, WR>(v, p[1])) TH_GO(TO_(2)); TH_NEXT(3); }
    template <int S> static uint32_t rd(uint64_t a) { if (S == 1) return *reinterpret_cast<uint8_t*>(uintptr_t(a)); if (S == 2) { uint16_t x; memcpy(&x, reinterpret_cast<void*>(uintptr_t(a)), 2); return x; } uint32_t x; memcpy(&x, reinterpret_cast<void*>(uintptr_t(a)), 4); return x; }
    template <int S> static void wr(uint64_t a, uint32_t x) { memcpy(reinterpret_cast<void*>(uintptr_t(a)), &x, S); }
    template <int S> TH_FN(fHLoad) { A_ = rd<S>(v->adj + v->r[T0]); TH_NEXT(2); }
    template <int S> TH_FN(fHStore) { wr<S>(v->adj + v->r[T0], A_); TH_NEXT(2); }
    TH_FN(fFHLoad8) { memcpy(&v->x[p[1]], reinterpret_cast<void*>(uintptr_t(v->adj + v->r[T0])), 8); TH_NEXT(2); }
    TH_FN(fFHStore8) { memcpy(reinterpret_cast<void*>(uintptr_t(v->adj + v->r[T0])), &v->x[p[1]], 8); TH_NEXT(2); }
    // An address, the probe and the access in one: p[3] = registers and displacement.
    // KIND: 0 T0 is ready, 1 base, 2 base + index << scale, 3 index << scale, 4 the number alone.
    template <int KIND> static uint32_t address(ThreadedRegs* v, uint64_t k) {
        const uint32_t n = uint32_t(k >> 32);
        if (KIND == 4) return n;
        if (KIND == 1) return v->r[(k >> 8) & 15] + n;
        if (KIND == 2) return v->r[(k >> 8) & 15] + (v->r[(k >> 16) & 15] << ((k >> 24) & 3)) + n;
        return (v->r[(k >> 16) & 15] << ((k >> 24) & 3)) + n;
    }
    template <int S, int KIND> TH_FN(fLoad) {
        uint32_t at = v->r[T0];
        if (KIND) { at = address<KIND>(v, p[3]); v->r[T0] = at; }
        const Page& e = page(v, p[1], at);
        if (((at + uint32_t(S - 1)) & 0xFFFFF000u) != e.tag[0]) TH_GO(TO_(2));
        v->r[p[3] & 15] = rd<S>(e.adj + at);
        TH_NEXT(4);
    }
    template <int S, int KIND> TH_FN(fStore) {
        uint32_t at = v->r[T0];
        if (KIND) { at = address<KIND>(v, p[3]); v->r[T0] = at; }
        const Page& e = page(v, p[1], at);
        if (((at + uint32_t(S - 1)) & 0xFFFFF000u) != e.tag[1]) TH_GO(TO_(2));
        wr<S>(e.adj + at, v->r[p[3] & 15]);
        TH_NEXT(4);
    }

    // ---- several steps in one
    // A branch, and where to go when it isn't taken
    template <int C> TH_FN(fCbr2) { if (test(C, A_, B_)) TH_GO(TO_(2)); TH_GO(TO_(3)); }
    template <int C> TH_FN(fCbrI2) { if (test(C, A_, N_)) TH_GO(TO_(2)); TH_GO(TO_(3)); }
    // d = a op b with the lazy flags: CCS = b, CCD = d, and which operation. p[1]: d, a, b, number; p[2]: where the kind goes, and it
    template <int O, bool IMM> TH_FN(fAluF) {
        const uint32_t a = B_, b = IMM ? N_ : C_, d = alu<O>(a, b);
        if (O == O_ADD || O == O_SUB) v->r[CCS] = b;
        A_ = d; v->r[CCD] = d;
        AT_(uint32_t, p[2]) = uint32_t(p[2] >> 32);
        TH_NEXT(3);
    }
    // ...of which only the flags are wanted
    template <int O, bool IMM> TH_FN(fFlags) {
        const uint32_t a = B_, b = IMM ? N_ : C_;
        if (O == O_ADD || O == O_SUB) v->r[CCS] = b;
        v->r[CCD] = alu<O>(a, b);
        AT_(uint32_t, p[2]) = uint32_t(p[2] >> 32);
        TH_NEXT(3);
    }
    // T0 is over the limit at p[1]: to p[2]; otherwise the base at p[1]'s top half is added
    TH_FN(fSegment) { if (v->r[T0] > AT_(uint32_t, p[1])) TH_GO(TO_(2)); v->r[T0] += AT_(uint32_t, p[1] >> 32); TH_NEXT(3); }
    // 32-bit push and pop on a flat stack whose pointer is register 4. p[1], p[2]: as fProbe's; p[3]: the register, and a number
    template <bool IMM> TH_FN(fPush) {
        const uint32_t at = v->r[4] - 4, x = IMM ? uint32_t(p[3] >> 32) : v->r[p[3] & 15]; const Page& e = page(v, p[1], at);
        v->r[T0] = at;
        if (((at + 3) & 0xFFFFF000u) != e.tag[1]) { v->r[T3] = x; TH_GO(TO_(2)); }
        wr<4>(e.adj + at, x); v->r[4] = at;
        TH_NEXT(4);
    }
    TH_FN(fPop) {
        const uint32_t at = v->r[4]; const Page& e = page(v, p[1], at);
        v->r[T0] = at;
        if (((at + 3) & 0xFFFFF000u) != e.tag[0]) TH_GO(TO_(2));
        const uint32_t x = rd<4>(e.adj + at);
        v->r[4] = at + uint32_t(p[3] >> 32); v->r[p[3] & 15] = x;
        TH_NEXT(4);
    }
    // The slow way to memory: p[1] = the object and size, p[2] = function, p[3] = where to give up, p[4] = where to go on, p[5] = register
    TH_FN(fSlowLoad) {
        typedef uint64_t (*H)(void*, uint32_t, uint32_t);
        const uint64_t x = reinterpret_cast<H>(uintptr_t(p[2]))(reinterpret_cast<char*>(v) + int32_t(p[1]), v->r[T0], uint32_t(p[1] >> 32));
        if (x >> 32) TH_GO(TO_(3));
        v->r[p[5]] = uint32_t(x); TH_GO(TO_(4));
    }
    TH_FN(fSlowStore) {
        typedef uint64_t (*H)(void*, uint32_t, uint32_t, uint32_t);
        if (reinterpret_cast<H>(uintptr_t(p[2]))(reinterpret_cast<char*>(v) + int32_t(p[1]), v->r[T0], v->r[p[5]], uint32_t(p[1] >> 32))) TH_GO(TO_(3));
        TH_GO(TO_(4));
    }

    // Floating point
#define X_(k) v->x[(p[1] >> (8 * (k))) & 3]
#define XM_ AT_(double, p[1] >> 32)
    TH_FN(fFMov) { X_(0) = X_(1); TH_NEXT(2); }
    template <int O> TH_FN(fFAr) { const double a = X_(1), b = X_(2); X_(0) = O == 0 ? a + b : O == 1 ? a * b : O == 2 ? a - b : a / b; TH_NEXT(2); }
    TH_FN(fFSqrt) { X_(0) = std::sqrt(X_(1)); TH_NEXT(2); }
    TH_FN(fFDS) { const float f = float(X_(1)); memcpy(&X_(0), &f, 4); TH_NEXT(2); }
    TH_FN(fFSD) { float f; memcpy(&f, &X_(1), 4); X_(0) = double(f); TH_NEXT(2); }
    TH_FN(fFFromInt) { X_(0) = double(int32_t(v->r[(p[1] >> 8) & 15])); TH_NEXT(2); }
    TH_FN(fFGetS) { memcpy(&A_, &v->x[(p[1] >> 8) & 3], 4); TH_NEXT(2); }
    TH_FN(fFPutS) { memcpy(&X_(0), &v->r[(p[1] >> 8) & 15], 4); TH_NEXT(2); }
    TH_FN(fFNormal) { uint64_t u; memcpy(&u, &X_(0), 8); if (((u >> 52) & 0x7FF) - 1 >= 0x7FE) TH_GO(TO_(2)); TH_NEXT(3); }
    TH_FN(fFZero) { if (X_(0) == 0) TH_GO(TO_(2)); TH_NEXT(3); }
    template <int TR> TH_FN(fFToI) {
        const double d = v->x[(p[1] >> 8) & 3], r = TR ? std::trunc(d) : std::nearbyint(d);
        if (!(r > -2147483648.0 && r < 2147483648.0)) TH_GO(TO_(2));
        A_ = uint32_t(int32_t(r)); TH_NEXT(3);
    }
    TH_FN(fFCmp) {                       // p[1]: x, y, then the registers for less and equal
        const double a = X_(0), b = X_(1);
        if (!(a == a && b == b)) TH_GO(TO_(2));
        v->r[(p[1] >> 16) & 15] = a < b; v->r[(p[1] >> 24) & 15] = a == b; TH_NEXT(3);
    }
    static bool ordinary(double d) { uint64_t u; memcpy(&u, &d, 8); return ((u >> 52) & 0x7FF) - 1 < 0x7FE; }
    static bool ordinaryF(float f) { uint32_t u; memcpy(&u, &f, 4); return ((u >> 23) & 0xFF) - 1 < 0xFE; }
    // p[1]: where the operands are, a and b; p[2]: where the result goes, and in the top half 1 to round to single;
    // p[3]: where to go, with a, b and the result in x0, x1 and x2, if it isn't an ordinary number
    template <int O> TH_FN(fFArM) {
        const double a = AT_(double, p[1]), b = AT_(double, p[1] >> 32);
        double d = O == 0 ? a + b : O == 1 ? a * b : O == 2 ? a - b : O == 3 ? a / b : O == 4 ? b - a : b / a;
        bool ok;
        if (p[2] >> 32) { const float f = float(d); ok = ordinaryF(f); if (ok) d = double(f); } else ok = ordinary(d);
        if (!ok) { v->x[0] = a; v->x[1] = b; v->x[2] = d; TH_GO(TO_(3)); }
        AT_(double, p[2]) = d; TH_NEXT(4);
    }
    // Loads: a number that isn't ordinary or zero goes to p[4]. p[3]: address as fLoad's, with the place for the double instead of
    // a register in p[5].
    template <int S, int KIND> TH_FN(fFLoadN) {
        uint32_t at = v->r[T0];
        if (KIND) { at = address<KIND>(v, p[3]); v->r[T0] = at; }
        const Page& e = page(v, p[1], at);
        if (((at + uint32_t(S - 1)) & 0xFFFFF000u) != e.tag[0]) TH_GO(TO_(2));
        const void* h = reinterpret_cast<const void*>(uintptr_t(e.adj + at));
        double d;
        if (S == 8) { memcpy(&d, h, 8); if (!ordinary(d) && d != 0) TH_GO(TO_(4)); }
        else { float f; memcpy(&f, h, 4); if (!ordinaryF(f) && f != 0) TH_GO(TO_(4)); d = double(f); }
        AT_(double, p[5]) = d; TH_NEXT(6);
    }
    // The double at p[5] to memory; p[4] when a single can't hold it as an ordinary number.
    template <int S, int KIND> TH_FN(fFStoreN) {
        const double d = AT_(double, p[5]);
        uint32_t at = v->r[T0];
        if (KIND) { at = address<KIND>(v, p[3]); v->r[T0] = at; }
        const float f = S == 4 ? float(d) : 0;
        if (S == 4) { if (!ordinaryF(f) && d != 0) TH_GO(TO_(4)); memcpy(&v->r[T3], &f, 4); }
        const Page& e = page(v, p[1], at);
        if (((at + uint32_t(S - 1)) & 0xFFFFF000u) != e.tag[1]) TH_GO(TO_(2));
        void* h = reinterpret_cast<void*>(uintptr_t(e.adj + at));
        if (S == 8) memcpy(h, &d, 8); else memcpy(h, &f, 4);
        TH_NEXT(6);
    }
    // Eight bytes as they are, between memory and p[4]
    template <int WR, int KIND> TH_FN(fRaw8) {
        uint32_t at = v->r[T0];
        if (KIND) { at = address<KIND>(v, p[3]); v->r[T0] = at; }
        const Page& e = page(v, p[1], at);
        if (((at + 7) & 0xFFFFF000u) != e.tag[WR]) TH_GO(TO_(2));
        void* h = reinterpret_cast<void*>(uintptr_t(e.adj + at));
        if (WR) memcpy(h, &AT_(uint64_t, p[4]), 8); else memcpy(&AT_(uint64_t, p[4]), h, 8);
        TH_NEXT(5);
    }
    TH_FN(fCopy8) { const double d = AT_(double, p[1]); AT_(double, p[1] >> 32) = d; TH_NEXT(2); }
    // A function of two 64-bit values in the object: p[1] = the first and result, the second; p[2]
    TH_FN(fWideM) { uint64_t& d = AT_(uint64_t, p[1]); d = reinterpret_cast<uint64_t (*)(uint64_t, uint64_t)>(uintptr_t(p[2]))(d, AT_(uint64_t, p[1] >> 32)); TH_NEXT(3); }
    TH_FN(fFLd) { X_(0) = XM_; TH_NEXT(2); }
    TH_FN(fFSt) { XM_ = X_(0); TH_NEXT(2); }
    TH_FN(fWide) {                       // a function of two 64-bit values (MMX): p[2]
        uint64_t a, b; memcpy(&a, &X_(1), 8); memcpy(&b, &X_(2), 8);
        a = reinterpret_cast<uint64_t (*)(uint64_t, uint64_t)>(uintptr_t(p[2]))(a, b); memcpy(&X_(0), &a, 8); TH_NEXT(3);
    }
    TH_FN(fWideI) { uint64_t a; memcpy(&a, &X_(0), 8); a = reinterpret_cast<uint64_t (*)(uint64_t, uint64_t)>(uintptr_t(p[2]))(a, p[1] >> 32); memcpy(&X_(0), &a, 8); TH_NEXT(3); }

    // Calls out: fn(object, T0, T1, T2). R: what to do with the answer: 0 T1 = low half,
    // T2 = high half; 1 T2 = low half; 2 the host adjustment; 3 T0; 4 nothing.
    template <int R> TH_FN(fHelper) {
        typedef uint64_t (*H)(void*, uint32_t, uint32_t, uint32_t);
        const uint64_t x = reinterpret_cast<H>(uintptr_t(p[2]))(reinterpret_cast<char*>(v) + int32_t(p[1]), v->r[T0], v->r[T1], v->r[T2]);
        if (R == 0) { v->r[T1] = uint32_t(x); v->r[T2] = uint32_t(x >> 32); } else if (R == 1) v->r[T2] = uint32_t(x); else if (R == 2) v->adj = x; else if (R == 3) v->r[T0] = uint32_t(x);
        TH_NEXT(3);
    }
    // The registers out to the object, and back: p[1] = offset of the first eight, p[2] = of CCD and CCS.
    TH_FN(fSpill) { memcpy(&AT_(uint32_t, p[1]), v->r, 32); AT_(uint32_t, p[2]) = v->r[CCD]; AT_(uint32_t, p[2] >> 32) = v->r[CCS]; TH_NEXT(3); }
    TH_FN(fReload) { memcpy(v->r, &AT_(uint32_t, p[1]), 32); v->r[CCD] = AT_(uint32_t, p[2]); v->r[CCS] = AT_(uint32_t, p[2] >> 32); TH_NEXT(3); }

    static uint32_t run(ThreadedRegs* v, const uint8_t* code) {
        const W* p = reinterpret_cast<const W*>(code);
        while (p) p = reinterpret_cast<Fn>(uintptr_t(*p))(v, p);
        return v->why;
    }

    // ------------------------------------------------ putting it together
    void q(uint64_t x) { memcpy(p, &x, 8); p += 8; }
    void fn(Fn f) { q(uint64_t(uintptr_t(f))); }
    static uint64_t ops(int a, int b = 0, int c = 0, uint32_t n = 0) { return uint64_t(uint32_t(a)) | (uint64_t(uint32_t(b)) << 8) | (uint64_t(uint32_t(c)) << 16) | (uint64_t(n) << 32); }
    uint32_t rel(int32_t off) const { return uint32_t(off + bias); }
    uint64_t st(int32_t off, uint32_t n) const { return uint64_t(rel(off)) | (uint64_t(n) << 32); }
    void bind(Label& l) { l.at = p; for (uint8_t* r : l.refs) patchJump(r, p); l.refs.clear(); seen = nullptr; last.end = nullptr; }
    void ref(Label& l) { if (!l.at) l.refs.push_back(p); q(uint64_t(uintptr_t(l.at))); }
    static void patchJump(uint8_t* site, const uint8_t* to) { const uint64_t x = uint64_t(uintptr_t(to)); memcpy(site, &x, 8); }
    static void flushCache(uint8_t*, uint8_t*) {}
    void jmp(Label& l) { fn(fJmp); ref(l); }
    void jmpAbs(const uint8_t* to) { fn(fJmp); q(uint64_t(uintptr_t(to))); }
    uint8_t* jmpPatchable(const uint8_t* to) { fn(fJmp); q(uint64_t(uintptr_t(to))); return p - 8; }
    void callAbs(const uint8_t* to) { fn(fCall); q(uint64_t(uintptr_t(to))); }
    void ret() { fn(fRet); }
    void leave() { fn(fLeave); }

    // Tables of the functions made for particular registers
    template <int D> static Fn movRow(int s) {
        static const Fn T[14] = { fMovRR<D, 0>, fMovRR<D, 1>, fMovRR<D, 2>, fMovRR<D, 3>, fMovRR<D, 4>, fMovRR<D, 5>, fMovRR<D, 6>, fMovRR<D, 7>, fMovRR<D, 8>, fMovRR<D, 9>, fMovRR<D, 10>, fMovRR<D, 11>, fMovRR<D, 12>, fMovRR<D, 13> };
        return T[s];
    }
    template <int O, int D> static Fn op2Row(int s) {
        static const Fn T[14] = { fOp2<O, D, 0>, fOp2<O, D, 1>, fOp2<O, D, 2>, fOp2<O, D, 3>, fOp2<O, D, 4>, fOp2<O, D, 5>, fOp2<O, D, 6>, fOp2<O, D, 7>, fOp2<O, D, 8>, fOp2<O, D, 9>, fOp2<O, D, 10>, fOp2<O, D, 11>, fOp2<O, D, 12>, fOp2<O, D, 13> };
        return T[s];
    }
#define TH_ROWS(F) { F(0), F(1), F(2), F(3), F(4), F(5), F(6), F(7), F(8), F(9), F(10), F(11), F(12), F(13) }
    template <int O> static Fn op2(int d, int s) {
        typedef Fn (*Row)(int);
#define TH_R(D) op2Row<O, D>
        static const Row T[14] = TH_ROWS(TH_R);
#undef TH_R
        return T[d](s);
    }
    template <int O> static Fn op2i(int d) {
#define TH_R(D) fOp2I<O, D>
        static const Fn T[14] = TH_ROWS(TH_R);
#undef TH_R
        return T[d];
    }

    void mov(Reg d, Reg s) {
        if (d == s) return;
        typedef Fn (*Row)(int);
#define TH_R(D) movRow<D>
        static const Row T[14] = TH_ROWS(TH_R);
#undef TH_R
        fn(T[d](s));
    }
    void movi(Reg d, uint32_t n) {
#define TH_R(D) fMovI<D>
        static const Fn T[14] = TH_ROWS(TH_R);
#undef TH_R
        fn(T[d]); q(n);
    }
    void three(Fn f, Reg d, Reg a, Reg b, uint32_t n = 0) { fn(f); q(ops(d, a, b, n)); }
    template <int O> void bin(Fn f, bool comm, Reg d, Reg a, Reg b) {
        if (d == a) fn(op2<O>(d, b)); else if (comm && d == b) fn(op2<O>(d, a)); else three(f, d, a, b);
    }
    void add(Reg d, Reg a, Reg b) { bin<O_ADD>(fAdd, true, d, a, b); }
    void sub(Reg d, Reg a, Reg b) { bin<O_SUB>(fSub, false, d, a, b); }
    void and_(Reg d, Reg a, Reg b) { bin<O_AND>(fAnd, true, d, a, b); }
    void or_(Reg d, Reg a, Reg b) { bin<O_OR>(fOr, true, d, a, b); }
    void xor_(Reg d, Reg a, Reg b) { bin<O_XOR>(fXor, true, d, a, b); }
    template <int O> void bini(Fn f, Reg d, Reg a, uint32_t n) { if (d == a) { fn(op2i<O>(d)); q(n); } else three(f, d, a, 0, n); }
    void addi(Reg d, Reg a, uint32_t n) { if (!n) mov(d, a); else bini<O_ADD>(fAddI, d, a, n); }
    void subi(Reg d, Reg a, uint32_t n) { addi(d, a, 0u - n); }
    void andi(Reg d, Reg a, uint32_t n) { if (n == 0xFFFFFFFFu) mov(d, a); else bini<O_AND>(fAndI, d, a, n); }
    void ori(Reg d, Reg a, uint32_t n) { bini<O_OR>(fOrI, d, a, n); }
    void xori(Reg d, Reg a, uint32_t n) { bini<O_XOR>(fXorI, d, a, n); }
    void uxtb(Reg d, Reg s) { andi(d, s, 0xFF); }
    void uxth(Reg d, Reg s) { andi(d, s, 0xFFFF); }
    void sxtb(Reg d, Reg s) { three(fSxtb, d, s, 0); }
    void sxth(Reg d, Reg s) { three(fSxth, d, s, 0); }
    void ubfx8(Reg d, Reg s) { three(fUbfx8, d, s, 0); }
    void ins8(Reg d, Reg s) { three(fIns8, d, s, 0); }
    void ins8h(Reg d, Reg s) { three(fIns8h, d, s, 0); }
    void ins16(Reg d, Reg s) { three(fIns16, d, s, 0); }
    void neg(Reg d) { three(fNeg, d, d, 0); }
    void not_(Reg d) { three(fNot, d, d, 0); }
    void shli(Reg d, Reg a, int n) { if (n) three(fShlI, d, a, 0, uint32_t(n)); else mov(d, a); }
    void shri(Reg d, Reg a, int n) { if (n) three(fShrI, d, a, 0, uint32_t(n)); else mov(d, a); }
    void sari(Reg d, Reg a, int n) { if (n) three(fSarI, d, a, 0, uint32_t(n)); else mov(d, a); }
    void rori(Reg d, Reg a, int n) { if (n) three(fRorI, d, a, 0, uint32_t(n)); else mov(d, a); }
    void shlv(Reg d, Reg a) { three(fShlV, d, a, T1); }
    void shrv(Reg d, Reg a) { three(fShrV, d, a, T1); }
    void sarv(Reg d, Reg a) { three(fSarV, d, a, T1); }
    void rorv(Reg d, Reg a) { three(fRorV, d, a, T1); }
    void mul(Reg d, Reg a, Reg b) { three(fMul, d, a, b); }
    void mulWide(Reg s, bool sgn) { three(sgn ? fMulS : fMulU, s, 0, 0); }
    void bswap(Reg d) { three(fBswap, d, 0, 0); }
    void ctz(Reg d, Reg s) { three(fCtz, d, s, 0); }
    void bsr(Reg d, Reg s) { three(fBsr, d, s, 0); }
    void leaBI(Reg d, Reg base, Reg x, int scale, uint32_t disp) {
        uint8_t* at = p;
        if (base < 0 && x < 0) { movi(d, disp); if (d == T0) note(at, 4, 0, 0, 0, disp); return; }
        if (x < 0) { addi(d, base, disp); if (d == T0 && base != T0) note(at, 1, base, 0, 0, disp); return; }
        static const Fn L[4] = { fLea<0>, fLea<1>, fLea<2>, fLea<3> }, X[4] = { fLeaX<0>, fLeaX<1>, fLeaX<2>, fLeaX<3> };
        three(base < 0 ? X[scale] : L[scale], d, base < 0 ? 0 : base, x, disp);
        if (d == T0) note(at, base < 0 ? 3 : 2, base < 0 ? 0 : base, x, scale, disp);
    }

    void ld32(Reg d, int32_t off) { three(fLd32, d, 0, 0, rel(off)); }
    void st32(int32_t off, Reg s) { three(fSt32, s, 0, 0, rel(off)); }
    void sti32(int32_t off, uint32_t n) { fn(fStI32); q(st(off, n)); }
    void addm(Reg d, int32_t off) { three(fAddM, d, 0, 0, rel(off)); }
    void ori32m(int32_t off, uint32_t n) { fn(fOrM); q(st(off, n)); }
    void andi32m(int32_t off, uint32_t n) { fn(fAndM); q(st(off, n)); }
    void ld32abs(Reg d, const void* at) { fn(fLdAbs); q(ops(d)); q(uint64_t(uintptr_t(at))); }
    void stb(int32_t off, uint8_t n) { fn(fStB); q(st(off, n)); }
    void charge(int32_t off, uint32_t n, Label& l) { fn(fCharge); q(st(off, n)); ref(l); }

#define TH_KINDS(F, S) { F<S, 0>, F<S, 1>, F<S, 2>, F<S, 3>, F<S, 4> }
#define TH_CONDS(F) { F<0>, F<1>, F<2>, F<3>, F<4>, F<5>, F<6>, F<7>, F<8>, F<9> }
    void cbr(Cond c, Reg a, Reg b, Label& l) { static const Fn T[10] = TH_CONDS(fCbr); static const Fn T2[10] = TH_CONDS(fCbr2); branch = p; branch2 = T2[c]; fn(T[c]); q(ops(a, b)); ref(l); branchEnd = p; }
    void cbri(Cond c, Reg a, uint32_t n, Label& l) { static const Fn T[10] = TH_CONDS(fCbrI); static const Fn T2[10] = TH_CONDS(fCbrI2); branch = p; branch2 = T2[c]; fn(T[c]); q(ops(a, 0, 0, n)); ref(l); branchEnd = p; }
    uint8_t *branch = nullptr, *branchEnd = nullptr; Fn branch2 = nullptr;
    // The branch just made goes to l when it is taken, and otherwise to a place that can be patched, as can l's: returns both sites.
    void bothPatchable(uint8_t*& taken, uint8_t*& other) { uint8_t* e = p; p = branch; fn(branch2); p = e; taken = e - 8; other = p; q(uint64_t(uintptr_t(p))); }
    void aluf(int op, Reg d, Reg a, Reg b, bool imm, uint32_t n, int32_t kindOff, uint32_t kind) {      // d < 0: just the flags
        static const Fn R[5][2] = { { fAluF<0, false>, fAluF<0, true> }, { fAluF<1, false>, fAluF<1, true> }, { fAluF<2, false>, fAluF<2, true> }, { fAluF<3, false>, fAluF<3, true> }, { fAluF<4, false>, fAluF<4, true> } };
        static const Fn F[5][2] = { { fFlags<0, false>, fFlags<0, true> }, { fFlags<1, false>, fFlags<1, true> }, { fFlags<2, false>, fFlags<2, true> }, { fFlags<3, false>, fFlags<3, true> }, { fFlags<4, false>, fFlags<4, true> } };
        fn(d < 0 ? F[op][imm] : R[op][imm]); q(ops(d < 0 ? 0 : d, a, imm ? 0 : b, n)); q(st(kindOff, kind));
    }
    void segment(int32_t limit, int32_t base, Label& over) { fn(fSegment); q(uint64_t(rel(limit)) | (uint64_t(rel(base)) << 32)); ref(over); }
    uint64_t tableKey(int32_t tlbOff, int idxBits) const { return uint64_t(rel(tlbOff)) | (uint64_t((1u << idxBits) - 1) << 48); }
    void push32(Reg s, bool imm, uint32_t n, int32_t tlbOff, int idxBits, Label& miss) { fn(imm ? fPush<true> : fPush<false>); q(tableKey(tlbOff, idxBits)); ref(miss); q(ops(imm ? 0 : s, 0, 0, n)); }
    void pop32(Reg d, uint32_t add, int32_t tlbOff, int idxBits, Label& miss) { fn(fPop); q(tableKey(tlbOff, idxBits)); ref(miss); q(ops(d, 0, 0, add)); }
    template <class F> void slow(bool store, int32_t objectOff, int sz, F* f, Label& giveUp, Label& on, Reg r) {
        fn(store ? fSlowStore : fSlowLoad); q(uint64_t(rel(objectOff)) | (uint64_t(uint32_t(sz)) << 32)); q(uint64_t(reinterpret_cast<uintptr_t>(f))); ref(giveUp); ref(on); q(uint64_t(r));
    }
    int32_t xoff(int i) const { return int32_t(offsetof(ThreadedRegs, x)) + 8 * i - bias; }     // an x register, as an offset like any other
    void farithm(int op, int32_t to, int32_t a, int32_t b, bool single, Label& odd) {           // 0 add 1 mul 2 sub 3 div 4 subtract from 5 divide into
        static const Fn T[6] = { fFArM<0>, fFArM<1>, fFArM<2>, fFArM<3>, fFArM<4>, fFArM<5> };
        fn(T[op]); q(uint64_t(rel(a)) | (uint64_t(rel(b)) << 32)); q(uint64_t(rel(to)) | (uint64_t(single ? 1 : 0) << 32)); ref(odd);
    }
    // The double at off from or to the address just made (or in T0).
    void fmem(bool store, int sz, int32_t off, int32_t tlbOff, int idxBits, Label& miss, Label& odd) {
        static const Fn L4[5] = TH_KINDS(fFLoadN, 4), L8[5] = TH_KINDS(fFLoadN, 8), S4[5] = TH_KINDS(fFStoreN, 4), S8[5] = TH_KINDS(fFStoreN, 8);
        const bool joined = last.end == p && last.end;
        const Addr ad = last;
        if (joined) p = ad.at;
        const int k = joined ? ad.kind : 0;
        fn(store ? (sz == 8 ? S8[k] : S4[k]) : (sz == 8 ? L8[k] : L4[k]));
        q(tableKey(tlbOff, idxBits)); ref(miss);
        q(joined ? ops(0, ad.base, ad.x | (ad.scale << 8), ad.disp) : 0); ref(odd); q(rel(off));
    }
    void raw8(bool store, int32_t off, int32_t tlbOff, int idxBits, Label& miss) {
        static const Fn L[5] = TH_KINDS(fRaw8, 0), S[5] = TH_KINDS(fRaw8, 1);
        const bool joined = last.end == p && last.end;
        const Addr ad = last;
        if (joined) p = ad.at;
        fn((store ? S : L)[joined ? ad.kind : 0]); q(tableKey(tlbOff, idxBits)); ref(miss);
        q(joined ? ops(0, ad.base, ad.x | (ad.scale << 8), ad.disp) : 0); q(rel(off));
    }
    void copy8(int32_t to, int32_t from) { fn(fCopy8); q(uint64_t(rel(from)) | (uint64_t(rel(to)) << 32)); }
    void widem(int32_t d, int32_t s, uint64_t (*f)(uint64_t, uint64_t)) { fn(fWideM); q(uint64_t(rel(d)) | (uint64_t(rel(s)) << 32)); q(uint64_t(uintptr_t(f))); }
    void cset(Cond c, Reg d, Reg a, Reg b) { static const Fn T[10] = TH_CONDS(fCset); three(T[c], d, a, b); }
    void cseti(Cond c, Reg d, Reg a, uint32_t n) { static const Fn T[10] = TH_CONDS(fCsetI); three(T[c], d, a, 0, n); }
    void cbrm(Cond c, int32_t off, uint32_t n, Label& l) { static const Fn T[10] = TH_CONDS(fCbrM); fn(T[c]); q(st(off, n)); ref(l); }
    void cbrb(Cond c, int32_t off, uint8_t n, Label& l) { static const Fn T[10] = TH_CONDS(fCbrB); fn(T[c]); q(st(off, n)); ref(l); }
    void tbr(bool nz, Reg a, uint32_t m, Label& l) { fn(nz ? fTbr : fTbz); q(ops(a, 0, 0, m)); ref(l); }
    void tbrb(bool nz, int32_t off, uint8_t m, Label& l) { fn(nz ? fTbrB : fTbzB); q(st(off, m)); ref(l); }
    void cbz64(Reg, Label& l) { fn(fAdjZ); ref(l); }

    // The probe waits: an access straight after it is done with it, and with the
    // address too if that was made just before.
    struct Addr { uint8_t* at = nullptr; uint8_t* end = nullptr; int kind = 0, base = 0, x = 0, scale = 0; uint32_t disp = 0; } last;
    uint8_t* seen = nullptr;             // the end of a probe that nothing has followed
    uint8_t* seenAt = nullptr;
    int seenKind = 0; uint32_t seenDisp = 0; uint64_t seenRegs = 0;
    void note(uint8_t* at, int kind, int base, int x, int scale, uint32_t disp) { last.at = at; last.end = p; last.kind = kind; last.base = base; last.x = x; last.scale = scale; last.disp = disp; }
    void probe(int sz, int32_t tlbOff, int tagOff, int idxBits, Label& miss) {
        static const Fn R[4] = { fProbe<1, 0>, fProbe<2, 0>, fProbe<4, 0>, fProbe<8, 0> }, S[4] = { fProbe<1, 1>, fProbe<2, 1>, fProbe<4, 1>, fProbe<8, 1> };
        const int k = sz == 8 ? 3 : sz >> 1;
        const bool joined = last.end == p && last.end;
        const Addr ad = last;
        seenAt = p; seenKind = joined ? ad.kind : 0;
        if (joined) { seenRegs = ops(0, ad.base, ad.x | (ad.scale << 8), ad.disp); joinAt = ad.at; } else { seenRegs = 0; joinAt = p; }
        fn(tagOff ? S[k] : R[k]);
        probeKey = uint64_t(rel(tlbOff)) | (uint64_t((1u << idxBits) - 1) << 48);
        q(probeKey);
        missRef = p; probeMiss = &miss; ref(miss);
        seen = p; last.end = nullptr;
    }
    uint8_t* joinAt = nullptr; uint8_t* missRef = nullptr; uint64_t probeKey = 0; Label* probeMiss = nullptr;
    void access(Fn plain, const Fn (&joined)[5], Reg r) {
        if (seen != p || !seen) { three(plain, r, 0, 0); return; }
        // Write over the probe (and the address before it).
        auto& refs = probeMiss->refs;
        for (size_t i = refs.size(); i-- > 0;) if (refs[i] == missRef) { refs.erase(refs.begin() + long(i)); break; }
        p = joinAt;
        fn(joined[seenKind]); q(probeKey); ref(*probeMiss); q(seenRegs | uint32_t(r));
        seen = nullptr;
    }
    void hload(int sz, Reg d) {
        static const Fn L1[5] = TH_KINDS(fLoad, 1), L2[5] = TH_KINDS(fLoad, 2), L4[5] = TH_KINDS(fLoad, 4);
        if (seen == p && writeProbe()) { three(sz == 1 ? fHLoad<1> : sz == 2 ? fHLoad<2> : fHLoad<4>, d, 0, 0); return; }
        if (sz == 1) access(fHLoad<1>, L1, d); else if (sz == 2) access(fHLoad<2>, L2, d); else access(fHLoad<4>, L4, d);
    }
    // (A read after a probe for writing keeps the probe: the write is still to come.)
    bool writeProbe() const { Fn f; uint64_t x; memcpy(&x, seenAt, 8); f = reinterpret_cast<Fn>(uintptr_t(x)); return f == static_cast<Fn>(fProbe<1, 1>) || f == static_cast<Fn>(fProbe<2, 1>) || f == static_cast<Fn>(fProbe<4, 1>) || f == static_cast<Fn>(fProbe<8, 1>); }
    void hstore(int sz, Reg s) {
        static const Fn L1[5] = TH_KINDS(fStore, 1), L2[5] = TH_KINDS(fStore, 2), L4[5] = TH_KINDS(fStore, 4);
        if (sz == 1) access(fHStore<1>, L1, s); else if (sz == 2) access(fHStore<2>, L2, s); else access(fHStore<4>, L4, s);
    }
    void fhload(int, int x) { fn(fFHLoad8); q(uint64_t(x)); }
    void fhstore(int, int x) { fn(fFHStore8); q(uint64_t(x)); }

    void fmov(int d, int s) { if (d != s) three(fFMov, d, s, 0); }
    void farith(int o, int d, int a, int b) { static const Fn T[4] = { fFAr<0>, fFAr<1>, fFAr<2>, fFAr<3> }; three(T[o], d, a, b); }
    void fsqrt(int d, int s) { three(fFSqrt, d, s, 0); }
    void fcvtds(int d, int s) { three(fFDS, d, s, 0); }
    void fcvtsd(int d, int s) { three(fFSD, d, s, 0); }
    void ficvt(int d, Reg s) { three(fFFromInt, d, s, 0); }
    void fgets(Reg d, int x) { three(fFGetS, d, x, 0); }
    void fputs(int x, Reg s) { three(fFPutS, x, s, 0); }
    void fnormal(int x, Label& l) { three(fFNormal, x, 0, 0); ref(l); }
    void fzero(int x, Label& l) { three(fFZero, x, 0, 0); ref(l); }
    void ftoi(Reg d, int x, bool trunc, Label& l) { three(trunc ? fFToI<1> : fFToI<0>, d, x, 0); ref(l); }
    void fcmpset(int x, int y, Reg lt, Reg eq, Label& l) { fn(fFCmp); q(ops(x, y, lt | (eq << 8))); ref(l); }
    void fld(int x, int32_t off) { three(fFLd, x, 0, 0, rel(off)); }
    void fst(int32_t off, int x) { three(fFSt, x, 0, 0, rel(off)); }
    void wide(int d, int x, int y, uint64_t (*f)(uint64_t, uint64_t)) { three(fWide, d, x, y); q(uint64_t(uintptr_t(f))); }
    void widei(int d, uint32_t n, uint64_t (*f)(uint64_t, uint64_t)) { three(fWideI, d, 0, 0, n); q(uint64_t(uintptr_t(f))); }

    template <class F> void helper(int answer, int32_t objectOff, F* f) {
        static const Fn T[5] = { fHelper<0>, fHelper<1>, fHelper<2>, fHelper<3>, fHelper<4> };
        fn(T[answer]); q(rel(objectOff)); q(uint64_t(reinterpret_cast<uintptr_t>(f)));
    }
    void spill(int32_t regs, int32_t ccd, int32_t ccs) { fn(fSpill); q(rel(regs)); q(uint64_t(rel(ccd)) | (uint64_t(rel(ccs)) << 32)); }
    void reload(int32_t regs, int32_t ccd, int32_t ccs) { fn(fReload); q(rel(regs)); q(uint64_t(rel(ccd)) | (uint64_t(rel(ccs)) << 32)); }
};
