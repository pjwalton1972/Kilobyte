// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "manta.h"
#include <algorithm>
#include <map>

bool Manta::loadFloppy(const uint8_t* d, size_t n, bool imd, std::string& err) {
    std::vector<uint8_t> f, sp;
    if (imd) {
        // ImageDisk: a comment to 1Ah, then each track: mode, cylinder, head, sectors, size, their numbers, their data
        size_t p = 0;
        while (p < n && d[p] != 0x1A) p++;
        p++;
        std::map<int, std::map<int, std::vector<uint8_t>>> tracks;
        while (p + 5 <= n) {
            int cyl = d[p + 1], head = d[p + 2], count = d[p + 3], size = d[p + 4];
            p += 5;
            if (size > 6 || cyl > 90) { err = "Not a floppy disc this computer can read (.IMD)"; return false; }
            size_t bytes = size_t(128) << size, map = p;
            p += size_t(count) * (1 + ((head & 0x80) ? 1 : 0) + ((head & 0x40) ? 1 : 0));
            for (int i = 0; i < count && p < n; i++) {
                int type = d[p++];
                std::vector<uint8_t> s(bytes, 0);
                if (type & 1) { if (p + bytes > n) { p = n; break; } std::copy(d + p, d + p + bytes, s.begin()); p += bytes; }
                else if (type) { if (p >= n) break; std::fill(s.begin(), s.end(), d[p++]); }
                tracks[cyl * 2 + (head & 1)][d[map + size_t(i)]] = std::move(s);
            }
        }
        for (auto& t : tracks) for (auto& s : t.second) { auto& to = s.second.size() == 128 ? sp : f; to.insert(to.end(), s.second.begin(), s.second.end()); }
    } else f.assign(d, d + n);
    if (f.size() < 512 * 9 || f.size() > 512 * 2880 || f.size() % 512) { err = "Not a Triple X floppy disc (720K, 512-byte sectors)"; return false; }
    floppy = std::move(f); special = std::move(sp);
    floppyIn = true; floppyChanged = false; small = false;
    floppyWritable = !imd;
    return true;
}

bool Manta::readFloppy(uint32_t lba, uint32_t n) {
    if (small) {
        // sixteen sectors a track: only the key disc's last track is there
        const uint32_t from = 159 * 16;
        if (lba < from || (lba - from + n) * 128 > special.size()) return false;
        buf.assign(special.begin() + (lba - from) * 128, special.begin() + (lba - from + n) * 128);
        return true;
    }
    if ((uint64_t(lba) + n) * 512 > floppy.size()) return false;
    buf.assign(floppy.begin() + size_t(lba) * 512, floppy.begin() + size_t(lba + n) * 512);
    return true;
}

