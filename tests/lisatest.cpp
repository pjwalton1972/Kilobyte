// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// lisatest: hd F | disk F | run N | key K | down K | up K | mouse DX DY B | png F | regs | trace N | until PC | hist N | mem A N | pmem A N | fdc A N | state | hdflush F
#include "../app/src/main/cpp/machines/lisa/lisa.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <cstring>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Lisa::W * Lisa::H]; static int16_t au[4096];
int main(int argc, char** argv) {
    auto r = rd("roms/lisa.rom");
    static Lisa m(r.data(), r.size());
    long loud = 0, samples = 0;
    auto runN = [&](int n) { for (int i = 0; i < n; i++) { int k = m.runFrame(px, au, 4096); samples += k; for (int q = 0; q < k; q++) if (abs(au[q]) > 200) loud++; } };
    auto& c = m.cpuForTest();
    int btn = 0;
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "hd") printf("attach %d\n", m.attachHardDiskFile(argv[++i]));
        else if (cmd == "hdflush") printf("flush %d\n", m.flushHardDiskFile(argv[++i]));
        else if (cmd == "disk") { auto d = rd(argv[++i]); std::string err; if (!m.insertDisk(d.data(), d.size(), err)) printf("disk err %s\n", err.c_str()); }
        else if (cmd == "run") { auto t0 = std::chrono::steady_clock::now(); int n = atoi(argv[++i]); runN(n); double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); fprintf(stderr, "%d frames in %.2fs (%.0f%%)\n", n, s, n / 61.3 / s * 100); }
        else if (cmd == "key") { int k = strtol(argv[++i], 0, 0); m.setKey(k, true); runN(4); m.setKey(k, false); runN(4); }
        else if (cmd == "down") m.setKey(strtol(argv[++i], 0, 0), true);
        else if (cmd == "up") m.setKey(strtol(argv[++i], 0, 0), false);
        else if (cmd == "mouse") { int dx = atoi(argv[++i]), dy = atoi(argv[++i]), b = atoi(argv[++i]); m.setMouse(dx, dy, b); runN(4); }
        else if (cmd == "state") { auto st = m.saveState(); printf("state %zu reload %d\n", st.size(), m.loadState(st.data(), st.size())); }
        else if (cmd == "regs") { printf("%s\n", m.debugInfo().c_str()); for (int k = 0; k < 8; k++) printf("D%d=%08X ", k, c.d[k]); printf("\n"); for (int k = 0; k < 8; k++) printf("A%d=%08X ", k, c.a[k]); printf("\n"); }
        else if (cmd == "trace") { int n = atoi(argv[++i]); for (int k = 0; k < n; k++) { printf("%06X %02X%02X D0=%08X D1=%08X A0=%08X A7=%08X SR=%04X\n", c.pc, m.logPeek(c.pc), m.logPeek(c.pc + 1), c.d[0], c.d[1], c.a[0], c.a[7], c.sr); m.runCycles(1); } }
        else if (cmd == "until") { uint32_t a = strtoul(argv[++i], 0, 16); long k = 0; while (c.pc != a && k < 400000000) { m.runCycles(1); k++; } printf("after %ld: %s\n", k, m.debugInfo().c_str()); }
        else if (cmd == "hist") { long n = atol(argv[++i]); uint32_t h[64] = {}; int hp = 0; for (long k = 0; k < n; k++) { if (!hp || h[(hp - 1) % 64] != c.pc) h[hp++ % 64] = c.pc; m.runCycles(1); } for (int q = 0; q < 64; q++) printf("%06X ", h[(hp + q) % 64]); printf("\n"); }
        else if (cmd == "huntil") { uint32_t a = strtoul(argv[++i], 0, 16); uint32_t h[64] = {}; int hp = 0; long k = 0; while (c.pc != a && k < 400000000) { if (!hp || h[(hp - 1) % 64] != c.pc) h[hp++ % 64] = c.pc; m.runCycles(1); k++; } for (int q = 0; q < 64; q++) printf("%06X ", h[(hp + q) % 64]); printf("\nafter %ld: %s\n", k, m.debugInfo().c_str()); }
        else if (cmd == "hrom") { uint32_t h[64] = {}; int hp = 0; long k = 0; while (c.pc < 0xFE0000 && k < 400000000) { if (!hp || h[(hp - 1) % 64] != c.pc) h[hp++ % 64] = c.pc; m.runCycles(1); k++; } for (int q = 0; q < 64; q++) printf("%06X ", h[(hp + q) % 64]); printf("\nafter %ld: %s\n", k, m.debugInfo().c_str()); }
        else if (cmd == "hin") { uint32_t lo = strtoul(argv[++i], 0, 16), hi = strtoul(argv[++i], 0, 16); uint32_t h[64] = {}; int hp = 0; long k = 0; while (!(c.pc >= lo && c.pc < hi) && k < 400000000) { if (!hp || h[(hp - 1) % 64] != c.pc) h[hp++ % 64] = c.pc; m.runCycles(1); k++; } for (int q = 0; q < 64; q++) printf("%06X ", h[(hp + q) % 64]); printf("\nafter %ld: %s\n", k, m.debugInfo().c_str()); }
        else if (cmd == "dump") { uint32_t a = strtoul(argv[++i], 0, 16); int n = atoi(argv[++i]); FILE* o = fopen(argv[++i], "wb"); for (int q = 0; q < n; q++) fputc(m.logPeek(a + q), o); fclose(o); }
        else if (cmd == "mmu") printf("%s\n", m.mmuInfo(atoi(argv[++i])).c_str());
        else if (cmd == "mstep") { int dx = atoi(argv[++i]), dy = atoi(argv[++i]), n = atoi(argv[++i]); for (int q = 0; q < n; q++) { m.setMouse(dx, dy, btn); runN(1); } runN(5); }
        else if (cmd == "click") { m.setMouse(0, 0, 1); runN(3); m.setMouse(0, 0, 0); runN(3); }
        else if (cmd == "dclick") { m.setMouse(0, 0, 1); runN(2); m.setMouse(0, 0, 0); runN(2); m.setMouse(0, 0, 1); runN(2); m.setMouse(0, 0, 0); runN(5); }
        else if (cmd == "mdown") { btn = 1; m.setMouse(0, 0, 1); runN(atoi(argv[++i])); }
        else if (cmd == "mup") { btn = 0; m.setMouse(0, 0, 0); runN(atoi(argv[++i])); }
        else if (cmd == "loud") printf("loud %ld of %ld\n", loud, samples);
        else if (cmd == "slow") m.setOption(OPT_FAST_LOAD, 0);
        else if (cmd == "mem") { uint32_t a = strtoul(argv[++i], 0, 16); int n = atoi(argv[++i]); for (int q = 0; q < n; q++) { printf("%02X ", m.logPeek(a + q)); if (q % 16 == 15) printf("\n"); } printf("\n"); }
        else if (cmd == "pmem") { uint32_t a = strtoul(argv[++i], 0, 16); int n = atoi(argv[++i]); for (int q = 0; q < n; q++) { printf("%02X ", m.physPeek(a + q)); if (q % 16 == 15) printf("\n"); } printf("\n"); }
        else if (cmd == "fdc") { int a = strtol(argv[++i], 0, 16); int n = atoi(argv[++i]); for (int q = 0; q < n; q++) printf("%02X ", m.fdcPeek(a + q)); printf("\n"); }
        else if (cmd == "png") { std::string f = argv[++i]; FILE* o = fopen("/tmp/_l.ppm", "wb"); fprintf(o, "P6 %d %d 255\n", Lisa::W, Lisa::H); for (int k = 0; k < Lisa::W * Lisa::H; k++) { fputc((px[k] >> 16) & 255, o); fputc((px[k] >> 8) & 255, o); fputc(px[k] & 255, o); } fclose(o); std::string cc = "python3 -c \"from PIL import Image; im=Image.open('/tmp/_l.ppm'); im.resize((720,546)).save('" + f + "')\""; if (system(cc.c_str())) {} }
    }
}
