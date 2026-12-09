// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "../app/src/main/cpp/core/gcr.h"
#include <cstdio>
#include <vector>
#include <string>
static int off(int t, int s) { int o = 0; for (int x = 1; x < t; x++) o += x <= 17 ? 21 : x <= 24 ? 19 : x <= 30 ? 18 : 17; return (o + s) * 256; }
int main(int argc, char** argv) {
    FILE* f = fopen(argv[1], "rb"); std::vector<uint8_t> d(400000); size_t n = fread(d.data(), 1, d.size(), f); fclose(f);
    std::vector<uint8_t> img; std::string err; gcrToD64(d.data(), n, img, err);
    for (int s : {0, 1}) {
        printf("18/%d:", s);
        for (int i = 0; i < 64; i++) printf("%s%02X", i % 32 ? " " : "\n  ", img[off(18, s) + i]);
        printf("\n");
    }
    printf("BAM name: "); for (int i = 0x90; i < 0xA6; i++) putchar(img[off(18,0)+i] >= 32 && img[off(18,0)+i] < 128 ? img[off(18,0)+i] : '.'); printf("\n");
}
