// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// x86-64 assembler for the Pentium translator (x86jit.cpp): the small set of
// three-operand operations the code generator is written in.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

class AsmHost {
public:
    typedef int Reg;
    // Scratch registers. T1 (rcx) also holds variable shift counts.
    static constexpr Reg T0 = 0, T1 = 1, T2 = 2, T3 = 7;
    static constexpr Reg BASE = 5;                    // rbp: the CPU object
    static constexpr Reg CCD = 3, CCS = 6;            // rbx, rsi: lazy flags' result and source
    static Reg guest(int i) { return 8 + i; }         // r8-r15
#ifdef _WIN32
    static constexpr Reg A0 = 1, A1 = 2, A2 = 8, A3 = 9;
    static constexpr int SHADOW = 32;
#else
    static constexpr Reg A0 = 7, A1 = 6, A2 = 2, A3 = 1;
    static constexpr int SHADOW = 0;
#endif
    enum Cond { EQ = 4, NE = 5, ULT = 2, UGE = 3, ULE = 6, UGT = 7, SLT = 12, SGE = 13, SLE = 14, SGT = 15 };
    static Cond invert(Cond c) { return Cond(c ^ 1); }

    uint8_t* p = nullptr;
    struct Label { uint8_t* at = nullptr; std::vector<uint8_t*> refs; };

    void b(uint8_t v) { *p++ = v; }
    void d(uint32_t v) { memcpy(p, &v, 4); p += 4; }
    void q(uint64_t v) { memcpy(p, &v, 8); p += 8; }

    void bind(Label& l) { l.at = p; for (uint8_t* r : l.refs) patch32(r, p); l.refs.clear(); }
    static void patch32(uint8_t* site, const uint8_t* to) { int32_t rel = int32_t(to - (site + 4)); memcpy(site, &rel, 4); }
    void ref(Label& l) { if (l.at) { d(uint32_t(int32_t(l.at - (p + 4)))); } else { l.refs.push_back(p); d(0); } }
    void jmp(Label& l) { b(0xE9); ref(l); }
    void jcc(Cond c, Label& l) { b(0x0F); b(uint8_t(0x80 | c)); ref(l); }
    // A jump that can be pointed elsewhere later: returns its site.
    uint8_t* jmpPatchable(const uint8_t* to) { b(0xE9); uint8_t* s = p; d(0); patch32(s, to); return s; }
    static void patchJump(uint8_t* site, const uint8_t* to) { patch32(site, to); }
    void jmpAbs(const uint8_t* to) { b(0xE9); p += 4; patch32(p - 4, to); }
    void callAbs(const uint8_t* to) { b(0xE8); p += 4; patch32(p - 4, to); }
    void ret() { b(0xC3); }
    void jmpReg(Reg r) { rex(0, 0, r, false); b(0xFF); b(uint8_t(0xE0 | (r & 7))); }
    static void flushCache(uint8_t*, uint8_t*) {}

    // ---- encoding helpers
    void rex(bool w, Reg r, Reg rm, bool force) { uint8_t v = uint8_t(0x40 | (w << 3) | ((r >> 3) << 2) | (rm >> 3)); if (v != 0x40 || force) b(v); }
    void rexx(bool w, Reg r, Reg idx, Reg base, bool force) { uint8_t v = uint8_t(0x40 | (w << 3) | ((r >> 3) << 2) | ((idx >> 3) << 1) | (base >> 3)); if (v != 0x40 || force) b(v); }
    void rr(uint8_t op, Reg r, Reg rm, bool w = false) { rex(w, r, rm, false); b(op); b(uint8_t(0xC0 | ((r & 7) << 3) | (rm & 7))); }
    void rr0F(uint8_t op, Reg r, Reg rm, bool force = false, bool w = false) { rex(w, r, rm, force); b(0x0F); b(op); b(uint8_t(0xC0 | ((r & 7) << 3) | (rm & 7))); }
    void modBase(Reg r, int32_t off) {                  // [rbp+off]
        if (off >= -128 && off < 128) { b(uint8_t(0x45 | ((r & 7) << 3))); b(uint8_t(off)); }
        else { b(uint8_t(0x85 | ((r & 7) << 3))); d(uint32_t(off)); }
    }

