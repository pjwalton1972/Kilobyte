// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// p3test: Spectrum harness. model N | file F | run N | key K N | png F | regs | peek A
#include "../app/src/main/cpp/machines/spectrum/spectrum.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Spectrum::W * Spectrum::H]; static int16_t au[4096];
int main(int argc, char** argv) {
    std::vector<uint8_t> r;
    for (auto n : {"spectrum48.rom", "spectrum128-0.rom", "spectrum128-1.rom", "spectrum-plus3.rom"}) { auto t = rd(std::string("roms/") + n); r.insert(r.end(), t.begin(), t.end()); }
    static Spectrum m(r.data(), r.size(), Spectrum::MODEL_128K);
    auto runN = [&](int n) { for (int i = 0; i < n; i++) m.runFrame(px, au, 4096); };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "model") m.setOption(OPT_MODEL, atoi(argv[++i]));
        else if (cmd == "file") { auto d = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1); if (!m.load(d.data(), d.size(), ext, true, err)) printf("load error: %s\n", err.c_str()); }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "prn") printf("printed: [%s]\n", m.printer.text().c_str());
        else if (cmd == "ckey") { int k = atoi(argv[++i]); m.setKey(0, true); m.setKey(k, true); runN(4); m.setKey(k, false); m.setKey(0, false); runN(4); }
        else if (cmd == "key") { int k = atoi(argv[++i]); m.setKey(k, true); runN(atoi(argv[++i])); m.setKey(k, false); runN(3); }
        else if (cmd == "type") {
            static const char* rows[8] = {"#ZXCV", "ASDFG", "QWERT", "12345", "09876", "POIUY", "\rLKJH", " $MNB"};
            for (char ch : std::string(argv[++i])) {
                if (ch == '|') ch = '\r';
                bool sym = ch == '"';
                if (sym) ch = 'P';
                int k = -1;
                for (int r = 0; r < 8 && k < 0; r++) for (int b = 0; b < 5; b++) if (rows[r][b] == ch) { k = r * 5 + b; break; }
                if (k < 0) continue;
                if (sym) m.setKey(36, true);
                m.setKey(k, true); runN(3); m.setKey(k, false); if (sym) m.setKey(36, false); runN(3);
            }
        }
        else if (cmd == "dsk") { auto d = m.diskImage(); FILE* o = fopen(argv[++i], "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); printf("modified %d\n", m.getOption(OPT_DISK_MODIFIED)); }
        else if (cmd == "state") { auto s = m.saveState(); printf("state %zu bytes, reload %d\n", s.size(), m.loadState(s.data(), s.size())); }
        else if (cmd == "regs") { printf("model %d PC=%04X tape %d playing %d\n", m.getOption(OPT_MODEL), m.cpuForTest().PC, m.tapeLoaded(), m.tapePlaying()); }
        else if (cmd == "png") { std::string f = argv[++i]; FILE* o = fopen("/tmp/_s.ppm", "wb"); fprintf(o, "P6 %d %d 255\n", Spectrum::W, Spectrum::H); for (int k = 0; k < Spectrum::W * Spectrum::H; k++) { fputc((px[k] >> 16) & 255, o); fputc((px[k] >> 8) & 255, o); fputc(px[k] & 255, o); } fclose(o); std::string c = "python3 -c \"from PIL import Image; im=Image.open('/tmp/_s.ppm'); im.resize((im.size[0]*2, im.size[1]*2), Image.NEAREST).save('" + f + "')\""; if (system(c.c_str())) {} }
    }
}
