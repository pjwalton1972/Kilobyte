// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runner for nand2mario's protected-mode 386 tests (converted to text).
#include "i386.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <map>

static uint8_t* RAM; static const uint32_t RAMSZ = 64u << 20;
struct TBus : BusX86 {
    uint8_t memRead8(uint32_t pa) override { return pa < RAMSZ ? RAM[pa] : 0xFF; }
    void memWrite8(uint32_t pa, uint8_t v) override { if (pa < RAMSZ) RAM[pa] = v; }
    uint8_t in8(uint16_t) override { return 0xFF; }
    void out8(uint16_t, uint8_t) override {}
    bool intr() override { return false; }
    uint8_t inta() override { return 0; }
};
static uint8_t accOf(long f) { return uint8_t(((f >> 8) & 1) << 7 | ((f >> 9) & 3) << 5 | ((f >> 11) & 1) << 4 | ((f >> 12) & 15)); }
static long flagsOf(const CpuX86::Seg& g) {
    return long(g.acc & 15) << 12 | long((g.acc >> 4) & 1) << 11 | long((g.acc >> 5) & 3) << 9 | long((g.acc >> 7) & 1) << 8 | long(g.big) << 7 | long(g.g) << 6;
}
static const char* SN[7] = {"es","cs","ss","ds","fs","gs","tr"};

