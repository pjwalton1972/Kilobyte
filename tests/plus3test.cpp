// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Spectrum +3 test harness: plus3test [disk A.dsk] [diskb B.dsk] [run N] [type TEXT] [key K] [chord K K..] [hold K FRAMES] [shot out.ppm] [prn] [state] [save|saveb FILE]
// disk starts it, by way of the menu's Loader; | is ENTER, ^c control with c. Run it where the ROMs are.
#include "../app/src/main/cpp/machines/spectrum/spectrum.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

static std::vector<uint8_t> rd(const std::string& p) { FILE* f = fopen(p.c_str(), "rb"); std::vector<uint8_t> v; if (!f) { fprintf(stderr, "no %s\n", p.c_str()); return v; } fseek(f, 0, SEEK_END); v.resize(ftell(f)); fseek(f, 0, SEEK_SET); fread(v.data(), 1, v.size(), f); fclose(f); return v; }
static void wr(const char* p, const std::vector<uint8_t>& d) { FILE* o = fopen(p, "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); }
static uint32_t px[320 * 240]; static int16_t au[4096];
static const char PLAIN[] = "\1zxcvasdfgqwert1234509876poiuy\rlkjh \1mnb";
static const char SYMS[] = "\1:`?/~|\\{}\1\1\1<>!@#$%_)('&\";\1][\1=+-^\1\1.,*";

int main(int argc, char** argv) {
    std::vector<uint8_t> rom;
    for (const char* n : {"spectrum48.rom", "spectrum128-0.rom", "spectrum128-1.rom", "spectrum-plus3.rom", "spectrum-plus2.rom", "spectrum-pentagon.rom", "spectrum-trdos.rom", "spectrum-if1.rom"}) {
        auto r = rd(std::string("roms/") + n); rom.insert(rom.end(), r.begin(), r.end());
    }
    static Spectrum m(rom.data(), rom.size(), Spectrum::MODEL_PLUS3);
    auto runN = [&](int n) { for (int f = 0; f < n; f++) m.runFrame(px, au, 4096); };
    auto keys = [&](std::vector<int> k, int n) { for (int c : k) m.setKey(c, true); runN(n); for (int c : k) m.setKey(c, false); runN(3); };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "disk" || cmd == "diskb") {
            auto d = rd(argv[++i]); std::string err;
            if (!(cmd == "disk" ? m.load(d.data(), d.size(), "dsk", true, err) : m.driveLoad(1, d.data(), d.size(), "dsk", err))) printf("disk error: %s\n", err.c_str());
        }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "type") {
            for (const char* p = argv[++i]; *p; p++) {
                char c = *p == '|' ? '\r' : *p;
                if (c == '^' && p[1]) { const char* k = strchr(PLAIN, *++p); keys({0, 36, int(k - PLAIN)}, 4); continue; }
                const char* k = strchr(PLAIN, c);
                if (k) { keys({int(k - PLAIN)}, 4); continue; }
                if (c >= 'A' && c <= 'Z') { keys({0, int(strchr(PLAIN, c + 32) - PLAIN)}, 4); continue; }
                if ((k = strchr(SYMS, c))) keys({36, int(k - SYMS)}, 4);
            }
        }
        else if (cmd == "key") keys({atoi(argv[++i])}, 4);
        else if (cmd == "chord") { int a = atoi(argv[++i]), b = atoi(argv[++i]); keys({a, b}, 4); }
        else if (cmd == "hold") { int k = atoi(argv[++i]); keys({k}, atoi(argv[++i])); }
        else if (cmd == "save") wr(argv[++i], m.driveImage(0));
        else if (cmd == "saveb") wr(argv[++i], m.driveImage(1));
        else if (cmd == "regs") printf("PC=%04X\n", m.cpuForTest().PC);
        else if (cmd == "prn") printf("printed: [%s]\n", m.printer.text().c_str());
        else if (cmd == "state") { auto st = m.saveState(); printf("state %zu bytes, reload %d\n", st.size(), m.loadState(st.data(), st.size())); }
        else if (cmd == "shot") {
            FILE* o = fopen(argv[++i], "wb"); fprintf(o, "P6 320 240 255\n");
            for (uint32_t p : px) { fputc((p >> 16) & 255, o); fputc((p >> 8) & 255, o); fputc(p & 255, o); }
            fclose(o);
        }
    }
    return 0;
}
