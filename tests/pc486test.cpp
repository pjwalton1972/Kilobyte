// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "pc486.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <string>
#include <chrono>
static std::vector<uint8_t> rd(const char* p) { FILE* f = fopen(p, "rb"); std::vector<uint8_t> v; if (!f) return v; fseek(f, 0, SEEK_END); v.resize(ftell(f)); fseek(f, 0, SEEK_SET); fread(v.data(), 1, v.size(), f); fclose(f); return v; }
static void dumpText(Pc486& m) {
    Vga& v = m.vgaForTest();
    uint8_t* mem = v.vram();
    uint32_t start = (v.crtc[0x0C] << 8) | v.crtc[0x0D];
    for (int r = 0; r < 25; r++) {
        std::string s;
        for (int c = 0; c < 80; c++) { uint32_t a = ((start + r * 80 + c) * 2) & 0xFFFF; char ch = char(mem[a * 4]); s += (ch >= 32 && ch < 127) ? ch : ' '; }
        while (!s.empty() && s.back() == ' ') s.pop_back();
        printf("|%s\n", s.c_str());
    }
}
static void savePpm(Pc486& m, std::vector<uint32_t>& px, const char* fn) {
    FILE* f = fopen(fn, "wb"); fprintf(f, "P6 %d %d 255\n", m.width(), m.height());
    for (int i = 0; i < m.width() * m.height(); i++) { uint32_t p = px[i]; uint8_t b[3] = { uint8_t(p >> 16), uint8_t(p >> 8), uint8_t(p) }; fwrite(b, 1, 3, f); }
    fclose(f);
}
int main(int argc, char** argv) {
    auto b = rd("roms/seabios.bin"), vg = rd("roms/vgabios-stdvga.bin");
    std::vector<uint8_t> roms = b; roms.insert(roms.end(), vg.begin(), vg.end());
    Pc486 m(roms.data(), roms.size());
    int frames = argc > 1 ? atoi(argv[1]) : 200;
    const char* hdPath = argc > 2 ? argv[2] : nullptr;
    const char* fdPath = argc > 3 ? argv[3] : nullptr;
    const char* cdPath = argc > 4 ? argv[4] : nullptr;
    if (hdPath && *hdPath) printf("hd attach %d\n", m.attachHardDiskFile(hdPath));
    if (fdPath && *fdPath) { auto f = rd(fdPath); std::string e; printf("fd %d\n", m.load(f.data(), f.size(), "img", false, e)); }
    if (cdPath && *cdPath) { std::string e; printf("cd %d %s\n", m.attachCdFile(cdPath, e), e.c_str()); }
    std::vector<uint32_t> px(1280 * 1024);
    int16_t au[4096];
    auto t0 = std::chrono::steady_clock::now();
    const char* typeAt = getenv("TYPE");
    int typeFrame = getenv("TYPEFRAME") ? atoi(getenv("TYPEFRAME")) : 0;
    for (int f = 0; f < frames; f++) {
        if (typeAt && f == typeFrame) m.typeForTest(typeAt);
        m.runFrame(px.data(), au, 4096);
        if (const char* sh = getenv("SHOTS")) {
            std::string list = std::string(",") + sh + ",";
            if (list.find("," + std::to_string(f) + ",") != std::string::npos) {
                Vga& v = m.vgaForTest();
                char fn[64]; snprintf(fn, sizeof fn, "shot_%d.ppm", f);
                FILE* o = fopen(fn, "wb"); fprintf(o, "P6 %d %d 255\n", v.outW, v.outH);
                for (int i = 0; i < v.outW * v.outH; i++) { uint32_t p = v.fb[i]; uint8_t b[3] = { uint8_t(p >> 16), uint8_t(p >> 8), uint8_t(p) }; fwrite(b, 1, 3, o); }
                fclose(o);
            }
        }
    }
    if (getenv("STATETEST")) {
        auto st = m.saveState();
        printf("state %zu bytes\n", st.size());
        Pc486 m2(roms.data(), roms.size());
        if (hdPath && *hdPath) m2.attachHardDiskFile(hdPath);
        printf("load %d\n", m2.loadState(st.data(), st.size()));
        m2.typeForTest("dir\n");
        for (int f = 0; f < 150; f++) m2.runFrame(px.data(), au, 4096);
        dumpText(m2);
        return 0;
    }
    auto t1 = std::chrono::steady_clock::now();
    double secs = std::chrono::duration<double>(t1 - t0).count();
    printf("---- debug (%zu bytes)\n%s\n----\n", m.debugOut.size(), m.debugOut.size() > 6000 ? m.debugOut.substr(m.debugOut.size() - 6000).c_str() : m.debugOut.c_str());
    auto& c = m.cpuForTest();
    printf("cs:eip %04x:%08x halted %d cr0 %08x  %dx%d  %.2fs for %d frames (%.1f fps)\n", c.seg[1].sel, c.eip, c.halted, c.cr0, m.width(), m.height(), secs, frames, frames / secs);
    dumpText(m);
    m.runFrame(px.data(), au, 4096);
    savePpm(m, px, "screen.ppm");
}
