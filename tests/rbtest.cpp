// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// rbtest: file F ext | insert F ext | run N | key K | type 'TEXT|' | screen | png F | regs | state
#include "../app/src/main/cpp/machines/rainbow/rainbow.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Rainbow::W * Rainbow::H]; static int16_t au[4096];
static int lk(char c, bool& sh) {
    sh = false;
    const char* row1 = "1234567890"; const int c1[] = {0xC0,0xC5,0xCB,0xD0,0xD6,0xDB,0xE0,0xE5,0xEA,0xEF};
    const char* sh1 = "!@#$%^&*()"; 
    for (int i = 0; i < 10; i++) { if (c == row1[i]) return c1[i]; if (c == sh1[i]) { sh = true; return c1[i]; } }
    static const struct { char c; int k; } t[] = {{'q',0xC1},{'a',0xC2},{'z',0xC3},{'w',0xC6},{'s',0xC7},{'x',0xC8},{'e',0xCC},{'d',0xCD},{'c',0xCE},
      {'r',0xD1},{'f',0xD2},{'v',0xD3},{' ',0xD4},{'t',0xD7},{'g',0xD8},{'b',0xD9},{'y',0xDC},{'h',0xDD},{'n',0xDE},{'u',0xE1},{'j',0xE2},{'m',0xE3},
      {'i',0xE6},{'k',0xE7},{',',0xE8},{'o',0xEB},{'l',0xEC},{'.',0xED},{'p',0xF0},{';',0xF2},{'/',0xF3},{'=',0xF5},{']',0xF6},{'\\',0xF7},{'-',0xF9},{'[',0xFA},{'\'',0xFB},{'\n',0xBD}};
    char lc = c;
    if (c >= 'A' && c <= 'Z') { lc = char(c + 32); sh = true; }
    if (c == ':') { lc = ';'; sh = true; } if (c == '"') { lc = '\''; sh = true; } if (c == '+') { lc = '='; sh = true; } if (c == '?') { lc = '/'; sh = true; } if (c == '_') { lc = '-'; sh = true; } if (c == '<') { lc = ','; sh = true; } if (c == '>') { lc = '.'; sh = true; }
    for (auto& e : t) if (e.c == lc) return e.k;
    return -1;
}
int main(int argc, char** argv) {
    auto r = rd("roms/rainbow.rom");
    static Rainbow m(r.data(), r.size());
    auto runN = [&](int n) { for (int i = 0; i < n; i++) m.runFrame(px, au, 4096); };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "file" || cmd == "insert") { std::string f = argv[++i], ext = argv[++i]; auto d = rd(f); std::string err; if (!m.load(d.data(), d.size(), ext, cmd == "file", err)) printf("load err %s\n", err.c_str()); }
        else if (cmd == "run") { auto t0 = std::chrono::steady_clock::now(); int n = atoi(argv[++i]); runN(n); double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); fprintf(stderr, "%d frames in %.2fs (%.0f%%)\n", n, s, n / 60.0 / s * 100); }
        else if (cmd == "key") { int k = strtol(argv[++i], 0, 0); m.setKey(k, true); runN(5); m.setKey(k, false); runN(5); }
        else if (cmd == "type") { std::string t = argv[++i]; for (char ch : t) { if (ch == '|') ch = '\n'; bool sh; int k = lk(ch, sh); if (k < 0) continue; if (sh) m.setKey(0xAE, true); m.setKey(k, true); runN(4); m.setKey(k, false); if (sh) m.setKey(0xAE, false); runN(4); } }
        else if (cmd == "screen") printf("%s", m.screenText().c_str());
        else if (cmd == "regs") printf("8088 %05X  z80 %04X %s\n", m.pcForTest(), m.z80PcForTest(), m.z80Running() ? "running" : "halted");
        else if (cmd == "until") { uint32_t a = strtoul(argv[++i], 0, 16); long k = 0; while (m.pcForTest() != a && k < 50000000) { m.runCyclesForTest(1); k++; } printf("until %05X after %ld cycles %llu\n", m.pcForTest(), k, (unsigned long long)m.cyclesForTest()); }
        else if (cmd == "brk") { uint32_t a = strtoul(argv[++i], 0, 16); long frames = atol(argv[++i]); long k = 0, total = frames * 80000;
            uint32_t last = 0;
            while (k < total) { uint32_t pc = m.pcForTest(); if (pc == a && last != a) printf("hit %05X AX=%04X DX=%04X SI=%04X ret=%04X %04X\n", a, m.regForTest(0), m.regForTest(2), m.regForTest(6), m.stackForTest(0), m.stackForTest(1)); last = pc; m.runCyclesForTest(1); k += 4; } }
        else if (cmd == "brktext") { std::string t = argv[++i]; long k = 0; while (k < 400000000L) { m.runCyclesForTest(1); k++; if (k % 200 == 0 && m.screenText().find(t) != std::string::npos) break; }
            printf("text at %05X:", m.pcForTest()); for (int q = 0; q < 16; q++) printf(" %04X", m.stackForTest(q)); printf("\n"); }
        else if (cmd == "dltrace") { int lim = atoi(argv[++i]); long k = 0; int n = 0; uint16_t last = m.regForTest(2); uint32_t prev = m.pcForTest();
            while (k < 100000000L && n < lim) { prev = m.pcForTest(); m.runCyclesForTest(1); k++; uint16_t d = m.regForTest(2); if ((d & 0xFF) != (last & 0xFF)) { printf("DL %02X->%02X at %05X\n", last & 0xFF, d & 0xFF, prev); n++; } last = d; } }
        else if (cmd == "ram") m.setOption(OPT_MODEL, atoi(argv[++i]));
        else if (cmd == "nvram") { std::string f = argv[++i]; FILE* o = fopen(f.c_str(), "wb"); fwrite(m.nvramForTest(), 1, 256, o); fclose(o); }
        else if (cmd == "mem") { uint32_t a = strtoul(argv[++i], 0, 16); int n = atoi(argv[++i]); for (int q = 0; q < n; q++) { printf("%02X ", m.read(a + q)); if (q % 16 == 15) printf("\n"); } printf("\n"); }
        else if (cmd == "state") { auto st = m.saveState(); printf("state %zu reload %d\n", st.size(), m.loadState(st.data(), st.size())); }
        else if (cmd == "png") { std::string f = argv[++i]; int a[4]; m.displayArea(a); FILE* o = fopen("/tmp/_r.ppm", "wb"); fprintf(o, "P6 %d %d 255\n", a[2], a[3]); for (int y = 0; y < a[3]; y++) for (int x = 0; x < a[2]; x++) { uint32_t p = px[y * Rainbow::W + x]; fputc((p >> 16) & 255, o); fputc((p >> 8) & 255, o); fputc(p & 255, o); } fclose(o);
            char cc[300]; snprintf(cc, sizeof cc, "python3 -c \"from PIL import Image; im=Image.open('/tmp/_r.ppm'); im.resize((%d,%d)).save('%s')\"", a[2], a[3] * 2, f.c_str()); if (system(cc)) {} }
    }
}