    // ---- moves
    void mov(Reg dd, Reg s) { if (dd != s) rr(0x8B, dd, s); }
    void movp(Reg dd, Reg s) { if (dd != s) rr(0x8B, dd, s, true); }
    void movi(Reg dd, uint32_t v) { if (!v) { rr(0x33, dd, dd); return; } rex(0, 0, dd, false); b(uint8_t(0xB8 | (dd & 7))); d(v); }
    void movk(Reg dd, uint32_t v) { rex(0, 0, dd, false); b(uint8_t(0xB8 | (dd & 7))); d(v); }   // leaves the host flags alone
    void movip(Reg dd, uint64_t v) { rex(1, 0, dd, false); b(uint8_t(0xB8 | (dd & 7))); q(v); }
    void uxtb(Reg dd, Reg s) { rr0F(0xB6, dd, s, true); }
    void uxth(Reg dd, Reg s) { rr0F(0xB7, dd, s); }
    void sxtb(Reg dd, Reg s) { rr0F(0xBE, dd, s, true); }
    void sxth(Reg dd, Reg s) { rr0F(0xBF, dd, s); }
    void ubfx8(Reg dd, Reg s) { mov(dd, s); shri(dd, dd, 8); uxtb(dd, dd); }     // bits 8-15
    // Insert the low 8 or 16 bits of s (which may hold rubbish above) into dd.
    void ins8(Reg dd, Reg s) { rex(0, s, dd, true); b(0x88); b(uint8_t(0xC0 | ((s & 7) << 3) | (dd & 7))); }
    void ins8h(Reg dd, Reg s) { ror(dd, 8); ins8(dd, s); ror(dd, 24); }          // bits 8-15 (dd and s differ)
    void ins16(Reg dd, Reg s) { b(0x66); rr(0x89, s, dd); }

