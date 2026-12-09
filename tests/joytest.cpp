// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "../app/src/main/cpp/machines/c64/c64.h"
#include <cstdio>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[C64::W * C64::H]; static int16_t au[2048];
int main() {
    std::string R = "roms/";
    auto r = rd(R + "c64-basic.rom"), k = rd(R + "c64-kernal.rom"), c = rd(R + "c64-chargen.rom");
    r.insert(r.end(), k.begin(), k.end()); r.insert(r.end(), c.begin(), c.end());
    for (int port : {1, 2}) for (int dir : {8, 4}) {
        C64 m(r.data(), r.size());
        m.setOption(OPT_JOY_PORT, port);
        auto prg = rd("joy.prg"); std::string err; m.load(prg.data(), prg.size(), "prg", true, err);
        for (int i = 0; i < 250; i++) m.runFrame(px, au, 2048);
        m.setJoystick(dir);
        for (int i = 0; i < 20; i++) m.runFrame(px, au, 2048);
        // read the last printed line from screen memory (screen codes)
        std::string line;
        for (int row = 24; row >= 0 && line.empty(); row--) {
            std::string s; for (int col = 0; col < 40; col++) { uint8_t ch = m.peek(0x400 + row * 40 + col); s += (ch >= 48 && ch <= 57) ? char(ch) : ' '; }
            if (s.find_first_not_of(' ') != std::string::npos) line = s;
        }
        printf("port %d %s -> $DC01 $DC00 = %s\n", port, dir == 8 ? "UP  " : "DOWN", line.c_str());
    }
}
