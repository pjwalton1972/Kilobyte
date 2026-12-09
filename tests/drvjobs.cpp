// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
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
    int frames = atoi(argv[2]);
    Drive1541* dr = m.driveForTest();
    uint8_t last[6] = {0};
    for (int i = 0; i < frames; i++) {
        for (int s = 0; s < 200; s++) {
            m.runFrame(px, au, 2048);   // coarse
            break;
        }
        bool ch = false; for (int j = 0; j < 6; j++) if (dr->ram[j] != last[j]) ch = true;
        if (ch) {
            printf("frame %4d jobs:", i); for (int j = 0; j < 6; j++) printf(" %02X", dr->ram[j]);
            printf("  ts4=%d/%d id=%02X%02X ht=%d\n", dr->ram[0x0E], dr->ram[0x0F], dr->ram[0x12], dr->ram[0x13], dr->halfTrack());
            for (int j = 0; j < 6; j++) last[j] = dr->ram[j];
        }
    }
}
