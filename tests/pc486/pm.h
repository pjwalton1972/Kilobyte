// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The little that the bare 32-bit test programs need: port I/O, and printing on the debug
// port (E9h) and the text screen.
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32;
static inline u8 inb(u16 p) { u8 v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline u16 inw(u16 p) { u16 v; __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline u32 inl(u16 p) { u32 v; __asm__ volatile("inl %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void outb(u16 p, u8 v) { __asm__ volatile("outb %0,%1" :: "a"(v), "Nd"(p)); }
static inline void outw(u16 p, u16 v) { __asm__ volatile("outw %0,%1" :: "a"(v), "Nd"(p)); }
static inline void outl(u16 p, u32 v) { __asm__ volatile("outl %0,%1" :: "a"(v), "Nd"(p)); }
int main(void);
__attribute__((section(".text.unlikely.start"), used)) void start(void);
#define UNUSED __attribute__((unused))
static int cx, cy = 5, fails;
UNUSED static void ch(char c) {
    outb(0xE9, (u8)c);
    if (c == '\n') { cx = 0; if (++cy > 24) cy = 5; for (int i = 0; i < 80; i++) ((volatile u16*)0xB8000)[cy * 80 + i] = 0x0720; return; }
    if (cx < 80) ((volatile u16*)0xB8000)[cy * 80 + cx++] = (u16)(0x0700 | (u8)c);
}
UNUSED static void str(const char* s) { while (*s) ch(*s++); }
UNUSED static void hex(u32 v, int n) { while (n--) ch("0123456789ABCDEF"[(v >> (4 * n)) & 15]); }
UNUSED static void check(const char* what, int ok) { str(what); str(ok ? ": ok\n" : ": FAILED\n"); if (!ok) fails++; }
UNUSED static void eq(const char* what, u32 got, u32 want) {
    str(what); if (got == want) { str(": ok\n"); return; }
    str(": FAILED, "); hex(got, 8); str(" not "); hex(want, 8); ch('\n'); fails++;
}
void* memset(void* d, int c, unsigned n) { u8* p = d; while (n--) *p++ = (u8)c; return d; }
void* memcpy(void* d, const void* s, unsigned n) { u8* p = d; const u8* q = s; while (n--) *p++ = *q++; return d; }
UNUSED static int same(const void* a, const void* b, u32 n) { const u8 *p = a, *q = b; while (n--) if (*p++ != *q++) return 0; return 1; }
UNUSED static u32 cfgr(int dev, int fn, int reg) { outl(0xCF8, 0x80000000u | (u32)dev << 11 | (u32)fn << 8 | (u32)(reg & 0xFC)); return inl(0xCFC); }
UNUSED static void cfgw(int dev, int fn, int reg, u32 v) { outl(0xCF8, 0x80000000u | (u32)dev << 11 | (u32)fn << 8 | (u32)(reg & 0xFC)); outl(0xCFC, v); }
extern char __bss_start[], _end[];
void start(void) { memset(__bss_start, 0, (u32)(_end - __bss_start)); main(); str(fails ? "SOME FAILED\n" : "ALL PASSED\n"); for (;;) __asm__ volatile("cli; hlt"); }
