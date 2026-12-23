// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Test program for the Cirrus GD5446: runs on Kilobyte's card and on QEMU's,
// and writes checksums of video memory to port E9h so the two can be compared.
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32;
static inline void outb(u16 p, u8 v) { __asm__ volatile("outb %0,%1" :: "a"(v), "Nd"(p)); }
static inline void outw(u16 p, u16 v) { __asm__ volatile("outw %0,%1" :: "a"(v), "Nd"(p)); }
static inline void outl(u16 p, u32 v) { __asm__ volatile("outl %0,%1" :: "a"(v), "Nd"(p)); }
static inline u8 inb(u16 p) { u8 v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline u32 inl(u16 p) { u32 v; __asm__ volatile("inl %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static void ch(char c) { outb(0xE9, (u8)c); }
static void str(const char* s) { while (*s) ch(*s++); }
static void hex(u32 v, int n) { while (n--) ch("0123456789abcdef"[(v >> (n * 4)) & 15]); }
static void val(const char* s, u32 v, int n) { str(s); hex(v, n); }
void* memset(void* d, int c, u32 n) { u8* p = d; while (n--) *p++ = (u8)c; return d; }
void* memcpy(void* d, const void* s, u32 n) { u8* p = d; const u8* q = s; while (n--) *p++ = *q++; return d; }

static u32 seed = 12345;
static u32 rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static u32 pick(u32 n) { return (rnd() >> 7) % n; }

static volatile u8 *lfb, *mm;
#define WIN ((volatile u8*)0xA0000)
static void sr(u8 i, u8 v) { outw(0x3C4, (u16)(i | (v << 8))); }
static void gr(u8 i, u8 v) { outw(0x3CE, (u16)(i | (v << 8))); }
static void cr(u8 i, u8 v) { outw(0x3D4, (u16)(i | (v << 8))); }
static u8 rsr(u8 i) { outb(0x3C4, i); return inb(0x3C5); }
static u8 rgr(u8 i) { outb(0x3CE, i); return inb(0x3CF); }
static u8 rcr(u8 i) { outb(0x3D4, i); return inb(0x3D5); }
static void hdr(u8 v) { inb(0x3C8); inb(0x3C6); inb(0x3C6); inb(0x3C6); inb(0x3C6); outb(0x3C6, v); inb(0x3C8); }

static u32 pciAddr;
static u32 pciRd(u32 r) { outl(0xCF8, pciAddr | r); return inl(0xCFC); }
static int findCard(void) {
    for (u32 d = 0; d < 32; d++) {
        pciAddr = 0x80000000u | (d << 11);
        if (pciRd(0) == 0x00B81013) {
            lfb = (volatile u8*)(pciRd(0x10) & ~15u); mm = (volatile u8*)(pciRd(0x14) & ~15u);
            return 1;
        }
    }
    return 0;
}

#define AREA 0x40000u                       /* the tests stay in this much */
static u32 base;                            /* from here */
static u32 sum(u32 a, u32 n) {
    u32 h = 0x811C9DC5; volatile u32* p = (volatile u32*)(lfb + a);
    for (n >>= 2; n--; ) { h ^= *p++; h *= 0x01000193; h ^= h >> 15; }
    return h;
}
static void noise(void) { volatile u32* p = (volatile u32*)(lfb + base); for (u32 i = 0; i < AREA / 4; i++) p[i] = rnd(); }

static const u8 rops[16] = { 0x00,0x05,0x06,0x09,0x0b,0x0d,0x0e,0x50,0x59,0x6d,0x90,0x95,0xad,0xd0,0xd6,0xda };
struct blt { u32 w, h, dp, sp, d, s, fg, bg; u8 mode, rop, ext, clip; u16 key; };
static int via;                             /* 0 ports, 1 BAR1, 2 B8000, 3 top of the aperture */
static volatile u8* regs;
static void setVia(int v) {
    via = v;
    sr(0x17, v == 2 ? 0x04 : v == 3 ? 0x44 : 0);
    regs = v == 1 ? mm + 0x100 : v == 2 ? (volatile u8*)0xB8000 : lfb + 0x3FFF00;
}
static void start(struct blt* b, int autos) {
    if (via) {
        volatile u32* r = (volatile u32*)regs;
        r[0] = b->bg; r[1] = b->fg;
        r[2] = (b->w - 1) | ((b->h - 1) << 16);
        r[3] = b->dp | (b->sp << 16);
        r[5] = b->s | ((u32)b->clip << 24);
        r[6] = b->mode | ((u32)b->rop << 16) | ((u32)b->ext << 24);
        r[7] = b->key;
        if (autos) { regs[0x40] = 0x80; r[4] = b->d; }
        else { r[4] = b->d; regs[0x40] = 0x02; }
        return;
    }
    gr(0, b->bg); gr(0x10, b->bg >> 8); gr(0x12, b->bg >> 16); gr(0x14, b->bg >> 24);
    gr(1, b->fg); gr(0x11, b->fg >> 8); gr(0x13, b->fg >> 16); gr(0x15, b->fg >> 24);
    gr(0x20, b->w - 1); gr(0x21, (b->w - 1) >> 8); gr(0x22, b->h - 1); gr(0x23, (b->h - 1) >> 8);
    gr(0x24, b->dp); gr(0x25, b->dp >> 8); gr(0x26, b->sp); gr(0x27, b->sp >> 8);
    gr(0x2C, b->s); gr(0x2D, b->s >> 8); gr(0x2E, b->s >> 16); gr(0x2F, b->clip);
    gr(0x30, b->mode); gr(0x32, b->rop); gr(0x33, b->ext); gr(0x34, b->key); gr(0x35, b->key >> 8);
    if (autos) gr(0x31, 0x80);
    gr(0x28, b->d); gr(0x29, b->d >> 8); gr(0x2A, b->d >> 16);
    if (!autos) gr(0x31, 0x02);
}
static void done(const char* cat, int n, struct blt* b) {
    u8 st = via ? regs[0x40] : rgr(0x31);
    if (st & 1) str("BUSY ");
    if (via) regs[0x40] = 4; else gr(0x31, 4);
    if (via) regs[0x40] = 0; else gr(0x31, 0);
    str(cat); val(" ", n, 3); val(" m", b->mode, 2); val(" x", b->ext, 2); val(" r", b->rop, 2); val(" c", b->clip, 2);
    val(" w", b->w, 4); val(" h", b->h, 3); val(" d", b->d, 6); val("/", b->dp, 4); val(" s", b->s, 6); val("/", b->sp, 4);
    val(" v", via, 1); val(" st", st, 2); val(" = ", sum(base, AREA), 8); ch('\n');
}
static void depth(int pw) {                 /* what the display is said to be: QEMU aligns patterns by it */
    static const u8 s7[5] = { 0, 0x11, 0x17, 0x15, 0x19 };
    sr(7, s7[pw]); hdr(pw == 1 ? 0 : pw == 2 ? 0xC1 : 0xC5);
}
static void common(struct blt* b, int pw) {
    b->fg = rnd(); b->bg = rnd(); b->key = rnd(); b->clip = 0; b->ext = 0;
    b->rop = rops[pick(16)];
    b->w = (1 + pick(150)) * pw; b->h = 1 + pick(40);
    b->dp = b->w + pick(300); b->dp = (b->dp + 11) / 12 * 12; b->sp = b->w + pick(300); b->sp = (b->sp + 11) / 12 * 12;
    b->d = base + 12 * pick(2000); b->s = base + 0x20000 + 12 * pick(2000);
}
static void sendTo(int where, volatile u8* at, u32 dwords) {
    volatile u32* p = (volatile u32*)at;
    for (u32 i = 0; i < dwords; i++) {
        u32 v = rnd();
        if (where == 1) { p[0] = v; }                               /* the address does not matter */
        else p[i & 1023] = v;
    }
}

static void blts(void) {
    struct blt b;
    int i;
    noise(); for (i = 0; i < 160; i++) {             /* copies up, apart */
        int pw = 1 + pick(4); depth(pw); common(&b, pw); setVia(i & 3); b.mode = (pw - 1) << 4; b.rop = rops[i & 15];
        b.d += pick(4); b.s += pick(4);
        start(&b, via && (i & 4)); done("copy", i, &b);
    }
    noise(); for (i = 0; i < 128; i++) {             /* copies within themselves, up and down */
        int pw = 1 + pick(4); depth(pw); common(&b, pw); setVia(i & 3); b.sp = b.dp; b.rop = rops[(i >> 1) & 15];
        b.s = base + 0x8000 + pick(0x8000);
        u32 off = pick(8) * b.dp + pick(40);
        if (i & 1) { b.mode = 1; b.d = b.s + off; u32 last = (b.h - 1) * b.dp + b.w - 1; b.s += last; b.d += last; }
        else { b.mode = 0; b.d = b.s - off; }
        start(&b, 0); done("move", i, &b);
    }
    noise(); for (i = 0; i < 128; i++) {             /* wrong-way overlaps that repeat bytes */
        common(&b, 1); depth(1); setVia(0); b.sp = b.dp; b.rop = rops[(i >> 1) & 15]; b.s = base + 0x8000;
        u32 off = 1 + pick(20);
        if (i & 1) { b.mode = 1; b.d = b.s - off; } else { b.mode = 0; b.d = b.s + off; }
        start(&b, 0); done("smear", i, &b);
    }
    noise(); for (i = 0; i < 128; i++) {             /* solid fill */
        int pw = 1 + (i >> 4) % 4; depth(pw); common(&b, pw); setVia(i & 3); b.mode = 0xC0 | (pw - 1) << 4; b.ext = 4; b.rop = rops[i & 15];
        start(&b, via && (i & 8)); done("fill", i, &b);
    }
    noise(); for (i = 0; i < 192; i++) {             /* colour expansion from the screen */
        int pw = 1 + i % 4; depth(pw); common(&b, pw); setVia(i & 3); b.mode = 0x80 | (pw - 1) << 4; b.rop = rops[(i >> 2) & 15];
        int clear = pw == 3 || pick(2);
        if (clear) { b.mode |= 8; if (pick(2)) { b.ext = 2; b.bg = b.fg; } }
        if (pick(2)) b.clip = pw == 3 ? 3 * pick(8) : pick(8);  /* QEMU 8.2 goes wrong from 24 bytes up */
        if (b.clip * pw >= b.w) b.clip = 0;
        start(&b, 0); done("expand", i, &b);
    }
    noise(); for (i = 0; i < 128; i++) {             /* 8x8 patterns, mono */
        int pw = 1 + i % 4; depth(pw); common(&b, pw); setVia(i & 3); b.mode = 0xC0 | (pw - 1) << 4; b.rop = rops[(i >> 2) & 15];
        b.s &= ~255u;
        if (pw == 3 || pick(2)) { b.mode |= 8; if (pick(2)) { b.ext = 2; b.bg = b.fg; } }
        if (pick(2)) b.clip = pw == 3 ? 3 * pick(8) : pick(8);
        if (b.clip * pw >= b.w) b.clip = 0;
        start(&b, 0); done("mono", i, &b);
    }
    noise(); for (i = 0; i < 128; i++) {             /* 8x8 patterns, colour */
        int pw = 1 + i % 4; depth(pw); common(&b, pw); setVia(i & 3); b.mode = 0x40 | (pw - 1) << 4; b.rop = rops[(i >> 2) & 15];
        b.s &= ~255u;
        if (pw != 3 && pick(2)) b.clip = pick(8);
        if (b.clip * pw >= b.w) b.clip = 0;
        start(&b, 0); done("tile", i, &b);
    }
    noise(); for (i = 0; i < 96; i++) {              /* key colour */
        int pw = 1 + (i & 1); depth(pw); common(&b, pw); setVia(i & 3); b.mode = 8 | (pw - 1) << 4; b.rop = (i & 6) ? 0x0d : rops[pick(16)];
        /* a source with a few colours, so the key turns up */
        for (u32 k = 0; k < 0x4000; k++) ((volatile u16*)(lfb + base + 0x20000))[k] = (u16)(0x1111 * pick(4));
        b.s = base + 0x20000; b.key = (u16)(0x1111 * pick(4));
        if (i & 8) { b.mode |= 1; b.s += (b.h - 1) * b.sp + b.w - 1; b.d += (b.h - 1) * b.dp + b.w - 1; }
        start(&b, 0); done("key", i, &b);
    }
    noise(); for (i = 0; i < 160; i++) {             /* data from the CPU: pixels */
        int pw = 1 + i % 4; depth(pw); common(&b, pw); setVia(i % 3); b.mode = 4 | (pw - 1) << 4; b.rop = rops[(i >> 2) & 15];
        if (pw <= 2 && pick(3) == 0) b.mode |= 8;
        int where = (i / 3) % 3;
        start(&b, 0);
        sendTo(where, where == 0 ? WIN : where == 1 ? lfb + 0x1000 : lfb + 0x1000000, (b.w + 3) / 4 * b.h);
        done("host", i, &b);
    }
    noise(); for (i = 0; i < 192; i++) {             /* data from the CPU: bits, to be expanded */
        int pw = 1 + i % 4; depth(pw); common(&b, pw); setVia(i % 3); b.mode = 0x84 | (pw - 1) << 4; b.rop = rops[(i >> 2) & 15];
        if (pw == 3 || pick(2)) { b.mode |= 8; if (pick(2)) { b.ext = 2; b.bg = b.fg; } }
        if (pick(2)) b.clip = pw == 3 ? 3 * pick(8) : pick(8);
        if (b.clip * pw >= b.w) b.clip = 0;
        int where = (i / 3) % 3;
        if (where != 2) b.h = (b.h + 3) & ~3;                       /* else QEMU writes the spare bytes to memory */
        start(&b, 0);
        sendTo(where, where == 0 ? WIN : where == 1 ? lfb + 0x1000 : lfb + 0x1000000, ((b.w / pw + 7) / 8 * b.h + 3) / 4);
        done("text", i, &b);
    }
    setVia(0); depth(1); gr(0x2F, 0); gr(0x33, 0);
}

/* Banked windows, extended write modes, latches */
static void banks(void) {
    int i;
    depth(1); setVia(0); base = 0x80000; noise();
    for (i = 0; i < 160; i++) {
        u8 b = 0;
        if (i & 1) b |= 1;                  /* two banks */
        if (i & 2) b |= 0x20;               /* 16K steps */
        int shift = (b & 0x20) ? 14 : 12;
        int kind = (i >> 2) % 5;            /* plain, by 8, modes 4 and 5 by 8, mode 4 and 5 by 16, mode 5 without by 8 */
        int by = 0, wm = 0;
        if (kind == 1) { b |= 2; by = 3; }
        if (kind == 2) { b |= 6; by = 3; wm = 4 + pick(2); }
        if (kind == 3) { b |= 0x14; by = 4; wm = 4 + pick(2); }
        if (kind == 4) { b |= 4; wm = 4 + pick(2); }
        gr(0x0B, b); gr(5, 0x40 | wm); sr(2, 0xFF);
        gr(0, rnd()); gr(1, rnd()); gr(0x10, rnd()); gr(0x11, rnd());
        u32 lo = ((base >> by) >> shift) + pick(((AREA - 0x8000) >> by >> shift) + 1), hi = ((base >> by) >> shift) + pick(((AREA - 0x8000) >> by >> shift) + 1);
        gr(9, lo); gr(10, hi);
        u32 span = 0x8000 >> by;
        u32 r = 0;
        for (int k = 0; k < 300; k++) {
            u32 a = pick(span - 32) + ((b & 1) && pick(2) ? 0x8000 : 0);
            if (by == 0 && kind == 0) {
                switch (pick(6)) {
                case 0: WIN[a] = rnd(); break;
                case 1: *(volatile u16*)(WIN + a) = rnd(); break;
                case 2: *(volatile u32*)(WIN + a) = rnd(); break;
                case 3: r = r * 31 + WIN[a]; break;
                case 4: r = r * 31 + *(volatile u16*)(WIN + a); break;
                case 5: r = r * 31 + *(volatile u32*)(WIN + a); break;
                }
            } else if (kind == 1) { r = r * 31 + WIN[a]; }
            else if (pick(2)) WIN[a] = rnd(); else *(volatile u32*)(WIN + a) = rnd();
        }
        u8 g9 = rgr(9);
        gr(0x0B, 0); gr(5, 0x40); gr(9, 0); gr(10, 0); sr(2, 0x0F); gr(0, 0); gr(1, 0);
        val("bank ", i, 3); val(" b", b, 2); val(" wm", wm, 1); val(" ", g9, 2); val(" r", r, 8); val(" = ", sum(base, AREA), 8); ch('\n');
    }
}

/* The VGA's own planar pipeline */
static void planar(void) {
    int i;
    setVia(0); depth(1); base = 0; noise();
    sr(7, 0); sr(4, 6); gr(5, 0); gr(6, 5); gr(9, 0); gr(0x0B, 0);
    for (i = 0; i < 160; i++) {
        int chain = i >= 128;
        u32 r = 0;
        sr(4, 6);
        for (int k = 0; k < 120; k++) {
            sr(2, pick(16)); gr(0, pick(16)); gr(1, pick(16)); gr(2, pick(16)); gr(3, pick(32)); gr(4, pick(4)); gr(7, pick(16)); gr(8, rnd());
            gr(5, pick(4) | (pick(2) << 3));
            if (chain) { sr(4, 6); }
            r = r * 31 + WIN[pick(65536)];
            WIN[pick(65536)] = rnd();
            r = r * 31 + *(volatile u16*)(WIN + pick(65535));
            *(volatile u32*)(WIN + pick(65532)) = rnd();
        }
        gr(0, 0); gr(1, 0); gr(3, 0); gr(8, 0xFF); gr(5, 0); sr(2, 15); gr(4, 0);
        val("planar ", i, 3); val(" r", r, 8); val(" = ", sum(0, AREA), 8); ch('\n');
    }
}

static void registers(void) {
    static const u8 s[] = { 7,8,9,10,11,12,13,14,0x12,0x13,0x14,0x15,0x16,0x1b,0x1c,0x1d,0x1e,0x1f };
    static const u8 g[] = { 2,3,4,7,8,9,10,11,0x10,0x11,0x12,0x13,0x14,0x15,0x20,0x21,0x22,0x23,0x24,0x25,0x26,0x27,0x28,0x29,0x2a,0x2c,0x2d,0x2e,0x2f,0x30,0x32,0x33,0x34,0x35,0x38,0x39 };
    static const u8 c[] = { 0x0c,0x0d,0x0e,0x0f,0x13,0x19,0x1a,0x1b,0x1c,0x1d };
    u32 i;
    val("id ", rcr(0x27), 2); val(" sr17 ", rsr(0x17), 2); val(" sr0f ", rsr(0x0F), 2); val(" sr15 ", rsr(0x15), 2); ch('\n');
    sr(6, 0x12); val("sr6 ", rsr(6), 2); sr(6, 0); val(" ", rsr(6), 2); sr(6, 0x92); val(" ", rsr(6), 2); ch('\n');
    for (i = 0; i < sizeof s; i++) { u8 o = rsr(s[i]); if (s[i] == 8) continue; sr(s[i], 0x5A & (s[i] == 0x12 ? 4 : 0xFF)); val("sr", s[i], 2); val(" ", rsr(s[i]), 2); sr(s[i], o); ch(' '); }
    ch('\n');
    for (i = 0; i < sizeof g; i++) { u8 o = rgr(g[i]); u8 m = g[i] == 3 ? 0x1F : g[i] == 2 || g[i] == 7 ? 15 : g[i] == 4 ? 3 : 0xFF; gr(g[i], 0xA5 & m); val("gr", g[i], 2); val(" ", rgr(g[i]), 2); gr(g[i], o); ch(' '); }
    ch('\n');
    for (i = 0; i < sizeof c; i++) { u8 o = rcr(c[i]); cr(c[i], 0xC3); val("cr", c[i], 2); val(" ", rcr(c[i]), 2); cr(c[i], o); ch(' '); }
    ch('\n');
    hdr(0xC5); inb(0x3C8); inb(0x3C6); inb(0x3C6); inb(0x3C6); inb(0x3C6); val("hdr ", inb(0x3C6), 2); inb(0x3C8); hdr(0); ch('\n');
    /* the palette and the cursor's three extra colours */
    u32 h = 0;
    outb(0x3C8, 0); for (i = 0; i < 768; i++) outb(0x3C9, (u8)(i * 7) & 63);
    sr(0x12, 2);
    outb(0x3C8, 0); outb(0x3C9, 1); outb(0x3C9, 2); outb(0x3C9, 3); outb(0x3C8, 15); outb(0x3C9, 61); outb(0x3C9, 62); outb(0x3C9, 63);
    outb(0x3C7, 0); for (i = 0; i < 3; i++) h = h * 31 + inb(0x3C9);
    outb(0x3C7, 15); for (i = 0; i < 3; i++) h = h * 31 + inb(0x3C9);
    sr(0x12, 0);
    outb(0x3C7, 0); for (i = 0; i < 768; i++) h = h * 31 + inb(0x3C9);
    val("dac ", h, 8); ch('\n');
}

/* Things the manual says and QEMU does differently, checked against answers
   worked out here byte by byte. */
static u32 bad;
static void expect(const char* s, int ok) { str("OWN "); str(s); str(ok ? " ok\n" : " WRONG\n"); if (!ok) bad++; }
static void clearArea(void) { for (u32 i = 0; i < AREA; i += 4) *(volatile u32*)(lfb + base + i) = 0; }
static void own(void) {
    struct blt b; int i, ok;
    setVia(0); depth(1);
    /* dword granularity: each row starts on a new dword */
    clearArea(); memset(&b, 0, sizeof b); b.w = 13; b.h = 5; b.dp = 32; b.d = base; b.fg = 0x77; b.bg = 0x22; b.mode = 0x84; b.rop = 0x0d; b.ext = 1;
    u32 data[5]; start(&b, 0);
    for (i = 0; i < 5; i++) { data[i] = rnd(); *(volatile u32*)(lfb + 0x1000) = data[i]; }
    ok = !(rgr(0x31) & 1);
    for (i = 0; i < 5; i++) for (int x = 0; x < 13; x++) if (lfb[base + i * 32 + x] != ((((u8*)&data[i])[x >> 3] << (x & 7)) & 0x80 ? 0x77 : 0x22)) ok = 0;
    expect("dword granularity", ok);
    /* the same through the aperture that swaps dwords */
    clearArea(); start(&b, 0);
    for (i = 0; i < 5; i++) { u32 v = data[i]; *(volatile u32*)(lfb + 0x1800000 + i * 4) = (v << 24) | ((v & 0xff00) << 8) | ((v >> 8) & 0xff00) | (v >> 24); }
    for (i = 0; i < 5; i++) for (int x = 0; x < 13; x++) if (lfb[base + i * 32 + x] != ((((u8*)&data[i])[x >> 3] << (x & 7)) & 0x80 ? 0x77 : 0x22)) ok = 0;
    expect("BLT data by the swapping aperture", ok);
    /* GR2F bits 5 and 6: bytes to skip at the start of each row */
    clearArea(); b.mode = 4; b.ext = 0; b.w = 6; b.clip = 0x40; start(&b, 0);
    static u8 raw[40]; for (i = 0; i < 40; i++) raw[i] = rnd();
    for (i = 0; i < 10; i++) *(volatile u32*)WIN = ((u32*)raw)[i];
    ok = !(rgr(0x31) & 1);
    for (i = 0; i < 5; i++) for (int x = 0; x < 6; x++) if (lfb[base + i * 32 + x] != raw[i * 8 + 2 + x]) ok = 0;
    if (lfb[base + 6]) ok = 0;
    expect("byte skip in host data", ok);
    /* spare bytes of the last dword go nowhere */
    clearArea(); b.clip = 0; b.mode = 0x84; b.w = 8; b.h = 5; start(&b, 0);
    *(volatile u32*)(WIN + 0) = ~0u; *(volatile u32*)(WIN + 4) = ~0u;
    ok = !(rgr(0x31) & 1); for (i = 0; i < 5; i++) if (lfb[base + i * 32 + 7] != 0x77) ok = 0;
    gr(9, 0); if (lfb[5] == 0xFF && lfb[6] == 0xFF && lfb[7] == 0xFF) ok = 0;
    expect("rest of the last dword ignored", ok);
    /* pattern line offset, and a mono pattern on any 8-byte boundary */
    clearArea(); for (i = 0; i < 8; i++) lfb[base + 0x1008 + i] = 0x80 >> i;
    b.mode = 0xC0; b.w = 8; b.h = 8; b.s = base + 0x1008 + 3; start(&b, 0); ok = 1;
    for (i = 0; i < 8; i++) for (int x = 0; x < 8; x++) if (lfb[base + i * 32 + x] != (x == ((i + 3) & 7) ? 0x77 : 0x22)) ok = 0;
    expect("pattern line offset", ok);
    /* inverted sense writes the foreground */
    b.mode = 0xC8; b.ext = 2; b.s = base + 0x1008; for (i = 0; i < 8; i++) for (int x = 0; x < 8; x++) lfb[base + i * 32 + x] = 1;
    start(&b, 0); ok = 1; for (i = 0; i < 8; i++) for (int x = 0; x < 8; x++) if (lfb[base + i * 32 + x] != (x == i ? 1 : 0x77)) ok = 0;
    expect("inverted source, foreground colour", ok);
    /* only the background is clipped */
    b.mode = 0xC0; b.ext = 8; b.clip = 5; for (i = 0; i < 8; i++) for (int x = 0; x < 8; x++) lfb[base + i * 32 + x] = 1;
    start(&b, 0); ok = 1; for (i = 0; i < 8; i++) for (int x = 0; x < 8; x++) if (lfb[base + i * 32 + x] != (x == i ? 0x77 : x < 5 ? 1 : 0x22)) ok = 0;
    expect("background-only clipping", ok);
    /* 24-bit pattern with a clip in bytes */
    for (i = 0; i < 256; i++) lfb[base + 0x1100 + i] = i * 3 + 1;
    clearArea(); for (i = 0; i < 256; i++) lfb[base + 0x1100 + i] = i * 3 + 1;
    b.mode = 0x60; b.ext = 0; b.w = 60; b.h = 9; b.dp = 64; b.clip = 7; b.s = base + 0x1100; start(&b, 0); ok = 1;
    for (i = 0; i < 9; i++) for (int x = 0; x < 60; x++) if (lfb[base + i * 64 + x] != (x < 7 ? 0 : (u8)(((i & 7) * 32 + x % 24) * 3 + 1))) ok = 0;
    expect("24-bit pattern clip", ok);
    b.clip = 0;
    /* pause: writes go to memory and the BLT then carries on */
    clearArea(); b.mode = 4; b.w = 8; b.h = 2; b.dp = 32; start(&b, 0);
    *(volatile u32*)(lfb + 0x2000) = 0x11111111; gr(0x31, 0x20); *(volatile u32*)(lfb + base + 0x100) = 0xCAFEBABE; gr(0x31, 0);
    for (i = 0; i < 3; i++) *(volatile u32*)(lfb + 0x2000) = 0x22222222;
    ok = *(volatile u32*)(lfb + base + 0x100) == 0xCAFEBABE && *(volatile u32*)(lfb + base) == 0x11111111 && *(volatile u32*)(lfb + base + 36) == 0x22222222 && !(rgr(0x31) & 1);
    expect("pause", ok);
    /* the second aperture leaves the first for the CPU */
    clearArea(); gr(0x31, 0x40);
    b.h = 1; start(&b, 0); gr(0x31, 0x40);
    *(volatile u32*)(lfb + base + 0x200) = 0x12345678; *(volatile u32*)(lfb + 0x1000000) = 1; *(volatile u32*)(lfb + 0x1000000) = 2; *(volatile u32*)(lfb + 0x1000000) = 3;
    ok = *(volatile u32*)(lfb + base + 0x200) == 0x12345678 && *(volatile u32*)(lfb + base) == 1 && *(volatile u32*)(lfb + base + 4) == 2 && *(volatile u32*)(lfb + base + 8) == 0;
    gr(0x31, 0); expect("second aperture", ok);
    /* autostart with a second BLT waiting for the first one's data */
    clearArea(); setVia(1); b.d = base; start(&b, 1);
    struct blt c = b; c.d = base + 0x400; c.mode = 0xC0; c.ext = 4; c.fg = 0x99; start(&c, 1);
    ok = (regs[0x40] & 0x11) == 0x11; *(volatile u32*)(lfb + 0x1000000) = 5; *(volatile u32*)(lfb + 0x1000000) = 6;
    if (*(volatile u32*)(lfb + base + 4) != 6 || lfb[base + 0x400] != 0x99 || lfb[base + 0x407] != 0x99 || (regs[0x40] & 0x11)) ok = 0;
    regs[0x40] = 0; expect("queued autostart", ok);
    setVia(0);
    /* swapped views of memory */
    *(volatile u32*)(lfb + base) = 0x11223344;
    ok = *(volatile u32*)(lfb + 0x400000 + base) == 0x22114433 && *(volatile u32*)(lfb + 0x800000 + base) == 0x44332211 && lfb[0x800000 + base] == 0x11 && *(volatile u32*)(lfb + 0xC00000 + base) == 0x11223344;
    *(volatile u32*)(lfb + 0x800000 + base) = 0xA1B2C3D4; if (*(volatile u32*)(lfb + base) != 0xD4C3B2A1) ok = 0;
    expect("byte-swapped apertures", ok);
    /* 8-byte latches with write mode 1, the BIOS's way to scroll */
    for (i = 0; i < 64; i++) lfb[base + i] = i;
    clearArea(); for (i = 0; i < 64; i++) lfb[base + i] = i + 1;
    gr(9, (base >> 3) >> 12); gr(0x0B, 0x0E); gr(5, 0x41); sr(2, 0xFF);
    for (i = 0; i < 8; i++) { (void)WIN[i]; WIN[0x40 + i] = 0; }
    gr(0x0B, 0); gr(5, 0x40); gr(9, 0); sr(2, 15); ok = 1; for (i = 0; i < 64; i++) if (lfb[base + 0x200 + i] != i + 1) ok = 0;
    expect("8-byte latched copy", ok);
    /* write mode 5 with a pixel mask */
    clearArea(); gr(0x0B, 6); gr(5, 0x45); sr(2, 0xF0); gr(1, 0x33); gr(0, 0x44); gr(9, (base >> 3) >> 12); WIN[0] = 0xAA;
    gr(0x0B, 0); gr(5, 0x40); gr(9, 0); sr(2, 15); gr(0, 0); gr(1, 0);
    expect("pixel mask", *(volatile u32*)(lfb + base) == 0x44334433 && *(volatile u32*)(lfb + base + 4) == 0);
    /* the video aperture's planar assist */
    cr(0x3E, 0); cr(0x3F, 0x10); lfb[0xC00000 + base + 2] = 0x31; lfb[0xC80000 + base] = 0x32; lfb[0xCC0000 + base + 1] = 0x33; cr(0x3F, 0);
    expect("planar assist", lfb[base + 4] == 0x31 && lfb[base + 2] == 0x32 && lfb[base + 7] == 0x33);
    /* end of memory: a BLT goes round */
    b.mode = 0xC0; b.ext = 4; b.fg = 0x5E; b.d = 0x3FFFFC; b.w = 8; b.h = 1; start(&b, 0);
    expect("wrap at 4 MB", lfb[0x3FFFFF] == 0x5E && lfb[0] == 0x5E && lfb[3] == 0x5E);
}

/* The monitor's EDID by I2C */
static void lines(int c, int d) { sr(8, 0x40 | c | (d << 1)); }
static int sda(void) { return rsr(8) >> 7; }
static int bitIo(int d) { lines(0, d); lines(1, d); int r = sda(); lines(0, d); return r; }
static int putByte(u8 v) { for (int i = 7; i >= 0; i--) bitIo((v >> i) & 1); return !bitIo(1); }
static void ddc(void) {
    u8 s = 0; int ack;
    lines(1, 1); lines(1, 0); lines(0, 0); ack = putByte(0xA0); ack += putByte(0); lines(0, 1); lines(1, 1); lines(1, 0); lines(0, 0); ack += putByte(0xA1);
    val("OWN edid ack ", ack, 1); str(" ");
    for (int i = 0; i < 128; i++) { u8 v = 0; for (int k = 0; k < 8; k++) v = (u8)(v << 1 | bitIo(1)); bitIo(i == 127); s += v; hex(v, 2); }
    lines(0, 0); lines(1, 0); lines(1, 1);
    val(" sum ", s, 2); ch('\n');
    lines(1, 1); lines(1, 0); lines(0, 0); ack = putByte(0x60); lines(0, 0); lines(1, 0); lines(1, 1); expect("no other I2C device", !ack);
}

/* ---- pictures ---- */
struct vbe { u16 attr; u8 wa, wb; u16 gran, size, segA, segB; u32 fn; u16 pitch, xres, yres; u8 cw, chh, planes, bpp, banks, model; };
static u32 W, H, B, P;
static u32 colour(u32 r, u32 g, u32 b) {
    if (B == 1) return (r >> 5 << 5) | (g >> 5 << 2) | (b >> 6);
    if (((struct vbe*)0x8200)->bpp == 15) return (r >> 3 << 10) | (g >> 3 << 5) | (b >> 3);
    if (B == 2) return (r >> 3 << 11) | (g >> 2 << 5) | (b >> 3);
    return (r << 16) | (g << 8) | b;
}
static void fill(int x, int y, int w, int h, u32 c) {
    struct blt b; memset(&b, 0, sizeof b); b.w = w * B; b.h = h; b.dp = P; b.d = y * P + x * B; b.fg = c; b.mode = 0xC0 | (B - 1) << 4; b.ext = 4; b.rop = 0x0D; start(&b, 0);
}
static const u8 glyph[8] = { 0x3C, 0x66, 0xC3, 0xFF, 0xC3, 0xC3, 0xC3, 0x00 };
static void picture(int cursor) {
    struct vbe* v = (struct vbe*)0x8200;
    struct blt b;
    W = v->xres; H = v->yres; B = (v->bpp + 7) / 8; P = v->pitch;
    val("mode ", W, 4); val("x", H, 4); val(" bpp ", v->bpp, 2); val(" pitch ", P, 4); val(" set ", *(u16*)0x8400, 4); ch('\n');
    if (B == 1) { outb(0x3C8, 0); for (int i = 0; i < 256; i++) { outb(0x3C9, (i >> 5) * 9); outb(0x3C9, ((i >> 2) & 7) * 9); outb(0x3C9, (i & 3) * 21); } }
    setVia(1);
    for (u32 y = 0; y < H; y++) for (u32 x = 0; x < W; x++) {       /* ramps, by the CPU */
        u32 c = colour(x * 255 / W, y * 255 / H, (x ^ y) & 255);
        volatile u8* p = lfb + y * P + x * B;
        for (u32 k = 0; k < B; k++) p[k] = c >> (8 * k);
    }
    for (int i = 0; i < 8; i++) fill(40 + i * 60, 40, 50, 50, colour((i & 4) ? 255 : 0, (i & 2) ? 255 : 0, (i & 1) ? 255 : 0));
    fill(0, 0, W, 1, colour(255, 255, 255)); fill(0, H - 1, W, 1, colour(255, 255, 255)); fill(0, 0, 1, H, colour(255, 255, 255)); fill(W - 1, 0, 1, H, colour(255, 255, 255));
    memset(&b, 0, sizeof b);                                        /* a screen-to-screen copy */
    b.w = 200 * B; b.h = 100; b.dp = b.sp = P; b.s = 30 * P + 30 * B; b.d = 200 * P + 300 * B; b.rop = 0x0D; b.mode = (B - 1) << 4; start(&b, 0);
    b.d = 320 * P + 300 * B; b.rop = 0xD0; start(&b, 0);
    for (int i = 0; i < 40; i++) {                                  /* letters, from the CPU */
        b.w = 8 * B; b.h = 8; b.d = 150 * P + (40 + i * 9) * B; b.mode = 0x84 | (B - 1) << 4 | (B == 3 || (i & 1) ? 8 : 0); b.rop = 0x0D; b.fg = colour(255, 255, 0); b.bg = colour(0, 0, 128);
        start(&b, 0); *(volatile u32*)(lfb + 0x1000000) = ((u32*)glyph)[0]; *(volatile u32*)(lfb + 0x1000000) = ((u32*)glyph)[1];
    }
    if (cursor) {
        volatile u8* c = lfb + 0x3FC000; int big = cursor == 2;
        for (int y = 0; y < (big ? 64 : 32); y++) for (int x = 0; x < (big ? 8 : 4); x++) {
            u8 p0 = 0, p1 = 0; for (int k = 0; k < 8; k++) { int X = x * 8 + k; p0 |= ((X <= y) << 7) >> k; p1 |= ((X <= y && X > 4) << 7) >> k; if (X > 20 && X <= y) p0 &= ~(0x80 >> k); }
            c[big ? y * 16 + x : y * 4 + x] = p0; c[big ? y * 16 + 8 + x : 128 + y * 4 + x] = p1;
        }
        sr(0x12, 2); outb(0x3C8, 0); outb(0x3C9, 63); outb(0x3C9, 0); outb(0x3C9, 0); outb(0x3C8, 15); outb(0x3C9, 63); outb(0x3C9, 63); outb(0x3C9, 63);
        sr(0x13, 0); outw(0x3C4, 0x10 | (3 << 5) | (12 << 8)); outw(0x3C4, 0x11 | (5 << 5) | (8 << 8));     /* at 99, 69 */
        sr(0x12, big ? 5 : 1);
    }
}
/* A video window of moving-picture formats over the picture */
static void overlay(void) {
    u32 s = 0x200000; int fmt;
    for (int y = 0; y < 60; y++) for (int x = 0; x < 80; x += 2) {
        volatile u8* p = lfb + s + y * 160 + x * 2;
        p[0] = x * 3; p[1] = 40 + y * 3; p[2] = 255 - x * 3; p[3] = 40 + y * 3;     /* U Y V Y */
    }
    fmt = 0;
    u32 left = 400 * B / 4, width = 160 * B / 4;
    cr(0x31, 128); cr(0x32, 128); cr(0x33, left); cr(0x34, width); cr(0x35, 40); cr(0x36, (left >> 8) | (width >> 8 << 2));
    cr(0x37, 100); cr(0x38, 219); cr(0x39, 0); cr(0x3A, (s >> 2)); cr(0x3B, s >> 10); cr(0x3C, s >> 18); cr(0x3D, 160 >> 3); cr(0x5D, 0);
    cr(0x3E, 0x11 | fmt << 1);
}

__attribute__((section(".start"))) void entry(u32 what) {
    if (!findCard()) { str("no card\nEND\n"); return; }
    str("card at "); hex((u32)lfb, 8); val(" registers ", (u32)mm, 8); ch('\n');
    sr(6, 0x12);
    base = 0x100000;
    if (what == 1) {
        registers();
        sr(7, 0x11); gr(6, 5); gr(5, 0x40); gr(8, 0xFF); gr(3, 0); gr(1, 0); gr(0, 0); sr(2, 15); sr(4, 0x0E); gr(0x0B, 0); gr(9, 0);
        blts(); banks(); planar();
    }
    if (what == 2) {
        sr(7, 0x11); gr(6, 5); gr(5, 0x40); gr(8, 0xFF); gr(3, 0); gr(1, 0); gr(0, 0); sr(2, 15); sr(4, 0x0E); gr(0x0B, 0); gr(9, 0);
        own(); ddc(); val("OWN wrong ", bad, 2); ch('\n');
    }
    if (what >= 3) { picture(what - 3 > 2 ? 0 : what - 3); if (what == 6) overlay(); }
    str("END\n");
}
