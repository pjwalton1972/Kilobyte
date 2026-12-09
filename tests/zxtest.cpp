// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Desktop harness for the Spectrum family: zxtest model file|- frames out.ppm [autostart=1]
// Env: TYPE="frame:key:down,..." presses keys; RECORD=out.rzxraw dumps fetch counts.
#include "../app/src/main/cpp/machines/spectrum/spectrum.h"
#include <cstdio>
#include <vector>
#include <string>
#include <cstring>
#include <cstdlib>
#include <zlib.h>
static std::vector<uint8_t> readFile(const std::string& p) {
    std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) return v;
    fseek(f, 0, SEEK_END); v.resize(ftell(f)); fseek(f, 0, SEEK_SET);
    fread(v.data(), 1, v.size(), f); fclose(f); return v;
}
static void dump(const uint32_t* px, const char* name) {
    FILE* f = fopen(name, "wb"); fprintf(f, "P6 320 240 255\n");
    for (int i = 0; i < 320 * 240; i++) { uint8_t c[3] = {uint8_t(px[i] >> 16), uint8_t(px[i] >> 8), uint8_t(px[i])}; fwrite(c, 1, 3, f); }
    fclose(f);
}
int main(int argc, char** argv) {
    std::string dir = "/home/claude/kilobyteduo/app/src/main/assets/roms/";
    std::vector<uint8_t> rom;
    for (const char* n : {"spectrum48.rom", "spectrum128-0.rom", "spectrum128-1.rom", "spectrum-plus3.rom", "spectrum-plus2.rom", "spectrum-pentagon.rom", "spectrum-trdos.rom", "spectrum-if1.rom"}) {
        auto r = readFile(dir + n); rom.insert(rom.end(), r.begin(), r.end());
    }
    int model = atoi(argv[1]);
    Spectrum m(rom.data(), rom.size(), Spectrum::MODEL_128K);
    m.setOption(OPT_MODEL, model);
    if (getenv("FAST")) m.setOption(OPT_FAST_LOAD, atoi(getenv("FAST")));
    static uint32_t px[320 * 240]; static int16_t au[2048];
    for (int i = 0; i < 100; i++) m.runFrame(px, au, 2048);
    if (strcmp(argv[2], "-") != 0) {
        auto f = readFile(argv[2]); std::string err;
        std::string path(argv[2]); std::string ext = path.substr(path.rfind('.') + 1);
        bool as = argc > 5 ? atoi(argv[5]) : 1;
        if (!m.load(f.data(), f.size(), ext, as, err)) { printf("load error: %s\n", err.c_str()); return 1; }
    }
    std::vector<int> tf, tk, td;
    if (getenv("TYPE")) {
        std::string s = getenv("TYPE"); size_t p = 0;
        while (p < s.size()) { int a, b, c, n; if (sscanf(s.c_str() + p, "%d:%d:%d%n", &a, &b, &c, &n) != 3) break; tf.push_back(a); tk.push_back(b); td.push_back(c); p += n; if (p < s.size() && s[p] == ',') p++; }
    }
    int frames = atoi(argv[3]);
    if (getenv("SERIAL")) { m.serial.enabled = true; m.serial.carrier = true; }
    int rxAt = getenv("RXAT") ? atoi(getenv("RXAT")) : -1;
    for (int i = 0; i < frames; i++) {
        if (i == rxAt) for (const char* c = getenv("RX"); *c; c++) m.serial.toMachine.push_back(uint8_t(*c == '|' ? 13 : *c));
        for (size_t k = 0; k < tf.size(); k++) if (tf[k] == i) m.setKey(tk[k], td[k]);
        if (getenv("MOUSE")) m.setMouse(1, 1, 1);
        m.runFrame(px, au, 2048);
        if (getenv("SHOTS") && i % atoi(getenv("SHOTS")) == 0) { char nm[64]; snprintf(nm, 64, "/tmp/zxt/shot%04d.ppm", i); dump(px, nm); }
    }
    dump(px, argv[4]);
    if (getenv("SERIAL")) { printf("tx: '"); for (auto b : m.serial.toHost) printf("%c", b >= 32 && b < 127 ? b : '.'); printf("'\n"); }
    if (getenv("PEEK")) { int a = strtol(getenv("PEEK"), 0, 16); for (int i = 0; i < 64; i++) printf("%02X%s", m.read(a + i), i % 16 == 15 ? "\n" : " "); }
    printf("model %d disk %d modified %d tape %d\n", m.getOption(OPT_MODEL), m.getOption(OPT_DISK_LOADED), m.getOption(OPT_DISK_MODIFIED), m.tapeLoaded());
    if (getenv("SZXOUT")) {   // 48K-style SZX of the current state (pages 5, 2, 0 compressed)
        std::vector<uint8_t> o = {'Z','X','S','T',1,4,1,0};
        auto chunk = [&](const char* id, const std::vector<uint8_t>& b) { o.insert(o.end(), id, id + 4); uint32_t n = b.size(); for (int i = 0; i < 4; i++) o.push_back(n >> (8 * i)); o.insert(o.end(), b.begin(), b.end()); };
        Z80& c = m.cpuForTest(); std::vector<uint8_t> r;
        auto w = [&](uint16_t v) { r.push_back(v & 255); r.push_back(v >> 8); };
        r.push_back(c.F); r.push_back(c.A); w(c.BC); w(c.DE); w(c.HL); r.push_back(c.F_); r.push_back(c.A_); w(c.BC_); w(c.DE_); w(c.HL_);
        w(c.IX); w(c.IY); w(c.SP); w(c.PC); r.push_back(c.I); r.push_back(c.R); r.push_back(c.iff1); r.push_back(c.iff2); r.push_back(c.im);
        uint32_t t = c.t; for (int i = 0; i < 4; i++) r.push_back(t >> (8 * i)); r.push_back(0); r.push_back(c.eiDelay | (c.halted << 1)); w(c.WZ);
        chunk("Z80R", r);
        chunk("SPCR", {1, 0, 0, 0, 0, 0, 0, 0});
        int pages[3] = {5, 2, 0}; uint16_t base[3] = {0x4000, 0x8000, 0xC000};
        for (int k = 0; k < 3; k++) {
            std::vector<uint8_t> raw(16384); for (int i = 0; i < 16384; i++) raw[i] = m.read(base[k] + i);
            uLongf zl = compressBound(16384); std::vector<uint8_t> z(zl); compress(z.data(), &zl, raw.data(), 16384); z.resize(zl);
            std::vector<uint8_t> b = {1, 0, uint8_t(pages[k])}; b.insert(b.end(), z.begin(), z.end()); chunk("RAMP", b);
        }
        FILE* f = fopen(getenv("SZXOUT"), "wb"); fwrite(o.data(), 1, o.size(), f); fclose(f);
    }
    auto st = m.saveState(); printf("state %zu bytes, reload %s\n", st.size(), m.loadState(st.data(), st.size()) ? "ok" : "FAIL");
    if (getenv("TAPEOUT")) { auto t = m.tapeImage(); printf("tape %zu bytes ext %s modified %d\n", t.size(), m.tapeImageExt().c_str(), m.getOption(OPT_TAPE_MODIFIED)); FILE* f = fopen(getenv("TAPEOUT"), "wb"); fwrite(t.data(), 1, t.size(), f); fclose(f); }
    if (getenv("DISKOUT")) { auto d = m.diskImage(); FILE* f = fopen(getenv("DISKOUT"), "wb"); fwrite(d.data(), 1, d.size(), f); fclose(f); }
}
