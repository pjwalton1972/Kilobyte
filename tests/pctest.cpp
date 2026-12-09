// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// pctest: model N | mouse DX DY B | file F | hd F | run N | type TEXT | key K | shot F | peek A | regs | wav F N
#include "../app/src/main/cpp/machines/pc/pc.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Pc::W * Pc::H]; static int16_t au[8192];
int main(int argc, char** argv) {
    auto r = rd("roms/pcxt.rom"); auto t = rd("roms/tandy1000.rom"); auto f = rd("roms/cga-font.rom");
    r.insert(r.end(), t.begin(), t.end()); r.insert(r.end(), f.begin(), f.end()); auto fd = rd("roms/pc-freedos.img"); r.insert(r.end(), fd.begin(), fd.end());
    static Pc m(r.data(), r.size());
    auto runN = [&](int n) { for (int i = 0; i < n; i++) m.runFrame(px, au, 4096); };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "model") m.setOption(OPT_MODEL, atoi(argv[++i]));
        else if (cmd == "file") { auto d = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1); if (!m.load(d.data(), d.size(), ext, true, err)) printf("load error: %s\n", err.c_str()); }
        else if (cmd == "disk") { auto d = rd(argv[++i]); std::string err; if (!m.insertDisk(0, d.data(), d.size(), err)) printf("disk error: %s\n", err.c_str()); }
        else if (cmd == "hd") { auto d = rd(argv[++i]); std::string err; if (!m.attachHardDisk(d.data(), d.size(), err)) printf("hd error: %s\n", err.c_str()); m.reset(); }
        else if (cmd == "cpu") m.setOption(OPT_CPU_KHZ, atoi(argv[++i]));
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "mouse") { int dx = atoi(argv[++i]), dy = atoi(argv[++i]), b = atoi(argv[++i]); m.setMouse(dx, dy, b); runN(10); }
        else if (cmd == "type") { std::string s = argv[++i]; for (auto& ch : s) if (ch == '|') ch = '\r'; m.typeForTest(s); runN(s.size() * 4 + 20); }
        else if (cmd == "key") { int k = strtol(argv[++i], 0, 0); m.setKey(k, true); runN(3); m.setKey(k, false); runN(3); }
        else if (cmd == "peek") { int a = strtol(argv[++i], 0, 0); for (int q = 0; q < 16; q++) printf("%02X ", m.peek(a + q)); printf("\n"); }
        else if (cmd == "regs") { auto& c = m.cpuForTest(); printf("AX=%04X BX=%04X CX=%04X DX=%04X SI=%04X DI=%04X BP=%04X SP=%04X CS=%04X DS=%04X ES=%04X SS=%04X IP=%04X F=%04X\n", c.r[0], c.r[3], c.r[1], c.r[2], c.r[6], c.r[7], c.r[5], c.r[4], c.sr[1], c.sr[3], c.sr[0], c.sr[2], c.ip, c.flags); }
        else if (cmd == "text") { for (int y = 0; y < 25; y++) { std::string s; for (int x = 0; x < 80; x++) { int a = 0xB8000 + (y * 80 + x) * 2; uint8_t ch = m.peek(a); s += (ch >= 32 && ch < 127) ? char(ch) : (ch ? '.' : ' '); } while (!s.empty() && s.back() == ' ') s.pop_back(); printf("|%s\n", s.c_str()); } }
        else if (cmd == "shot") { FILE* o = fopen(argv[++i], "wb"); fprintf(o, "P6 %d %d 255\n", Pc::W, Pc::H); for (int k = 0; k < Pc::W * Pc::H; k++) { uint32_t p = px[k]; fputc((p >> 16) & 255, o); fputc((p >> 8) & 255, o); fputc(p & 255, o); } fclose(o); }
        else if (cmd == "wav") { FILE* o = fopen(argv[++i], "wb"); int n = atoi(argv[++i]); for (int fr = 0; fr < n; fr++) { int k = m.runFrame(px, au, 4096); fwrite(au, 2, k, o); } fclose(o); }
    }
}
