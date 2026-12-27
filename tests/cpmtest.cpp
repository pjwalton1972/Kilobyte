// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Osborne 1, Osborne Executive and Kaypro II test harness.
//   cpmtest osborne1|osbexec|kaypro ROMFILE [commands...]
// Commands: disk FILE, disk2 FILE, run FRAMES, type TEXT, key CODE, chord CODE CODE, prn, screen, png FILE, info, state, save FILE, save2 FILE
#include "../app/src/main/cpp/machines/cpm/osborne1.h"
#ifdef HAVE_OSBEXEC
#include "../app/src/main/cpp/machines/cpm/osbexec.h"
#endif
#ifdef HAVE_KAYPRO
#include "../app/src/main/cpp/machines/cpm/kaypro.h"
#endif
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

static std::vector<uint8_t> readFile(const char* p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

static void savePpm(Machine& m, const std::vector<uint32_t>& px, const char* path) {
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", m.width(), m.height());
    for (uint32_t c : px) { uint8_t rgb[3] = {uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)}; fwrite(rgb, 1, 3, f); }
    fclose(f);
}

template <class M> static bool textOf(Machine& m, std::string& s) {
    if (auto* p = dynamic_cast<M*>(&m)) { s = p->screenText(); return true; }
    return false;
}
static std::string text(Machine& m) {
    std::string s;
    if (textOf<Osborne1>(m, s)) return s;
#ifdef HAVE_OSBEXEC
    if (textOf<OsborneExec>(m, s)) return s;
#endif
#ifdef HAVE_KAYPRO
    if (textOf<KayproII>(m, s)) return s;
#endif
    return s;
}
template <class M> static bool typeOf(Machine& m, const std::string& t) {
    if (auto* p = dynamic_cast<M*>(&m)) { p->typeForTest(t); return true; }
    return false;
}
static void type(Machine& m, const std::string& t) {
    if (typeOf<Osborne1>(m, t)) return;
#ifdef HAVE_OSBEXEC
    if (typeOf<OsborneExec>(m, t)) return;
#endif
#ifdef HAVE_KAYPRO
    typeOf<KayproII>(m, t);
#endif
}
template <class M> static bool pcOf(Machine& m, int& pc) {
    if (auto* p = dynamic_cast<M*>(&m)) { pc = p->pcForTest(); return true; }
    return false;
}

int main(int argc, char** argv) {
    if (argc < 3) { fprintf(stderr, "usage: cpmtest osborne1|osbexec|kaypro ROM [commands]\n"); return 1; }
    std::string kind = argv[1];
    std::vector<uint8_t> rom = readFile(argv[2]);
    std::unique_ptr<Machine> m;
    if (kind == "osborne1") m.reset(new Osborne1(rom.data(), rom.size()));
#ifdef HAVE_OSBEXEC
    else if (kind == "osbexec") m.reset(new OsborneExec(rom.data(), rom.size()));
#endif
#ifdef HAVE_KAYPRO
    else if (kind == "kaypro") m.reset(new KayproII(rom.data(), rom.size()));
#endif
    else { fprintf(stderr, "unknown machine\n"); return 1; }
    std::vector<uint32_t> px(size_t(m->width()) * m->height());
    int16_t audio[4000];
    for (int i = 3; i < argc; i++) {
        std::string c = argv[i];
        std::string arg = i + 1 < argc ? argv[i + 1] : "";
        if (c == "disk" || c == "disk2") {
            std::vector<uint8_t> d = readFile(arg.c_str());
            std::string ext = arg.substr(arg.rfind('.') + 1);
            for (auto& ch : ext) ch = char(tolower(ch));
            std::string err;
            if (!m->driveLoad(c == "disk" ? 0 : 1, d.data(), d.size(), ext, err)) printf("disk: %s\n", err.c_str());
            i++;
        } else if (c == "run") {
            int n = atoi(arg.c_str());
            for (int k = 0; k < n; k++) m->runFrame(px.data(), audio, 4000);
            i++;
        } else if (c == "type") {
            std::string t;
            for (size_t k = 0; k < arg.size(); k++) {
                if (arg[k] == '\\' && k + 1 < arg.size() && arg[k + 1] == 'r') { t += '\r'; k++; }
                else t += arg[k];
            }
            type(*m, t);
            i++;
        } else if (c == "key") {
            int k = atoi(arg.c_str());
            m->setKey(k, true);
            for (int f = 0; f < 3; f++) m->runFrame(px.data(), audio, 4000);
            m->setKey(k, false);
            i++;
        } else if (c == "chord") {                       // two keys together, by number
            int k = atoi(arg.c_str()), k2 = atoi(argv[i + 2]);
            m->setKey(k, true); m->setKey(k2, true);
            for (int f = 0; f < 4; f++) m->runFrame(px.data(), audio, 4000);
            m->setKey(k2, false); m->setKey(k, false);
            for (int f = 0; f < 4; f++) m->runFrame(px.data(), audio, 4000);
            i += 2;
        } else if (c == "prn") {
            printf("printed: [%s]\n", m->printer.text().c_str());
        } else if (c == "screen") {
            printf("----\n%s----\n", text(*m).c_str());
        } else if (c == "png") {
            savePpm(*m, px, arg.c_str());
            i++;
        } else if (c == "state") {
            auto st = m->saveState(); printf("state: reload %d\n", m->loadState(st.data(), st.size()));
        } else if (c == "save" || c == "save2") {
            std::vector<uint8_t> d = m->driveImage(c == "save" ? 0 : 1);
            FILE* f = fopen(arg.c_str(), "wb"); if (f) { fwrite(d.data(), 1, d.size(), f); fclose(f); }
            i++;
        } else if (c == "mem") {
            // mem ADDR LEN: bytes as the CPU sees them now, to a file mem.bin
            unsigned a = unsigned(strtol(arg.c_str(), nullptr, 16)), n = unsigned(strtol(argv[i + 2], nullptr, 16));
            auto* bus = dynamic_cast<Z80Bus*>(m.get());
            FILE* f = fopen("mem.bin", "wb");
            for (unsigned k = 0; k < n && bus; k++) { uint8_t b = bus->read(uint16_t(a + k)); fwrite(&b, 1, 1, f); }
            fclose(f);
            i += 2;
        } else if (c == "info") {
            int pc = -1;
            if (!pcOf<Osborne1>(*m, pc)) {
#ifdef HAVE_OSBEXEC
                pcOf<OsborneExec>(*m, pc);
#endif
#ifdef HAVE_KAYPRO
                pcOf<KayproII>(*m, pc);
#endif
            }
            printf("PC=%04X\n", pc);
        }
    }
    return 0;
}
