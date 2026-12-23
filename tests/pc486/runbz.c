// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Starts a bzImage (memtest86+) that's appended to this program at the next 512-byte boundary, by
// Linux's 32-bit boot protocol. MB=memory: mkbz.sh sets it.
#include "pm.h"
int main(void) {
    const u8* img = (const u8*)(((u32)__bss_start + 511) & ~511u);
    const u8* start = 0;
    for (; (u32)img < 0x30000; img += 512) if (img[0x202] == 'H' && img[0x203] == 'd' && img[0x204] == 'r' && img[0x205] == 'S') { start = img; break; }
    if (!start) { str("no kernel\n"); fails++; return 1; }
    u8* zero = (u8*)0x90000;                            // the boot parameters
    memset(zero, 0, 4096);
    memcpy(zero + 0x1F1, start + 0x1F1, 0x100);
    zero[0x210] = 0xFF;
    zero[0x06] = 3; zero[0x07] = 80; zero[0x0E] = 25; zero[0x0F] = 1; zero[0x10] = 16;      // an 80 x 25 VGA
    u32* e = (u32*)(zero + 0x2D0);
    e[0] = 0; e[1] = 0; e[2] = 0x9FC00; e[3] = 0; e[4] = 1;
    e[5] = 0x100000; e[6] = 0; e[7] = MB * 0x100000u - 0x100000u; e[8] = 0; e[9] = 1;
    zero[0x1E8] = 2;
    u32 skip = (start[0x1F1] ? start[0x1F1] : 4) * 512u + 512, len = *(const u32*)(start + 0x1F4) * 16;
    memcpy((void*)0x100000, start + skip, len);
    __asm__ volatile("jmp *%0" :: "r"(0x100000), "S"(zero), "b"(0), "D"(0), "a"(0));
    return 0;
}
