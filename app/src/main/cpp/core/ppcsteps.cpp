// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "ppcsteps.h"
#include <algorithm>
#include <cmath>

typedef PpcSteps::W W;
// Each step is a function of the processor and its own place in the list,
// which holds the function and then its operands. Clang can promise that going
// on to the next is a jump and not a call; for others there's a loop.
#if defined(__clang__) && defined(__has_cpp_attribute) && !defined(KILOBYTE_NO_TAILCALL)
#if __has_cpp_attribute(clang::musttail)
#define PS_TAIL 1
#endif
#endif
#ifdef PS_TAIL
typedef void (*Fn)(Ppc750* c, const W* p);
#define STEP static void
#define GO(to) do { const W* q_ = (to); [[clang::musttail]] return reinterpret_cast<Fn>(uintptr_t(*q_))(c, q_); } while (0)
#define LEAVE return
#else
typedef const W* (*Fn)(Ppc750* c, const W* p);
#define STEP static const W*
#define GO(to) return (to)
#define LEAVE return nullptr
#endif
#define NEXT GO(p + 2)
#define COLD __attribute__((noinline, cold))

// The operand word: three registers of 6 bits, the instruction's place in its page (10 bits, over 4), 4 bits for
// whatever it likes, and a 32-bit number.
#define R(i) c->r[i]
#define D_ (p[1] & 0x3F)
#define A_ (p[1] >> 6 & 0x3F)
#define B_ (p[1] >> 12 & 0x3F)
#define AT_ (uint32_t(p[1] >> 18 & 0x3FF) << 2)
#define X_ (p[1] >> 28 & 15)
#define N_ uint32_t(p[1] >> 32)
static W word(uint32_t d, uint32_t a, uint32_t b, uint32_t at, uint32_t x, uint32_t n) { return d | a << 6 | b << 12 | (at & 0xFFC) << 16 | x << 28 | W(n) << 32; }

int PpcSteps::blockMax = 96;


static inline uint32_t rol(uint32_t v, uint32_t n) { n &= 31; return n ? v << n | v >> (32 - n) : v; }
static uint32_t maskOf(uint32_t mb, uint32_t me) { const uint32_t a = 0xFFFFFFFFu >> mb, b = 0xFFFFFFFFu << (31 - me); return mb <= me ? a & b : a | b; }
enum { ZERO = 32, SHORT_LINK = 3 };      // the register that's always 0; words in a link

struct PpcSteps::Ops {
    // ---- leaving, and going between blocks
    static void leaveAt(Ppc750* c, uint32_t at) { c->pc = at; }
    // To an address in this page: p[1] the address and the cycles to give back, p[2] the block once it's known
    STEP link(Ppc750* c, const W* p) {
        c->left += int32_t(p[1] >> 32); c->pc = uint32_t(p[1]); c->steps->linkFrom = const_cast<W*>(p);
        LEAVE;
    }
    STEP linked(Ppc750* c, const W* p) { c->left += int32_t(p[1] >> 32); GO(reinterpret_cast<const W*>(uintptr_t(p[2]))); }
    // To any address, if its block is known
#define LOOKUP(at) do { const uint32_t t_ = (at); const Jump& j_ = c->steps->jump[t_ >> 2 & ((1u << JUMP_BITS) - 1)]; \
        if (j_.pc == t_ && j_.gen == c->mapGen && j_.mode == c->msr) { c->curPage = t_ & ~0xFFFu; GO(j_.code); } c->pc = t_; LEAVE; } while (0)
    STEP far(Ppc750* c, const W* p) { c->left += int32_t(p[1] >> 32); LOOKUP(uint32_t(p[1])); }
    // The start of every block: time for it, and is there any left? p[1]: its address and how long it takes
    STEP enter(Ppc750* c, const W* p) {
        if (c->left <= c->stopAt) { c->pc = uint32_t(p[1]); LEAVE; }
        c->left -= int32_t(p[1] >> 32); NEXT;
    }
    // One instruction by the interpreter
    STEP interpret(Ppc750* c, const W* p) {
        const uint32_t at = c->curPage | AT_;
        c->pc = at; c->npc = at + 4;
        c->exec(N_);
        if (c->event || c->fault || c->npc != at + 4) { c->pc = c->npc; LEAVE; }
        NEXT;
    }

    // ---- integer
    STEP li(Ppc750* c, const W* p) { R(D_) = N_; NEXT; }
    STEP addi(Ppc750* c, const W* p) { R(D_) = R(A_) + N_; NEXT; }
    STEP mr(Ppc750* c, const W* p) { R(D_) = R(A_); NEXT; }
    static void rec(Ppc750* c, uint32_t v) { c->cr[0] = uint8_t((int32_t(v) < 0 ? 8 : v ? 4 : 2) | c->xer >> 31); }
