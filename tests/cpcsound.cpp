// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "../app/src/main/cpp/machines/cpc/cpc.h"
#include <cstdio>
#include <chrono>
#include <string>
#include <vector>
#include <cmath>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Cpc::W * Cpc::H]; static int16_t au[2048];
int main() {
    std::string d = "../app/src/main/assets/roms";
    auto r = rd(d + "/cpc464.rom"), a = rd(d + "/cpc6128.rom"), b = rd(d + "/cpc-amsdos.rom");
    r.insert(r.end(), a.begin(), a.end()); r.insert(r.end(), b.begin(), b.end());
    Cpc m(r.data(), r.size(), Cpc::MODEL_6128);
    auto f = rd("sound.dsk"); std::string err; m.load(f.data(), f.size(), "dsk", true, err);
    std::vector<int16_t> all;
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 500; i++) { int n = m.runFrame(px, au, 2048); all.insert(all.end(), au, au + n); }
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    // dominant frequency in the last 2 seconds via zero crossings
    // find the loudest 1-second window, count zero crossings there
    size_t best = 0; double bestE = 0;
    for (size_t s = 0; s + 44100 < all.size(); s += 4410) { double e = 0; for (size_t i = s; i < s + 44100; i += 7) e += std::abs(all[i]); if (e > bestE) { bestE = e; best = s; } }
    int cross = 0; size_t start = best; size_t end = best + 88200 / 2;
    for (size_t i = start + 1; i < end; i++) if (all[i - 1] <= 0 && all[i] > 0) cross++;
    cross *= 2;
    printf("%.2f ms per frame (desktop); tone ~%d Hz (SOUND period 142 -> expect %.0f Hz)\n", ms / 500, cross / 2, 1000000.0 / (16 * 142));
}
