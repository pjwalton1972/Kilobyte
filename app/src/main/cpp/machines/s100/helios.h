// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Processor Technology's Helios II disc system for the Sol-20: PerSci 8-inch
// drives on a DMA controller at ports F0h-F7h, running PTDOS.
//
// The discs are hard-sectored, 77 tracks of 32 holes of which every other one
// counts, so 16 sectors. Each block of data has a 13-byte header (this sector
// and track, the next and previous blocks, the file's ID, its length in
// sectors and bytes) and 1 to 4095 bytes spanning up to 13 sectors.
//
// The controller (as PTDOS drives it):
//   F0h in   status: 80h drive not ready, 40h seeking, 10h data done,
//            0Ch errors, 02h idle, 01h done
//   F1h out  command: 07h read the next header that comes round (13 bytes),
//            03h read the block after it, 05h write a header after the block
//            just read, 01h write the block of the header just read or
//            written, FFh stop
//   F3h/F4h  the DMA count, F5h/F6h the DMA address
//   F7h out  the drives: bits 7 and 2-3 select one, bit 4 low restores to
//            track 0, each write with bit 0 low steps a track (bit 1 low: in)
// Transfers happen at once; PTDOS waits on the status bits.
//
// Disc images are Solace's .SVH files (Jim Battle's virtual Helios format:
// a 4K header, then each sector as 4 bytes of flags and length and 320 bytes),
// read and written; Catweasel captures (.RAW, his HELIOS raw format) are
// decoded on loading. The formats and the controller's behaviour follow his
// Virtual Helios utilities (2004), read for reference; the code is new.
#pragma once
#include "../../core/stateio.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

class Helios {
public:
    static constexpr int DRIVES = 2, TRACKS = 77, SECTORS = 16, HDR = 13;
    static constexpr int SECSIZE = 320, BLK = SECSIZE + 4, FILE_HDR = 4096;
    static constexpr size_t IMAGE = FILE_HDR + size_t(TRACKS) * SECTORS * BLK;
    enum { HAS_HEADER = 1, HAS_DATA = 2, FIRST = 4, LAST = 8, BAD_HDR = 0x10, BAD_DATA = 0x20 };

    static bool isSvh(const uint8_t* d, size_t len) { return len >= 64 && memcmp(d, "SVD:Solace Virtual Disk, Helios", 31) == 0; }
    static bool isRaw(const uint8_t* d, size_t len) {
        // "HELIOS raw" as the first line that isn't a comment
        size_t i = 0;
        while (i < len && i < 4096) {
            if (d[i] == '#') { while (i < len && d[i] != '\n') i++; i++; continue; }
            return len - i >= 10 && memcmp(d + i, "HELIOS raw", 10) == 0;
        }
        return false;
    }
    static bool isImage(const uint8_t* d, size_t len) { return isSvh(d, len) || isRaw(d, len); }

    bool load(int d, const uint8_t* data, size_t len, std::string& err) {
        if (d < 0 || d >= DRIVES) { err = "No such drive"; return false; }
        std::vector<uint8_t> img;
        if (isSvh(data, len)) {
            img.assign(data, data + std::min(len, IMAGE));
            img.resize(IMAGE, 0);
        } else if (isRaw(data, len)) {
            if (!fromRaw(data, len, img)) { err = "Couldn't decode this Helios capture"; return false; }
        } else { err = "Not a Helios disc (.SVH or a Catweasel .RAW capture)"; return false; }
        drv[d].img.swap(img);
        drv[d].modified = isRaw(data, len);       // (a capture is saved as an .SVH)
        drv[d].track = 0; drv[d].next = 0; drv[d].cur = -1;
        return true;
    }
    void eject(int d) { if (d >= 0 && d < DRIVES) { drv[d].img.clear(); drv[d].modified = false; } }
    bool loaded(int d) const { return d >= 0 && d < DRIVES && !drv[d].img.empty(); }
    bool modified(int d) const { return d >= 0 && d < DRIVES && drv[d].modified; }
    std::vector<uint8_t> image(int d) { if (!loaded(d)) return {}; drv[d].modified = false; return drv[d].img; }