#define OP2(name, expr) template <bool RC> STEP name(Ppc750* c, const W* p) { const uint32_t a = R(A_), b = R(B_); const uint32_t v = (expr); (void)b; R(D_) = v; if (RC) rec(c, v); NEXT; }
#define OPI(name, expr) template <bool RC> STEP name(Ppc750* c, const W* p) { const uint32_t a = R(A_), n = N_; const uint32_t v = (expr); R(D_) = v; if (RC) rec(c, v); NEXT; }
    OP2(add, a + b) OP2(subf, b - a) OP2(neg, 0u - a) OP2(mullw, a * b)
    OP2(mulhw, uint32_t(int64_t(int32_t(a)) * int32_t(b) >> 32)) OP2(mulhwu, uint32_t(uint64_t(a) * b >> 32))
    OP2(divw, !b || (a == 0x80000000u && b == 0xFFFFFFFFu) ? uint32_t(int32_t(a) >> 31) : uint32_t(int32_t(a) / int32_t(b))) OP2(divwu, b ? a / b : 0)
    OP2(and_, a & b) OP2(andc, a & ~b) OP2(or_, a | b) OP2(orc, a | ~b) OP2(xor_, a ^ b) OP2(eqv, ~(a ^ b)) OP2(nand, ~(a & b)) OP2(nor, ~(a | b))
    OP2(slw, b & 32 ? 0 : a << (b & 31)) OP2(srw, b & 32 ? 0 : a >> (b & 31))
    OP2(cntlzw, a ? uint32_t(__builtin_clz(a)) : 32) OP2(extsb, uint32_t(int32_t(int8_t(a)))) OP2(extsh, uint32_t(int32_t(int16_t(a))))
    OPI(mulli, a * n) OPI(andi, a & n) OPI(ori, a | n) OPI(xori, a ^ n)
    template <bool RC> STEP rlwinm(Ppc750* c, const W* p) { const uint32_t v = rol(R(A_), B_) & N_; R(D_) = v; if (RC) rec(c, v); NEXT; }
    OPI(slwi, a << (n & 31)) OPI(srwi, a >> (n & 31))
    template <bool RC> STEP rlwimi(Ppc750* c, const W* p) { const uint32_t v = (rol(R(A_), B_) & N_) | (R(D_) & ~N_); R(D_) = v; if (RC) rec(c, v); NEXT; }
    template <bool RC> STEP rlwnm(Ppc750* c, const W* p) { const uint32_t v = rol(R(A_), R(B_)) & N_; R(D_) = v; if (RC) rec(c, v); NEXT; }
    template <bool RC> STEP srawi(Ppc750* c, const W* p) {
        const int32_t s = int32_t(R(A_)); const uint32_t n = B_, v = uint32_t(s >> n);
        c->ca = s < 0 && (uint32_t(s) & ((1u << n) - 1)); R(D_) = v; if (RC) rec(c, v); NEXT;
    }
    template <bool RC> STEP sraw(Ppc750* c, const W* p) {
        const int32_t s = int32_t(R(A_)); const uint32_t n = R(B_) & 63; uint32_t v;
        if (n > 31) { v = uint32_t(s >> 31); c->ca = v & 1; } else { v = uint32_t(s >> n); c->ca = s < 0 && (uint32_t(s) & ((1u << n) - 1)); }
        R(D_) = v; if (RC) rec(c, v); NEXT;
    }
    // Sums with carries. FROM: a's complement or not; what's added: 0 register b, 1 the number; carry in: 0, 1 or CA
    template <bool NOT, bool NUM, int IN, bool RC> STEP sum(Ppc750* c, const W* p) {
        const uint32_t a = NOT ? ~R(A_) : R(A_), b = NUM ? N_ : R(B_);
        const uint64_t v = uint64_t(a) + b + (IN == 2 ? c->ca : uint32_t(IN));
        c->ca = uint32_t(v >> 32); R(D_) = uint32_t(v); if (RC) rec(c, uint32_t(v)); NEXT;
    }

    // ---- comparing, and conditional branches
    template <bool SGN> static uint8_t compared(Ppc750* c, uint32_t a, uint32_t b) { return uint8_t(((SGN ? int32_t(a) < int32_t(b) : a < b) ? 8 : a == b ? 2 : 4) | c->xer >> 31); }
    template <bool SGN, bool NUM> STEP cmp(Ppc750* c, const W* p) { c->cr[X_] = compared<SGN>(c, R(A_), NUM ? N_ : R(B_)); NEXT; }
    // ...with the branch that follows: D the bit of the field wanted, its sense in bit 5; taken goes to p[2]
    template <bool SGN, bool NUM, bool SENSE> STEP cmpBr(Ppc750* c, const W* p) {
        const uint8_t v = compared<SGN>(c, R(A_), NUM ? N_ : R(B_)); c->cr[X_] = v;
        if (bool(v & D_) == SENSE) GO(reinterpret_cast<const W*>(uintptr_t(p[2]))); GO(p + 3);
    }
    template <bool SENSE> STEP crBr(Ppc750* c, const W* p) { if (bool(c->cr[X_] & D_) == SENSE) GO(reinterpret_cast<const W*>(uintptr_t(p[2]))); GO(p + 3); }
    STEP bdnz(Ppc750* c, const W* p) { if (--c->ctr) GO(reinterpret_cast<const W*>(uintptr_t(p[2]))); GO(p + 3); }
    STEP bdz(Ppc750* c, const W* p) { if (!--c->ctr) GO(reinterpret_cast<const W*>(uintptr_t(p[2]))); GO(p + 3); }
    STEP bcAny(Ppc750* c, const W* p) { if (c->branchTaken(uint32_t(D_), uint32_t(A_))) GO(reinterpret_cast<const W*>(uintptr_t(p[2]))); GO(p + 3); }
    STEP setLr(Ppc750* c, const W* p) { c->lr = N_; NEXT; }
    STEP blr(Ppc750* c, const W* p) { (void)p; LOOKUP(c->lr & ~3u); }
    STEP bctr(Ppc750* c, const W* p) { (void)p; LOOKUP(c->ctr & ~3u); }
    STEP blrl(Ppc750* c, const W* p) { const uint32_t t = c->lr & ~3u; c->lr = N_; LOOKUP(t); }
    STEP bctrl(Ppc750* c, const W* p) { const uint32_t t = c->ctr & ~3u; c->lr = N_; LOOKUP(t); }
    // conditional returns: D, A = BO, BI; N the cycles to give back when it's taken
    STEP bclr(Ppc750* c, const W* p) { if (c->branchTaken(uint32_t(D_), uint32_t(A_))) { c->left += int32_t(N_); LOOKUP(c->lr & ~3u); } NEXT; }
    STEP mflr(Ppc750* c, const W* p) { R(D_) = c->lr; NEXT; }
    STEP mtlr(Ppc750* c, const W* p) { c->lr = R(D_); NEXT; }
    STEP mfctr(Ppc750* c, const W* p) { R(D_) = c->ctr; NEXT; }
    STEP mtctr(Ppc750* c, const W* p) { c->ctr = R(D_); NEXT; }
    STEP mfcr(Ppc750* c, const W* p) { R(D_) = c->getCr(); NEXT; }
    STEP mtcr(Ppc750* c, const W* p) { c->setCr(R(D_)); NEXT; }
    STEP mtcrf(Ppc750* c, const W* p) { c->cr[X_] = R(D_) >> (28 - 4 * X_) & 15; NEXT; }       // one field
    // Condition register logic: N the truth table by (a, b)
    STEP crop(Ppc750* c, const W* p) {
        const uint32_t a = uint32_t(A_), b = uint32_t(B_), d = uint32_t(D_);
        const uint32_t k = (c->cr[a >> 2] >> (3 - (a & 3)) & 1) * 2 + (c->cr[b >> 2] >> (3 - (b & 3)) & 1);
        const uint8_t m = uint8_t(8 >> (d & 3)); if (N_ >> k & 1) c->cr[d >> 2] |= m; else c->cr[d >> 2] &= uint8_t(~m); NEXT;
    }
    STEP nop(Ppc750* c, const W* p) { (void)c; NEXT; }

    // ---- memory. The quick way is inline; the other can end the block.
    enum { DISP, INDEX };                // the address: register + number, or register + register
    template <int M> static uint32_t ea(Ppc750* c, const W* p) { return M == DISP ? R(A_) + N_ : R(A_) + R(B_); }
