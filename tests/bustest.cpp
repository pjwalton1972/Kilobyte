// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// C64 program pokes the IEC lines while the drive runs drive_bus.rom.
#include "../app/src/main/cpp/machines/c64/c64.h"
#include <cstdio>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[C64::W * C64::H]; static int16_t au[2048];
int main() {
    std::string R = "roms/";
    auto r = rd(R + "c64-basic.rom"), k = rd(R + "c64-kernal.rom"), c = rd(R + "c64-chargen.rom"), d = rd("drive_bus.rom");
    for (auto* x : {&k, &c, &d}) r.insert(r.end(), x->begin(), x->end());
    C64 m(r.data(), r.size());
    std::string err;
    auto disk = rd("test.d64"); m.load(disk.data(), disk.size(), "d64", false, err);   // drive needs a disk to be active
    auto prg = rd("bus.prg"); m.load(prg.data(), prg.size(), "prg", true, err);
    for (int i = 0; i < 300; i++) m.runFrame(px, au, 2048);
    uint8_t a = m.peek(0x400), b = m.peek(0x401), c2 = m.peek(0x402);
    printf("done=%02X  CLK pulled -> DATA in=%d (expect 0)  released -> DATA in=%d CLK in=%d (expect 1 1)  ATN pulled -> DATA in=%d (expect 0)\n",
           m.peek(0x403), a >> 7, b >> 7, (b >> 6) & 1, c2 >> 7);
}
