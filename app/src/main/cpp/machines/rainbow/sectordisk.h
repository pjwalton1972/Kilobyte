// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A floppy as a plain array of sectors (cylinder, head, sector 1..n), loaded
// from a raw image (.IMG), a TeleDisk image (.TD0, normal or "advanced"
// compression) or an ImageDisk image (.IMD).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct SectorDisk {
    int cyls = 0, heads = 0, spt = 0, size = 512;
    std::vector<uint8_t> data;           // cyl, head, sector order
    bool dirty = false;

    bool loaded() const { return !data.empty(); }
    int offset(int c, int h, int s) const {   // s is 1-based; -1 if outside
        if (c < 0 || c >= cyls || h < 0 || h >= heads || s < 1 || s > spt) return -1;
        return ((c * heads + h) * spt + (s - 1)) * size;
    }
    void clear() { data.clear(); cyls = heads = spt = 0; dirty = false; }

    // Loads by extension ("img", "td0", "imd"); err says why not.
    bool load(const uint8_t* p, size_t n, const std::string& ext, std::string& err);
    // A blank (formatted, zero-filled) RX50: 80 cylinders, 1 side, 10 sectors of 512 bytes.
    // With keepSectors set before load, every sector as read (with its own
    // ID, which may start at 0) is kept in sectors too.
    struct Sec { int c, h, s, size; std::vector<uint8_t> d; };
    bool keepSectors = false;
    std::vector<Sec> sectors;
    static std::vector<uint8_t> blankRx50() { return std::vector<uint8_t>(80 * 10 * 512, 0xE5); }

private:
    bool loadRaw(const uint8_t* p, size_t n, std::string& err);
    bool loadTd0(const uint8_t* p, size_t n, std::string& err);
    bool loadImd(const uint8_t* p, size_t n, std::string& err);
    bool fromSectors(const std::vector<Sec>& secs, std::string& err);
};
