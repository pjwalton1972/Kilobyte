// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "../app/src/main/cpp/machines/c64/c64.h"
#include <cstdio>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[C64::W * C64::H]; static int16_t au[2048];
int main() {
    std::string R = "roms/";
    auto r = rd(R + "c64-basic.rom"), k = rd(R + "c64-kernal.rom"), c = rd(R + "c64-chargen.rom"), d = rd("drive_irq.rom");
    for (auto* x : {&k, &c, &d}) r.insert(r.end(), x->begin(), x->end());
    C64 m(r.data(), r.size());
    std::string err; auto disk = rd("test.d64"); m.load(disk.data(), disk.size(), "d64", false, err);
    auto prg = rd("bus.prg"); m.load(prg.data(), prg.size(), "prg", true, err);   // pulls ATN once
    for (int i = 0; i < 300; i++) m.runFrame(px, au, 2048);     // ~5.99 s of C64 time
    Drive1541* dr = m.driveForTest();
    int t1 = dr->ram[0x301] | (dr->ram[0x302] << 8);
    printf("ATN interrupts: %d (expect >= 1)   T1 interrupts: %d (expect ~%d for 1000-cycle period)\n",
           dr->ram[0x300], t1, int(300 * 19656 / 985248.0 * 1000000 / 1000));
}
