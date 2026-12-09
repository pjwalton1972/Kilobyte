// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Desktop harness: boots the 48K ROM, loads a file, dumps screenshots (PPM).
#include "../app/src/main/cpp/machines/spectrum/spectrum.h"
#include <cstdio>
#include <vector>
#include <string>
#include <cstring>
static std::vector<uint8_t> readFile(const char* p) {
    std::vector<uint8_t> v; FILE* f = fopen(p, "rb"); if (!f) return v;
    fseek(f, 0, SEEK_END); v.resize(ftell(f)); fseek(f, 0, SEEK_SET);
    fread(v.data(), 1, v.size(), f); fclose(f); return v;
}
static void dump(const uint32_t* px, const char* name) {
    FILE* f = fopen(name, "wb"); fprintf(f, "P6 320 240 255\n");
    for (int i = 0; i < 320 * 240; i++) { uint8_t c[3] = {uint8_t(px[i] >> 16), uint8_t(px[i] >> 8), uint8_t(px[i])}; fwrite(c, 1, 3, f); }
    fclose(f);
}
int main(int argc, char** argv) {
    // usage: spectest romdir file fastload frames out.ppm [model]
    std::string dir = argv[1];
    auto rom = readFile((dir + "/spectrum48.rom").c_str());
    auto r0 = readFile((dir + "/spectrum128-0.rom").c_str());
    auto r1 = readFile((dir + "/spectrum128-1.rom").c_str());
    rom.insert(rom.end(), r0.begin(), r0.end());
    rom.insert(rom.end(), r1.begin(), r1.end());
    int model = argc > 6 ? atoi(argv[6]) : 48;
    Spectrum m(rom.data(), rom.size(), model == 128 ? Spectrum::MODEL_128K : Spectrum::MODEL_48K);
    m.setOption(OPT_FAST_LOAD, atoi(argv[3]));
    static uint32_t px[320 * 240]; static int16_t au[2048];
    long samples = 0; int maxAbs = 0;
    for (int i = 0; i < 120; i++) samples += m.runFrame(px, au, 2048);
    dump(px, "boot.ppm");
    if (strcmp(argv[2], "-") != 0) {
        auto f = readFile(argv[2]); std::string err;
        std::string path(argv[2]); std::string ext = path.substr(path.rfind('.') + 1);
        if (!m.load(f.data(), f.size(), ext, true, err)) { printf("load error: %s\n", err.c_str()); return 1; }
    }
    int frames = atoi(argv[4]); int playingFrames = 0;
    FILE* wav = getenv("WAVOUT") ? fopen(getenv("WAVOUT"), "wb") : nullptr;   // raw 16-bit mono
    long lateEnergy = 0;   // audio energy in the last 100 frames (after loading)
    for (int i = 0; i < frames; i++) {
        int n = m.runFrame(px, au, 2048); samples += n;
        for (int k = 0; k < n; k++) { maxAbs = std::max(maxAbs, abs(au[k])); if (i >= frames - 100) lateEnergy += abs(au[k]); }
        if (m.tapePlaying()) playingFrames++;
        if (wav) fwrite(au, 2, n, wav);
    }
    if (wav) fclose(wav);
    dump(px, argv[5]);
    printf("model %d, samples/frame avg %.1f, tape-playing frames %d, max audio %d, late audio energy %ld\n",
           m.getOption(OPT_MODEL), samples / double(120 + frames), playingFrames, maxAbs, lateEnergy);
    // save/load state round trip
    auto st = m.saveState(); printf("state %zu bytes, reload %s\n", st.size(), m.loadState(st.data(), st.size()) ? "ok" : "FAIL");
}
