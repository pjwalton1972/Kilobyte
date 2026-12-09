// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "betadisk.h"
#include <cstring>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
static bool betaLog = getenv("BETALOG") != nullptr;

static const uint32_t REV = 700000;      // T-states per revolution (300 rpm at 3.5 MHz)
static const int TRACK_BYTES = 16 * 256;

bool BetaDisk::sclToTrd(const uint8_t* d, size_t len, std::vector<uint8_t>& out, std::string& err) {
    if (len < 9 || memcmp(d, "SINCLAIR", 8) != 0) { err = "Not an SCL file"; return false; }
    int n = d[8];
    size_t p = 9 + size_t(n) * 14;
    if (n > 128 || p > len) { err = "Damaged SCL file"; return false; }
    out.assign(80 * 2 * TRACK_BYTES, 0);
    int track = 1, sec = 0;
    for (int i = 0; i < n; i++) {
        const uint8_t* h = d + 9 + i * 14;
        int count = h[13];
        size_t bytes = size_t(count) * 256;
        if (track * 16 + sec + count > 160 * 16) { err = "SCL file is too big for a disk"; return false; }
        uint8_t* e = &out[i * 16];
        memcpy(e, h, 14);
        e[14] = uint8_t(sec);
        e[15] = uint8_t(track);
        size_t take = std::min(bytes, len > p ? len - p : 0);
        memcpy(&out[(size_t(track) * 16 + sec) * 256], d + p, take);
        p += bytes;
        sec += count;
        track += sec / 16;
        sec %= 16;
    }
    uint8_t* info = &out[0x800];
    int used = track * 16 + sec;
    int freeSecs = 160 * 16 - used;
    info[0xE1] = uint8_t(sec);
    info[0xE2] = uint8_t(track);
    info[0xE3] = 0x16;                 // 80 tracks, double sided
    info[0xE4] = uint8_t(n);
    info[0xE5] = uint8_t(freeSecs & 0xFF);
    info[0xE6] = uint8_t(freeSecs >> 8);
    info[0xE7] = 0x10;                 // TR-DOS
    memset(info + 0xEA, 0x20, 9);
    memset(info + 0xF5, 0x20, 8);
    return true;
}

bool BetaDisk::insert(const uint8_t* d, size_t dlen, bool scl, std::string& err) {
    std::vector<uint8_t> img;
    if (scl) {
        if (!sclToTrd(d, dlen, img, err)) return false;
    } else {
        if (dlen < 0x900) { err = "Not a TR-DOS disk image"; return false; }
        img.assign(d, d + dlen);
    }
    uint8_t type = img[0x8E3];
    cyls = 80; sides = 2;
    if (type == 0x17) cyls = 40;
    else if (type == 0x18) sides = 1;
    else if (type == 0x19) { cyls = 40; sides = 1; }
    size_t want = size_t(cyls) * sides * TRACK_BYTES;
    if (img.size() > want) {
        cyls = int(std::min<size_t>(86, (img.size() + sides * TRACK_BYTES - 1) / (sides * TRACK_BYTES)));
        want = size_t(cyls) * sides * TRACK_BYTES;
    }
    img.resize(want, 0);
    image.swap(img);
    modified = false;
    return true;
}

void BetaDisk::reset() {
    status = 0; cmd = 0; mode = 0; delay = 0;
    drq = intrq = indexIrq = false;
    track = 0; sector = 1; data = 0; system = 0;
    headCyl = 0;
}

int BetaDisk::offset(int sec) const {
    if (!ready() || sec < 1 || sec > 16 || headCyl >= cyls) return -1;
    int s = side();
    if (s >= sides) return -1;
    return ((headCyl * sides + s) * 16 + sec - 1) * 256;
}

void BetaDisk::done(uint8_t extra) {
    mode = 0;
    drq = false;
    status = uint8_t((status & ~0x03) | extra);
    intrq = true;
}

void BetaDisk::startRead() {
    int off = offset(sector);
    if (off < 0 || track != headCyl) { status = 0; done(0x10); return; }
    memcpy(buf, &image[size_t(off)], 256);
    len = 256; idx = 0;
    mode = 2; drq = true;
}

void BetaDisk::command(uint8_t c) {
    if (betaLog) fprintf(stderr, "WD cmd %02X trk=%d sec=%d data=%d head=%d sys=%02X\n", c, track, sector, data, headCyl, system);
    cmd = c;
    intrq = false;
    indexIrq = false;
    if ((c & 0xF0) == 0xD0) {                         // force interrupt
        mode = 0; drq = false;
        status &= uint8_t(~1);
        if (c & 0x08) intrq = true;
        indexIrq = (c & 0x04) != 0;
        return;
    }
    if (!(c & 0x80)) {                                // type I: restore, seek, step
        int steps = 0;
        switch (c >> 4) {
            case 0: steps = headCyl; headCyl = 0; track = 0; break;
            case 1: {
                int t = data;
                steps = std::abs(t - headCyl);
                stepDir = t > headCyl ? 1 : -1;
                headCyl = std::clamp(t, 0, 85);
                track = uint8_t(t);
                break;
            }
            default: {
                int k = c >> 5;                       // 1 step, 2 step in, 3 step out
                if (k == 2) stepDir = 1; else if (k == 3) stepDir = -1;
                headCyl = std::clamp(headCyl + stepDir, 0, 85);
                if (c & 0x10) track = uint8_t(track + stepDir);
                steps = 1;
                break;
            }
        }
        status = 0x01;
        mode = 1;
        delay = 1500 + steps * 1000;
        return;
    }
    status = 0x01;
    if (!ready()) { status = 0; done(0x80); return; }
    switch (c & 0xF0) {
        case 0x80: case 0x90: pending = 2; break;     // read sector
        case 0xA0: case 0xB0: pending = 3; break;     // write sector
        case 0xC0: pending = 4; break;                // read address
        case 0xE0: pending = 7; break;                // read track: the data isn't taken (see tick)
        case 0xF0: pending = 5; break;                // write track (format)
    }
    mode = 6;
    delay = 2000;
}

