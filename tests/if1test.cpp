// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// if1test: a 48K Spectrum with Interface 1 runs a BASIC program against a
// Microdrive cartridge, then prints the screen.
//   if1test ROMDIR in.mdr|blank out.mdr FRAMES "10 FORMAT \"m\";1;\"X\"" ...
// Lines are typed in plain text; keywords are tokenised here.
#include "../app/src/main/cpp/machines/spectrum/spectrum.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static std::vector<uint8_t> readFile(const std::string& p) {
    std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) return v;
    fseek(f, 0, SEEK_END); v.resize(size_t(ftell(f))); fseek(f, 0, SEEK_SET);
    if (fread(v.data(), 1, v.size(), f) != v.size()) v.clear();
    fclose(f); return v;
}

static const char* TOKENS[] = {   // 0xA5..0xFF
    "RND", "INKEY$", "PI", "FN", "POINT", "SCREEN$", "ATTR", "AT", "TAB", "VAL$", "CODE", "VAL", "LEN", "SIN", "COS",
    "TAN", "ASN", "ACS", "ATN", "LN", "EXP", "INT", "SQR", "SGN", "ABS", "PEEK", "IN", "USR", "STR$", "CHR$", "NOT",
    "BIN", "OR", "AND", "<=", ">=", "<>", "LINE", "THEN", "TO", "STEP", "DEF FN", "CAT", "FORMAT", "MOVE", "ERASE",
    "OPEN #", "CLOSE #", "MERGE", "VERIFY", "BEEP", "CIRCLE", "INK", "PAPER", "FLASH", "BRIGHT", "INVERSE", "OVER",
    "OUT", "LPRINT", "LLIST", "STOP", "READ", "DATA", "RESTORE", "NEW", "BORDER", "CONTINUE", "DIM", "REM", "FOR",
    "GO TO", "GO SUB", "INPUT", "LOAD", "LIST", "LET", "PAUSE", "NEXT", "POKE", "PRINT", "PLOT", "RUN", "SAVE",
    "RANDOMIZE", "IF", "CLS", "DRAW", "CLEAR", "RETURN", "COPY" };

// One program line, tokenised, with each number's hidden 5-byte form.
static std::vector<uint8_t> tokenise(const std::string& text) {
    size_t i = 0;
    int number = atoi(text.c_str());
    while (i < text.size() && text[i] >= '0' && text[i] <= '9') i++;
    while (i < text.size() && text[i] == ' ') i++;
    std::vector<uint8_t> body;
    bool quoted = false;
    while (i < text.size()) {
        char c = text[i];
        if (c == '"') { quoted = !quoted; body.push_back(uint8_t(c)); i++; continue; }
        if (!quoted) {
            int best = -1; size_t bestLen = 0;
            for (int t = 0; t < 91; t++) {
                size_t n = strlen(TOKENS[t]);
                if (n > bestLen && text.compare(i, n, TOKENS[t]) == 0) {
                    bool alpha = isalpha(uint8_t(TOKENS[t][0]));
                    if (alpha && i > 0 && isalpha(uint8_t(text[i - 1]))) continue;
                    if (alpha && i + n < text.size() && isalpha(uint8_t(text[i + n])) && TOKENS[t][n - 1] != '$') continue;
                    best = t; bestLen = n;
                }
            }
            if (best >= 0) {
                body.push_back(uint8_t(0xA5 + best));
                i += bestLen;
                while (i < text.size() && text[i] == ' ') i++;
                continue;
            }
            if (isdigit(uint8_t(c)) && (i == 0 || !isalpha(uint8_t(text[i - 1])))) {
                size_t j = i;
                while (j < text.size() && isdigit(uint8_t(text[j]))) j++;
                unsigned v = unsigned(atoi(text.substr(i, j - i).c_str()));
                body.insert(body.end(), text.begin() + long(i), text.begin() + long(j));
                body.insert(body.end(), { 0x0E, 0x00, 0x00, uint8_t(v), uint8_t(v >> 8), 0x00 });
                i = j;
                continue;
            }
        }
        body.push_back(uint8_t(c));
        i++;
    }
    body.push_back(0x0D);
    std::vector<uint8_t> line = { uint8_t(number >> 8), uint8_t(number), uint8_t(body.size()), uint8_t(body.size() >> 8) };
    line.insert(line.end(), body.begin(), body.end());
    return line;
}

