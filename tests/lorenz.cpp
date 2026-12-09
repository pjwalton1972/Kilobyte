// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs Wolfgang Lorenz's C64 test suite (public domain).
// usage: lorenz <suite bin dir> [first test] [max tests]
#include "../app/src/main/cpp/machines/c64/c64.h"
#include <cstdio>
#include <string>
#include <vector>
#include <dirent.h>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) return v; fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[C64::W * C64::H]; static int16_t au[4096];
static std::string screen(C64& m) {
    std::string out;
    for (int row = 0; row < 25; row++) {
        std::string s;
        for (int col = 0; col < 40; col++) {
            uint8_t ch = m.peek(0x400 + row * 40 + col) & 0x7F;
            char c = ch == 0 ? '@' : ch < 27 ? char('a' + ch - 1) : ch < 32 ? '?' : ch < 64 ? char(ch) : '.';
            s += c;
        }
        while (!s.empty() && s.back() == ' ') s.pop_back();
        if (!s.empty()) out += "  |" + s + "\n";
    }
    return out;
}
int main(int argc, char** argv) {
    std::string dir = argv[1];
    std::string first = argc > 2 ? argv[2] : " start";
    int maxTests = argc > 3 ? atoi(argv[3]) : 1000;
    std::string R = "roms/";
    auto r = rd(R + "c64-basic.rom"), k = rd(R + "c64-kernal.rom"), c = rd(R + "c64-chargen.rom");
    r.insert(r.end(), k.begin(), k.end()); r.insert(r.end(), c.begin(), c.end());
    C64 m(r.data(), r.size());
    DIR* d = opendir(dir.c_str());
    while (dirent* e = readdir(d)) {
        std::string n = e->d_name; if (n[0] == '.' && n != " start") continue;
        auto data = rd(dir + "/" + n);
        std::string up; for (char ch : n) up += toupper(ch);
        while (!up.empty() && up[0] == ' ') up.erase(0, 1);
        m.addFileForTest(up, data);
    }
    closedir(d);
    auto prg = rd(dir + "/" + first);
    std::string err;
    m.load(prg.data(), prg.size(), "prg", true, err);
    m.addFileForTest("X", {0x01, 0x08});   // load() replaced the file list: re-add all
    d = opendir(dir.c_str());
    while (dirent* e = readdir(d)) {
        std::string n = e->d_name; if (n == "." || n == "..") continue;
        auto data = rd(dir + "/" + n);
        std::string up; for (char ch : n) up += toupper(ch);
        while (!up.empty() && up[0] == ' ') up.erase(0, 1);
        m.addFileForTest(up, data);
    }
    closedir(d);
    std::string cur = first; int tests = 0, fails = 0; int frames = 0, stuck = 0;
    std::vector<std::string> failed;
    while (tests < maxTests) {
        if (m.lastLoadForTest.empty()) m.poke(0xBA, 8);
        m.runFrame(px, au, 4096); frames++;
        if (!m.lastLoadForTest.empty() && m.lastLoadForTest != cur) {
            printf("%-12s ok  (%d frames)\n", cur.c_str(), frames); fflush(stdout);
            cur = m.lastLoadForTest; frames = 0; tests++;
            if (cur == "TRAP1") {}
        }
        uint16_t pc = m.pcForTest();
        bool waiting = pc >= 0xA000;
        stuck = waiting ? stuck + 1 : 0;
        if (stuck > 300) {
            printf("%-12s FAIL\n%s", cur.c_str(), screen(m).c_str()); fflush(stdout);
            failed.push_back(cur); fails++;
            if (fails > 40) break;
            m.setKey(60, true); for (int i = 0; i < 5; i++) m.runFrame(px, au, 4096); m.setKey(60, false);
            stuck = 0; frames = 0;
        }
        if (frames > (getenv("TMO") ? atoi(getenv("TMO")) : 200000)) { printf("%-12s TIMEOUT pc=%04X\n%s", cur.c_str(), m.pcForTest(), screen(m).c_str()); break; }
        if (cur == "FINISH" || cur == "TRAP1" && maxTests < 0) break;
    }
    printf("failed:"); for (auto& f : failed) printf(" %s", f.c_str()); printf("\n");
}