#define HIT(at, size, tag) (((at + (size - 1)) & ~0xFFFu) + 1 == e.tag && !((at ^ (at + (size - 1))) & ~0xFFFu))
#define ENTRY(at) const Ppc750::Entry& e = c->dt[(at >> 12) & ((1 << Ppc750::TLB_BITS) - 1)]
    // SIGNED for lha; UP: the base register gets the address
    template <int M, int SZ, bool SIGNED, bool UP> COLD STEP loadSlow(Ppc750* c, const W* p) {
        const uint32_t at = ea<M>(c, p); c->pc = c->curPage | AT_; c->npc = c->pc + 4;
        const uint32_t v = c->load<SZ>(at);
        if (c->fault) { c->pc = c->npc; LEAVE; }
        if (UP) R(A_) = at;
        R(D_) = SIGNED ? uint32_t(int32_t(int16_t(v))) : v;
        if (c->event) { c->pc = c->npc; LEAVE; }
        NEXT;
    }
#ifdef PS_TAIL
#define SLOW(f) do { [[clang::musttail]] return f(c, p); } while (0)
#else
#define SLOW(f) return f(c, p)
#endif
    template <int M, int SZ, bool SIGNED, bool UP> STEP load(Ppc750* c, const W* p) {
        const uint32_t at = ea<M>(c, p); ENTRY(at);
        if (__builtin_expect(!HIT(at, SZ, rd), 0)) SLOW((loadSlow<M, SZ, SIGNED, UP>));
        const uint8_t* h = reinterpret_cast<const uint8_t*>(e.adj + at); uint32_t v;
        if (SZ == 1) v = *h; else if (SZ == 2) { uint16_t x; memcpy(&x, h, 2); v = __builtin_bswap16(x); } else v = Ppc750::be32(h);
        if (UP) R(A_) = at;
        R(D_) = SIGNED ? uint32_t(int32_t(int16_t(v))) : v; NEXT;
    }
    template <int M, int SZ, bool UP> COLD STEP storeSlow(Ppc750* c, const W* p) {
        const uint32_t at = ea<M>(c, p); c->pc = c->curPage | AT_; c->npc = c->pc + 4;
        c->store<SZ>(at, R(D_));
        if (c->fault) { c->pc = c->npc; LEAVE; }
        if (UP) R(A_) = at;
        if (c->event) { c->pc = c->npc; LEAVE; }
        NEXT;
    }
    template <int M, int SZ, bool UP> STEP store(Ppc750* c, const W* p) {
        const uint32_t at = ea<M>(c, p); ENTRY(at);
        if (__builtin_expect(!HIT(at, SZ, wr), 0)) SLOW((storeSlow<M, SZ, UP>));
        uint8_t* h = reinterpret_cast<uint8_t*>(e.adj + at); const uint32_t v = R(D_);
        if (SZ == 1) *h = uint8_t(v); else if (SZ == 2) { const uint16_t x = __builtin_bswap16(uint16_t(v)); memcpy(h, &x, 2); } else { const uint32_t x = __builtin_bswap32(v); memcpy(h, &x, 4); }
        if (UP) R(A_) = at;
        NEXT;
    }
    // Many registers at once, when they're all in one page
    STEP lmw(Ppc750* c, const W* p) {
        const uint32_t at = R(A_) + N_, d = uint32_t(D_), n = (32 - d) * 4; ENTRY(at);
        if (!HIT(at, n, rd)) SLOW(multiSlow);
        const uint8_t* h = reinterpret_cast<const uint8_t*>(e.adj + at); const uint32_t a = uint32_t(A_), keep = R(a);
        for (uint32_t i = d; i < 32; i++, h += 4) R(i) = Ppc750::be32(h);
        if (a >= d && a < 32 && a) R(a) = keep;
        NEXT;
    }
    STEP stmw(Ppc750* c, const W* p) {
        const uint32_t at = R(A_) + N_, d = uint32_t(D_), n = (32 - d) * 4; ENTRY(at);
        if (!HIT(at, n, wr)) SLOW(multiSlow);
        uint8_t* h = reinterpret_cast<uint8_t*>(e.adj + at);
        for (uint32_t i = d; i < 32; i++, h += 4) { const uint32_t x = __builtin_bswap32(R(i)); memcpy(h, &x, 4); }
        NEXT;
    }
    COLD STEP multiSlow(Ppc750* c, const W* p) {            // X: 1 for a store
        const uint32_t at = c->curPage | AT_; c->pc = at; c->npc = at + 4;
        c->exec((X_ ? 47u : 46u) << 26 | uint32_t(D_) << 21 | uint32_t(A_ & 31) << 16 | (N_ & 0xFFFF));
        if (c->event || c->fault) { c->pc = c->npc; LEAVE; }
        NEXT;
    }
    // Cache instructions that only need the address to be good
    STEP touch(Ppc750* c, const W* p) { const uint32_t at = R(A_) + R(B_); ENTRY(at); if (__builtin_expect(!HIT(at, 1, rd), 0)) SLOW(interpret); NEXT; }
    STEP lwarx(Ppc750* c, const W* p) {
        const uint32_t at = R(A_) + R(B_); ENTRY(at); if (__builtin_expect(!HIT(at, 4, rd), 0)) SLOW(interpret);
        R(D_) = Ppc750::be32(reinterpret_cast<const uint8_t*>(e.adj + at)); c->resv = true; c->resvAt = at & ~31u; NEXT;
    }
    STEP stwcx(Ppc750* c, const W* p) {
        const uint32_t at = R(A_) + R(B_); ENTRY(at); if (__builtin_expect(!HIT(at, 4, wr), 0)) SLOW(interpret);
        const bool ok = c->resv; if (ok) { const uint32_t x = __builtin_bswap32(R(D_)); memcpy(reinterpret_cast<uint8_t*>(e.adj + at), &x, 4); }
        c->resv = false; c->cr[0] = uint8_t((ok ? 2 : 0) | c->xer >> 31); NEXT;
    }
    STEP mfspr(Ppc750* c, const W* p) {      // X: 1 for a supervisor's
        if (X_ && (c->msr & Ppc750::MSR_PR)) SLOW(interpret);
        R(D_) = c->readSpr(int(N_ >> 16 & 31) | int(N_ >> 11 & 31) << 5); NEXT;
    }
    STEP lwbrx(Ppc750* c, const W* p) {
        const uint32_t at = R(A_) + R(B_); ENTRY(at); if (__builtin_expect(!HIT(at, 4, rd), 0)) SLOW(interpret);
        uint32_t v; memcpy(&v, reinterpret_cast<const uint8_t*>(e.adj + at), 4); R(D_) = v; NEXT;
    }
    STEP stwbrx(Ppc750* c, const W* p) {
        const uint32_t at = R(A_) + R(B_); ENTRY(at); if (__builtin_expect(!HIT(at, 4, wr), 0)) SLOW(interpret);
        const uint32_t v = R(D_); memcpy(reinterpret_cast<uint8_t*>(e.adj + at), &v, 4); NEXT;
    }
    STEP dcbz(Ppc750* c, const W* p) {
        const uint32_t at = (R(A_) + R(B_)) & ~31u; ENTRY(at);
        if (__builtin_expect(!HIT(at, 32, wr), 0)) SLOW(interpret);
        memset(reinterpret_cast<uint8_t*>(e.adj + at), 0, 32); NEXT;
    }

    // ---- floating point. The quick way is for ordinary numbers with ordinary results; the interpreter sorts out the rest.
    static double num(uint64_t v) { double d; memcpy(&d, &v, 8); return d; }
    static uint64_t bits(double d) { uint64_t v; memcpy(&v, &d, 8); return v; }
    static bool ordinary(uint64_t v) { return ((v >> 52 & 0x7FF) - 1) < 0x7FE; }
