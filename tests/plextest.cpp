// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// plextest: hd F | run N | type TEXT | text | png F | regs | state | peek A
#include "../app/src/main/cpp/machines/plexus/plexus.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Plexus::W * Plexus::H]; static int16_t au[4096];
int main(int argc, char** argv) {
    auto r = rd("roms/plexus-u17.rom");
    auto b = rd("roms/plexus-u15.rom"); r.insert(r.end(), b.begin(), b.end());
    auto fnt = rd("roms/cga-font.rom"); r.insert(r.end(), fnt.begin(), fnt.end());
    static Plexus m(r.data(), r.size());
    auto runN = [&](int n) { for (int i = 0; i < n; i++) m.runFrame(px, au, 4096); };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "hd") { auto d = rd(argv[++i]); std::string err; if (!m.load(d.data(), d.size(), "img", false, err)) printf("hd err %s\n", err.c_str()); }
        else if (cmd == "run") { auto t0 = std::chrono::steady_clock::now(); int n = atoi(argv[++i]); runN(n); double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); fprintf(stderr, "%d frames in %.2fs (%.0f%%)\n", n, s, n / 60.0 / s * 100); }
        else if (cmd == "type") { std::string s = argv[++i]; for (auto& c : s) if (c == '|') c = '\r'; m.typeForTest(s); runN(int(s.size()) * 2 + 30); }
        else if (cmd == "text") printf("%s", m.screenText().c_str());
        else if (cmd == "regs") { for (int c = 0; c < 2; c++) { auto& p = m.cpuForTest(c); printf("CPU%d PC=%06X SR=%04X SP=%08X D0=%08X A0=%08X %s%s\n", c, p.pc, p.sr, p.a[7], p.d[0], p.a[0], p.stopped ? "stopped " : "", p.halted ? "HALTED" : ""); } }
        else if (cmd == "trace") { int c = atoi(argv[++i]), n = atoi(argv[++i]); for (int k = 0; k < n; k++) { auto& p = m.cpuForTest(c); printf("%06X SR=%04X D0=%08X D1=%08X A0=%08X A7=%08X\n", p.pc, p.sr, p.d[0], p.d[1], p.a[0], p.a[7]); m.stepForTest(c); } }
        else if (cmd == "attach") printf("attach %d\n", m.attachHardDiskFile(argv[++i]));
        else if (cmd == "flush") printf("flush %d modified %d\n", m.flushHardDiskFile(argv[++i]), m.getOption(OPT_HD_MODIFIED));
        else if (cmd == "state") { auto s = m.saveState(); printf("state %zu, reload %d\n", s.size(), m.loadState(s.data(), s.size())); }
        else if (cmd == "png") { std::string f = argv[++i]; FILE* o = fopen("/tmp/_p.ppm", "wb"); fprintf(o, "P6 %d %d 255\n", Plexus::W, Plexus::H); for (int k = 0; k < Plexus::W * Plexus::H; k++) { fputc((px[k] >> 16) & 255, o); fputc((px[k] >> 8) & 255, o); fputc(px[k] & 255, o); } fclose(o); std::string c = "python3 -c \"from PIL import Image; im=Image.open('/tmp/_p.ppm'); im.save('" + f + "')\""; if (system(c.c_str())) {} }
    }
}
