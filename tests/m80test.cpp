// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// m80test: file F | drive B F | run N | type TEXT | key K N | text | png F | regs | state | dsk F | wav N
#include "../app/src/main/cpp/machines/max80/max80.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Max80::W * Max80::H]; static int16_t au[4096];
int main(int argc, char** argv) {
    auto r = rd("roms/max80-boot.rom");
    static Max80 m(r.data(), r.size());
    auto runN = [&](int n) { for (int i = 0; i < n; i++) m.runFrame(px, au, 4096); };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "file") { auto d = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1); for (auto& c : ext) c = tolower(c); if (!m.load(d.data(), d.size(), ext, true, err)) printf("load error: %s\n", err.c_str()); }
        else if (cmd == "drive") { int d = atoi(argv[++i]); auto b = rd(argv[++i]); std::string err; if (!m.loadDrive(d, b.data(), b.size(), err)) printf("err %s\n", err.c_str()); }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "prn") printf("printed: [%s]\n", m.printer.text().c_str());
        else if (cmd == "type") { std::string s = argv[++i]; for (auto& c : s) if (c == '|') c = '\r'; m.typeForTest(s); runN(int(s.size()) * 7 + 60); }
        else if (cmd == "key") { int k = atoi(argv[++i]); m.setKey(k, true); runN(atoi(argv[++i])); m.setKey(k, false); runN(2); }
        else if (cmd == "text") printf("%s", m.screenText().c_str());
        else if (cmd == "regs") printf("PC=%04X\n", m.pcForTest());
        else if (cmd == "state") { auto s = m.saveState(); printf("state %zu, reload %d\n", s.size(), m.loadState(s.data(), s.size())); }
        else if (cmd == "dsk") { auto d = m.diskImage(); FILE* o = fopen(argv[++i], "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); printf("modified %d\n", m.getOption(OPT_DISK_MODIFIED)); }
        else if (cmd == "wav") { int n = atoi(argv[++i]); long nz = 0; for (int f = 0; f < n; f++) { int k = m.runFrame(px, au, 4096); for (int q = 0; q < k; q++) if (abs(au[q]) > 100) nz++; } printf("loud samples %ld\n", nz); }
        else if (cmd == "png") { std::string f = argv[++i]; FILE* o = fopen("/tmp/_m.ppm", "wb"); fprintf(o, "P6 %d %d 255\n", Max80::W, Max80::H); for (int k = 0; k < Max80::W * Max80::H; k++) { fputc((px[k] >> 16) & 255, o); fputc((px[k] >> 8) & 255, o); fputc(px[k] & 255, o); } fclose(o); std::string c = "python3 -c \"from PIL import Image; im=Image.open('/tmp/_m.ppm'); im.resize((im.size[0], im.size[1]*2), Image.NEAREST).save('" + f + "')\""; if (system(c.c_str())) {} }
    }
}
