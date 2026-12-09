// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Log CIA accesses of a Lorenz test until it reports an error.
#include "../app/src/main/cpp/machines/c64/c64.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <dirent.h>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) return v; fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[C64::W * C64::H]; static int16_t au[4096];
static std::vector<std::string> ring; static int lo = 0xDC00, hi = 0xDCFF;
static void logf(bool w, uint16_t a, uint8_t v, uint64_t c) {
    if (a < lo || a > hi) return;
    char b[80]; snprintf(b, sizeof b, "%10llu %s %04X %02X\n", (unsigned long long)c, w ? "W" : "R", a, v);
    ring.push_back(b); if (ring.size() > 3000000) ring.erase(ring.begin());
}
int main(int argc, char** argv) {
    std::string R = "roms/";
    auto r = rd(R + "c64-basic.rom"), k = rd(R + "c64-kernal.rom"), c = rd(R + "c64-chargen.rom");
    r.insert(r.end(), k.begin(), k.end()); r.insert(r.end(), c.begin(), c.end());
    C64 m(r.data(), r.size());
    auto prg = rd(argv[1]); std::string err;
    m.load(prg.data(), prg.size(), "prg", true, err);
    if (getenv("SUITE")) {
        std::string dir = getenv("SUITE");
        DIR* d = opendir(dir.c_str());
        while (dirent* e = readdir(d)) {
            std::string n = e->d_name; if (n == "." || n == "..") continue;
            std::string up; for (char ch : n) up += toupper(ch);
            while (!up.empty() && up[0] == ' ') up.erase(0, 1);
            m.addFileForTest(up, rd(dir + "/" + n));
        }
        closedir(d);
    }
    if (argc > 3) { lo = strtol(argv[2], 0, 16); hi = strtol(argv[3], 0, 16); }
    m.ioLog = logf;
    for (int f = 0; f < (getenv("UNTIL") ? 0 : 150); f++) { if (m.lastLoadForTest.empty()) m.poke(0xBA, 8); m.runFrame(px, au, 4096); }
    m.ioLog = logf;
    if (getenv("UNTIL")) while (m.lastLoadForTest != getenv("UNTIL")) { m.poke(0xBA, 8); m.runFrame(px, au, 4096); }
    m.ioLog = logf;
    int keep = argc > 4 ? atoi(argv[4]) : 120;
    for (int f = 0; f < 3000; f++) {
        m.runFrame(px, au, 4096);
        // "right" on screen?
        bool found = false;
        const char* key = getenv("STOPWORD") ? getenv("STOPWORD") : "right";
        int kl = strlen(key);
        for (int i = 0x400; i < 0x7E8 - kl; i++) { int j = 0; while (j < kl && m.peek(i + j) == (key[j] - 'a' + 1)) j++; if (j == kl) found = true; }
        if (found) break;
    }
    size_t s = ring.size() > (size_t)keep ? ring.size() - keep : 0;
    for (size_t i = s; i < ring.size(); i++) fputs(ring[i].c_str(), stdout);
}
