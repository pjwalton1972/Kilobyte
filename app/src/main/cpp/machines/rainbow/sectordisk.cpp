// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "sectordisk.h"
#include <algorithm>
#include <cstring>

bool SectorDisk::load(const uint8_t* p, size_t n, const std::string& ext, std::string& err) {
    bool ok;
    if (ext == "td0") ok = loadTd0(p, n, err);
    else if (ext == "imd") ok = loadImd(p, n, err);
    else ok = loadRaw(p, n, err);
    dirty = false;
    return ok;
}

bool SectorDisk::loadRaw(const uint8_t* p, size_t n, std::string& err) {
    struct G { size_t bytes; int c, h, s, z; };
    static const G geos[] = {
        {409600, 80, 1, 10, 512},    // RX50
        {819200, 80, 2, 10, 512},
        {184320, 40, 1, 9, 512},     // VT180 / single-sided PC
        {368640, 40, 2, 9, 512},     // PC 360K
        {737280, 80, 2, 9, 512},     // 720K
        {163840, 40, 1, 8, 512},
        {327680, 40, 2, 8, 512},
    };
    for (auto& g : geos) {
        if (n != g.bytes) continue;
        cyls = g.c; heads = g.h; spt = g.s; size = g.z;
        data.assign(p, p + n);
        return true;
    }
    err = "Not a disk image this computer can read (" + std::to_string(n) + " bytes)";
    return false;
}

bool SectorDisk::fromSectors(const std::vector<Sec>& secs, std::string& err) {
    if (keepSectors) sectors = secs;
    int maxC = 0, maxH = 0, maxS = 0, sz = 512;
    for (auto& s : secs) {
        maxC = std::max(maxC, s.c); maxH = std::max(maxH, s.h); maxS = std::max(maxS, s.s);
        sz = s.size;
    }
    if (secs.empty() || maxS < 1 || maxS > 64) { err = "The disk image has no readable sectors"; return false; }
    cyls = maxC + 1; heads = maxH + 1; spt = maxS; size = sz;
    // An RX50 has 80 cylinders even if the image stops early.
    if (cyls < 80 && cyls > 40 && spt == 10) cyls = 80;
    data.assign(size_t(cyls) * heads * spt * size, 0xE5);
    for (auto& s : secs) {
        int o = offset(s.c, s.h, s.s);
        if (o < 0 || s.d.empty()) continue;
        memcpy(&data[o], s.d.data(), std::min<size_t>(s.d.size(), size_t(size)));
    }
    return true;
}

// ---------------------------------------------------------------- ImageDisk

bool SectorDisk::loadImd(const uint8_t* p, size_t n, std::string& err) {
    if (n < 4 || memcmp(p, "IMD", 3) != 0) { err = "Not an ImageDisk (.IMD) file"; return false; }
    size_t i = 0;
    while (i < n && p[i] != 0x1A) i++;
    i++;
    std::vector<Sec> secs;
    while (i + 5 <= n) {
        int cyl = p[i + 1], head = p[i + 2] & 0x3F, flags = p[i + 2], nsec = p[i + 3], sc = p[i + 4];
        i += 5;
        int sz = 128 << std::min(sc, 6);
        if (i + nsec > n) break;
        std::vector<int> ids(p + i, p + i + nsec);
        i += nsec;
        std::vector<int> cmap(nsec, cyl), hmap(nsec, head);
        if (flags & 0x80) { for (int k = 0; k < nsec && i < n; k++) cmap[k] = p[i++]; }
        if (flags & 0x40) { for (int k = 0; k < nsec && i < n; k++) hmap[k] = p[i++]; }
        for (int k = 0; k < nsec && i < n; k++) {
            int t = p[i++];
            Sec s{cyl, head, ids[k], sz, {}};
            (void)cmap; (void)hmap;
            if (t == 0) { secs.push_back(s); continue; }
            if (t & 1) {          // 1, 3, 5, 7: data follows
                if (i + sz > n) { err = "The .IMD file is cut short"; return false; }
                s.d.assign(p + i, p + i + sz); i += sz;
            } else {              // 2, 4, 6, 8: one fill byte
                if (i >= n) break;
                s.d.assign(sz, p[i++]);
            }
            secs.push_back(std::move(s));
        }
    }
    return fromSectors(secs, err);
}

