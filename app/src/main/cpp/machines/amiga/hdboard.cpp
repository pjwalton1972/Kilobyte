// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A hard disk for the Amiga 500 and 500 Plus: a Zorro II board, configured by
// Kickstart like an A590, whose ROM has a driver of our own in it
// (tools/amigahd/hddriver.s). The driver gives the board an IORequest's address
// and it's done there and then. Partitions, and file systems that Kickstart
// hasn't got, come from the disk's Rigid Disk Block as with a real controller.
#include "amiga.h"
#include "hddriver.h"
#include <algorithm>
#include <cstring>

namespace {
constexpr uint32_t DIAG = 0x100;                          // the driver's place in the board's ROM
constexpr uint32_t DOS = 0x444F5300;
uint32_t get32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
constexpr uint32_t NONE = 0xFFFFFFFF;
}

uint32_t Amiga::busLong(uint32_t a) { return uint32_t(read16(a)) << 16 | read16(a + 2); }
void Amiga::busLong(uint32_t a, uint32_t v) { write16(a, uint16_t(v >> 16)); write16(a + 2, uint16_t(v)); }

const uint8_t* Amiga::hdBlock(uint32_t n, const char* id) const {
    if (size_t(n) * 512 + 512 > hdImage.size()) return nullptr;
    const uint8_t* p = hdImage.data() + size_t(n) * 512;
    return !id || memcmp(p, id, 4) == 0 ? p : nullptr;
}

const uint8_t* Amiga::hdRdb() const {
    for (uint32_t i = 0; i < 16; i++) if (const uint8_t* p = hdBlock(i, "RDSK")) return p;
    return nullptr;
}

// The file system this kind of partition needs from the disk, or null: Kickstart has it, or nobody does.
const uint8_t* Amiga::hdFileSystem(uint32_t type, bool& missing) const {
    const bool old = kickMask == 0x3FFFF;                 // 1.3 has only the old file system
    missing = false;
    if (old ? type == DOS : type >= DOS && type <= DOS + (model == MODEL_A500PLUS ? 3 : 5)) return nullptr;
    const uint8_t* r = hdRdb();
    uint32_t n = r ? get32(r + 32) : NONE;
    for (int i = 0; i < 32 && n != NONE; i++) {
        const uint8_t* f = hdBlock(n, "FSHD");
        if (!f) break;
        if (get32(f + 32) == type && get32(f + 72) != NONE) return f;
        n = get32(f + 16);
    }
    missing = true;
    return nullptr;
}

// Is there a partition here this Kickstart can't read? (It isn't mounted, as starting would stop at it.)
bool Amiga::hdUnreadable() const {
    const uint8_t* r = hdRdb();
    uint32_t n = r && !aga() ? get32(r + 28) : NONE;
    for (int i = 0; i < 32 && n != NONE; i++) {
        const uint8_t* p = hdBlock(n, "PART");
        if (!p) break;
        bool missing;
        hdFileSystem(get32(p + 192), missing);
        if (missing) return true;
        n = get32(p + 16);
    }
    return false;
}

