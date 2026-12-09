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
    auto disk = rd(argv[1]); std::string err; m.load(disk.data(), disk.size(), "nib", true, err);
    int frames = atoi(argv[2]);
    for (int i = 1; i <= frames; i++) {
        m.runFrame(px, au, 2048);
        if (i % 50 == 0 && i >= atoi(argv[3])) {
            Drive1541* dr = m.driveForTest();
            printf("f%d c64 PC=%04X | drive PC=%04X ht=%d motor=%d jobs:", i, m.pcForTest(), dr->cpu.PC, dr->halfTrack(), dr->motorOn());
            for (int j = 0; j < 6; j++) printf(" %02X", dr->ram[j]);
            printf("\n");
        }
    }
    // dump the loader that was loaded and any drive code
    FILE* f = fopen("/tmp/c64ram.bin", "wb"); for (int a = 0; a < 65536; a++) { uint8_t b = m.peek(a); fwrite(&b, 1, 1, f); } fclose(f);
    f = fopen("/tmp/driveram.bin", "wb"); fwrite(m.driveForTest()->ram, 1, 0x800, f); fclose(f);
}