    // A blank disc, as the controller's own format leaves it (every sector a header of
    // FFh and one data byte); PTDOS's FORMAT does the rest.
    static std::vector<uint8_t> blank() {
        std::vector<uint8_t> img(IMAGE, 0);
        newHeader(img);
        for (int t = 0; t < TRACKS; t++)
            for (int s = 0; s < SECTORS; s++) {
                uint8_t* p = sec(img, t, s);
                p[0] = HAS_HEADER | HAS_DATA | FIRST | LAST; p[1] = 1; p[2] = 0;
                memset(p + 4 + 16, 0xFF, HDR);
                p[4 + 48] = 0xFF;
            }
        return img;
    }

    // Booting, as the Helios's bootstrap does: track 0's first block into memory at 0000h.
    // Returns its bytes (the start is at 0004h).
    std::vector<uint8_t> bootBlock() {
        if (!loaded(0)) return {};
        uint8_t h[HDR];
        if (!readHeader(drv[0].img, 0, 0, h)) return {};
        std::vector<uint8_t> b;
        readBlock(drv[0].img, 0, 0, b);
        return b;
    }

    // The bus: rd and wr read and write memory, for the DMA.
    uint8_t in(uint8_t port) {
        if (port != 0xF0) return 0xFF;
        // after a header the controller waits over its block for a read or write; left
        // alone, the block goes by and it's idle again (here: after a few looks)
        if (passing > 0 && --passing == 0) status = 0x02;
        return uint8_t(status | (drv[sel].img.empty() ? 0x80 : 0));
    }
    bool active() const { return loaded(0) || loaded(1); }
    template <class Read, class Write> void out(uint8_t port, uint8_t v, Read rd, Write wr) {
        switch (port) {
            case 0xF1: command(v, rd, wr); break;
            case 0xF3: count = uint16_t((count & 0xFF00) | v); break;
            case 0xF4: count = uint16_t((count & 0x00FF) | v << 8); break;
            case 0xF5: addr = uint16_t((addr & 0xFF00) | v); break;
            case 0xF6: addr = uint16_t((addr & 0x00FF) | v << 8); break;
            case 0xF7: {
                int pair = (~v >> 2) & 3;
                sel = pair == 0 ? (v & 0x80 ? 0 : 1) : 0;
                if (pair != 0) { status = 0x02; break; }
                Drive& d = drv[sel];
                if (!(v & 0x10)) { d.track = 0; d.next = 0; d.cur = -1; }
                else if (!(v & 0x01)) {
                    d.track = std::clamp(d.track + (v & 0x02 ? -1 : 1), 0, TRACKS - 1);
                    d.next = 0; d.cur = -1;
                }
                break;
            }
        }
    }

    void io(StateIO& s) {
        for (auto& d : drv) { s.bytes(d.img, IMAGE); s.v(d.modified); s.v(d.track); s.v(d.next); s.v(d.cur); }
        s.v(sel); s.v(status); s.v(count); s.v(addr); s.v(passing);
        if (sel < 0 || sel >= DRIVES) sel = 0;
        for (auto& d : drv) {
            if (!d.img.empty() && d.img.size() != IMAGE) d.img.resize(IMAGE, 0);
            d.track = std::clamp(d.track, 0, TRACKS - 1); d.next &= 15;
            if (d.cur < -1 || d.cur >= SECTORS) d.cur = -1;
        }
    }

private:
    struct Drive {
        std::vector<uint8_t> img;
        bool modified = false;
        int track = 0, next = 0, cur = -1;      // the head's track; where the disc has turned to; the last header's sector
    };
    Drive drv[DRIVES];
    int sel = 0;
    uint8_t status = 0x02;
    int passing = 0;
    uint16_t count = 0, addr = 0;