// A program file from the file system's LSEG blocks, put together in memory at `at`: every
// hunk after its size and the next one's address, as LoadSeg leaves them. With at = 0, only
// its size (0: it can't be used).
uint32_t Amiga::hdLoadSeg(const uint8_t* fshd, uint32_t at) {
    std::vector<uint8_t> f;
    uint32_t n = get32(fshd + 72);
    for (int i = 0; i < 4096 && n != NONE; i++) {
        const uint8_t* s = hdBlock(n, "LSEG");
        if (!s) return 0;
        const uint32_t longs = std::min<uint32_t>(get32(s + 4), 128);
        if (longs < 5) return 0;
        f.insert(f.end(), s + 20, s + longs * 4);
        n = get32(s + 16);
    }
    size_t p = 0;
    bool bad = false;
    auto next = [&]() -> uint32_t { if (p + 4 > f.size()) { bad = true; return 0; } p += 4; return get32(&f[p - 4]); };
    if (next() != 0x3F3 || next() != 0) return 0;
    next();
    const uint32_t first = next(), last = next();
    if (bad || last < first || last - first > 200) return 0;
    std::vector<uint32_t> size, where;
    uint32_t total = 0;
    for (uint32_t i = first; i <= last; i++) {
        size.push_back((next() & 0x3FFFFFFF) * 4);
        if (size.back() > 0x100000) return 0;
        where.push_back(total + 8);
        total += size.back() + 8;
    }
    if (bad || !at) return bad ? 0 : total;
    std::vector<uint8_t> out(total, 0);
    auto put = [&](uint32_t o, uint32_t v) { for (int i = 0; i < 4; i++) out[o + uint32_t(i)] = uint8_t(v >> (24 - 8 * i)); };
    for (size_t h = 0; h < size.size(); h++) {
        put(where[h] - 8, size[h] + 8);
        put(where[h] - 4, h + 1 < size.size() ? (at + where[h + 1] - 4) >> 2 : 0);
    }
    for (size_t h = 0; h < size.size() && !bad;) {
        const uint32_t kind = next() & 0x3FFFFFFF;
        if (bad) break;
        switch (kind) {
            case 0x3E9: case 0x3EA: {
                const uint32_t len = (next() & 0x3FFFFFFF) * 4;
                if (p + len > f.size() || len > size[h]) return 0;
                std::copy(f.begin() + long(p), f.begin() + long(p + len), out.begin() + long(where[h]));
                p += len;
                break;
            }
            case 0x3EB: next(); break;
            case 0x3EC:
                while (uint32_t c = next()) {
                    const uint32_t to = next();
                    if (to >= size.size()) return 0;
                    while (c-- && !bad) {
                        const uint32_t o = next();
                        if (o + 4 > size[h]) return 0;
                        put(where[h] + o, get32(&out[where[h] + o]) + at + where[to]);
                    }
                }
                break;
            case 0x3F0:
                while (uint32_t c = next()) { p += size_t(c & 0xFFFFFF) * 4 + 4; if (p > f.size()) return 0; }
                break;
            case 0x3F1: { const uint32_t len = next(); p += size_t(len) * 4; break; }
            case 0x3F2: h++; break;
            default: return 0;
        }
    }
    if (bad) return 0;
    for (uint32_t i = 0; i < total; i += 2) write16(at + i, uint16_t(out[i] << 8 | out[i + 1]));
    return total;
}

// The driver asks for partition number (its first word); hddriver.s has what goes where.
void Amiga::hdPartition(uint32_t rec) {
    const int want = read16(rec);
    write16(rec, 0);
    const uint8_t* r = hdRdb();
    uint32_t n = r ? get32(r + 28) : NONE;
    int at = 0;
    for (int i = 0; i < 32 && n != NONE; i++) {
        const uint8_t* p = hdBlock(n, "PART");
        if (!p) return;
        n = get32(p + 16);
        const uint32_t flags = get32(p + 20), type = get32(p + 192);
        bool missing;
        const uint8_t* fs = hdFileSystem(type, missing);
        if ((flags & 2) || missing) continue;                                   // not to be mounted
        if (at++ != want) continue;
        const int pri = (flags & 1) ? std::clamp(int(int32_t(get32(p + 188))), -127, 127) : -128;
        busLong(rec + 4, uint32_t(pri));
        busLong(rec + 8, fs ? hdLoadSeg(fs, 0) : 0);
        for (uint32_t k = 0; k < 10; k++) busLong(rec + 20 + 4 * k, 0);
        if (fs) {
            busLong(rec + 20, get32(fs + 40) | 0x80);
            for (uint32_t k = 0; k < 9; k++) busLong(rec + 24 + 4 * k, get32(fs + 44 + 4 * k));
        }
        const uint32_t len = std::min<uint32_t>(p[36], 30);
        for (uint32_t k = 0; k <= len; k++) write8(rec + 60 + k, k < len ? p[37 + k] : 0);
        busLong(rec + 100, 0);                                                  // unit, flags
        busLong(rec + 104, get32(p + 32));
        const uint32_t longs = std::min<uint32_t>(get32(p + 128), 19);
        for (uint32_t k = 0; k <= longs; k++) busLong(rec + 108 + 4 * k, get32(p + 128 + 4 * k));
        write16(rec, 1);
        return;
    }
}

void Amiga::hdFsLoad(uint32_t rec) {
    // by the partition's kind, from its environment
    bool missing;
    const uint8_t* fs = hdFileSystem(busLong(rec + 108 + 64), missing);
    const uint32_t mem = busLong(rec + 12);
    if (fs && mem && hdLoadSeg(fs, mem)) busLong(rec + 24 + 4 * 7, (mem + 4) >> 2);
}

bool Amiga::hdMove(uint64_t at, uint32_t mem, uint32_t len, bool write) {
    if (at + len > hdImage.size()) return false;
    uint8_t* d = hdImage.data() + at;
    if (!write) {
        uint32_t i = 0;
        if (!(mem & 1)) for (; i + 1 < len; i += 2) write16(mem + i, uint16_t(d[i] << 8 | d[i + 1]));
        for (; i < len; i++) write8(mem + i, d[i]);
        return true;
    }
    for (uint32_t i = 0; i < len; i++) {
        const uint8_t v = read8(mem + i);
        if (d[i] == v) continue;
        d[i] = v;
        if (at + i >= hdPrefix) { hdChunkDirty[(at + i - hdPrefix) >> 16] = 1; hdDirty = true; }      // (a made-up RDB is for this session only)
    }
    return true;
}

