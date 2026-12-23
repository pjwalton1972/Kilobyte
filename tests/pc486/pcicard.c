// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A card in a PCI slot (pc486test's, with CARD=1): the BIOS has placed it, its memory and
// ports answer, and its interrupt arrives through the PIIX3's routing, by level.
#include "pm.h"
static int irr(int n) { u16 p = n < 8 ? 0x20 : 0xA0; outb(p, 0x0A); return inb(p) >> (n & 7) & 1; }
int main(void) {
    str("PCI card\n");
    int d = 0;
    for (int f = 0; f < 32; f++) if ((cfgr(f, 0, 0) & 0xFFFF) != 0xFFFF) { hex((u32)f, 2); ch(' '); hex(cfgr(f, 0, 0), 8); ch(' '); hex(cfgr(f, 0, 0x10), 8); ch(' '); hex(cfgr(f, 0, 0x3C) & 0xFFFF, 4); ch('\n'); if (cfgr(f, 0, 0) == 0x56781234) d = f; }
    eq("slot 3", (u32)d, 3);
    volatile u8* m = (volatile u8*)(cfgr(d, 0, 0x10) & ~15u); u16 io = cfgr(d, 0, 0x18) & 0xFFF0; int irq = cfgr(d, 0, 0x3C) & 15;
    check("placed", (u32)m >= 0x80000000u && io && (cfgr(d, 0, 4) & 3) == 3);
    *(volatile u32*)(m + 0x2000) = 0x11223344; m[0x2001] = 0xAA; *(volatile u16*)(m + 0x2002) = 0x5566;
    eq("memory", *(volatile u32*)(m + 0x2000), 0x5566AA44); eq("whole words", inl(io + 4), 1);
    *(volatile u32*)(m + 0x10) = 0xCAFEF00D; eq("direct page", *(volatile u32*)(m + 0x10), 0xCAFEF00D);
    *(volatile u32*)(m + 0x2FFE) = 0x01020304; eq("across a page", *(volatile u32*)(m + 0x2FFE), 0x01020304);
    outl(io, 0x89ABCDEF); eq("ports", inl(io), 0x89ABCDEF); outw(io, 0x1234); eq("16 bits", inl(io), 0x20001234); outb(io, 0x56); eq("8 bits", inl(io), 0x10000056);
    // Move it: the old place is empty, the new one answers
    u32 old = (u32)m; cfgw(d, 0, 0x10, old + 0x400000); eq("moved", *(volatile u32*)(old + 0x400010), 0xCAFEF00D); eq("gone", *(volatile u32*)(old + 0x10), 0xFFFFFFFF); cfgw(d, 0, 0x10, old);
    cfgw(d, 0, 4, 1); eq("memory off", *(volatile u32*)(old + 0x10), 0xFFFFFFFF); cfgw(d, 0, 4, 3);
    // Slot 3, INTA: PIRQC
    eq("routing", cfgr(1, 0, 0x60) >> 16 & 0xFF, (u32)irq);
    u16 elcr = (u16)(0x4D0 + (irq >> 3)); check("level-triggered", inb(elcr) >> (irq & 7) & 1);
    outb(0x20, 0x11); outb(0x21, 8); outb(0x21, 4); outb(0x21, 1); outb(0x21, 0xFF);
    outb(0xA0, 0x11); outb(0xA1, 0x70); outb(0xA1, 2); outb(0xA1, 1); outb(0xA1, 0xFF);
    check("quiet", !irr(irq)); outl(io + 8, 1); check("interrupt", irr(irq)); outl(io + 8, 0); check("drops", !irr(irq));
    outl(io + 8, 1); outb(0xCF8, 0); cfgw(1, 0, 0x60, 0x80808080); check("routed off", !irr(irq));
    cfgw(1, 0, 0x60, 0x80058080); check("moved to IRQ 5", irr(5)); outl(io + 8, 0);
    return 0;
}
