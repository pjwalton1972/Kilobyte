// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Desktop harness for the Sinclair QL: qltest model file|- frames out.ppm
// Env: TYPE="frame:key:down,..."; SHOTS=n dumps every n frames; MDVOUT=file saves MDV1.
#include "../app/src/main/cpp/machines/ql/ql.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
static std::vector<uint8_t> readFile(const std::string& p) {
    std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) return v;
    fseek(f, 0, SEEK_END); v.resize(ftell(f)); fseek(f, 0, SEEK_SET);
    if (fread(v.data(), 1, v.size(), f) != v.size()) v.clear(); fclose(f); return v;
}
static void dump(const uint32_t* px, const char* name) {
    FILE* f = fopen(name, "wb"); fprintf(f, "P6 %d %d 255\n", Ql::W, Ql::H);
    for (int i = 0; i < Ql::W * Ql::H; i++) { uint8_t c[3] = {uint8_t(px[i] >> 16), uint8_t(px[i] >> 8), uint8_t(px[i])}; fwrite(c, 1, 3, f); }
    fclose(f);
}
int main(int argc, char** argv) {
    std::vector<uint8_t> rom;
    for (const char* n : {"/tmp/qlt/ql-js.rom", "/tmp/qlt/ql-minerva.rom", "/tmp/qlt/ql-tk2.rom", "/tmp/qlt/ql-ipc.rom"}) {
        auto r = readFile(n); rom.insert(rom.end(), r.begin(), r.end());
    }
    static Ql m(rom.data(), rom.size());
    m.setOption(OPT_MODEL, atoi(argv[1]));
    static uint32_t px[Ql::W * Ql::H]; static int16_t au[4096];
    if (strcmp(argv[2], "-") != 0) {
        auto f = readFile(argv[2]); std::string err;
        if (!m.load(f.data(), f.size(), "mdv", !getenv("NOAUTO"), err)) { printf("load error: %s\n", err.c_str()); return 1; }
    }
    std::vector<int> tf, tk, td;
    if (getenv("TYPE")) {
        std::string s = getenv("TYPE"); size_t p = 0;
        while (p < s.size()) { int a, b, c, n; if (sscanf(s.c_str() + p, "%d:%d:%d%n", &a, &b, &c, &n) != 3) break; tf.push_back(a); tk.push_back(b); td.push_back(c); p += n; if (p < s.size() && s[p] == ',') p++; }
    }
    int frames = atoi(argv[3]); long samples = 0; int loud = 0;
    if (getenv("SERIAL")) { m.serial.enabled = true; m.serial.carrier = true; }
    int rxAt = getenv("RXAT") ? atoi(getenv("RXAT")) : -1;
    for (int i = 0; i < frames; i++) {
        if (i == rxAt) for (const char* c = getenv("RX"); *c; c++) m.serial.toMachine.push_back(uint8_t(*c == '|' ? 13 : *c));
        for (size_t k = 0; k < tf.size(); k++) if (tf[k] == i) m.setKey(tk[k], td[k]);
        int n = m.runFrame(px, au, 4096); samples += n;
        for (int k = 0; k < n; k++) if (abs(au[k]) > 2000) loud++;
        if (getenv("SHOTS") && i % atoi(getenv("SHOTS")) == 0) { char nm[64]; snprintf(nm, 64, "/tmp/qlt/shot%05d.ppm", i); dump(px, nm); }
    }
    dump(px, argv[4]);
    if (getenv("SERIAL")) { printf("tx: '"); for (auto b : m.serial.toHost) printf("%c", b >= 32 && b < 127 ? b : '.'); printf("'\n"); }
    printf("pc=%06X samples/frame %.1f loud %d disk %d modified %d\n", m.cpuForTest().pc, samples / double(frames), loud, m.getOption(OPT_DISK_LOADED), m.getOption(OPT_DISK_MODIFIED));
    auto st = m.saveState(); printf("state %zu bytes, reload %s\n", st.size(), m.loadState(st.data(), st.size()) ? "ok" : "FAIL");
    if (getenv("MDVOUT")) { auto d = m.diskImage(); FILE* f = fopen(getenv("MDVOUT"), "wb"); fwrite(d.data(), 1, d.size(), f); fclose(f); }
}
