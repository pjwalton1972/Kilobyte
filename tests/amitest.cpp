// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// amitest: model N | file F | disk0 F | disk1 F (DF1:) | df1 0/1 (DF1 connected) | run N | key K | mouse DX DY B | shot F.png-ish (PPM) | peek A | regs | pcs N
#include <cstring>
#include "../app/src/main/cpp/machines/amiga/amiga.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <algorithm>
#include <chrono>
#include <thread>
#include <unistd.h>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Amiga::W * Amiga::H]; static int16_t au[8192];
int main(int argc, char** argv) {
    std::vector<uint8_t> r;
    const char* dir = getenv("AMIROMS") ? getenv("AMIROMS") : "roms/";
    for (auto n : {"kick13.rom", "kick204.rom", "kick31.rom"}) { auto t = rd(std::string(dir) + n); r.insert(r.end(), t.begin(), t.end()); }
    static Amiga m(r.data(), r.size());
    auto runN = [&](int n) { for (int i = 0; i < n; i++) m.runFrame(px, au, 4096); };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "model") m.setOption(OPT_MODEL, atoi(argv[++i]));
        else if (cmd == "file") { auto d = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1); if (!m.load(d.data(), d.size(), ext, true, err)) printf("load error: %s\n", err.c_str()); }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "prn") { printf("printed: [%s]\n", m.printer.text().c_str()); if (i + 1 < argc && strstr(argv[i + 1], ".pdf")) { auto p = m.printer.pdf(); FILE* o = fopen(argv[++i], "wb"); fwrite(p.data(), 1, p.size(), o); fclose(o); } }
        else if (cmd == "type") {                     // raw key codes, US keymap; '|' is Return
            static const char* rows[] = {"`1234567890-=", "QWERTYUIOP[]", "ASDFGHJKL;'", "ZXCVBNM,./"};
            static const int base[] = {0x00, 0x10, 0x20, 0x31};
            for (char ch : std::string(argv[++i])) {
                int k = -1; bool sh = false;
                if (ch == '|') k = 0x44; else if (ch == ' ') k = 0x40;
                else if (ch == ':') { k = 0x29; sh = true; } else if (ch == '"') { k = 0x2A; sh = true; }
                else for (int r = 0; r < 4 && k < 0; r++) { const char* q = strchr(rows[r], toupper(ch)); if (q && *q) k = base[r] + int(q - rows[r]); }
                if (k < 0) continue;
                if (sh) { m.setKey(0x60, true); runN(2); }
                m.setKey(k, true); runN(3); m.setKey(k, false); runN(3);
                if (sh) { m.setKey(0x60, false); runN(2); }
            }
        }
        else if (cmd == "key") { int k = strtol(argv[++i], 0, 0); m.setKey(k, true); runN(3); m.setKey(k, false); runN(3); }
        else if (cmd == "mouse") { int dx = atoi(argv[++i]), dy = atoi(argv[++i]), b = atoi(argv[++i]); m.setMouse(dx, dy, b); runN(2); }
        else if (cmd == "peek") { int a = strtol(argv[++i], 0, 0); for (int q = 0; q < 16; q++) printf("%02X ", m.peek(a + q)); printf("\n"); }
        else if (cmd == "regs") { auto& c = m.cpuForTest(); printf("PC=%06X SR=%04X D0=%08X D1=%08X D2=%08X A0=%08X A1=%08X A6=%08X A7=%08X\n", c.pc, c.sr, c.d[0], c.d[1], c.d[2], c.a[0], c.a[1], c.a[6], c.a[7]); }
        else if (cmd == "a") { auto& c = m.cpuForTest(); printf("v=%d h=%d ", m.vposForTest(), m.hposForTest()); for (int k = 0; k < 8; k++) printf("A%d=%08X ", k, c.a[k]); printf("\n"); for (int k = 0; k < 8; k++) printf("D%d=%08X ", k, c.d[k]); printf("PC=%06X\n", c.pc); }
        else if (cmd == "srs") { int n = atoi(argv[++i]); auto& c = m.cpuForTest(); for (int k = 0; k < n; k++) { m.runFrame(px, au, 4096); printf("%06X/%04X ", c.pc, c.sr); } printf("\n"); }
        else if (cmd == "dump") { int a = strtol(argv[++i], 0, 0), n = strtol(argv[++i], 0, 0); FILE* o = fopen(argv[++i], "wb"); for (int q = 0; q < n; q++) fputc(m.peek(a + q), o); fclose(o); }
        else if (cmd == "trace") { int n = atoi(argv[++i]); auto& c = m.cpuForTest(); for (int k = 0; k < n; k++) { printf("%06X %04X D0=%08X D1=%08X\n", c.pc, c.sr, c.d[0], c.d[1]); m.stepForTest(); } }
        else if (cmd == "click") { m.setMouse(0, 0, 1); runN(3); m.setMouse(0, 0, 0); runN(3); }
        else if (cmd == "dclick") { m.setMouse(0, 0, 1); runN(3); m.setMouse(0, 0, 0); runN(5); m.setMouse(0, 0, 1); runN(3); m.setMouse(0, 0, 0); runN(3); }
        else if (cmd == "png") { std::string f = argv[++i]; FILE* o = fopen("/tmp/_s.ppm", "wb"); fprintf(o, "P6 %d %d 255\n", Amiga::W, Amiga::H); for (int k = 0; k < Amiga::W * Amiga::H; k++) { fputc((px[k] >> 16) & 255, o); fputc((px[k] >> 8) & 255, o); fputc(px[k] & 255, o); } fclose(o); std::string c = "python3 -c \"from PIL import Image; Image.open('/tmp/_s.ppm').save('" + f + "')\""; if (system(c.c_str())) {} }
        else if (cmd == "fast") m.setOption(OPT_FAST_LOAD, atoi(argv[++i]));
        else if (cmd == "disk1") { auto d = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1); if (!m.driveLoad(1, d.data(), d.size(), ext, err)) printf("DF1 load error: %s\n", err.c_str()); }
        else if (cmd == "df1") m.setOption(OPT_SECOND_DRIVE, atoi(argv[++i]));
        else if (cmd == "wav") { FILE* o = fopen(argv[++i], "wb"); int n = atoi(argv[++i]); long tot = 0, nz = 0; int mx = 0; for (int fr = 0; fr < n; fr++) { int k = m.runFrame(px, au, 4096); tot += k; for (int q = 0; q < k; q++) { if (au[q]) nz++; mx = std::max(mx, abs(au[q])); } fwrite(au, 2, k, o); } fclose(o); printf("samples %ld nonzero %ld max %d\n", tot, nz, mx); }
        else if (cmd == "insert") { auto d = rd(argv[++i]); std::string err; if (!m.load(d.data(), d.size(), "dsk", false, err)) printf("load error: %s\n", err.c_str()); }
        else if (cmd == "save") { auto v = m.saveState(); FILE* o = fopen(argv[++i], "wb"); fwrite(v.data(), 1, v.size(), o); fclose(o); printf("state %zu bytes\n", v.size()); }
        else if (cmd == "load") { auto d = rd(argv[++i]); printf("load %s\n", m.loadState(d.data(), d.size()) ? "ok" : "FAILED"); }
        else if (cmd == "regs2") m.dumpRegs();
        else if (cmd == "gw") { std::string e, port = argv[++i]; bool ok = m.liveDiscConnect(port, 1, 0, true, e, 0); printf("gw %s\n", ok ? m.liveDiscStatus().c_str() : e.c_str()); }
        else if (cmd == "gwoff") { m.liveDiscDisconnect(); printf("gw off\n"); }
        else if (cmd == "gwstat") printf("gw: %s\n", m.liveDiscStatus().c_str());
        else if (cmd == "gwcopy") { m.liveDiscCopy(true); std::vector<uint8_t> v; int bad = 0, n; while ((n = m.liveDiscCopied(v, bad)) >= 0 && n < 160) { usleep(20000); runN(1); } FILE* o = fopen(argv[++i], "wb"); fwrite(v.data(), 1, v.size(), o); fclose(o); m.liveDiscCopy(false); printf("copied %d, %d bad\n", n, bad); }
        else if (cmd == "real") { int n = atoi(argv[++i]); for (int k = 0; k < n; k++) { auto t0 = std::chrono::steady_clock::now(); m.runFrame(px, au, 4096); std::this_thread::sleep_until(t0 + std::chrono::milliseconds(20)); } }     // at the Amiga's own speed
        else if (cmd == "sh") { if (system(argv[++i])) {} }
        else if (cmd == "down") m.setKey(strtol(argv[++i], 0, 0), true);
        else if (cmd == "up") m.setKey(strtol(argv[++i], 0, 0), false);
        else if (cmd == "newhd") { auto d = Amiga::makeHardDisk(atoi(argv[++i]), "Work"); FILE* o = fopen("/tmp/ami_hd.hdf", "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); printf("attach %d\n", m.attachHardDiskFile("/tmp/ami_hd.hdf")); }
        else if (cmd == "newoldhd") { auto d = Amiga::makeHardDisk(atoi(argv[++i]), "Work", true); FILE* o = fopen("/tmp/ami_hd.hdf", "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); printf("attach %d\n", m.attachHardDiskFile("/tmp/ami_hd.hdf")); }
        else if (cmd == "hd") printf("attach %d\n", m.attachHardDiskFile(argv[++i]));
        else if (cmd == "hdflush") printf("flush %d\n", m.flushHardDiskFile(argv[++i]));
        else if (cmd == "hist") { long n = atol(argv[++i]); auto& c = m.cpuForTest(); uint32_t h[64] = {}; int hp = 0; for (long k = 0; k < n; k++) { h[hp++ & 63] = c.pc; m.stepForTest(); } for (int q = 0; q < 64; q++) printf("%06X ", h[(hp + q) & 63]); printf("\n"); }
        else if (cmd == "astat") { int n = atoi(argv[++i]); for (int b = 0; b < n / 50; b++) { long nz = 0, tot = 0; int mx = 0; int f0 = m.framesForTest(); for (int fr = 0; fr < 50; fr++) { int k = m.runFrame(px, au, 4096); tot += k; for (int q = 0; q < k; q++) { if (au[q]) nz++; mx = std::max(mx, abs(au[q])); } } printf("frames %d-%d: emu %d, samples %ld nonzero %ld max %d\n", b*50, b*50+49, m.framesForTest() - f0, tot, nz, mx); } }
        else if (cmd == "pcs") { int n = atoi(argv[++i]); auto& c = m.cpuForTest(); for (int k = 0; k < n; k++) { m.runFrame(px, au, 4096); printf("%06X ", c.pc); } printf("\n"); }
        else if (cmd == "shot") { FILE* o = fopen(argv[++i], "wb"); fprintf(o, "P6 %d %d 255\n", Amiga::W, Amiga::H); for (int k = 0; k < Amiga::W * Amiga::H; k++) { uint32_t p = px[k]; fputc((p >> 16) & 255, o); fputc((p >> 8) & 255, o); fputc(p & 255, o); } fclose(o); }
    }
}
