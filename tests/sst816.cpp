// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs the SingleStepTests 65816 suite (v1, converted to text by /tmp/s816conv.py) against core/w65c816.
#include "../app/src/main/cpp/core/w65c816.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <string>
#include <vector>

static uint8_t mem[1 << 24];
struct TB : Bus65816 {
    uint8_t read(uint32_t a) override { return mem[a & 0xFFFFFF]; }
    void write(uint32_t a, uint8_t v) override { mem[a & 0xFFFFFF] = v; }
};
struct St { long pc, s, p, a, x, y, dbr, d, pbr, e; std::vector<std::pair<long, int>> ram; };
static bool rdSt(FILE* f, St& s) {
    long n;
    if (fscanf(f, "%ld %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld", &s.pc, &s.s, &s.p, &s.a, &s.x, &s.y, &s.dbr, &s.d, &s.pbr, &s.e, &n) != 11) return false;
    s.ram.resize(size_t(n));
    for (auto& r : s.ram) if (fscanf(f, "%ld %d", &r.first, &r.second) != 2) return false;
    return true;
}
int main(int argc, char** argv) {
    std::vector<std::string> files;
    DIR* d = opendir("/tmp/s816txt"); dirent* e;
    while ((e = readdir(d))) if (strstr(e->d_name, ".txt")) files.push_back(e->d_name);
    closedir(d);
    std::sort(files.begin(), files.end());
    TB bus; W65C816 cpu(&bus);
    int total = 0, fails = 0, cycFails = 0;
    for (auto& fn : files) {
        if (argc > 1 && fn.find(argv[1]) != 0) continue;
        FILE* f = fopen(("/tmp/s816txt/" + fn).c_str(), "r");
        int n; if (fscanf(f, "%d", &n) != 1) { fclose(f); continue; }
        int fileFails = 0, fileCyc = 0; std::string first;
        for (int t = 0; t < n; t++) {
            St in, out; int ncyc;
            if (!rdSt(f, in) || !rdSt(f, out) || fscanf(f, "%d", &ncyc) != 1) break;
            for (auto& r : in.ram) mem[r.first] = uint8_t(r.second);
            cpu.PC = uint16_t(in.pc); cpu.S = uint16_t(in.s); cpu.P = uint8_t(in.p); cpu.A = uint16_t(in.a);
            cpu.X = uint16_t(in.x); cpu.Y = uint16_t(in.y); cpu.DBR = uint8_t(in.dbr); cpu.D = uint16_t(in.d);
            cpu.PBR = uint8_t(in.pbr); cpu.E = in.e; if (cpu.E) cpu.S = uint16_t(0x100 | (cpu.S & 0xFF)); cpu.stopped = cpu.waiting = false; cpu.irqLine = false; cpu.nmiPending = false;
            int c = cpu.step();
            if (fn[0] == '4' || fn[0] == '5') if (fn[1] == '4') for (int k = 0; k < 70000 && cpu.PC == uint16_t(in.pc); k++) c += cpu.step();
            bool ok = cpu.PC == out.pc && cpu.S == out.s && cpu.P == out.p && cpu.A == out.a && cpu.X == out.x && cpu.Y == out.y &&
                      cpu.DBR == out.dbr && cpu.D == out.d && cpu.PBR == out.pbr && cpu.E == bool(out.e);
            for (auto& r : out.ram) if (mem[r.first] != r.second) ok = false;
            if (!ok) {
                fileFails++;
                if (first.empty()) {
                    char b[600];
                    snprintf(b, sizeof b, "  test %d: got pc=%04X s=%04X p=%02X a=%04X x=%04X y=%04X dbr=%02X d=%04X pbr=%02X e=%d / want pc=%04lX s=%04lX p=%02lX a=%04lX x=%04lX y=%04lX dbr=%02lX d=%04lX pbr=%02lX e=%ld",
                             t, cpu.PC, cpu.S, cpu.P, cpu.A, cpu.X, cpu.Y, cpu.DBR, cpu.D, cpu.PBR, int(cpu.E), out.pc, out.s, out.p, out.a, out.x, out.y, out.dbr, out.d, out.pbr, out.e);
                    first = b;
                    for (auto& r : out.ram) if (mem[r.first] != r.second) { snprintf(b, sizeof b, " mem %06lX=%02X want %02X", r.first, mem[r.first], r.second); first += b; }
                }
            } else if (c != ncyc) fileCyc++;
            for (auto& r : out.ram) mem[r.first] = 0;
            for (auto& r : in.ram) mem[r.first] = 0;
        }
        fclose(f);
        total += n; fails += fileFails; cycFails += fileCyc;
        if (fileFails || (argc > 2 && fileCyc)) printf("%s: %d/%d failed, %d cycle counts off\n%s\n", fn.c_str(), fileFails, n, fileCyc, first.c_str());
    }
    printf("total %d, failed %d, cycle counts off %d\n", total, fails, cycFails);
}
