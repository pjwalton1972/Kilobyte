// Runs a static 32-bit PowerPC Linux program (write and exit only) on the G3 core:
// g++ -O2 -std=c++17 -I../../app/src/main/cpp/core -o ppctest ppctest.cpp ../../app/src/main/cpp/core/{ppc750,ppcsteps}.cpp   (SLOW=1: interpret)
#include "ppc750.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
struct NoBus : Ppc750::Bus { uint32_t busRead(uint32_t, int) override { return 0; } void busWrite(uint32_t, uint32_t, int) override {} };
int main(int c, char** v) {
    FILE* f = fopen(v[1], "rb"); if (!f) return 1;
    std::vector<uint8_t> e; int ch; while ((ch = fgetc(f)) != EOF) e.push_back(uint8_t(ch)); fclose(f);
    auto h = [&](size_t p) { return uint32_t(e[p] << 8 | e[p + 1]); }; auto w = [&](size_t p) { return h(p) << 16 | h(p + 2); };
    const uint32_t size = 32u << 20, base = (w(24) & 0xF0000000u) - (16u << 20);      // at 16 MB, clear of the vectors
    std::vector<uint8_t> ram(size); NoBus bus; Ppc750 cpu; cpu.quick = !getenv("SLOW"); cpu.init(&bus, ram.data(), size, 400000000, 25000000);
    for (uint32_t i = 0, p = w(28); i < h(44); i++, p += h(42)) if (w(p) == 1) memcpy(&ram[w(p + 8) - base], &e[w(p + 4)], w(p + 16));
    cpu.dbat[0] = cpu.ibat[0] = (w(24) & 0xF0000000u) | 0x1FF; cpu.dbat[1] = cpu.ibat[1] = (16u << 20) | 2;       // 16 MB for the program, for both modes
    uint32_t sp = size - 4096, at = sp + 1024;
    auto put = [&](uint32_t a, uint32_t x) { for (int i = 0; i < 4; i++) ram[a + uint32_t(i)] = uint8_t(x >> (24 - 8 * i)); };
    put(sp, uint32_t(c - 1)); for (int i = 1; i < c; i++) { put(sp + uint32_t(4 * i), base + at); strcpy(reinterpret_cast<char*>(&ram[at]), v[i]); at += uint32_t(strlen(v[i])) + 1; }
    // the vectors stop the run, by a store to nowhere: handled here instead
    cpu.msr = Ppc750::MSR_FP; cpu.srr1 = Ppc750::MSR_FP | Ppc750::MSR_IR | Ppc750::MSR_DR | Ppc750::MSR_PR; cpu.srr0 = w(24);
    put(0x4000, 0x4C000064); cpu.pc = 0x4000; cpu.r[1] = base + sp; cpu.flushTlb();
    for (uint32_t x = 0; x < 0x1000; x += 0x100) put(x, 0x48000000);          // b .
    for (;;) {
        cpu.run(200);
        if (cpu.pc >= 0x1000 || (cpu.msr & Ppc750::MSR_PR)) continue;
        if (cpu.pc != 0xC00) { printf("exception %x at %08x op %08x dar %08x\n", cpu.pc, cpu.srr0, cpu.illegalOp, cpu.dar); return 1; }
        if (cpu.r[0] == 1) return 0;
        if (cpu.r[0] == 4) { fwrite(&ram[cpu.r[4] - base], 1, cpu.r[5], stdout); cpu.r[3] = cpu.r[5]; }
        cpu.pc = 0x4000;                 // rfi
    }
}
