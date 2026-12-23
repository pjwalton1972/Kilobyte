// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// SingleStepTests 80386 real-mode runner for CpuX86.
#include "i386.h"
#include <zlib.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <set>
#include <map>
#include <dirent.h>
#include <algorithm>

static uint8_t* RAM;
struct TBus : BusX86 {
    uint8_t memRead8(uint32_t pa) override { return RAM[pa & 0xFFFFFF]; }
    void memWrite8(uint32_t pa, uint8_t v) override { RAM[pa & 0xFFFFFF] = v; }
    uint8_t in8(uint16_t) override { return 0xFF; }
    void out8(uint16_t, uint8_t) override {}
    bool intr() override { return false; }
    uint8_t inta() override { return 0; }
};

static std::vector<uint8_t> readGz(const std::string& p) {
    gzFile f = gzopen(p.c_str(), "rb"); std::vector<uint8_t> v; if (!f) return v;
    uint8_t buf[65536]; int n; while ((n = gzread(f, buf, sizeof buf)) > 0) v.insert(v.end(), buf, buf + n);
    gzclose(f); return v;
}
static uint32_t u32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }

struct Regs { uint32_t mask = 0; uint32_t v[20] = {}; };
static Regs parseRegs(const uint8_t* p) {
    Regs r; r.mask = u32(p); p += 4;
    for (int i = 0; i < 20; i++) if (r.mask & (1u << i)) { r.v[i] = u32(p); p += 4; }
    return r;
}
static const char* RN[20] = {"cr0","cr3","eax","ebx","ecx","edx","esi","edi","ebp","esp","cs","ds","es","fs","gs","ss","eip","eflags","dr6","dr7"};
static const int GI[8] = { CpuX86::EAX, CpuX86::EBX, CpuX86::ECX, CpuX86::EDX, CpuX86::ESI, CpuX86::EDI, CpuX86::EBP, CpuX86::ESP };
static const int SI[6] = { CpuX86::CS, CpuX86::DS, CpuX86::ES, CpuX86::FS, CpuX86::GS, CpuX86::SS };

static uint32_t getr(CpuX86& c, int i) {
    if (i == 0) return c.cr0; if (i == 1) return c.cr3;
    if (i >= 2 && i < 10) return c.r[GI[i - 2]];
    if (i >= 10 && i < 16) return c.seg[SI[i - 10]].sel;
    if (i == 16) return c.eip; if (i == 17) return c.eflags;
    return c.dr[i == 18 ? 6 : 7];
}

