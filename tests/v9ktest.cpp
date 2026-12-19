// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// v9ktest: file F | run N | type TEXT | key K N | png F | regs | peek A | state | dsk F | prn
#include "../app/src/main/cpp/machines/victor9k/victor9k.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Victor9k::W * Victor9k::H]; static int16_t au[4096];
int main(int argc, char** argv) {
    std::vector<uint8_t> r;
    for (auto n : {"victor9k-bios.rom", "victor9k-gcr.rom", "victor9k-scp.rom", "victor9k-kb.rom"}) { auto t = rd(std::string("roms/") + n); r.insert(r.end(), t.begin(), t.end()); }
    static Victor9k m(r.data(), r.size());
    auto runN = [&](int n) { for (int i = 0; i < n; i++) m.runFrame(px, au, 4096); };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "file") { auto d = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1); if (!m.load(d.data(), d.size(), ext, true, err)) printf("load error: %s\n", err.c_str()); }
        else if (cmd == "serial") { m.serial.enabled = true; m.serial.carrier = true; }
        else if (cmd == "rx") { for (char ch : std::string(argv[++i])) m.serial.toMachine.push_back(ch == '~' ? '\r' : ch); }
        else if (cmd == "tx") { printf("tx:"); for (auto b : m.serial.toHost) printf(" %02X", b); printf("\n"); m.serial.toHost.clear(); }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "type") { std::string s = argv[++i]; for (auto& c : s) if (c == '|') c = '\r';  runN(int(s.size()) * 8 + 40); }
        else if (cmd == "key") { int k = atoi(argv[++i]); m.setKey(k, true); runN(atoi(argv[++i])); m.setKey(k, false); runN(2); }
        else if (cmd == "regs") printf("CS:IP=%04X:%04X\n", m.cpuForTest().sr[1], m.cpuForTest().ip);
        else if (cmd == "prn") printf("printed: [%s]\n", m.printer.text().c_str());
        else if (cmd == "peek") { int a = strtol(argv[++i], 0, 0); for (int q = 0; q < 16; q++) printf("%02X ", m.peek(a + q)); printf("\n"); }
        else if (cmd == "state") { auto s = m.saveState(); printf("state %zu, reload %d\n", s.size(), m.loadState(s.data(), s.size())); }
        else if (cmd == "dsk") { auto d = m.diskImage(); FILE* o = fopen(argv[++i], "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); printf("modified %d\n", m.getOption(OPT_DISK_MODIFIED)); }
        else if (cmd == "wav") { int n = atoi(argv[++i]); long nz = 0; for (int f = 0; f < n; f++) { int k = m.runFrame(px, au, 4096); for (int q = 0; q < k; q++) if (abs(au[q]) > 100) nz++; } printf("loud samples %ld\n", nz); }
        else if (cmd == "png") { std::string f = argv[++i]; FILE* o = fopen("/tmp/_v.ppm", "wb"); fprintf(o, "P6 %d %d 255\n", Victor9k::W, Victor9k::H); for (int k = 0; k < Victor9k::W * Victor9k::H; k++) { fputc((px[k] >> 16) & 255, o); fputc((px[k] >> 8) & 255, o); fputc(px[k] & 255, o); } fclose(o); std::string c = "python3 -c \"from PIL import Image; im=Image.open('/tmp/_v.ppm'); im.resize((im.size[0], im.size[1]*2), Image.NEAREST).save('" + f + "')\""; if (system(c.c_str())) {} }
    }
}