    // ---- arithmetic (32-bit)
    void op3(uint8_t op, bool comm, Reg dd, Reg a, Reg bb) {
        if (dd == a) { rr(op, dd, bb); return; }
        if (dd == bb) {
            if (comm) { rr(op, dd, a); return; }
            // dd = a - dd
            neg(dd); rr(0x03, dd, a); return;
        }
        mov(dd, a); rr(op, dd, bb);
    }
    void add(Reg dd, Reg a, Reg bb) {
        if (dd != a && dd != bb && true) { leaBI(dd, a, bb, 0, 0); return; }
        op3(0x03, true, dd, a, bb);
    }
    void sub(Reg dd, Reg a, Reg bb) { op3(0x2B, false, dd, a, bb); }
    void and_(Reg dd, Reg a, Reg bb) { op3(0x23, true, dd, a, bb); }
    void or_(Reg dd, Reg a, Reg bb) { op3(0x0B, true, dd, a, bb); }
    void xor_(Reg dd, Reg a, Reg bb) { op3(0x33, true, dd, a, bb); }
    void opi(int ext, Reg dd, uint32_t v, bool w = false) {
        rex(w, 0, dd, false);
        if (int32_t(v) >= -128 && int32_t(v) < 128) { b(0x83); b(uint8_t(0xC0 | (ext << 3) | (dd & 7))); b(uint8_t(v)); }
        else { b(0x81); b(uint8_t(0xC0 | (ext << 3) | (dd & 7))); d(v); }
    }
    void addi(Reg dd, Reg a, uint32_t v) { if (!v) { mov(dd, a); return; } if (dd == a) opi(0, dd, v); else leaBI(dd, a, -1, 0, v); }
    void subi(Reg dd, Reg a, uint32_t v) { addi(dd, a, 0u - v); }
    void andi(Reg dd, Reg a, uint32_t v) { if (v == 0xFF) { uxtb(dd, a); return; } if (v == 0xFFFF) { uxth(dd, a); return; } mov(dd, a); if (v != 0xFFFFFFFFu) opi(4, dd, v); }
    void ori(Reg dd, Reg a, uint32_t v) { mov(dd, a); opi(1, dd, v); }
    void xori(Reg dd, Reg a, uint32_t v) { mov(dd, a); opi(6, dd, v); }
    void neg(Reg dd) { rex(0, 0, dd, false); b(0xF7); b(uint8_t(0xD8 | (dd & 7))); }
    void not_(Reg dd) { rex(0, 0, dd, false); b(0xF7); b(uint8_t(0xD0 | (dd & 7))); }
    void sh(int ext, Reg dd, int n) { if (!n) return; rex(0, 0, dd, false); b(0xC1); b(uint8_t(0xC0 | (ext << 3) | (dd & 7))); b(uint8_t(n)); }
    void shli(Reg dd, Reg a, int n) { mov(dd, a); sh(4, dd, n); }
    void shri(Reg dd, Reg a, int n) { mov(dd, a); sh(5, dd, n); }
    void sari(Reg dd, Reg a, int n) { mov(dd, a); sh(7, dd, n); }
    void rori(Reg dd, Reg a, int n) { mov(dd, a); sh(1, dd, n); }
    void ror(Reg dd, int n) { sh(1, dd, n); }
    // Shift by T1 & 31 (dd must not be T1).
    void shv(int ext, Reg dd, Reg a) { mov(dd, a); rex(0, 0, dd, false); b(0xD3); b(uint8_t(0xC0 | (ext << 3) | (dd & 7))); }
    void shlv(Reg dd, Reg a) { shv(4, dd, a); }
    void shrv(Reg dd, Reg a) { shv(5, dd, a); }
    void sarv(Reg dd, Reg a) { shv(7, dd, a); }
    void rorv(Reg dd, Reg a) { shv(1, dd, a); }
    void mul(Reg dd, Reg a, Reg bb) { if (dd == bb) { rr0F(0xAF, dd, a); return; } mov(dd, a); rr0F(0xAF, dd, bb); }
    // T0 = low half, T2 = high half of T0 * s
    void mulWide(Reg s, bool sgn) { rex(0, 0, s, false); b(0xF7); b(uint8_t((sgn ? 0xE8 : 0xE0) | (s & 7))); }
    void bswap(Reg dd) { rex(0, 0, dd, false); b(0x0F); b(uint8_t(0xC8 | (dd & 7))); }
    void ctz(Reg dd, Reg s) { rr0F(0xBC, dd, s); }          // s != 0
    void bsr(Reg dd, Reg s) { rr0F(0xBD, dd, s); }          // index of the top bit, s != 0
    // dd = base + (index << scale) + disp; base or index may be -1
    void leaBI(Reg dd, Reg base, Reg idx, int scale, uint32_t disp) {
        if (base < 0 && idx < 0) { movi(dd, disp); return; }
        if (idx < 0) {
            rexx(false, dd, 0, base, false); b(0x8D);
            bool s8 = int32_t(disp) >= -128 && int32_t(disp) < 128;
            uint8_t mod = s8 ? 0x40 : 0x80;
            b(uint8_t(mod | ((dd & 7) << 3) | (base & 7)));
            if ((base & 7) == 4) b(0x24);
            if (s8) b(uint8_t(disp)); else d(disp);
            return;
        }
        rexx(false, dd, idx, base < 0 ? 0 : base, false); b(0x8D);
        if (base < 0) { b(uint8_t(0x04 | ((dd & 7) << 3))); b(uint8_t((scale << 6) | ((idx & 7) << 3) | 5)); d(disp); return; }
        bool s8 = int32_t(disp) >= -128 && int32_t(disp) < 128;
        uint8_t mod = (disp == 0 && (base & 7) != 5) ? 0 : s8 ? 0x40 : 0x80;
        b(uint8_t(mod | ((dd & 7) << 3) | 4)); b(uint8_t((scale << 6) | ((idx & 7) << 3) | (base & 7)));
        if (mod == 0x40) b(uint8_t(disp)); else if (mod == 0x80) d(disp);
    }

    // ---- state (relative to BASE)
    void ld32(Reg dd, int32_t off) { rex(0, dd, 5, false); b(0x8B); modBase(dd, off); }
    void st32(int32_t off, Reg s) { rex(0, s, 5, false); b(0x89); modBase(s, off); }
    void ldp(Reg dd, int32_t off) { rex(1, dd, 5, false); b(0x8B); modBase(dd, off); }
    void ld32abs(Reg dd, const void* at) { movip(dd, uint64_t(uintptr_t(at))); rex(0, dd, dd, false); b(0x8B); b(uint8_t(((dd & 7) << 3) | (dd & 7))); }   // (rax, rcx, rdx, rdi, r8-r11, r14, r15)
    void sti32(int32_t off, uint32_t v) { b(0xC7); modBase(0, off); d(v); }
    void addm(Reg dd, int32_t off) { rex(0, dd, 5, false); b(0x03); modBase(dd, off); }
    void ori32m(int32_t off, uint32_t v) { b(0x81); modBase(1, off); d(v); }
    void andi32m(int32_t off, uint32_t v) { b(0x81); modBase(4, off); d(v); }
    // Take n clocks from the counter at off; jump to l when it goes below zero.
    void charge(int32_t off, uint32_t n, Label& l) { b(0x81); modBase(5, off); d(n); jcc(Cond(8), l); }

