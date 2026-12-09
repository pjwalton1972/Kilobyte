// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "pcdisk.h"
#include <cstdio>
#include <vector>
static std::vector<uint8_t> rd(const char* p) { FILE* f = fopen(p, "rb"); std::vector<uint8_t> v; fseek(f, 0, SEEK_END); v.resize(ftell(f)); fseek(f, 0, SEEK_SET); fread(v.data(), 1, v.size(), f); fclose(f); return v; }
int main(int argc, char** argv) {
    auto fd = rd("roms/pc-freedos.img");
    std::vector<pcdisk::File> sys, files;
    pcdisk::listFiles(fd, sys, true);
    for (auto& f : sys) if (f.path != "AUTOEXEC.BAT") files.push_back(f);
    std::string ae = "@ECHO OFF\r\nECHO Booted from the CD!\r\nVER\r\n";
    files.push_back({"AUTOEXEC.BAT", std::vector<uint8_t>(ae.begin(), ae.end())});
    for (int i = 2; i + 1 < argc; i += 2) files.push_back({argv[i], rd(argv[i + 1])});
    std::string err;
    auto img = pcdisk::makeFloppy(1474560, files, "KBBOOT", err);
    FILE* o = fopen(argv[1], "wb"); fwrite(img.data(), 1, img.size(), o); fclose(o);
    printf("floppy %zu %s\n", img.size(), err.c_str());
}