#define FR(i) c->f[i]
    // kind: as fpArith's. D, A, B, X and N: the instruction (N) with its registers picked out; C in X and bit 0 of p[2]
    template <int K, bool SINGLE> STEP farith(Ppc750* c, const W* p) {
        const double a = num(FR(A_)), b = num(FR(B_)), m = num(FR(N_ >> 6 & 31));
        double d = K == 0 ? a + b : K == 1 ? a - b : K == 2 ? a * m : K == 3 ? a / b : K == 4 || K == 6 ? std::fma(a, m, b) : std::fma(a, m, -b);
        uint64_t v = bits(d);
        if (SINGLE) {
            if (K >= 4 && (v & 0x1FFFFFFF) == 0x10000000) SLOW(interpret);
            const float s = float(d); uint32_t w; memcpy(&w, &s, 4);
            if (__builtin_expect(!(((w >> 23 & 0xFF) - 1) < 0xFD), 0)) { if (!(K <= 2 && v << 1 == 0)) SLOW(interpret); if (!plainZero<K>(FR(A_), FR(B_), FR(N_ >> 6 & 31))) SLOW(interpret); }
            v = bits(double(s));
        } else if (__builtin_expect(!ordinary(v), 0)) { if (!(K <= 2 && v << 1 == 0) || !plainZero<K>(FR(A_), FR(B_), FR(N_ >> 6 & 31))) SLOW(interpret); }
        if (K >= 6) v ^= 0x8000000000000000ull;
        FR(D_) = v; c->lastFp = v; c->lastFpSet = true; NEXT;
    }
    // A nought that is exact: from noughts, or equal numbers taken away
    template <int K> static bool plainZero(uint64_t a, uint64_t b, uint64_t m) { return K <= 1 ? ((a >> 52 & 0x7FF) != 0x7FF && (b >> 52 & 0x7FF) != 0x7FF) : K == 2 && (a << 1 == 0 || m << 1 == 0); }
    STEP frsp(Ppc750* c, const W* p) {
        const uint64_t b = FR(B_); const float s = float(num(b)); uint32_t w; memcpy(&w, &s, 4); const double d = double(s);
        // (one that isn't exact sets XX, which only the first has to do)
        if (((w >> 23 & 0xFF) - 1) >= 0xFE && b << 1) SLOW(interpret);
        if (bits(d) != b && !(c->fpscr & 0x02000000u)) SLOW(interpret);
        FR(D_) = bits(d); c->lastFp = bits(d); c->lastFpSet = true; NEXT;
    }
    STEP fmr(Ppc750* c, const W* p) { FR(D_) = FR(B_); NEXT; }
    STEP fneg(Ppc750* c, const W* p) { FR(D_) = FR(B_) ^ 0x8000000000000000ull; NEXT; }
    STEP fabs_(Ppc750* c, const W* p) { FR(D_) = FR(B_) & ~0x8000000000000000ull; NEXT; }
    STEP fcmp(Ppc750* c, const W* p) {
        const double a = num(FR(A_)), b = num(FR(B_));
        if (__builtin_expect(a != a || b != b, 0)) SLOW(interpret);
        const uint8_t v = a < b ? 8 : a > b ? 4 : 2;
        c->syncFp(); c->fpscr = (c->fpscr & ~0xF000u) | uint32_t(v) << 12; c->cr[X_] = v; NEXT;
    }
    STEP fctiwz(Ppc750* c, const W* p) {
        const double b = num(FR(B_));
        if (!(b > -2147483648.0 && b < 2147483648.0)) SLOW(interpret);
        const int32_t n = int32_t(b);
        if (double(n) != b && !(c->fpscr & 0x02000000u)) SLOW(interpret);
        FR(D_) = 0xFFF8000000000000ull | uint32_t(n); NEXT;
    }
    template <int M, int SZ, bool UP> COLD STEP floadSlow(Ppc750* c, const W* p) {
        const uint32_t at = ea<M>(c, p); c->pc = c->curPage | AT_; c->npc = c->pc + 4;
        const uint64_t v = SZ == 8 ? c->load64(at) : Ppc750::widen(c->load<4>(at));
        if (c->fault) { c->pc = c->npc; LEAVE; }
        FR(D_) = v; if (UP) R(A_) = at;
        if (c->event) { c->pc = c->npc; LEAVE; }
        NEXT;
    }
    template <int M, int SZ, bool UP> STEP fload(Ppc750* c, const W* p) {
        const uint32_t at = ea<M>(c, p); ENTRY(at);
        if (__builtin_expect(!HIT(at, SZ, rd), 0)) SLOW((floadSlow<M, SZ, UP>));
        const uint8_t* h = reinterpret_cast<const uint8_t*>(e.adj + at);
        if (SZ == 8) { uint64_t x; memcpy(&x, h, 8); FR(D_) = __builtin_bswap64(x); }
        else { const uint32_t x = Ppc750::be32(h); if (__builtin_expect(((x >> 23 & 0xFF) - 1) < 0xFE, 1)) { float s; memcpy(&s, &x, 4); FR(D_) = bits(double(s)); } else FR(D_) = Ppc750::widen(x); }
        if (UP) R(A_) = at;
        NEXT;
    }
    template <int M, int SZ, bool UP> COLD STEP fstoreSlow(Ppc750* c, const W* p) {
        const uint32_t at = ea<M>(c, p); c->pc = c->curPage | AT_; c->npc = c->pc + 4;
        if (SZ == 8) c->store64(at, FR(D_)); else c->store<4>(at, Ppc750::narrow(FR(D_)));
        if (c->fault) { c->pc = c->npc; LEAVE; }
        if (UP) R(A_) = at;
        if (c->event) { c->pc = c->npc; LEAVE; }
        NEXT;
    }
    template <int M, int SZ, bool UP> STEP fstore(Ppc750* c, const W* p) {
        const uint32_t at = ea<M>(c, p); ENTRY(at);
        if (__builtin_expect(!HIT(at, SZ, wr), 0)) SLOW((fstoreSlow<M, SZ, UP>));
        uint8_t* h = reinterpret_cast<uint8_t*>(e.adj + at);
        if (SZ == 8) { const uint64_t x = __builtin_bswap64(FR(D_)); memcpy(h, &x, 8); } else { const uint32_t x = __builtin_bswap32(Ppc750::narrow(FR(D_))); memcpy(h, &x, 4); }
        if (UP) R(A_) = at;
        NEXT;
    }

    // ---------------------------------------------------------------- choosing them
    // The step for an instruction that isn't a branch: false if the interpreter is to do it.
    static bool choose(uint32_t op, uint32_t at, bool fp, Fn& fn, W& w);
};