void Manta::execute() {
    buf.clear(); pos = 0; dataOut = false; outTo = -1;
    commands++;
    const uint8_t op = cdb[0];
    const int unit = cdb[1] >> 5;
    const bool isHard = unit == 0, isFloppy = unit == 2, there = isHard ? hard.present() : isFloppy && floppyIn;
    if (op == 0x03) {                                                 // REQUEST SENSE
        buf.assign(18, 0);
        buf[0] = 0x70; buf[2] = senseKey; buf[7] = 10; buf[12] = asc;
        buf.resize(std::min<size_t>(cdb[4] ? cdb[4] : 4, buf.size()));
        sense(0, 0);
        return;
    }
    if (op == 0x12) {                                                 // INQUIRY
        buf.assign(36, 0);
        if (!(isHard ? hard.present() : isFloppy)) buf[0] = 0x7F;
        if (isFloppy) buf[1] = 0x80;
        buf[2] = 1; buf[3] = 1; buf[4] = 31;
        memcpy(&buf[8], "TORCH   MANTA BOARD     1.00", 28);
        buf.resize(std::min<size_t>(cdb[4], buf.size()));
        sense(0, 0);
        return;
    }
    if (!there) { if (isHard || isFloppy) sense(2, 0x3A); else sense(5, 0x25); return; }
    const uint32_t block = isFloppy && small ? 128 : 512;
    uint32_t lba = 0, n = 0;
    if (op == 0x08 || op == 0x0A) { lba = uint32_t(cdb[1] & 0x1F) << 16 | cdb[2] << 8 | cdb[3]; n = cdb[4] ? cdb[4] : 256; }
    if (op == 0x28 || op == 0x2A) { lba = uint32_t(cdb[2]) << 24 | cdb[3] << 16 | cdb[4] << 8 | cdb[5]; n = uint32_t(cdb[7]) << 8 | cdb[8]; }
    switch (op) {
        case 0x00: case 0x01: case 0x0B: case 0x1B: case 0x1E: case 0x2B: case 0xC2: sense(0, 0); break;
        case 0x04:                                                    // FORMAT
            if (isFloppy) { if (!floppyWritable) { sense(7, 0x27); break; } std::fill(floppy.begin(), floppy.end(), 0); floppyChanged = true; }
            sense(0, 0);
            break;
        case 0x08: case 0x28: {
            bool good;
            if (isHard) { good = uint64_t(lba) + n <= hard.blocks(); if (good) { buf.resize(size_t(n) * 512); good = hard.read(lba, buf.data(), n); if (!good) buf.clear(); } }
            else good = readFloppy(lba, n);
            if (good) sense(0, 0); else sense(isFloppy ? 3 : 5, 0x21);
            break;
        }
        case 0xC0: {                                                  // Torch's read: a block and a count of bytes
            lba = uint32_t(cdb[2]) << 8 | cdb[3];
            uint32_t bytes = uint32_t(cdb[4]) << 8 | cdb[5];
            if (!bytes) bytes = 512;
            n = (bytes + 511) / 512;
            bool good;
            if (isHard) { buf.resize(size_t(n) * 512); good = hard.read(lba, buf.data(), n); if (!good) buf.clear(); }
            else { bool was = small; small = false; good = readFloppy(lba, n); small = was; }
            if (good) { buf.resize(bytes); sense(0, 0); } else sense(3, 0x21);
            break;
        }
        case 0x0A: case 0x2A:
            if (isFloppy && (!floppyWritable || small)) { sense(7, 0x27); break; }
            if (uint64_t(lba) + n > (isHard ? hard.blocks() : floppy.size() / 512)) { sense(5, 0x21); break; }
            sense(0, 0);
            if (n) { buf.assign(size_t(n) * 512, 0); dataOut = true; outTo = unit; outLba = lba; }
            break;
        case 0x15:                                                    // MODE SELECT
            sense(0, 0);
            if (cdb[4]) { buf.assign(cdb[4], 0); dataOut = true; outTo = isFloppy ? 3 : 4; }
            break;
        case 0x1A: {                                                  // MODE SENSE
            buf.assign(36, 0);
            buf[0] = 35; buf[2] = isFloppy && !floppyWritable ? 0x80 : 0;
            buf[4] = cdb[2] & 0x3F; buf[5] = 30;
            buf.resize(std::min<size_t>(cdb[4] ? cdb[4] : 36, buf.size()));
            sense(0, 0);
            break;
        }
        case 0x25: {                                                  // READ CAPACITY
            uint32_t last = isHard ? hard.blocks() - 1 : small ? 0x9FF : uint32_t(special.empty() ? floppy.size() / 512 : 1440) - 1;
            buf = {uint8_t(last >> 24), uint8_t(last >> 16), uint8_t(last >> 8), uint8_t(last), 0, 0, uint8_t(block >> 8), uint8_t(block)};
            sense(0, 0);
            break;
        }
        default: sense(5, 0x20); break;
    }
}

void Manta::finishOut() {
    const uint32_t n = uint32_t(buf.size() / 512);
    if (outTo == 0) { if (!hard.write(outLba, buf.data(), n)) sense(3, 0x03); }
    else if (outTo == 2) { std::copy(buf.begin(), buf.end(), floppy.begin() + size_t(outLba) * 512); floppyChanged = true; }
    else if (outTo == 3 && buf.size() >= 12) small = (buf[10] << 8 | buf[11]) == 128;       // the page's sector size
    outTo = -1;
}
