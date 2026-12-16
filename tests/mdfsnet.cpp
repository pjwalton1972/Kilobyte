// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// mdfsnet: the SJ MDFS file server box (station 254) and a BBC Model B with
// DNFS (station 1) on one virtual Econet.
//   mdfsnet ROM DISC [c TEXT | run N | cs | trace | prn]...
#include "../app/src/main/cpp/machines/bbc/bbc.h"
#include "../app/src/main/cpp/machines/mdfs/mdfs.h"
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
    Bbc c(r.data(), r.size());
    for (int i = 3; i < argc; i++) if (std::string(argv[i]) == "master") c.setOption(OPT_MODEL, 128);
    c.setOption(OPT_ECONET, 1);
    static Mdfs m;
    auto rom = rd(argv[1]); m.loadRom(rom.data(), rom.size());
    m.floppy[0].data = rd(argv[2]);
    m.sio.txByte = [](int ch, uint8_t v) { if (ch == 1) { putchar(v); fflush(stdout); } };
    m.parallel = [](uint8_t v) { putchar(v == 13 ? '\n' : v); fflush(stdout); };
    for (int i = 3; i < argc - 1; i++) if (std::string(argv[i]) == "hd" && m.hd.attachFile(argv[i + 1])) { printf("bad hd\n"); return 1; }
    m.powerOn();
    m.attachNet(true);
    const long perFrame = long(Mdfs::HZ / 50);
    auto runN = [&](int n) { for (int f = 0; f < n; f++) { c.runFrame(px, au, 4096); m.runSlice(perFrame); } };
    for (int i = 3; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "c") { std::string t = argv[++i]; for (auto& ch : t) if (ch == '|') ch = 13; c.typeForTest(t); runN(int(t.size()) * 5 + 10); }
        else if (cmd == "cs") screen(c, "C");
        else if (cmd == "hd") i++;
        else if (cmd == "master") {}
        else if (cmd == "hdflush") m.hd.flushFile(argv[++i]);
        else if (cmd == "dump") { FILE* o = fopen(argv[++i], "wb"); fwrite(m.floppy[0].data.data(), 1, m.floppy[0].data.size(), o); fclose(o); }
        else if (cmd == "trace") Econet::net().trace = 1; else if (cmd == "trace2") Econet::net().trace = 2;
        else if (cmd == "io") m.ioHook = [&](bool o, uint8_t p, uint8_t v) { static int n = 0; if ((p == 0x30 || p == 0x31 || p == 0x34 && o) && n++ < 400) printf("%s %02X=%02X pc=%04X\n", o ? "OUT" : "IN ", p, v, m.cpu.PC); };
        else if (cmd == "parallel") m.parallel = [](uint8_t v) { putchar(v == 13 ? '\n' : v); fflush(stdout); };
        else if (cmd == "pc") printf("mdfs pc=%04X bank=%02X busy=%d phase=%d\n", m.cpu.PC, m.bankReg, m.lineBusy(), m.wirePhase);
    }
}
