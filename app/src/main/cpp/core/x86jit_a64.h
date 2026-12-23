// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// ARM64 assembler for the Pentium translator (x86jit.cpp): the same set of
// operations as x86jit_x64.h.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
#if defined(__APPLE__)
#include <libkern/OSCacheControl.h>
#endif

class AsmHost {
public:
    typedef int Reg;
    static constexpr Reg T0 = 0, T1 = 1, T2 = 2, T3 = 3;
    static constexpr Reg BASE = 19;                   // x19: the CPU object
    static constexpr Reg CCD = 14, CCS = 15;          // lazy flags' result and source
    static constexpr Reg TLB = 28;                    // x28: this privilege level's page table
    static Reg guest(int i) { return 20 + i; }        // w20-w27
    static constexpr Reg A0 = 0, A1 = 1, A2 = 2, A3 = 3;
    static constexpr int SHADOW = 0;
    static constexpr Reg I0 = 9, I1 = 10, I2 = 11;    // the assembler's own scratch
    enum Cond { EQ = 0, NE = 1, ULT = 3, UGE = 2, ULE = 9, UGT = 8, SLT = 11, SGE = 10, SLE = 13, SGT = 12 };
    static Cond invert(Cond c) { return Cond(c ^ 1); }

    uint8_t* p = nullptr;
    struct Label { uint8_t* at = nullptr; std::vector<uint8_t*> refs; };

    void w(uint32_t v) { memcpy(p, &v, 4); p += 4; }
    void bind(Label& l) { l.at = p; for (uint8_t* r : l.refs) fix(r, p); l.refs.clear(); }
    static void fix(uint8_t* site, const uint8_t* to) {
        uint32_t i; memcpy(&i, site, 4);
        int64_t rel = (to - site) >> 2;
        if ((i & 0x7C000000u) == 0x14000000u) i = (i & 0xFC000000u) | (uint32_t(rel) & 0x03FFFFFFu);
        else if ((i & 0x7E000000u) == 0x36000000u) i = (i & ~(0x3FFFu << 5)) | ((uint32_t(rel) & 0x3FFFu) << 5);   // TBZ/TBNZ
        else i = (i & ~(0x7FFFFu << 5)) | ((uint32_t(rel) & 0x7FFFFu) << 5);                                          // B.cond, CBZ
        memcpy(site, &i, 4);
    }
    void ref(Label& l) { if (l.at) fix(p - 4, l.at); else l.refs.push_back(p - 4); }
    void jmp(Label& l) { w(0x14000000u); ref(l); }
    void jcc(Cond c, Label& l) { w(0x54000000u | c); ref(l); }
    uint8_t* jmpPatchable(const uint8_t* to) { w(0x14000000u); fix(p - 4, to); return p - 4; }
    static void patchJump(uint8_t* site, const uint8_t* to) { fix(site, to); flushCache(site, site + 4); }
    void jmpAbs(const uint8_t* to) { w(0x14000000u); fix(p - 4, to); }
    void callAbs(const uint8_t* to) { w(0x94000000u); fix(p - 4, to); }
    void ret() { w(0xD65F03C0u); }
    void jmpReg(Reg r) { w(0xD61F0000u | (r << 5)); }
    static void flushCache(uint8_t* a, uint8_t* e) {
#if defined(__APPLE__)
        sys_icache_invalidate(a, size_t(e - a));
#else
        __builtin___clear_cache(reinterpret_cast<char*>(a), reinterpret_cast<char*>(e));
#endif
    }

