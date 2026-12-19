// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// sttest: model N | file F | run N | key K | mouse DX DY B | shot F | peek A | regs | prn [F.pdf] | chord A B
#include "../app/src/main/cpp/machines/atarist/atarist.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[AtariST::W * AtariST::H]; static int16_t au[8192];
int main(int argc, char** argv) {
    std::vector<uint8_t> r;
    for (auto n : {"tos100uk.img", "tos102uk.img", "tos104uk.img", "emutos-192uk.img"}) { std::string p = std::string("roms/") + n; FILE* t0 = fopen(p.c_str(), "rb"); if (!t0) continue; fclose(t0); auto t = rd(p); r.insert(r.end(), t.begin(), t.end()); }
    static AtariST m(r.data(), r.size());
    auto runN = [&](int n) { for (int i = 0; i < n; i++) m.runFrame(px, au, 4096); };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "model") m.setOption(OPT_MODEL, atoi(argv[++i]));
        else if (cmd == "file") { auto d = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1); if (!m.load(d.data(), d.size(), ext, true, err)) printf("load error: %s\n", err.c_str()); }
        else if (cmd == "hd") { if (m.attachHardDiskFile(argv[++i]) != 0) printf("hd attach failed\n"); }
        else if (cmd == "hdout") { int mod = m.getOption(OPT_HD_MODIFIED); printf("hd modified %d flush %d\n", mod, m.flushHardDiskFile(argv[++i])); }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "prn") { printf("printed: used %d [%s]\n", int(m.printer.used()), m.printer.text().c_str()); if (i + 1 < argc && strstr(argv[i + 1], ".pdf")) { auto p = m.printer.pdf(); FILE* o = fopen(argv[++i], "wb"); fwrite(p.data(), 1, p.size(), o); fclose(o); } }
        else if (cmd == "chord") { int a = strtol(argv[++i], 0, 0), b = strtol(argv[++i], 0, 0); m.setKey(a, true); runN(3); m.setKey(b, true); runN(5); m.setKey(b, false); runN(3); m.setKey(a, false); runN(3); }
        else if (cmd == "key") { int k = strtol(argv[++i], 0, 0); m.setKey(k, true); runN(3); m.setKey(k, false); runN(3); }
        else if (cmd == "mouse") { int dx = atoi(argv[++i]), dy = atoi(argv[++i]), b = atoi(argv[++i]); m.setMouse(dx, dy, b); runN(2); }
        else if (cmd == "peek") { int a = strtol(argv[++i], 0, 0); for (int q = 0; q < 16; q++) printf("%02X ", m.peek(a + q)); printf("\n"); }
        else if (cmd == "regs") { auto& c = m.cpuForTest(); printf("PC=%06X SR=%04X D0=%08X D1=%08X A0=%08X A7=%08X USP=%08X\n", c.pc, c.sr, c.d[0], c.d[1], c.a[0], c.a[7], c.usp); }
        else if (cmd == "shot") { FILE* o = fopen(argv[++i], "wb"); fprintf(o, "P6 %d %d 255\n", AtariST::W, AtariST::H); for (int k = 0; k < AtariST::W * AtariST::H; k++) { uint32_t p = px[k]; fputc((p >> 16) & 255, o); fputc((p >> 8) & 255, o); fputc(p & 255, o); } fclose(o); }
    }
}
