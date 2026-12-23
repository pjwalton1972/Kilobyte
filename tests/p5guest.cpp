// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs p5guest.bin (p5guest.asm) in CpuX86 and prints what it writes to port
// E9, to compare with QEMU's Pentium MMX:
//   nasm -f bin -o p5guest.bin p5guest.asm
//   C=../app/src/main/cpp/core
//   g++ -O2 -std=c++17 -I$C -o p5guest p5guest.cpp $C/i386*.cpp $C/i586.cpp $C/i[35]87.cpp $C/f80.cpp $C/mmx.cpp
//   ./p5guest p5guest.bin > ours.txt
//   qemu-system-i386 -cpu pentium,model=4,stepping=3,mmx=on,apic=off -bios p5guest.bin -display none -debugcon file:qemu.txt
//       -device isa-debug-exit,iobase=0xf4,iosize=1 -no-reboot
//   diff ours.txt qemu.txt            # the differences expected are in docs/development.md
#include "i386.h"
#include <cstdio>
#include <vector>

static std::vector<uint8_t> ram(32 << 20), rom(65536);
struct Bus : BusX86 {
    bool done = false;
    uint8_t memRead8(uint32_t a) override { return a >= 0xFFFF0000u ? rom[a & 0xFFFF] : a < ram.size() ? ram[a] : 0xFF; }
    void memWrite8(uint32_t a, uint8_t v) override { if (a < ram.size()) ram[a] = v; }
    uint8_t in8(uint16_t) override { return 0xFF; }
    void out8(uint16_t p, uint8_t v) override { if (p == 0xE9) putchar(v); if (p == 0xF4) done = true; }
    bool intr() override { return false; }
    uint8_t inta() override { return 0; }
    void shutdown() override { printf("\nshutdown\n"); done = true; }
};

int main(int argc, char** argv) {
    FILE* f = fopen(argc > 1 ? argv[1] : "p5guest.bin", "rb");
    if (!f || fread(rom.data(), 1, 65536, f) != 65536) { fprintf(stderr, "no program\n"); return 1; }
    fclose(f);
    std::copy(rom.begin(), rom.end(), ram.begin() + 0xF0000);
    Bus bus;
    CpuX86 cpu(&bus);
    cpu.setModel(CpuX86::M586, true);
    std::vector<uint8_t*> map(ram.size() >> 12);
    for (size_t i = 0; i < map.size(); i++) map[i] = &ram[i << 12];
    cpu.rdMap = cpu.wrMap = map.data(); cpu.mapPages = uint32_t(map.size());
    cpu.reset();
    for (long i = 0; i < 20000000 && !bus.done; i++) cpu.step();
    if (!bus.done) printf("\nno end: eip %08x\n", cpu.eip);
    return 0;
}
