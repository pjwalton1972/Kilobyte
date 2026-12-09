// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "gcr.h"
#include <cstring>
#include <map>
#include <algorithm>

// 5-bit GCR code -> 4-bit value (-1 = invalid code).
static int gcrDecodeTable[32];
static bool tableReady = false;
static void initTable() {
    static const uint8_t enc[16] = {0x0A, 0x0B, 0x12, 0x13, 0x0E, 0x0F, 0x16, 0x17,
                                    0x09, 0x19, 0x1A, 0x1B, 0x0D, 0x1D, 0x1E, 0x15};
    for (int i = 0; i < 32; i++) gcrDecodeTable[i] = -1;
    for (int i = 0; i < 16; i++) gcrDecodeTable[enc[i]] = i;
    tableReady = true;
}

static int sectorsPerTrack(int t) { return t <= 17 ? 21 : t <= 24 ? 19 : t <= 30 ? 18 : 17; }

static int d64Offset(int track, int sector) {
    int off = 0;
    for (int t = 1; t < track; t++) off += sectorsPerTrack(t);
    return (off + sector) * 256;
}

namespace {
// A track as a circular bit stream.
struct Bits {
    const uint8_t* d; size_t n;     // n = number of bytes
    int bit(size_t i) const { i %= n * 8; return (d[i >> 3] >> (7 - (i & 7))) & 1; }
    uint8_t byteAt(size_t i) const { uint8_t v = 0; for (int k = 0; k < 8; k++) v = (v << 1) | bit(i + k); return v; }
};

// Decode `count` data bytes from GCR starting at bit position p. Only the
// first `need` bytes must be valid codes (sectors often end in junk bytes).
bool decodeGcr(const Bits& b, size_t p, uint8_t* out, int count, int need = -1) {
    if (need < 0) need = count;
    for (int i = 0; i < count; i += 4) {
        uint64_t g = 0;
        for (int k = 0; k < 5; k++) g = (g << 8) | b.byteAt(p + (i / 4 * 5 + k) * 8);
        for (int k = 0; k < 8; k++) {
            int idx = i + k / 2;
            if (idx >= count) break;
            int v = gcrDecodeTable[(g >> (35 - k * 5)) & 0x1F];
            if (v < 0) { if (idx < need) return false; v = 0; }
            if (k & 1) out[idx] |= v; else out[idx] = v << 4;
        }
    }
    return true;
}

// Find every sector on one track; store decoded data into the D64 image.
void decodeTrack(const uint8_t* raw, size_t len, int track, std::vector<uint8_t>& d64,
                 std::map<int, bool>& got, GcrStats& st) {
    if (len < 16) return;
    Bits b{raw, len};
    size_t total = len * 8;
    int nsec = sectorsPerTrack(track);
    int pendingSector = -1;
    // Two passes round the track so blocks that wrap around are seen whole.
    size_t i = 0, ones = 0;
    while (i < total * 2) {
        if (b.bit(i)) { ones++; i++; continue; }
        if (ones >= 10) {
            // End of a sync mark: a block starts here.
            uint8_t head[8];
            if (decodeGcr(b, i, head, 4, 1) && head[0] == 0x08) {
                if (decodeGcr(b, i, head, 8, 6)) {
                    uint8_t chk = head[2] ^ head[3] ^ head[4] ^ head[5];
                    int sector = head[2], t = head[3];
                    pendingSector = (chk == head[1] && t == track && sector < nsec) ? sector : -1;
                }
                i += 80;
            } else if (pendingSector >= 0 && decodeGcr(b, i, head, 4, 1) && head[0] == 0x07) {
                uint8_t blk[260];
                memset(blk, 0, sizeof blk);
                if (!got[pendingSector]) {
                    bool ok = decodeGcr(b, i, blk, 260, 258);
                    uint8_t chk = 0;
                    for (int k = 1; k <= 256; k++) chk ^= blk[k];
                    int off = d64Offset(track, pendingSector);
                    if (ok && chk == blk[257]) {
                        if (off + 256 <= (int)d64.size()) memcpy(&d64[off], blk + 1, 256);
                        got[pendingSector] = true;
                        st.sectorsGood++;
                    } else if (ok && off + 256 <= (int)d64.size()) {
                        memcpy(&d64[off], blk + 1, 256);    // keep it, but keep looking for a good copy
                    }
                }
                pendingSector = -1;
                i += 325 * 8;
            }
        }
        ones = 0;
        i++;
    }
}
}  // namespace

