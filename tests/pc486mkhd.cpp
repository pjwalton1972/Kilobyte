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
    for (auto& f : sys) { printf("%s %zu\n", f.path.c_str(), f.data.size()); if (f.path != "AUTOEXEC.BAT" && f.path != "CONFIG.SYS") files.push_back(f); }
    for (int i = 3; i + 1 < argc; i += 2) files.push_back({argv[i], rd(argv[i + 1])});
    std::string cs = "SWITCHES=/F\r\nIDLEHALT=1\r\nSHELL=COMMAND.COM /E:1024 /P\r\nFILES=40\r\nBUFFERS=20\r\nLASTDRIVE=Z\r\n";
    files.push_back({"CONFIG.SYS", std::vector<uint8_t>(cs.begin(), cs.end())});
    std::string ae = "@ECHO OFF\r\nPROMPT $P$G\r\nPATH C:\\\r\nSET BLASTER=A220 I5 D1 H5 T6\r\nCTMOUSE\r\n";
    files.push_back({"AUTOEXEC.BAT", std::vector<uint8_t>(ae.begin(), ae.end())});
    std::string err;
    auto img = pcdisk::makeHardDisk(atoi(argv[1]), files, "KILOBYTE", err);
    if (img.empty()) { printf("err %s\n", err.c_str()); return 1; }
    FILE* o = fopen(argv[2], "wb"); fwrite(img.data(), 1, img.size(), o); fclose(o);
    printf("made %zu bytes\n", img.size());
}
