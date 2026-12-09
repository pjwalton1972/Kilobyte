// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// pcdisktest: hd OUT MB SRC.img [extra files as PATH=FILE]... | floppy OUT BYTES ... | ls IMG
#include "../app/src/main/cpp/machines/pc/pcdisk.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
static std::vector<uint8_t> rd(const std::string& p) { std::vector<uint8_t> v; FILE* f = fopen(p.c_str(), "rb"); if (!f) { printf("can't open %s\n", p.c_str()); exit(1);} fseek(f,0,SEEK_END); v.resize(ftell(f)); fseek(f,0,SEEK_SET); if (fread(v.data(),1,v.size(),f)) {} fclose(f); return v; }
int main(int argc, char** argv) {
    std::string cmd = argv[1];
    if (cmd == "ls") {
        std::vector<pcdisk::File> files;
        if (!pcdisk::listFiles(rd(argv[2]), files, true)) { printf("not FAT\n"); return 1; }
        for (auto& f : files) printf("%-30s %zu\n", f.path.c_str(), f.data.size());
        return 0;
    }
    std::vector<pcdisk::File> files;
    pcdisk::listFiles(rd(argv[4]), files, true);
    for (int i = 5; i < argc; i++) { std::string a = argv[i]; size_t eq = a.find('='); files.push_back({a.substr(0, eq), rd(a.substr(eq + 1))}); }
    std::string err;
    std::vector<uint8_t> img = cmd == "hd" ? pcdisk::makeHardDisk(atoi(argv[3]), files, "KILOBYTE", err)
                                           : pcdisk::makeFloppy(size_t(atol(argv[3])), files, "KILOBYTE", err);
    if (img.empty()) { printf("error: %s\n", err.c_str()); return 1; }
    FILE* o = fopen(argv[2], "wb"); fwrite(img.data(), 1, img.size(), o); fclose(o);
    printf("%zu bytes\n", img.size());
}