    // ---- moves
    void mov(Reg d, Reg s) { if (d != s) w(0x2A0003E0u | (s << 16) | d); }
    void movp(Reg d, Reg s) { if (d != s) w(0xAA0003E0u | (s << 16) | d); }
    void movi(Reg d, uint32_t v) {
        if (!(v >> 16)) { w(0x52800000u | ((v & 0xFFFF) << 5) | d); return; }
        if (!(~v >> 16)) { w(0x12800000u | ((~v & 0xFFFF) << 5) | d); return; }
        if (!(v & 0xFFFF)) { w(0x52A00000u | ((v >> 16) << 5) | d); return; }
        w(0x52800000u | ((v & 0xFFFF) << 5) | d); w(0x72A00000u | ((v >> 16) << 5) | d);
    }
    void movk(Reg d, uint32_t v) { movi(d, v); }
    void movip(Reg d, uint64_t v) {
        w(0xD2800000u | (uint32_t(v & 0xFFFF) << 5) | d);
        for (int i = 1; i < 4; i++) if ((v >> (16 * i)) & 0xFFFF) w(0xF2800000u | (uint32_t(i) << 21) | (uint32_t((v >> (16 * i)) & 0xFFFF) << 5) | d);
    }
    void ubfm(Reg d, Reg n, int immr, int imms) { w(0x53000000u | (immr << 16) | (imms << 10) | (n << 5) | d); }
    void sbfm(Reg d, Reg n, int immr, int imms) { w(0x13000000u | (immr << 16) | (imms << 10) | (n << 5) | d); }
    void bfm(Reg d, Reg n, int immr, int imms) { w(0x33000000u | (immr << 16) | (imms << 10) | (n << 5) | d); }
    void uxtb(Reg d, Reg s) { ubfm(d, s, 0, 7); }
    void uxth(Reg d, Reg s) { ubfm(d, s, 0, 15); }
    void sxtb(Reg d, Reg s) { sbfm(d, s, 0, 7); }
    void sxth(Reg d, Reg s) { sbfm(d, s, 0, 15); }
    void ubfx8(Reg d, Reg s) { ubfm(d, s, 8, 15); }
    void ins8(Reg d, Reg s) { bfm(d, s, 0, 7); }
    void ins8h(Reg d, Reg s) { bfm(d, s, 24, 7); }
    void ins16(Reg d, Reg s) { bfm(d, s, 0, 15); }

    // ---- arithmetic
    void add(Reg d, Reg a, Reg b) { w(0x0B000000u | (b << 16) | (a << 5) | d); }
    void sub(Reg d, Reg a, Reg b) { w(0x4B000000u | (b << 16) | (a << 5) | d); }
    void and_(Reg d, Reg a, Reg b) { w(0x0A000000u | (b << 16) | (a << 5) | d); }
    void or_(Reg d, Reg a, Reg b) { w(0x2A000000u | (b << 16) | (a << 5) | d); }
    void xor_(Reg d, Reg a, Reg b) { w(0x4A000000u | (b << 16) | (a << 5) | d); }
    static bool imm12(uint32_t v, uint32_t& e) { if (v < 4096) { e = v << 10; return true; } if (!(v & 0xFFF) && (v >> 12) < 4096) { e = (1u << 22) | ((v >> 12) << 10); return true; } return false; }
    void addi(Reg d, Reg a, uint32_t v) {
        uint32_t e;
        if (!v) { mov(d, a); return; }
        if (imm12(v, e)) { w(0x11000000u | e | (a << 5) | d); return; }
        if (imm12(0u - v, e)) { w(0x51000000u | e | (a << 5) | d); return; }
        movi(I0, v); add(d, a, I0);
    }
    void subi(Reg d, Reg a, uint32_t v) { addi(d, a, 0u - v); }
    // Logical immediates: a run of ones, perhaps rotated (32-bit element only).
    static bool logImm(uint32_t v, uint32_t& e) {
        if (v == 0 || v == 0xFFFFFFFFu) return false;
        for (int rot = 0; rot < 32; rot++) {
            uint32_t r = rot ? (v << rot) | (v >> (32 - rot)) : v;      // v = ones ROR rot
            if ((r & 1) && !(r & (r + 1))) {
                int n = 0; while (r) { n++; r >>= 1; }
                e = (uint32_t(rot) << 16) | (uint32_t(n - 1) << 10);
                return true;
            }
        }
        return false;
    }
    void logi(uint32_t op, uint32_t regOp, Reg d, Reg a, uint32_t v) {
        uint32_t e;
        if (logImm(v, e)) { w(op | e | (a << 5) | d); return; }
        movi(I0, v); w(regOp | (I0 << 16) | (a << 5) | d);
    }
    void andi(Reg d, Reg a, uint32_t v) { if (v == 0xFFFFFFFFu) { mov(d, a); return; } logi(0x12000000u, 0x0A000000u, d, a, v); }
    void ori(Reg d, Reg a, uint32_t v) { if (!v) { mov(d, a); return; } logi(0x32000000u, 0x2A000000u, d, a, v); }
    void xori(Reg d, Reg a, uint32_t v) { if (!v) { mov(d, a); return; } logi(0x52000000u, 0x4A000000u, d, a, v); }
    void neg(Reg d) { w(0x4B0003E0u | (d << 16) | d); }
    void not_(Reg d) { w(0x2A2003E0u | (d << 16) | d); }
    void shli(Reg d, Reg a, int n) { if (!n) { mov(d, a); return; } ubfm(d, a, 32 - n, 31 - n); }
    void shri(Reg d, Reg a, int n) { if (!n) { mov(d, a); return; } ubfm(d, a, n, 31); }
    void sari(Reg d, Reg a, int n) { if (!n) { mov(d, a); return; } sbfm(d, a, n, 31); }
    void rori(Reg d, Reg a, int n) { if (!n) { mov(d, a); return; } w(0x13800000u | (a << 16) | (n << 10) | (a << 5) | d); }
    void ror(Reg d, int n) { rori(d, d, n); }
    void shv(uint32_t o, Reg d, Reg a) { w(0x1AC02000u | (T1 << 16) | (o << 10) | (a << 5) | d); }
    void shlv(Reg d, Reg a) { shv(0, d, a); }
    void shrv(Reg d, Reg a) { shv(1, d, a); }
    void sarv(Reg d, Reg a) { shv(2, d, a); }
    void rorv(Reg d, Reg a) { shv(3, d, a); }
    void mul(Reg d, Reg a, Reg b) { w(0x1B007C00u | (b << 16) | (a << 5) | d); }
    void mulWide(Reg s, bool sgn) {
        w((sgn ? 0x9B207C00u : 0x9BA07C00u) | (s << 16) | (T0 << 5) | T0);     // x0 = w0 * ws
        w(0xD360FC00u | (T0 << 5) | T2);                                       // lsr x2, x0, #32
        mov32self(T0);
    }
    void mov32self(Reg d) { w(0x2A0003E0u | (d << 16) | d); }                  // clears the top half
    void bswap(Reg d) { w(0x5AC00800u | (d << 5) | d); }
    void ctz(Reg d, Reg s) { w(0x5AC00000u | (s << 5) | d); w(0x5AC01000u | (d << 5) | d); }      // rbit, clz
    void bsr(Reg d, Reg s) { w(0x5AC01000u | (s << 5) | d); xori(d, d, 31); }
    void leaBI(Reg d, Reg base, Reg idx, int scale, uint32_t disp) {
        if (base < 0 && idx < 0) { movi(d, disp); return; }
        if (idx < 0) { addi(d, base, disp); return; }
        if (base < 0) { shli(d, idx, scale); addi(d, d, disp); return; }
        w(0x0B000000u | (idx << 16) | (scale << 10) | (base << 5) | d);        // add d, base, idx, lsl scale
        addi(d, d, disp);
    }

