// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Trace instructions of a Lorenz test from when PC first enters [lo,hi].
#include "../app/src/main/cpp/machines/c64/c64.h"
#include <cstdio>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) return v; fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[C64::W * C64::H]; static int16_t au[4096];
int main(int argc, char** argv) {
    std::string R = "roms/";
    auto r = rd(R + "c64-basic.rom"), k = rd(R + "c64-kernal.rom"), c = rd(R + "c64-chargen.rom");
    r.insert(r.end(), k.begin(), k.end()); r.insert(r.end(), c.begin(), c.end());
    C64 m(r.data(), r.size());
    auto prg = rd(argv[1]); std::string err;
    m.load(prg.data(), prg.size(), "prg", true, err);
    int lo = strtol(argv[2], 0, 16), hi = strtol(argv[3], 0, 16), n = atoi(argv[4]);
    std::vector<uint8_t> st = m.saveState();
    for (int f = 0; f < 20000 && !m.cpuForTest().jammed; f++) { st = m.saveState(); m.runFrame(px, au, 4096); }
    m.loadState(st.data(), st.size());
    long guard = 0;
    std::vector<std::string> ring;
    char buf[200];
    while (!m.cpuForTest().jammed && guard++ < 50000000) {
        auto& c = m.cpuForTest();
        if (c.PC >= lo && c.PC <= hi) {
        snprintf(buf, sizeof buf, "%04X  %02X %02X %02X   A=%02X X=%02X Y=%02X P=%02X S=%02X  [00]=%02X [01]=%02X\n", c.PC, m.peek(c.PC), m.peek(c.PC+1), m.peek(c.PC+2), c.A, c.X, c.Y, c.P, c.S, m.peek(0), m.peek(1));
        ring.push_back(buf); if ((int)ring.size() > n) ring.erase(ring.begin());
        }
        m.stepForTest();
    }
    for (auto& l : ring) fputs(l.c_str(), stdout);
}
