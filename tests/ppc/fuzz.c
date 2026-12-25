/* Runs random PowerPC instructions and prints what each did to the registers,
   memory and flags: run under qemu-ppc and ppctest, which should agree.
   powerpc-linux-gnu-gcc -O1 -mcpu=750 -static -nostdlib -fno-pic -no-pie -Wl,-N -o fuzz.elf fuzz.c */
typedef unsigned u32; typedef unsigned long long u64;
static long sys(long n, long a, long b, long c) { register long r0 asm("r0") = n, r3 asm("r3") = a, r4 asm("r4") = b, r5 asm("r5") = c; asm volatile("sc" : "+r"(r3), "+r"(r0), "+r"(r4), "+r"(r5) : : "memory", "cr0", "ctr", "xer", "r6", "r7", "r8", "r9", "r10", "r11", "r12"); return r3; }
static char out[65536]; static int on;
static void flush(void) { sys(4, 1, (long)out, on); on = 0; }
static void hex(u64 v, int n) { while (n--) out[on++] = "0123456789abcdef"[(v >> (4 * n)) & 15]; out[on++] = ' '; if (on > 65000) flush(); }
static u64 seed;
static u32 rnd(void) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return (u32)(seed >> 33) ^ (u32)(seed >> 20); }
struct ctx { u32 g[32]; u32 cr, xer, ctr, lr; u64 fpscr; u64 f[8]; };
static struct ctx c; static u32 code[16] __attribute__((aligned(32))); static u32 mem[64] __attribute__((aligned(32)));
extern void go(struct ctx*, void*);
asm(".globl go\ngo: stwu 1,-128(1)\n mflr 0\n stw 0,132(1)\n stmw 13,40(1)\n mr 31,3\n mr 30,4\n"
    "lfd 0,144(31)\n mtfsf 255,0\n lfd 0,152(31)\n lfd 1,160(31)\n lfd 2,168(31)\n lfd 3,176(31)\n lfd 4,184(31)\n lfd 5,192(31)\n lfd 6,200(31)\n lfd 7,208(31)\n"
    "lwz 0,128(31)\n mtcr 0\n lwz 0,132(31)\n mtxer 0\n lwz 0,136(31)\n mtctr 0\n mtlr 30\n"
    "lwz 3,12(31)\n lwz 4,16(31)\n lwz 5,20(31)\n lwz 6,24(31)\n lwz 7,28(31)\n lwz 8,32(31)\n lwz 9,36(31)\n lwz 10,40(31)\n lwz 11,44(31)\n lwz 12,48(31)\n"
    "blrl\n"
    "stw 3,12(31)\n stw 4,16(31)\n stw 5,20(31)\n stw 6,24(31)\n stw 7,28(31)\n stw 8,32(31)\n stw 9,36(31)\n stw 10,40(31)\n stw 11,44(31)\n stw 12,48(31)\n"
    "mfcr 0\n stw 0,128(31)\n mfxer 0\n stw 0,132(31)\n mfctr 0\n stw 0,136(31)\n"
    "stfd 0,152(31)\n stfd 1,160(31)\n stfd 2,168(31)\n stfd 3,176(31)\n stfd 4,184(31)\n stfd 5,192(31)\n stfd 6,200(31)\n stfd 7,208(31)\n mffs 0\n stfd 0,144(31)\n"
    "lmw 13,40(1)\n lwz 0,132(1)\n mtlr 0\n addi 1,1,128\n blr\n");
