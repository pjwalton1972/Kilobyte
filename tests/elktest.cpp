// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// elktest: file F | run N | type TEXT | key K N | shot F | status | peek A | wav F N
#include "../app/src/main/cpp/machines/electron/electron.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Electron::W * Electron::H]; static int16_t au[4096];
int main(int argc, char** argv) {
    auto r = rd("roms/electron-os100.rom"); auto b = rd("roms/bbc-basic2.rom"); r.insert(r.end(), b.begin(), b.end()); { auto x = rd("roms/electron-adfs.rom"); r.insert(r.end(), x.begin(), x.end()); if (!getenv("NODFS")) { auto y = rd("roms/electron-dfs.rom"); r.insert(r.end(), y.begin(), y.end()); auto z = rd("roms/electron-plus1.rom"); r.insert(r.end(), z.begin(), z.end()); } } // plus3, plus1
    Electron m(r.data(), r.size());
    auto runN = [&](int n) { for (int f = 0; f < n; f++) m.runFrame(px, au, 4096); };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "file") { auto f = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1); for (auto& ch : ext) ch = tolower(ch); if (!m.load(f.data(), f.size(), ext, true, err)) printf("load error: %s\n", err.c_str()); }
        else if (cmd == "tapeout") { auto t = m.tapeImage(); printf("tape %zu modified %d\n", t.size(), m.getOption(OPT_TAPE_MODIFIED)); FILE* f = fopen(argv[++i], "wb"); fwrite(t.data(), 1, t.size(), f); fclose(f); }
        else if (cmd == "fast") m.setOption(OPT_FAST_LOAD, atoi(argv[++i]));
        else if (cmd == "diskout") { auto t = m.diskImage(); printf("disk %zu modified %d\n", t.size(), m.getOption(OPT_DISK_MODIFIED)); FILE* f = fopen(argv[++i], "wb"); fwrite(t.data(), 1, t.size(), f); fclose(f); }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "key") { int kk = atoi(argv[++i]); m.setKey(kk, true); runN(atoi(argv[++i])); m.setKey(kk, false); }
        else if (cmd == "type") { std::string t = argv[++i]; for (auto& ch : t) if (ch == '|') ch = '\r'; m.typeForTest(t); runN(t.size() * 6 + 10); }
        else if (cmd == "peek") { int a = strtol(argv[++i], 0, 0); for (int q = 0; q < 16; q++) printf("%02X ", m.peek(a + q)); printf("\n"); }
        else if (cmd == "shot") { FILE* f = fopen(argv[++i], "wb"); fprintf(f, "P6 %d %d 255\n", Electron::W, Electron::H);
            for (int q = 0; q < Electron::W * Electron::H; q++) { uint8_t c[3] = {uint8_t(px[q] >> 16), uint8_t(px[q] >> 8), uint8_t(px[q])}; fwrite(c, 1, 3, f); } fclose(f); }
        else if (cmd == "wav") { FILE* f = fopen(argv[++i], "wb"); int n = atoi(argv[++i]); for (int fr = 0; fr < n; fr++) { int k = m.runFrame(px, au, 4096); fwrite(au, 2, k, f); } fclose(f); }
        else if (cmd == "status") printf("pc=%04X snd=%d tape=%zu/%zu\n", m.pcForTest(), m.soundForTest(), m.tapeForTest()/1000, m.tapeLenForTest());
    }
}
