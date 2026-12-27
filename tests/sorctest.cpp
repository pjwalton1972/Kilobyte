// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Exidy Sorcerer test harness: sorctest [model 1-4] [disc FILE] [disc2 FILE] [auto FILE] [run N]
//   [type TEXT] ('|' = RETURN; waits until it's typed) [text] [save FILE (drive 0)] [shot out.ppm] [state] [break] [regs] [keys TEXT] (pressed) [hold KEY] [printed] [mem ADDR LEN] (hex, to mem.bin) [chord KEY KEY]
#include "../app/src/main/cpp/machines/sorcerer/sorcerer.h"
#include <cstdio>
#include <cstdlib>
#include <string>

static std::vector<uint8_t> rd(const std::string& p) { FILE* f = fopen(p.c_str(), "rb"); std::vector<uint8_t> v; if (!f) return v; int c; while ((c = fgetc(f)) != EOF) v.push_back(uint8_t(c)); fclose(f); return v; }
static uint32_t px[Sorcerer::W * Sorcerer::H]; static int16_t au[4096];

int main(int argc, char** argv) {
    std::vector<uint8_t> roms = rd(getenv("SORCROM") ? getenv("SORCROM") : "../app/src/personal/assets/roms/sorcerer.rom");
    static Sorcerer m(roms.data(), roms.size());
    std::string err;
    auto run = [&](int n) { for (int f = 0; f < n; f++) m.runFrame(px, au, 4096); };
    for (int i = 1; i < argc; i++) {
        std::string c = argv[i], a = i + 1 < argc ? argv[i + 1] : "";
        if (c == "model") { m.setOption(OPT_MODEL, atoi(a.c_str())); i++; }
        else if (c == "disc" || c == "disc2" || c == "auto") { auto d = rd(a); bool k = c == "disc2" ? m.driveLoad(1, d.data(), d.size(), "dsk", err) : m.load(d.data(), d.size(), a.substr(a.find_last_of('.') + 1), c == "auto", err); if (!k) printf("%s\n", err.c_str()); i++; }
        else if (c == "run") { run(atoi(a.c_str())); i++; }
        else if (c == "type") { for (auto& ch : a) if (ch == '|') ch = '\r'; m.typeForTest(a); int n = 0; do run(1); while (m.typing() && ++n < 6000); i++; }
        else if (c == "text") printf("%s", m.textForTest().c_str());
        else if (c == "regs") { printf("PC=%04X\n", m.pcForTest()); }
        else if (c == "break") { m.setKey(Sorcerer::KEY_RESET, true); m.setKey(Sorcerer::KEY_RESET, false); }
        else if (c == "keys") { for (char ch : a) { int k = ch == '|' ? '\r' : ch; (void)k; m.setKey(atoi(a.c_str()), ch != 0); } run(4); m.setKey(atoi(a.c_str()), false); run(4); i++; }
        else if (c == "hold") { m.setKey(atoi(a.c_str()), true); run(60); m.setKey(atoi(a.c_str()), false); run(3); i++; }
        else if (c == "mem") { int at = int(strtol(a.c_str(), nullptr, 16)), n = int(strtol(argv[i + 2], nullptr, 16)); FILE* o = fopen("mem.bin", "wb"); for (int k = 0; k < n; k++) fputc(m.read(uint16_t(at + k)), o); fclose(o); i += 2; }
        else if (c == "chord") { int k = atoi(a.c_str()), k2 = atoi(argv[i + 2]); m.setKey(k, true); run(2); m.setKey(k2, true); run(6); m.setKey(k2, false); m.setKey(k, false); run(4); i += 2; }
        else if (c == "printed") printf("printed: [%s]\n", m.printer.text().c_str());
        else if (c == "savetape") { auto d = m.tapeImage(); FILE* o = fopen(a.c_str(), "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); printf("tape %zu bytes\n", d.size()); i++; }
        else if (c == "state") { auto s = m.saveState(); printf("state %zu bytes, reload %d\n", s.size(), m.loadState(s.data(), s.size())); }
        else if (c == "save") { auto d = m.driveImage(0); FILE* o = fopen(a.c_str(), "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); printf("saved %zu bytes, modified %d\n", d.size(), m.driveModified(0)); i++; }
        else if (c == "save2") { auto d = m.driveImage(1); FILE* o = fopen(a.c_str(), "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); i++; }
        else if (c == "shot") { FILE* o = fopen(a.c_str(), "wb"); fprintf(o, "P6 %d %d 255\n", m.width(), m.height()); for (int k = 0; k < m.width() * m.height(); k++) { fputc((px[k] >> 16) & 255, o); fputc((px[k] >> 8) & 255, o); fputc(px[k] & 255, o); } fclose(o); i++; }
    }
}
