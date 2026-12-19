// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Grundy NewBrain test harness: nbtest [run N] [type TEXT] [key K] [shot out.ppm] [regs] [state] [prn]
#include "../app/src/main/cpp/machines/newbrain/newbrain.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

static std::vector<uint8_t> rd(const char* p) { FILE* f = fopen(p, "rb"); std::vector<uint8_t> v; if (!f) return v; fseek(f, 0, SEEK_END); v.resize(ftell(f)); fseek(f, 0, SEEK_SET); if (fread(v.data(), 1, v.size(), f)) {} fclose(f); return v; }
static uint32_t px[NewBrain::W * NewBrain::H]; static int16_t au[4096];

int main(int argc, char** argv) {
    static std::vector<uint8_t> romv = rd(getenv("NBROM") ? getenv("NBROM") : "roms/newbrain.rom");
    static NewBrain m(romv.data(), romv.size());
    auto runN = [&](int n) { for (int f = 0; f < n; f++) m.runFrame(px, au, 4096); };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "tape") {
            auto d = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1);
            if (!m.load(d.data(), d.size(), ext, true, err)) printf("tape error: %s\n", err.c_str());
        }
        else if (cmd == "edges") {
            std::vector<uint32_t> e; FILE* f = fopen(argv[++i], "r"); long long t; int v; char g[8]; long long t0 = -1;
            while (fscanf(f, "%lld %d %7s", &t, &v, g) == 3) { if (t0 < 0) { t0 = t - 20000; } e.push_back(uint32_t(t - t0)); }
            fclose(f); if (e.size() & 1) e.push_back(e.back() + 100); m.tapeEdgesForTest(e);
        }
        else if (cmd == "model") m.setOption(OPT_MODEL, atoi(argv[++i]));
        else if (cmd == "wav") {
            int n = atoi(argv[++i]); long peak = 0, flips = 0; int16_t last = 0;
            for (int f = 0; f < n; f++) { int k = m.runFrame(px, au, 4096); for (int j = 0; j < k; j++) { if (std::abs(au[j]) > peak) peak = std::abs(au[j]); if ((au[j] > 0) != (last > 0)) flips++; last = au[j]; } }
            printf("audio peak %ld, %ld crossings in %d frames\n", peak, flips, n);
        }
        else if (cmd == "out") { int pt = strtol(argv[i+1], 0, 0), v = strtol(argv[i+2], 0, 0); i += 2; m.out(uint16_t(pt), uint8_t(v)); }
        else if (cmd == "fpc") printf("controller PC=%04X\n", m.fdcPcForTest());
        else if (cmd == "disc" || cmd == "discb") {
            int dr = cmd == "discb"; std::string fn = argv[++i];
            FILE* f = fopen(fn.c_str(), "rb"); std::vector<uint8_t> d; int ch; while ((ch = fgetc(f)) != EOF) d.push_back(uint8_t(ch)); fclose(f);
            std::string ext = fn.substr(fn.rfind('.') + 1); for (auto& c : ext) c = char(tolower(c));
            std::string err; if (!m.driveLoad(dr, d.data(), d.size(), ext, err)) printf("disc: %s\n", err.c_str());
        }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "type") { std::string s = argv[++i]; for (auto& c : s) if (c == '|') c = '\r'; m.typeForTest(s); runN(int(s.size()) * 8 + 20); }
        else if (cmd == "key") { int k = atoi(argv[++i]); m.setKey(k, true); runN(5); m.setKey(k, false); runN(5); }
        else if (cmd == "savetape") { auto t = m.tapeImage(); FILE* o = fopen(argv[++i], "wb"); fwrite(t.data(), 1, t.size(), o); fclose(o); printf("tape image %zu bytes\n", t.size()); }
        else if (cmd == "tinfo") printf("%s\n", m.tapeInfo().c_str());
        else if (cmd == "prn") printf("printed: [%s]\n", m.printer.text().c_str());
        else if (cmd == "regs") printf("PC=%04X VFD [%s]\n", m.pcForTest(), m.vfdText().c_str());
        else if (cmd == "shot") {
            FILE* o = fopen(argv[++i], "wb"); fprintf(o, "P6 %d %d 255\n", NewBrain::W, NewBrain::H);
            for (int k = 0; k < NewBrain::W * NewBrain::H; k++) { uint32_t p = px[k]; fputc((p >> 16) & 255, o); fputc((p >> 8) & 255, o); fputc(p & 255, o); }
            fclose(o);
        }
        else if (cmd == "vfd") printf("%s\n", m.vfdRaw().c_str());
        else if (cmd == "copram") { for (int k = 0; k < 64; k++) printf("%X%s", m.copRam(k), (k & 15) == 15 ? "\n" : ""); }
        else if (cmd == "state") { auto st = m.saveState(); printf("state %zu bytes, reload %d\n", st.size(), m.loadState(st.data(), st.size())); }
    }
    return 0;
}
