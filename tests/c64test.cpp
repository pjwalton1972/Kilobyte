// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Desktop harness for the C64: c64test basic kernal chargen file frames out.ppm
#include "../app/src/main/cpp/machines/c64/c64.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) return v; fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[C64::W * C64::H]; static int16_t au[2048];
int main(int argc, char** argv) {
    auto r = rd(argv[1]), k = rd(argv[2]), c = rd(argv[3]);
    r.insert(r.end(), k.begin(), k.end()); r.insert(r.end(), c.begin(), c.end());
    if (getenv("DRIVEROM")) { auto d = rd(getenv("DRIVEROM")); r.insert(r.end(), d.begin(), d.end()); }
    C64 m(r.data(), r.size());
    if (strcmp(argv[4], "-")) {
        auto f = rd(argv[4]); std::string err, p(argv[4]);
        if (!m.load(f.data(), f.size(), p.substr(p.rfind('.') + 1), true, err)) { printf("load error: %s\n", err.c_str()); return 1; }
    }
    int frames = atoi(argv[5]); long samples = 0; double energy = 0; int tape = 0;
    FILE* wav = getenv("WAVOUT") ? fopen(getenv("WAVOUT"), "wb") : nullptr;
    for (int i = 0; i < frames; i++) {
        int n = m.runFrame(px, au, 2048); samples += n;
        if (wav) fwrite(au, 2, n, wav);
        for (int j = 0; j < n; j++) energy += std::abs(au[j]);
        if (m.tapePlaying()) tape++;
    }
    if (wav) fclose(wav);
    FILE* f = fopen(argv[6], "wb"); fprintf(f, "P6 %d %d 255\n", C64::W, C64::H);
    for (int i = 0; i < C64::W * C64::H; i++) { uint8_t b[3] = {uint8_t(px[i] >> 16), uint8_t(px[i] >> 8), uint8_t(px[i])}; fwrite(b, 1, 3, f); }
    fclose(f);
    auto st = m.saveState();
    printf("samples/frame %.1f, audio energy %.0f, tape frames %d, state %zu bytes reload %s\n",
           samples / double(frames), energy / samples, tape, st.size(), m.loadState(st.data(), st.size()) ? "ok" : "FAIL");
}