// ---------------------------------------------------------------- TeleDisk

namespace {
// LZHUF (Okumura), as used by TeleDisk's "advanced compression".
struct Lzhuf {
    enum { N = 4096, F = 60, THRESHOLD = 2, N_CHAR = 256 - THRESHOLD + F, T = N_CHAR * 2 - 1, R = T - 1, MAX_FREQ = 0x8000 };
    const uint8_t* in; size_t n, pos = 0;
    unsigned getbuf = 0; int getlen = 0;
    unsigned freq[T + 1]; int prnt[T + N_CHAR]; int son[T];
    uint8_t text[N];
    bool eof = false;

    int nextByte() { if (pos >= n) { eof = true; return 0; } return in[pos++]; }
    int getBit() {
        while (getlen <= 8) { getbuf |= unsigned(nextByte()) << (8 - getlen); getlen += 8; }
        unsigned i = getbuf;
        getbuf = (getbuf << 1) & 0xFFFF; getlen--;
        return (i >> 15) & 1;
    }
    int getByte() {
        while (getlen <= 8) { getbuf |= unsigned(nextByte()) << (8 - getlen); getlen += 8; }
        unsigned i = getbuf;
        getbuf = (getbuf << 8) & 0xFFFF; getlen -= 8;
        return (i >> 8) & 0xFF;
    }
    void startHuff() {
        for (int i = 0; i < N_CHAR; i++) { freq[i] = 1; son[i] = i + T; prnt[i + T] = i; }
        int i = 0, j = N_CHAR;
        while (j <= R) { freq[j] = freq[i] + freq[i + 1]; son[j] = i; prnt[i] = prnt[i + 1] = j; i += 2; j++; }
        freq[T] = 0xFFFF; prnt[R] = 0;
    }
    void reconst() {
        int j = 0;
        for (int i = 0; i < T; i++) if (son[i] >= T) { freq[j] = (freq[i] + 1) / 2; son[j] = son[i]; j++; }
        for (int i = 0, jj = N_CHAR; jj < T; i += 2, jj++) {
            int k = i + 1;
            unsigned f = freq[jj] = freq[i] + freq[k];
            for (k = jj - 1; f < freq[k]; k--) {}
            k++;
            memmove(&freq[k + 1], &freq[k], sizeof(unsigned) * (jj - k));
            freq[k] = f;
            memmove(&son[k + 1], &son[k], sizeof(int) * (jj - k));
            son[k] = i;
        }
        for (int i = 0; i < T; i++) {
            int k = son[i];
            if (k >= T) prnt[k] = i; else prnt[k] = prnt[k + 1] = i;
        }
    }
    void update(int c) {
        if (freq[R] == MAX_FREQ) reconst();
        c = prnt[c + T];
        do {
            unsigned k = ++freq[c];
            int l = c + 1;
            if (k > freq[l]) {
                while (k > freq[++l]) {}
                l--;
                freq[c] = freq[l]; freq[l] = k;
                int i = son[c];
                prnt[i] = l; if (i < T) prnt[i + 1] = l;
                int jj = son[l];
                son[l] = i;
                prnt[jj] = c; if (jj < T) prnt[jj + 1] = c;
                son[c] = jj;
                c = l;
            }
        } while ((c = prnt[c]) != 0);
    }
    int decodeChar() {
        int c = son[R];
        while (c < T) { c += getBit(); c = son[c]; }
        c -= T;
        update(c);
        return c;
    }
    int decodePosition() {
        static uint8_t dcode[256], dlen[256];
        static bool init = false;
        if (!init) {
            int k = 0;
            auto fill = [&](int code0, int codes, int each, int len) {
                for (int c = 0; c < codes; c++) for (int e = 0; e < each; e++) { dcode[k] = uint8_t(code0 + c); dlen[k] = uint8_t(len); k++; }
            };
            fill(0x00, 1, 32, 3); fill(0x01, 3, 16, 4); fill(0x04, 8, 8, 5); fill(0x0C, 12, 4, 6);
            fill(0x18, 24, 2, 7); fill(0x30, 16, 1, 8);
            init = true;
        }
        int i = getByte();
        int c = dcode[i] << 6;
        int j = dlen[i] - 2;
        while (j--) i = (i << 1) + getBit();
        return c | (i & 0x3F);
    }
    std::vector<uint8_t> run(const uint8_t* p, size_t len) {
        in = p; n = len;
        std::vector<uint8_t> out;
        startHuff();
        memset(text, ' ', sizeof text);
        int r = N - F;
        while (!eof) {
            int c = decodeChar();
            if (eof) break;
            if (c < 256) { out.push_back(uint8_t(c)); text[r++] = uint8_t(c); r &= N - 1; }
            else {
                int i = (r - decodePosition() - 1) & (N - 1);
                int j = c - 255 + THRESHOLD;
                for (int k = 0; k < j; k++) {
                    uint8_t b = text[(i + k) & (N - 1)];
                    out.push_back(b); text[r++] = b; r &= N - 1;
                }
            }
            if (out.size() > 8u * 1024 * 1024) break;
        }
        return out;
    }
};
}

