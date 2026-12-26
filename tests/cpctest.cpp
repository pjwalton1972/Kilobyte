// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Desktop harness for the CPC: cpctest romdir model file frames out.ppm
//   then, after those frames, any of: b FILE (drive B) | type TEXT ('~' = RETURN) | run N | shot out.ppm | save FILE | saveb FILE | key K
#include "../app/src/main/cpp/machines/cpc/cpc.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) return v; fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Cpc::W * Cpc::H]; static int16_t au[2048];
static void dump(const char* name) {   // halve width: 768 -> 384 to show true aspect at 1:1 lines
    FILE* f = fopen(name, "wb"); fprintf(f, "P6 %d %d 255\n", Cpc::W, Cpc::H * 2);
    for (int y = 0; y < Cpc::H * 2; y++) for (int x = 0; x < Cpc::W; x++) { uint32_t c = px[(y / 2) * Cpc::W + x]; uint8_t b[3] = {uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)}; fwrite(b, 1, 3, f); }
    fclose(f);
}
int main(int argc, char** argv) {
    std::string d = argv[1];
    auto r = rd(d + "/cpc464.rom"), a = rd(d + "/cpc6128.rom"), b = rd(d + "/cpc-amsdos.rom");
    r.insert(r.end(), a.begin(), a.end()); r.insert(r.end(), b.begin(), b.end());
    Cpc m(r.data(), r.size(), atoi(argv[2]) == 464 ? Cpc::MODEL_464 : Cpc::MODEL_6128);
    if (strcmp(argv[3], "-")) {
        auto f = rd(argv[3]); std::string err, p(argv[3]);
        if (!m.load(f.data(), f.size(), p.substr(p.rfind('.') + 1), true, err)) { printf("load error: %s\n", err.c_str()); return 1; }
    }
    int frames = atoi(argv[4]), playing = 0; long samples = 0;
    for (int i = 0; i < frames; i++) { samples += m.runFrame(px, au, 2048); if (m.tapePlaying()) playing++; }
    dump(argv[5]);
    for (int i = 6; i + 1 < argc; i += 2) {
        std::string c = argv[i], v = argv[i + 1], err;
        auto run = [&](int n) { while (n-- > 0) m.runFrame(px, au, 2048); };
        auto out = [&](const std::vector<uint8_t>& b) { if (FILE* f = fopen(v.c_str(), "wb")) { fwrite(b.data(), 1, b.size(), f); fclose(f); } };
        if (c == "b") { auto f = rd(v); if (!m.driveLoad(1, f.data(), f.size(), "dsk", err)) printf("drive B: %s\n", err.c_str()); }
        else if (c == "type") { for (auto& ch : v) if (ch == '~') ch = '\n'; m.typeForTest(v); run(int(v.size()) * 6 + 10); }
        else if (c == "run") run(atoi(v.c_str()));
        else if (c == "shot") dump(v.c_str());
        else if (c == "save") out(m.diskImage());
        else if (c == "saveb") out(m.driveImage(1));
        else if (c == "key") { int k = atoi(v.c_str()); m.setKey(k, true); run(4); m.setKey(k, false); run(4); }
    }
    auto st = m.saveState();
    printf("model %d, samples/frame %.1f, tape frames %d, disk %d, state %zu bytes reload %s\n", m.getOption(OPT_MODEL),
           samples / double(frames), playing, m.getOption(OPT_DISK_LOADED), st.size(), m.loadState(st.data(), st.size()) ? "ok" : "FAIL");
}
