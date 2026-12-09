// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// c64trace disk maxframes lo hi count : trace instructions once PC enters [lo,hi]
#include "../app/src/main/cpp/machines/c64/c64.h"
#include <cstdio>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[C64::W * C64::H]; static int16_t au[2048];
static bool logging = false;
static void iolog(bool w, uint16_t a, uint8_t v, uint64_t c) { if (logging && (a < 0xD800 || a >= 0xDC00)) printf("      %10llu %s %04X %02X\n", (unsigned long long)c, w ? "W" : "R", a, v); }
int main(int argc, char** argv) {
    std::string R = "roms/";
    auto r = rd(R + "c64-basic.rom"), k = rd(R + "c64-kernal.rom"), c = rd(R + "c64-chargen.rom"), d = rd(R + "c64-1541.rom");
    for (auto* x : {&k, &c, &d}) r.insert(r.end(), x->begin(), x->end());
    C64 m(r.data(), r.size());
    auto disk = rd(argv[1]); std::string err, p(argv[1]);
    m.load(disk.data(), disk.size(), p.substr(p.rfind('.') + 1), true, err);
    int frames = atoi(argv[2]); int lo = strtol(argv[3], 0, 16), hi = strtol(argv[4], 0, 16); long n = atol(argv[5]);
    long skip = argc > 6 ? atol(argv[6]) : 0;
    std::vector<uint8_t> st;
    // find the frame where PC first enters the range
    int f = 0;
    for (; f < frames; f++) {
        st = m.saveState();
        bool hit = false;
        m.runFrame(px, au, 2048);
        // quick check: did PC enter range at frame end? use step mode instead below
        (void)hit;
        if (m.pcForTest() >= lo && m.pcForTest() <= hi) break;
    }
    if (getenv("FIRST")) { m.load(disk.data(), disk.size(), p.substr(p.rfind('.') + 1), true, err); m.runFrame(px, au, 2048); }
    else m.loadState(st.data(), st.size());
    long guard = 0;
    while (!(m.pcForTest() >= lo && m.pcForTest() <= hi) && guard++ < 1000000000) m.stepForTest();
    for (long i = 0; i < skip; i++) m.stepForTest();
    if (getenv("IO")) { m.ioLog = iolog; logging = true; }
    for (long i = 0; i < n; i++) {
        auto& c = m.cpuForTest();
        printf("%10llu r%03d c%02d  %04X  %02X %02X %02X  A=%02X X=%02X Y=%02X P=%02X S=%02X\n", (unsigned long long)m.cyclesForTest(), m.rasterForTest(), m.lineCycleForTest(), c.PC, m.peek(c.PC), m.peek(c.PC+1), m.peek(c.PC+2), c.A, c.X, c.Y, c.P, c.S);
        m.stepForTest();
    }
}
