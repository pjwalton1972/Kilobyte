// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs voodoo.c in the Pentium PC and checks its Voodoo card's fitting:
//   voodoorun floppy.img ROMS [picture.ppm]
// The program's report must match the same source compiled for this computer and run straight
// on to a card of its own, drawn literally, and so must the last picture. Then: the time a
// frame takes, saved states in the middle of the action, and the speed with the card's
// worker threads (0-3). JIT=0 interprets.
// Build: voodoorun.cpp with the sources of machines/pc486 and core that sources.cmake lists.
#include "pc486.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

// ---- voodoo.c on the host
#define HOST
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
static Voodoo* direct; static double directTime; static std::string directOut;
static void wr(u32 a, u32 v) { if (a & 3) { direct->write16(a, u16(v)); direct->write16(a + 2, u16(v >> 16)); } else direct->write32(a, v); }
static u32 rd(u32 a) { directTime += 1e-6; return a & 3 ? direct->read16(a) | u32(direct->read16(a + 2)) << 16 : direct->read32(a); }
static void wr16(u32 a, u32 v) { direct->write16(a, u16(v)); }
static u32 rd16(u32 a) { return direct->read16(a); }
static void wr8(u32 a, u32 v) { direct->write8(a, u8(v)); }
static u32 rd8(u32 a) { return direct->read8(a); }
static void wrf(u32 a, float f) { u32 v; memcpy(&v, &f, 4); wr(a, v); }
static void copy(u32 a, const u32* p, u32 n) { if (a & 2) for (const u16* q = reinterpret_cast<const u16*>(p); n--; a += 4, q += 2) { wr16(a, q[0]); wr16(a + 2, q[1]); } else for (; n--; a += 4) wr(a, *p++); }
static u32 copyBack(u32* p, u32 a, u32 n) { for (; n--; a += 4) *p++ = rd(a); return 0; }
static void pciw(int reg, u32 v) { direct->cfgWrite32(reg, v); }
static u32 clocks() { return u32(directTime * 1e6); }
static void ch(char c) { directOut += c; }
static void str(const char* s) { directOut += s; }
static void hex(u32 v, int n) { while (n--) ch("0123456789ABCDEF"[(v >> (4 * n)) & 15]); }
static int fails;
static void check(const char* what, int ok) { str(what); str(ok ? ": ok\n" : ": FAILED\n"); if (!ok) fails++; }
static void eq(const char* what, u32 got, u32 want) { check(what, got == want); }
#define main guest
#include "voodoo.c"
#undef main

// ---- the PC
static std::vector<uint8_t> file(const std::string& p) {
    std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { perror(p.c_str()); exit(1); }
    fseek(f, 0, SEEK_END); v.resize(size_t(ftell(f))); rewind(f); if (fread(v.data(), 1, v.size(), f) != v.size()) exit(1); fclose(f); return v;
}
static double hostTime() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static int bad;
static void test(const char* what, bool ok) { printf("%s: %s\n", what, ok ? "ok" : "FAILED"); bad += !ok; }

