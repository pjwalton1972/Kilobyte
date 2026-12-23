// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Torch Triple X test harness: triplextest [hd file] [floppy file] [run N] [key N] [type TEXT] [mouse DX DY B] [shot F.ppm] [trace io|mmu]...
#include "../app/src/main/cpp/machines/triplex/triplex.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
static std::vector<uint8_t> rd(const std::string& p) {
    std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); return v; }
    uint8_t b[65536]; size_t n; while ((n = fread(b, 1, sizeof b, f))) v.insert(v.end(), b, b + n); fclose(f); return v;
}
int main(int c, char** v) {
    auto rom = rd(getenv("TRIPLEXROM") ? getenv("TRIPLEXROM") : "../app/src/personal/assets/roms/triplex.rom");
    auto m = std::make_unique<Triplex>(rom.data(), rom.size());
    std::vector<uint32_t> px(size_t(Triplex::W * Triplex::H));
    int16_t au[2000];
    std::string err;
    int loud = 0;
    auto run = [&](int n) { while (n-- > 0) { int k = m->runFrame(px.data(), au, 2000); for (int i = 0; i < k; i++) loud += abs(au[i]) > 1000; } };
    static const char* PLAIN = "\0\0331234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0\0\0 ";
    static const char* SHIFTED = "\0\0!@#$%^&*()_+\0\0QWERTYUIOP{}\0\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0\0\0\0";
    for (int i = 1; i < c; i++) {
        std::string o = v[i], a = i + 1 < c ? v[i + 1] : "";
        if (o == "hd") { printf("hd %d\n", m->attachHardDiskFile(a)); i++; }
        else if (o == "floppy") { auto d = rd(a); if (!m->driveLoad(0, d.data(), d.size(), a.substr(a.rfind('.') + 1), err)) printf("%s\n", err.c_str()); i++; }
        else if (o == "run") { auto t = std::chrono::steady_clock::now(); int n = atoi(a.c_str()); run(n); double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(); fprintf(stderr, "%d frames in %.1fs\n", n, s); i++; }
        else if (o == "trace") { m->traceIo = a == "io" || a == "all"; m->traceMmu = a == "mmu" || a == "all"; i++; }
        else if (o == "key") { int k = atoi(a.c_str()); m->setKey(k, true); run(5); m->setKey(k, false); run(5); i++; }
        else if (o == "type") {
            for (char ch : a) {
                if (ch == '\n') ch = '\r';
                for (int k = 1; k < 59; k++) {
                    bool s = SHIFTED[k] && SHIFTED[k] == ch;
                    if (PLAIN[k] != ch && !s) continue;
                    if (s) { m->setKey(42, true); run(1); }
                    m->setKey(k, true); run(3); m->setKey(k, false); run(1);
                    if (s) { m->setKey(42, false); run(1); }
                    run(ch == '\r' ? 10 : 1);
                    break;
                }
            }
            i++;
        }
        else if (o == "mouse") { int dx = atoi(a.c_str()), dy = atoi(v[i + 2]), b = atoi(v[i + 3]); m->setMouse(dx, dy, b); for (int k = 0; k < 20; k++) { run(1); m->setMouse(0, 0, b); } i += 3; }
        else if (o == "regs") { auto& p = m->cpuForTest(); auto& s = m->spForTest(); printf("68010 pc %06X sr %04X stopped %d halted %d ssp %06X usp %06X vbr %06X | 6303 pc %04X sp %04X cc %02X error %02X\n", p.pc, p.sr, p.stopped, p.halted, p.getSSP(), p.getUSP(), p.vbr, s.pc, s.sp, s.cc, s.ramForTest(0xB9)); }
        else if (o == "box") { int at = int(strtol(a.c_str(), nullptr, 16)); for (int k = 0; k < 32; k++) printf("%02X%s", m->vramForTest(at + k), k % 16 == 15 ? "\n" : " "); m->mouseForTest(); i++; }
        else if (o == "loud") { printf("%d loud samples\n", loud); loud = 0; }
        else if (o == "serial") { m->serial.enabled = m->serial.carrier = true; for (char ch : a) m->serial.toMachine.push_back(uint8_t(ch)); i++; }
        else if (o == "sent") { printf("sent [%s]\n", std::string(m->serial.toHost.begin(), m->serial.toHost.end()).c_str()); }
        else if (o == "cmos") { for (uint8_t b : m->nonVolatile()) printf("%02X ", b); printf("\n"); }
        else if (o == "dclick") { for (int k = 0; k < 4; k++) { m->setMouse(0, 0, k & 1 ? 0 : 1); run(5); } }
        else if (o == "savestate") { auto s = m->saveState(); FILE* f = fopen(a.c_str(), "wb"); fwrite(s.data(), 1, s.size(), f); fclose(f); i++; }
        else if (o == "loadstate") { auto s = rd(a); printf("load state %d\n", m->loadState(s.data(), s.size())); i++; }
        else if (o == "state") { auto s = m->saveState(); printf("state %zu, %d\n", s.size(), m->loadState(s.data(), s.size())); }
        else if (o == "flush") { printf("flush %d\n", m->flushHardDiskFile(a)); i++; }
        else if (o == "vram") { FILE* f = fopen(a.c_str(), "wb"); for (int k = 0; k < 65536; k++) fputc(m->vramForTest(k), f); fclose(f); i++; }
        else if (o == "ram") { FILE* f = fopen(a.c_str(), "wb"); fwrite(m->ramForTest().data(), 1, m->ramForTest().size(), f); fclose(f); i++; }
        else if (o == "shot") { FILE* f = fopen(a.c_str(), "wb"); fprintf(f, "P6 %d %d 255\n", Triplex::W / 2, Triplex::H * 2); for (int y = 0; y < Triplex::H * 2; y++) for (int x = 0; x < Triplex::W; x += 2) { uint32_t p = px[size_t(y / 2 * Triplex::W + x)]; fputc(int(p >> 16) & 255, f); fputc(int(p >> 8) & 255, f); fputc(int(p) & 255, f); } fclose(f); i++; }
        else printf("? %s\n", o.c_str());
    }
}
