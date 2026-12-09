// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// mactest: model N | file F | disk0 F | run N | key K | mouse DX DY B | shot F.png-ish (PPM) | peek A | regs | pcs N
#include "../app/src/main/cpp/machines/mac/mac.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <algorithm>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Mac::W * Mac::H]; static int16_t au[8192];
int main(int argc, char** argv) {
    std::vector<uint8_t> r;
    const char* dir = getenv("MACROMS") ? getenv("MACROMS") : "roms/";
    for (auto n : {"macplus.rom", "mac-system608.img", "mac-system3.img"}) { auto t = rd(std::string(dir) + n); r.insert(r.end(), t.begin(), t.end()); }
    static Mac m(r.data(), r.size());
    auto runN = [&](int n) { for (int i = 0; i < n; i++) m.runFrame(px, au, 4096); };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "model") m.setOption(OPT_MODEL, atoi(argv[++i]));
        else if (cmd == "file") { auto d = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1); if (!m.load(d.data(), d.size(), ext, true, err)) printf("load error: %s\n", err.c_str()); }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "key") { int k = strtol(argv[++i], 0, 0); m.setKey(k, true); runN(3); m.setKey(k, false); runN(3); }
        else if (cmd == "mouse") { int dx = atoi(argv[++i]), dy = atoi(argv[++i]), b = atoi(argv[++i]); m.setMouse(dx, dy, b); runN(2); }
        else if (cmd == "peek") { int a = strtol(argv[++i], 0, 0); for (int q = 0; q < 16; q++) printf("%02X ", m.peek(a + q)); printf("\n"); }
        else if (cmd == "regs") { auto& c = m.cpuForTest(); printf("PC=%06X SR=%04X D0=%08X D1=%08X D2=%08X A0=%08X A1=%08X A6=%08X A7=%08X\n", c.pc, c.sr, c.d[0], c.d[1], c.d[2], c.a[0], c.a[1], c.a[6], c.a[7]); }
        else if (cmd == "a") { auto& c = m.cpuForTest(); for (int k = 0; k < 8; k++) printf("A%d=%08X ", k, c.a[k]); printf("\n"); for (int k = 0; k < 8; k++) printf("D%d=%08X ", k, c.d[k]); printf("PC=%06X\n", c.pc); }
        else if (cmd == "srs") { int n = atoi(argv[++i]); auto& c = m.cpuForTest(); for (int k = 0; k < n; k++) { m.runFrame(px, au, 4096); printf("%06X/%04X ", c.pc, c.sr); } printf("\n"); }
        else if (cmd == "dump") { int a = strtol(argv[++i], 0, 0), n = strtol(argv[++i], 0, 0); FILE* o = fopen(argv[++i], "wb"); for (int q = 0; q < n; q++) fputc(m.peek(a + q), o); fclose(o); }
        else if (cmd == "trace") { int n = atoi(argv[++i]); auto& c = m.cpuForTest(); for (int k = 0; k < n; k++) { printf("%06X %04X D0=%08X D1=%08X\n", c.pc, c.sr, c.d[0], c.d[1]); m.stepForTest(); } }
        else if (cmd == "drag") { int x = atoi(argv[++i]), y = atoi(argv[++i]); m.setMouse(0, 0, 1); runN(10); for (int t = 0; t < 120; t++) { int cy = m.peek(0x830) << 8 | m.peek(0x831), cx = m.peek(0x832) << 8 | m.peek(0x833); if (cx == x && cy == y) break; int dx = std::max(-8, std::min(8, x - cx)), dy = std::max(-8, std::min(8, y - cy)); m.setMouse(dx, dy, 1); runN(4); } runN(10); m.setMouse(0, 0, 0); runN(10); }
        else if (cmd == "moveto") { int x = atoi(argv[++i]), y = atoi(argv[++i]); for (int t = 0; t < 6; t++) { int cy = m.peek(0x830) << 8 | m.peek(0x831), cx = m.peek(0x832) << 8 | m.peek(0x833); if (cx == x && cy == y) break; m.setMouse(x - cx, y - cy, 0); runN(20); } }
        else if (cmd == "click") { m.setMouse(0, 0, 1); runN(3); m.setMouse(0, 0, 0); runN(3); }
        else if (cmd == "dclick") { m.setMouse(0, 0, 1); runN(3); m.setMouse(0, 0, 0); runN(5); m.setMouse(0, 0, 1); runN(3); m.setMouse(0, 0, 0); runN(3); }
        else if (cmd == "png") { std::string f = argv[++i]; FILE* o = fopen("/tmp/_s.pgm", "wb"); fprintf(o, "P5 %d %d 255\n", Mac::W, Mac::H); for (int k = 0; k < Mac::W * Mac::H; k++) fputc(px[k] & 255, o); fclose(o); std::string c = "python3 -c \"from PIL import Image; Image.open('/tmp/_s.pgm').save('" + f + "')\""; if (system(c.c_str())) {} }
        else if (cmd == "fast") m.setOption(OPT_FAST_LOAD, atoi(argv[++i]));
        else if (cmd == "wav") { FILE* o = fopen(argv[++i], "wb"); int n = atoi(argv[++i]); long tot = 0, nz = 0; int mx = 0; for (int fr = 0; fr < n; fr++) { int k = m.runFrame(px, au, 4096); tot += k; for (int q = 0; q < k; q++) { if (au[q]) nz++; mx = std::max(mx, abs(au[q])); } fwrite(au, 2, k, o); } fclose(o); printf("samples %ld nonzero %ld max %d\n", tot, nz, mx); }
        else if (cmd == "hd") { if (m.attachHardDiskFile(argv[++i]) != 0) printf("hd attach failed\n"); }
        else if (cmd == "hdout") { printf("hd modified %d flush %d\n", m.getOption(OPT_HD_MODIFIED), m.flushHardDiskFile(argv[++i])); }
        else if (cmd == "insert") { auto d = rd(argv[++i]); std::string err; if (!m.load(d.data(), d.size(), "dsk", false, err)) printf("load error: %s\n", err.c_str()); }
        else if (cmd == "save") { auto v = m.saveState(); FILE* o = fopen(argv[++i], "wb"); fwrite(v.data(), 1, v.size(), o); fclose(o); printf("state %zu bytes\n", v.size()); }
        else if (cmd == "load") { auto d = rd(argv[++i]); printf("load %s\n", m.loadState(d.data(), d.size()) ? "ok" : "FAILED"); }
        else if (cmd == "pcs") { int n = atoi(argv[++i]); auto& c = m.cpuForTest(); for (int k = 0; k < n; k++) { m.runFrame(px, au, 4096); printf("%06X ", c.pc); } printf("\n"); }
        else if (cmd == "shot") { FILE* o = fopen(argv[++i], "wb"); fprintf(o, "P6 %d %d 255\n", Mac::W, Mac::H); for (int k = 0; k < Mac::W * Mac::H; k++) { uint32_t p = px[k]; fputc((p >> 16) & 255, o); fputc((p >> 8) & 255, o); fputc(p & 255, o); } fclose(o); }
    }
}
