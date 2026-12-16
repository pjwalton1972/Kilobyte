// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Floppy images for the Research Machines computers (380Z, 480Z, Nimbus):
// ImageDisk (.IMD, any mix of sector sizes and numbering, kept sector by
// sector so it can be written back as an .IMD) and plain sector images
// (.IMG/.DSK and the like, recognised by their size) as WdDisk for the
// Western Digital controller model.
#pragma once
#include "../../core/wd177x.h"
#include <cstdint>
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace rmdisk {

struct Geometry { size_t bytes; int tracks, sides, sectors, size, first; };

// Known plain image sizes, most likely first.
inline const std::vector<Geometry>& geometries() {
    static const std::vector<Geometry> g = {
        {737280, 80, 2, 9, 512, 1},     // Nimbus 720K
        {368640, 40, 2, 9, 512, 1},     // 360K
        {819200, 80, 2, 10, 512, 1},    // 800K
        {655360, 80, 2, 16, 256, 1},    // 480Z / 380Z 80-track double sided, double density
        {327680, 80, 1, 16, 256, 1},
        {163840, 40, 1, 16, 256, 1},    // 40 tracks, 16 x 256
        {256256, 77, 1, 26, 128, 1},    // 8-inch single density (IBM 3740): the 380Z's FDS
        {512512, 77, 2, 26, 128, 1},
        {81920, 40, 1, 16, 128, 1},     // 5.25-inch single density: the 380Z's MDS
        {92160, 40, 1, 18, 128, 1},
    };
    return g;
}

// Loads an image into d (a fresh WdDisk). imdMode gets the IMD recording
// mode of the first track (for writing back), -1 for plain images.
inline bool load(WdDisk& d, const uint8_t* p, size_t n, const std::string& ext, int& imdMode, std::string& err) {
    d = WdDisk();
    imdMode = -1;
    if (ext == "imd" || (n > 4 && memcmp(p, "IMD", 3) == 0)) {
        // the comment ends at 1Ah (some tools, such as dumpfloppy, write their own name first)
        if (n < 4 || !memchr(p, 0x1A, std::min<size_t>(n, 0x10000))) { err = "Not an ImageDisk (.IMD) file"; return false; }
        size_t i = 0;
        while (i < n && p[i] != 0x1A) i++;
        i++;
        int maxT = 0, maxH = 0;
        while (i + 5 <= n) {
            int mode = p[i], cyl = p[i + 1], flags = p[i + 2], head = flags & 1, nsec = p[i + 3], sc = p[i + 4];
            i += 5;
            if (imdMode < 0) imdMode = mode;
            int sz = 128 << (sc & 7);
            if (i + nsec > n) break;
            std::vector<int> ids(p + i, p + i + nsec);
            i += nsec;
            if (flags & 0x80) i += nsec;
            if (flags & 0x40) i += nsec;
            for (int k = 0; k < nsec && i < n; k++) {
                int t = p[i++];
                long off = long(d.data.size());
                if (t == 0) d.data.insert(d.data.end(), size_t(sz), 0xE5);
                else if (t & 1) {
                    if (i + size_t(sz) > n) { err = "The .IMD file is cut short"; return false; }
                    d.data.insert(d.data.end(), p + i, p + i + sz); i += size_t(sz);
                } else {
                    if (i >= n) break;
                    d.data.insert(d.data.end(), size_t(sz), p[i++]);
                }
                d.secs.push_back({cyl, head, ids[size_t(k)], sz, off, t == 3 || t == 4 || t == 7 || t == 8, mode < 3 ? 1 : 0});
            }
            maxT = std::max(maxT, cyl); maxH = std::max(maxH, head);
        }
        if (d.secs.empty()) { err = "The .IMD file has no sectors"; return false; }
        d.tracks = maxT + 1; d.sides = maxH + 1;
        d.secSize = d.secs[0].size; d.firstSector = d.secs[0].id;
        return true;
    }
    // .FLP (as in the TOSEC sets): a 13-byte "PCM" header with the geometry, then the sectors
    if (n > 13 && memcmp(p, "PCM", 3) == 0) {
        int sides = p[5], tracks = p[7], spt = p[9], size = p[11] | (p[12] << 8);
        size_t want = size_t(sides) * size_t(tracks) * size_t(spt) * size_t(size);
        if (sides >= 1 && sides <= 2 && tracks && spt && size >= 128 && n - 13 >= want) {
            d.data.assign(p + 13, p + 13 + want);
            d.tracks = tracks; d.sides = sides; d.sectors = spt; d.secSize = size; d.firstSector = 1;
            return true;
        }
    }
    for (const Geometry& g : geometries()) {
        if (n != g.bytes) continue;
        d.data.assign(p, p + n);
        d.tracks = g.tracks; d.sides = g.sides; d.sectors = g.sectors; d.secSize = g.size; d.firstSector = g.first;
        return true;
    }
    err = "Not a disk image this computer can read (" + std::to_string(n) + " bytes)";
    return false;
}

// The disk as it should be saved: an .IMD if it came from one, else the plain sectors.
inline std::vector<uint8_t> save(const WdDisk& d, int imdMode) {
    if (!d.present()) return {};
    if (d.secs.empty() || imdMode < 0) {
        if (d.secs.empty()) return d.data;
        // a sector table without an IMD source: plain sectors in table order
        std::vector<uint8_t> out;
        for (const auto& s : d.secs) out.insert(out.end(), d.data.begin() + s.offset, d.data.begin() + s.offset + s.size);
        return out;
    }
    std::string head = "IMD 1.18: 01/01/2026 00:00:00\r\nWritten by Kilobyte\r\n";
    std::vector<uint8_t> out(head.begin(), head.end());
    out.push_back(0x1A);
    // tracks in the order they appear
    size_t k = 0;
    while (k < d.secs.size()) {
        int t = d.secs[k].track, h = d.secs[k].side;
        size_t e = k;
        while (e < d.secs.size() && d.secs[e].track == t && d.secs[e].side == h) e++;
        int sz = d.secs[k].size, sc = 0;
        while ((128 << sc) < sz && sc < 6) sc++;
        // a track whose first sector is 256 bytes or more is double density
        int mode = imdMode;
        if (imdMode <= 2 && sz > 128) mode = imdMode + 3;
        if (imdMode >= 3 && sz == 128 && t == 0) mode = imdMode;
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

} // namespace rmdisk
