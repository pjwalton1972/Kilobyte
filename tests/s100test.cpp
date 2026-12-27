// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Altair 8800 / IMSAI 8080 tests. Usage:
//   s100test [-imsai] [disc.dsk | prog.hex | prog.bin] [frames] [type TEXT frames]... [diskb B.dsk] [disc out] [saveb out] [hex F] [prn] [state] [png out.png]
//   s100test -selftest    (a made-up boot disc, and a program toggled in on the switches)
#include "../app/src/main/cpp/machines/s100/s100.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <memory>

static std::vector<uint8_t> readFile(const char* p) {
    std::vector<uint8_t> v; FILE* f = fopen(p, "rb"); if (!f) return v;
    uint8_t b[65536]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) v.insert(v.end(), b, b + n); fclose(f); return v;
}
static void savePpm(const char* path, const uint32_t* px, int w, int h) {
    FILE* f = fopen(path, "wb"); if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) { uint8_t c[3] = {uint8_t(px[i] >> 16), uint8_t(px[i] >> 8), uint8_t(px[i])}; fwrite(c, 1, 3, f); }
    fclose(f);
}
static std::vector<uint32_t> pix(S100::W * S100::H);
static int16_t aud[4096];
static void run(S100& m, int frames) { for (int i = 0; i < frames; i++) m.runFrame(pix.data(), aud, 4096); }
static void key(S100& m, int k) { m.setKey(k, true); m.runFrame(pix.data(), aud, 4096); m.setKey(k, false); }

static int selftest() {
    int fails = 0;
    // 1. a boot disc: sector 0 of track 0 holds a program that prints through the 2SIO and halts
    std::vector<uint8_t> disc(337568, 0xE5);
    const uint8_t prog[] = {0x21, 0x10, 0x00,             // LXI H,msg
                            0x7E, 0xB7, 0xCA, 0x0F, 0x00, // MOV A,M / ORA A / JZ done
                            0xD3, 0x11, 0x23, 0xC3, 0x03, 0x00, 0x00, // OUT 11h / INX H / JMP loop
                            0x76};                        // done: HLT
    for (int s = 0; s < 32 * 6; s++) disc[size_t(s) * 137] = 0x80;
    uint8_t* sec0 = disc.data() + 3;
    memset(sec0, 0, 128);
    memcpy(sec0, prog, sizeof prog);
    memcpy(sec0 + 0x10, "HELLO FROM THE DISC\r\n", 22);
    auto mp = std::make_unique<S100>();
    S100& m = *mp;
    std::string err;
    if (!m.load(disc.data(), disc.size(), "dsk", true, err)) { printf("load: %s\n", err.c_str()); return 1; }
    run(m, 120);
    std::string t = m.screenText();
    bool ok = t.find("HELLO FROM THE DISC") != std::string::npos;
    printf("boot loader: %s (PC %04X)\n", ok ? "ok" : "FAILED", m.pcForTest());
    fails += !ok;

    // 2. toggled in on the front panel: at 0000h, MVI A,'*' / OUT 11h / JMP 0000h
    auto pp = std::make_unique<S100>(S100::IMSAI);
    S100& p = *pp;
    auto setSw = [&](int v) { p.setKey(S100::SW_CLEAR_ALL, true); for (int b = 0; b < 16; b++) if (v >> b & 1) p.setKey(S100::SW_ADDR + b, true); };
    setSw(0); key(p, S100::SW_EXAMINE);
    const uint8_t code[] = {0x3E, '*', 0xD3, 0x11, 0xC3, 0x00, 0x00};
    for (size_t i = 0; i < sizeof code; i++) { setSw(code[i]); key(p, i == 0 ? S100::SW_DEPOSIT : S100::SW_DEPOSIT_NEXT); }
    setSw(0); key(p, S100::SW_EXAMINE); key(p, S100::SW_RUN);
    run(p, 2);
    t = p.screenText();
    ok = t.find("****") != std::string::npos;
    printf("front panel: %s\n", ok ? "ok" : "FAILED");
    fails += !ok;
    run(p, 1);
    savePpm("/tmp/s100-imsai.ppm", pix.data(), S100::W, S100::H);
    run(m, 1);
    savePpm("/tmp/s100-altair.ppm", pix.data(), S100::W, S100::H);

    // 3. the state comes back
    auto st = m.saveState();
    auto m2 = std::make_unique<S100>();
    ok = m2->loadState(st.data(), st.size()) && m2->screenText() == m.screenText();
    printf("save state: %s\n", ok ? "ok" : "FAILED");
    fails += !ok;
    return fails;
}

int main(int argc, char** argv) {
    if (argc > 1 && !strcmp(argv[1], "-selftest")) return selftest();
    int i = 1, model = S100::ALTAIR;
    bool vdm = false;
    if (i < argc && !strcmp(argv[i], "-imsai")) { model = S100::IMSAI; i++; }
    if (i < argc && !strcmp(argv[i], "-vdm")) { vdm = true; i++; }
    auto mp = std::make_unique<S100>(model);
    S100& m = *mp;
    if (vdm) m.setOption(OPT_VDM1, 1);
    std::string err;
    if (i < argc && argv[i][0] != '-' && !isdigit((unsigned char)argv[i][0]) && strcmp(argv[i], "type") && strcmp(argv[i], "png")) {
        auto d = readFile(argv[i]);
        std::string ext = argv[i]; ext = ext.substr(ext.rfind('.') + 1);
        for (auto& c : ext) c = char(tolower(c));
        if (!m.load(d.data(), d.size(), ext, true, err)) { printf("load: %s\n", err.c_str()); return 1; }
        i++;
    }
    for (; i < argc; i++) {
        if (!strcmp(argv[i], "type") && i + 2 < argc) { m.typeForTest(argv[i + 1]); run(m, atoi(argv[i + 2])); i += 2; }
        else if (!strcmp(argv[i], "disc") && i + 1 < argc) { auto t = m.driveImage(0); FILE* f = fopen(argv[++i], "wb"); fwrite(t.data(), 1, t.size(), f); fclose(f); printf("disc: %zu bytes\n", t.size()); }
        else if (!strcmp(argv[i], "diskb") && i + 1 < argc) { auto t = readFile(argv[++i]); if (!m.driveLoad(1, t.data(), t.size(), "dsk", err)) printf("drive B: %s\n", err.c_str()); }
        else if (!strcmp(argv[i], "saveb") && i + 1 < argc) { auto t = m.driveImage(1); FILE* f = fopen(argv[++i], "wb"); fwrite(t.data(), 1, t.size(), f); fclose(f); }
        else if (!strcmp(argv[i], "hex") && i + 1 < argc) { auto t = readFile(argv[++i]); if (!m.load(t.data(), t.size(), "hex", true, err)) printf("hex: %s\n", err.c_str()); }
        else if (!strcmp(argv[i], "prn")) printf("printed: [%s]\n", m.printer.text().c_str());
        else if (!strcmp(argv[i], "state")) { auto st = m.saveState(); printf("state: reload %d\n", m.loadState(st.data(), st.size())); }
        else if (!strcmp(argv[i], "png") && i + 1 < argc) { savePpm(argv[i + 1], pix.data(), S100::W, S100::H); i++; }
        else run(m, atoi(argv[i]));
    }
    printf("%s", m.screenText().c_str());
    printf("[PC %04X, %s]\n", m.pcForTest(), m.runningForTest() ? "running" : "stopped");
}
