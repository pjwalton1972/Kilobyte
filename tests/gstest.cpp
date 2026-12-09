// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// gstest: disk F | hd F | run N | key K | type TEXT | mouse DX DY B | png F | regs | trace N | until PC | text
#include "../app/src/main/cpp/machines/apple2gs/apple2gs.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <cstring>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[AppleIIgs::W * AppleIIgs::H]; static int16_t au[4096];
int main(int argc, char** argv) {
    auto r = rd("roms/apple2gs.rom");
    auto c = rd("roms/apple2gs.chr"); r.insert(r.end(), c.begin(), c.end());
    static AppleIIgs m(r.data(), r.size());
    long loud = 0;
    auto runN = [&](int n) { for (int i = 0; i < n; i++) { int k = m.runFrame(px, au, 4096); for (int q = 0; q < k; q++) if (abs(au[q]) > 200) loud++; } };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "disk") { std::string p = argv[++i]; auto d = rd(p); std::string ext = p.substr(p.rfind('.') + 1); std::string err; if (!m.load(d.data(), d.size(), ext, false, err)) printf("disk err %s\n", err.c_str()); }
        else if (cmd == "hd") printf("attach %d\n", m.attachHardDiskFile(argv[++i]));
        else if (cmd == "hdflush") printf("flush %d\n", m.flushHardDiskFile(argv[++i]));
        else if (cmd == "newhd") { auto d = AppleIIgs::makeHardDisk(atoi(argv[++i]), "HARD.DISK"); FILE* o = fopen("/tmp/gs_hd.po", "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); printf("attach %d\n", m.attachHardDiskFile("/tmp/gs_hd.po")); }
        else if (cmd == "run") { auto t0 = std::chrono::steady_clock::now(); int n = atoi(argv[++i]); runN(n); double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); fprintf(stderr, "%d frames in %.2fs (%.0f%%)\n", n, s, n / 60.0 / s * 100); }
        else if (cmd == "key") { int k = strtol(argv[++i], 0, 0); m.setKey(k, true); runN(3); m.setKey(k, false); runN(3); }
        else if (cmd == "down") { m.setKey(strtol(argv[++i], 0, 0), true); }
        else if (cmd == "up") { m.setKey(strtol(argv[++i], 0, 0), false); }
        else if (cmd == "mouse") { int dx = atoi(argv[++i]), dy = atoi(argv[++i]), b = atoi(argv[++i]); m.setMouse(dx, dy, b); runN(3); }
        else if (cmd == "type") { std::string t = argv[++i]; for (auto& ch : t) if (ch == '|') ch = '\r'; m.typeForTest(t); while (m.typing()) runN(1); runN(5); }
        else if (cmd == "wav") { FILE* o = fopen(argv[++i], "wb"); int n = atoi(argv[++i]); for (int f = 0; f < n; f++) { int k = m.runFrame(px, au, 4096); fwrite(au, 2, k, o); } fclose(o); }
        else if (cmd == "state") { auto st = m.saveState(); printf("state %zu reload %d\n", st.size(), m.loadState(st.data(), st.size())); }
        else if (cmd == "dsk") { auto d = m.diskImage(); FILE* o = fopen(argv[++i], "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); printf("saved %zu\n", d.size()); }
        else if (cmd == "regs") printf("%s\n", m.debugInfo().c_str());
        else if (cmd == "loud") printf("loud samples %ld\n", loud);
        else if (cmd == "trace") { int n = atoi(argv[++i]); auto& p = m.cpuForTest(); for (int k = 0; k < n; k++) { printf("%02X:%04X A=%04X X=%04X Y=%04X S=%04X P=%02X E=%d op=%02X\n", p.PBR, p.PC, p.A, p.X, p.Y, p.S, p.P, p.E, m.peek(uint32_t(p.PBR) << 16 | p.PC)); m.stepForTest(); } }
        else if (cmd == "until") { uint32_t a = strtoul(argv[++i], 0, 16); auto& p = m.cpuForTest(); long k = 0; while ((uint32_t(p.PBR) << 16 | p.PC) != a && k < 300000000) { m.stepForTest(); k++; } printf("after %ld: %s\n", k, m.debugInfo().c_str()); }
        else if (cmd == "hist") { long n = atol(argv[++i]); auto& p = m.cpuForTest(); uint32_t h[48] = {}; int hp = 0; for (long k = 0; k < n; k++) { h[hp++ % 48] = uint32_t(p.PBR) << 16 | p.PC; m.stepForTest(); } for (int q = 0; q < 48; q++) printf("%06X ", h[(hp + q) % 48]); printf("\n"); }
        else if (cmd == "mem") { uint32_t a = strtoul(argv[++i], 0, 16); int n = atoi(argv[++i]); for (int q = 0; q < n; q++) { printf("%02X ", m.peek(a + q)); if (q % 16 == 15) printf("\n"); } printf("\n"); }
        else if (cmd == "text") { for (int row = 0; row < 24; row++) { for (int col = 0; col < 40; col++) { uint16_t a = 0x400 + (row & 7) * 0x80 + (row >> 3) * 0x28 + col; uint8_t ch = m.peek(0xE00000 | a) & 0x7F; if (ch < 0x20) ch += 0x40; putchar(ch); } putchar('\n'); } }
        else if (cmd == "text80") { for (int row = 0; row < 24; row++) { for (int col = 0; col < 40; col++) { uint16_t a = 0x400 + (row & 7) * 0x80 + (row >> 3) * 0x28 + col; for (int b = 1; b >= 0; b--) { uint8_t ch = m.peek((b ? 0xE10000 : 0xE00000) | a) & 0x7F; if (ch < 0x20) ch += 0x40; putchar(ch); } } putchar('\n'); } }
        else if (cmd == "png") { std::string f = argv[++i]; FILE* o = fopen("/tmp/_g.ppm", "wb"); fprintf(o, "P6 %d %d 255\n", AppleIIgs::W, AppleIIgs::H); for (int k = 0; k < AppleIIgs::W * AppleIIgs::H; k++) { fputc((px[k] >> 16) & 255, o); fputc((px[k] >> 8) & 255, o); fputc(px[k] & 255, o); } fclose(o); std::string cc = "python3 -c \"from PIL import Image; im=Image.open('/tmp/_g.ppm'); im.save('" + f + "')\""; if (system(cc.c_str())) {} }
    }
}