void BetaDisk::tick(int t) {
    uint32_t before = clock % REV;
    clock += uint32_t(t);
    if (indexIrq && clock % REV < before && ready()) intrq = true;
    // TR-DOS sometimes sends a stray write/read track while selecting a drive
    // (the command byte comes from a BASIC token) and never takes the data: the
    // real chip gives up with "lost data" at the next index pulse.
    if ((mode == 5 && wtCount == 0) || mode == 7) {
        delay -= t;
        if (delay <= 0) { status = 0; done(0x04); }
        return;
    }
    if (mode != 1 && mode != 6) return;
    delay -= t;
    if (delay > 0) return;
    if (mode == 1) {
        uint8_t s = 0;
        if ((cmd & 0x04) && (!ready() || headCyl >= cyls)) s |= 0x10;   // verify failed
        status = 0;
        done(s);
        return;
    }
    switch (pending) {
        case 2: startRead(); break;
        case 3: {
            if (offset(sector) < 0 || track != headCyl) { status = 0; done(0x10); return; }
            len = 256; idx = 0; mode = 3; drq = true;
            break;
        }
        case 4: {
            nextId = nextId % 16 + 1;
            uint8_t id[6] = {uint8_t(headCyl), 0, uint8_t(nextId), 1, 0, 0};
            memcpy(buf, id, 6);
            sector = uint8_t(headCyl);
            len = 6; idx = 0; mode = 4; drq = true;
            break;
        }
        case 5:
            mode = 5; drq = true; wtCount = 0; wtState = 0; idx = 0;
            delay = int(REV - clock % REV);        // until the index pulse
            break;
        case 7:
            mode = 7; drq = true;
            delay = int(REV - clock % REV) + int(REV);
            break;
    }
}

uint8_t BetaDisk::in(int reg) {
    switch (reg) {
        case 0: {
            intrq = false;
            if (mode == 0 && (!(cmd & 0x80) || (cmd & 0xF0) == 0xD0)) {
                uint8_t s = status & 0x10;
                if (headCyl == 0) s |= 0x04;
                if (cmd & 0x08) s |= 0x20;
                if (!ready()) s |= 0x80;
                else if (clock % REV < 14000) s |= 0x02;
                return s;
            }
            uint8_t s = status;
            if (drq) s |= 0x02;
            if (mode) s |= 0x01;
            if (!ready()) s |= 0x80;
            return s;
        }
        case 1: return track;
        case 2: return sector;
        case 3:
            if ((mode == 2 || mode == 4) && drq) {
                data = buf[idx++];
                if (idx >= len) {
                    if (mode == 2 && (cmd & 0x10)) { sector++; startRead(); if (mode != 2) status = 0; }
                    else { status = 0; done(0); }
                }
            }
            return data;
        default:
            return uint8_t((intrq ? 0x80 : 0) | (drq ? 0x40 : 0) | 0x3F);
    }
}

void BetaDisk::out(int reg, uint8_t v) {
    switch (reg) {
        case 0: command(v); return;
        case 1: track = v; return;
        case 2: sector = v; return;
        case 3:
            data = v;
            if (mode == 3 && drq) {
                buf[idx++] = v;
                if (idx >= len) {
                    int off = offset(sector);
                    if (off >= 0) { memcpy(&image[size_t(off)], buf, 256); modified = true; }
                    if (cmd & 0x10) {
                        sector++;
                        if (offset(sector) >= 0) { idx = 0; return; }
                    }
                    status = 0; done(0);
                }
            } else if (mode == 5 && drq) {
                // Format: pick the sectors out of the track (ID mark 0xFE, data mark 0xFB).
                wtCount++;
                if (wtState == 0 && v == 0xFE) { wtState = 1; idx = 0; }
                else if (wtState == 1) {
                    buf[idx++] = v;
                    if (idx == 4) { wtSector = buf[2]; wtState = 2; }
                } else if (wtState == 2 && (v == 0xFB || v == 0xF8)) { wtState = 3; idx = 0; }
                else if (wtState == 3) {
                    buf[16 + idx++] = v;
                    if (idx >= 256) {
                        int off = offset(wtSector);
                        if (off >= 0) { memcpy(&image[size_t(off)], buf + 16, 256); modified = true; }
                        wtState = 0;
                    }
                }
                if (wtCount >= 6250) { status = 0; done(0); }
            }
            return;
        default: {
            bool wasReset = !(system & 4);
            system = v;
            if (!(v & 4) && !wasReset) {         // controller reset
                mode = 0; drq = false; intrq = false; status = 0; sector = 1;
            }
            return;
        }
    }
}
