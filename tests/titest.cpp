// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// titest: model N | file F | run N | key K | down K | up K | joy B | png F | regs | trace N | until PC | hist N | mem A N | state
#include "../app/src/main/cpp/machines/ti99/ti99.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Ti99::W * Ti99::H]; static int16_t au[4096];
int main(int argc, char** argv) {
    auto r = rd("roms/ti99.rom"); { auto x = rd("roms/ti99-rs232.rom"); r.insert(r.end(), x.begin(), x.end()); }
    static Ti99 m(r.data(), r.size());
    long loud = 0, samples = 0;
    auto runN = [&](int n) { for (int i = 0; i < n; i++) { int k = m.runFrame(px, au, 4096); samples += k; for (int q = 0; q < k; q++) if (abs(au[q]) > 300) loud++; } };
    auto& c = m.cpuForTest();
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "model") m.setOption(OPT_MODEL, atoi(argv[++i]));
        else if (cmd == "file") { std::string f = argv[++i], ext = argv[++i]; auto d = rd(f); std::string err; if (!m.load(d.data(), d.size(), ext, true, err)) printf("load err %s\n", err.c_str()); }
        else if (cmd == "run") { auto t0 = std::chrono::steady_clock::now(); int n = atoi(argv[++i]); runN(n); double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); fprintf(stderr, "%d frames in %.2fs (%.0f%%)\n", n, s, n / 60.0 / s * 100); }
        else if (cmd == "serial") { m.serial.enabled = true; }
        else if (cmd == "rx") { for (char ch : std::string(argv[++i])) m.serial.toMachine.push_back(ch == '~' ? '\r' : ch); }
        else if (cmd == "tx") { printf("tx:"); for (auto b : m.serial.toHost) printf(" %02X", b); printf("\n"); m.serial.toHost.clear(); }
        else if (cmd == "key") { int k = strtol(argv[++i], 0, 0); m.setKey(k, true); runN(6); m.setKey(k, false); runN(6); }
        else if (cmd == "down") m.setKey(strtol(argv[++i], 0, 0), true);
        else if (cmd == "up") m.setKey(strtol(argv[++i], 0, 0), false);
        else if (cmd == "joy") m.setJoystick(uint8_t(strtol(argv[++i], 0, 0)));
        else if (cmd == "type") {
            // 4A matrix: letters/digits/punctuation; uppercase via Alpha Lock
            static const char* cols[6] = {"= \n", ".LO92SWX", ",KI83DEC", "MJU74FRV", "NHY65GTB", "/;P01AQZ"};
            std::string t = argv[++i];
            for (size_t q = 0; q < t.size(); q++) {
                char ch = t[q]; bool shift = false;
                if (ch == '|') ch = '\n';
                const char* sh = "+@\"$(";  // shifted: + on =, " on P etc handled below
                (void)sh;
                if (ch == '"') { ch = 'P'; m.setKey(4, true); }   // FCTN-P = "
                if (ch == '+') { ch = '='; shift = true; }
                if (ch == '_') { ch = 'U'; m.setKey(4, true); }
                if (ch == '*') { ch = '8'; shift = true; }
                if (ch == '#') { ch = '3'; shift = true; }
                if (ch == '$') { ch = '4'; shift = true; }
                if (ch == ':') { ch = ';'; shift = true; }
                int code = -1;
                for (int cc = 0; cc < 6 && code < 0; cc++) for (int b = 0; cols[cc][b]; b++) if (cols[cc][b] == ch) { code = cc * 8 + b; break; }
                if (ch == '\n') code = 2; if (ch == ' ') code = 1; if (ch == '=') code = 0;
                if (code < 0) continue;
                if (shift) m.setKey(5, true);
                m.setKey(code, true); runN(4); m.setKey(code, false); runN(4); if (code == 2) runN(40);
                if (shift) m.setKey(5, false);
                m.setKey(4, false);
            }
        }
        else if (cmd == "loud") printf("loud %ld of %ld\n", loud, samples);
        else if (cmd == "state") { auto st = m.saveState(); printf("state %zu reload %d\n", st.size(), m.loadState(st.data(), st.size())); }
        else if (cmd == "regs") { printf("%s\n", m.debugInfo().c_str()); for (int k = 0; k < 16; k++) printf("R%d=%04X ", k, m.peek16(uint16_t(c.wp + 2 * k))); printf("\n"); }
        else if (cmd == "trace") { int n = atoi(argv[++i]); for (int k = 0; k < n; k++) { printf("%04X %04X st=%04X R0=%04X R1=%04X R2=%04X R12=%04X\n", c.pc, m.peek16(c.pc), c.st, m.peek16(c.wp), m.peek16(c.wp+2), m.peek16(c.wp+4), m.peek16(c.wp+24)); m.runCycles(1); } }
        else if (cmd == "until") { uint32_t a = strtoul(argv[++i], 0, 16); long k = 0; while (c.pc != a && k < 100000000) { m.runCycles(1); k++; } printf("after %ld: %s\n", k, m.debugInfo().c_str()); }
        else if (cmd == "hist") { long n = atol(argv[++i]); uint16_t h[64] = {}; int hp = 0; for (long k = 0; k < n; k++) { if (!hp || h[(hp - 1) % 64] != c.pc) h[hp++ % 64] = c.pc; m.runCycles(1); } for (int q = 0; q < 64; q++) printf("%04X ", h[(hp + q) % 64]); printf("\n"); }
        else if (cmd == "mem") { uint32_t a = strtoul(argv[++i], 0, 16); int n = atoi(argv[++i]); for (int q = 0; q < n; q += 2) { uint16_t w = m.peek16(uint16_t(a + q)); printf("%02X %02X ", w >> 8, w & 255); if (q % 16 == 14) printf("\n"); } printf("\n"); }
        else if (cmd == "png") { std::string f = argv[++i]; FILE* o = fopen("/tmp/_t.ppm", "wb"); fprintf(o, "P6 %d %d 255\n", Ti99::W, Ti99::H); for (int k = 0; k < Ti99::W * Ti99::H; k++) { fputc((px[k] >> 16) & 255, o); fputc((px[k] >> 8) & 255, o); fputc(px[k] & 255, o); } fclose(o); std::string cc = "python3 -c \"from PIL import Image; im=Image.open('/tmp/_t.ppm'); im.resize((544,480)).save('" + f + "')\""; if (system(cc.c_str())) {} }
    }
}
