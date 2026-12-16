// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
// TeleDisk and ImageDisk images (read by SectorDisk) turned into an extended
// DSK for the uPD765 machines.
#include "sectordisk.h"
#include <map>
#include <vector>
#include <cstring>
#include <algorithm>

inline std::vector<uint8_t> sectorsToEdsk(const std::vector<SectorDisk::Sec>& secs) {
    std::map<std::pair<int, int>, std::vector<const SectorDisk::Sec*>> tracks;
    int maxC = 0, maxH = 0;
    for (auto& k : secs) { tracks[{k.c, k.h}].push_back(&k); maxC = std::max(maxC, k.c); maxH = std::max(maxH, k.h); }
    int nt = maxC + 1, ns = maxH + 1;
    std::vector<uint8_t> out(256, 0);
    memcpy(out.data(), "EXTENDED CPC DSK File\r\nDisk-Info\r\n", 34);
    memcpy(out.data() + 34, "Kilobyte      ", 14);
    out[48] = uint8_t(nt); out[49] = uint8_t(ns);
    for (int c = 0; c < nt; c++)
        for (int h = 0; h < ns; h++) {
            auto it = tracks.find({c, h});
            if (it == tracks.end()) continue;
            auto& list = it->second;
            size_t dataLen = 0;
            for (auto* k : list) dataLen += size_t(k->size);
            size_t blk = 256 + dataLen;
            blk = (blk + 255) & ~size_t(255);
            out[52 + c * ns + h] = uint8_t(blk >> 8);
            size_t base = out.size();
            out.resize(base + blk, 0);
            uint8_t* t = &out[base];
            memcpy(t, "Track-Info\r\n", 12);
            t[16] = uint8_t(c); t[17] = uint8_t(h);
            int n = list.empty() ? 2 : (list[0]->size >= 1024 ? 3 : list[0]->size >= 512 ? 2 : list[0]->size >= 256 ? 1 : 0);
            t[20] = uint8_t(n); t[21] = uint8_t(list.size()); t[22] = 0x4E; t[23] = 0xE5;
            size_t pos = 256;
            for (size_t i = 0; i < list.size() && i < 29; i++) {
                auto* k = list[i];
                uint8_t* e = t + 24 + i * 8;
                int kn = k->size >= 1024 ? 3 : k->size >= 512 ? 2 : k->size >= 256 ? 1 : 0;
                e[0] = uint8_t(k->c); e[1] = uint8_t(k->h); e[2] = uint8_t(k->s); e[3] = uint8_t(kn);
                e[6] = uint8_t(k->size & 0xFF); e[7] = uint8_t(k->size >> 8);
                std::vector<uint8_t> b = k->d; b.resize(size_t(k->size), 0xE5);
                memcpy(t + pos, b.data(), b.size());
                pos += b.size();
            }
        }
    return out;
}