// What HDToolBox and the like send straight to the drive.
void Amiga::hdScsi(uint32_t io) {
    const uint32_t c = busLong(io + 40), data = busLong(c), len = busLong(c + 4), cmd = busLong(c + 12);
    uint8_t cdb[12] = {};
    const uint32_t cl = std::min<uint32_t>(read16(c + 16), 12);
    for (uint32_t i = 0; i < cl; i++) cdb[i] = read8(cmd + i);
    const uint32_t blocks = uint32_t(hdImage.size() / 512);
    std::vector<uint8_t> out;
    uint8_t status = 0, sense = 0, asc = 0;
    uint32_t actual = 0;
    auto be = [&](size_t at, uint32_t v) { for (size_t i = 0; i < 4; i++) out[at + i] = uint8_t(v >> (24 - 8 * i)); };
    auto move = [&](uint32_t lba, uint32_t n, bool write) {
        if (uint64_t(lba) + n > blocks || n * 512 > len) { status = 2; sense = 5; asc = 0x21; return; }
        hdMove(uint64_t(lba) * 512, data, n * 512, write);
        actual = n * 512;
    };
    switch (cdb[0]) {
        case 0x00: case 0x01: case 0x04: case 0x0B: case 0x1B: case 0x1E: case 0x2F: case 0x35: break;
        case 0x03: out.assign(18, 0); out[0] = 0x70; out[2] = hdSense; out[7] = 10; out[12] = hdAsc; hdSense = hdAsc = 0; break;
        case 0x08: case 0x0A: move(uint32_t(cdb[1] & 31) << 16 | uint32_t(cdb[2]) << 8 | cdb[3], cdb[4] ? cdb[4] : 256, cdb[0] == 0x0A); break;
        case 0x28: case 0x2A: move(get32(cdb + 2), uint32_t(cdb[7]) << 8 | cdb[8], cdb[0] == 0x2A); break;
        case 0x12: {
            out.assign(36, 0);
            out[2] = 1; out[3] = 1; out[4] = 31;
            memcpy(&out[8], "KILOBYTEHARD DISK       1.0 ", 28);
            break;
        }
        case 0x25: out.assign(8, 0); be(0, blocks - 1); be(4, 512); break;
        case 0x1A: case 0x5A: {                           // the geometry, as the RDB has it
            const uint8_t* r = hdRdb();
            const uint32_t heads = r ? get32(r + 72) : 16, secs = r ? get32(r + 68) : 63, cyls = blocks / std::max(1u, heads * secs);
            const int page = cdb[2] & 0x3F;
            const size_t h = cdb[0] == 0x1A ? 4 : 8;
            out.assign(h + 8, 0);
            out[h - 1] = 8; be(h, blocks & 0xFFFFFF); be(h + 4, 512);
            if (page == 3 || page == 0x3F) { size_t o = out.size(); out.resize(o + 24, 0); out[o] = 3; out[o + 1] = 22; out[o + 10] = uint8_t(secs >> 8); out[o + 11] = uint8_t(secs); out[o + 12] = 2; }
            if (page == 4 || page == 0x3F) { size_t o = out.size(); out.resize(o + 24, 0); out[o] = 4; out[o + 1] = 22; out[o + 2] = uint8_t(cyls >> 16); out[o + 3] = uint8_t(cyls >> 8); out[o + 4] = uint8_t(cyls); out[o + 5] = uint8_t(heads); out[o + 20] = 0x0E; out[o + 21] = 0x10; }
            if (h == 4) out[0] = uint8_t(out.size() - 1); else out[1] = uint8_t(out.size() - 2);
            break;
        }
        default: status = 2; sense = 5; asc = 0x20;
    }
    if (!out.empty()) {
        uint32_t n = std::min<uint32_t>(uint32_t(out.size()), len);
        if (cdb[0] == 0x12 || cdb[0] == 0x1A || cdb[0] == 0x03) n = std::min<uint32_t>(n, cdb[4]);
        for (uint32_t i = 0; i < n; i++) write8(data + i, out[i]);
        actual = n;
    }
    busLong(c + 8, actual);
    write16(c + 18, uint16_t(cl));
    write8(c + 21, status);
    if (status) {
        hdSense = sense; hdAsc = asc;
        if (read8(c + 20) & 6) {                          // the sense at once
            const uint32_t to = busLong(c + 22), room = read16(c + 26);
            const uint8_t s[18] = {0x70, 0, sense, 0, 0, 0, 0, 10, 0, 0, 0, 0, asc, 0, 0, 0, 0, 0};
            const uint32_t n = std::min<uint32_t>(room, 18);
            for (uint32_t i = 0; i < n; i++) write8(to + i, s[i]);
            write16(c + 28, uint16_t(n));
        }
        write8(io + 31, 45);                              // HFERR_BadStatus
    }
    busLong(io + 32, 30);
}