    template <class Read, class Write> void command(uint8_t c, Read rd, Write wr) {
        Drive& d = drv[sel];
        passing = 0;
        if (c == 0xFF) { status = 0x02; return; }
        if (d.img.empty()) { status = 0x02 | 0x08; return; }
        const bool wp = d.img[64 + 4] & 1;
        switch (c) {
            case 0x07: {                                // the next header round
                uint8_t h[HDR];
                for (int k = 0; k < SECTORS; k++) {
                    int s = (d.next + k) % SECTORS;
                    if (!readHeader(d.img, d.track, s, h)) continue;
                    for (int i = 0; i < HDR && i < count; i++) wr(uint16_t(addr + i), h[i]);
                    d.cur = s;
                    int len = std::clamp(h[8] & 0x0F, 1, 13);
                    d.next = (s + len) % SECTORS;
                    status = 0x01 | 0x10;               // (now over the block's data)
                    passing = 12;
                    return;
                }
                status = 0x02 | 0x08;                   // no header on the track
                return;
            }
            case 0x03: {                                // that block's data
                if (d.cur < 0) { status = 0x02 | 0x08; return; }
                std::vector<uint8_t> b;
                bool ok = readBlock(d.img, d.track, d.cur, b);
                for (size_t i = 0; i < b.size() && i < count; i++) wr(uint16_t(addr + i), b[i]);
                status = uint8_t(0x01 | 0x10 | 0x02 | (ok ? 0 : 0x08));
                return;
            }
            case 0x05: {                                // a new header, in the sector after the block just read
                if (wp) { status = 0x02 | 0x04; return; }
                if (d.cur < 0) { status = 0x02 | 0x08; return; }
                uint8_t h[HDR], old[HDR] = {};
                for (int i = 0; i < HDR; i++) h[i] = rd(uint16_t(addr + i));
                readHeader(d.img, d.track, d.cur, old);
                int s = (d.cur + std::clamp(old[8] & 0x0F, 1, 13)) % SECTORS;
                writeHeader(d.img, d.track, s, h);
                d.cur = s; d.next = s;
                d.modified = true;
                status = 0x01 | 0x02;
                return;
            }
            case 0x01: {                                // the block's data
                if (wp) { status = 0x02 | 0x04; return; }
                if (d.cur < 0) { status = 0x02 | 0x08; return; }
                int n = std::clamp(int(count), 1, 4095);
                std::vector<uint8_t> b(static_cast<size_t>(n));
                for (int i = 0; i < n; i++) b[size_t(i)] = rd(uint16_t(addr + i));
                writeBlock(d.img, d.track, d.cur, b);
                d.next = (d.cur + spanned(n)) % SECTORS;
                d.modified = true;
                status = 0x01 | 0x02;
                return;
            }
        }
        status = 0x02 | 0x08;                           // (not a command we know)
    }

    static uint8_t* sec(std::vector<uint8_t>& img, int t, int s) { return img.data() + FILE_HDR + (size_t(t) * SECTORS + size_t(s)) * BLK; }
    static int spanned(int n) { return n <= 256 ? 1 : 1 + (n - 256 + SECSIZE - 1) / SECSIZE; }

    static bool readHeader(std::vector<uint8_t>& img, int t, int s, uint8_t* h) {
        uint8_t* p = sec(img, t, s);
        if (!(p[0] & HAS_HEADER) || (p[0] & BAD_HDR)) return false;
        memcpy(h, p + 4 + 16, HDR);
        return true;
    }
    static bool readBlock(std::vector<uint8_t>& img, int t, int s, std::vector<uint8_t>& out) {
        out.clear();
        for (int i = 0; s + i < SECTORS; i++) {
            uint8_t* p = sec(img, t, s + i);
            if (!(p[0] & HAS_DATA) || (i == 0 && !(p[0] & FIRST))) return false;
            int n = std::min(p[1] | p[2] << 8, SECSIZE);
            int at = p[0] & HAS_HEADER ? 48 : 0;
            n = std::min(n, SECSIZE - at);
            out.insert(out.end(), p + 4 + at, p + 4 + at + n);
            if (p[0] & BAD_DATA) return false;
            if ((p[0] & LAST) || out.size() >= 4095) return true;
        }
        return true;
    }
    static void writeHeader(std::vector<uint8_t>& img, int t, int s, const uint8_t* h) {
        uint8_t* p = sec(img, t, s);
        if (!(p[0] & HAS_HEADER)) { p[0] = HAS_HEADER; p[1] = p[2] = 0; }
        p[0] &= ~BAD_HDR;
        memset(p + 4, 0, 48);
        memcpy(p + 4 + 16, h, HDR);
        // the sectors the new block covers lose their own headers
        int len = std::clamp(h[8] & 0x0F, 1, 13);
        for (int i = 1; i < len && s + i < SECTORS; i++) sec(img, t, s + i)[0] &= ~(HAS_HEADER | BAD_HDR);
    }
    static void writeBlock(std::vector<uint8_t>& img, int t, int s, const std::vector<uint8_t>& b) {
        int n = int(b.size()), done = 0, span = spanned(n);
        for (int i = 0; i < span && s + i < SECTORS; i++) {
            uint8_t* p = sec(img, t, s + i);
            uint8_t keep = i == 0 ? (p[0] & (HAS_HEADER | BAD_HDR)) : 0;
            int at = i == 0 ? 48 : 0;
            int take = std::min(n - done, i == 0 ? 256 : SECSIZE);
            if (i > 0) keep = 0;
            p[0] = uint8_t(keep | HAS_DATA | (i == 0 ? FIRST : 0) | (i == span - 1 ? LAST : 0));
            p[1] = uint8_t(take); p[2] = uint8_t(take >> 8); p[3] = 0;
            memcpy(p + 4 + at, b.data() + done, size_t(take));
            done += take;
        }
    }
    static void newHeader(std::vector<uint8_t>& img) {
        memset(img.data(), 0, FILE_HDR);
        const char* magic = "SVD:Solace Virtual Disk, Helios";
        memcpy(img.data(), magic, strlen(magic));
        const uint16_t f[6] = {1, 1, 0, 1, TRACKS, SECTORS};
        for (int i = 0; i < 6; i++) { img[64 + i * 2] = uint8_t(f[i]); img[65 + i * 2] = uint8_t(f[i] >> 8); }
    }

