// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs the SingleStepTests 8088 v2 suite (converted to text by sstconv.py) against core/i8088.
#include "../app/src/main/cpp/core/i8088.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <dirent.h>
#include <algorithm>
#include <cstdlib>

static uint8_t mem[1 << 20];
struct TB : Bus8088 {
    uint8_t read(uint32_t a) override { return mem[a & 0xFFFFF]; }
    void write(uint32_t a, uint8_t v) override { mem[a & 0xFFFFF] = v; }
    uint8_t in(uint16_t) override { return 0xFF; }
    void out(uint16_t, uint8_t) override {}
    bool intr() override { return false; }
    uint8_t inta() override { return 0; }
};

int main(int argc, char** argv) {
    const char* dir = argc > 1 ? argv[1] : "/tmp/ssttxt";
    std::vector<std::string> files;
    DIR* d = opendir(dir); dirent* e;
    while ((e = readdir(d))) if (strstr(e->d_name, ".txt")) files.push_back(e->d_name);
    closedir(d);
    std::sort(files.begin(), files.end());
    TB bus; I8088 cpu(&bus);
    int totalFail = 0, totalRun = 0;
    // Register order in the file: ax bx cx dx cs ss ds es sp bp si di ip flags
    for (auto& fn : files) {
        if (argc > 2 && fn.find(argv[2]) != 0) continue;
        FILE* f = fopen((std::string(dir) + "/" + fn).c_str(), "r");
        int fails = 0, run = 0; char name[256]; int mask;
        std::string firstFail;
        while (fscanf(f, " T %d %255s", &mask, name) == 2) {
            long iv[14], fv[14]; int n;
            fscanf(f, " I"); for (auto& v : iv) fscanf(f, "%ld", &v);
            fscanf(f, "%d", &n);
            std::vector<std::pair<long, int>> ram(n);
            for (auto& p : ram) fscanf(f, "%ld %d", &p.first, &p.second);
            fscanf(f, " F"); for (auto& v : fv) fscanf(f, "%ld", &v);
            fscanf(f, "%d", &n);
            std::vector<std::pair<long, int>> fram(n);
            for (auto& p : fram) fscanf(f, "%ld %d", &p.first, &p.second);
            for (auto& p : ram) mem[p.first] = uint8_t(p.second);
            cpu.reset();
            cpu.r[I8088::AX] = iv[0]; cpu.r[I8088::BX] = iv[1]; cpu.r[I8088::CX] = iv[2]; cpu.r[I8088::DX] = iv[3];
            cpu.sr[I8088::CS] = iv[4]; cpu.sr[I8088::SS] = iv[5]; cpu.sr[I8088::DS] = iv[6]; cpu.sr[I8088::ES] = iv[7];
            cpu.r[I8088::SP] = iv[8]; cpu.r[I8088::BP] = iv[9]; cpu.r[I8088::SI] = iv[10]; cpu.r[I8088::DI] = iv[11];
            cpu.ip = iv[12]; cpu.flags = iv[13];
            // A REP instruction runs to completion here (the CPU restarts it per iteration).
            uint16_t ip0 = cpu.ip, cs0 = cpu.sr[I8088::CS];
            int guard = 0;
            bool isRep = strstr(name, "rep") != nullptr;
            do { cpu.step(); } while (isRep && cpu.ip == ip0 && cpu.sr[I8088::CS] == cs0 && ++guard < 100000);
            long got[14] = { cpu.r[I8088::AX], cpu.r[I8088::BX], cpu.r[I8088::CX], cpu.r[I8088::DX],
                cpu.sr[I8088::CS], cpu.sr[I8088::SS], cpu.sr[I8088::DS], cpu.sr[I8088::ES],
                cpu.r[I8088::SP], cpu.r[I8088::BP], cpu.r[I8088::SI], cpu.r[I8088::DI], cpu.ip, cpu.flags };
            static const char* RN[14] = {"ax","bx","cx","dx","cs","ss","ds","es","sp","bp","si","di","ip","flags"};
            std::string why;
            for (int i = 0; i < 14; i++) {
                long want = fv[i] < 0 ? iv[i] : fv[i];
                long g = got[i];
                if (i == 13) { want &= mask; g &= mask; }
                if (want != g) { char b[96]; snprintf(b, sizeof b, " %s=%04lX want %04lX", RN[i], g, want); why += b; }
            }
            for (auto& p : fram) if (mem[p.first] != p.second) { char b[96]; snprintf(b, sizeof b, " [%05lX]=%02X want %02X", p.first, mem[p.first], p.second); why += b; }
            run++;
            if (!why.empty() && (getenv("NORAM") == nullptr || why.find("want") < why.find("[") )) { fails++; if (firstFail.empty()) firstFail = std::string(name) + ":" + why; }
        }
        fclose(f);
        totalFail += fails; totalRun += run;
        if (fails) printf("%-10s %4d/%4d fail  e.g. %s\n", fn.c_str(), fails, run, firstFail.c_str());
    }
    printf("total %d failures of %d\n", totalFail, totalRun);
}
