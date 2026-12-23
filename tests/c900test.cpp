// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Commodore 900 tests: run it with a hard disc, type at it, look at the screen.
//   c900test rom [-m model] [-h hard disc] [-a floppy] [-b floppy] [command ...]
// commands: a number (frames to run), @text to type ("\n" is RETURN), =file.ppm, text, key:n,
// mouse:dx,dy,buttons, serial:text (arriving), sent, state (save and load it), out:file (save
// drive A), outh:file (the hard disc), print (what's been printed), pc
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include "../app/src/main/cpp/machines/c900/c900.h"
using namespace std;

static vector<uint8_t> file(const string& n) { ifstream f(n, ios::binary); return { istreambuf_iterator<char>(f), {} }; }
static void save(const string& n, const vector<uint8_t>& v) { ofstream f(n, ios::binary); f.write(reinterpret_cast<const char*>(v.data()), long(v.size())); }
static string lines(string t) { for (size_t i; (i = t.find("\\n")) != string::npos;) t.replace(i, 2, "\r"); return t; }

int main(int argc, char** argv) {
    auto rom = file(argv[1]);
    static C900 m(rom.data(), rom.size());
    vector<uint32_t> px(size_t(C900::W1 * C900::H1));
    int16_t snd[2048]; string err;
    auto run = [&](int n) { while (n-- > 0) m.runFrame(px.data(), snd, 2048); };
    for (int i = 2; i < argc; i++) {
        string a = argv[i];
        if (a == "-m") m.setOption(OPT_MODEL, atoi(argv[++i]));
        else if (a == "-h") { auto d = file(argv[++i]); if (!m.load(d.data(), d.size(), "hdd", true, err)) printf("%s\n", err.c_str()); }
        else if (a == "-a" || a == "-b") { auto d = file(argv[++i]); if (!m.driveLoad(a == "-b", d.data(), d.size(), "img", err)) printf("%s\n", err.c_str()); }
        else if (a == "reset") m.reset();
        else if (a[0] == '@') { m.typeForTest(lines(a.substr(1))); for (int n = 0; m.typing() && n < 20000; n++) run(1); }
        else if (a[0] == '=') {
            run(1);
            FILE* f = fopen(a.c_str() + 1, "wb"); fprintf(f, "P6 %d %d 255\n", m.width(), m.height());
            for (int k = 0; k < m.width() * m.height(); k++) { fputc(int(px[size_t(k)] >> 16 & 255), f); fputc(int(px[size_t(k)] >> 8 & 255), f); fputc(int(px[size_t(k)] & 255), f); }
            fclose(f);
        }
        else if (a == "text") printf("%s", m.textForTest().c_str());
        else if (a.rfind("key:", 0) == 0) { int k = atoi(a.c_str() + 4); m.setKey(k, true); run(4); m.setKey(k, false); }
        else if (a.rfind("mouse:", 0) == 0) { int x = 0, y = 0, b = 0; sscanf(a.c_str() + 6, "%d,%d,%d", &x, &y, &b); m.setMouse(x, y, b); run(10); }
        else if (a.rfind("serial:", 0) == 0) { m.serial.enabled = true; for (char c : lines(a.substr(7))) m.serial.toMachine.push_back(uint8_t(c)); }
        else if (a == "sent") { printf("sent [%s]\n", string(m.serial.toHost.begin(), m.serial.toHost.end()).c_str()); m.serial.toHost.clear(); }
        else if (a == "state") { auto s = m.saveState(); printf("state %zu bytes, %s\n", s.size(), m.loadState(s.data(), s.size()) ? "ok" : "BAD"); }
        else if (a.rfind("out:", 0) == 0) { printf("drive A changed: %d\n", m.driveModified(0)); save(a.substr(4), m.driveImage(0)); }
        else if (a.rfind("outh:", 0) == 0) { printf("hard disc changed: %d\n", m.getOption(OPT_HD_MODIFIED)); save(a.substr(5), m.takeHardDisk()); }
        else if (a == "print") printf("[%s]\n", m.printer.text().c_str());
        else if (a == "pc") { auto& c = m.cpuForTest(); printf("pc %06X fcw %04X halted %d;", c.pc, c.fcw, c.halted); for (int k = 0; k < 16; k++) printf(" %04X", c.r[k]); printf("\n"); }
        else run(atoi(a.c_str()));
    }
    return 0;
}