#define RCF(f) (op & 1 ? &f<true> : &f<false>)

bool PpcSteps::Ops::choose(uint32_t op, uint32_t at, bool fp, Fn& fn, W& w) {
    const uint32_t d = op >> 21 & 31, a = op >> 16 & 31, b = op >> 11 & 31, z = a ? a : uint32_t(ZERO), si = uint32_t(int32_t(int16_t(op))), ui = op & 0xFFFF;
    auto put = [&](Fn f, uint32_t dd, uint32_t aa, uint32_t bb, uint32_t n = 0, uint32_t x = 0) { fn = f; w = word(dd, aa, bb, at, x, n); return true; };
    switch (op >> 26) {
    case 7: return put(&mulli<false>, d, a, 0, si);
    case 8: return put(&sum<true, true, 1, false>, d, a, 0, si);
    case 10: return put(&cmp<false, true>, 0, a, 0, ui, d >> 2);
    case 11: return put(&cmp<true, true>, 0, a, 0, si, d >> 2);
    case 12: return put(&sum<false, true, 0, false>, d, a, 0, si);
    case 13: return put(&sum<false, true, 0, true>, d, a, 0, si);
    case 14: return a ? put(&addi, d, a, 0, si) : put(&li, d, 0, 0, si);
    case 15: return a ? put(&addi, d, a, 0, op << 16) : put(&li, d, 0, 0, op << 16);
    case 20: return put(RCF(rlwimi), a, d, b, maskOf(op >> 6 & 31, op >> 1 & 31));
    case 21: {
        const uint32_t mb = op >> 6 & 31, me = op >> 1 & 31;
        if (mb == 0 && me == 31 - b) return put(RCF(slwi), a, d, 0, b);
        if (me == 31 && b && mb == 32 - b) return put(RCF(srwi), a, d, 0, mb);
        if (!b) return put(RCF(andi), a, d, 0, maskOf(mb, me));
        return put(RCF(rlwinm), a, d, b, maskOf(mb, me));
    }
    case 23: return put(RCF(rlwnm), a, d, b, maskOf(op >> 6 & 31, op >> 1 & 31));
    case 24: if (!ui && a == d) return put(&nop, 0, 0, 0); return ui ? put(&ori<false>, a, d, 0, ui) : put(&mr, a, d, 0);
    case 25: return put(&ori<false>, a, d, 0, ui << 16);
    case 26: return put(&xori<false>, a, d, 0, ui);
    case 27: return put(&xori<false>, a, d, 0, ui << 16);
    case 28: return put(&andi<true>, a, d, 0, ui);
    case 29: return put(&andi<true>, a, d, 0, ui << 16);
#define LD(n, SZ, SG) case n: return put(&load<DISP, SZ, SG, false>, d, z, 0, si); case n + 1: return put(&load<DISP, SZ, SG, true>, d, a, 0, si);
#define SD(n, SZ) case n: return put(&store<DISP, SZ, false>, d, z, 0, si); case n + 1: return put(&store<DISP, SZ, true>, d, a, 0, si);
    LD(32, 4, false) LD(34, 1, false) LD(40, 2, false) LD(42, 2, true) SD(36, 4) SD(38, 1) SD(44, 2)
    case 46: return put(&lmw, d, z, 0, si, 0);
    case 47: return put(&stmw, d, z, 0, si, 1);
#define FL(n, F, SZ) case n: return fp && put(&F<DISP, SZ, false>, d, z, 0, si); case n + 1: return fp && put(&F<DISP, SZ, true>, d, a, 0, si);
    FL(48, fload, 4) FL(50, fload, 8) FL(52, fstore, 4) FL(54, fstore, 8)
    case 19: {
        uint32_t t;                      // answers for a, b = 3 (both) to 0
        switch (op >> 1 & 0x3FF) {
        case 33: t = 1; break; case 129: t = 4; break; case 193: t = 6; break; case 225: t = 7; break; case 257: t = 8; break; case 289: t = 9; break; case 417: t = 13; break; case 449: t = 14; break;
        default: return false;
        }
        return put(&crop, d, a, b, t);
    }
    case 31: break;
    case 59: case 63: {
        if (!fp) return false;
        const bool sg = op >> 26 == 59; const uint32_t x = op >> 1 & 31;
        if (op & 1) return false;
#define FA(n, K) case n: return put(sg ? &farith<K, true> : &farith<K, false>, d, a, b, op);
        switch (x) { FA(21, 0) FA(20, 1) FA(25, 2) FA(18, 3) FA(29, 4) FA(28, 5) FA(31, 6) FA(30, 7) default: break; }
        if (sg) return false;
        switch (op >> 1 & 0x3FF) {
        case 0: case 32: return put(&fcmp, 0, a, b, op, d >> 2);
        case 12: return put(&frsp, d, 0, b, op);
        case 15: return put(&fctiwz, d, 0, b, op);
        case 40: return put(&fneg, d, 0, b); case 72: return put(&fmr, d, 0, b); case 264: return put(&fabs_, d, 0, b);
        default: return false;
        }
    }
    default: return false;
    }
    const uint32_t xo = op >> 1 & 0x3FF;
    switch (xo) {
#define AR(n, f) case n: return put(RCF(f), d, a, b);
#define LG(n, f) case n: return put(RCF(f), a, d, b);
    AR(266, add) AR(40, subf) AR(104, neg) AR(235, mullw) AR(75, mulhw) AR(11, mulhwu) AR(491, divw) AR(459, divwu)
#define CA(n, NOT, NUM, IN, N) case n: return put(op & 1 ? &sum<NOT, NUM, IN, true> : &sum<NOT, NUM, IN, false>, d, a, b, N);
    CA(10, false, false, 0, 0) CA(138, false, false, 2, 0) CA(202, false, true, 2, 0) CA(234, false, true, 2, 0xFFFFFFFFu)
    CA(8, true, false, 1, 0) CA(136, true, false, 2, 0) CA(200, true, true, 2, 0) CA(232, true, true, 2, 0xFFFFFFFFu)
    LG(28, and_) LG(60, andc) LG(124, nor) LG(284, eqv) LG(316, xor_) LG(412, orc) LG(476, nand) LG(24, slw) LG(536, srw) LG(792, sraw) LG(824, srawi)
    LG(26, cntlzw) LG(922, extsh) LG(954, extsb)
    case 444: if (d == b && !(op & 1)) return put(&mr, a, d, 0); return put(RCF(or_), a, d, b);
    case 0: return put(&cmp<true, false>, 0, a, b, 0, d >> 2);
    case 32: return put(&cmp<false, false>, 0, a, b, 0, d >> 2);
    case 19: return put(&mfcr, d, 0, 0);
    case 144: {
        const uint32_t m = op >> 12 & 0xFF;
        if (m == 0xFF) return put(&mtcr, d, 0, 0);
        if (m && !(m & (m - 1))) return put(&mtcrf, d, 0, 0, 0, uint32_t(__builtin_clz(m) - 24));
        return false;
    }
    case 339: { const uint32_t n = a | b << 5; return n == 8 ? put(&mflr, d, 0, 0) : n == 9 ? put(&mfctr, d, 0, 0) : put(&mfspr, d, 0, 0, op, n >> 4 & 1); }
    case 371: return put(&mfspr, d, 0, 0, op, 0);
    case 20: return put(&lwarx, d, z, b, op); case 150: return put(&stwcx, d, z, b, op);
    case 54: case 86: return put(&touch, 0, z, b, op);
    case 534: return put(&lwbrx, d, z, b, op); case 662: return put(&stwbrx, d, z, b, op);
    case 467: { const uint32_t n = a | b << 5; return n == 8 ? put(&mtlr, d, 0, 0) : n == 9 ? put(&mtctr, d, 0, 0) : false; }
#define LX(n, SZ, SG) case n: return put(&load<INDEX, SZ, SG, false>, d, z, b); case n + 32: return put(&load<INDEX, SZ, SG, true>, d, a, b);
#define SX(n, SZ) case n: return put(&store<INDEX, SZ, false>, d, z, b); case n + 32: return put(&store<INDEX, SZ, true>, d, a, b);
    LX(23, 4, false) LX(87, 1, false) LX(279, 2, false) LX(343, 2, true) SX(151, 4) SX(215, 1) SX(407, 2)
#define FX(n, F, SZ) case n: return fp && put(&F<INDEX, SZ, false>, d, z, b); case n + 32: return fp && put(&F<INDEX, SZ, true>, d, a, b);
    FX(535, fload, 4) FX(599, fload, 8) FX(663, fstore, 4) FX(727, fstore, 8)
    case 1014: return put(&dcbz, d, z, b, op);
    case 246: case 278: case 758: case 598: case 854: return put(&nop, 0, 0, 0);
    default: return false;
    }
}

