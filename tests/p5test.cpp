// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Pentium MMX's instructions against a real processor: random cases run on
// the host (x86-64) and in CpuX86, comparing registers, memory, flags and the
// whole FPU state. Cases can be recorded and played back on another host.
//
//   C=../app/src/main/cpp/core
//   S="$C/i386.cpp $C/i386_pm.cpp $C/i586.cpp $C/i387.cpp $C/i587.cpp $C/f80.cpp $C/mmx.cpp"
//   g++ -O2 -std=c++17 -I$C -o p5test p5test.cpp $S
//   ./p5test 1000000                  # cases of each kind; add a seed if you like
//   ./p5test 20000 1 record p5.vec
//   aarch64-linux-gnu-g++ -O2 -std=c++17 -I$C -o p5test_arm p5test.cpp $S
//   qemu-aarch64 -L /usr/aarch64-linux-gnu ./p5test_arm play p5.vec
//   ./p5test speed                    # millions of instructions a second, interpreted
#include "i386.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <string>
#if defined(__x86_64__)
#include <csetjmp>
#include <csignal>
#include <sys/mman.h>
#endif

static std::mt19937_64 R;

struct Ctx {
    uint32_t r[8];                       // ESI is replaced by the address of mem
    uint32_t flags;
    uint8_t fpu[108];                    // FSAVE image, 32-bit protected-mode form
    uint8_t mem[128];
};
enum Kind : uint8_t { INT, MMX, FPU };
struct Case {
    Kind kind; uint8_t len; uint8_t exact; uint8_t vec;   // vec: 0 none, else 1 + signal class
    uint8_t code[16];
    uint32_t flagMask;                   // the defined ones
    Ctx in, out;
};

// ---------------------------------------------------------------- the real thing

#if defined(__x86_64__)
static uint8_t* buf;
static sigjmp_buf jb;
static void onSignal(int sig) { siglongjmp(jb, sig == SIGILL ? 2 : 1); }

