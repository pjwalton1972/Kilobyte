// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "../app/src/main/cpp/core/gcr.h"
#include <cstdio>
#include <vector>
#include <string>
int main(int argc, char** argv) {
    FILE* f = fopen(argv[1], "rb"); std::vector<uint8_t> d(400000); size_t n = fread(d.data(), 1, d.size(), f); fclose(f);
    std::vector<uint8_t> img; std::string err; GcrStats st;
    bool ok = gcrToD64(d.data(), n, img, err, &st);
    printf("decode ok=%d err='%s' tracks=%d good=%d bad=%d\n", ok, err.c_str(), st.tracks, st.sectorsGood, st.sectorsBad);
    GcrTracks t; loadGcrTracks(d.data(), n, t, err);
    for (int ht = 2; ht <= 84; ht += 2) if (!t[ht].empty()) printf("T%d:%zu ", ht / 2, t[ht].size());
    printf("\n");
    if (ok) {   // directory names
        int off = 0; for (int tr = 1; tr < 18; tr++) off += 21; off = (off + 1) * 256;
        for (int e = 0; e < 8; e++) { const uint8_t* p = &img[off + e * 32]; if (!p[2]) continue; printf("  type %02X '", p[2]); for (int i = 5; i < 21 && p[i] != 0xA0; i++) putchar(p[i]); printf("' T%d S%d\n", p[3], p[4]); }
    }
}
