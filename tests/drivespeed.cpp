// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "../app/src/main/cpp/machines/c64/c64.h"
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[C64::W * C64::H]; static int16_t au[2048];
int main() {
    std::string R = "roms/";
    auto r = rd(R + "c64-basic.rom"), k = rd(R + "c64-kernal.rom"), c = rd(R + "c64-chargen.rom"), d = rd("drive_read18.rom");
    for (auto* x : {&k, &c, &d}) r.insert(r.end(), x->begin(), x->end());
    C64 m(r.data(), r.size());
    std::string err; auto disk = rd("test.nib"); m.load(disk.data(), disk.size(), "nib", false, err);
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 500; i++) m.runFrame(px, au, 2048);
    printf("%.2f ms per frame with the 1541 running, motor on (desktop)\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 500);
}
