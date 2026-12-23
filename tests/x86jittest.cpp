// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Pentium translator against the interpreter: random programs are run by
// both, and must end with the same registers, flags and memory.
//   C=../app/src/main/cpp/core; g++ -O2 -std=c++17 -I$C -o x86jittest x86jittest.cpp $C/x86jit.cpp $C/i386.cpp $C/i386_pm.cpp $C/i586.cpp $C/i387.cpp $C/i587.cpp $C/f80.cpp $C/mmx.cpp
//   ./x86jittest [first seed] [programs]       (aarch64: aarch64-linux-gnu-g++ -static, then qemu-aarch64)
#include "i386.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
static constexpr uint32_t RAMSZ = 1 << 20;
struct TB : BusX86 {
    std::vector<uint8_t> ram; std::vector<uint8_t*> map; CpuX86 cpu; uint32_t devSum = 0;
    TB() : ram(RAMSZ), map(RAMSZ >> 12), cpu(this) { for (size_t i = 0; i < map.size(); i++) map[i] = &ram[i << 12]; map[0xA0] = nullptr; cpu.rdMap = cpu.wrMap = map.data(); cpu.mapPages = uint32_t(map.size()); }
    uint8_t memRead8(uint32_t a) override { return a >= 0xA0000 && a < 0xA1000 ? uint8_t(a * 7 + devSum) : a < RAMSZ ? ram[a] : 0xFF; }
    void memWrite8(uint32_t a, uint8_t v) override { if (a >= 0xA0000 && a < 0xA1000) devSum = devSum * 31 + v + a; else if (a < RAMSZ) ram[a] = v; }
    uint8_t in8(uint16_t) override { return 0x5A; } void out8(uint16_t, uint8_t v) override { devSum += v; }
    bool intr() override { return false; } uint8_t inta() override { return 0; }
};
static uint64_t rs; static uint32_t rnd() { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return uint32_t(rs >> 11); }
static uint32_t R(uint32_t n) { return rnd() % n; }
static uint32_t val() { switch (R(6)) { case 0: return 0; case 1: return 0xFFFFFFFF; case 2: return 0x80000000u >> R(32); case 3: return R(256); case 4: return 0x7FFFFFFF; default: return rnd() ^ (rnd() << 13); } }
struct Gen {
    std::vector<uint8_t> o; bool big; uint32_t org;
    void b(uint32_t v) { o.push_back(uint8_t(v)); } void w(uint32_t v) { b(v); b(v >> 8); } void d(uint32_t v) { w(v); w(v >> 16); }
    bool os = false; int wsz() const { return (big != os) ? 4 : 2; }
    void imm(int s) { uint32_t v = val(); if (s == 1) b(v); else if (s == 2) w(v); else d(v); }
    int reg() { static const int L[] = { 0, 1, 2, 3 }; return L[R(4)]; }       // free registers
    int regw() { return reg(); } int reg8() { return int(R(8)); }
    bool as = false; int idx = -1;
    void pre() { os = R(3) == 0; as = false; if (os) b(0x66); if (R(25) == 0) b(0x26); }
    // memory operand in the data area through ESI/EDI/EBP (or absolute)
    void mem(int r) {
        if (big) switch (R(6)) {
            case 0: b(r << 3 | 5); d(0x20000 + R(4000)); break;
            case 1: b(0x40 | r << 3 | 6); b(R(256)); break;
            case 2: b(0x80 | r << 3 | 7); d(R(3000)); break;
            case 3: b(0x40 | r << 3 | 5); b(R(256)); break;
            case 4: b(0x44 | r << 3); b((R(4) << 6) | (4 << 3) | 6); o.back() = uint8_t(0x26); b(R(128)); break;
            default: if (idx >= 0) { b(0x84 | r << 3); b(uint8_t(R(4) << 6 | idx << 3 | (6 + R(2)))); d(R(2000)); } else { b(r << 3 | 6); } }
        else switch (R(5)) {
            case 0: b(r << 3 | 6); w(0x4000 + R(4000)); break;
            case 1: b(0x40 | r << 3 | 4); b(R(256)); break;
            case 2: b(0x80 | r << 3 | 5); w(R(3000)); break;
            case 3: b(0x40 | r << 3 | 6); b(R(256)); break;
            default: b(r << 3 | 5); } }
    void rm(int r, int sz) { if (R(2)) mem(r); else b(0xC0 | r << 3 | (sz == 1 ? reg8() : reg())); }
    void fix() { b(0x85); b(0xC0 | reg() << 3 | reg()); }                      // TEST: defines every flag
    void one() {
        idx = -1;
        if (R(6) == 0) { idx = 1; if (big) { b(0x83); b(0xE1); b(R(64)); } }     // and ecx, small
        int k = int(R(47)); int wide = int(R(4) != 0);
        if (idx >= 0 && !big) idx = -1;
        pre(); int sz = wide ? wsz() : 1; int r = sz == 1 ? reg8() : reg();
        switch (k) {
        case 0: case 1: case 2: { b((R(8) << 3) | (R(2) << 1) | wide); rm(r, sz); break; }
        case 3: { b((R(8) << 3) | 4 | wide); imm(sz); break; }
        case 4: case 5: { int o3 = int(R(8)); int f = int(R(3)); if (f == 2) { b(0x83); rm(o3, wsz()); b(rnd()); } else { b(0x80 | f); rm(o3, f ? wsz() : 1); imm(f ? wsz() : 1); } break; }
        case 6: b(0x40 | R(2) << 3 | reg()); break;
        case 7: b(0xFE | wide); rm(int(R(2)), sz); break;
        case 8: b(0xF6 | wide); rm(2 + int(R(2)), sz); break;
        case 9: b(0xF6 | wide); rm(0, sz); imm(sz); break;
        case 10: b(0x84 | wide); rm(r, sz); break;
        case 11: b(0x86 | wide); rm(r, sz); break;
        case 12: case 13: b(0x88 | wide); rm(r, sz); break;
        case 14: case 15: b(0x8A | wide); rm(r, sz); break;
        case 16: b(0xB0 | (wide << 3) | (sz == 1 ? r : reg())); imm(sz); break;
        case 17: b(0xC6 | wide); rm(0, sz); imm(sz); break;
        case 18: { int s = int(R(8)); int n = int(R(33)); b(0xC0 | wide); rm(s, sz); b(uint32_t(n)); if (n % (8 * sz) != 1 || s >= 0) { os = false; fix(); } break; }
        case 19: { b(0xD0 | wide); rm(int(R(8)), sz); break; }
        case 20: { b(0xD2 | wide); rm(int(R(8)), sz); if (R(2)) fix(); break; }
        case 21: { b(0x0F); b((R(2) ? 0xB6 : 0xBE) | R(2)); int q = o.back() & 1 ? 2 : 1; rm(reg(), q); break; }
        case 22: { b(0x0F); b(0x90 | R(16)); rm(0, 1); break; }
        case 23: { b(0x0F); b(0xAF); rm(reg(), wsz()); fix(); break; }
        case 24: { bool l = R(2); b(l ? 0x69 : 0x6B); rm(reg(), wsz()); if (l) imm(wsz()); else b(rnd()); fix(); break; }
        case 25: { b(0xF6 | wide); rm(4 + int(R(2)), sz); fix(); break; }
        case 26: { b(0xF6 | wide); rm(6 + int(R(2)), sz); fix(); break; }        // may fault: divide error stops both
        case 27: b(R(2) ? 0x98 : 0x99); break;
        case 28: { b(0x0F); b(R(2) ? 0xA4 : 0xAC); rm(reg(), wsz()); b(rnd()); fix(); break; }
        case 29: { b(0x0F); b(R(2) ? 0xA5 : 0xAD); rm(reg(), wsz()); fix(); break; }
        case 30: { b(0x0F); b(0xBA); rm(4 + int(R(4)), wsz()); b(rnd()); break; }
        case 31: { static const int B[] = { 0xA3, 0xAB, 0xB3, 0xBB }; b(0x0F); b(uint32_t(B[R(4)])); b(0xC0 | reg() << 3 | reg()); break; }
        case 32: { static const int B[] = { 0xF5, 0xF8, 0xF9, 0xF5 }; b(uint32_t(B[R(4)])); break; }
        case 33: { b(0x0F); b(R(2) ? 0xBC : 0xBD); rm(reg(), wsz()); fix(); break; }
        case 34: { // push/pop pairs
            int a = reg(); if (R(2)) b(0x50 | a); else { b(0xFF); mem(6); } int s = wsz(); (void)s; if (os) b(0x66); if (R(3) == 0) b(0x9C), b(os ? 0x66 : 0x90), b(0x9D); if (os) b(0x66); b(0x58 | reg()); break; }
        case 35: { b(R(2) ? 0xFC : 0xFD); static const int S[] = { 0xA4, 0xAA, 0xAC }; if (R(3) == 0) { int c = int(R(20)); if (big) { b(0xB9); d(uint32_t(c)); } else { b(0xB9); w(uint32_t(c)); } if (os) b(0x66); b(0xF3); } b(uint32_t(S[R(3)]) | R(2)); break; }
        case 36: { b(0x8D); mem(reg()); break; }
        case 38: { b(0x0F); b(0xB1); rm(reg(), wsz()); break; }
        case 39: { b(0x0F); b(0xC1); rm(reg(), wsz()); break; }
        case 41: { int a = reg(); (void)a; b(0x60); if (R(2)) { if (os) b(0x66); b(0x61); } else { if (os) b(0x66); b(0x61); } break; }
        case 42: { static const int S[] = { 0, 3, 4, 5 }; if (os) { o.pop_back(); os = false; } b(0x8C); b(0xC0 | S[R(4)] << 3 | 0); b(0x8E); b(0xC0 | S[R(4)] << 3 | 0); break; }
        case 43: { b(0x06); if (os) b(0x66); if (R(2)) b(0x07); else b(0x1F); break; }
        case 44: { b(0xEC | R(4)); break; }
        case 45: case 46: { b(0xD2 | wide); rm(int(R(8)), sz); b(0x70 | R(16)); b(0); break; }
        case 40: { int x = reg(); if (!big && !os) { b(0x90); break; } if (os != !big) { os = !big; } static const int B[] = { 0xA3, 0xAB, 0xB3, 0xBB }; o.resize(o.size() - (0)); b(0x83); b(0xE0 | x); b(0x7F); if (!big) b(0x66); b(0x0F); b(uint32_t(B[R(4)])); mem(x); break; }
        default: { if (wsz() == 4) { b(0x0F); b(0xC8 | reg()); } else b(0x90); break; }
        }
    }
    // A run of FPU instructions that leaves the stack as it found it.
    void fpu() {
        if (R(12) == 0) { static const uint16_t CW[] = { 0x37F, 0x27F, 0x7F, 0xF7F, 0xC7F, 0x372 }; uint32_t at = big ? 0x25FF0 : 0x7F00;
            b(0xC7); if (!big) { b(6); w(at); w(CW[R(6)]); } else { b(5); d(at); d(CW[R(6)]); } b(0xD9); if (big) { b(0x2D); d(at); } else { b(0x2E); w(at); } }
        int dep = 0, n = 3 + int(R(14));
        auto fm = [&](int r, int sz) { if (R(4)) { uint32_t a = (big ? 0x25000u : 0x7800u) + R(40) * 8 + (sz == 4 ? 0x200 : 0); if (big) { b(r << 3 | 5); d(a); } else { b(r << 3 | 6); w(a); } } else mem(r); };
        for (int i = 0; i < n || dep; i++) {
            bool drain = i >= n;
            if (!drain && dep < 6 && (dep == 0 || R(3) == 0)) {
                switch (R(7)) { case 0: b(0xD9); fm(0, 4); break; case 1: case 2: b(0xDD); fm(0, 8); break; case 3: b(0xDB); fm(0, 1); break; case 4: b(0xDF); fm(0, 1); break;
                    case 5: b(0xD9); b(R(2) ? 0xE8 : 0xEE); break; default: if (!dep) { b(0xD9); b(0xE8); } else { b(0xD9); b(0xC0 | R(uint32_t(dep))); } }
                dep++; continue; }
            if (drain || R(4) == 0) {
                switch (R(dep > 1 ? 9 : 5)) { case 0: b(0xD9); fm(3, 1); dep--; break; case 1: b(0xDD); fm(3, 1); dep--; break; case 2: b(0xDB); fm(3, 1); dep--; break; case 3: b(0xDF); fm(3, 1); dep--; break;
                    case 4: b(0xDD); b(0xD8 | R(uint32_t(dep))); dep--; break; case 5: b(0xD8); b(0xD8 | R(uint32_t(dep))); dep--; break; case 6: b(0xDE); b(0xD9); dep -= 2; break;
                    case 7: { static const int O[] = { 0xC0, 0xC8, 0xE0, 0xE8, 0xF0, 0xF8 }; b(0xDE); b(uint32_t(O[R(6)]) | (1 + R(uint32_t(dep) - 1))); dep--; break; } default: b(0xDA); b(0xE9); dep -= 2; break; }
                continue; }
            static const int O[] = { 0, 1, 4, 5, 6, 7, 2 };
            switch (R(13)) {
            case 0: b(0xD8); b(0xC0 | O[R(7)] << 3 | R(uint32_t(dep))); break;
            case 1: b(0xDC); b(0xC0 | O[R(6)] << 3 | R(uint32_t(dep))); break;
            case 2: b(0xD8); fm(O[R(7)], 4); break;
            case 3: case 4: b(0xDC); fm(O[R(7)], 8); break;
            case 5: b(R(2) ? 0xDA : 0xDE); fm(O[R(7)], 1); break;
            case 6: b(0xD9); b(R(2) ? 0xE0 : 0xE1); break;
            case 7: b(0xD9); b(0xC8 | R(uint32_t(dep))); break;
            case 8: b(0xD9); b(0xFA); break;
            case 9: b(0xD8); b(0xD0 | R(uint32_t(dep))); { b(0xDF); b(0xE0); b(0x25); if (big) d(0x4500); else w(0x4500); b(0x9E); } break;
            case 10: b(0xD9); b(0xE4); b(0xDF); b(0xE0); b(0x25); if (big) d(0x7D00); else w(0x7D00); break;
            case 11: b(R(2) ? 0xD9 : 0xDD); fm(2, 1); break;
            default: b(0xD9); fm(7, 1); break;
            }
        }
        b(0xDB); b(0xE2);                                                      // FNCLEX: sticky bits aren't kept
    }
    void mmx() {
        for (int i = 0, n = 2 + int(R(12)); i < n; i++) {
            static const uint8_t OP[] = { 0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x6B, 0xD1, 0xD2, 0xD3, 0xD5, 0xD8, 0xD9, 0xDB, 0xDC, 0xDD, 0xDF, 0xE1, 0xE2, 0xE5, 0xE8, 0xE9, 0xEB, 0xEC, 0xED, 0xEF, 0xF1, 0xF2, 0xF3, 0xF5, 0xF8, 0xF9, 0xFA, 0xFC, 0xFD, 0xFE, 0x74, 0x75, 0x76 };
            auto o2 = [&](int r) { if (R(3) == 0) mem(r); else b(0xC0 | r << 3 | R(8)); };
            b(0x0F);
            switch (R(6)) {
            case 0: b(0x6F); o2(int(R(8))); break; case 1: b(0x7F); o2(int(R(8))); break;
            case 2: { b(R(2) ? 0x6E : 0x7E); int r = int(R(8)); if (R(2)) mem(r); else b(0xC0 | r << 3 | reg()); break; }
            case 3: { static const uint8_t G2[] = { 2, 4, 6 }, G3[] = { 2, 6 }; int k = int(R(3)); b(0x71 + k); int r = k == 2 ? G3[R(2)] : G2[R(3)]; b(0xC0 | r << 3 | R(8)); b(R(70)); break; }
            default: b(OP[R(sizeof OP)]); o2(int(R(8))); }
        }
        if (R(3)) { b(0x0F); b(0x77); }
    }
    void setPtrs() { // esi, edi, ebp back to the data area
        static const uint32_t B32[3] = { 0x20400, 0x21000, 0x22000 }, B16[3] = { 0x4400, 0x5000, 0x6000 };
        static const int RR[3] = { 6, 7, 5 };
        for (int i = 0; i < 3; i++) { if (R(3)) continue; b(0xB8 | RR[i]); uint32_t v = (big ? B32 : B16)[i] + R(900); if (big) d(v); else w(v); }
    }
    void program() {
        for (int i = 0; i < 4; i++) { if (!big) b(0x66); b(0xB8 | i); d(val()); }
        static const int RR[3] = { 6, 7, 5 };
        for (int i = 0; i < 3; i++) { if (!big) b(0x66); b(0xB8 | RR[i]); d((big ? 0x20400u : 0x4400u) + uint32_t(i) * 0x800); }
        int parts = 1 + int(R(6));
        uint32_t ctr = big ? 0x30000 : 0x7000;
        for (int p = 0; p < parts; p++) {
            // mov word [ctr], n
            b(0xC7); if (big) { b(5); d(ctr); d(1 + R(6)); } else { b(6); w(ctr); w(1 + R(6)); }
            size_t top = o.size();
            int n = 1 + int(R(12));
            if (R(3) == 0) { b(0x0F); b(0x77); b(0xDB); b(0xE3); fpu(); }
            if (R(5) == 0) mmx();
            for (int i = 0; i < n; i++) {
                if (R(6) == 0) { b(0x70 | R(16)); size_t at = o.size(); b(0); one(); if (R(2)) one(); size_t l = o.size() - at - 1; if (l < 128) o[at] = uint8_t(l); }
                else if (R(12) == 0) { // cmp/test + jcc over one
                    one(); b(0x0F); b(0x80 | R(16)); size_t at = o.size(); if (big) d(0); else w(0); one(); uint32_t l = uint32_t(o.size() - at - (big ? 4 : 2)); o[at] = uint8_t(l); }
                else if (R(20) == 0) { // self-modifying: change an immediate further on
                    b(0xC6); uint32_t tgt; if (big) { b(5); d(0); } else { b(6); w(0); } size_t at = o.size() - (big ? 4 : 2); b(rnd());
                    if (R(2)) one();
                    b(0xB0 | reg8()); tgt = org + uint32_t(o.size()); b(0x11); memcpy(&o[at], &tgt, big ? 4 : 2); }
                else if (R(25) == 0 && big) { b(0xA2 ^ (R(2) ? 2 : 0) ^ R(2)); o.back() = uint8_t(0xA0 | R(4)); d(0xA0000 + R(4000)); }
                else one();
            }
            setPtrs();
            // dec word [ctr]; jnz top
            b(0xFF); if (big) { b(0x0D); d(ctr); } else { b(0x0E); w(ctr); }
            b(0x0F); b(0x85); int32_t rel = int32_t(top) - int32_t(o.size() + (big ? 4 : 2)); if (big) d(uint32_t(rel)); else w(uint32_t(rel));
            if (R(3) == 0) { // call a small routine
                b(0xE8); size_t at = o.size(); if (big) d(0); else w(0); uint32_t back = uint32_t(o.size()); b(0xEB); size_t j = o.size(); b(0);
                o[at] = uint8_t(o.size() - back); one(); if (R(2)) one(); b(0xC3); size_t l = o.size() - j - 1; o[j] = uint8_t(l); if (l > 127) { o[j] = 0; } }
        }
        b(0xF4);
    }
};
static void setup(TB& t, bool big, uint32_t org) {
    CpuX86& c = t.cpu; c.setModel(CpuX86::M586, true); c.reset();
    if (big) { c.cr0 = 0x11; for (int s = 0; s < 6; s++) c.setSegCache(s, 8, 0, 0xFFFFFFFFu, s == 1 ? 0x9B : 0x93, true, true); c.r[4] = 0x38000; }
    else { for (int s = 0; s < 6; s++) c.setRealSeg(s, 0x1000); c.setRealSeg(0, 0x1010); c.r[4] = 0xF000; }
    c.eip = org; c.eflags = 2;
    // every vector goes to a HLT
    for (int i = 0; i < 32; i++) { uint32_t v = 0x0F000500 + 0; (void)v; memcpy(&t.ram[size_t(i) * 4], "\x00\x06\x00\x00", 4); }
    t.ram[0x600] = 0xF4;
    t.devSum = 0;
}
static TB A, B;
static bool lockstep = false;
static bool runOne(uint64_t seed, bool verbose, uint64_t* st) {
    rs = seed * 0x9E3779B97F4A7C15ull + 12345; for (int i = 0; i < 5; i++) rnd();
    bool big = R(3) != 0; uint32_t org = 0x1000 + R(0x3000);
    Gen g; g.big = big; g.org = org; g.program();
    if (g.o.size() > 0x2800) return true;
    for (size_t i = 0; i < RAMSZ; i += 4) { uint32_t v = (i & 0x30) ? rnd() : val(); memcpy(&A.ram[i], &v, 4); }
    // numbers for the FPU: doubles, then singles, at 25000 / segment offset 7800
    { uint32_t fa = big ? 0x25000 : 0x17800; for (int i = 0; i < 64; i++) { static const double SP[] = { 0, 1, -1, 0.5, 3, 1e10, -0.0, 1e300, 1e-300, 65536, 32767.5, -2147483648.0, 1.0 / 3, INFINITY, NAN, 1e-310 }; double v = R(3) ? (double(int32_t(rnd() * 2654435761u)) / (1 << R(28))) : SP[R(16)]; memcpy(&A.ram[fa + size_t(i) * 8], &v, 8); } for (int i = 0; i < 80; i++) { float f = R(12) ? float(double(int32_t(rnd() * 2654435761u)) / (1 << R(28))) : R(2) ? 0.0f : INFINITY; memcpy(&A.ram[fa + 0x200 + size_t(i) * 4], &f, 4); } }
    memcpy(&A.ram[(big ? 0 : 0x10000) + org], g.o.data(), g.o.size());
    B.ram = A.ram; for (size_t i = 0; i < B.map.size(); i++) B.map[i] = i == 0xA0 ? nullptr : &B.ram[i << 12];
    for (size_t i = 0; i < A.map.size(); i++) A.map[i] = i == 0xA0 ? nullptr : &A.ram[i << 12];
    setup(A, big, org); setup(B, big, org);
    B.ram = A.ram; for (size_t i = 0; i < B.map.size(); i++) B.map[i] = i == 0xA0 ? nullptr : &B.ram[i << 12];
    B.cpu.useJit(true); B.cpu.reset(); setup(B, big, org); B.ram = A.ram;
    if (lockstep) {
        uint32_t prev = org;
        while (!B.cpu.halted) {
            uint32_t from = B.cpu.eip; B.cpu.run(1);
            int k = 0; auto same = [&] { for (int i = 0; i < 8; i++) if (A.cpu.r[i] != B.cpu.r[i]) return false; return A.cpu.eip == B.cpu.eip; };
            if (B.cpu.eip == from && same()) continue;
            do A.cpu.step(); while (!same() && ++k < 3000);
            if (k >= 3000) { printf("went wrong in the block at %x (before it %x), now at %x\n", from, prev, B.cpu.eip); FILE* f = fopen("/tmp/p5/bad.bin", "wb"); fwrite(g.o.data(), 1, g.o.size(), f); fclose(f); return false; }
            prev = from;
            for (size_t i = 0; i < RAMSZ; i++) if (A.ram[i] != B.ram[i]) { printf("memory at %zx goes wrong in the block at %x, now at %x\n", i, from, B.cpu.eip); FILE* f = fopen("/tmp/p5/bad.bin", "wb"); fwrite(&A.ram[(from + B.cpu.seg[1].base) & 0xFFFF0], 1, 64, f); fclose(f); for (int q = 0; q < 8; q++) printf(" %08x", B.cpu.r[q]); printf(" cs %x ds %x es %x ss %x fault from %02x%02x\n", B.cpu.seg[1].sel, B.cpu.seg[3].sel, B.cpu.seg[0].sel, B.cpu.seg[2].sel, B.ram[B.cpu.seg[2].base + (B.cpu.r[4] & 0xFFFF) + 1], B.ram[B.cpu.seg[2].base + (B.cpu.r[4] & 0xFFFF)]); return false; }
        }
        printf("no difference in step\n"); return true;
    }
    int n = 0; while (!A.cpu.halted && !A.cpu.shutdownFlag && n < 200000) { A.cpu.step(); n++; }
    if (n >= 200000) return true;            // (a loop count ended up elsewhere: too long to follow)
    int slices = 0; while (!B.cpu.halted && !B.cpu.shutdownFlag && slices < 20000) { B.cpu.run(50 + int(R(3000))); slices++; }
    uint64_t s[8] = {}; B.cpu.jitStats(s); if (st) { for (int i = 0; i < 8; i++) st[i] += s[i]; st[1] -= s[1]; st[8] += uint64_t(n); }
    bool ok = A.cpu.halted == B.cpu.halted && A.cpu.eip == B.cpu.eip && A.devSum == B.devSum;
    for (int i = 0; i < 8; i++) ok = ok && A.cpu.r[i] == B.cpu.r[i];
    bool fault = big ? A.cpu.shutdownFlag : A.cpu.eip == 0x601;
    if (!fault) ok = ok && ((A.cpu.eflags ^ B.cpu.eflags) & 0xCD5) == 0;
    size_t bad = 0; for (size_t i = 0; i < RAMSZ && !bad; i++) if (A.ram[i] != B.ram[i]) bad = i;
    if (fault && bad >= 0x1E000 && bad < 0x20000) bad = 0;         // flags pushed by a fault: the dead ones differ
    if (bad) ok = false;
    auto& xa = A.cpu.x87; auto& xb = B.cpu.x87; int fbad = -1;
    if (!A.cpu.shutdownFlag && !fault) {
        if (xa.top != xb.top || xa.mmx != xb.mmx || xa.cw != xb.cw) fbad = 100;
        for (int i = 0; i < 8; i++) { if ((xa.tag[i] ^ xb.tag[i]) & 0x80) fbad = i + 10; if (xa.tag[i] & 0x80) continue; F80 p = A.cpu.fpu5->get(i), q = B.cpu.fpu5->get(i); if (p.m != q.m || p.se != q.se) fbad = i; }
        if (fbad >= 0) ok = false;
    }
    if (!ok && verbose) {
        if (fbad >= 0) printf("FPU differs: %d (top %d %d, mmx %d %d, cw %x %x)\n", fbad, xa.top, xb.top, xa.mmx, xb.mmx, xa.cw, xb.cw);
        printf("seed %llu %s org %x size %zu steps %d slices %d\n", (unsigned long long)seed, big ? "32" : "16", org, g.o.size(), n, slices);
        printf("A eip %x fl %08x halt %d dev %x:", A.cpu.eip, A.cpu.eflags, A.cpu.halted, A.devSum); for (int i = 0; i < 8; i++) printf(" %08x", A.cpu.r[i]);
        printf("\nB eip %x fl %08x halt %d dev %x:", B.cpu.eip, B.cpu.eflags, B.cpu.halted, B.devSum); for (int i = 0; i < 8; i++) printf(" %08x", B.cpu.r[i]);
        printf("\nmemory differs at %zx: %02x %02x %02x %02x / %02x %02x %02x %02x\n", bad, A.ram[bad], A.ram[bad+1], A.ram[bad+2], A.ram[bad+3], B.ram[bad], B.ram[bad+1], B.ram[bad+2], B.ram[bad+3]);
        FILE* f = fopen("/tmp/p5/bad.bin", "wb"); fwrite(g.o.data(), 1, g.o.size(), f); fclose(f);
    }
    return ok;
}
// Step both along together and show the first block that goes wrong.
static void trace(uint64_t seed);
int main(int ac, char** av) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    if (ac > 3) { X86Jit::threshold = 0; X86Jit::blockMax = atoi(av[3]); trace(strtoull(av[1], nullptr, 0)); return 0; }
    uint64_t first = ac > 1 ? strtoull(av[1], nullptr, 0) : 1, n = ac > 2 ? strtoull(av[2], nullptr, 0) : 2000, bad = 0, st[9] = {};
    X86Jit::threshold = 0;
    for (uint64_t s = first; s < first + n; s++) if (!runOne(s, bad < 3, st)) { if (++bad >= 10) break; }
    printf("%llu programs, %llu differ; %llu blocks of %llu instructions, %llu rewritten, %llu handed over, %llu interpreted steps\n", (unsigned long long)n, (unsigned long long)bad, (unsigned long long)st[0], (unsigned long long)st[7], (unsigned long long)st[2], (unsigned long long)st[3], (unsigned long long)st[8]);
    return bad != 0;
}
static void trace(uint64_t seed) { lockstep = true; runOne(seed, false, nullptr); }