// ---------------------------------------------------------------- blocks

PpcSteps::PpcSteps(Ppc750& cpu) : c(cpu), buf(1 << 20) {}
PpcSteps::~PpcSteps() { for (auto& b : blocks) delete b.second; }

void PpcSteps::forgetAll() {
    for (auto& b : blocks) delete b.second;
    blocks.clear(); pages.clear(); used = 0; linkFrom = nullptr;
    for (auto& j : jump) j.gen = 0;
    c.event = true;
}

void PpcSteps::unlink(W* at) { at[0] = W(uintptr_t(&Ops::link)); }

// Memory has changed. (The steps themselves stay where they are until everything goes: they may be running.)
void PpcSteps::forget(uint32_t pa, uint32_t len) {
    auto it = pages.find(pa >> 12); if (it == pages.end()) return;
    auto& v = it->second; bool any = false;
    for (size_t i = 0; i < v.size();) {
        Block* b = v[i];
        if (b->pa >= pa + len || b->pa + b->len <= pa) { i++; continue; }
        for (W* l : b->in) unlink(l);
        // its own links may still be listed at others: pointing them at nothing is harmless
        blocks.erase(uint64_t(b->pa) << 32 | b->pc | uint32_t(b->fp)); delete b;
        v[i] = v.back(); v.pop_back(); any = true;
    }
    if (any) { linkFrom = nullptr; for (auto& j : jump) j.gen = 0; c.event = true; }
}