    // ---- state (relative to BASE)
    void mem(uint32_t uimm, uint32_t regoff, int sizeLog, Reg r, int32_t off) {
        if (off >= 0 && !(off & ((1 << sizeLog) - 1)) && (off >> sizeLog) < 4096) { w(uimm | (uint32_t(off >> sizeLog) << 10) | (BASE << 5) | r); return; }
        movip(I1, uint64_t(int64_t(off))); w(regoff | (I1 << 16) | (BASE << 5) | r);
    }
    void ld32(Reg d, int32_t off) { mem(0xB9400000u, 0xB8606800u, 2, d, off); }
    void st32(int32_t off, Reg s) { mem(0xB9000000u, 0xB8206800u, 2, s, off); }
    void ldp(Reg d, int32_t off) { mem(0xF9400000u, 0xF8606800u, 3, d, off); }
    void ld32abs(Reg d, const void* at) { movip(16, uint64_t(uintptr_t(at))); w(0xB9400000u | (16u << 5) | d); }
    void sti32(int32_t off, uint32_t v) { if (!v) { st32(off, 31); return; } movi(I0, v); st32(off, I0); }
    void addm(Reg d, int32_t off) { ld32(I0, off); add(d, d, I0); }
    void ori32m(int32_t off, uint32_t v) { ld32(I2, off); ori(I2, I2, v); st32(off, I2); }
    void andi32m(int32_t off, uint32_t v) { ld32(I2, off); andi(I2, I2, v); st32(off, I2); }
    void charge(int32_t off, uint32_t n, Label& l) {
        ld32(I2, off);
        uint32_t e;
        if (imm12(n, e)) w(0x71000000u | e | (I2 << 5) | I2);                  // subs
        else { movi(I0, n); w(0x6B000000u | (I0 << 16) | (I2 << 5) | I2); }
        st32(off, I2);
        jcc(Cond(4), l);                                                       // mi
    }

