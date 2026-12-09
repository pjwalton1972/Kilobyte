// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// pettest: model N | file F ext | run N | type 'TEXT|' (| = RETURN) | key K | screen | png F | state | regs | loud | mem A N | snd
#include "../app/src/main/cpp/machines/pet/pet.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Pet::W * Pet::H]; static int16_t au[4096];

// key code for an ASCII character: graphics (N) keyboard, business (B) keyboard; +100 = needs shift
static int gkey(char c) {
    if (c >= 'A' && c <= 'Z') { const char* rows = "QETUO" "WRYIP" "ADGJL" "SFHK" "ZCBM" "XVN"; (void)rows; }
    static const struct { char c; int k; } t[] = {
        {'!',0},{'#',1},{'%',2},{'&',3},{'(',4},{'"',8},{'$',9},{'\'',10},{'\\',11},{')',12},
        {'Q',16},{'E',17},{'T',18},{'U',19},{'O',20},{'^',21},{'7',22},{'9',23},
        {'W',24},{'R',25},{'Y',26},{'I',27},{'P',28},{'8',30},{'/',31},
        {'A',32},{'D',33},{'G',34},{'J',35},{'L',36},{'4',38},{'6',39},
        {'S',40},{'F',41},{'H',42},{'K',43},{':',44},{'5',46},{'*',47},
        {'Z',48},{'C',49},{'B',50},{'M',51},{';',52},{'\n',53},{'1',54},{'3',55},
        {'X',56},{'V',57},{'N',58},{',',59},{'?',60},{'2',62},{'+',63},
        {'@',65},{']',66},{'>',68},{'0',70},{'-',71},
        {'[',73},{' ',74},{'<',75},{'.',78},{'=',79}};
    for (auto& e : t) if (e.c == c) return e.k;
    return -1;
}
static int bkey(char c) {
    static const struct { char c; int k; } t[] = {
        {'2',0},{'5',1},{'8',2},{'-',3},{'=',103},{'1',8},{'4',9},{'7',10},{'^',13},
        {'!',108},{'$',109},{'\'',110},{'"',100},{'%',101},{'(',102},
        {'S',17},{'F',18},{'H',19},{']',20},{'K',21},{';',22},{'+',122},
        {'A',24},{'D',25},{'G',26},{'J',27},{'\n',28},{'L',29},{'@',30},
        {'W',33},{'R',34},{'Y',35},{'\\',36},{'I',37},{'P',38},
        {'Q',40},{'E',41},{'T',42},{'U',43},{'O',45},{'[',46},
        {'C',49},{'B',50},{'.',51},{'>',151},
        {'Z',56},{'V',57},{'N',58},{',',59},{'<',159},{'0',60},
        {'X',65},{' ',66},{'M',67},{'/',70},{'?',170},
        {'3',73},{'#',173},{'6',74},{'&',174},{'9',75},{')',175},{':',77},{'*',177}};
    for (auto& e : t) if (e.c == c) return e.k;
    return -1;
}

