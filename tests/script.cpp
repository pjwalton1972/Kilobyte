// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// script: c64 scripted run. args: file then commands:
//   run N | fire N | joy BITS N | key K N | tape FILE | play | shot NAME | save F | load F
#include "../app/src/main/cpp/machines/c64/c64.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[C64::W * C64::H]; static int16_t au[4096];
static void shot(const char* name) {
    FILE* f = fopen(name, "wb"); fprintf(f, "P6 %d %d 255\n", C64::W, C64::H);
    for (int q = 0; q < C64::W * C64::H; q++) { uint8_t b[3] = {uint8_t(px[q] >> 16), uint8_t(px[q] >> 8), uint8_t(px[q])}; fwrite(b, 1, 3, f); }
    fclose(f);
}
int main(int argc, char** argv) {
    std::string R = "roms/";
    auto r = rd(R + "c64-basic.rom"), k = rd(R + "c64-kernal.rom"), c = rd(R + "c64-chargen.rom"), d = rd(R + "c64-1541.rom");
    for (auto* x : {&k, &c, &d}) r.insert(r.end(), x->begin(), x->end());
    C64 m(r.data(), r.size());
    int i = 1;
    for (; i < argc; i++) {
        std::string cmd = argv[i];
        auto runN = [&](int n) { for (int f = 0; f < n; f++) m.runFrame(px, au, 4096); };
        if (cmd == "file") { auto f = rd(argv[++i]); std::string err, p(argv[i]); if (!m.load(f.data(), f.size(), p.substr(p.rfind('.') + 1), true, err)) printf("err %s\n", err.c_str()); }
        else if (cmd == "tape") { auto f = rd(argv[++i]); std::string err; m.load(f.data(), f.size(), "tap", false, err); }
        else if (cmd == "play") m.tapePlay(true);
        else if (cmd == "ntsc") m.setOption(OPT_VIDEO, atoi(argv[++i]));
        else if (cmd == "peek") { int a = strtol(argv[++i], 0, 16); printf("%04X=%02X\n", a, m.peek(a)); }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "fire") { m.setJoystick(16); runN(atoi(argv[++i])); m.setJoystick(0); }
        else if (cmd == "joy") { int b = atoi(argv[++i]); m.setJoystick(b); runN(atoi(argv[++i])); m.setJoystick(0); }
        else if (cmd == "key") { int kk = atoi(argv[++i]); m.setKey(kk, true); runN(atoi(argv[++i])); m.setKey(kk, false); }
        else if (cmd == "shot") shot(argv[++i]);
        else if (cmd == "save") { auto s = m.saveState(); FILE* f = fopen(argv[++i], "wb"); fwrite(s.data(), 1, s.size(), f); fclose(f); }
        else if (cmd == "load") { auto s = rd(argv[++i]); m.loadState(s.data(), s.size()); }
        else if (cmd == "status") printf("pc=%04X tapeplaying=%d pos=%zu/%zu motor=%d\n", m.pcForTest(), m.tapePlaying(), m.tapePosForTest(), m.tapeLenForTest(), m.motorForTest());
        else if (cmd == "trace") { int n = atoi(argv[++i]); for (int f = 0; f < n; f++) { m.runFrame(px, au, 4096); if (f % 250 == 0) printf("f%d pc=%04X pos=%zu/%zu motor=%d play=%d\n", f, m.pcForTest(), m.tapePosForTest(), m.tapeLenForTest(), m.motorForTest(), m.tapePlaying()); } }
    }
}
