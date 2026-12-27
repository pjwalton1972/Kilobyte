// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Amstrad PCW test harness: pcwtest [model 8512] [disk A.dsk] [diskb B.dsk] [run N] [type TEXT] [key K] [shot out.ppm] [regs] [prn] [pdf out.pdf]
#include "../app/src/main/cpp/machines/pcw/pcw.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <map>

static std::vector<uint8_t> rd(const char* p) { FILE* f = fopen(p, "rb"); std::vector<uint8_t> v; if (!f) return v; fseek(f, 0, SEEK_END); v.resize(ftell(f)); fseek(f, 0, SEEK_SET); fread(v.data(), 1, v.size(), f); fclose(f); return v; }
static uint32_t px[Pcw::W * Pcw::H]; static int16_t au[4096];

int main(int argc, char** argv) {
    static std::vector<uint8_t> prom = rd("roms/pcw-printer.rom");   // the printer controller's program
    static Pcw m(prom.data(), prom.size());
    auto runN = [&](int n) { for (int f = 0; f < n; f++) m.runFrame(px, au, 4096); };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "model") m.setOption(OPT_MODEL, atoi(argv[++i]));
        else if (cmd == "disk" || cmd == "diskb") {
            auto d = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1);
            for (auto& c : ext) c = char(tolower(c));
            if (!m.driveLoad(cmd == "disk" ? 0 : 1, d.data(), d.size(), ext, err)) printf("disk error: %s\n", err.c_str());
            if (cmd == "disk") m.reset();
        }
        else if (cmd == "mark") fprintf(stderr, "== %s\n", argv[++i]);
        else if (cmd == "eject") m.driveEject(0);
        else if (cmd == "chord") { int a = atoi(argv[++i]), b = atoi(argv[++i]); m.setKey(a, true); runN(3); m.setKey(b, true); runN(4); m.setKey(b, false); runN(3); m.setKey(a, false); runN(4); }
        else if (cmd == "swapa") { auto d = rd(argv[++i]); std::string err; if (!m.driveLoad(0, d.data(), d.size(), "dsk", err)) printf("disk error: %s\n", err.c_str()); }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "type") { std::string s = argv[++i]; for (auto& c : s) if (c == '|') c = '\r'; m.typeForTest(s); runN(int(s.size()) * 6 + 20); }
        else if (cmd == "hold") { int k = atoi(argv[++i]); m.setKey(k, true); runN(atoi(argv[++i])); m.setKey(k, false); runN(4); }
        else if (cmd == "key") { int k = atoi(argv[++i]); m.setKey(k, true); runN(4); m.setKey(k, false); runN(4); }
        else if (cmd == "saveb") { auto d = m.driveImage(1); FILE* o = fopen(argv[++i], "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); }
        else if (cmd == "save") { auto d = m.driveImage(0); FILE* o = fopen(argv[++i], "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); }
        else if (cmd == "dump") { int a = strtol(argv[++i], 0, 16), n = strtol(argv[++i], 0, 16); FILE* o = fopen("/tmp/osbt/dump.bin", "wb"); for (int k = 0; k < n; k++) fputc(m.read(uint16_t(a + k)), o); fclose(o); }
        else if (cmd == "hist") { int n = atoi(argv[++i]); std::map<int,int> h; for (int f = 0; f < n; f++) { m.runFrame(px, au, 4096); h[m.pcForTest() & 0xFFF0]++; } for (auto& e : h) printf("%04X %d\n", e.first, e.second); }
        else if (cmd == "regs") printf("PC=%04X\n", m.pcForTest());
        else if (cmd == "pdf") { auto d = m.printer.pdf(); FILE* f = fopen(argv[++i], "wb"); fwrite(d.data(), 1, d.size(), f); fclose(f); }
        else if (cmd == "prn") printf("printed: [%s]\n", m.printer.text().c_str());
        else if (cmd == "shot") {
            FILE* o = fopen(argv[++i], "wb"); fprintf(o, "P6 %d %d 255\n", Pcw::W, Pcw::H);
            for (int k = 0; k < Pcw::W * Pcw::H; k++) { uint32_t p = px[k]; fputc((p >> 16) & 255, o); fputc((p >> 8) & 255, o); fputc(p & 255, o); }
            fclose(o);
        }
        else if (cmd == "state") {
            auto st = m.saveState(); printf("state %zu bytes, reload %d\n", st.size(), m.loadState(st.data(), st.size()));
        }
    }
    return 0;
}