static uint16_t peek16(Spectrum& m, uint16_t a) { return uint16_t(m.read(a) | (m.read(uint16_t(a + 1)) << 8)); }
static void poke16(Spectrum& m, uint16_t a, uint16_t v) { m.write(a, uint8_t(v)); m.write(uint16_t(a + 1), uint8_t(v >> 8)); }

static void printScreen(Spectrum& m) {
    for (int row = 0; row < 24; row++) {
        std::string s;
        for (int col = 0; col < 32; col++) {
            uint8_t cell[8];
            for (int l = 0; l < 8; l++) cell[l] = m.read(uint16_t(0x4000 + ((row & 0x18) << 8) + ((row & 7) << 5) + (l << 8) + col));
            char ch = '?';
            for (int c = 32; c < 128; c++) {
                bool same = true, inv = true;
                for (int l = 0; l < 8; l++) { uint8_t f = m.read(uint16_t(0x3D00 + (c - 32) * 8 + l)); same &= cell[l] == f; inv &= cell[l] == uint8_t(~f); }
                if (same || inv) { ch = char(c); break; }
            }
            s += ch;
        }
        while (!s.empty() && s.back() == ' ') s.pop_back();
        printf("|%s\n", s.c_str());
    }
}

int main(int argc, char** argv) {
    if (argc < 5) { fprintf(stderr, "if1test ROMDIR in.mdr|blank out.mdr FRAMES lines...\n"); return 2; }
    std::string dir = argv[1];
    std::vector<uint8_t> roms;
    for (const char* n : { "spectrum48.rom", "spectrum128-0.rom", "spectrum128-1.rom", "spectrum-plus3.rom",
                           "spectrum-plus2.rom", "spectrum-pentagon.rom", "spectrum-trdos.rom", "spectrum-if1.rom" }) {
        auto r = readFile(dir + "/" + n);
        roms.insert(roms.end(), r.begin(), r.end());
    }
    static Spectrum m(roms.data(), roms.size(), Spectrum::MODEL_48K);
    std::vector<uint8_t> cart = std::string(argv[2]) == "blank" ? Interface1::blank() : readFile(argv[2]);
    std::string err;
    if (!m.load(cart.data(), cart.size(), "mdr", false, err)) { printf("mdr: %s\n", err.c_str()); return 1; }
    m.reset();
    static uint32_t px[320 * 240]; static int16_t au[4096];
    for (int f = 0; f < 150; f++) m.runFrame(px, au, 4096);

    // The program goes at PROG, with an empty variables area and edit line after it.
    std::vector<uint8_t> prog;
    for (int i = 5; i < argc; i++) { auto l = tokenise(argv[i]); prog.insert(prog.end(), l.begin(), l.end()); }
    uint16_t at = peek16(m, 23635);
    for (size_t i = 0; i < prog.size(); i++) m.write(uint16_t(at + i), prog[i]);
    uint16_t vars = uint16_t(at + prog.size());
    m.write(vars, 0x80);
    uint16_t eline = uint16_t(vars + 1);
    m.write(eline, 0x0D); m.write(uint16_t(eline + 1), 0x80);
    poke16(m, 23627, vars); poke16(m, 23641, eline); poke16(m, 23643, eline);   // K_CUR too
    uint16_t work = uint16_t(eline + 2);
    poke16(m, 23649, work); poke16(m, 23651, work); poke16(m, 23653, work);

    if (getenv("DEBUG")) printf("PROG=%u VARS=%u ELINE=%u first=%02X %02X %02X %02X\n", peek16(m, 23635), peek16(m, 23627), peek16(m, 23641), m.read(at), m.read(at + 1), m.read(at + 2), m.read(at + 3));
    // RUN
    m.setKey(13, true); for (int f = 0; f < 4; f++) m.runFrame(px, au, 4096); m.setKey(13, false);
    for (int f = 0; f < 8; f++) m.runFrame(px, au, 4096);
    m.setKey(Spectrum::KEY_ENTER, true); for (int f = 0; f < 4; f++) m.runFrame(px, au, 4096); m.setKey(Spectrum::KEY_ENTER, false);
    int frames = atoi(argv[4]);
    for (int f = 0; f < frames; f++) m.runFrame(px, au, 4096);
    printScreen(m);
    auto out = m.diskImage();
    FILE* o = fopen(argv[3], "wb"); if (o) { fwrite(out.data(), 1, out.size(), o); fclose(o); }
    return 0;
}
