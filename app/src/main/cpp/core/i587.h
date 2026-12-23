// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Pentium's floating-point unit and the MMX registers it shares.
//
// Registers are held as doubles, computed with the host's own double
// arithmetic when that gives what a program can expect (rounding to nearest,
// an ordinary result), and as exact 80-bit values, computed with whole
// numbers (f80.cpp), otherwise. Every host behaves alike: the host's 80-bit
// type is never used.
//
// How translated code may use X87State directly (all indexes are PHYSICAL
// registers, (top + i) & 7):
//   * Only when mmx is 0. If it is 1, call I587::leaveMmx() first.
//   * tag[p] says what register p holds:
//       0            the value is the double st[p]; man/se are stale
//       KIND_EXACT   the value is se[p]:man[p]; st[p] is the nearest double
//       KIND_MMX     only while mmx is 1: man[p] is the value, exponent all
//                    ones; st[p] and se[p] are stale
//       | EMPTY      the register is empty (the low bits still say what it holds)
//     so one compare of the byte with 0 checks "there, and a plain double",
//     and writing a result is a store to st[p] and a zero byte to tag[p].
//     Popping sets bit 7 (storing 0x80 is right after a plain double).
//   * fast is 1 when add/sub/mul/div/sqrt may be done as plain doubles in the
//     host's round-to-nearest mode, 2 when the result must then be rounded to
//     24 bits (cvtsd2ss/cvtss2sd is near enough within float's range), 0 when
//     the interpreter must do it. A result that is zero from non-zero
//     operands, denormal, infinite or NaN needs exceptions or the wider range:
//     call the interpreter instead of storing it. If masked is also 1 no
//     instruction can trap, so skipping that check costs only sticky flags.
//   * The fast path does not record PE (inexact) nor C1's rounding direction.
//   * sw does not hold TOP: it is in top. C0-C3 are bits 8, 9, 10, 14 of sw.
//   * After changing cw or sw's exception bits call I587::updateMode().
// MMX: with mmx 1, an instruction works on man[] alone and stores KIND_MMX in
// tag[] for a register it writes. With mmx 0 call I587::enterMmx() first (it
// makes man[] true, TOP 0 and all registers valid).
#pragma once
#include "f80.h"
#include "stateio.h"
#include <cstddef>
#include <cstdint>

class CpuX86;

struct X87State {
    enum : uint8_t { KIND_EXACT = 1, KIND_MMX = 2, EMPTY = 0x80 };
    double st[8];                        // +0
    uint64_t man[8];                     // +64   MM0-MM7 while mmx is 1
    uint16_t se[8];                      // +128
    uint8_t tag[8];                      // +144
    int32_t top;                         // +152
    uint16_t cw, sw;                     // +156, +158 (sw without TOP)
    uint8_t mmx;                         // +160
    uint8_t fast;                        // +161
    uint8_t masked;                      // +162  all six exceptions masked and none pending
    uint8_t errorSignalled;              // +163  FERR# given for the pending error
    uint32_t fip, fdp;                   // +164, +168
    uint16_t fcs, fds, fop;              // +172, +174, +176
};
static_assert(offsetof(X87State, man) == 64 && offsetof(X87State, se) == 128 && offsetof(X87State, tag) == 144
              && offsetof(X87State, top) == 152 && offsetof(X87State, cw) == 156 && offsetof(X87State, sw) == 158
              && offsetof(X87State, mmx) == 160 && offsetof(X87State, fast) == 161 && offsetof(X87State, fop) == 176,
              "translated code uses these offsets");

class I587 {
public:
    I587(CpuX86* c, X87State& state) : cpu(c), s(state) { reset(); }
    void reset();                        // power-on
    void init();                         // FNINIT: the registers keep their contents
    // Execute an ESC instruction (D8-DF) whose ModR/M byte (and effective
    // address, for memory forms) the CPU has decoded. Checks no CR0 bits.
    void exec(uint8_t op, uint8_t modrm);
    // FWAIT and the MMX instructions: report a pending unmasked exception.
    void wait() { if (s.sw & 0x80) pending(); }
    void enterMmx();
    void leaveMmx();
    void emms();
    void updateMode();                   // fast, masked and ES from cw and sw

    F80 get(int phys) const;             // a register's exact value
    void set(int phys, F80 v);           // and marks it there (not empty)
    uint16_t tagWord() const;            // the full 16-bit form
    uint16_t statusWord() const { return uint16_t((s.sw & ~0x3800) | ((s.top & 7) << 11)); }
    // Do all 64-bit precision arithmetic exactly, as the hardware (slower);
    // off, results that aren't short are rounded to 53 bits.
    bool exact = false;
    void serialize(StateIO& io);

private:
    CpuX86* cpu;
    X87State& s;

    struct Val { double d; F80 x; bool plain; };
    int phys(int i) const { return (s.top + i) & 7; }
    bool empty(int i) const { return (s.tag[phys(i)] & X87State::EMPTY) != 0; }
    void setPlain(int p, double d) { s.st[p] = d; s.tag[p] = 0; }
    void pop() { s.tag[s.top & 7] |= X87State::EMPTY; s.top = (s.top + 1) & 7; }
    void pending();
    bool raise(uint16_t flags);          // false if one of them is unmasked
    bool stackFault(bool overflow);      // true if masked (go on with a NaN)
    bool pushRoom();                     // is there a free register to push to?
    void pushVal(const Val& v);
    Val reg(int i) const;
    static F80 wide(const Val& v) { return v.plain ? f80FromF64(f64Bits(v.d)) : v.x; }
    bool loadMem(int kind, Val& v);      // 0 m32real 1 m32int 2 m64real 3 m16int
    bool arith(int op, int dst, const Val& a, const Val& b);
    bool compare(const Val& a, const Val& b, bool quiet);   // false: unmasked, nothing set
    bool finishMath(int dst, const F80& r, const F80Ctx& c);
    bool storeReal(bool dbl);
    bool storeInt(int bytes);
    F80 load80(uint32_t off);
    void store80(uint32_t off, const F80& v);
    void storeEnv();
    void loadEnv();
    void fxam();
    void trig(uint8_t modrm);
    void group9(uint8_t modrm);
    void setEmptyNan(int p) { set(p, f80Indefinite()); }
};