bool SectorDisk::loadTd0(const uint8_t* p, size_t n, std::string& err) {
    if (n < 12 || !((p[0] == 'T' && p[1] == 'D') || (p[0] == 't' && p[1] == 'd'))) { err = "Not a TeleDisk (.TD0) file"; return false; }
    std::vector<uint8_t> body;
    if (p[0] == 't') { Lzhuf* z = new Lzhuf(); body = z->run(p + 12, n - 12); delete z; }
    else body.assign(p + 12, p + n);
    size_t i = 0;
    auto need = [&](size_t k) { return i + k <= body.size(); };
    if (p[7] & 0x80) {                   // comment block
        if (!need(10)) { err = "The .TD0 file is cut short"; return false; }
        size_t len = body[i + 2] | (body[i + 3] << 8);
        i += 10 + len;
    }
    std::vector<Sec> secs;
    while (need(4)) {
        int nsec = body[i], cyl = body[i + 1], head = body[i + 2] & 1;
        i += 4;
        if (nsec == 0xFF) break;
        for (int k = 0; k < nsec; k++) {
            if (!need(6)) break;
            int sc = body[i + 3], flags = body[i + 4], sid = body[i + 2];
            int sCyl = body[i], sHead = body[i + 1] & 1;
            (void)sCyl; (void)sHead;
            i += 6;
            int sz = 128 << std::min(sc & 7, 6);
            Sec s{cyl, head, sid, sz, {}};
            if (!(flags & 0x30) && sc <= 6) {
                if (!need(3)) break;
                size_t blen = body[i] | (body[i + 1] << 8);
                int enc = body[i + 2];
                size_t start = i + 3, end = i + 2 + blen;
                if (end > body.size()) { err = "The .TD0 file is cut short"; return false; }
                std::vector<uint8_t> d;
                size_t q = start;
                if (enc == 0) d.assign(body.begin() + start, body.begin() + end);
                else if (enc == 1) {
                    while (q + 4 <= end && d.size() < size_t(sz)) {
                        int cnt = body[q] | (body[q + 1] << 8);
                        for (int r = 0; r < cnt; r++) { d.push_back(body[q + 2]); d.push_back(body[q + 3]); }
                        q += 4;
                    }
                } else if (enc == 2) {
                    while (q < end && d.size() < size_t(sz)) {
                        int t = body[q++];
                        if (t == 0) {
                            if (q >= end) break;
                            int len = body[q++];
                            for (int r = 0; r < len && q < end; r++) d.push_back(body[q++]);
                        } else {
                            if (q >= end) break;
                            int plen = 2 * t, cnt = body[q++];
                            if (q + plen > end) break;
                            for (int r = 0; r < cnt; r++) d.insert(d.end(), body.begin() + q, body.begin() + q + plen);
                            q += plen;
                        }
                    }
                } else { err = "Unknown TeleDisk sector encoding"; return false; }
                d.resize(sz, 0);
                s.d = std::move(d);
                i = end;
            }
            secs.push_back(std::move(s));
        }
    }
    return fromSectors(secs, err);
}