int main(int argc, char** argv) {
    const char* only = argc > 1 ? argv[1] : "";
    int verbose = argc > 2 ? atoi(argv[2]) : 2;
    RAM = (uint8_t*)calloc(1, RAMSZ);
    static uint8_t* map[16384];
    for (int i = 0; i < 16384; i++) map[i] = RAM + i * 4096;
    TBus bus; CpuX86 cpu(&bus);
    cpu.setModel(CpuX86::M486, false);
    const bool jit = getenv("JIT") != nullptr;      // through the Pentium's translator
    if (jit) { X86Jit::threshold = 0; X86Jit::blockMax = 1; if (!cpu.useJit(true)) { printf("no translator here\n"); return 1; } }
    cpu.rdMap = map; cpu.wrMap = map; cpu.mapPages = 16384;
    FILE* f = fopen(argc > 3 ? argv[3] : "pm386.txt", "r");
    char line[512];
    std::string file, name; std::vector<std::pair<uint32_t,uint8_t>> iram, fram;
    std::map<std::string,long> fr; std::vector<std::vector<long>> fs; int ffv = -1; long ffe = -1;
    long r[12]; long sg[6][5]; long dt[12];
    std::map<std::string, std::pair<int,int>> perFile;
    std::map<std::string, int> shownPer;
    long pass = 0, fail = 0;
    while (fgets(line, sizeof line, f)) {
        if (line[0] == 'T') {
            char a[128], b[256]; sscanf(line + 2, "%127s %255s", a, b); file = a; name = b;
            iram.clear(); fram.clear(); fr.clear(); fs.clear(); ffv = -1; ffe = -1;
        } else if (line[0] == 'R') sscanf(line + 2, "%ld %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld", &r[0],&r[1],&r[2],&r[3],&r[4],&r[5],&r[6],&r[7],&r[8],&r[9],&r[10],&r[11]);
        else if (line[0] == 'S') { long i, s, b, l, fl; sscanf(line + 2, "%ld %ld %ld %ld %ld", &i, &s, &b, &l, &fl); sg[i][0]=s; sg[i][1]=b; sg[i][2]=l; sg[i][3]=fl; }
        else if (line[0] == 'D') sscanf(line + 2, "%ld %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld", &dt[0],&dt[1],&dt[2],&dt[3],&dt[4],&dt[5],&dt[6],&dt[7],&dt[8],&dt[9],&dt[10],&dt[11]);
        else if (line[0] == 'M') { long a, v; sscanf(line + 2, "%ld %ld", &a, &v); iram.push_back({uint32_t(a), uint8_t(v)}); }
        else if (line[0] == 'F' && line[1] == 'R') { char k[32]; long v; sscanf(line + 3, "%31s %ld", k, &v); fr[k] = v; }
        else if (line[0] == 'F' && line[1] == 'S') { long i, s, b, l, fl; sscanf(line + 3, "%ld %ld %ld %ld %ld", &i, &s, &b, &l, &fl); fs.push_back({i, s, b, l, fl}); }
        else if (line[0] == 'F' && line[1] == 'M') { long a, v; sscanf(line + 3, "%ld %ld", &a, &v); fram.push_back({uint32_t(a), uint8_t(v)}); }
        else if (line[0] == 'F' && line[1] == 'F') sscanf(line + 3, "%d %ld", &ffv, &ffe);
        else if (line[0] == 'E') {
            if (*only && file.rfind(only, 0) != 0) continue;
            cpu.reset();
            for (auto& m : iram) RAM[m.first] = m.second;
            static const int GI[8] = {0,1,2,3,4,5,6,7};
            for (int i = 0; i < 8; i++) cpu.r[GI[i]] = uint32_t(r[i]);
            cpu.eip = uint32_t(r[8]); cpu.eflags = uint32_t(r[9]) | 2;
            cpu.cr0 = uint32_t(r[10]) | CpuX86::CR0_ET; cpu.cr3 = uint32_t(r[11]);
            cpu.gdtr.base = dt[0]; cpu.gdtr.limit = dt[1]; cpu.idtr.base = dt[2]; cpu.idtr.limit = dt[3];
            cpu.ldtr.sel = dt[4]; cpu.ldtr.base = dt[5]; cpu.ldtr.limit = dt[6]; cpu.ldtr.acc = accOf(dt[7]);
            cpu.tr.sel = dt[8]; cpu.tr.base = dt[9]; cpu.tr.limit = dt[10]; cpu.tr.acc = accOf(dt[11]);
            for (int i = 0; i < 6; i++) cpu.setSegCache(i, uint16_t(sg[i][0]), uint32_t(sg[i][1]), ((sg[i][3] >> 6) & 1) && sg[i][2] <= 0xFFFFF ? uint32_t((sg[i][2] << 12) | 0xFFF) : uint32_t(sg[i][2]), accOf(sg[i][3]), (sg[i][3] >> 7) & 1, (sg[i][3] >> 6) & 1);
            cpu.setCpl((cpu.eflags & CpuX86::VM) ? 3 : (sg[1][0] & 3));
            cpu.flushTlb();
            cpu.lastVector = -1;
            if (jit) cpu.run(1); else cpu.step();
            std::string why;
            static const char* RN[10] = {"eax","ecx","edx","ebx","esp","ebp","esi","edi","eip","eflags"};
            for (auto& kv : fr) {
                uint32_t got = 0; int k = -1;
                for (int i = 0; i < 10; i++) if (kv.first == RN[i]) k = i;
                got = k < 8 ? cpu.r[k] : k == 8 ? cpu.eip : cpu.eflags;
                uint32_t want = uint32_t(kv.second);
                if (k == 9) { got &= ~0x10000u; want &= ~0x10000u; }
                if (got != want) { char b[96]; snprintf(b, sizeof b, " %s=%08x want %08x", kv.first.c_str(), got, want); why += b; }
            }
            for (auto& s : fs) {
                int i = int(s[0]);
                uint32_t sel, base, lim; long fl;
                if (i < 6) { sel = cpu.seg[i].sel; base = cpu.seg[i].base; lim = cpu.seg[i].limit; fl = flagsOf(cpu.seg[i]); }
                else { sel = cpu.tr.sel; base = cpu.tr.base; lim = cpu.tr.limit; CpuX86::Seg t; t.acc = cpu.tr.acc; t.big = false; t.g = false; fl = flagsOf(t); }
                if (s[1] >= 0 && sel != uint32_t(s[1])) { char b[96]; snprintf(b, sizeof b, " %s.sel=%x want %lx", SN[i], sel, s[1]); why += b; }
                if (s[2] >= 0 && base != uint32_t(s[2])) { char b[96]; snprintf(b, sizeof b, " %s.base=%x want %lx", SN[i], base, s[2]); why += b; }
                if (s[3] >= 0 && s[3] <= 0xFFFFF && (fl & 0x40)) lim >>= 12;
                if (s[3] >= 0 && lim != uint32_t(s[3])) { char b[96]; snprintf(b, sizeof b, " %s.limit=%x want %lx", SN[i], lim, s[3]); why += b; }
                if (s[4] >= 0 && !(cpu.eflags & CpuX86::VM) && (fl & ~0x3Fl & ~0x1000l) != (s[4] & ~0x3Fl & ~0x1000l)) { char b[96]; snprintf(b, sizeof b, " %s.flags=%lx want %lx", SN[i], fl, s[4]); why += b; }
            }
            for (auto& m : fram) if (RAM[m.first] != m.second) { char b[64]; snprintf(b, sizeof b, " [%x]=%02x want %02x", m.first, RAM[m.first], m.second); why += b; }
            if (ffv >= 0 && cpu.lastVector != ffv) { char b[64]; snprintf(b, sizeof b, " fault %d want %d", cpu.lastVector, ffv); why += b; }
            if (ffv < 0 && cpu.lastVector >= 0 && name.find("INT_0x") == std::string::npos) { char b[64]; snprintf(b, sizeof b, " unexpected fault %d", cpu.lastVector); why += b; }
            for (auto& m : iram) RAM[m.first] = 0;
            for (auto& m : fram) RAM[m.first] = 0;
            auto& pf = perFile[file];
            if (why.empty()) { pass++; pf.first++; }
            else { fail++; pf.second++; if (shownPer[file]++ < verbose) printf("  %s %s:%s\n", file.c_str(), name.c_str(), why.substr(0, 400).c_str()); }
        }
    }
    for (auto& kv : perFile) if (kv.second.second) printf("%-20s %d/%d\n", kv.first.c_str(), kv.second.first, kv.second.first + kv.second.second);
    printf("TOTAL %ld/%ld\n", pass, pass + fail);
}
