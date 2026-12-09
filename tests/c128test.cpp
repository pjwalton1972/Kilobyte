// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// c128test: file F | run N | type TEXT | key K N | png F | regs | k4080 | state
#include "../app/src/main/cpp/machines/c128/c128.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[C128::W * C128::H]; static int16_t au[4096];
int main(int argc, char** argv) {
    std::vector<uint8_t> r;
    for (auto n : {"c64-basic.rom", "c64-kernal.rom", "c128-chargen.rom", "c128-basic.rom", "c128-kernal.rom"}) { auto t = rd(std::string("roms/") + n); r.insert(r.end(), t.begin(), t.end()); }
    static C128 m(r.data(), r.size());
    auto runN = [&](int n) { for (int i = 0; i < n; i++) m.runFrame(px, au, 4096); };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "file") { auto d = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1); if (!m.load(d.data(), d.size(), ext, true, err)) printf("load error: %s\n", err.c_str()); }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "type") { std::string s = argv[++i]; for (auto& c : s) if (c == '|') c = '\r'; m.coreForTest().typeForTest(s); runN(int(s.size()) + 30); }
        else if (cmd == "key") { int k = atoi(argv[++i]); m.setKey(k, true); runN(atoi(argv[++i])); m.setKey(k, false); runN(2); }
        else if (cmd == "k4080") { m.setKey(C128::KEY_4080, true); m.setKey(C128::KEY_4080, false); }
        else if (cmd == "reset") m.reset();
        else if (cmd == "peek") { int a = strtol(argv[++i], 0, 0); for (int q = 0; q < 8; q++) printf("%02X ", m.coreForTest().peek(a + q)); printf(" | bank1: "); for (int q = 0; q < 8; q++) printf("%02X ", m.coreForTest().peek1(a + q)); printf(" vic18=%02X 11=%02X\n", m.coreForTest().vicForTest(0x18), m.coreForTest().vicForTest(0x11)); }
        else if (cmd == "regs") printf("PC=%04X\n", m.coreForTest().pcForTest());
        else if (cmd == "state") { auto s = m.saveState(); printf("state %zu, reload %d\n", s.size(), m.loadState(s.data(), s.size())); }
        else if (cmd == "png") { std::string f = argv[++i]; FILE* o = fopen("/tmp/_c.ppm", "wb"); fprintf(o, "P6 %d %d 255\n", C128::W, C128::H); for (int k = 0; k < C128::W * C128::H; k++) { fputc((px[k] >> 16) & 255, o); fputc((px[k] >> 8) & 255, o); fputc(px[k] & 255, o); } fclose(o); std::string c = "python3 -c \"from PIL import Image; im=Image.open('/tmp/_c.ppm'); im.resize((im.size[0], im.size[1]*2), Image.NEAREST).save('" + f + "')\""; if (system(c.c_str())) {} }
    }
}
