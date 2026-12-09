// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Checks UI-mode detection: 128K menu = on; game loaded on 128K = off; 48K = off;
// and that cursor-down + ENTER on the menu selects "128 BASIC".
#include "../app/src/main/cpp/machines/spectrum/spectrum.h"
#include <cstdio>
#include <vector>
#include <string>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[320*240]; static int16_t au[2048];
static void frames(Spectrum& m, int n) { for (int i = 0; i < n; i++) m.runFrame(px, au, 2048); }
static void dump(const char* name) { FILE* f = fopen(name, "wb"); fprintf(f, "P6 320 240 255\n"); for (int i = 0; i < 320*240; i++) { uint8_t c[3] = {uint8_t(px[i]>>16), uint8_t(px[i]>>8), uint8_t(px[i])}; fwrite(c,1,3,f); } fclose(f); }
int main() {
    std::string d = "roms/";
    auto r = rd(d + "spectrum48.rom"); auto a = rd(d + "spectrum128-0.rom"); auto b = rd(d + "spectrum128-1.rom");
    r.insert(r.end(), a.begin(), a.end()); r.insert(r.end(), b.begin(), b.end());
    Spectrum m(r.data(), r.size(), Spectrum::MODEL_128K);
    frames(m, 100); printf("128K menu: ui=%d (expect 1)\n", m.getOption(OPT_UI_MODE));
    // cursor down (CAPS+6) then ENTER -> 128 BASIC
    m.setKey(0, true); m.setKey(24, true); frames(m, 3); m.setKey(24, false); m.setKey(0, false); frames(m, 10);
    m.setKey(30, true); frames(m, 3); m.setKey(30, false); frames(m, 40);
    dump("ui_basic.ppm");
    printf("128 BASIC editor: ui=%d (expect 1)\n", m.getOption(OPT_UI_MODE));
    auto t = rd(getenv("TAP") ? getenv("TAP") : "test.tap"); std::string err; m.load(t.data(), t.size(), "tap", true, err);
    frames(m, 320); printf("after loading program on 128K: ui=%d\n", m.getOption(OPT_UI_MODE));
    m.setOption(OPT_MODEL, 48); frames(m, 100); printf("48K: ui=%d (expect 0)\n", m.getOption(OPT_UI_MODE));
}
