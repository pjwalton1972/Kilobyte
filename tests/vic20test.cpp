// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// vic20test: script runner for the VIC-20.  args: commands
//   file F | run N | type TEXT | key K N | shot F | joy B N | mem K | status
#include "../app/src/main/cpp/machines/vic20/vic20.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
static uint32_t px[Vic20::W * Vic20::H]; static int16_t au[4096];
static long energy = 0;
int main(int argc, char** argv) {
    std::string R = "roms/";
    auto r = rd(R + "vic20-basic.rom"), k = rd(R + "vic20-kernal.rom"), c = rd(R + "vic20-chargen.rom"), d = rd(R + "c64-1541.rom");
    r.insert(r.end(), k.begin(), k.end()); r.insert(r.end(), c.begin(), c.end()); if (!getenv("NODRIVE")) { r.insert(r.end(), d.begin(), d.end()); auto kn = rd(R + "vic20-kernal-ntsc.rom"); r.insert(r.end(), kn.begin(), kn.end()); }
    Vic20 m(r.data(), r.size());
    auto runN = [&](int n) { for (int f = 0; f < n; f++) { int s = m.runFrame(px, au, 4096); for (int j = 0; j < s; j++) energy += au[j] < 0 ? -au[j] : au[j]; } };
    for (int i = 1; i < argc; i++) {
        std::string cmd = argv[i];
        if (cmd == "file") { auto f = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1); for (auto& ch : ext) ch = tolower(ch); if (!m.load(f.data(), f.size(), ext, true, err)) printf("load error: %s\n", err.c_str()); }
        else if (cmd == "insert") { auto f = rd(argv[++i]); std::string err, p(argv[i]); std::string ext = p.substr(p.rfind('.') + 1); m.load(f.data(), f.size(), ext, false, err); }
        else if (cmd == "run") runN(atoi(argv[++i]));
        else if (cmd == "ntsc") m.setOption(OPT_VIDEO, atoi(argv[++i]));
        else if (cmd == "mem") m.setOption(OPT_MODEL, atoi(argv[++i]));
        else if (cmd == "key") { int kk = atoi(argv[++i]); m.setKey(kk, true); runN(atoi(argv[++i])); m.setKey(kk, false); }
        else if (cmd == "hold") { m.setJoystick(atoi(argv[++i])); }
        else if (cmd == "joy") { int b = atoi(argv[++i]); m.setJoystick(b); runN(atoi(argv[++i])); m.setJoystick(0); }
        else if (cmd == "type") {
            std::string t = argv[++i];
            for (char ch : t) { if (ch == '|') ch = 13; uint8_t n = m.peek(0xC6); m.poke(0x277 + n, ch); m.poke(0xC6, n + 1); runN(3); }
        }
        else if (cmd == "shot") {
            FILE* f = fopen(argv[++i], "wb"); fprintf(f, "P6 %d %d 255\n", Vic20::W, Vic20::H);
            for (int q = 0; q < Vic20::W * Vic20::H; q++) { uint8_t b[3] = {uint8_t(px[q] >> 16), uint8_t(px[q] >> 8), uint8_t(px[q])}; fwrite(b, 1, 3, f); }
            fclose(f);
        }
        else if (cmd == "iec") {
            int n = atoi(argv[++i]); int last = -1;
            for (int q = 0; q < n; q++) {
                m.stepForTest(); int st = m.iecForTest();
                if (st != last) { printf("%10llu pc=%04X dpc=%04X atn=%d clk=%d data=%d | drv clk=%d data=%d\n", (unsigned long long)m.cyclesForTest(), m.pcForTest(), m.driveForTest()->cpu.PC, st & 1, (st >> 1) & 1, (st >> 2) & 1, (st >> 3) & 1, (st >> 4) & 1); last = st; }
            }
        }
        else if (cmd == "drv") { auto* d = m.driveForTest(); printf("drive pc=%04X P=%02X irq=%d 180D=%02X 180E=%02X 180C=%02X\n", d->cpu.PC, d->cpu.P, d->cpu.irqLine, d->read(0x180D), d->read(0x180E), d->read(0x180C)); }
        else if (cmd == "regs") { for (int q = 0; q < 16; q++) printf("%02X ", m.peek(0x9000 + q)); printf("\n"); }
        else if (cmd == "peek") { int a = strtol(argv[++i], 0, 0); for (int q = 0; q < 16; q++) printf("%02X ", m.peek(a + q)); printf("\n"); }
        else if (cmd == "tapeout") { auto t = m.tapeImage(); printf("tape %zu modified %d\n", t.size(), m.getOption(OPT_TAPE_MODIFIED)); FILE* f = fopen(argv[++i], "wb"); fwrite(t.data(), 1, t.size(), f); fclose(f); }
        else if (cmd == "serial") { m.serial.enabled = true; }
        else if (cmd == "rx") { for (char ch : std::string(argv[++i])) m.serial.toMachine.push_back(ch == '~' ? '\r' : ch); }
        else if (cmd == "tx") { printf("tx:"); for (auto b : m.serial.toHost) printf(" %02X", b); printf("\n"); m.serial.toHost.clear(); }
        else if (cmd == "status") { printf("pc=%04X mem=%d audio=%ld busy=%d\n", m.pcForTest(), m.getOption(OPT_MODEL), energy, m.getOption(OPT_DRIVE_BUSY)); energy = 0; }
    }
}