static void native(Case& c) {
    if (!buf) {
        buf = static_cast<uint8_t*>(mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        struct sigaction sa = {}; sa.sa_handler = onSignal; sa.sa_flags = SA_NODEFER;
        sigaction(SIGFPE, &sa, nullptr); sigaction(SIGILL, &sa, nullptr);
    }
    c.out = c.in;
    uint8_t* p = buf;
    auto b = [&](std::initializer_list<int> l) { for (int v : l) *p++ = uint8_t(v); };
    auto d = [&](size_t v) { uint32_t x = uint32_t(v); memcpy(p, &x, 4); p += 4; };
    b({ 0x53, 0x55, 0x41, 0x57, 0x49, 0x89, 0xFF });                      // push rbx, rbp, r15; mov r15, rdi
    b({ 0x41, 0xDD, 0xA7 }); d(offsetof(Ctx, fpu));                       // frstor [r15 + fpu]
    b({ 0x41, 0x8B, 0x87 }); d(offsetof(Ctx, flags)); b({ 0x50, 0x9D });  // mov eax, flags; push rax; popfq
    for (int i = 0; i < 8; i++) if (i != 4 && i != 6) { b({ 0x41, 0x8B, 0x87 | i << 3 }); d(size_t(i) * 4); }
    b({ 0x49, 0x8D, 0xB7 }); d(offsetof(Ctx, mem));                       // lea rsi, [r15 + mem]
    memcpy(p, c.code, c.len); p += c.len;
    for (int i = 0; i < 8; i++) if (i != 4 && i != 6) { b({ 0x41, 0x89, 0x87 | i << 3 }); d(size_t(i) * 4); }
    b({ 0x9C, 0x58, 0x41, 0x89, 0x87 }); d(offsetof(Ctx, flags));         // pushfq; pop rax; mov flags, eax
    b({ 0x41, 0xDD, 0xB7 }); d(offsetof(Ctx, fpu));                       // fnsave [r15 + fpu]
    b({ 0x41, 0x5F, 0x5D, 0x5B, 0xC3 });
    int k = sigsetjmp(jb, 1);
    if (!k) { reinterpret_cast<void (*)(Ctx*)>(buf)(&c.out); c.vec = 0; }
    else { c.vec = uint8_t(k); asm volatile("fninit"); }
}
#endif

// ---------------------------------------------------------------- ours

static uint8_t RAM[1 << 20];
struct Bus : BusX86 {
    uint8_t memRead8(uint32_t a) override { return RAM[a & 0xFFFFF]; }
    void memWrite8(uint32_t a, uint8_t v) override { RAM[a & 0xFFFFF] = v; }
    uint8_t in8(uint16_t) override { return 0xFF; }
    void out8(uint16_t, uint8_t) override {}
    bool line = false;
    bool intr() override { return line; }
    uint8_t inta() override { line = false; return 0x75; }
    void fpuError() override { line = true; }   // FERR# through IRQ 13
};
static Bus bus;
static CpuX86* cpu;
enum : uint32_t { CODE = 0x1000, DATA = 0x2000, IMG = 0x3000, IDT = 0x4000, GDT = 0x5000, HANDLER = 0x6000 };

static void setup() {
    static uint8_t* map[256];
    for (int i = 0; i < 256; i++) map[i] = RAM + i * 4096;
    cpu = new CpuX86(&bus);
    cpu->setModel(CpuX86::M586, true);
    cpu->rdMap = cpu->wrMap = map; cpu->mapPages = 256;
    cpu->reset();
    auto w32 = [](uint32_t a, uint32_t v) { memcpy(RAM + a, &v, 4); };
    w32(GDT + 8, 0xFFFF); w32(GDT + 12, 0x00CF9B00); w32(GDT + 16, 0xFFFF); w32(GDT + 20, 0x00CF9300);
    for (int i = 0; i < 256; i++) { w32(IDT + i * 8, 8 << 16 | HANDLER); w32(IDT + i * 8 + 4, 0x8E00); }
    cpu->gdtr.base = GDT; cpu->gdtr.limit = 23; cpu->idtr.base = IDT; cpu->idtr.limit = 0x7FF;
    cpu->cr0 = CpuX86::CR0_PE | CpuX86::CR0_ET | CpuX86::CR0_NE;
    for (int s = 0; s < 6; s++) cpu->setSegCache(s, s == CpuX86::CS ? 8 : 16, 0, 0xFFFFFFFF, s == CpuX86::CS ? 0x9B : 0x93, true, true);
    cpu->setCpl(0);
    cpu->flushTlb();
}

static uint8_t ours(const Case& c, Ctx& out, uint32_t& eip) {
    out = c.in;
    memcpy(RAM + CODE, "\xDD\x25\x00\x30\x00\x00", 6);                    // frstor [IMG]
    memcpy(RAM + CODE + 6, c.code, c.len);
    memcpy(RAM + CODE + 6 + c.len, "\xDD\x35\x00\x30\x00\x00", 6);        // fnsave [IMG]
    memcpy(RAM + IMG, c.in.fpu, 108);
    memcpy(RAM + DATA, c.in.mem, 128);
    for (int i = 0; i < 8; i++) cpu->r[i] = c.in.r[i];
    cpu->r[CpuX86::ESI] = DATA; cpu->r[CpuX86::ESP] = 0x9000;
    cpu->eflags = c.in.flags | 2;
    cpu->eip = CODE;
    cpu->fpu5->reset();
    if (cpu->fpu5->exact != (c.exact != 0)) { cpu->fpu5->exact = c.exact != 0; cpu->fpu5->updateMode(); }
    cpu->step();
    cpu->lastVector = -1;
    cpu->step();
    if (cpu->lastVector >= 0) return cpu->lastVector == 6 ? 2 : cpu->lastVector == 0 || cpu->lastVector == 16 ? 1 : 99;
    for (int i = 0; i < 8; i++) out.r[i] = cpu->r[i];
    out.flags = cpu->eflags;
    eip = cpu->eip - CODE - 6;
    cpu->step();
    memcpy(out.fpu, RAM + IMG, 108);
    memcpy(out.mem, RAM + DATA, 128);
    return 0;
}

// ---------------------------------------------------------------- comparing

struct Img { uint16_t cw, sw, tw; F80 st[8]; };
static Img img(const uint8_t* p) {
    Img i; memcpy(&i.cw, p, 2); memcpy(&i.sw, p + 4, 2); memcpy(&i.tw, p + 8, 2);
    for (int k = 0; k < 8; k++) { memcpy(&i.st[k].m, p + 28 + k * 10, 8); memcpy(&i.st[k].se, p + 36 + k * 10, 2); }
    return i;
}
// Are two values within 2^-bits of each other, relative to the first or (abs) to 1?
static bool close(const F80& a, const F80& b, int bits, bool absolute) {
    if (a.se == b.se && (a.m > b.m ? a.m - b.m : b.m - a.m) < 16) return true;
    if (a.m == b.m && a.se == b.se) return true;
    if (a.exp() == 0x7FFF || b.exp() == 0x7FFF) return false;
    F80Ctx c;
    F80 d = f80Add(a, b, true, c);
    if (f80IsZero(d)) return a.sign() == b.sign();
    int ref = a.exp();
    if (absolute && ref < 16383) ref = 16383;
    if (ref <= bits) return !d.exp() && d.m < 0x8000;   // near the bottom of the range
    return d.exp() <= ref - bits;
}

static std::string compare(const Case& c) {
    Ctx o; uint32_t eip = 0;
    uint8_t v = ours(c, o, eip);
    char t[200]; std::string why;
    auto say = [&](const char* f, auto... a) { snprintf(t, sizeof t, f, a...); why += t; };
    if (v != c.vec) { say(" exception %d, real %d", v, c.vec); return why; }
    if (v) return why;
    if (eip != c.len) say(" length %u", eip);
    static const char* RN[8] = { "eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi" };
    for (int i = 0; i < 8; i++) if (i != 4 && i != 6 && o.r[i] != c.out.r[i]) say(" %s=%08x real %08x", RN[i], o.r[i], c.out.r[i]);
    uint32_t fm = c.flagMask & 0xCD5;
    if ((o.flags ^ c.out.flags) & fm) say(" flags %03x real %03x (mask %03x)", o.flags & fm, c.out.flags & fm, fm);
    Img a = img(o.fpu), b = img(c.out.fpu), in = img(c.in.fpu);
    uint8_t op = c.code[0], m = c.code[1];
    bool reg9 = c.kind == FPU && op == 0xD9 && m >= 0xC0;
    bool trans = reg9 && (m == 0xF0 || m == 0xF1 || m == 0xF9);           // good to 60 bits
    bool trig = reg9 && (m == 0xF2 || m == 0xF3 || m == 0xFB || m == 0xFE || m == 0xFF);
    int pc = (in.cw >> 8) & 3;
    // Results that may have been computed as plain doubles.
    bool arith = c.kind == FPU && (((op & 0xF9) == 0xD8 && !(m >= 0xD0 && m < 0xE0 && m >= 0xC0)) || (reg9 && m == 0xFA));
    bool fast = arith && !(c.exact && (pc & 1)) && (in.cw & 0x20) && !(in.cw & 0xC00);
    if (a.cw != b.cw) say(" cw %04x real %04x", a.cw, b.cw);
    uint16_t sm = 0xFFFF;
    if (fast) sm = uint16_t(~0x220);                                      // PE and C1 aren't kept
    if (trans || trig) sm = uint16_t(~0x200);
    if (c.kind == FPU && ((op == 0xD9 || op == 0xDD) && m < 0xC0)) sm = uint16_t(~0x200);   // nor C1 by FST
    if ((a.sw ^ b.sw) & sm) say(" sw %04x real %04x", a.sw, b.sw);
    if (a.tw != b.tw && !(trans && (b.st[0].exp() == 0 || a.st[0].exp() == 0))) say(" tw %04x real %04x", a.tw, b.tw);
    for (int i = 0; i < 8; i++) {
        bool ok = a.st[i].m == b.st[i].m && a.st[i].se == b.st[i].se;
        if (!ok && trans) ok = close(b.st[i], a.st[i], in.st[0].exp() ? 60 : 50, false);
        if (!ok && trig) ok = close(b.st[i], a.st[i], 50, true);
        if (!ok && fast && (pc & 1)) ok = close(b.st[i], a.st[i], 52, false);
        if (!ok && fast && pc == 0) ok = close(b.st[i], a.st[i], 23, false);   // rounded twice, rarely
        if (!ok) say(" st%d=%04x:%016llx real %04x:%016llx", i, a.st[i].se, (unsigned long long)a.st[i].m, b.st[i].se, (unsigned long long)b.st[i].m);
    }
    for (int i = 0; i < 128; i++) {
        // The environment's pointers aren't kept by newer processors.
        if (c.kind == FPU && i >= 12 && i < 28 && m == 0x36) continue;
        if (o.mem[i] != c.out.mem[i]) { say(" [%d]=%02x real %02x", i, o.mem[i], c.out.mem[i]); if (i > 20) break; }
    }
    return why;
}

#if defined(__x86_64__)
// ---------------------------------------------------------------- making cases

static uint64_t pattern() {
    static const uint64_t k[] = { 0, ~0ull, 0x8000800080008000ull, 0x7FFF7FFF7FFF7FFFull, 0x8080808080808080ull, 0x7F7F7F7F7F7F7F7Full,
        0x0001000100010001ull, 0x8000000080000000ull, 0x7FFFFFFF7FFFFFFFull, 0x0101010101010101ull, 0x00FF00FF00FF00FFull, 1 };
    uint64_t v = R();
    switch (R() % 5) {
    case 0: v = k[R() % 12]; break;
    case 1: { uint64_t m = R() & R(); v = (v & m) | (k[R() % 12] & ~m); break; }
    case 2: v = R() % 80; break;
    }
    return v;
}

static F80 number() {
    F80 v; v.m = R() | F80_ONE;
    if (R() % 3 == 0) v.m = (~0ull << (R() % 64)) | F80_ONE;
    if (R() % 2) v.m &= ~0x7FFull;
    if (R() % 8 == 0) v.m &= ~0xFFFFFFFFFFull;
    int e, k = int(R() % 24);
    if (k < 14) e = 16383 + int(R() % 24) - 8;
    else if (k < 17) e = 16383 + int(R() % 140) - 70;
    else if (k == 17) e = int(R() % 0x7FFF);
    else if (k == 18) { e = 0; v.m >>= 1; if (R() % 2) v.m = 0; if (R() % 9 == 0) v.m = R(); }
    else if (k == 19) { e = 0x7FFF; if (R() & 1) v.m = F80_ONE; if (R() % 6 == 0) v.m = R(); }
    else if (k == 20) e = 16383 - 1022 + int(R() % 60) - 40;
    else if (k == 21) e = 16383 + 1023 - int(R() % 4) + 2;
    else if (k == 22 && R() % 6 == 0) { e = int(R() % 0x8000); v.m = R(); }
    else e = 16383 + int(R() % 5) - 2;
    v.se = uint16_t(e | (R() & 1 ? 0x8000 : 0));
    return v;
}

static void fpuImage(Ctx& x, bool any) {
    uint16_t cw = 0x037F, sw = uint16_t(R() & 0x4700), tw = 0;
    if (R() % 2) cw = uint16_t((R() & 0x0F00) | 0x7F);
    if (R() % 3 == 0) cw &= uint16_t(~(R() & 0x3F));
    if (((cw >> 8) & 3) == 1) cw |= 0x200;           // 01 is reserved
    if (any && R() % 4 == 0) sw |= uint16_t(R() & (R() % 8 ? cw : 0x3F) & 0x3F);
    int top = int(R() & 7), used = R() % 6 ? int(R() % 7) + 2 : int(R() % 9);
    if (used > 8) used = 8;
    sw |= uint16_t(top << 11);
    if (sw & ~cw & 0x3F) sw |= 0x8080;
    memset(x.fpu, 0, 28);
    F80 first = number();
    for (int i = 0; i < 8; i++) {
        F80 v = i ? number() : first;
        if (i && R() % 12 == 0) { v = first; if (R() & 1) v.se ^= 0x8000; if (R() & 1) v.m ^= R() & 3; }
        if (i >= used) tw |= uint16_t(3 << (2 * ((top + i) & 7)));
        memcpy(x.fpu + 28 + i * 10, &v.m, 8); memcpy(x.fpu + 36 + i * 10, &v.se, 2);
    }
    auto put = [&](int o, uint32_t v) { memcpy(x.fpu + o, &v, 4); };
    put(0, 0xFFFF0000u | cw); put(4, 0xFFFF0000u | sw); put(8, 0xFFFF0000u | tw); put(24, 0xFFFF0000u);
}

static void common(Case& c) {
    memset(static_cast<void*>(&c), 0, sizeof c);
    for (auto& v : c.in.r) v = uint32_t(pattern());
    c.in.flags = uint32_t(R() & 0x8D5) | 0x202;
    for (int i = 0; i < 16; i++) { uint64_t v = pattern(); memcpy(c.in.mem + i * 8, &v, 8); }
    c.flagMask = 0xFFFFFFFF;
}
static void bytes(Case& c, std::initializer_list<int> l) { for (int v : l) c.code[c.len++] = uint8_t(v); }
static int regOf() { static const int k[6] = { 0, 1, 2, 3, 5, 7 }; return k[R() % 6]; }   // not ESP or ESI
static int rmByte(int reg, bool mem) { return mem ? reg << 3 | 6 : 0xC0 | reg << 3 | regOf(); }

static const int INT_FORMS = 28;
static void makeInt(Case& c, int form) {
    enum { CF = 1, PF = 4, AF = 16, ZF = 64, SF = 128, OF = 0x800 };
    common(c); c.kind = INT;
    fpuImage(c.in, false);
    for (int i = 0; i < 108; i++) if (i < 28) c.in.fpu[i] = 0;
    uint32_t w[3] = { 0xFFFF037F, 0xFFFF0000, 0xFFFFFFFF }; memcpy(c.in.fpu, w, 12);
    bool mem = R() & 1;
    int sz = int(R() % 3), wide = sz != 0;           // 0 byte, 1 word, 2 dword
    if (sz == 1) bytes(c, { 0x66 });
    int reg = sz ? regOf() : int(R() & 7);
    if (R() % 3 == 0) memcpy(c.in.mem, &c.in.r[R() & 7], 4);
    auto mr = [&](int g) { return sz ? rmByte(g, mem) : mem ? g << 3 | 6 : 0xC0 | g << 3 | int(R() & 7); };
    // In 64-bit mode SPL-DIL need a prefix, so AH-BH mean the same in both.
    if (form < 4) {                                  // MUL, IMUL, DIV, IDIV
        if (form >= 2 && R() % 4) {
            // A dividend that usually fits.
            c.in.r[2] = form == 2 ? uint32_t(R() % 0x7000) : (c.in.r[0] >> 31 ? 0xFFFFFFFFu : 0);
            if (!sz) c.in.r[0] &= form == 2 ? 0x3FFF : 0x1FFF;
        }
        bytes(c, { 0xF6 | wide, mr(4 + form) });
        c.flagMask = form < 2 ? CF | OF : 0;
    } else if (form < 11) {                          // shifts and rotates
        int g = form - 4; if (g == 6) g = 7;
        int how = int(R() % 3);
        unsigned n = 1;
        if (how == 0) { bytes(c, { 0xD0 | wide, mr(g) }); }
        else if (how == 1) { bytes(c, { 0xD2 | wide, mr(g) }); n = c.in.r[1] & 31; }
        else { bytes(c, { 0xC0 | wide, mr(g) }); n = unsigned(R() & 255); bytes(c, { int(n) }); n &= 31; }
        unsigned bits = 8u << sz;
        if (n) {
            if (n != 1) c.flagMask &= ~uint32_t(OF);
            if (g >= 4) c.flagMask &= ~uint32_t(AF);
            if (g >= 4 && g != 7 && n > bits) c.flagMask &= ~uint32_t(CF);
            if (g >= 4 && g != 7 && n == bits) c.flagMask &= ~uint32_t(CF);
        }
    } else if (form < 13) {                          // SHLD, SHRD
        if (!sz) { sz = 2; mem = false; reg = regOf(); }
        int base = form == 11 ? 0xA4 : 0xAC;
        unsigned n;
        if (R() & 1) { bytes(c, { 0x0F, base, rmByte(reg, mem) }); n = unsigned(R() & 255); if (sz == 1 && (n & 31) > 16) n &= 0xEF; bytes(c, { int(n) }); }
        else { if (sz == 1 && (c.in.r[1] & 31) > 16) c.in.r[1] &= ~16u; bytes(c, { 0x0F, base + 1, rmByte(reg, mem) }); n = c.in.r[1]; }
        n &= 31;
        if (n) c.flagMask &= ~uint32_t(AF | (n != 1 ? OF : 0));
        if (sz == 1 && n > 16) c.flagMask = 0;
    } else if (form < 15) {                          // BSF, BSR
        if (!sz) { sz = 2; mem = false; reg = regOf(); }
        bytes(c, { 0x0F, form == 13 ? 0xBC : 0xBD, rmByte(reg, mem) });
        c.flagMask = ZF;
    } else if (form == 15) { c.len = 0; bytes(c, { 0x0F, 0xC8 + regOf() }); }   // BSWAP
    else if (form == 16) bytes(c, { 0x0F, 0xC0 | wide, mr(reg) });              // XADD
    else if (form == 17) bytes(c, { 0x0F, 0xB0 | wide, mr(reg) });              // CMPXCHG
    else if (form == 18) {                           // CMPXCHG8B
        c.len = 0;
        if (R() & 1) bytes(c, { 0xF0 });
        if (R() & 1) { memcpy(&c.in.r[0], c.in.mem, 4); memcpy(&c.in.r[2], c.in.mem + 4, 4); }
        bytes(c, { 0x0F, 0xC7, 0x0E });
    } else if (form == 19) {                         // IMUL two and three operands
        if (!sz) { sz = 2; mem = false; reg = regOf(); }
        int k = int(R() % 3);
        if (k == 0) bytes(c, { 0x0F, 0xAF, rmByte(reg, mem) });
        else { bytes(c, { k == 1 ? 0x6B : 0x69, rmByte(reg, mem) }); int n = k == 1 ? 1 : sz * 2; for (int i = 0; i < n; i++) bytes(c, { int(R() & 255) }); }
        c.flagMask = CF | OF;
    } else if (form == 20) {                         // BT, BTS, BTR, BTC
        if (!sz) { sz = 2; mem = false; reg = regOf(); }
        int g = int(R() & 3);
        if (R() & 1) { bytes(c, { 0x0F, 0xBA, rmByte(4 + g, mem), int(R() & 255) }); }
        else { if (mem) c.in.r[reg] &= 0x1FF; if (sz == 1 && mem) c.in.r[reg] &= 0xFFFF; bytes(c, { 0x0F, 0xA3 | g << 3, rmByte(reg, mem) }); }
        c.flagMask = CF | ZF;
    } else if (form == 21) bytes(c, { int(R() & 7) << 3 | wide | (R() & 1 ? 2 : 0), mr(reg) });   // arithmetic
    else if (form == 22) bytes(c, { 0xF6 | wide, mr(2 + int(R() & 1)) });                         // NOT, NEG
    else if (form == 23) bytes(c, { 0xFE | wide, mr(int(R() & 1)) });                             // INC, DEC
    else if (form == 24) { if (!sz) { sz = 2; mem = false; reg = regOf(); } static const int k[4] = { 0xB6, 0xB7, 0xBE, 0xBF }; bytes(c, { 0x0F, k[R() & 3], rmByte(reg, true) }); }
    else if (form == 25) { c.len = 0; bytes(c, { 0x0F, 0x90 | int(R() & 15), 0x06 }); }           // SETcc
    else if (form == 26) { if (!sz) sz = 2; bytes(c, { R() & 1 ? 0x98 : 0x99 }); }                // CWDE, CDQ
    else { c.len = 0; if (R() & 1) bytes(c, { 0x86, mem ? reg << 3 | 6 : 0xC0 | int(R() & 63) }); else bytes(c, { 0x87, rmByte(regOf(), mem) }); }
    if (mem && c.code[0] == 0x66 && false) c.len = 0;
}

static const uint8_t MMX_OPS[] = {
    0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x6B, 0x6E, 0x6F, 0x74, 0x75, 0x76, 0x7E, 0x7F,
    0xD1, 0xD2, 0xD3, 0xD5, 0xD8, 0xD9, 0xDB, 0xDC, 0xDD, 0xDF, 0xE1, 0xE2, 0xE5, 0xE8, 0xE9, 0xEB, 0xEC, 0xED, 0xEF,
    0xF1, 0xF2, 0xF3, 0xF5, 0xF8, 0xF9, 0xFA, 0xFC, 0xFD, 0xFE, 0x77 };
static const int MMX_FORMS = int(sizeof MMX_OPS) + 8;
static void makeMmx(Case& c, int form) {
    common(c); c.kind = MMX;
    fpuImage(c.in, true);
    for (int i = 0; i < 8; i++) if (R() % 3) { uint64_t v = pattern(); memcpy(c.in.fpu + 28 + i * 10, &v, 8); if (R() & 1) memset(c.in.fpu + 36 + i * 10, 0xFF, 2); }
    if (form >= int(sizeof MMX_OPS)) {
        static const uint8_t k[8][2] = { { 0x71, 2 }, { 0x71, 4 }, { 0x71, 6 }, { 0x72, 2 }, { 0x72, 4 }, { 0x72, 6 }, { 0x73, 2 }, { 0x73, 6 } };
        auto& q = k[form - int(sizeof MMX_OPS)];
        bytes(c, { 0x0F, q[0], 0xC0 | q[1] << 3 | int(R() & 7), int(R() % 4 ? R() % 72 : R() & 255) });
        return;
    }
    int op = MMX_OPS[form], reg = int(R() & 7);
    bytes(c, { 0x0F, op });
    if (op == 0x77) return;
    if (R() & 1) bytes(c, { reg << 3 | 6 });
    else bytes(c, { 0xC0 | reg << 3 | (op == 0x6E || op == 0x7E ? regOf() : int(R() & 7)) });
}

static void makeFpu(Case& c) {
    common(c); c.kind = FPU;
    fpuImage(c.in, true);
    c.exact = R() % 3 == 0;
    // A whole number of tries finds an encoding the Pentium has.
    for (;;) {
        int op = 0xD8 + int(R() & 7), m = int(R() & 255);
        if (R() % 3 == 0) { op = 0xD9; m = 0xE0 | int(R() & 31); }
        if (m < 0xC0) m = (m & 0x38) | 6;
        int g = (m >> 3) & 7;
        if (m < 0xC0) {
            if ((op == 0xD9 && g == 1) || (op == 0xDB && (g == 1 || g == 4 || g == 6)) || (op == 0xDD && (g == 1 || g == 5)) || (op == 0xDF && g == 1)) continue;
        } else {
            if (op == 0xD9 && ((m > 0xD0 && m < 0xD8) || m == 0xE2 || m == 0xE3 || m == 0xE6 || m == 0xE7 || m == 0xEF)) continue;
            if (op == 0xDA && m != 0xE9) continue;
            if (op == 0xDB && (m < 0xE0 || m > 0xE4)) continue;
            if (op == 0xDD && m >= 0xF0) continue;
            if (op == 0xDE && g == 3 && m != 0xD9) continue;
            if (op == 0xDF && m > 0xE0) continue;
        }
        bytes(c, { op, m });
        if (m < 0xC0) {
            // An operand of the right kind.
            F80Ctx x; F80 v = number();
            if (op == 0xD8 || (op == 0xD9 && g < 4)) { uint32_t b = f80ToF32(v, x); if (R() % 12 == 0) b &= 0x807FFFFF; if (R() % 12 == 0) b |= 0x7F800000; memcpy(c.in.mem, &b, 4); }
            else if (op == 0xDC || (op == 0xDD && g < 4)) { uint64_t b = f80ToF64(v, x); if (R() % 12 == 0) b &= ~0x7FF0000000000000ull; if (R() % 12 == 0) b |= 0x7FF0000000000000ull; memcpy(c.in.mem, &b, 8); }
            else if (op == 0xDB && g == 5) { memcpy(c.in.mem, &v.m, 8); memcpy(c.in.mem + 8, &v.se, 2); }
            else if (op == 0xDF && g == 4) { for (int i = 0; i < 9; i++) c.in.mem[i] = uint8_t(R() % 10 << 4 | R() % 10); c.in.mem[9] = R() & 1 ? 0x80 : 0; }
            else if (op == 0xD9 && g == 5) { uint16_t w = uint16_t(R()); memcpy(c.in.mem, &w, 2); }
            else if (op == 0xDD && g == 4) { Ctx t; fpuImage(t, true); memcpy(c.in.mem, t.fpu, 108); }
            else if (op == 0xD9 && g == 4) { Ctx t; fpuImage(t, true); memcpy(c.in.mem, t.fpu, 28); }
        } else if (op == 0xD9 && m >= 0xF0) {
            // Arguments in the ranges Intel defines.
            auto st = [&](int i) { return c.in.fpu + 28 + i * 10; };
            uint16_t se; memcpy(&se, st(0) + 8, 2);
            int e = se & 0x7FFF;
            if (m == 0xF0 && e >= 16382 && e != 0x7FFF) se = uint16_t((se & 0x8000) | (16382 - R() % 20));
            if (m == 0xF9 && e >= 16381 && e != 0x7FFF) se = uint16_t((se & 0x8000) | (16380 - R() % 20));
            // The processor's own pi has 66 bits: keep away from big angles.
            if ((m == 0xFE || m == 0xFF || m == 0xFB || m == 0xF2) && e > 16383 + 8 && e < 16383 + 63) se = uint16_t((se & 0x8000) | (16383 + R() % 6));
            memcpy(st(0) + 8, &se, 2);
        }
        return;
    }
}

#endif

static std::map<std::string, long> badBy;
static long nBad = 0, nCases = 0;
static void check(const Case& c) {
    std::string w = compare(c);
    nCases++;
    if (w.empty()) return;
    nBad++;
    char k[32];
    if (c.kind == FPU) snprintf(k, sizeof k, "fpu %02X %s%X", c.code[0], c.code[1] < 0xC0 ? "/" : "", c.code[1] < 0xC0 ? c.code[1] >> 3 & 7 : c.code[0] == 0xD9 && c.code[1] >= 0xE0 ? c.code[1] : c.code[1] & 0xF8);
    else if (c.kind == MMX) snprintf(k, sizeof k, "mmx %02X %s", c.code[1], c.code[2] < 0xC0 ? "mem" : "reg");
    else snprintf(k, sizeof k, "int %02X %02X %02X", c.code[0], c.code[1], c.code[2]);
    if (badBy[k]++ < 3) {
        printf("%s (%s) cw=%04x sw=%04x tw=%04x flags=%x:%s\n", k, c.exact ? "exact" : "", c.in.fpu[0] | c.in.fpu[1] << 8, c.in.fpu[4] | c.in.fpu[5] << 8, c.in.fpu[8] | c.in.fpu[9] << 8, c.in.flags, w.c_str());
        Img i = img(c.in.fpu);
        if (c.kind != INT) printf("    st0=%04x:%016llx st1=%04x:%016llx mem=%016llx %04x\n", i.st[0].se, (unsigned long long)i.st[0].m, i.st[1].se, (unsigned long long)i.st[1].m, *(const unsigned long long*)c.in.mem, c.in.mem[8] | c.in.mem[9] << 8);
    }
}

static void speed() {
    struct { const char* name; std::initializer_list<int> code; } k[] = {
        { "integer", { 0x01, 0xD8, 0x8B, 0x0E, 0x31, 0xC1, 0x89, 0x4E, 0x04, 0x42 } },
        { "FPU (fld m32, fmul, fadd, fstp)", { 0xD9, 0x06, 0xD8, 0x4E, 0x04, 0xD8, 0x46, 0x08, 0xD9, 0x5E, 0x0C } },
        { "FPU extended (fld m80, fmul, fstp)", { 0xDB, 0x2E, 0xDC, 0xC8, 0xDD, 0x5E, 0x10 } },
        { "MMX", { 0x0F, 0x6F, 0x06, 0x0F, 0xFD, 0xC1, 0x0F, 0xE5, 0xC2, 0x0F, 0x7F, 0x46, 0x08 } } };
    for (auto& t : k) {
        uint8_t* p = RAM + CODE;
        cpu->r[CpuX86::ESI] = DATA;
        float f[4] = { 1.5f, 0.75f, 3.0f, 0 }; memcpy(RAM + DATA, f, 16);
        if (t.name[4] == 'e') memcpy(RAM + DATA, "\x01\x00\x00\x00\x00\x00\x00\x80\xFF\x3F", 10);
        int n = 0;
        for (int i = 0; i < 100; i++) for (int b : t.code) { *p++ = uint8_t(b); n++; }
        *p++ = 0xE9; int32_t d = -(n + 5); memcpy(p, &d, 4);
        cpu->eip = CODE; cpu->fpu5->reset();
        auto a = std::chrono::steady_clock::now();
        long steps = 5000000;
        for (long i = 0; i < steps; i++) cpu->step();
        double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count();
        printf("%-36s %.1f million a second\n", t.name, double(steps) / s / 1e6);
    }
}

// With CR0.NE clear an FPU error arrives as IRQ 13, before the next FPU
// instruction is done; the handler clears it and the instruction runs once.
static bool ferr() {
    static const uint8_t code[] = { 0xFB, 0xD9, 0x2E, 0xD9, 0xEE, 0xD9, 0xE8, 0xDE, 0xF1, 0x90, 0x90, 0xD9, 0xE8, 0xF4 };
    static const uint8_t handler[] = { 0xDB, 0xE2, 0x43, 0xCF };        // fnclex; inc ebx; iretd
    uint16_t cw = 0x37B;                 // divide by zero unmasked
    memcpy(RAM + CODE, code, sizeof code); memcpy(RAM + HANDLER, handler, sizeof handler); memcpy(RAM + DATA, &cw, 2);
    cpu->fpu5->reset(); cpu->cr0 &= ~uint32_t(CpuX86::CR0_NE);
    cpu->r[CpuX86::EBX] = 0; cpu->r[CpuX86::ESI] = DATA; cpu->r[CpuX86::ESP] = 0x9000;
    cpu->eflags = 2; cpu->eip = CODE;
    for (int i = 0; i < 50 && !cpu->halted; i++) cpu->step();
    bool ok = cpu->halted && cpu->r[CpuX86::EBX] == 1 && cpu->x87.top == 5 && !(cpu->x87.sw & 0x80);
    cpu->cr0 |= CpuX86::CR0_NE; cpu->halted = false;
    printf("FPU error as an interrupt: %s\n", ok ? "right" : "WRONG");
    return ok;
}

int main(int argc, char** argv) {
    setup();
    std::string a1 = argc > 1 ? argv[1] : "100000";
    if (a1 == "speed") { speed(); return 0; }
    if (a1 == "play") {
        FILE* f = fopen(argc > 2 ? argv[2] : "p5.vec", "rb");
        if (!f) { printf("no vectors\n"); return 1; }
        Case c;
        while (fread(static_cast<void*>(&c), sizeof c, 1, f) == 1) check(c);
        fclose(f);
        printf("%ld recorded cases, %ld differ\n", nCases, nBad);
        return !ferr() || nBad;
    }
#if defined(__x86_64__)
    long n = atol(a1.c_str());
    R.seed(argc > 2 ? strtoull(argv[2], nullptr, 0) : 1);
    FILE* rec = argc > 4 && !strcmp(argv[3], "record") ? fopen(argv[4], "wb") : nullptr;
    for (int kind = 0; kind < 3; kind++) {
        long b0 = nBad, c0 = nCases;
        for (long i = 0; i < n; i++) {
            Case c;
            if (kind == 0) makeInt(c, int(i % INT_FORMS)); else if (kind == 1) makeMmx(c, int(i % MMX_FORMS)); else makeFpu(c);
            native(c);
            if (rec) fwrite(&c, sizeof c, 1, rec);
            check(c);
        }
        static const char* N[3] = { "integer", "MMX", "FPU" };
        printf("%-8s %ld cases, %ld differ\n", N[kind], nCases - c0, nBad - b0);
    }
    if (rec) fclose(rec);
    for (auto& k : badBy) printf("  %-16s %ld\n", k.first.c_str(), k.second);
    return !ferr() || nBad;
#else
    printf("only the recorded cases can be run here: p5test play file\n");
    return 1;
#endif
}