    // ---- compare and branch / set
    void cmp(Reg a, Reg b) { w(0x6B00001Fu | (b << 16) | (a << 5)); }
    void cmpi(Reg a, uint32_t v) {
        uint32_t e;
        if (imm12(v, e)) { w(0x7100001Fu | e | (a << 5)); return; }
        if (v != 0x80000000u && imm12(0u - v, e)) { w(0x3100001Fu | e | (a << 5)); return; }     // cmn
        movi(I0, v); cmp(a, I0);
    }
    void cbr(Cond c, Reg a, Reg b, Label& l) { cmp(a, b); jcc(c, l); }
    void cbri(Cond c, Reg a, uint32_t v, Label& l) { cmpi(a, v); jcc(c, l); }
    void tsti(Reg a, uint32_t v) { uint32_t e; if (logImm(v, e)) w(0x7200001Fu | e | (a << 5)); else { movi(I0, v); w(0x6A00001Fu | (I0 << 16) | (a << 5)); } }
    void tbr(bool nz, Reg a, uint32_t mask, Label& l) { tsti(a, mask); jcc(nz ? NE : EQ, l); }
    void setc(Cond c, Reg d) { w(0x1A9F07E0u | (uint32_t(c ^ 1) << 12) | d); }
    void cset(Cond c, Reg d, Reg a, Reg b) { cmp(a, b); setc(c, d); }
    void cseti(Cond c, Reg d, Reg a, uint32_t v) { cmpi(a, v); setc(c, d); }
    void cbz64(Reg r, Label& l) { w(0xB4000000u | r); ref(l); }
    void cbrm(Cond c, int32_t off, uint32_t v, Label& l) { ld32(I2, off); cmpi(I2, v); jcc(c, l); }