int main(int argc, char** argv) {
    auto r = rd("roms/pet.rom");
    static Pet m(r.data(), r.size());
    int model = 4032;
    long loud = 0, samples = 0;
    auto runN = [&](int n) { for (int i = 0; i < n; i++) { int k = m.runFrame(px, au, 4096); samples += k; for (int q = 0; q < k; q++) if (abs(au[q]) > 300) loud++; } };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "model") { model = atoi(argv[++i]); m.setOption(OPT_MODEL, model); }
        else if (cmd == "file") { std::string f = argv[++i], ext = argv[++i]; auto d = rd(f); std::string err; if (!m.load(d.data(), d.size(), ext, true, err)) printf("load err %s\n", err.c_str()); }
        else if (cmd == "insert") { std::string f = argv[++i], ext = argv[++i]; auto d = rd(f); std::string err; if (!m.load(d.data(), d.size(), ext, false, err)) printf("load err %s\n", err.c_str()); }
        else if (cmd == "blank") { int k = atoi(argv[++i]); auto d = Pet::makeDisk(k, "BLANK"); std::string err; m.load(d.data(), d.size(), k == 0 ? "d64" : k == 1 ? "d80" : "d82", false, err); }
        else if (cmd == "tapeout") { auto t = m.tapeImage(); printf("tape %zu modified %d\n", t.size(), m.getOption(OPT_TAPE_MODIFIED)); FILE* f = fopen(argv[++i], "wb"); fwrite(t.data(), 1, t.size(), f); fclose(f); }
        else if (cmd == "run") { auto t0 = std::chrono::steady_clock::now(); int n = atoi(argv[++i]); runN(n); double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); fprintf(stderr, "%d frames in %.2fs (%.0f%% at %.1f Hz)\n", n, s, n / m.frameRate() / s * 100, m.frameRate()); }
        else if (cmd == "key") { int k = strtol(argv[++i], 0, 0); m.setKey(k, true); runN(4); m.setKey(k, false); runN(4); }
        else if (cmd == "type") {
            bool bus = model >= 8032;
            std::string t = argv[++i];
            for (char ch : t) {
                if (ch == '|') ch = '\n';
                int k = bus ? bkey(ch) : gkey(ch);
                if (k < 0) { printf("no key for %c\n", ch); continue; }
                bool sh = k >= 100; k %= 100;
                int shiftKey = bus ? 48 : 64;
                if (sh) m.setKey(shiftKey, true);
                m.setKey(k, true); runN(3); m.setKey(k, false); runN(3);
                if (sh) m.setKey(shiftKey, false);
                if (ch == '\n') runN(10);
            }
        }
        else if (cmd == "screen") {
            const uint8_t* v = m.videoRam();
            int cols = model >= 8032 ? 80 : 40;
            for (int y = 0; y < 25; y++) {
                std::string s;
                for (int x = 0; x < cols; x++) {
                    uint8_t c = v[y * cols + x] & 0x7F;
                    char o = c == 0 ? '@' : c < 27 ? char('A' + c - 1) : c < 0x20 ? "[\\]^_"[c - 27] : c < 0x40 ? char(c) : '#';
                    s += o;
                }
                while (!s.empty() && s.back() == ' ') s.pop_back();
                printf("|%s\n", s.c_str());
            }
        }
        else if (cmd == "loud") { printf("loud %ld of %ld\n", loud, samples); loud = samples = 0; }
        else if (cmd == "state") { auto st = m.saveState(); printf("state %zu reload %d\n", st.size(), m.loadState(st.data(), st.size())); }
        else if (cmd == "crtc") { for (int k = 0; k < 18; k++) printf("R%d=%d ", k, m.crtcForTest()[k]); printf("\n"); }
        else if (cmd == "regs") printf("pc %04X %s status %s\n", m.pcForTest(), m.is6809() ? "6809" : "6502", std::string(m.driveForTest().statusBuf.begin(), m.driveForTest().statusBuf.end()).c_str());
        else if (cmd == "mem") { uint32_t a = strtoul(argv[++i], 0, 16); int n = atoi(argv[++i]); for (int q = 0; q < n; q++) { printf("%02X ", m.peek(uint16_t(a + q))); if (q % 16 == 15) printf("\n"); } printf("\n"); }
        else if (cmd == "savedisk") { std::string f = argv[++i]; auto d = m.diskImage(); FILE* o = fopen(f.c_str(), "wb"); fwrite(d.data(), 1, d.size(), o); fclose(o); printf("disk %zu bytes modified %d\n", d.size(), m.getOption(OPT_DISK_MODIFIED)); }
        else if (cmd == "png") { std::string f = argv[++i]; int a[4]; m.displayArea(a); FILE* o = fopen("/tmp/_p.ppm", "wb"); fprintf(o, "P6 %d %d 255\n", a[2], a[3]); for (int y = 0; y < a[3]; y++) for (int x = 0; x < a[2]; x++) { uint32_t p = px[y * Pet::W + x]; fputc((p >> 16) & 255, o); fputc((p >> 8) & 255, o); fputc(p & 255, o); } fclose(o);
            int h = int(a[3] / m.pixelAspect() * a[2] / a[2]); (void)h;
            char cc[300]; snprintf(cc, sizeof cc, "python3 -c \"from PIL import Image; im=Image.open('/tmp/_p.ppm'); im.resize((640,%d)).save('%s')\"", int(640 * 3 / 4), f.c_str()); if (system(cc)) {} }
    }
}