int main(int argc, char** argv) {
    std::string dir = argv[1];
    std::string only = argc > 2 ? argv[2] : "";
    int verbose = argc > 3 ? atoi(argv[3]) : 3;
    std::set<std::string> revoked;
    { FILE* f = fopen((dir + "/../revocation_list.txt").c_str(), "r"); char line[128];
      if (f) { while (fgets(line, sizeof line, f)) { std::string s(line); while (!s.empty() && (s.back()=='\n'||s.back()=='\r'||s.back()==' ')) s.pop_back(); if (!s.empty()) revoked.insert(s); } fclose(f); } }
    // Defined-flag masks from the suite's opcode table (undefined flags are ignored).
    std::map<std::string, uint32_t> umask;
    { FILE* f = fopen((dir + "/../80386.csv").c_str(), "r"); char line[2048];
      if (f) { fgets(line, sizeof line, f);
        while (fgets(line, sizeof line, f)) {
            std::vector<std::string> c; std::string cur; for (char* q = line; *q && *q != '\n'; q++) { if (*q == ',') { c.push_back(cur); cur.clear(); } else cur += *q; } c.push_back(cur);
            if (c.size() < 5) continue;
            std::string key = c[0]; if (!c[3].empty()) key += "." + c[4];
            for (auto& x : c) if (x.size() == 6 && x[0] == '0' && x[1] == 'x') { umask[key] = strtoul(x.c_str(), nullptr, 16); break; }
        } fclose(f); } }
    RAM = (uint8_t*)calloc(1, 16 << 20);
    static uint8_t* map[4096];
    for (int i = 0; i < 4096; i++) map[i] = RAM + i * 4096;
    TBus bus; CpuX86 cpu(&bus);
    cpu.setModel(CpuX86::M386, false);
    // JIT=1: through the Pentium's translator (which needs memory mapped to use it)
    const bool jit = getenv("JIT") != nullptr;
    static uint8_t* pages[4096];
    if (jit) {
        for (int i = 0; i < 4096; i++) pages[i] = RAM + (size_t(i) << 12);
        cpu.rdMap = cpu.wrMap = pages; cpu.mapPages = 4096;
        X86Jit::threshold = 0;
        if (!cpu.useJit(true)) { printf("no translator here\n"); return 1; }
    }
    cpu.rdMap = map; cpu.wrMap = map; cpu.mapPages = 4096;
    std::vector<std::string> files;
    DIR* d = opendir(dir.c_str()); dirent* e;
    while ((e = readdir(d))) { std::string n = e->d_name; if (n.size() > 7 && n.find(".MOO") != std::string::npos) files.push_back(n); }
    closedir(d); std::sort(files.begin(), files.end());
    long totalPass = 0, totalFail = 0; int filesFailed = 0;
    for (auto& fn : files) {
        if (!only.empty() && fn.rfind(only, 0) != 0) continue;
        auto data = readGz(dir + "/" + fn);
        std::string key = fn.substr(0, fn.find(".MOO"));
        while (key.size() > 2 && (key.rfind("66", 0) == 0 || key.rfind("67", 0) == 0) && key.size() > 2 && key[2] != '.') key = key.substr(2);
        uint32_t fmaskTab = umask.count(key) ? (umask[key] | 0xFFFF0000u) : 0xFFFFFFFFu;
        size_t p = 0; Regs topMask; bool haveTop = false;
        int pass = 0, fail = 0, shown = 0;
        while (p + 8 <= data.size()) {
            std::string id((char*)&data[p], 4); uint32_t len = u32(&data[p + 4]);
            const uint8_t* body = &data[p + 8]; p += 8 + len;
            if (id == "RM32") { topMask = parseRegs(body); haveTop = true; continue; }
            if (id != "TEST") continue;
            // Parse the test.
            std::string name; Regs ini, fin, fmask; bool haveFmask = false;
            std::vector<std::pair<uint32_t,uint8_t>> iram, fram; int exc = -1; uint32_t flagAddr = 0;
            std::string hash;
            size_t q = 4;
            while (q + 8 <= len) {
                std::string sid((char*)body + q, 4); uint32_t sl = u32(body + q + 4); const uint8_t* sb = body + q + 8; q += 8 + sl;
                if (sid == "NAME") name.assign((char*)sb + 4, u32(sb));
                else if (sid == "EXCP") { exc = sb[0]; flagAddr = u32(sb + 1); }
                else if (sid == "HASH") { char h[41]; for (int i = 0; i < 20; i++) sprintf(h + 2 * i, "%02x", sb[i]); hash = h; }
                else if (sid == "INIT" || sid == "FINA") {
                    bool isI = sid == "INIT"; size_t k = 0;
                    while (k + 8 <= sl) {
                        std::string cid((char*)sb + k, 4); uint32_t cl = u32(sb + k + 4); const uint8_t* cb = sb + k + 8; k += 8 + cl;
                        if (cid == "RG32") (isI ? ini : fin) = parseRegs(cb);
                        else if (cid == "RM32" && !isI) { fmask = parseRegs(cb); haveFmask = true; }
                        else if (cid == "RAM ") { uint32_t n = u32(cb); for (uint32_t j = 0; j < n; j++) (isI ? iram : fram).push_back({u32(cb + 4 + j * 5), cb[8 + j * 5]}); }
                    }
                }
            }
            if (revoked.count(hash)) continue;
            // Set up.
            cpu.reset();
            for (auto& m : iram) RAM[m.first & 0xFFFFFF] = m.second;
            cpu.cr0 = ini.v[0] & 0x1F & ~1u; cpu.cr3 = ini.v[1];
            for (int i = 0; i < 8; i++) cpu.r[GI[i]] = ini.v[2 + i];
            for (int i = 0; i < 6; i++) { cpu.setRealSeg(SI[i], uint16_t(ini.v[10 + i])); }
            cpu.seg[CpuX86::CS].acc = 0x9B;
            cpu.eip = ini.v[16];
            cpu.eflags = (ini.v[17] & 0x00037FD7u) | 2;
            cpu.flushTlb();
            int steps = 0;
            while (!cpu.halted && steps < 2000) { if (jit) cpu.run(20); else cpu.step(); steps++; }
            // Compare.
            std::string why;
            for (int i = 0; i < 20; i++) {
                if (!(fin.mask & (1u << i))) continue;
                if (i == 18 || i == 19 || i == 1) continue;
                uint32_t m = 0xFFFFFFFFu;
                if (i >= 10 && i < 16) m = 0xFFFF;
                if (i == 17) m = 0x3FFFF & ~0x10000u & fmaskTab;
                if (i == 0) m = 0x1F;
                if (haveTop && (topMask.mask & (1u << i))) m &= topMask.v[i];
                if (haveFmask && (fmask.mask & (1u << i))) m &= fmask.v[i];
                uint32_t got = getr(cpu, i), want = fin.v[i];
                if ((got & m) != (want & m)) { char b[128]; snprintf(b, sizeof b, " %s=%08x want %08x (m %08x)", RN[i], got & m, want & m, m); why += b; }
            }
            // Registers not in the final set must be unchanged.
            for (int i = 2; i < 17; i++) {
                if (fin.mask & (1u << i)) continue;
                uint32_t m = (i >= 10 && i < 16) ? 0xFFFF : 0xFFFFFFFFu;
                if ((getr(cpu, i) & m) != (ini.v[i] & m)) { char b[128]; snprintf(b, sizeof b, " %s changed to %08x (was %08x)", RN[i], getr(cpu, i), ini.v[i]); why += b; }
            }
            for (auto& m : fram) {
                uint8_t got = RAM[m.first & 0xFFFFFF];
                if (exc >= 0 && (m.first == flagAddr || m.first == flagAddr + 1)) {
                    // Pushed flags: ignore undefined arithmetic flags like the suite suggests.
                    uint32_t fm = (m.first == flagAddr ? fmaskTab : fmaskTab >> 8) & 0xFF;
                    if (haveTop && (topMask.mask & (1u << 17))) fm = (m.first == flagAddr ? topMask.v[17] : topMask.v[17] >> 8) & 0xFF;
                    if (haveFmask && (fmask.mask & (1u << 17))) fm &= (m.first == flagAddr ? fmask.v[17] : fmask.v[17] >> 8) & 0xFF;
                    if ((got & fm) != (m.second & fm)) { char b[96]; snprintf(b, sizeof b, " flags@[%06x]=%02x want %02x", m.first, got, m.second); why += b; }
                    continue;
                }
                if (got != m.second) { char b[96]; snprintf(b, sizeof b, " [%06x]=%02x want %02x", m.first, got, m.second); why += b; }
            }
            // Clean up RAM.
            for (auto& m : iram) RAM[m.first & 0xFFFFFF] = 0;
            for (auto& m : fram) RAM[m.first & 0xFFFFFF] = 0;
            if (why.empty()) pass++;
            else {
                fail++;
                if (getenv("DUMP") && shown < verbose) {
                    printf("    init:"); for (int i = 2; i < 18; i++) printf(" %s=%x", RN[i], ini.v[i]); printf("\n    final:");
                    for (int i = 0; i < 20; i++) if (fin.mask & (1u << i)) printf(" %s=%x", RN[i], fin.v[i]); printf("\n");
                }
                if (shown++ < verbose) printf("  %s #%u %s (exc %d, steps %d):%s\n", fn.c_str(), u32(body), name.c_str(), exc, steps, why.substr(0, 400).c_str());
            }
        }
        totalPass += pass; totalFail += fail;
        if (fail) { filesFailed++; printf("%-14s %5d/%5d\n", fn.c_str(), pass, pass + fail); }
    }
    printf("TOTAL %ld/%ld passed, %d files with failures\n", totalPass, totalPass + totalFail, filesFailed);
}
