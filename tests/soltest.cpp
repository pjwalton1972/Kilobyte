// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sol-20 tests. Usage (from tests/): soltest [-dpmon] [file.svt|.hex|.ent] [frames] [type TEXT frames]... [disc out.nsi] [png out.ppm]
#include "../app/src/main/cpp/machines/s100/sol20.h"
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

static std::vector<uint8_t> readFile(const char* p) {
    std::vector<uint8_t> v; FILE* f = fopen(p, "rb"); if (!f) return v;
    uint8_t b[65536]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) v.insert(v.end(), b, b + n); fclose(f); return v;
}
int main(int argc, char** argv) {
    auto rom = readFile("roms/sol20.rom");
    if (rom.size() < Sol20::ROM_LEN) { printf("no roms/sol20.rom\n"); return 1; }
    auto m = std::make_unique<Sol20>(rom.data(), rom.size());
    std::vector<uint32_t> pix(Sol20::W * Sol20::H);
    static int16_t aud[4096];
    auto run = [&](int n) { for (int i = 0; i < n; i++) m->runFrame(pix.data(), aud, 4096); };
    int i = 1;
    if (i < argc && !strcmp(argv[i], "-dpmon")) { m->setOption(OPT_MODEL, Sol20::DPMON); i++; }
    for (; i < argc; i++) {
        std::string a = argv[i];
        if (a == "disc" && i + 1 < argc) { auto t = m->driveImage(0); FILE* f = fopen(argv[++i], "wb"); fwrite(t.data(), 1, t.size(), f); fclose(f); printf("disc: %zu bytes\n", t.size()); }
        else if (a == "type" && i + 2 < argc) { m->typeForTest(argv[i + 1]); run(atoi(argv[i + 2])); i += 2; }
        else if (a == "svt" && i + 1 < argc) { auto t = m->tapeImage(); FILE* f = fopen(argv[++i], "wb"); fwrite(t.data(), 1, t.size(), f); fclose(f); }
        else if (a == "play") m->tapePlay(true);
        else if (a == "png" && i + 1 < argc) {
            FILE* f = fopen(argv[++i], "wb");
            fprintf(f, "P6\n%d %d\n255\n", Sol20::W, Sol20::H);
            for (auto p : pix) { uint8_t c[3] = {uint8_t(p >> 16), uint8_t(p >> 8), uint8_t(p)}; fwrite(c, 1, 3, f); }
            fclose(f);
        } else if (a.find('.') != std::string::npos) {
            auto d = readFile(a.c_str());
            std::string ext = a.substr(a.rfind('.') + 1), err;
            for (auto& c : ext) c = char(tolower(c));
            if (!m->load(d.data(), d.size(), ext, true, err)) { printf("load: %s\n", err.c_str()); return 1; }
        } else run(atoi(a.c_str()));
    }
    printf("%s[PC %04X]\n", m->screenText().c_str(), m->pcForTest());
}
