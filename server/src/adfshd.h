// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Makes an ADFS (old map) Winchester image with files in its root directory,
// as Acorn's ACB-4000 discs: 256-byte sectors, 33 to a track. Level 3's
// WFSInit then turns the rest of the disc into a file server disc.
#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace adfshd {

struct File { std::string name; uint32_t load, exec; std::vector<uint8_t> data; };

inline uint8_t checksum(const uint8_t* sec) {
    unsigned s = 255;
    for (int i = 254; i >= 0; i--) {
        if (s > 255) s = (s & 255) + 1;
        s += sec[i];
    }
    return uint8_t(s);
}

inline void put3(uint8_t* p, uint32_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); p[2] = uint8_t(v >> 16); }
inline void put4(uint8_t* p, uint32_t v) { put3(p, v); p[3] = uint8_t(v >> 24); }

// A file's load and execution addresses from its contents: BASIC programs
// load at PAGE and run in BASIC; anything else as given.
inline File basicOr(const std::string& name, const std::vector<uint8_t>& data, uint32_t load, uint32_t exec) {
    if (!data.empty() && data[0] == 0x0D) return {name, 0xFFFF1900, 0xFFFF8023, data};
    return {name, load, exec, data};
}

// Write the image; false if the files don't fit (47 at most, in the root).
inline bool make(const std::string& path, int cylinders, int heads, std::vector<File> files) {
    if (files.size() > 47) return false;
    uint32_t total = uint32_t(cylinders * heads * 33);
    std::sort(files.begin(), files.end(), [](const File& a, const File& b) {
        std::string x = a.name, y = b.name;
        for (auto& c : x) c = char(toupper(c));
        for (auto& c : y) c = char(toupper(c));
        return x < y;
    });
    std::vector<uint8_t> img(size_t(total) * 256, 0);
    uint8_t* d = &img[0x200];                                   // the root directory: sectors 2-6
    d[1] = 'H'; d[2] = 'u'; d[3] = 'g'; d[4] = 'o';
    uint32_t sec = 7;
    for (size_t n = 0; n < files.size(); n++) {
        const File& f = files[n];
        uint8_t* e = d + 5 + n * 26;
        std::string nm = f.name.substr(0, 10);
        for (size_t i = 0; i < 10; i++) e[i] = i < nm.size() ? uint8_t(nm[i]) : i == nm.size() ? 0x0D : 0;
        e[0] |= 0x80; e[1] |= 0x80;                             // readable, writable
        put4(e + 10, f.load); put4(e + 14, f.exec); put4(e + 18, uint32_t(f.data.size()));
        put3(e + 22, sec);
        if ((size_t(sec) * 256 + f.data.size()) > img.size()) return false;
        std::copy(f.data.begin(), f.data.end(), img.begin() + long(sec) * 256);
        sec += uint32_t((f.data.size() + 255) / 256);
    }
    d[0x4CC] = '$'; d[0x4CD] = 0x0D; put3(d + 0x4D6, 2);
    d[0x4D9] = '$'; d[0x4DA] = 0x0D;
    d[0x4FB] = 'H'; d[0x4FC] = 'u'; d[0x4FD] = 'g'; d[0x4FE] = 'o';
    uint8_t* s0 = &img[0]; uint8_t* s1 = &img[256];             // the free space map
    put3(s0, sec); put3(s1, total - sec);
    put3(s0 + 0xFC, total);
    s1[0xFB] = 0x12; s1[0xFC] = 0x34;                           // disc ID
    s1[0xFE] = 3;                                               // one free space entry
    s0[0xFF] = checksum(s0); s1[0xFF] = checksum(s1);
    FILE* o = fopen(path.c_str(), "wb");
    if (!o) return false;
    bool ok = fwrite(img.data(), 1, img.size(), o) == img.size();
    return fclose(o) == 0 && ok;
}

}  // namespace adfshd
