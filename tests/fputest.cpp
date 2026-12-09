// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "i386.h"
#include "i387.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
static uint8_t RAM[1 << 20];
struct B : BusX86 { uint8_t memRead8(uint32_t a) override { return RAM[a & 0xFFFFF]; } void memWrite8(uint32_t a, uint8_t v) override { RAM[a & 0xFFFFF] = v; }
  uint8_t in8(uint16_t) override { return 0xFF; } void out8(uint16_t, uint8_t) override {} bool intr() override { return false; } uint8_t inta() override { return 0; } };
int main() {
    B b; CpuX86 c(&b); static uint8_t* map[256]; for (int i = 0; i < 256; i++) map[i] = RAM + i * 4096;
    c.rdMap = c.wrMap = map; c.mapPages = 256; c.reset();
    c.setRealSeg(CpuX86::CS, 0); c.eip = 0x1000; c.cr0 = 0x10;
    uint8_t code[] = { 0xDB,0xE3, 0xD9,0xE8, 0xD9,0xEB, 0xDE,0xC1, 0xD9,0x1E,0x00,0x01,
        0xDF,0x2E,0x10,0x01, 0xDF,0x3E,0x20,0x01, 0xD9,0xEB, 0xD9,0xFE, 0xDD,0x1E,0x30,0x01,
        0xDB,0x2E,0x40,0x01, 0xDB,0x3E,0x50,0x01,
        0xD9,0xE8, 0xD9,0xEE, 0xDE,0xF9,            // FLD1, FLDZ, FDIVP -> 1/0 = inf (ZE masked)
        0xDD,0x1E,0x60,0x01,
        0x9B,0xDF,0xE0, 0xF4 };
    memcpy(RAM + 0x1000, code, sizeof code);
    uint64_t big = 0x7FFFFFFFFFFFFF31ull; memcpy(RAM + 0x110, &big, 8);
    uint8_t t80[10] = { 0x35,0xC2,0x68,0x21,0xA2,0xDA,0x0F,0xC9,0x00,0x40 };  // pi as 80-bit
    memcpy(RAM + 0x140, t80, 10);
    for (int i = 0; i < 100 && !c.halted; i++) c.step();
    float f; memcpy(&f, RAM + 0x100, 4); printf("1+pi = %.7f\n", f);
    uint64_t q; memcpy(&q, RAM + 0x120, 8); printf("int64 round trip %s (%llx)\n", q == big ? "ok" : "BAD", (unsigned long long)q);
    double d; memcpy(&d, RAM + 0x130, 8); printf("sin(pi) = %g\n", d);
    printf("80-bit round trip %s\n", memcmp(RAM + 0x140, RAM + 0x150, 10) == 0 ? "ok" : "BAD");
    memcpy(&d, RAM + 0x160, 8); printf("1/0 = %g\n", d);
    printf("sw = %04x eip=%x halted=%d\n", c.r[0] & 0xFFFF, c.eip, c.halted);
}