    // ---- compare and branch / set
    void cmp(Reg a, Reg bb) { rr(0x3B, a, bb); }
    void cmpi(Reg a, uint32_t v) { if (!v) rr(0x85, a, a); else opi(7, a, v); }
    void cbr(Cond c, Reg a, Reg bb, Label& l) { cmp(a, bb); jcc(c, l); }
    void cbri(Cond c, Reg a, uint32_t v, Label& l) { cmpi(a, v); jcc(c, l); }
    void tsti(Reg a, uint32_t v) { rex(0, 0, a, false); b(0xF7); b(uint8_t(0xC0 | (a & 7))); d(v); }
    void tbr(bool nz, Reg a, uint32_t mask, Label& l) { tsti(a, mask); jcc(nz ? NE : EQ, l); }
    void setc(Cond c, Reg dd) { rex(0, 0, dd, true); b(0x0F); b(uint8_t(0x90 | c)); b(uint8_t(0xC0 | (dd & 7))); uxtb(dd, dd); }
    void cset(Cond c, Reg dd, Reg a, Reg bb) { cmp(a, bb); setc(c, dd); }
    void cseti(Cond c, Reg dd, Reg a, uint32_t v) { cmpi(a, v); setc(c, dd); }
    void cbz64(Reg r, Label& l) { rr(0x85, r, r, true); jcc(EQ, l); }
    // cmp [BASE+off], v; branch
    void cbrm(Cond c, int32_t off, uint32_t v, Label& l) { b(0x81); modBase(7, off); d(v); jcc(c, l); }

