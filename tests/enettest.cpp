// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// enettest: an Amcom E-Net server BBC (WFS 6.34B, Winchester, station 254) and a
// client BBC (E-Net 6.14B, station 1) on one virtual Econet.
//   enettest HD [s TEXT | c TEXT | run N | ss | cs | trace]...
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
    for (const char* n : {"bbc-os12.rom", "bbc-basic2.rom", "bbc-dfs226.rom", "bbc-teletext.rom", "bbcmaster-mos320.rom", "bbcmaster-mos320.cmos", "bbc-adfs130.rom", "bbc-dnfs.rom", "bbcmaster-anfs425.rom", "amcom-enet614b.rom", "amcom-enet623m.rom", "bbc-tube6502.rom", "bbcbplus-mos200.rom", "bbcmc-mos510.rom"}) { if (strstr(n, "tube") || strstr(n, "bplus") || strstr(n, "bbcmc")) { FILE* t = fopen((R + n).c_str(), "rb"); if (!t) continue; fclose(t); } auto x = rd(R + n); r.insert(r.end(), x.begin(), x.end()); }
    Bbc s(r.data(), r.size()), c(r.data(), r.size()), d(r.data(), r.size());
    auto wfs = rd(R + "amcom-wfs634b.rom"); std::string err;
    s.setOption(OPT_ECONET, 254); s.attachHardDiskFile(argv[1]); s.load(wfs.data(), wfs.size(), "rom", true, err);
    c.setOption(OPT_ECONET_ROM, 1); c.setOption(OPT_ECONET, 1);
    d.setOption(OPT_ECONET_ROM, 1); d.setOption(OPT_ECONET, 2);       // a second station, with a printer
    d.printer = [](uint8_t v) { if (v == 13) printf("\n"); else if (v >= 32) printf("[D]%c", v); fflush(stdout); };
    s.printer = [](uint8_t v) { if (v == 13) printf("\n"); else if (v >= 32) printf("%c", v); fflush(stdout); };   // the server's printer
    static uint32_t spx[Bbc::W * Bbc::H], dpx[Bbc::W * Bbc::H];
    auto runN = [&](int n) { for (int f = 0; f < n; f++) { s.runFrame(spx, au, 4096); c.runFrame(px, au, 4096); d.runFrame(dpx, au, 4096); } };
    for (int i = 2; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "auto") s.typeLater("*WFS\r*NETON\r*REPORT\r", 100);
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "s" || cmd == "c" || cmd == "d") { std::string t = argv[++i]; for (auto& ch : t) if (ch == '|') ch = 13; (cmd == "s" ? s : cmd == "c" ? c : d).typeForTest(t); runN(int(t.size()) * 5 + 10); }
        else if (cmd == "ds") screen(d, "D");
        else if (cmd == "ss") screen(s, "S");
        else if (cmd == "cs") screen(c, "C");
        else if (cmd == "pc") { for (int k = 0; k < 8; k++) { runN(1); printf("client pc=%04X server pc=%04X\n", c.pcForTest(), s.pcForTest()); } }
        else if (cmd == "spng" || cmd == "cpng") { uint32_t* p = cmd == "spng" ? spx : px; FILE* o = fopen("/tmp/_e.ppm", "wb"); fprintf(o, "P6 %d %d 255\n", Bbc::W, Bbc::H); for (int q = 0; q < Bbc::W * Bbc::H; q++) { fputc((p[q] >> 16) & 255, o); fputc((p[q] >> 8) & 255, o); fputc(p[q] & 255, o); } fclose(o); std::string cc = std::string("python3 -c \"from PIL import Image; Image.open('/tmp/_e.ppm').resize((768,544)).save('") + argv[++i] + "')\""; if (system(cc.c_str())) {} }
        else if (cmd == "trace") Econet::net().trace = true;
        else if (cmd == "flush") s.flushHardDiskFile("");
    }
}
