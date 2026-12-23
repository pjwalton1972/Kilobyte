// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// PCI and bus-master IDE test, on the bare machine: run it on the Pentium PC and on QEMU with the
// same hard disc (over 10 GB, sparse) and CD, and both should pass. It writes to the disc.
#include "pm.h"
static u16 bm;
static u32* const prd = (u32*)0x200000;
static u8* const A = (u8*)0x210000; static u8* const B = (u8*)0x250000;
static u16 id[256];
static u8 wait(u16 base) { u32 n = 0; while ((inb(base + 7) & 0x80) && ++n < 10000000) {} return inb(base + 7); }
static u8 waitDrq(u16 base) { u32 n = 0; u8 s; while (((s = inb(base + 7)) & 0x88) != 8 && !(s & 1) && ++n < 10000000) {} return s; }
static int irr(int n) { outb(0xA0, 0x0A); return inb(0xA0) >> (n - 8) & 1; }
static void lba28(u16 base, u32 lba, u8 n, u8 cmd) {
    outb(base + 6, (u8)(0xE0 | lba >> 24)); wait(base);
    outb(base + 2, n); outb(base + 3, (u8)lba); outb(base + 4, (u8)(lba >> 8)); outb(base + 5, (u8)(lba >> 16)); outb(base + 7, cmd);
}
static int pio(u32 lba, int n, u8* to, int write) {
    lba28(0x1F0, lba, (u8)n, write ? 0x30 : 0x20);
    for (int s = 0; s < n; s++) {
        if ((waitDrq(0x1F0) & 9) != 8) return 0;
        for (int i = 0; i < 256; i++, to += 2) { if (write) outw(0x1F0, *(u16*)to); else *(u16*)to = inw(0x1F0); }
    }
    return !(wait(0x1F0) & 1);
}
static void ent(int i, void* at, u32 len, int last) { prd[2 * i] = (u32)at; prd[2 * i + 1] = (len & 0xFFFF) | (last ? 0x80000000u : 0); }
// Start the bus master and wait for the drive's interrupt; the bus master's status at the end, or 100h if none came.
static u32 dma(int ch, int toMemory) {
    u16 r = (u16)(bm + 8 * ch);
    u32 n = 0;
    outb(r, (u8)(inb(r) | 1)); (void)toMemory;
    while (!(inb(r + 2) & 4) && ++n < 3000000) {}
    return n >= 3000000 ? 0x100u | inb(r + 2) : inb(r + 2);
}
static void prep(int ch, int toMemory) { u16 r = (u16)(bm + 8 * ch); outb(r, 0); outl(r + 4, (u32)prd); outb(r, toMemory ? 8 : 0); outb(r + 2, (u8)(inb(r + 2) | 6)); }
static void stop(int ch) { u16 r = (u16)(bm + 8 * ch); outb(r, inb(r) & 8); outb(r + 2, (u8)(inb(r + 2) | 6)); }
static int identify(u16 base, u8 cmd) { outb(base + 7, cmd); if ((waitDrq(base) & 9) != 8) return 0; for (int i = 0; i < 256; i++) id[i] = inw(base); return 1; }
static u32 packet(const u8* p, int n) {
    outb(0x176, 0xA0); wait(0x170);
    outb(0x171, 1); outb(0x174, 0); outb(0x175, 0); outb(0x177, 0xA0);
    waitDrq(0x170);
    for (int i = 0; i < 12; i += 2) outw(0x170, i < n ? (u16)(p[i] | p[i + 1] << 8) : 0);
    return dma(1, 1);
}
int main(void) {
    str("PCI and bus-master IDE\n");
    int fn = -1;
    for (int d = 0; d < 32 && fn < 0; d++) for (int f = 0; f < 8; f++) if (cfgr(d, f, 0) == 0x70108086) { fn = d << 3 | f; break; }
    check("PIIX3 IDE", fn >= 0);
    if (fn < 0) return 1;
    int d = fn >> 3, f = fn & 7;
    eq("class", cfgr(d, f, 8) >> 8, 0x010180);
    bm = cfgr(d, f, 0x20) & 0xFFF0;
    cfgw(d, f, 4, 0); cfgw(d, f, 0x20, 0xFFFFFFFF);
    eq("BAR4 size", cfgr(d, f, 0x20) | 0xFFFF0000u, 0xFFFFFFF1);
    cfgw(d, f, 0x20, bm | 1); cfgw(d, f, 4, 5);
    eq("no BAR0", cfgr(d, f, 0x10), 0);
    outl(bm + 4, 0x12345678); eq("PRD register", inl(bm + 4), 0x12345678);
    // The interrupt controllers, everything masked: IRQ 14 and 15 are looked at in the request register.
    outb(0x20, 0x11); outb(0x21, 8); outb(0x21, 4); outb(0x21, 1); outb(0x21, 0xFF);
    outb(0xA0, 0x11); outb(0xA1, 0x70); outb(0xA1, 2); outb(0xA1, 1); outb(0xA1, 0xFF);

    outb(0x1F6, 0xE0); wait(0x1F0);
    check("IDENTIFY", identify(0x1F0, 0xEC));
    check("does DMA", (id[49] & 0x100) && (id[63] & 7) == 7);
    u32 size = id[60] | (u32)id[61] << 16;
    eq("cylinders", id[1], 16383);
    outb(0x1F1, 3); outb(0x1F2, 0x22); outb(0x1F7, 0xEF);
    check("SET FEATURES", !(wait(0x1F0) & 1));
    identify(0x1F0, 0xEC); eq("multiword DMA 2", id[63], 0x0407);

    for (int i = 0; i < 0x20000; i++) A[i] = (u8)(i * 7 + (i >> 9) * 13 + (i >> 16));
    u32 top = size - 300;
    check("over 8 GB", top > 16514064);
    check("PIO write", pio(top, 128, A, 1));
    // Scattered read: 8 sectors in three pieces
    memset(B, 0, 0x20000);
    ent(0, B, 512, 0); ent(1, B + 0x1000, 1536, 0); ent(2, B + 0x3000, 2048, 1);
    inb(0x1F7); prep(0, 1); lba28(0x1F0, top, 8, 0xC8);
    u32 s = dma(0, 1);
    eq("READ DMA status", s & 0x107, 4); check("IRQ 14", irr(14));
    eq("drive status", inb(0x1F7), 0x50); check("IRQ drops", !(inb(bm + 2) & 1));
    stop(0); eq("status cleared", inb(bm + 2) & 7, 0);
    check("scattered data", same(B, A, 512) && same(B + 0x1000, A + 512, 1536) && same(B + 0x3000, A + 2048, 2048) && !B[512] && !B[0x1600]);
    // 256 sectors in two full 64K pieces, written and read
    for (int i = 0; i < 0x20000; i++) A[i] = (u8)(i * 3 + (i >> 8));
    ent(0, A, 0x10000, 0); ent(1, A + 0x10000, 0x10000, 1);
    prep(0, 0); lba28(0x1F0, top, 0, 0xCA); s = dma(0, 0); eq("WRITE DMA 128K", s & 0x107, 4); eq("drive status", inb(0x1F7), 0x50); stop(0);
    memset(B, 0, 0x20000);
    ent(0, B, 0x10000, 0); ent(1, B + 0x10000, 0x10000, 1);
    prep(0, 1); lba28(0x1F0, top, 0, 0xC8); s = dma(0, 1); eq("READ DMA 128K", s & 0x107, 4); inb(0x1F7); stop(0);
    check("same data", same(A, B, 0x20000));
    memset(B, 0, 0x4000); check("PIO agrees", pio(top + 100, 8, B, 0) && same(B, A + 51200, 4096));
    // The bus master started before the command
    memset(B, 0, 512); ent(0, B, 512, 1); inb(0x1F7);
    prep(0, 1); outb(bm, 9); lba28(0x1F0, top + 1, 1, 0xC8); s = dma(0, 1); eq("started first", s & 0x107, 4); inb(0x1F7); stop(0);
    check("data", same(B, A + 512, 512));
    // A table longer than the transfer: it stays active; the drive's interrupt ends it
    ent(0, B, 4096, 1);
    prep(0, 1); lba28(0x1F0, top, 2, 0xC8); s = dma(0, 1); eq("longer table", s & 0x107, 5); inb(0x1F7); stop(0);
    // Past the end of the disc: an error and an interrupt
    ent(0, B, 1024, 1); prep(0, 1); lba28(0x1F0, size - 1, 2, 0xC8); dma(0, 1); u8 e = wait(0x1F0); eq("past the end", e & 1, 1); stop(0);

    // The CD-ROM
    outb(0x176, 0xA0); wait(0x170);
    check("IDENTIFY PACKET", identify(0x170, 0xA1));
    check("does DMA", (id[49] & 0x100) != 0);
    static const u8 tur[12] = { 0 }, sense[12] = { 3, 0, 0, 0, 18 }, inq[12] = { 0x12, 0, 0, 0, 36 }, rd[12] = { 0x28, 0, 0, 0, 0, 16, 0, 0, 2 };
    for (int i = 0; i < 4; i++) {        // media changed
        outb(0x171, 0); outb(0x174, 0xFE); outb(0x175, 0xFF); outb(0x177, 0xA0); waitDrq(0x170);
        for (int k = 0; k < 12; k += 2) outw(0x170, (u16)(tur[k] | tur[k + 1] << 8));
        if (!(wait(0x170) & 1)) break;
        ent(0, B, 18, 1); prep(1, 1); packet(sense, 12); inb(0x177); stop(1);
    }
    memset(B, 0, 0x4000);
    ent(0, B, 36, 1); prep(1, 1); s = packet(inq, 12); eq("INQUIRY by DMA", s & 0x107, 4); check("IRQ 15", irr(15)); eq("drive status", inb(0x177) & 0x89, 0); stop(1);
    eq("a CD-ROM", B[0], 5);
    ent(0, B, 2048, 0); ent(1, B + 0x2000, 2048, 1); prep(1, 1); s = packet(rd, 12); eq("READ (10) by DMA", s & 0x107, 4); inb(0x177); stop(1);
    check("CD001", B[1] == 'C' && B[2] == 'D' && B[5] == '1');
    return 0;
}