PpcSteps::Block* PpcSteps::find(uint32_t pa) {
    auto it = blocks.find(uint64_t(pa) << 32 | c.pc | uint32_t(bool(c.msr & Ppc750::MSR_FP)));
    return it == blocks.end() ? nullptr : it->second;
}

PpcSteps::Block* PpcSteps::make(uint32_t pa, const uint8_t* page) {
    const size_t need = size_t(blockMax) * 10 + 64;
    if (used + need > buf.size()) forgetAll();
    const bool fp = c.msr & Ppc750::MSR_FP;
    const uint32_t base = c.pc & ~0xFFFu, first = c.pc;
    W* const start = &buf[used]; W* p = start;
    auto fnw = [](Fn f) { return W(uintptr_t(f)); };
    struct Exit { W* at; uint32_t to; int done; };         // a branch taken: where its address goes, how many instructions had run
    std::vector<Exit> exits;
    *p++ = fnw(&Ops::enter); W* head = p++;
    int n = 0; uint32_t at = first; bool open = true;
    W* cmpAt = nullptr;                  // a comparison just made, and which field it set
    auto go = [&](uint32_t to, int refund) {               // the way out to a known address
        const bool near = (to & ~0xFFFu) == base;
        *p++ = fnw(near ? &Ops::link : &Ops::far); *p++ = W(to) | W(uint32_t(refund)) << 32; if (near) *p++ = 0;
    };
    while (open && n < blockMax) {
        const uint32_t op = Ppc750::be32(page + (at & 0xFFC)); n++;
        const uint32_t bo = op >> 21 & 31, bi = op >> 16 & 31;
        W* const cmpWas = cmpAt; cmpAt = nullptr;
        switch (op >> 26) {
        case 18: {
            const uint32_t to = (op & 2 ? 0 : at) + uint32_t(int32_t(op << 6) >> 6 & ~3);
            if (op & 1) { *p++ = fnw(&Ops::setLr); *p++ = word(0, 0, 0, at, 0, at + 4); }
            go(to, 0); open = false; break;
        }
        case 16: {
            const uint32_t to = (op & 2 ? 0 : at) + uint32_t(int32_t(int16_t(op & 0xFFFC)));
            if (op & 1) { *p++ = fnw(&Ops::setLr); *p++ = word(0, 0, 0, at, 0, at + 4); }
            if ((bo & 20) == 20) { go(to, 0); open = false; break; }
            const uint32_t bit = 8u >> (bi & 3), field = bi >> 2; const bool sense = bo & 8;
            if ((bo & 20) == 4) {
                bool joined = false;
                if (cmpWas && !(op & 1) && (cmpWas[1] >> 28 & 15) == field) {
                    // the comparison and the branch in one
                    static const Fn FROM[4] = { &Ops::cmp<true, true>, &Ops::cmp<false, true>, &Ops::cmp<true, false>, &Ops::cmp<false, false> };
                    static const Fn TO[4][2] = { { &Ops::cmpBr<true, true, false>, &Ops::cmpBr<true, true, true> }, { &Ops::cmpBr<false, true, false>, &Ops::cmpBr<false, true, true> },
                                                 { &Ops::cmpBr<true, false, false>, &Ops::cmpBr<true, false, true> }, { &Ops::cmpBr<false, false, false>, &Ops::cmpBr<false, false, true> } };
                    for (int i = 0; i < 4 && !joined; i++) if (cmpWas[0] == fnw(FROM[i])) { cmpWas[0] = fnw(TO[i][sense]); cmpWas[1] |= bit; joined = true; }
                }
                if (!joined) { *p++ = fnw(sense ? &Ops::crBr<true> : &Ops::crBr<false>); *p++ = word(bit, 0, 0, at, field, 0); }
            } else if ((bo & 20) == 16) { *p++ = fnw(bo & 2 ? &Ops::bdz : &Ops::bdnz); *p++ = word(0, 0, 0, at, 0, 0); }
            else { *p++ = fnw(&Ops::bcAny); *p++ = word(bo, bi, 0, at, 0, 0); }
            exits.push_back({ p, to, n }); *p++ = 0;
            break;
        }
        case 19: {
            const uint32_t xo = op >> 1 & 0x3FF;
            if ((xo == 16 || xo == 528) && (bo & 20) == 20) {
                *p++ = fnw(xo == 16 ? (op & 1 ? &Ops::blrl : &Ops::blr) : (op & 1 ? &Ops::bctrl : &Ops::bctr)); *p++ = word(0, 0, 0, at, 0, at + 4); open = false; break;
            }
            if (xo == 16 && !(op & 1)) { *p++ = fnw(&Ops::bclr); *p++ = word(bo, bi, 0, at, 0, uint32_t(-n)); break; }     // (the refund is filled in below)
        }   // fall through
        default: {
            Fn f; W w;
            if (Ops::choose(op, at, fp, f, w)) { if (op >> 26 == 10 || op >> 26 == 11 || (op >> 26 == 31 && !(op >> 1 & 0x3DF))) cmpAt = p; }
            else {
                f = &Ops::interpret; w = word(0, 0, 0, at, 0, op); fallbacks++;
                if (op >> 26 == 17 || (op >> 26 == 19 && (op >> 1 & 0x3FF) != 0) || (op >> 26 == 31 && (op >> 1 & 0x3FF) == 146)) open = false;     // sc, rfi, mtmsr and the like
            }
            *p++ = fnw(f); *p++ = w; break;
        }
        }
        at += 4;
        if (!(at & 0xFFF)) break;
    }
    if (open) go(at, 0);
    else if (p[-2] == fnw(&Ops::interpret)) go(at, 0);
    *head = W(first) | W(uint32_t(n)) << 32;
    for (auto& e : exits) { *e.at = W(uintptr_t(p)); go(e.to, n - e.done); }
    for (W* q = start; q < p; q++) if (*q == fnw(&Ops::bclr)) q[1] += W(uint32_t(n)) << 32;
    Block* b = new Block{ pa, first, at - first, fp, start, {} };
    used = size_t(p - buf.data()); made++;
    blocks[uint64_t(pa) << 32 | first | uint32_t(fp)] = b; pages[pa >> 12].push_back(b);
    return b;
}

