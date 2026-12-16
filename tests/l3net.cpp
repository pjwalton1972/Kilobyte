// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// l3net: Acorn's Level 3 file server on a BBC Model B with a 6502 Second
// Processor and a Winchester (station 254), and a client BBC (station 1),
// on one virtual Econet.
//   l3net HDF [s TEXT | c TEXT | run N | ss | cs | trace]...
//   (in TEXT, | is RETURN)
#include "../app/src/main/cpp/machines/bbc/bbc.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Bbc::W * Bbc::H]; static int16_t au[4096];
static void screen(Bbc& m, const char* tag) {
    const uint8_t* c6 = m.crtcForTest();
    int st = ((((c6[12] & 0x3F) ^ 0x20) + 0x74) << 8 | c6[13]) & 0xFFFF;
    for (int y = 0; y < 25; y++) { char ln[41]; for (int x = 0; x < 40; x++) { int ad = st + y * 40 + x; if (ad >= 0x8000) ad -= 0x400; int c = m.peek(ad) & 0x7F; ln[x] = c >= 32 && c < 127 ? c : ' '; } ln[40] = 0; std::string t(ln); t.erase(t.find_last_not_of(' ') + 1); if (!t.empty()) printf("%s|%s\n", tag, t.c_str()); }
}
int main(int argc, char** argv) {
    std::string R = "roms/";
    std::vector<uint8_t> r;
    for (const char* n : {"bbc-os12.rom", "bbc-basic2.rom", "bbc-dfs226.rom", "bbc-teletext.rom", "bbcmaster-mos320.rom", "bbcmaster-mos320.cmos", "bbc-adfs130.rom", "bbc-dnfs.rom", "bbcmaster-anfs425.rom", "amcom-enet614b.rom", "amcom-enet623m.rom", "bbc-tube6502.rom"}) { auto x = rd(R + n); r.insert(r.end(), x.begin(), x.end()); }
    static Bbc s(r.data(), r.size()), c(r.data(), r.size());
    s.setOption(OPT_ECONET, 254);
    s.setOption(OPT_SECOND_PROCESSOR, 1);
    if (s.attachHardDiskFile(argv[1])) { printf("bad hd\n"); return 1; }
    c.setOption(OPT_ECONET, 1);
    Mc6854::FLAG_FILL = 120000;          // the two computers take turns a frame (40000 cycles) at a time
    auto runN = [&](int n) { for (int f = 0; f < n; f++) { s.runFrame(px, au, 4096); c.runFrame(px, au, 4096); } };
    auto type = [&](Bbc& m, std::string t) { for (auto& ch : t) if (ch == '|') ch = 13; m.typeForTest(t); runN(int(t.size()) * 5 + 10); };
    for (int i = 2; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "s") type(s, argv[++i]);
        else if (cmd == "c") type(c, argv[++i]);
        else if (cmd == "ss") screen(s, "S");
        else if (cmd == "cs") screen(c, "C");
        else if (cmd == "trace") Econet::net().trace = 1; else if (cmd == "trace2") Econet::net().trace = 2;
        else if (cmd == "hdflush") s.flushHardDiskFile("");
        else if (cmd == "sdump") { FILE* o = fopen(argv[++i], "wb"); for (int a = 0; a < 0x10000; a++) fputc(a < 0x8000 ? s.peek(uint16_t(a)) : 0, o); fclose(o); }
    }
}