// One IORequest, from trackdisk.device's commands and scsi.device's.
void Amiga::hdRequest(uint32_t io) {
    hdHold = false;
    const uint32_t len = busLong(io + 36), data = busLong(io + 40), off = busLong(io + 44);
    write8(io + 31, 0);
    uint32_t actual = 0;
    if (hdImage.empty()) {
        write8(io + 31, 29);                              // no disk
        busLong(io + 32, 0);
        return;
    }
    const uint32_t blocks = uint32_t(hdImage.size() / 512);
    switch (read16(io + 28) & 0x7FFF) {
        case 2: case 3: case 11:                          // read, write, format
            if ((off | len) & 511 || !hdMove(off, data, len, (read16(io + 28) & 0x7FFF) != 2)) write8(io + 31, uint8_t(-4));
            else actual = len;
            break;
        case 1: case 4: case 5: case 9: case 10: case 12: case 13: case 14: case 15: break;
        case 18: actual = 1; break;
        case 19: actual = uint32_t(hdCyl) * uint32_t(hdHeads); break;
        case 20: hdHold = true; return;                   // told of a change of disk: there won't be one
        case 21: break;
        case 22: {                                        // geometry
            const uint8_t* r = hdRdb();
            const uint32_t heads = r ? get32(r + 72) : 16, secs = r ? get32(r + 68) : 63, per = std::max(1u, heads * secs);
            const uint32_t g[8] = {512, blocks, blocks / per, per, heads, secs, 1, 0};
            for (uint32_t i = 0; i < 8; i++) busLong(data + 4 * i, g[i]);
            actual = 32;
            break;
        }
        case 28: hdScsi(io); return;
        default: write8(io + 31, uint8_t(-3)); break;     // not one of ours
    }
    busLong(io + 32, actual);
}

// ---- the board on the bus

uint8_t Amiga::boardRead(uint32_t a) {
    if (!hdBoardBase) {                                   // not configured: who it is, a nibble at a time
        const uint32_t o = a & 0xFFFF;
        if ((o & 1) || o >= 0x40) return 0xFF;
        // Zorro II, 64K, with a ROM; product 1 of maker 2011 (the number for experiments); its DiagArea's place
        static const uint8_t er[16] = {0xD1, 1, 0, 0, 2011 >> 8, 2011 & 0xFF, 0, 0, 0, 1, DIAG >> 8, DIAG & 0xFF, 0, 0, 0, 0};
        uint8_t v = er[o >> 2];
        if (o >= 4) v = uint8_t(~v);
        return uint8_t((o & 2 ? v << 4 : v & 0xF0) | 0x0F);
    }
    const uint32_t o = a - hdBoardBase;
    if (o >= DIAG && o < DIAG + sizeof AMIGA_HD_DRIVER) return AMIGA_HD_DRIVER[o - DIAG];
    if (o == 0x400D) return hdHold ? 1 : 0;
    return 0;
}

void Amiga::boardWrite(uint32_t a, uint8_t v) {
    if (hdBoardBase) return;
    const uint32_t o = a & 0xFFFF;
    if (o == 0x4A) hdBoardLow = v >> 4;
    else if (o == 0x48) { hdBoardBase = (uint32_t(v & 0xF0) | hdBoardLow) << 16; if (!hdBoardBase) hdBoard = false; }
    else if (o == 0x4C) hdBoard = false;                  // told to shut up
}

void Amiga::boardWrite16(uint32_t a, uint16_t v) {
    if (!hdBoardBase) { boardWrite(a, uint8_t(v >> 8)); return; }
    const uint32_t o = a - hdBoardBase;
    if (o < 0x4000 || o >= 0x400C) return;
    if (!(o & 2)) { hdBoardHigh = v; return; }
    const uint32_t p = (uint32_t(hdBoardHigh) << 16 | v) & 0xFFFFFF;
    if (o == 0x4002) hdRequest(p);
    else if (o == 0x4006) hdPartition(p);
    else hdFsLoad(p);
}
