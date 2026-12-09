// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs the zexdoc/zexall CP/M instruction exercisers against the Z80 core.
#include "../app/src/main/cpp/core/z80.h"
#include <cstdio>
#include <cstring>
struct Bus : Z80Bus {
    uint8_t m[65536];
    uint8_t read(uint16_t a) override { return m[a]; }
    void write(uint16_t a, uint8_t v) override { m[a] = v; }
    uint8_t in(uint16_t) override { return 0xFF; }
    void out(uint16_t, uint8_t) override {}
};
int main(int argc, char** argv) {
    static Bus bus; memset(bus.m, 0, sizeof bus.m);
    FILE* f = fopen(argv[1], "rb"); size_t n = fread(bus.m + 0x100, 1, 0xF000, f); fclose(f);
    (void)n;
    bus.m[0] = 0x76; bus.m[5] = 0xC9; bus.m[6] = 0x00; bus.m[7] = 0xF0; // top of TPA
    Z80 cpu(&bus); cpu.PC = 0x100; cpu.SP = 0xF000;
    unsigned long long tot = 0;
    while (true) {
        if (cpu.PC == 0x0005) {
            uint8_t c = cpu.BC & 0xFF;
            if (c == 2) putchar(cpu.DE & 0xFF);
            else if (c == 9) for (uint16_t a = cpu.DE; bus.m[a] != '$'; a++) putchar(bus.m[a]);
            fflush(stdout);
        }
        if (cpu.PC == 0x0000) break;
        tot += cpu.step();
    }
    printf("\nT-states: %llu\n", tot);
}
