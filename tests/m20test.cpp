// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Olivetti M20 tests: run it with discs, type at it, look at the screen.
//   m20test rom [-m model] [-a disc] [-b disc] [-h hard disc] [command ...]
// commands: a number (frames to run), @text to type ("|" is ENTER), =file.ppm,
// key:n, serial:text (arriving), sent, state (save and load it), out:file (save drive A), outh:file (the hard disc),
// print (what's been printed), pc
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include "../app/src/main/cpp/machines/m20/m20.h"
using namespace std;

static vector<uint8_t> file(const string& n) { ifstream f(n, ios::binary); return { istreambuf_iterator<char>(f), {} }; }
static void save(const string& n, const vector<uint8_t>& v) { ofstream f(n, ios::binary); f.write(reinterpret_cast<const char*>(v.data()), long(v.size())); }

int main(int argc, char** argv) {
    auto rom = file(argv[1]);
    M20 m(rom.data(), rom.size());
    vector<uint32_t> px(size_t(M20::W * M20::H));
    int16_t snd[2048]; string err; int beeps = 0;
    for (int i = 2; i < argc; i++) {
        string a = argv[i];
        if (a == "-m") m.setOption(OPT_MODEL, atoi(argv[++i]));
        else if (a == "-a" || a == "-b") { auto d = file(argv[++i]); if (!m.driveLoad(a == "-b", d.data(), d.size(), "img", err)) printf("%s\n", err.c_str()); }
        else if (a == "-h") { auto d = file(argv[++i]); if (!m.load(d.data(), d.size(), "hdd", true, err)) printf("%s\n", err.c_str()); }
        else if (a == "reset") m.reset();
        else if (a[0] == '@') { string t = a.substr(1); for (char& c : t) if (c == '|') c = '\r'; m.typeForTest(t); for (int n = 0; m.typing() && n < 20000; n++) m.runFrame(px.data(), snd, 2048); }
        else if (a[0] == '=') {
            m.runFrame(px.data(), snd, 2048);
            FILE* f = fopen(a.c_str() + 1, "wb"); fprintf(f, "P6 %d %d 255\n", M20::W, M20::H);
            for (uint32_t p : px) { fputc(int(p >> 16 & 255), f); fputc(int(p >> 8 & 255), f); fputc(int(p & 255), f); }
            fclose(f);
        }
        else if (a.rfind("key:", 0) == 0) { int k = atoi(a.c_str() + 4); m.setKey(k, true); m.setKey(k, false); }
        else if (a == "state") { auto s = m.saveState(); printf("state %zu bytes, %s\n", s.size(), m.loadState(s.data(), s.size()) ? "ok" : "BAD"); }
        else if (a.rfind("out:", 0) == 0) { printf("drive A changed: %d\n", m.driveModified(0)); save(a.substr(4), m.driveImage(0)); }
        else if (a.rfind("outb:", 0) == 0) { printf("drive B changed: %d\n", m.driveModified(1)); save(a.substr(5), m.driveImage(1)); }
        else if (a.rfind("outh:", 0) == 0) { printf("hard disc changed: %d\n", m.getOption(OPT_HD_MODIFIED)); save(a.substr(5), m.takeHardDisk()); }
        else if (a == "print") printf("[%s]\n", m.printer.text().c_str());
        else if (a.rfind("serial:", 0) == 0) { m.serial.enabled = true; for (char c : a.substr(7)) m.serial.toMachine.push_back(uint8_t(c == '|' ? '\r' : c)); }
        else if (a == "sent") { printf("sent [%s]\n", string(m.serial.toHost.begin(), m.serial.toHost.end()).c_str()); m.serial.toHost.clear(); }
        else if (a == "pc") { auto& c = m.cpuForTest(); printf("pc %06X fcw %04X halted %d; beeps %d;", c.pc, c.fcw, c.halted, beeps); for (int k = 0; k < 16; k++) printf(" %04X", c.r[k]); printf("\n"); }
        else for (int n = atoi(a.c_str()); n > 0; n--) { int c = m.runFrame(px.data(), snd, 2048); for (int k = 1; k < c; k++) if (snd[k] && !snd[k - 1]) beeps++; }
    }
    return 0;
}