static int standardTrackBytes(int track);

void gcrTracksToD64(const GcrTracks& tracks, std::vector<uint8_t>& d64) {
    if (!tableReady) initTable();
    int maxTrack = d64.size() >= size_t(d64Offset(41, 0)) ? 40 : 35;
    for (int track = 1; track <= maxTrack && track * 2 < int(tracks.size()); track++) {
        const std::vector<uint8_t>& t = tracks[size_t(track * 2)];
        if (t.empty()) continue;
        std::map<int, bool> got;
        GcrStats st;
        std::vector<uint8_t> copy = d64;
        decodeTrack(t.data(), t.size(), track, copy, got, st);
        // only sectors that decoded with a good checksum replace the image's
        for (auto& g : got) {
            if (!g.second) continue;
            int off = d64Offset(track, g.first);
            std::copy(copy.begin() + off, copy.begin() + off + 256, d64.begin() + off);
        }
    }
}

bool gcrToD64(const uint8_t* data, size_t len, std::vector<uint8_t>& d64, std::string& err, GcrStats* statsOut) {
    if (!tableReady) initTable();
    GcrStats st;
    GcrTracks tracks;
    if (!loadGcrTracks(data, len, tracks, err)) return false;
    int maxTrack = 35;
    for (int ht = 72; ht <= 80; ht += 2) if (!tracks[ht].empty()) maxTrack = ht / 2;
    d64.assign(d64Offset(maxTrack + 1, 0), 0);
    for (int track = 1; track <= maxTrack; track++) {
        const std::vector<uint8_t>& t = tracks[track * 2];
        if (t.empty()) continue;
        st.tracks++;
        std::map<int, bool> got;
        decodeTrack(t.data(), t.size(), track, d64, got, st);
        st.sectorsBad += sectorsPerTrack(track) - (int)got.size();
    }
    if (statsOut) *statsOut = st;
    if (st.sectorsGood == 0) { err = "No readable sectors found in the disk image"; return false; }
    int dirOff = d64Offset(18, 0);
    if (d64[dirOff] == 0 && d64[dirOff + 1] == 0) {
        err = "This disk's directory couldn't be read (it may be copy-protected)";
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- raw tracks

static void gcrEncode(const uint8_t* in, int count, std::vector<uint8_t>& out);
static std::vector<uint8_t> encodeStandardTrack(int tr, const std::map<int, const uint8_t*>& sectors, uint8_t id1, uint8_t id2);
static void encodeSector(int tr, int s, const uint8_t* data, uint8_t id1, uint8_t id2, std::vector<uint8_t>& out);

static int standardTrackBytes(int track) {
    return track <= 17 ? 7692 : track <= 24 ? 7142 : track <= 30 ? 6666 : 6250;
}

struct HeaderPos { int track, sector; size_t syncStart; uint8_t id1, id2; };

// Sector headers in a byte-aligned GCR buffer (NIB dumps realign after each sync).
static std::vector<HeaderPos> findHeaders(const uint8_t* d, size_t n) {
    std::vector<HeaderPos> out;
    Bits b{d, n};
    for (size_t j = 1; j + 11 < n; j++) {
        if (d[j - 1] != 0xFF || d[j] == 0xFF) continue;
        size_t s = j - 1;
        while (s > 0 && d[s - 1] == 0xFF) s--;
        uint8_t h[8] = {0};
        if (decodeGcr(b, j * 8, h, 8, 6) && h[0] == 0x08 && h[1] == (h[2] ^ h[3] ^ h[4] ^ h[5]))
            out.push_back({h[3], h[2], s, h[5], h[4]});
    }
    return out;
}

// A NIB track holds a little more than one revolution, sometimes followed by
// stale data left in the dumping tool's buffer from the previous track.
static std::vector<uint8_t> nibRevolution(const uint8_t* d, size_t n, int track, const uint8_t* prev, bool* truncated) {
    int expected = standardTrackBytes(track);
    // Cut off anything that is a copy of the previous track's buffer.
    // (Stale data runs all the way to the end of the buffer.) What the tool
    // couldn't read becomes gap with a sync mark every few milliseconds:
    // searching there, the DOS neither times out waiting for a sync nor runs
    // out of header attempts before the real sectors come round again.
    uint8_t fill = 0x55;
    bool syncedGap = false;
    if (prev) {
        size_t k = n;
        while (k > 0 && d[k - 1] == prev[k - 1]) k--;
        if (n - k >= 256) { n = k; syncedGap = true; if (truncated) *truncated = true; }
    }
    // One revolution = distance between two passes of the same sector header.
    std::vector<HeaderPos> hs = findHeaders(d, n);
    for (size_t a = 0; a < hs.size(); a++) {
        for (size_t c = a + 1; c < hs.size(); c++) {
            if (hs[c].sector != hs[a].sector || hs[c].track != hs[a].track) continue;
            size_t L = hs[c].syncStart - hs[a].syncStart;
            if (L > size_t(expected) * 8 / 10 && L < size_t(expected) * 12 / 10)
                return std::vector<uint8_t>(d + hs[a].syncStart, d + hs[a].syncStart + L);
        }
    }
    // Custom formats without DOS headers: find where the data starts
    // repeating, starting just after a sync mark.
    for (size_t a = 0; a + 64 < n && a < 2000; a++) {
        // From the start of the dump, else from the end of the first sync.
        if (a > 0 && (d[a - 1] != 0xFF || d[a] == 0xFF)) continue;
        // A window of identical bytes (e.g. an all-sync track) repeats anywhere.
        if (std::all_of(d + a, d + a + 64, [&](uint8_t b) { return b == d[a]; })) { if (a > 0) break; continue; }
        size_t lo = size_t(expected) * 8 / 10, hi = std::min(n - 64, size_t(expected) * 12 / 10 + a);
        for (size_t L = lo; a + L <= hi; L++) {
            size_t len = std::min<size_t>(1024, n - (a + L));
            if (len >= 64 && memcmp(d + a, d + a + L, len) == 0) {
                // Start the revolution at the sync before this point.
                size_t s = a;
                while (s > 0 && d[s - 1] == 0xFF) s--;
                if (s + L <= n) return std::vector<uint8_t>(d + s, d + s + L);
            }
        }
        if (a > 0) break;     // only try from the first sync
    }
    // No repeat: keep what was read and fill the rest of the revolution with gap.
    std::vector<uint8_t> t(d, d + std::min<size_t>(n, expected));
    if (syncedGap && !hs.empty()) {
        // Complete the track with the sectors that weren't captured, in their
        // usual order after the last one read, so the DOS can find its way
        // round. The dumping tool gave up on them because their data didn't
        // read back reliably, so they get readable headers but weak data
        // (no flux reversals), which some protections check reads back
        // differently each time. The captured bytes stay as they were.
        std::vector<bool> have(sectorsPerTrack(track), false);
        int last = -1;
        for (auto& h : hs) if (h.track == track && h.sector < (int)have.size()) { have[h.sector] = true; last = h.sector; }
        if (last >= 0) {
            static const uint8_t blank[256] = {0};
            int ns = (int)have.size();
            for (int i = 1; i < ns; i++) {
                int sec = (last + i) % ns;
                if (!have[sec]) {
                    size_t start = t.size();
                    encodeSector(track, sec, blank, hs[0].id1, hs[0].id2, t);
                    // header (5 sync + 10 + 9 gap) + data sync, then the block id byte stays
                    size_t data = start + 5 + 10 + 9 + 5 + 2;
                    std::fill(t.begin() + data, t.end() - 8, 0x00);
                }
            }
        }
        if ((int)t.size() < expected) t.insert(t.end(), expected - t.size(), 0x55);
        // The dump starts just after a sync mark, which now ends the track.
        t.insert(t.end(), 5, 0xFF);
    }
    if ((int)t.size() < expected) t.insert(t.end(), expected - t.size(), fill);
    return t;
}

bool loadGcrTracks(const uint8_t* data, size_t len, GcrTracks& out, std::string& err) {
    if (!tableReady) initTable();
    out.assign(85, std::vector<uint8_t>());
    int found = 0;
    if (len >= 0x100 && memcmp(data, "MNIB-1541-RAW", 13) == 0) {
        size_t p = 0x100;
        const uint8_t* prev = nullptr;
        for (int e = 0; e < 120; e++) {
            int ht = data[0x10 + e * 2];
            if (ht == 0) break;
            if (p + 0x2000 > len) break;
            if (ht >= 2 && ht <= 84) {
                bool truncated = false;
                out[ht] = nibRevolution(data + p, 0x2000, ht / 2, prev, &truncated);
                found++;
            }
            prev = data + p;
            p += 0x2000;
        }
    } else if (len >= 12 && memcmp(data, "GCR-1541", 8) == 0) {
        int n = data[9];
        for (int i = 0; i < n; i++) {
            size_t te = 12 + i * 4;
            if (te + 4 > len) break;
            uint32_t off = data[te] | (data[te + 1] << 8) | (data[te + 2] << 16) | (uint32_t(data[te + 3]) << 24);
            if (!off || off + 2 > len) continue;
            size_t tl = data[off] | (data[off + 1] << 8);
            if (off + 2 + tl > len || tl == 0) continue;
            int ht = i + 2;
            if (ht <= 84) { out[ht].assign(data + off + 2, data + off + 2 + tl); found++; }
        }
    } else {
        err = "Not a NIB or G64 disk image";
        return false;
    }
    if (!found) { err = "The disk image has no tracks"; return false; }
    return true;
}

static void gcrEncode(const uint8_t* in, int count, std::vector<uint8_t>& out) {
    static const uint8_t enc[16] = {0x0A, 0x0B, 0x12, 0x13, 0x0E, 0x0F, 0x16, 0x17,
                                    0x09, 0x19, 0x1A, 0x1B, 0x0D, 0x1D, 0x1E, 0x15};
    for (int i = 0; i < count; i += 4) {
        uint64_t bits = 0;
        for (int k = 0; k < 4; k++) {
            uint8_t b = in[i + k];
            bits = (bits << 10) | (enc[b >> 4] << 5) | enc[b & 15];
        }
        for (int k = 4; k >= 0; k--) out.push_back((bits >> (k * 8)) & 0xFF);
    }
}

static void encodeSector(int tr, int s, const uint8_t* data, uint8_t id1, uint8_t id2, std::vector<uint8_t>& out) {
    uint8_t hdr[8] = {0x08, uint8_t(s ^ tr ^ id2 ^ id1), uint8_t(s), uint8_t(tr), id2, id1, 0x0F, 0x0F};
    out.insert(out.end(), 5, 0xFF);                       // sync
    gcrEncode(hdr, 8, out);
    out.insert(out.end(), 9, 0x55);                       // header gap
    out.insert(out.end(), 5, 0xFF);                       // sync
    uint8_t blk[260] = {0x07};
    memcpy(blk + 1, data, 256);
    uint8_t chk = 0;
    for (int k = 1; k <= 256; k++) chk ^= blk[k];
    blk[257] = chk;
    gcrEncode(blk, 260, out);
    out.insert(out.end(), 8, 0x55);                       // inter-sector gap
}

static std::vector<uint8_t> encodeStandardTrack(int tr, const std::map<int, const uint8_t*>& sectors, uint8_t id1, uint8_t id2) {
    std::vector<uint8_t> out;
    int n = sectorsPerTrack(tr);
    static const uint8_t blank[256] = {0};
    for (int s = 0; s < n; s++) {
        auto it = sectors.find(s);
        encodeSector(tr, s, it != sectors.end() ? it->second : blank, id1, id2, out);
    }
    int want = standardTrackBytes(tr);
    if ((int)out.size() < want) out.insert(out.end(), want - out.size(), 0x55);
    return out;
}

GcrTracks d64ToGcr(const std::vector<uint8_t>& d64) {
    GcrTracks t(85);
    int tracks = d64.size() >= 196608 ? 40 : 35;
    int bam = d64Offset(18, 0);
    uint8_t id1 = d64.size() > (size_t)bam + 0xA3 ? d64[bam + 0xA2] : 'K';
    uint8_t id2 = d64.size() > (size_t)bam + 0xA3 ? d64[bam + 0xA3] : 'D';
    for (int tr = 1; tr <= tracks; tr++) {
        std::map<int, const uint8_t*> sectors;
        for (int s = 0; s < sectorsPerTrack(tr); s++) {
            int off = d64Offset(tr, s);
            if (off + 256 <= (int)d64.size()) sectors[s] = &d64[off];
        }
        t[tr * 2] = encodeStandardTrack(tr, sectors, id1, id2);
    }
    return t;
}
