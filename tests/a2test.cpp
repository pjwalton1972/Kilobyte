// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// a2test: script runner for the Apple II.  args: model N | file F | run N | type TEXT | key K N | shot F | joy B N | peek A | status
#include "../app/src/main/cpp/machines/apple2/apple2.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Apple2::W * Apple2::H]; static int16_t au[4096];
static long energy = 0;
int main(int argc, char** argv) {
    std::string R = "roms/";
    std::vector<uint8_t> r;
    for (const char* n : {"apple2.rom", "apple2plus.rom", "apple2e.rom", "apple2e-enh.rom", "apple2-disk2.rom", "apple2-video.rom", "apple2e-video.rom"}) { auto x = rd(R + n); r.insert(r.end(), x.begin(), x.end()); }
    Apple2 m(r.data(), r.size());
    auto runN = [&](int n) { for (int f = 0; f < n; f++) { int s = m.runFrame(px, au, 4096); for (int j = 0; j < s; j++) energy += au[j] < 0 ? -au[j] : au[j]; } };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "model") m.setOption(OPT_MODEL, atoi(argv[++i]));
        else if (cmd == "file" || cmd == "insert") { auto f = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1); for (auto& ch : ext) ch = tolower(ch); if (!m.load(f.data(), f.size(), ext, cmd == "file", err)) printf("load error: %s\n", err.c_str()); }
        else if (cmd == "hd") { if (m.attachHardDiskFile(argv[++i]) != 0) printf("hd attach failed\n"); }
        else if (cmd == "hdout") { int mod = m.getOption(OPT_HD_MODIFIED); printf("hd modified %d flush %d\n", mod, m.flushHardDiskFile(argv[++i])); }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "key") { int kk = strtol(argv[++i], 0, 0); m.setKey(kk, true); runN(atoi(argv[++i])); m.setKey(kk, false); }
        else if (cmd == "joy") { int b = atoi(argv[++i]); m.setJoystick(b); runN(atoi(argv[++i])); m.setJoystick(0); }
        else if (cmd == "type") { std::string t = argv[++i]; for (auto& ch : t) { if (ch == '|') ch = 13; if (ch == '~') ch = 10; } m.typeForTest(t); runN(t.size() * 4 + 10); }
        else if (cmd == "peek") { int a = strtol(argv[++i], 0, 0); for (int q = 0; q < 16; q++) printf("%02X ", m.peek(a + q)); printf("\n"); }
        else if (cmd == "save") { auto img = m.diskImage(); FILE* f = fopen(argv[++i], "wb"); fwrite(img.data(), 1, img.size(), f); fclose(f); printf("saved %zu bytes\n", img.size()); }
        else if (cmd == "shot") {
            FILE* f = fopen(argv[++i], "wb"); fprintf(f, "P6 %d %d 255\n", Apple2::W, Apple2::H);
            for (int q = 0; q < Apple2::W * Apple2::H; q++) { uint8_t b[3] = {uint8_t(px[q] >> 16), uint8_t(px[q] >> 8), uint8_t(px[q])}; fwrite(b, 1, 3, f); }
            fclose(f);
        }
        else if (cmd == "status") { printf("pc=%04X cyc=%llu ht=%d audio=%ld busy=%d\n", m.pcForTest(), (unsigned long long)m.cyclesForTest(), m.halfTrackForTest(), energy, m.getOption(OPT_DRIVE_BUSY)); energy = 0; }
    }
}