/* op31's: arithmetic (with OE allowed), logic (D,A,B alike) */
static const short AR[] = { 266, 10, 138, 234, 202, 40, 8, 136, 232, 200, 104, 235, 459, 491 };
static const short LG[] = { 28, 60, 124, 284, 316, 412, 444, 476, 24, 536, 26, 922, 954, 792, 824, 11, 75 };
static const short LD[] = { 23, 87, 279, 343, 534, 790, 20, 55, 119, 311, 375, 533 }, ST[] = { 151, 215, 407, 662, 918, 183, 247, 439, 661 };
static const char LDD[] = { 32, 34, 40, 42, 33, 35, 41, 43 }, STD[] = { 36, 38, 44, 37, 39, 45 };
static const char FA[] = { 18, 20, 21, 25, 28, 29, 30, 31 };
static u32 val(void) { static const u32 S[] = { 0, 1, 0xFFFFFFFF, 0x80000000, 0x7FFFFFFF, 31, 32, 63, 0x8000, 0xFFFF8000 }; u32 r = rnd() & 7; return r < 3 ? S[rnd() % 10] : r == 3 ? rnd() & 63 : rnd(); }
static u64 fval(int single) {
    static const u32 S[] = { 0, 0x80000000, 0x7FF00000, 0xFFF00000, 0x7FF80000, 0x3FF00000, 0xBFF00000, 0x40000000, 0x7FEFFFFF, 0x00100000, 0x47EFFFFF, 0x38100000, 0x36A00000, 0x41DFFFFF, 0xC1E00000 };
    u32 r = rnd() & 15; u64 v;
    if (r < 4) return (u64)S[rnd() % 15] << 32;
    if (r == 4) v = 0x7FF0000000000000ull | (u64)(rnd() & 0xFFFFF) << 32 | rnd();      /* either sort of NaN */
    else if (r < 9) v = (u64)((rnd() & 0x800FFFFF) | (0x3F0 + (rnd() & 31)) << 20) << 32 | rnd();
    else if (r < 12) v = (u64)((rnd() & 0x800FFFFF) | (0x370 + (rnd() & 255)) << 20) << 32 | rnd();
    else v = (u64)rnd() << 32 | rnd();
    if (single && r != 4) v &= ~0x1FFFFFFFull;
    return v;
}
static u32 R(void) { return 3 + rnd() % 9; }
static u32 F(void) { return rnd() & 7; }
static u32 pick(int* ismem) {
    u32 d = R(), a = R(), b = R(), rc = rnd() & 1, k = rnd() % 26; *ismem = 0;
    switch (k) {
    case 0: case 1: case 2: { u32 x = AR[rnd() % 14]; if (x == 234 || x == 202 || x == 232 || x == 200 || x == 104) b = 0; return 31u << 26 | d << 21 | a << 16 | b << 11 | (rnd() & 1) << 10 | x << 1 | rc; }
    case 3: case 4: case 5: { u32 x = LG[rnd() % 17]; if (x == 26 || x == 922 || x == 954) b = 0; else if (x == 824) b = rnd() & 31; return 31u << 26 | d << 21 | a << 16 | b << 11 | x << 1 | rc; }
    case 6: { static const char O[] = { 7, 8, 12, 13, 14, 15 }; return (u32)O[rnd() % 6] << 26 | d << 21 | a << 16 | (rnd() & 0xFFFF); }
    case 7: return (24 + rnd() % 6) << 26 | d << 21 | a << 16 | (rnd() & 0xFFFF);
    case 8: case 9: { u32 o = rnd() % 3; if (o != 2) b = rnd() & 31; return (o == 2 ? 23 : 20 + o) << 26 | d << 21 | a << 16 | b << 11 | (rnd() & 0x3FF) << 1 | rc; }
    case 10: return (10 + (rnd() & 1)) << 26 | (rnd() & 7) << 23 | a << 16 | (rnd() & 0xFFFF);
    case 11: return 31u << 26 | (rnd() & 7) << 23 | a << 16 | b << 11 | (rnd() & 1) << 6;
    case 12: { static const short O[] = { 33, 129, 193, 225, 257, 289, 417, 449 }; return 19u << 26 | (rnd() & 0x7FFF) << 11 | (u32)O[rnd() & 7] << 1; }
    case 13: { u32 w = rnd() & 3; return w == 0 ? 31u << 26 | d << 21 | 19 << 1 : w == 1 ? 31u << 26 | d << 21 | (rnd() & 255) << 12 | 144 << 1 : w == 2 ? 31u << 26 | (rnd() & 7) << 23 | 512 << 1 : 19u << 26 | (rnd() & 7) << 23 | (rnd() & 7) << 18; }
    case 14: *ismem = 1; { u32 o = LDD[rnd() & 7]; return o << 26 | d << 21 | 12 << 16 | (rnd() & 0x7F); }
    case 15: *ismem = 1; return (u32)STD[rnd() % 6] << 26 | d << 21 | 12 << 16 | (rnd() & 0x7F);
    case 16: *ismem = 2; return 31u << 26 | d << 21 | 12 << 16 | 11 << 11 | (u32)((rnd() & 1) ? LD[rnd() % 12] : ST[rnd() % 9]) << 1;
    case 17: *ismem = 3; { u32 o = 48 + (rnd() & 7); return o << 26 | F() << 21 | 12 << 16 | (rnd() & 0x7C); }
    case 18: { u32 x = rnd() % 8; static const short X[] = { 40, 72, 136, 264, 12, 14, 15, 583 }; return 63u << 26 | F() << 21 | (x == 7 ? 0 : F() << 11) | (u32)X[x] << 1 | rc; }
    case 19: return 63u << 26 | (rnd() & 7) << 23 | F() << 16 | F() << 11 | ((rnd() & 1) ? 64 : 0);
    case 20: return 63u << 26 | F() << 21 | F() << 16 | F() << 11 | F() << 6 | 23 << 1 | rc;
    case 21: { u32 x = rnd() % 4; return x == 0 ? 63u << 26 | (rnd() & 7) << 23 | (rnd() & 7) << 18 | 64 << 1 : x == 1 ? 63u << 26 | (rnd() & 31) << 21 | (rnd() & 1 ? 38 : 70) << 1 | rc : 63u << 26 | (rnd() & 7) << 23 | (rnd() & 15) << 12 | 134 << 1 | rc; }
    case 22: case 23: { u32 x = FA[rnd() & 7]; return 59u << 26 | F() << 21 | F() << 16 | (x == 25 ? 0 : F() << 11) | (x < 25 ? 0 : F() << 6) | x << 1 | rc; }
    default: { u32 x = FA[rnd() & 7]; return 63u << 26 | F() << 21 | F() << 16 | (x == 25 ? 0 : F() << 11) | (x < 25 ? 0 : F() << 6) | x << 1 | rc; }
    }
}
void start2(long* sp) {
    u32 first = 0, n = 0; char* s;
    if (sp[0] > 1) for (s = (char*)sp[2]; *s; s++) first = first * 10 + *s - '0';
    if (sp[0] > 2) for (s = (char*)sp[3]; *s; s++) n = n * 10 + *s - '0';
    for (u32 t = first; t < first + n; t++) {
        int i, m; seed = t * 0x9E3779B97F4A7C15ull + 12345; rnd(); rnd();
        for (i = 3; i < 13; i++) c.g[i] = val();
        c.cr = rnd(); c.xer = rnd() & 0xE000007F; if ((c.xer & 127) > 40) c.xer &= ~96; c.ctr = val();
        int sg = rnd() & 1;
        for (i = 0; i < 8; i++) c.f[i] = fval(sg);
        c.fpscr = (rnd() & 7) ? 0 : rnd() & 3;
        for (i = 0; i < 64; i++) mem[i] = rnd();
        u32 op = pick(&m);
        if (m) { c.g[12] = (u32)(mem + 8); c.g[11] = rnd() & 0x7F; if ((op >> 26) == 31 && (op >> 1 & 1023) == 20) c.g[11] &= ~3; if ((op >> 26) == 31 && (op >> 1 & 1023) == 533) { op = (op & ~0x03E00000) | 3 << 21; if ((c.xer & 127) > 32) c.xer &= ~127; } if (m == 3) for (i = 0; i < 64; i += 2) { u64 v = fval(sg); mem[i] = v >> 32; mem[i + 1] = v; } }
        code[0] = op; code[1] = 0x4E800020;
        asm volatile("dcbst 0,%0\n sync\n icbi 0,%0\n sync\n isync" : : "r"(code) : "memory");
        hex(t, 8); hex(op, 8);
        for (i = 3; i < 13; i++) hex(c.g[i], 8);
        out[on - 1] = '|';
        for (i = 0; i < 8; i++) hex(c.f[i], 16);
        out[on++] = '>';
        go(&c, code);
        for (i = 3; i < 13; i++) hex(c.g[i], 8);
        hex(c.cr, 8); hex(c.xer, 8); hex(c.ctr, 8); hex((u32)c.fpscr, 8);
        for (i = 0; i < 8; i++) hex(c.f[i], 16);
        if (m) { u32 h = 0; for (i = 0; i < 64; i++) h = h * 31 + mem[i]; hex(h, 8); }
        out[on++] = '\n';
    }
    flush(); sys(1, 0, 0, 0);
}
asm(".globl _start\n_start: mr 3,1\n stwu 1,-64(1)\n bl start2\n");