struct Pc {
    std::unique_ptr<Pc486> m;
    std::vector<uint32_t> px = std::vector<uint32_t>(1600 * 1200);
    int16_t audio[8192];
    double emulated = 0; int frames = 0;
    explicit Pc(const std::string& roms) {
        auto b = file(roms + "/seabios.bin"), v = file(roms + "/vgabios-cirrus.bin");
        b.insert(b.end(), v.begin(), v.end());
        m.reset(new Pc486(b.data(), b.size(), Pc486::BOARD_P5));
        m->paced = false;
        if (getenv("JIT") && !strcmp(getenv("JIT"), "0")) m->cpuForTest().useJit(false);
    }
    void boot(const std::vector<uint8_t>& disk) { std::string e; m->load(disk.data(), disk.size(), "img", true, e); }
    void frame() { m->runFrame(px.data(), audio, 8192); emulated += 1 / m->frameRate(); frames++; }
    bool said(const char* s) const { return m->debugOut.find(s) != std::string::npos; }
    bool until(const char* s, int limit) { for (int i = 0; i < limit; i++) { if (said(s)) return true; frame(); } return said(s); }
};
static std::vector<uint8_t> cardState(Pc& p) { std::vector<uint8_t> v; StateIO s(v); p.m->voodooForTest()->serialize(s); return v; }
// What the program said, without the parts only the PC has
static std::string lines(const std::string& s) {
    std::string o; size_t a = s.find("Voodoo Graphics\n");
    static const char* only[] = { "identity", "revision", "16 MB", "placed", "clocks", "retrace rate", "held", "ALL PASSED" };
    while (a != std::string::npos && a < s.size()) {
        size_t e = s.find('\n', a); std::string l = s.substr(a, e - a); a = e == std::string::npos ? e : e + 1;
        bool skip = false; for (auto* p : only) skip |= l.compare(0, strlen(p), p) == 0;
        if (!skip) o += l + "\n";
    }
    return o;
}

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    auto disk = file(argv[1]); const std::string roms = argv[2];
    Pc pc(roms); pc.boot(disk);
    if (!pc.m->voodooForTest()) { printf("no card\n"); return 1; }
    test("reaches the drawing", pc.until("drawing\n", 1500));
    const double hz = pc.m->frameRate(); const uint32_t s0 = pc.m->voodooForTest()->swapCount(); int f0 = pc.frames; double e0 = pc.emulated;
    for (int i = 0; i < 60; i++) pc.frame();
    printf("%.2f Hz; 60 frames shown, %u swaps, %.4f s\n", hz, pc.m->voodooForTest()->swapCount() - s0, pc.emulated - e0); (void)f0;
    test("the frame rate is the card's", std::abs(pc.m->frameRate() - pc.m->voodooForTest()->refreshHz()) < 0.01 && pc.m->width() == 640 && pc.m->height() == 480);
    // Each shown frame is a new picture, as each has a swap
    int same = 0; std::vector<uint32_t> last(pc.px.begin(), pc.px.begin() + 640 * 480);
    uint32_t c0 = pc.m->voodooForTest()->swapCount();
    for (int i = 0; i < 40; i++) { pc.frame(); same += !memcmp(last.data(), pc.px.data(), last.size() * 4); last.assign(pc.px.begin(), pc.px.begin() + 640 * 480); }
    printf("40 shown frames: %u swaps, %d the same as the one before\n", pc.m->voodooForTest()->swapCount() - c0, same);
    test("no doubled frames", same == int(40 - (pc.m->voodooForTest()->swapCount() - c0)));
    // Saved in mid-scene, into another PC which has been doing something else
    auto st = pc.m->saveState();
    Pc two(roms); two.boot(disk); for (int i = 0; i < 37; i++) two.frame();
    test("state loads", two.m->loadState(st.data(), st.size()));
    test("fits back in", two.m->voodooForTest() && two.m->voodooForTest()->active() && cardState(two) == cardState(pc));
    pc.m->loadState(st.data(), st.size());
    bool alike = true;
    for (int i = 0; i < 30; i++) { pc.frame(); two.frame(); if (i > 1) alike &= !memcmp(pc.px.data(), two.px.data(), 640 * 480 * 4); }
    test("carry on alike", alike);
    test("finishes", pc.until("ALL PASSED\n", 3000) || pc.said("SOME FAILED\n")); test("passes", pc.said("ALL PASSED\n"));
    for (int i = 0; i < 3; i++) pc.frame();
    test("finishes after loading", two.until("ALL PASSED\n", 3000)); for (int i = 0; i < 3; i++) two.frame();

    Voodoo::Options o; o.threads = 0;
    Voodoo card(o); direct = &card; card.clock = [] { return directTime; }; card.setReference(true);
    card.cfgWrite32(4, 2); guest();
    std::vector<uint32_t> want(1024 * 1024); int w, h;
    directTime += 0.05; card.render(want.data(), w, h);
    std::string a = lines(pc.m->debugOut), b = lines(directOut);
    test("reports agree", a == b && !fails); if (a != b) printf("--- PC\n%s--- direct\n%s", pc.m->debugOut.c_str(), directOut.c_str());
    test("last picture agrees", w == 640 && h == 480 && !memcmp(want.data(), pc.px.data(), 640 * 480 * 4));
    test("last picture agrees after loading", !memcmp(want.data(), two.px.data(), 640 * 480 * 4));
    size_t at = pc.m->debugOut.find("frame 000"); printf("%s", pc.m->debugOut.substr(at).c_str());
    if (argc > 3) { FILE* f = fopen(argv[3], "wb"); fprintf(f, "P6 640 480 255\n"); for (int i = 0; i < 640 * 480; i++) { uint8_t q[3] = { uint8_t(pc.px[size_t(i)] >> 16), uint8_t(pc.px[size_t(i)] >> 8), uint8_t(pc.px[size_t(i)]) }; fwrite(q, 1, 3, f); } fclose(f); }

    for (int t = 0; t < 4; t++) {
        Pc p(roms); p.m->voodooForTest()->setThreads(t); p.boot(disk); p.until("drawing\n", 1500);
        double h0 = hostTime(), em = p.emulated; clock_t c = clock(); uint32_t s = p.m->voodooForTest()->swapCount();
        while (!p.said("drawn\n") && p.frames < 5000) p.frame();
        printf("%d workers: %.2f emulated seconds a second, %.2f a second of processor time; %.1f swaps an emulated second\n", t, (p.emulated - em) / (hostTime() - h0),
               (p.emulated - em) / (double(clock() - c) / CLOCKS_PER_SEC), (p.m->voodooForTest()->swapCount() - s) / (p.emulated - em));
    }
    printf(bad ? "FAILED: %d\n" : "all passed\n", bad);
    return bad != 0;
}
