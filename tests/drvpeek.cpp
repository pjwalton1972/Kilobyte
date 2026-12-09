// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// drvpeek disk frames n : trace drive instructions after N frames; dump drive RAM to /tmp/drv.bin
#include "../app/src/main/cpp/machines/c64/c64.h"
#include <cstdio>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[C64::W * C64::H]; static int16_t au[2048];
int main(int argc, char** argv) {
    std::string R = "roms/";
    auto r = rd(R + "c64-basic.rom"), k = rd(R + "c64-kernal.rom"), c = rd(R + "c64-chargen.rom"), d = rd(R + "c64-1541.rom");
    for (auto* x : {&k, &c, &d}) r.insert(r.end(), x->begin(), x->end());
    C64 m(r.data(), r.size());
    auto disk = rd(argv[1]); std::string err, p(argv[1]);
    m.load(disk.data(), disk.size(), p.substr(p.rfind('.') + 1), true, err);
    int frames = atoi(argv[2]), n = atoi(argv[3]);
    for (int i = 0; i < frames; i++) m.runFrame(px, au, 2048);
    Drive1541* dr = m.driveForTest();
    FILE* f = fopen("/tmp/drv.bin", "wb"); fwrite(dr->ram, 1, 0x800, f); fclose(f);
    for (int i = 0; i < n; i++) {
        auto& c = dr->cpu;
        uint8_t b0 = c.PC < 0x800 ? dr->ram[c.PC] : 0, b1 = c.PC < 0x800 ? dr->ram[c.PC+1] : 0, b2 = c.PC < 0x800 ? dr->ram[c.PC+2] : 0;
        printf("%04X  %02X %02X %02X  A=%02X X=%02X Y=%02X P=%02X S=%02X\n", c.PC, b0, b1, b2, c.A, c.X, c.Y, c.P, c.S);
        dr->step();
    }
}
