// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs the SingleStepTests 680x0 suite (68000/v1, converted to text by t68conv.py) against core/m68000.
#include "../app/src/main/cpp/core/m68000.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <string>
#include <vector>

static uint8_t mem[1 << 24];
struct TB : Bus68k {
    uint8_t read8(uint32_t a) override { return mem[a & 0xFFFFFF]; }
    uint16_t read16(uint32_t a) override { return uint16_t(mem[a & 0xFFFFFF] << 8 | mem[(a + 1) & 0xFFFFFF]); }
    void write8(uint32_t a, uint8_t v) override { mem[a & 0xFFFFFF] = v; }
    void write16(uint32_t a, uint16_t v) override { mem[a & 0xFFFFFF] = uint8_t(v >> 8); mem[(a + 1) & 0xFFFFFF] = uint8_t(v); }
};

struct State { long r[19]; long pf[2]; std::vector<std::pair<long, int>> ram; };
static bool readState(FILE* f, State& s) {
    for (auto& v : s.r) if (fscanf(f, "%ld", &v) != 1) return false;
    if (fscanf(f, "%ld %ld", &s.pf[0], &s.pf[1]) != 2) return false;
    int n; if (fscanf(f, "%d", &n) != 1) return false;
    s.ram.resize(n);
    for (auto& p : s.ram) if (fscanf(f, "%ld %d", &p.first, &p.second) != 2) return false;
    return true;
}

int main(int argc, char** argv) {
    const char* dir = "/tmp/t68txt";
    std::vector<std::string> files;
    DIR* d = opendir(dir); dirent* e;
    while ((e = readdir(d))) if (strstr(e->d_name, ".txt")) files.push_back(e->d_name);
    closedir(d);
    std::sort(files.begin(), files.end());
    TB bus; M68000 cpu(&bus);
    int total = 0, totalFail = 0;
    static const char* RN[19] = {"d0","d1","d2","d3","d4","d5","d6","d7","a0","a1","a2","a3","a4","a5","a6","usp","ssp","sr","pc"};
    for (auto& fn : files) {
        if (argc > 1 && fn.find(argv[1]) != 0) continue;
        FILE* f = fopen((std::string(dir) + "/" + fn).c_str(), "r");
        char name[256];
        int run = 0, fails = 0, aerrFails = 0; std::string first;
        int length; int timeOk = 0, timeRun = 0; std::string timeEx;
        while (fscanf(f, " T %255s %d", name, &length) == 2) {
            State in, out;
            readState(f, in); readState(f, out);
            for (auto& p : in.ram) mem[p.first] = uint8_t(p.second);
            uint32_t pc = uint32_t(in.r[18]);
            bus.write16(pc, uint16_t(in.pf[0])); bus.write16(pc + 2, uint16_t(in.pf[1]));
            cpu.sr = uint16_t(in.r[17]);
            for (int i = 0; i < 8; i++) cpu.d[i] = uint32_t(in.r[i]);
            for (int i = 0; i < 7; i++) cpu.a[i] = uint32_t(in.r[8 + i]);
            if (cpu.sr & M68000::S) { cpu.a[7] = uint32_t(in.r[16]); cpu.usp = uint32_t(in.r[15]); }
            else { cpu.a[7] = uint32_t(in.r[15]); cpu.ssp = uint32_t(in.r[16]); }
            cpu.pc = pc; cpu.stopped = false; cpu.halted = false; cpu.ipl = 0;
            int cy = cpu.step();
            long got[19];
            for (int i = 0; i < 8; i++) got[i] = cpu.d[i];
            for (int i = 0; i < 7; i++) got[8 + i] = cpu.a[i];
            got[15] = cpu.getUSP(); got[16] = cpu.getSSP(); got[17] = cpu.sr; got[18] = cpu.pc;
            std::string why;
            for (int i = 0; i < 19; i++) if (got[i] != out.r[i]) { char b[96]; snprintf(b, sizeof b, " %s=%lX want %lX", RN[i], got[i], out.r[i]); why += b; }
            for (auto& p : out.ram) if (mem[p.first] != p.second) { char b[64]; snprintf(b, sizeof b, " [%lX]=%02X want %02X", p.first, mem[p.first], p.second); why += b; }
            run++;
            { bool ae = false; for (auto& p : in.ram) if (p.first >= 12 && p.first <= 15) ae = true; if (!ae && why.empty()) { timeRun++; if (cy == length) timeOk++; else if (getenv("TIMEALL")) printf("T %s %d %d\n", name, cy, length); else if (timeEx.empty()) { char b[300]; snprintf(b, sizeof b, " %s: %d want %d", name, cy, length); timeEx = b; } } }
            if (!why.empty()) {
                // Address error frames: judge separately
                bool aerr = false;
                for (auto& p : in.ram) if (p.first == 12 || p.first == 13 || p.first == 14 || p.first == 15) aerr = true;
                if (aerr && !getenv("AERR")) aerrFails++;
                else { fails++; if (first.empty()) first = std::string(name) + ":" + why; }
            }
        }
        fclose(f);
        total += run; totalFail += fails;
        if (getenv("TIMING")) printf("%-14s timing %4d/%4d%s\n", fn.c_str(), timeOk, timeRun, timeEx.c_str());
        if (fails || aerrFails) printf("%-14s %4d/%4d fail (+%d address-error)  %s\n", fn.c_str(), fails, run, aerrFails, first.substr(0, 220).c_str());
    }
    printf("total %d failures of %d\n", totalFail, total);
}
