// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "../app/src/main/cpp/core/gcr.h"
#include <cstdio>
#include <vector>
#include <string>
int main(int argc, char** argv) {
    FILE* f = fopen(argv[1], "rb"); std::vector<uint8_t> d(400000); size_t n = fread(d.data(), 1, d.size(), f); fclose(f);
    GcrTracks t; std::string err; loadGcrTracks(d.data(), n, t, err);
    int ht = atoi(argv[2]);
    auto& tr = t[ht]; int ff = 0; for (auto b : tr) ff += b == 0xFF;
    printf("ht%d size=%zu ff=%d first:", ht, tr.size(), ff);
    for (int i = 0; i < 24; i++) printf(" %02X", tr[i]);
    printf("\n");
}
