// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs a test drive ROM on the emulated 1541 with a disk inserted, then dumps
// what it read. drivetest driverom disk.d64|nib|g64 frames
#include "../app/src/main/cpp/machines/c64/c64.h"
#include <cstdio>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[C64::W * C64::H]; static int16_t au[2048];
int main(int argc, char** argv) {
    std::string R = "roms/";
    auto r = rd(R + "c64-basic.rom"), k = rd(R + "c64-kernal.rom"), c = rd(R + "c64-chargen.rom"), d = rd(argv[1]);
    for (auto* x : {&k, &c, &d}) r.insert(r.end(), x->begin(), x->end());
    C64 m(r.data(), r.size());
    auto disk = rd(argv[2]); std::string err, p(argv[2]);
    if (!m.load(disk.data(), disk.size(), p.substr(p.rfind('.') + 1), false, err)) { printf("load error %s\n", err.c_str()); return 1; }
    for (int i = 0; i < atoi(argv[3]); i++) m.runFrame(px, au, 2048);
    Drive1541* dr = m.driveForTest();
    printf("  done=%02X halftrack=%d raw:", dr->ram[0x400], dr->halfTrack());
    for (int i = 0; i < 10; i++) printf(" %02X", dr->ram[0x300 + i]);
    // decode as GCR (5 bytes -> 4)
    static const int T[32] = {-1,-1,-1,-1,-1,-1,-1,-1,-1,8,0,1,-1,12,4,5,-1,-1,2,3,-1,15,6,7,-1,9,10,11,-1,13,14,-1};
    printf("  decoded:");
    for (int half = 0; half < 2; half++) {
        uint64_t g = 0;
        for (int i = 0; i < 5; i++) g = (g << 8) | dr->ram[0x300 + half * 5 + i];
        for (int k2 = 0; k2 < 4; k2++) {
            int hi = T[(g >> (35 - k2 * 10)) & 31], lo = T[(g >> (30 - k2 * 10)) & 31];
            printf(" %02X", (hi < 0 || lo < 0) ? 0xEE : (hi << 4 | lo));
        }
    }
    printf("\n");
}
