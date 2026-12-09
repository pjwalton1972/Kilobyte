// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs Klaus Dormann's 6502 functional test. Success = trapped at 0x3469.
#include "../app/src/main/cpp/core/m6502.h"
#include <cstdio>
#include <cstring>
struct Bus : Bus6502 {
    uint8_t m[65536];
    uint8_t read(uint16_t a) override { return m[a]; }
    void write(uint16_t a, uint8_t v) override { m[a] = v; }
};
int main(int argc, char** argv) {
    static Bus bus;
    FILE* f = fopen(argv[1], "rb"); size_t n = fread(bus.m, 1, 65536, f); fclose(f); (void)n;
    M6502 cpu(&bus); cpu.PC = 0x400; cpu.S = 0xFF; cpu.P = 0x24;
    long long cycles = 0; uint16_t last = 0xFFFF; int same = 0;
    while (true) {
        uint16_t pc = cpu.PC;
        cycles += cpu.step();
        if (cpu.PC == pc) { if (++same > 3) break; } else same = 0;
        (void)last;
    }
    printf("trapped at %04X after %lld cycles -> %s\n", cpu.PC, cycles, cpu.PC == 0x3469 ? "PASS" : "FAIL");
    return cpu.PC == 0x3469 ? 0 : 1;
}
