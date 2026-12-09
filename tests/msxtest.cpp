// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// msxtest: model N | file F | run N | type TEXT | key K N | joy B N | png F | regs | peek A | wav F N
#include "../app/src/main/cpp/machines/msx/msx.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Msx::W * Msx::H]; static int16_t au[8192];
int main(int argc, char** argv) {
    std::vector<uint8_t> r;
    for (auto n : {"msx1-bios.rom", "msx-disk.rom", "msx2-bios.rom", "msx2-sub.rom", "msx-rs232.rom"}) { auto t = rd(std::string("roms/") + n); r.insert(r.end(), t.begin(), t.end()); }
    static Msx m(r.data(), r.size());
    auto runN = [&](int n) { for (int i = 0; i < n; i++) m.runFrame(px, au, 8192); };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "file") { auto d = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1); for (auto& c : ext) c = tolower(c); if (!m.load(d.data(), d.size(), ext, true, err)) printf("load error: %s\n", err.c_str()); printf("mapper %s\n", m.mapperName()); }
        else if (cmd == "model") m.setOption(OPT_MODEL, atoi(argv[++i]));
        else if (cmd == "serial") { m.serial.enabled = true; m.serial.carrier = true; m.reset(); }
        else if (cmd == "rx") { std::string t = argv[++i]; for (auto& ch : t) if (ch == '|') ch = 13; for (char ch : t) m.serial.toMachine.push_back(uint8_t(ch)); }
        else if (cmd == "tx") { printf("tx: '"); for (auto b : m.serial.toHost) printf("%c", b >= 32 && b < 127 ? b : '.'); printf("'\n"); m.serial.toHost.clear(); }
        else if (cmd == "tapeout") { auto t = m.tapeImage(); printf("tape %zu modified %d\n", t.size(), m.getOption(OPT_TAPE_MODIFIED)); FILE* f = fopen(argv[++i], "wb"); fwrite(t.data(), 1, t.size(), f); fclose(f); }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "type") { std::string s = argv[++i]; for (auto& c : s) if (c == '|') c = '\r'; m.typeForTest(s); runN(int(s.size()) / 4 + 10); }
        else if (cmd == "key") { int k = atoi(argv[++i]); m.setKey(k, true); runN(atoi(argv[++i])); m.setKey(k, false); runN(2); }
        else if (cmd == "joy") { int b = atoi(argv[++i]); m.setJoystick(b); runN(atoi(argv[++i])); m.setJoystick(0); }
        else if (cmd == "regs") { auto& c = m.cpuForTest(); printf("PC=%04X SP=%04X A=%02X F=%02X HL=%04X\n", c.PC, c.SP, c.A, c.F, c.HL); }
        else if (cmd == "peek") { int a = strtol(argv[++i], 0, 0); for (int q = 0; q < 16; q++) printf("%02X ", m.peek(a + q)); printf("\n"); }
        else if (cmd == "wav") { FILE* o = fopen(argv[++i], "wb"); int n = atoi(argv[++i]); long nz = 0; int mx = 0; for (int f = 0; f < n; f++) { int k = m.runFrame(px, au, 8192); for (int q = 0; q < k; q++) { if (au[q]) nz++; mx = std::max(mx, abs(au[q])); } fwrite(au, 2, k, o); } fclose(o); printf("nonzero %ld max %d\n", nz, mx); }
        else if (cmd == "png") { std::string f = argv[++i]; FILE* o = fopen("/tmp/_m.ppm", "wb"); fprintf(o, "P6 %d %d 255\n", Msx::W, Msx::H); for (int k = 0; k < Msx::W * Msx::H; k++) { fputc((px[k] >> 16) & 255, o); fputc((px[k] >> 8) & 255, o); fputc(px[k] & 255, o); } fclose(o); std::string c = "python3 -c \"from PIL import Image; im=Image.open('/tmp/_m.ppm'); im.resize((im.size[0], im.size[1]*2), Image.NEAREST).save('" + f + "')\""; if (system(c.c_str())) {} }
    }
}