    // ---- guest memory. The address (linear) is in T0; T1 and T2 are used.
    // Leaves T1 = host pointer adjustment and jumps to `miss` unless the
    // translated page's tag at tagOff matches. T0 is kept.
    void probe(int sz, int32_t tlbOff, int tagOff, int idxBits, Label& miss) {
        mov(T1, T0); shri(T1, T1, 12 - 4); opi(4, T1, ((1u << idxBits) - 1) << 4);
        if (sz == 1) mov(T2, T0); else leaBI(T2, T0, -1, 0, uint32_t(sz - 1));
        opi(4, T2, 0xFFFFF000u);
        // cmp edx, [rbp + rcx + tlbOff + tagOff]
        b(0x3B); b(uint8_t(0x84 | (T2 << 3))); b(uint8_t((T1 << 3) | BASE)); d(uint32_t(tlbOff + tagOff));
        jcc(NE, miss);
        // mov rcx, [rbp + rcx + tlbOff + 8]
        b(0x48); b(0x8B); b(uint8_t(0x84 | (T1 << 3))); b(uint8_t((T1 << 3) | BASE)); d(uint32_t(tlbOff + 8));
    }
    void sib0(Reg r) { b(uint8_t(0x04 | ((r & 7) << 3))); b(uint8_t((T0 << 3) | T1)); }     // [rcx + rax]
    void hload(int sz, Reg dd) {                        // zero-extending
        if (sz == 1) { rex(0, dd, 0, false); b(0x0F); b(0xB6); }
        else if (sz == 2) { rex(0, dd, 0, false); b(0x0F); b(0xB7); }
        else { rex(0, dd, 0, false); b(0x8B); }
        sib0(dd);
    }
    void hstore(int sz, Reg s) {
        if (sz == 2) b(0x66);
        rex(0, s, 0, sz == 1);
        b(sz == 1 ? 0x88 : 0x89);
        sib0(s);
    }
    // Scalar floating point and MMX values: x0-x3 are xmm0-xmm3.
    void fhload(int sz, int x) { b(sz == 8 ? 0xF2 : 0xF3); b(0x0F); b(0x10); sib0(x); }
    void fhstore(int sz, int x) { b(sz == 8 ? 0xF2 : 0xF3); b(0x0F); b(0x11); sib0(x); }
    // One byte of state
    void stb(int32_t off, uint8_t v) { b(0xC6); modBase(0, off); b(v); }
    void cbrb(Cond c, int32_t off, uint8_t v, Label& l) { b(0x80); modBase(7, off); b(v); jcc(c, l); }
    void tbrb(bool nz, int32_t off, uint8_t mask, Label& l) { b(0xF6); modBase(0, off); b(mask); jcc(nz ? NE : EQ, l); }
    // Doubles in xmm registers. farith: 0 add, 1 mul, 2 sub, 3 div (d = a op b, d != b)
    void xrr(uint8_t pre, uint8_t op, int r, int rm) { if (pre) b(pre); b(0x0F); b(op); b(uint8_t(0xC0 | (r << 3) | rm)); }
    void fmov(int d, int s) { if (d != s) xrr(0, 0x28, d, s); }
    void farith(int o, int d, int x, int y) { static const uint8_t OP[4] = { 0x58, 0x59, 0x5C, 0x5E }; fmov(d, x); xrr(0xF2, OP[o], d, y); }
    void fsqrt(int d, int s) { xrr(0xF2, 0x51, d, s); }
    void fcvtds(int d, int s) { xrr(0xF2, 0x5A, d, s); }      // double to single
    void fcvtsd(int d, int s) { xrr(0xF3, 0x5A, d, s); }      // single to double
    void ficvt(int d, Reg s) { b(0xF2); rex(0, d, s, false); b(0x0F); b(0x2A); b(uint8_t(0xC0 | (d << 3) | (s & 7))); }
    void fgets(Reg d, int x) { b(0x66); rex(0, x, d, false); b(0x0F); b(0x7E); b(uint8_t(0xC0 | (x << 3) | (d & 7))); }     // single's bits
    void fputs(int x, Reg s) { b(0x66); rex(0, x, s, false); b(0x0F); b(0x6E); b(uint8_t(0xC0 | (x << 3) | (s & 7))); }
    // To l unless x is a normal number (uses T2).
    void fnormal(int x, Label& l) {
        b(0x66); b(0x48); b(0x0F); b(0x7E); b(uint8_t(0xC0 | (x << 3) | T2));          // movq rdx, x
        b(0x48); b(0xC1); b(0xEA); b(52);                                             // shr rdx, 52
        opi(4, T2, 0x7FF); opi(5, T2, 1); opi(7, T2, 0x7FE); jcc(UGE, l);
    }
    // To l if x is zero (NaN isn't); uses x3.
    void fzero(int x, Label& l) { xrr(0, 0x57, 3, 3); xrr(0x66, 0x2E, x, 3); b(0x7A); b(6); jcc(EQ, l); }
    // Round to a 32-bit integer (nearest or towards zero); to l if it doesn't fit.
    void ftoi(Reg d, int x, bool trunc, Label& l) { b(0xF2); rex(0, d, x, false); b(0x0F); b(trunc ? 0x2C : 0x2D); b(uint8_t(0xC0 | ((d & 7) << 3) | x)); cmpi(d, 0x80000000u); jcc(EQ, l); }
    // lt and eq = 1 when x < y, x = y; to l if they can't be compared.
    void fcmpset(int x, int y, Reg lt, Reg eq, Label& l) { xrr(0x66, 0x2E, x, y); jcc(Cond(10), l); setc(ULT, lt); setc(EQ, eq); }
    // MMX operations on the low 64 bits: d = a op b (d is neither), or false.
    static constexpr bool MMX_SHIFTS = true;
    bool mmxOp(uint8_t op, int d, int x, int y) {
        fmov(d, x);
        if (op >= 0x68 && op <= 0x6A) { xrr(0x66, uint8_t(op - 8), d, y); b(0x66); b(0x0F); b(0x73); b(uint8_t(0xC0 | (3 << 3) | d)); b(8); return true; }   // high halves
        if (op == 0x63 || op == 0x67 || op == 0x6B) { xrr(0x66, 0x6C, d, y); xrr(0x66, op, d, d); return true; }
        xrr(0x66, op, d, y); return true;
    }
    void mmxShift(uint8_t op, int r, int d, int n) { b(0x66); b(0x0F); b(op); b(uint8_t(0xC0 | (r << 3) | d)); b(uint8_t(n)); }
    void fld(int x, int32_t off) { b(0xF2); b(0x0F); b(0x10); modBase(x, off); }
    void fst(int32_t off, int x) { b(0xF2); b(0x0F); b(0x11); modBase(x, off); }

    // ---- calls out: fn(BASE, T0, T1-as-given...). Used by the stubs only.
    void callFn(const void* fn) { movip(0, uint64_t(uintptr_t(fn))); b(0xFF); b(0xD0); }
    void pushr(Reg r) { rex(0, 0, r, false); b(uint8_t(0x50 | (r & 7))); }
    void popr(Reg r) { rex(0, 0, r, false); b(uint8_t(0x58 | (r & 7))); }
    void subsp(int n) { b(0x48); b(0x81); b(0xEC); d(uint32_t(n)); }
    void addsp(int n) { b(0x48); b(0x81); b(0xC4); d(uint32_t(n)); }
};