    // ---- guest memory: see x86jit_x64.h. T1 = host adjustment.
    void probe(int sz, int32_t, int tagOff, int idxBits, Label& miss) {
        ubfm(I0, T0, 12, 12 + idxBits - 1);
        w(0x8B000000u | (I0 << 16) | (4u << 10) | (TLB << 5) | I1);            // add x10, x28, x9, lsl #4
        w(0xB9400000u | (uint32_t(tagOff >> 2) << 10) | (I1 << 5) | I2);       // ldr w11, [x10, tag]
        if (sz == 1) andi(I0, T0, 0xFFFFF000u); else { addi(I0, T0, uint32_t(sz - 1)); andi(I0, I0, 0xFFFFF000u); }
        cmp(I0, I2); jcc(NE, miss);
        w(0xF9400000u | (1u << 10) | (I1 << 5) | T1);                          // ldr x1, [x10, #8]
    }
    // [x1, w0, uxtw]
    void hload(int sz, Reg d) { w((sz == 1 ? 0x38604800u : sz == 2 ? 0x78604800u : 0xB8604800u) | (T0 << 16) | (T1 << 5) | d); }
    void hstore(int sz, Reg s) { w((sz == 1 ? 0x38204800u : sz == 2 ? 0x78204800u : 0xB8204800u) | (T0 << 16) | (T1 << 5) | s); }
    void fhload(int sz, int x) { w((sz == 8 ? 0xFC604800u : 0xBC604800u) | (T0 << 16) | (T1 << 5) | x); }
    void fhstore(int sz, int x) { w((sz == 8 ? 0xFC204800u : 0xBC204800u) | (T0 << 16) | (T1 << 5) | x); }
    // One byte of state
    void stb(int32_t off, uint8_t v) { if (v) movi(I2, v); mem(0x39000000u, 0x38206800u, 0, v ? I2 : 31, off); }
    void cbrb(Cond c, int32_t off, uint8_t v, Label& l) { mem(0x39400000u, 0x38606800u, 0, I2, off); cmpi(I2, v); jcc(c, l); }
    void tbrb(bool nz, int32_t off, uint8_t mask, Label& l) { mem(0x39400000u, 0x38606800u, 0, I2, off); tbr(nz, I2, mask, l); }
    void fmov(int d, int s) { if (d != s) w(0x1E604000u | (s << 5) | d); }
    void farith(int o, int d, int x, int y) { static const uint32_t OP[4] = { 0x1E602800u, 0x1E600800u, 0x1E603800u, 0x1E601800u }; w(OP[o] | (y << 16) | (x << 5) | d); }
    void fsqrt(int d, int s) { w(0x1E61C000u | (s << 5) | d); }
    void fcvtds(int d, int s) { w(0x1E624000u | (s << 5) | d); }
    void fcvtsd(int d, int s) { w(0x1E22C000u | (s << 5) | d); }
    void ficvt(int d, Reg s) { w(0x1E620000u | (s << 5) | d); }
    void fgets(Reg d, int x) { w(0x1E260000u | (x << 5) | d); }
    void fputs(int x, Reg s) { w(0x1E270000u | (s << 5) | x); }
    void fnormal(int x, Label& l) {
        w(0x9E660000u | (x << 5) | I0);                                        // fmov x9, d
        w(0xD3400000u | (52u << 16) | (62u << 10) | (I0 << 5) | I0);           // ubfx x9, x9, #52, #11
        subi(I0, I0, 1); cmpi(I0, 0x7FE); jcc(UGE, l);
    }
    void fzero(int x, Label& l) { w(0x1E602008u | (x << 5)); jcc(EQ, l); }     // fcmp d, #0
    void ftoi(Reg d, int x, bool trunc, Label& l) {
        w(0x1E602000u | (x << 16) | (x << 5)); jcc(Cond(6), l);                // NaN
        w((trunc ? 0x1E780000u : 0x1E600000u) | (x << 5) | d);                 // fcvtzs / fcvtns: saturate
        xori(I2, d, 0x80000000u); addi(I2, I2, 1); cmpi(I2, 1); jcc(ULE, l);   // 7FFFFFFF or 80000000
    }
    void fcmpset(int x, int y, Reg lt, Reg eq, Label& l) { w(0x1E602000u | (y << 16) | (x << 5)); jcc(Cond(6), l); setc(Cond(4), lt); setc(EQ, eq); }
    // MMX operations on 64-bit vectors: d = a op b (d is neither), or false.
    static constexpr bool MMX_SHIFTS = false;          // by a register: not here
    bool mmxOp(uint8_t op, int d, int x, int y) {
        auto v3 = [&](uint32_t o) { w(o | (uint32_t(y) << 16) | (uint32_t(x) << 5) | uint32_t(d)); return true; };
        auto sz = [&](int lo) { return uint32_t((op & 15) - lo) << 22; };
        switch (op) {
        case 0xEF: return v3(0x2E201C00u); case 0xEB: return v3(0x0EA01C00u); case 0xDB: return v3(0x0E201C00u);
        case 0xDF: w(0x0E601C00u | (uint32_t(x) << 16) | (uint32_t(y) << 5) | uint32_t(d)); return true;
        case 0xFC: case 0xFD: case 0xFE: return v3(0x0E208400u | sz(12));
        case 0xF8: case 0xF9: case 0xFA: return v3(0x2E208400u | sz(8));
        case 0xEC: case 0xED: return v3(0x0E200C00u | sz(12)); case 0xDC: case 0xDD: return v3(0x2E200C00u | sz(12));
        case 0xE8: case 0xE9: return v3(0x0E202C00u | sz(8)); case 0xD8: case 0xD9: return v3(0x2E202C00u | sz(8));
        case 0xD5: return v3(0x0E609C00u);
        case 0x74: case 0x75: case 0x76: return v3(0x2E208C00u | sz(4)); case 0x64: case 0x65: case 0x66: return v3(0x0E203400u | sz(4));
        case 0x60: case 0x61: case 0x62: return v3(0x0E003800u | sz(0)); case 0x68: case 0x69: case 0x6A: return v3(0x0E007800u | sz(8));
        case 0xE5: v3(0x0E60C000u); w(0x0F108400u | (uint32_t(d) << 5) | uint32_t(d)); return true;                 // smull, shrn #16
        case 0xF5: v3(0x0E60C000u); w(0x4EA0BC00u | (uint32_t(d) << 16) | (uint32_t(d) << 5) | uint32_t(d)); return true;   // smull, addp
        case 0x63: case 0x67: case 0x6B:
            fmov(d, x); w(0x6E180400u | (uint32_t(y) << 5) | uint32_t(d));                                          // ins d[1]
            w((op == 0x63 ? 0x0E214800u : op == 0x67 ? 0x2E212800u : 0x0E614800u) | (uint32_t(d) << 5) | uint32_t(d)); return true;
        }
        return false;
    }
    void mmxShift(uint8_t op, int r, int d, int n) {
        const int bits = op == 0x71 ? 16 : op == 0x72 ? 32 : 64;
        const uint32_t dd = (uint32_t(d) << 5) | uint32_t(d);
        if (n >= bits) { if (r == 4) n = bits - 1; else { w(0x2F00E400u | uint32_t(d)); return; } }                 // movi d, #0
        if (!n) return;
        if (r == 6) w((bits == 64 ? 0x5F005400u : 0x0F005400u) | (uint32_t(bits + n) << 16) | dd);
        else w((bits == 64 ? 0x5F000400u : 0x0F000400u) | (r == 2 ? 0x20000000u : 0) | (uint32_t(2 * bits - n) << 16) | dd);
    }
    void fld(int x, int32_t off) { mem(0xFD400000u, 0xFC606800u, 3, x, off); }
    void fst(int32_t off, int x) { mem(0xFD000000u, 0xFC206800u, 3, x, off); }

    void callFn(const void* fn) { movip(16, uint64_t(uintptr_t(fn))); w(0xD63F0000u | (16 << 5)); }
};
