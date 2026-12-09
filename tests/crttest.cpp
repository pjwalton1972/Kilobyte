// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "../app/src/main/cpp/machines/c64/c64.h"
#include <cstdio>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[C64::W * C64::H]; static int16_t au[4096];
int main(int argc, char** argv) {
    std::string R = "roms/";
    auto r = rd(R + "c64-basic.rom"), k = rd(R + "c64-kernal.rom"), c = rd(R + "c64-chargen.rom");
    r.insert(r.end(), k.begin(), k.end()); r.insert(r.end(), c.begin(), c.end());
    for (int i = 1; i < argc; i++) {
        C64 m(r.data(), r.size());
        auto f = rd(argv[i]); std::string err;
        bool ok = m.load(f.data(), f.size(), "crt", true, err);
        for (int j = 0; j < 100; j++) m.runFrame(px, au, 4096);
        printf("%-30s load=%d %s border=%06X pc=%04X\n", argv[i], ok, err.c_str(), px[5 * C64::W + 5] & 0xFFFFFF, m.pcForTest());
    }
}
