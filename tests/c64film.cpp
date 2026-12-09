// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs a disk and saves a screenshot every N frames: c64film disk frames every prefix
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
    if (!m.load(disk.data(), disk.size(), p.substr(p.rfind('.') + 1), true, err)) { printf("load error %s\n", err.c_str()); return 1; }
    int frames = atoi(argv[2]), every = atoi(argv[3]);
    long energy = 0;
    for (int i = 1; i <= frames; i++) {
        int n = m.runFrame(px, au, 2048);
        for (int j = 0; j < n; j++) energy += au[j] < 0 ? -au[j] : au[j];
        if (i % every == 0) {
            char name[256]; snprintf(name, sizeof name, "%s%05d.ppm", argv[4], i);
            FILE* f = fopen(name, "wb"); fprintf(f, "P6 %d %d 255\n", C64::W, C64::H);
            for (int q = 0; q < C64::W * C64::H; q++) { uint8_t b[3] = {uint8_t(px[q] >> 16), uint8_t(px[q] >> 8), uint8_t(px[q])}; fwrite(b, 1, 3, f); }
            fclose(f);
            printf("frame %d: drive busy=%d audio=%ld pc=%04X jam=%d drivepc=%04X track=%d\n", i, m.getOption(OPT_DRIVE_BUSY), energy, m.pcForTest(), m.cpuForTest().jammed, m.driveForTest() ? m.driveForTest()->cpu.PC : 0, m.driveForTest() ? m.driveForTest()->halfTrack() : 0); energy = 0;
        }
    }
}
