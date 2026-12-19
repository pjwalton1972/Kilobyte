// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// aprtest: file F | drive N F | run N | type TEXT | key K N | text | png F | regs | state | dsk F | wav N | peek A
#include "../app/src/main/cpp/machines/apricot/apricot.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Apricot::W * Apricot::H]; static int16_t au[4096];
int main(int argc, char** argv) {
    auto r = rd("roms/apricot-bios.rom");
    auto fnt = rd("roms/cga-font.rom"); r.insert(r.end(), fnt.begin(), fnt.end());
    static Apricot m(r.data(), r.size());
    auto runN = [&](int n) { for (int i = 0; i < n; i++) m.runFrame(px, au, 4096); };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "file") { auto d = rd(argv[++i]); std::string err; if (!m.load(d.data(), d.size(), "dsk", true, err)) printf("load error: %s\n", err.c_str()); }
        else if (cmd == "drive") { int d = atoi(argv[++i]); auto b = rd(argv[++i]); std::string err; if (!m.loadDrive(d, b.data(), b.size(), err)) printf("err %s\n", err.c_str()); }
        else if (cmd == "hd") { std::string f = argv[++i]; std::vector<uint8_t> d; if (f.rfind("new", 0) == 0) d.assign(size_t(atoi(f.c_str() + 3)) * 16 * 512 * 4, 0); else d = rd(f); std::string err; if (!m.load(d.data(), d.size(), "hdd", false, err)) printf("hd err %s\n", err.c_str()); }
        else if (cmd == "hdsave") { auto d = m.takeHardDisk(); FILE* o = fopen(argv[++i], "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "type") { std::string s = argv[++i]; for (auto& c : s) if (c == '|') c = '\r'; m.typeForTest(s); runN(int(s.size()) * 6 + 50); }
        else if (cmd == "key") { int k = atoi(argv[++i]); m.setKey(k, true); runN(atoi(argv[++i])); m.setKey(k, false); runN(2); }
        else if (cmd == "lcd") { auto t = m.keyboardDisplay(); printf("[%s]\n[%s]\n", t.substr(0, 40).c_str(), t.substr(40).c_str()); }
        else if (cmd == "text") printf("%s", m.screenText().c_str());
        else if (cmd == "prn") printf("printed: [%s]\n", m.printer.text().c_str());
        else if (cmd == "regs") { auto& c = m.cpuForTest(); printf("CS:IP=%04X:%04X AX=%04X BX=%04X CX=%04X DX=%04X SP=%04X\n", c.sr[1], c.ip, c.r[0], c.r[3], c.r[1], c.r[2], c.r[4]); }
        else if (cmd == "peek") { int a = strtol(argv[++i], 0, 0); for (int q = 0; q < 16; q++) printf("%02X ", m.peek(a + q)); printf("\n"); }
        else if (cmd == "frames") { int n = atoi(argv[++i]); for (int f = 0; f < n; f++) { m.runFrame(px, au, 4096); auto& c = m.cpuForTest(); printf("%d %04X:%04X SP=%04X\n", f, c.sr[1], c.ip, c.r[4]); } }
        else if (cmd == "dump") { int a = strtol(argv[++i], 0, 0), n = strtol(argv[++i], 0, 0); FILE* o = fopen(argv[++i], "wb"); for (int q = 0; q < n; q++) fputc(m.peek(a + q), o); fclose(o); }
        else if (cmd == "state") { auto s = m.saveState(); printf("state %zu, reload %d\n", s.size(), m.loadState(s.data(), s.size())); }
        else if (cmd == "dsk") { auto d = m.diskImage(); FILE* o = fopen(argv[++i], "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); printf("modified %d\n", m.getOption(OPT_DISK_MODIFIED)); }
        else if (cmd == "wav") { int n = atoi(argv[++i]); long nz = 0; for (int f = 0; f < n; f++) { int k = m.runFrame(px, au, 4096); for (int q = 0; q < k; q++) if (abs(au[q]) > 100) nz++; } printf("loud samples %ld\n", nz); }
        else if (cmd == "png") { std::string f = argv[++i]; FILE* o = fopen("/tmp/_a.ppm", "wb"); fprintf(o, "P6 %d %d 255\n", Apricot::W, Apricot::H); for (int k = 0; k < Apricot::W * Apricot::H; k++) { fputc((px[k] >> 16) & 255, o); fputc((px[k] >> 8) & 255, o); fputc(px[k] & 255, o); } fclose(o); std::string c = "python3 -c \"from PIL import Image; im=Image.open('/tmp/_a.ppm'); im.save('" + f + "')\""; if (system(c.c_str())) {} }
    }
}