    // ---- Catweasel captures: FM decoding (bits at 4 us, a "1" has a second clock
    // between; each block opens with zeros and a sync with a missing clock; CRCs are CCITT)
    static uint16_t crc16(const uint8_t* p, size_t n) {
        uint16_t c = 0xFFFF;
        for (size_t i = 0; i < n; i++) {
            c ^= uint16_t(p[i] << 8);
            for (int k = 0; k < 8; k++) c = uint16_t(c & 0x8000 ? (c << 1) ^ 0x1021 : c << 1);
        }
        return c;
    }
    static bool fromRaw(const uint8_t* d, size_t len, std::vector<uint8_t>& img) {
        img.assign(IMAGE, 0);
        newHeader(img);
        size_t i = 0;
        auto line = [&](std::string& l) {
            if (i >= len) return false;
            size_t j = i;
            while (j < len && d[j] != '\n') j++;
            l.assign(reinterpret_cast<const char*>(d + i), j - i);
            if (!l.empty() && l.back() == '\r') l.pop_back();
            i = j + 1;
            return true;
        };
        std::string l, label;
        int tracksDone = 0;
        while (line(l)) {
            if (l.compare(0, 6, "LABEL ") == 0) { label += l.substr(6) + "\r\n"; continue; }
            int t, n;
            if (sscanf(l.c_str(), "TRACK %d %d", &t, &n) != 2 || t < 0 || t >= TRACKS) continue;
            int idxOff[SECTORS + 1] = {};
            int got = 0;
            while (got < SECTORS && line(l)) {
                int s, us, off, cnt;
                if (sscanf(l.c_str(), "INDEX %d %d %d %d", &s, &us, &off, &cnt) == 4 && s == got) {
                    idxOff[got] = off; idxOff[got + 1] = off + cnt; got++;
                }
            }
            if (got < SECTORS) return false;
            std::vector<uint8_t> smp;
            smp.reserve(size_t(idxOff[SECTORS]));
            while (int(smp.size()) < idxOff[SECTORS] && i < len) {
                while (i < len && (d[i] == ' ' || d[i] == '\n' || d[i] == '\r' || d[i] == '\t')) i++;
                if (i < len && d[i] == '#') { while (i < len && d[i] != '\n') i++; continue; }
                int v = 0, k = 0;
                while (i < len && k < 2) {
                    int c = d[i], h = c >= '0' && c <= '9' ? c - '0' : (c | 0x20) >= 'a' && (c | 0x20) <= 'f' ? (c | 0x20) - 'a' + 10 : -1;
                    if (h < 0) break;
                    v = v * 16 + h; i++; k++;
                }
                if (k == 0) { i++; continue; }
                smp.push_back(uint8_t(v));
            }
            decodeTrack(smp, t, img);
            tracksDone++;
        }
        if (!label.empty()) memcpy(img.data() + 1024, label.data(), std::min(label.size(), size_t(3071)));
        return tracksDone > 0;
    }
    static void decodeTrack(const std::vector<uint8_t>& smp, int t, std::vector<uint8_t>& img) {
        if (smp.empty()) return;
        // the two flux spacings: the two biggest peaks of the histogram
        int hist[128] = {};
        for (uint8_t v : smp) hist[v & 0x7F]++;
        double peaks[3]; int counts[3]; int np = 0;
        for (int i = 0; i < 128 && np < 3;) {
            while (i < 128 && hist[i] < 64) i++;
            int w = 0, n = 0; double sw = 0;
            while (i < 128 && hist[i] >= 64) { w++; n += hist[i]; sw += double(hist[i]) * i; i++; }
            if (w == 0 || w > 16) break;
            peaks[np] = sw / n; counts[np] = n; np++;
        }
        if (np < 2) return;
        if (np == 3) {
            int lo = counts[0] < counts[1] ? (counts[0] < counts[2] ? 0 : 2) : (counts[1] < counts[2] ? 1 : 2);
            for (int k = lo; k < 2; k++) { peaks[k] = peaks[k + 1]; counts[k] = counts[k + 1]; }
        }
        const double thr = (peaks[0] + peaks[1]) / 2;
        enum { PRE1, SYNC1, HEAD, SYNC2, PRE2, SYNC3, DATA, SYNC4, POST } st = PRE1;
        int bits = 0, data = 0, first = 0, sector = -1;
        bool prevShort = false, err = false;
        std::vector<uint8_t> blk;
        int prevIdx = (~smp[0]) & 0x80;
        auto reset = [&] { st = PRE1; bits = 0; data = 0; blk.clear(); prevShort = false; err = false; };
        for (uint8_t sv : smp) {
            int idx = sv & 0x80, v = sv & 0x7F;
            bool fresh = idx && !prevIdx;
            prevIdx = idx;
            sector += fresh;
            int ms = sector / 2;
            fresh = fresh && !(sector & 1) && ms < SECTORS;
            if (fresh) {
                if (st == PRE1) { if (ms > 0) err = true; else reset(); }
                else if (err || st == POST || st == SYNC1 || st == SYNC2 || st == PRE2 || st == SYNC3) reset();
            }
            if (err) continue;
            int big = v > thr ? 1 : 0;
            switch (st) {
                case PRE1: case PRE2:
                    if (big) bits++;
                    else if (bits < 16) bits = 0;
                    else { st = st == PRE1 ? SYNC1 : SYNC3; bits = 0; blk.clear(); prevShort = false; }
                    break;
                case SYNC1: case SYNC2: case SYNC3: case SYNC4:
                    if (((0x1001 >> bits) & 1) == big) {
                        if (++bits == 13) {
                            st = st == SYNC1 ? HEAD : st == SYNC2 ? PRE2 : st == SYNC3 ? DATA : POST;
                            bits = 0; blk.clear(); prevShort = false;
                        }
                    } else {
                        if (st == SYNC1) st = PRE1;
                        else if (st == SYNC3) st = PRE2;
                        else { st = POST; err = true; }
                        bits = 0;
                    }
                    break;
                case HEAD: case DATA: {
                    int bit;
                    if (big) {
                        if (prevShort) {
                            prevShort = false;
                            if (bits != 0 || blk.size() < 3) { err = true; break; }
                            bool ok = crc16(blk.data(), blk.size()) == 0;
                            size_t n = blk.size() - 2;
                            if (st == HEAD) {
                                first = ms;
                                if (ms < SECTORS) {
                                    uint8_t* p = sec(img, t, ms);
                                    p[0] = uint8_t(HAS_HEADER | (ok ? 0 : BAD_HDR));
                                    memset(p + 4, 0, 48);
                                    memcpy(p + 4 + 16, blk.data(), std::min(n, size_t(HDR)));
                                }
                                st = SYNC2;
                            } else {
                                if (first < SECTORS && n > 0 && n < 4096) {
                                    std::vector<uint8_t> b(blk.begin(), blk.begin() + long(n));
                                    writeBlock(img, t, first, b);
                                    if (!ok) sec(img, t, first)[0] |= BAD_DATA;
                                }
                                st = SYNC4;
                            }
                            blk.clear(); bits = 1;      // (that long was the sync's first clock)
                            if (!ok) err = true;
                            break;
                        }
                        bit = 0;
                    } else if (prevShort) { prevShort = false; bit = 1; }
                    else { prevShort = true; break; }
                    data = data << 1 | bit;
                    if (++bits == 8) { blk.push_back(uint8_t(data)); data = 0; bits = 0; if (blk.size() > 4200) err = true; }
                    break;
                }
                case POST: break;
            }
        }
    }
};
