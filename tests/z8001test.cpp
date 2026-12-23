// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Z8001 against programs recorded on a real one, and clock counts.
// The recordings are z8001.vec, z8001-seg.vec, cycles.vec and cycles_z8001.vec
// from github.com/kdedon/K8000 (vectors/k800x_cpu), and aren't kept here.
//   z8001test [-v] file.vec ...
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "z8000.h"
using namespace std;

struct Rig : Z8000Bus {
    uint16_t mem[0x1000] = {}, base[0x1000] = {}, io[16] = {};
    vector<uint16_t> seq[16]; size_t pos[16] = {};
    bool gate = false, halt = false, flat = false; bool again = false;
    uint32_t last = ~0u;                                                // a repeat isn't fetched again by the real one
    struct T { uint16_t a, d; bool rd, io; int seg, st; };
    vector<T> trace;
    uint16_t& at(uint32_t a) { return mem[(a >> 16 & 1) << 11 | (a >> 1 & 0x7FF)]; }
    static int ix(uint16_t p, uint8_t st) { return (p >> 1 & 7) + (st == SPECIAL_IO ? 6 : 0); }
    void log(uint32_t a, uint16_t d, bool rd, bool isIo, uint8_t st) { if (gate) trace.push_back({ uint16_t(a), d, rd, isIo, int(a >> 16 & 1), st }); }
    uint16_t zRead(uint32_t a, uint8_t st) override {
        uint16_t v = at(a);
        if (st == FIRST) { again = a == last && v >> 9 == 0x5D; last = a; }
        if (!again || (st != FIRST && st != PROGRAM)) log(a, v, true, false, st);
        if (st == FIRST) { gate = flat || (a & 0xFFFF) >= 0x200; if (v == 0x7A00) halt = true; }
        return v;
    }
    void zWrite(uint32_t a, uint16_t v, uint16_t m, uint8_t st) override { log(a, v, false, false, st); at(a) = uint16_t((at(a) & ~m) | (v & m)); }
    uint16_t zIn(uint16_t p, uint8_t st, bool) override {
        uint16_t v = 0xFFFF; int i = ix(p, st);
        if (p >> 4 == 0x10) { if (seq[i].empty()) v = io[i]; else { v = seq[i][min(pos[i], seq[i].size() - 1)]; pos[i]++; } }
        log(p, v, true, true, st); return v;
    }
    void zOut(uint16_t p, uint16_t v, uint8_t st, bool word) override {
        log(p, v, false, true, st);
        int i = ix(p, st);
        if (p >> 4 != 0x10 || i >= 12) return;
        uint16_t m = word ? 0xFFFF : p & 1 ? 0xFF : 0xFF00;
        io[i] = uint16_t((io[i] & ~m) | (v & m));
    }
    uint16_t zAck(uint8_t) override { return 0xFFFF; }
};

static uint32_t hx(const string& s) { return uint32_t(strtoul(s.c_str(), nullptr, 16)); }

