// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Acorn System test harness: acornsystest [model 3|5] [disc FILE] [disc2 FILE] [auto FILE] [run N]
//   [type TEXT] ('|' = RETURN; waits until it's typed) [text] [save FILE (drive 0)] [shot out.ppm] [state] [break] [regs] [keys TEXT] (pressed) [hold KEY] [printed]
#include "../app/src/main/cpp/machines/acornsys/acornsys.h"
#include <cstdio>
#include <cstdlib>

static std::vector<uint8_t> rd(const std::string& p) { FILE* f = fopen(p.c_str(), "rb"); std::vector<uint8_t> v; if (!f) return v; int c; while ((c = fgetc(f)) != EOF) v.push_back(uint8_t(c)); fclose(f); return v; }
static uint32_t px[AcornSystem::W3 * AcornSystem::H]; static int16_t au[4096];

int main(int argc, char** argv) {
    std::string dir = getenv("ROMS") ? getenv("ROMS") : "../app/src/main/assets/roms/";
    std::vector<uint8_t> roms;
    for (const char* n : {"acornsys-dos3.rom", "acornsys-dos5.rom", "acornsys-char80.rom", "acornsys-basic.rom", "acornsys-float.rom", "bbc-teletext.rom"}) {
        auto v = rd(dir + n); if (v.empty()) printf("no %s\n", n); roms.insert(roms.end(), v.begin(), v.end());
    }
    static AcornSystem m(roms.data(), roms.size());
    std::string err;
    auto run = [&](int n) { for (int f = 0; f < n; f++) m.runFrame(px, au, 4096); };
    for (int i = 1; i < argc; i++) {
        std::string c = argv[i], a = i + 1 < argc ? argv[i + 1] : "";
        if (c == "model") { m.setOption(OPT_MODEL, atoi(a.c_str())); i++; }
        else if (c == "disc" || c == "disc2" || c == "auto") { auto d = rd(a); bool k = c == "disc2" ? m.driveLoad(1, d.data(), d.size(), "ssd", err) : m.load(d.data(), d.size(), "ssd", c == "auto", err); if (!k) printf("%s\n", err.c_str()); i++; }
        else if (c == "run") { run(atoi(a.c_str())); i++; }
        else if (c == "type") { for (auto& ch : a) if (ch == '|') ch = '\r'; m.typeForTest(a); int n = 0; do run(1); while (m.typing() && ++n < 6000); i++; }
        else if (c == "text") printf("%s", m.textForTest().c_str());
        else if (c == "regs") { printf("PC=%04X CRTC", m.pcForTest()); for (int k = 0; k < 16; k++) printf(" %02X", m.crtcForTest()[k]); printf("\n"); }
        else if (c == "break") { m.setKey(AcornSystem::KEY_BREAK, true); m.setKey(AcornSystem::KEY_BREAK, false); }
        else if (c == "keys") { for (char ch : a) { int k = ch == '|' ? '\r' : ch; m.setKey(k, true); run(4); m.setKey(k, false); run(4); } i++; }
        else if (c == "hold") { m.setKey(atoi(a.c_str()), true); run(60); m.setKey(atoi(a.c_str()), false); run(3); i++; }
        else if (c == "printed") printf("printed: [%s]\n", m.printer.text().c_str());
        else if (c == "state") { auto s = m.saveState(); printf("state %zu bytes, reload %d\n", s.size(), m.loadState(s.data(), s.size())); }
        else if (c == "save") { auto d = m.driveImage(0); FILE* o = fopen(a.c_str(), "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); printf("saved %zu bytes, modified %d\n", d.size(), m.driveModified(0)); i++; }
        else if (c == "shot") { FILE* o = fopen(a.c_str(), "wb"); fprintf(o, "P6 %d %d 255\n", m.width(), m.height()); for (int k = 0; k < m.width() * m.height(); k++) { fputc((px[k] >> 16) & 255, o); fputc((px[k] >> 8) & 255, o); fputc(px[k] & 255, o); } fclose(o); i++; }
    }
}
