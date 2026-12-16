// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Floppy images for the CP/M portables (Osborne 1 and Executive, Kaypro II):
// TeleDisk (.TD0), ImageDisk (.IMD) or plain sector images (.IMG, .DSK),
// loaded into a WdDisk with each sector's own ID, so discs whose sectors
// start at 0 (the Kaypro's) work. Images are saved back as .IMD unless they
// came in as plain sectors.
#pragma once
#include "../../core/wd177x.h"
#include "../rm/rmdisk.h"
#include "../rainbow/sectordisk.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace cpmdisk {

struct Geometry { size_t bytes; int tracks, sides, sectors, size, first; };

// A plain image: the first geometry of the list whose size matches.
inline bool loadPlain(WdDisk& d, const uint8_t* p, size_t n, const std::vector<Geometry>& geos, std::string& err) {
    for (const Geometry& g : geos) {
        if (n != g.bytes) continue;
        d = WdDisk();
        d.data.assign(p, p + n);
        d.tracks = g.tracks; d.sides = g.sides; d.sectors = g.sectors; d.secSize = g.size; d.firstSector = g.first;
        return true;
    }
    err = "Not a disk image this computer can read (" + std::to_string(n) + " bytes)";
    return false;
}

// imdMode gets the IMD recording mode to save with (-1: save as plain sectors).
inline bool load(WdDisk& d, const uint8_t* p, size_t n, const std::string& ext, const std::vector<Geometry>& geos,
                 int& imdMode, std::string& err) {
    imdMode = -1;
    bool td0 = ext == "td0" || (n > 12 && (memcmp(p, "TD", 2) == 0 || memcmp(p, "td", 2) == 0) && p[2] == 0);
    if (td0) {
        SectorDisk s;
        s.keepSectors = true;
        if (!s.load(p, n, "td0", err)) return false;
        // TeleDisk's density flags aren't reliable on these discs (Kaypro
        // copies say FM for MFM tracks), so go by the sector size: 128 and
        // 256-byte sectors are single density, larger ones double.
        d = WdDisk();
        int maxT = 0, maxH = 0;
        for (const auto& k : s.sectors) {
            long off = long(d.data.size());
            std::vector<uint8_t> b = k.d;
            b.resize(size_t(k.size), 0xE5);
            d.data.insert(d.data.end(), b.begin(), b.end());
            d.secs.push_back({k.c, k.h, k.s, k.size, off, false, k.size <= 256 ? 1 : 0});
            maxT = std::max(maxT, k.c); maxH = std::max(maxH, k.h);
        }
        if (d.secs.empty()) { err = "The disk image has no readable sectors"; return false; }
        d.tracks = maxT + 1; d.sides = maxH + 1;
        d.secSize = d.secs[0].size; d.firstSector = d.secs[0].id;
        imdMode = 5;                   // 250 kbps; each track's FM or MFM from its sectors
        return true;
    }
    if (ext == "imd" || (n > 4 && memcmp(p, "IMD", 3) == 0)) return rmdisk::load(d, p, n, "imd", imdMode, err);
    return loadPlain(d, p, n, geos, err);
}

// Saved as an .IMD (each track's mode from its sectors' density) when it
// came from a TeleDisk or ImageDisk file, else as the plain sectors.
inline std::vector<uint8_t> save(const WdDisk& d, int imdMode) {
    if (!d.present()) return {};
    if (d.secs.empty() || imdMode < 0) return rmdisk::save(d, -1);
    std::string head = "IMD 1.18: 01/01/2026 00:00:00\r\nWritten by Kilobyte\r\n";
    std::vector<uint8_t> out(head.begin(), head.end());
    out.push_back(0x1A);
    size_t k = 0;
    while (k < d.secs.size()) {
        int t = d.secs[k].track, h = d.secs[k].side;
        size_t e = k;
        while (e < d.secs.size() && d.secs[e].track == t && d.secs[e].side == h) e++;
        int sz = d.secs[k].size, sc = 0;
        while ((128 << sc) < sz && sc < 6) sc++;
        int fm = d.secs[k].fm;
        int mode = fm < 0 ? imdMode : fm ? (imdMode < 3 ? imdMode : imdMode - 3) : (imdMode >= 3 ? imdMode : imdMode + 3);
        out.push_back(uint8_t(mode)); out.push_back(uint8_t(t)); out.push_back(uint8_t(h));
        out.push_back(uint8_t(e - k)); out.push_back(uint8_t(sc));
        for (size_t j = k; j < e; j++) out.push_back(uint8_t(d.secs[j].id));
        for (size_t j = k; j < e; j++) {
            const uint8_t* s = d.data.data() + d.secs[j].offset;
            bool same = true;
            for (int b = 1; b < d.secs[j].size && same; b++) same = s[b] == s[0];
            if (same) { out.push_back(d.secs[j].deleted ? 4 : 2); out.push_back(s[0]); }
            else { out.push_back(d.secs[j].deleted ? 3 : 1); out.insert(out.end(), s, s + d.secs[j].size); }
        }
        k = e;
    }
    return out;
}

// A blank formatted disc of the given geometry (filled with E5h), as a sector table.
inline WdDisk blank(const Geometry& g) {
    WdDisk d;
    d.tracks = g.tracks; d.sides = g.sides; d.sectors = g.sectors; d.secSize = g.size; d.firstSector = g.first;
    d.data.assign(g.bytes, 0xE5);
    return d;
}

} // namespace cpmdisk
