// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs a CP/M .COM 8080 CPU test (TST8080, 8080PRE, CPUTEST, 8080EXM) on the
// 8080 core with a two-call BDOS: prints what it prints. Usage: i8080test FILE.COM
#include "../app/src/main/cpp/core/i8080.h"
#include <cstdio>
#include <vector>

struct Bus : I8080Bus {
    uint8_t m[65536] = {};
    uint8_t read(uint16_t a) override { return m[a]; }
    void write(uint16_t a, uint8_t v) override { m[a] = v; }
    uint8_t in(uint8_t) override { return 0xFF; }
    void out(uint8_t, uint8_t) override {}
};

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    FILE* f = fopen(argv[1], "rb");
    if (!f) return 2;
    static Bus bus;
    size_t n = fread(bus.m + 0x100, 1, 0xFE00, f);
    fclose(f);
    (void)n;
    bus.m[5] = 0xC9;                // BDOS: handled below, then RET
    bus.m[6] = 0x00; bus.m[7] = 0xF0;   // (top of the TPA, for programs that read it)
    I8080 cpu(&bus);
    cpu.PC = 0x100; cpu.SP = 0xF000;
    long long cycles = 0;
    for (;;) {
        if (cpu.PC == 0) break;
        if (cpu.PC == 5) {
            if (cpu.C == 2) putchar(cpu.E);
            else if (cpu.C == 9) for (uint16_t a = cpu.DE(); bus.m[a] != '$'; a++) putchar(bus.m[a]);
            fflush(stdout);
        }
        cycles += cpu.step();
        if (cpu.halted) { printf("\n(halted at %04X)\n", cpu.PC); break; }
    }
    printf("\n[%lld cycles]\n", cycles);
}
