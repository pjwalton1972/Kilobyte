// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sound Blaster 16 and game port test, on the bare machine: every kind of transfer, timed, with its
// interrupt; the mixer's settings; the MPU-401. The stick's times are printed.
#include "pm.h"
static u8* const buf = (u8*)0x40000;
static void dsp(u8 v) { while (inb(0x22C) & 0x80) {} outb(0x22C, v); }
static u8 rd(void) { u32 n = 0; while (!(inb(0x22E) & 0x80) && ++n < 1000000) {} return inb(0x22A); }
static int irr(int n) { u16 p = n < 8 ? 0x20 : 0xA0; outb(p, 0x0A); return inb(p) >> (n & 7) & 1; }
static void mix(u8 r, u8 v) { outb(0x224, r); outb(0x225, v); }
static u8 mixr(u8 r) { outb(0x224, r); return inb(0x225); }
static u32 us0; static u16 last;
static u32 us(void) {            // microseconds since start(), by timer 0 (which counts down from 65536 at 1.19 MHz)
    outb(0x43, 0); u16 t = inb(0x40); t |= (u16)(inb(0x40) << 8);
    us0 += (u16)(last - t); last = t; return us0 / 1193 * 1000 + us0 % 1193 * 1000 / 1193;
}
static void begin(void) { us(); us0 = 0; }
static void dma8(int c, void* at, u32 n, u8 mode) {
    static const u8 page[4] = { 0x87, 0x83, 0x81, 0x82 };
    outb(0x0A, (u8)(4 | c)); outb(0x0C, 0); outb(0x0B, (u8)(mode | c));
    outb((u16)(c * 2), (u8)(u32)at); outb((u16)(c * 2), (u8)((u32)at >> 8)); outb(page[c], (u8)((u32)at >> 16));
    outb((u16)(c * 2 + 1), (u8)(n - 1)); outb((u16)(c * 2 + 1), (u8)((n - 1) >> 8)); outb(0x0A, (u8)c);
}
static void dma16(void* at, u32 words, u8 mode) {
    outb(0xD4, 5); outb(0xD8, 0); outb(0xD6, (u8)(mode | 1));
    u32 a = (u32)at >> 1; outb(0xC4, (u8)a); outb(0xC4, (u8)(a >> 8)); outb(0x8B, (u8)((u32)at >> 16));
    outb(0xC6, (u8)(words - 1)); outb(0xC6, (u8)((words - 1) >> 8)); outb(0xD4, 1);
}
// Wait for the card's interrupt (bit 0 8-bit, 1 16-bit), acknowledge it; the time it took.
static u32 waitIrq(int bit) {
    begin();
    while (!(mixr(0x82) & (1 << bit))) if (us() > 500000) return 0;
    u32 t = us();
    inb(bit ? 0x22F : 0x22E);
    return t;
}
static void about(const char* what, u32 t, u32 want) {
    str(what); ch(' '); hex(t, 5); int ok = t > want - want / 8 && t < want + want / 8; str(ok ? ": ok\n" : ": FAILED\n"); if (!ok) fails++;
}
int main(void) {
    str("Sound Blaster 16\n");
    outb(0x20, 0x11); outb(0x21, 8); outb(0x21, 4); outb(0x21, 1); outb(0x21, 0xFF);
    outb(0xA0, 0x11); outb(0xA1, 0x70); outb(0xA1, 2); outb(0xA1, 1); outb(0xA1, 0xFF);
    outb(0x43, 0x34); outb(0x40, 0); outb(0x40, 0);
    outb(0xD6, 0xC0); outb(0xD4, 0);           // channel 4 cascades
    begin(); outb(0x226, 1); while (us() < 10) {} outb(0x226, 0);
    eq("reset", rd(), 0xAA);
    dsp(0xE1); u8 maj = rd(); eq("version", (u32)maj << 8 | rd(), 0x0405);
    dsp(0xE0); dsp(0x55); eq("identify", rd(), 0xAA);
    eq("IRQ select", mixr(0x80), 2); eq("DMA select", mixr(0x81), 0x22);
    dsp(0xF2); check("8-bit IRQ", (mixr(0x82) & 3) == 1 && irr(5)); inb(0x22E); eq("acknowledged", mixr(0x82) & 3, 0);
    dsp(0xF3); check("16-bit IRQ", (mixr(0x82) & 3) == 2); inb(0x22F); eq("acknowledged", mixr(0x82) & 3, 0);

    for (int i = 0; i < 0x8000; i++) buf[i] = 0x80;
    dma8(1, buf, 1000, 0x48); dsp(0x40); dsp(256 - 100); dsp(0x14); dsp(999 & 255); dsp(999 >> 8);
    about("8-bit single, 100 ms", waitIrq(0), 100000);
    check("terminal count", inb(0x08) & 2);
    // Auto-initialise: two halves of a buffer, then leave at a block's end
    dma8(1, buf, 2000, 0x58); dsp(0x48); dsp(999 & 255); dsp(999 >> 8); dsp(0x1C);
    waitIrq(0); about("auto-init", waitIrq(0), 100000);
    dsp(0xD0); eq("paused", waitIrq(0), 0); dsp(0xD4); check("continues", waitIrq(0) != 0);
    dsp(0xDA); waitIrq(0); eq("leaves", waitIrq(0), 0);
    dma8(1, buf, 2000, 0x48); dsp(0x40); dsp(256 - 50); dsp(0x48); dsp(1999 & 255); dsp(1999 >> 8); dsp(0x91);
    about("high speed", waitIrq(0), 100000);
    // The SB16's own: 22050 Hz stereo
    dma8(1, buf, 4410, 0x48); dsp(0x41); dsp(22050 >> 8); dsp(22050 & 255); dsp(0xC0); dsp(0x20); dsp(4409 & 255); dsp(4409 >> 8);
    about("C0h stereo", waitIrq(0), 100000);
    dma16(buf, 4410, 0x58); dsp(0xB6); dsp(0x30); dsp(2204 & 255); dsp(2204 >> 8);
    waitIrq(1); about("16-bit auto-init", waitIrq(1), 50000); dsp(0xD5); eq("paused", waitIrq(1), 0); dsp(0xD9);
    dsp(0x80); dsp(2204 & 255); dsp(2204 >> 8); about("silence", waitIrq(0), 100000);
    // Creative ADPCM: 551 bytes with a reference: 1100 samples
    dma8(1, buf, 551, 0x48); dsp(0x40); dsp(256 - 100); dsp(0x75); dsp(550 & 255); dsp(550 >> 8); about("ADPCM 4", waitIrq(0), 110000);
    dma8(1, buf, 251, 0x48); dsp(0x17); dsp(250); dsp(0); about("ADPCM 2", waitIrq(0), 100000);
    dma8(1, buf, 334, 0x48); dsp(0x77); dsp(333 & 255); dsp(1); about("ADPCM 2.6", waitIrq(0), 100000);
    // Recording: silence arrives
    buf[0] = buf[499] = 1; dma8(1, buf, 500, 0x44); dsp(0x24); dsp(499 & 255); dsp(1); about("recording", waitIrq(0), 50000);
    check("silence recorded", buf[0] == 0x80 && buf[499] == 0x80);
    // The mixer moves the interrupt and the DMA channel; its reset leaves them
    mix(0x80, 4); mix(0x81, 0x28); mix(0, 0);
    eq("kept", (u32)mixr(0x80) << 8 | mixr(0x81), 0x0428);
    inb(0x20); dma8(3, buf, 100, 0x48); dsp(0x14); dsp(99); dsp(0); begin(); while (!irr(7) && us() < 100000) {} check("IRQ 7, DMA 3", irr(7)); inb(0x22E);
    mix(0x80, 2); mix(0x81, 0x22);
    outb(0x331, 0xFF); begin(); while ((inb(0x331) & 0x80) && us() < 1000) {} eq("MPU-401 reset", inb(0x330), 0xFE);
    outb(0x331, 0x3F); eq("UART mode", inb(0x330), 0xFE); eq("ready", inb(0x331), 0x80);
    // The game port
    outb(0x201, 0); begin(); u32 x = 0, y = 0;
    for (u32 t; (t = us()) < 3000;) { u8 v = inb(0x201); if (v & 1) x = t; if (v & 2) y = t; }
    str("stick "); hex(x, 4); ch(' '); hex(y, 4); ch(' '); hex(inb(0x201), 2); ch('\n');
    return 0;
}