void PpcSteps::run(const uint8_t* page, int stop) {
    c.stopAt = stop;
    while (c.left > stop && !c.event) {
        // the block's identity is its physical address: where the page of memory is
        uint32_t pa = c.itlbPhys(c.pc);
        W* const from = linkFrom; linkFrom = nullptr;
        Block* b = find(pa);
        if (!b) { const uint64_t m = made; b = make(pa, page); if (used < size_t(b->code - buf.data()) + 1 || m + 1 != made) continue; }
        if (from && from != linkFrom && uint32_t(from[1]) == c.pc && from[0] == W(uintptr_t(&Ops::link)) && from >= buf.data() && from < buf.data() + used) {
            from[2] = W(uintptr_t(b->code)); from[0] = W(uintptr_t(&Ops::linked)); b->in.push_back(from);
        }
        Jump& j = jump[c.pc >> 2 & ((1u << JUMP_BITS) - 1)];
        j.pc = c.pc; j.gen = c.mapGen; j.mode = c.msr; j.code = b->code;
        c.curPage = c.pc & ~0xFFFu; c.event = false;
#ifdef PS_TAIL
        reinterpret_cast<Fn>(uintptr_t(*b->code))(&c, b->code);
#else
        for (const W* p = b->code; p;) p = reinterpret_cast<Fn>(uintptr_t(*p))(&c, p);
#endif
        if (c.event || c.left <= stop) break;
        page = c.fetchPage(c.pc); if (!page) { c.pc = c.npc; break; }
    }
    linkFrom = nullptr;
}
