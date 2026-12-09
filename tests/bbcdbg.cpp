// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "../app/src/main/cpp/machines/bbc/bbc.h"
#include <cstdio>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Bbc::W * Bbc::H]; static int16_t au[4096];
int main(int argc, char** argv) {
    std::string R = "roms/";
    std::vector<uint8_t> r;
    for (const char* n : {"bbc-os12.rom", "bbc-basic2.rom", "bbc-dfs226.rom", "bbc-teletext.rom"}) { auto x = rd(R + n); r.insert(r.end(), x.begin(), x.end()); }
    Bbc m(r.data(), r.size());
    int n = argc > 1 ? atoi(argv[1]) : 10;
    for (int f = 0; f < n; f++) { m.runFrame(px, au, 4096); printf("%d pc=%04X cyc=%llu 00=%02X %02X\n", f, m.pcForTest(), (unsigned long long)m.cyclesForTest(), m.peek(0), m.peek(1)); }
}
