// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// auncl: a BBC Model B (station 1) reaching an Econet server over AUN, in
// real time, as BeebEm or Kilobyte would.
//   auncl SERVER_STATION HOST PORT [c TEXT | run N | cs]...   (| is RETURN)
#include "../app/src/main/cpp/machines/bbc/bbc.h"
#include "../app/src/main/cpp/core/econetaun.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) return v; fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Bbc::W * Bbc::H]; static int16_t au[4096];
static void screen(Bbc& m) {
    const uint8_t* c6 = m.crtcForTest();
    int st = ((((c6[12] & 0x3F) ^ 0x20) + 0x74) << 8 | c6[13]) & 0xFFFF;
    for (int y = 0; y < 25; y++) { char ln[41]; for (int x = 0; x < 40; x++) { int ad = st + y * 40 + x; if (ad >= 0x8000) ad -= 0x400; int c = m.peek(ad) & 0x7F; ln[x] = c >= 32 && c < 127 ? c : ' '; } ln[40] = 0; std::string t(ln); t.erase(t.find_last_not_of(' ') + 1); if (!t.empty()) printf("C|%s\n", t.c_str()); }
}
int main(int argc, char** argv) {
    std::vector<size_t> sizes = {16384, 16384, 16384, 46080, 131072, 64, 16384, 16384, 16384, 16384, 16384, 2048};
    const char* names[] = {"bbc-os12.rom", "bbc-basic2.rom", "bbc-dfs226.rom", "bbc-teletext.rom", "bbcmaster-mos320.rom", "bbcmaster-mos320.cmos", "bbc-adfs130.rom", "bbc-dnfs.rom", "bbcmaster-anfs425.rom", "amcom-enet614b.rom", "amcom-enet623m.rom", "bbc-tube6502.rom"};
    std::vector<uint8_t> r;
    for (int i = 0; i < 12; i++) { auto x = rd(std::string("roms/") + names[i]); x.resize(sizes[i]); r.insert(r.end(), x.begin(), x.end()); }
    static Bbc c(r.data(), r.size());
    c.setOption(OPT_ECONET, 1);
    static EconetAun link;
    if (getenv("ENET")) link.setRaw(true);
    std::vector<EconetAun::Host> rem = {{uint8_t(atoi(argv[1])), argv[2], uint16_t(atoi(argv[3]))}};
    if (getenv("ALSO")) for (int st : {252, 254}) rem.push_back({uint8_t(st), argv[2], uint16_t(10000 + st)});   // other servers on the same host
    if (!link.start(32770, 1, 0, rem)) { printf("no port\n"); return 1; }
    auto next = std::chrono::steady_clock::now();
    auto runN = [&](int n) { for (int f = 0; f < n; f++) { c.runFrame(px, au, 4096); next += std::chrono::milliseconds(20); std::this_thread::sleep_until(next); } };
    for (int i = 4; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "c") { std::string t = argv[++i]; for (auto& ch : t) if (ch == '|') ch = 13; c.typeForTest(t); runN(int(t.size()) * 5 + 10); }
        else if (cmd == "cs") screen(c);
        else if (cmd == "trace") Econet::net().trace = 2;
        else if (cmd == "rom") c.setOption(OPT_ECONET_ROM, atoi(argv[++i]));   // 1 = Amcom E-Net
    }
}
