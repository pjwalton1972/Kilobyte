// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// ataritest: file F | run N | type TEXT | key K N | shot F | status | peek A | joy B N
#include "../app/src/main/cpp/machines/atari/atari.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Atari::W * Atari::H]; static int16_t au[4096];
int main(int argc, char** argv) {
    auto r = rd("roms/atarixl.rom"); auto b = rd("roms/ataribas.rom"); r.insert(r.end(), b.begin(), b.end());
    Atari m(r.data(), r.size());
    long samples = 0; long peak = 0;
    auto runN = [&](int n) { for (int f = 0; f < n; f++) { int k = m.runFrame(px, au, 4096); samples += k; for (int i=0;i<k;i++) peak = std::max<long>(peak, labs(au[i])); } };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "file") { auto f = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1); for (auto& ch : ext) ch = tolower(ch); if (!m.load(f.data(), f.size(), ext, true, err)) printf("load error: %s\n", err.c_str()); }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "tapeout") { auto t = m.tapeImage(); printf("tape %zu modified %d\n", t.size(), m.getOption(OPT_TAPE_MODIFIED)); FILE* f = fopen(argv[++i], "wb"); fwrite(t.data(), 1, t.size(), f); fclose(f); }
        else if (cmd == "serial") { m.serial.enabled = true; }
        else if (cmd == "rx") { for (char ch : std::string(argv[++i])) m.serial.toMachine.push_back(ch == '~' ? '\r' : ch); }
        else if (cmd == "tx") { printf("tx:"); for (auto b : m.serial.toHost) printf(" %02X", b); printf("\n"); m.serial.toHost.clear(); }
        else if (cmd == "key") { int kk = atoi(argv[++i]); m.setKey(kk, true); runN(atoi(argv[++i])); m.setKey(kk, false); }
        else if (cmd == "joy") { int kk = atoi(argv[++i]); m.setJoystick(kk); runN(atoi(argv[++i])); m.setJoystick(0); }
        else if (cmd == "type") { std::string t = argv[++i]; for (auto& ch : t) if (ch == '|') ch = '\n'; m.typeForTest(t); runN(t.size() * 6 + 10); }
        else if (cmd == "peek") { int a = strtol(argv[++i], 0, 0); for (int q = 0; q < 16; q++) printf("%02X ", m.peek(a + q)); printf("\n"); }
        else if (cmd == "shot") { FILE* f = fopen(argv[++i], "wb"); fprintf(f, "P6 %d %d 255\n", Atari::W, Atari::H);
            for (int q = 0; q < Atari::W * Atari::H; q++) { uint8_t c[3] = {uint8_t(px[q] >> 16), uint8_t(px[q] >> 8), uint8_t(px[q])}; fwrite(c, 1, 3, f); } fclose(f); }
        else if (cmd == "wav") { FILE* f = fopen(argv[++i], "wb"); int n = atoi(argv[++i]); for (int fr = 0; fr < n; fr++) { int k = m.runFrame(px, au, 4096); fwrite(au, 2, k, f); } fclose(f); }
        else if (cmd == "reset") m.reset();
        else if (cmd == "status") printf("pc=%04X samples=%ld peak=%ld\n", m.pcForTest(), samples, peak);
    }
}