int main(int argc, char** argv) {
    bool verbose = false; int bad = 0;
    for (int f = 1; f < argc; f++) {
        if (!strcmp(argv[f], "-v")) { verbose = true; continue; }
        ifstream in(argv[f]);
        string line, name, kind; Rig rig; Z8001 cpu(&rig);
        uint32_t regs = 0, fcwAt = 0; bool started = false, seg = false;
        vector<vector<string>> want; int n = 0, wrong = 0, clocks = 0, clockTests = 0;
        vector<uint16_t> words; vector<string> t0;
        while (getline(in, line)) {
            vector<string> t; { istringstream ss(line); string w; while (ss >> w) t.push_back(w); }
            if (t.empty() || t[0][0] == '#') { continue; }
            if (t[0] == "K8000VEC") { kind = t[2]; continue; }
            if (t[0] == "variant") { seg = t[1] == "Z8001"; continue; }
            if (kind == "cycles") {
                if (t[0] == "N") name = t[1];
                else if (t[0] == "W") { words.clear(); for (size_t i = 1; i < t.size(); i++) words.push_back(uint16_t(hx(t[i]))); }
                else if (t[0] == "T") t0 = t;
                else if (t[0] == "E") {
                    memset(rig.mem, 0, sizeof rig.mem);
                    rig.mem[1] = seg ? 0xC000 : 0x4000; rig.mem[3] = 0x100;
                    if (!seg) { rig.mem[2] = 0; rig.mem[3] = 0x100; }
                    for (size_t i = 0; i < words.size(); i++) rig.mem[0x80 + i] = words[i];
                    cpu = Z8001(&rig); cpu.reset();
                    int used = -1;
                    for (int i = 0; i < 2000; i++) {
                        bool from = (cpu.pc & 0xFFFF) == hx(t0[1]);
                        int c = 0;
                        if (from) { do { c += cpu.step(); } while ((cpu.pc & 0xFFFF) == hx(t0[1]) && c < 100000); used = (cpu.pc & 0xFFFF) == hx(t0[2]) ? c : -2; break; }
                        cpu.step();
                    }
                    n++;
                    if (used != atoi(t0[3].c_str())) { wrong++; printf("  %s: %d clocks, should be %s\n", name.c_str(), used, t0[3].c_str()); }
                }
                continue;
            }
            if ((kind == "alu" && t[0] == "A") || kind == "serial") {
                // One operation: RQ0 (or R0, RL0) with R4 onwards, whatever the instruction.
                if (t[0] == "END") continue;
                uint64_t a, b, out; uint16_t code[4] = {}, flags = 0, mask = 0xF0; bool ci = false; int width = 2, w = 0;
                auto big = [](const string& x) { return uint64_t(strtoull(x.c_str(), nullptr, 16)); };
                if (kind == "alu") {
                    int o = int(hx(t[1])); a = big(t[2]); b = big(t[3]); ci = t[4] == "1"; width = atoi(t[5].c_str());
                    out = big(t[6]); flags = uint16_t(hx(t[7])); mask = uint16_t(hx(t[8]));
                    static const uint8_t two[] = { 0x80, 0xB4, 0x82, 0xB6, 0x86, 0x84, 0x88 }, twoL[] = { 0x96, 0, 0x92 };
                    int k = width == 1 ? 0 : 1;
                    if (o == 10) code[0] = width == 4 ? 0x9040 : uint16_t((0x8A + k) << 8 | (k ? 0x40 : 0xC8));
                    else if (o <= 6) { if (width == 4) { if (o > 2 || !twoL[o]) continue; code[0] = uint16_t(twoL[o] << 8 | 0x40); } else code[0] = uint16_t((two[o] + k) << 8 | (k ? 0x40 : 0xC8)); }
                    else if (o <= 9) { if (width == 4) continue; code[0] = uint16_t((0x8C + k) << 8 | (k ? 0 : 0x80) | (o == 7 ? 0 : o == 8 ? 2 : 4)); if (o == 9) out = a; }
                    else if (o <= 12) { if (width == 4 || b < 1 || b > 16) continue; code[0] = uint16_t((o == 11 ? 0xA8 : 0xAA) + k) << 8 | uint16_t((k ? 0 : 0x80) | (b - 1)); }
                    else if (o >= 17 && o <= 20) { if (width == 4 || b < 1 || b > 2) continue; code[0] = uint16_t((0xB2 + k) << 8 | (k ? 0 : 0x80) | (o == 17 ? 0 : o == 18 ? 4 : o == 19 ? 8 : 12) | (b - 1) << 1); }
                    else if (o == 21) { code[0] = 0xB080; }
                    else continue;
                    if (o == 21 || o == 1 || o == 3 || o == 19 || o == 20) {} else ci = false;
                    if (o == 21) continue;                                     // the recorded sweeps cover it
                } else if (t[0] == "M") {
                    a = big(t[2]); b = big(t[3]); out = big(t[6]); width = t[1] == "16" ? 4 : 8;
                    code[0] = width == 4 ? 0x9940 : 0x9840; mask = 0; if (width == 8) b <<= 32;
                    if (width == 4) b <<= 48; else {}
                    w = 1;
                } else if (t[0] == "D") {
                    bool l = t[1] == "32"; a = big(t[2]); b = big(t[3]); width = l ? 8 : 4;
                    if (t[6] != "0" || t[7] != "0" || t[8] != "0") continue;   // divided by nothing, or too long
                    out = l ? big(t[12]) << 32 | uint32_t(big(t[11])) : uint64_t(uint16_t(big(t[12]))) << 16 | uint16_t(big(t[11]));
                    code[0] = l ? 0x9A40 : 0x9B40; b <<= l ? 32 : 48; mask = 0; w = 1;
                } else {
                    width = atoi(t[1].c_str()) / 8; int o = int(hx(t[2])); a = big(t[3]); int n2 = int(strtol(t[4].c_str(), nullptr, 10));
                    out = big(t[6]); flags = uint16_t(hx(t[7])); mask = uint16_t(hx(t[8])); b = 0;
                    if (o < 13 || o > 16) continue;
                    if (!(o & 1)) n2 = -n2;
                    code[0] = uint16_t(width == 1 ? 0xB281 : 0xB301) | (o < 15 ? 8 : 0) | (width == 4 ? 4 : 0);
                    code[1] = uint16_t(n2);
                    if (!n2) mask &= uint16_t(~0x80);                          // C is judged by the recordings
                }
                memset(rig.mem, 0, sizeof rig.mem);
                rig.mem[1] = 0x4000; rig.mem[3] = 0x100; rig.mem[0x80] = code[0]; rig.mem[0x81] = code[1];
                cpu = Z8001(&rig); cpu.reset();
                if (ci) cpu.fcw |= 0x80;
                if (width == 8) for (int i = 0; i < 4; i++) cpu.r[i] = uint16_t(a >> (48 - 16 * i));
                else if (width == 4) { cpu.r[0] = uint16_t(a >> 16); cpu.r[1] = uint16_t(a); }
                else cpu.r[0] = uint16_t(a);
                if (w) for (int i = 0; i < 4; i++) cpu.r[4 + i] = uint16_t(b >> (48 - 16 * i));
                else if (width == 4) { cpu.r[4] = uint16_t(b >> 16); cpu.r[5] = uint16_t(b); } else cpu.r[4] = uint16_t(b);
                if (kind == "serial" && t[0] == "M") { if (width == 4) cpu.r[1] = uint16_t(a); else { cpu.r[2] = uint16_t(a >> 16); cpu.r[3] = uint16_t(a); } }
                cpu.step();
                uint64_t got = width == 8 ? uint64_t(cpu.r[0]) << 48 | uint64_t(cpu.r[1]) << 32 | uint64_t(cpu.r[2]) << 16 | cpu.r[3] : width == 4 ? uint64_t(cpu.r[0]) << 16 | cpu.r[1] : width == 1 ? cpu.r[0] & 0xFF : cpu.r[0];
                bool cp = kind == "alu" && t[1] == "0A";
                n++;
                if ((!cp && got != out) || ((cpu.fcw ^ flags) & mask)) { if (wrong++ < 12) printf("  %s\n    got %llX %02X (op %04X %04X)\n", line.substr(0, 90).c_str(), (unsigned long long)got, cpu.fcw & mask, code[0], code[1]); }
                continue;
            }
            if (t[0] == "dump") { regs = hx(t[1]); fcwAt = hx(t[2]); }
            else if (t[0] == "test") { started = true; name = t[1]; memcpy(rig.mem, rig.base, sizeof rig.mem); want.clear(); for (int i = 0; i < 16; i++) { rig.seq[i].clear(); rig.pos[i] = 0; } }
            else if (t[0] == "M") (started ? rig.mem : rig.base)[hx(t[1]) >> 1] = uint16_t(hx(t[2]));
            else if (t[0] == "P") rig.io[hx(t[1])] = uint16_t(hx(t[2]));
            else if (t[0] == "Q") rig.seq[hx(t[1])].push_back(uint16_t(hx(t[2])));
            else if (t[0] == "F" || t[0] == "B") want.push_back(t);
            else if (t[0] == "E") {
                rig.gate = rig.halt = false; rig.trace.clear(); rig.last = ~0u;
                cpu = Z8001(&rig); cpu.reset();
                int icc = 0;
                for (int i = 0; i < 20000 && !rig.halt; i++) { int c = cpu.step(); if (rig.gate) icc += c; }
                string why; size_t b = 0; char x[160];
                auto note = [&](const char* what, uint32_t w, uint32_t g) { snprintf(x, sizeof x, " %s want %04X got %04X;", what, w, g); why += x; };
                if (!rig.halt) why += " no halt;";
                string timing;
                for (auto& e : want) {
                    if (e[0] == "B") {
                        if (b >= rig.trace.size()) { if (b++ == rig.trace.size()) why += " bus trace short;"; continue; }
                        auto& g = rig.trace[b++];
                        bool ok = g.a == hx(e[1]) && g.d == hx(e[2]) && g.rd == (e[3] == "R") && g.io == (e[5] == "I") && (e[6] == "-" || int(hx(e[6])) == g.seg) && (e[7] == "-" || int(hx(e[7])) == g.st);
                        if (!ok && why.find("bus") == string::npos) { snprintf(x, sizeof x, " bus %d want %s %s %s%s seg %s st %s got %04X %04X %c%c %d %X;", int(b - 1), e[1].c_str(), e[2].c_str(), e[3].c_str(), e[5].c_str(), e[6].c_str(), e[7].c_str(), g.a, g.d, g.rd ? 'R' : 'W', g.io ? 'I' : 'M', g.seg, g.st); why += x; }
                    } else if (e[1] == "ICC") { clockTests++; if (atoi(e[2].c_str()) != icc) { clocks++; timing = " clocks want " + e[2] + " got " + to_string(icc); } }
                    else if (e[1] == "FCW") { uint16_t m = uint16_t(hx(e[3])), g = rig.mem[fcwAt >> 1]; if ((g ^ hx(e[2])) & m) note("FCW", hx(e[2]) & m, g & m); }
                    else if (e[1] == "MEM") { uint16_t g = rig.mem[hx(e[2]) >> 1]; if (g != hx(e[3])) note(("mem " + e[2]).c_str(), hx(e[3]), g); }
                    else if (e[1] == "IO") { uint16_t g = rig.io[hx(e[2])]; if (g != hx(e[3])) note(("io " + e[2]).c_str(), hx(e[3]), g); }
                    else if (e[1][0] == 'R' && e[2] != "----") {
                        uint16_t m = e.size() > 3 ? uint16_t(hx(e[3])) : 0xFFFF, g = rig.mem[(regs >> 1) + uint32_t(atoi(e[1].c_str() + 1))];
                        if ((g ^ hx(e[2])) & m) note(e[1].c_str(), hx(e[2]) & m, g & m);
                    }
                }
                n++;
                if (!why.empty()) { wrong++; printf("  %s:%s\n", name.c_str(), why.c_str()); }
                if (!timing.empty() && verbose) printf("  %s:%s\n", name.c_str(), timing.c_str());
            }
        }
        printf("%s: %d tests, %d wrong", argv[f], n, wrong);
        if (clockTests) printf("; %d of %d clock counts differ", clocks, clockTests);
        printf("\n");
        bad += wrong;
    }
    return bad != 0;
}
