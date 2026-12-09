// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "tape.h"
#include <cstring>
#include <cstdint>
#include <zlib.h>

static const uint32_t MS = 3500;   // T-states per millisecond

void Tape::clear() {
    pulses.clear();
    blocks.clear();
    endLevel = false;
    mergeFloor = 0;
    rewind();
}

void Tape::addPause(uint32_t ms) {
    if (ms) addPulse(ms * MS, KIND_LOW);
}

void Tape::addData(const uint8_t* d, size_t len, uint32_t zero, uint32_t one, int usedBits) {
    for (size_t i = 0; i < len; i++) {
        int bits = (i == len - 1) ? usedBits : 8;
        for (int b = 0; b < bits; b++) {
            uint32_t l = (d[i] & (0x80 >> b)) ? one : zero;
            addPulse(l);
            addPulse(l);
        }
    }
}

void Tape::addStandardBlock(const uint8_t* d, size_t len, uint32_t pauseMs,
                            uint32_t pilot, uint32_t sync1, uint32_t sync2,
                            uint32_t zero, uint32_t one, uint32_t pilotCount, int usedBits, bool standard) {
    Block blk;
    blk.start = pulses.size();
    for (uint32_t i = 0; i < pilotCount; i++) addPulse(pilot);
    addPulse(sync1);
    addPulse(sync2);
    blk.dataStart = pulses.size();
    if (len) addData(d, len, zero, one, usedBits);
    addPause(pauseMs);
    blk.standard = standard && len >= 2;
    if (blk.standard) blk.data.assign(d, d + len);
    blocks.push_back(std::move(blk));
}

bool Tape::loadTAP(const uint8_t* d, size_t len, std::string& err) {
    clear();
    size_t p = 0;
    while (p + 2 <= len) {
        size_t bl = d[p] | (d[p + 1] << 8);
        p += 2;
        if (p + bl > len) { err = "Truncated TAP file"; break; }
        if (bl) {
            uint32_t pilotCount = (d[p] & 0x80) ? 3223 : 8063;
            addStandardBlock(d + p, bl, 1000, 2168, 667, 735, 855, 1710, pilotCount, 8, true);
        }
        p += bl;
    }
    if (pulses.empty()) { if (err.empty()) err = "Empty TAP file"; return false; }
    return true;
}

static inline uint32_t le16(const uint8_t* p) { return p[0] | (p[1] << 8); }
static inline uint32_t le24(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16); }
static inline uint32_t le32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }

// zlib stream (CSW v2 "Z-RLE", PZX doesn't use it).
static bool inflateAll(const uint8_t* src, size_t n, std::vector<uint8_t>& out) {
    z_stream zs{};
    if (inflateInit(&zs) != Z_OK) return false;
    zs.next_in = const_cast<Bytef*>(src);
    zs.avail_in = uInt(n);
    uint8_t buf[65536];
    int r;
    do {
        zs.next_out = buf; zs.avail_out = sizeof buf;
        r = inflate(&zs, Z_NO_FLUSH);
        if (r != Z_OK && r != Z_STREAM_END) break;
        out.insert(out.end(), buf, buf + (sizeof buf - zs.avail_out));
    } while (r != Z_STREAM_END && out.size() < (64u << 20));
    inflateEnd(&zs);
    return !out.empty();
}

void Tape::addLevel(uint64_t len, bool high) {
    if (!len) return;
    uint8_t kind = high ? KIND_HIGH : KIND_LOW;
    while (len) {
        if (pulses.size() > mergeFloor && pulses.back().kind == kind && pulses.back().len < 0x7FFFFFFFu) {
            uint64_t room = 0x7FFFFFFFu - pulses.back().len, take = len < room ? len : room;
            pulses.back().len += uint32_t(take);
            len -= take;
            continue;
        }
        uint32_t take = uint32_t(len < 0x7FFFFFFFu ? len : 0x7FFFFFFFu);
        addPulse(take, kind);
        len -= take;
    }
}

void Tape::addCsw(const uint8_t* d, size_t n, uint32_t rate, bool firstHigh, bool explicitFirst) {
    if (!rate) return;
    uint64_t frac = 0;
    bool lv = explicitFirst ? firstHigh : !endLevel;
    size_t i = 0;
    while (i < n) {
        uint32_t samples = d[i++];
        if (!samples) {
            if (i + 4 > n) break;
            samples = le32(d + i); i += 4;
        }
        frac += uint64_t(samples) * 3500000;
        uint64_t t = frac / rate;
        frac %= rate;
        addLevel(t, lv);
        lv = !lv;
    }
}

// TZX block 0x19: symbol tables for the pilot and the data.
void Tape::addGeneralized(const uint8_t* d, size_t len) {
    if (len < 14) return;
    uint32_t pause = le16(d), totp = le32(d + 2), totd = le32(d + 8);
    int npp = d[6], asp = d[7] ? d[7] : 256, npd = d[12], asd = d[13] ? d[13] : 256;
    size_t p = 14;
    beginBlock();
    bool lv = endLevel;
    auto symbol = [&](const uint8_t* def, int np) {
        int flags = def[0] & 3;
        for (int k = 0; k < np; k++) {
            uint32_t dur = le16(def + 1 + 2 * k);
            if (!dur) break;
            if (k == 0) {
                if (flags == 0) lv = !lv;
                else if (flags == 2) lv = false;
                else if (flags == 3) lv = true;
            } else {
                lv = !lv;
            }
            addLevel(dur, lv);
        }
    };
    if (totp) {
        size_t defLen = size_t(1 + 2 * npp);
        const uint8_t* defs = d + p;
        if (p + defLen * asp > len) return;
        p += defLen * asp;
        for (uint32_t i = 0; i < totp; i++) {
            if (p + 3 > len) return;
            int sym = d[p]; uint32_t rep = le16(d + p + 1); p += 3;
            if (sym >= asp) continue;
            for (uint32_t r = 0; r < rep; r++) symbol(defs + sym * defLen, npp);
        }
    }
    if (totd) {
        size_t defLen = size_t(1 + 2 * npd);
        const uint8_t* defs = d + p;
        if (p + defLen * asd > len) return;
        p += defLen * asd;
        int nb = 0;
        while ((1 << nb) < asd) nb++;
        if (!nb) nb = 1;
        uint64_t bit = 0;
        for (uint32_t i = 0; i < totd; i++) {
            int sym = 0;
            for (int b = 0; b < nb; b++, bit++) {
                size_t byte = p + bit / 8;
                if (byte >= len) return;
                sym = (sym << 1) | ((d[byte] >> (7 - bit % 8)) & 1);
            }
            if (sym < asd) symbol(defs + sym * defLen, npd);
        }
    }
    if (pause) {
        // The pause starts with an edge to finish the last pulse, then silence.
        addLevel(MS, !lv);
        addPause(pause > 1 ? pause - 1 : 0);
    }
}

// PZX: the Perfect ZX tape format (pulses, data blocks and pauses).
bool Tape::loadPZX(const uint8_t* d, size_t len, std::string& err) {
    clear();
    if (len < 8 || memcmp(d, "PZXT", 4) != 0) { err = "Not a PZX file"; return false; }
    size_t p = 0;
    bool lastWasPulses = false;
    while (p + 8 <= len) {
        const uint8_t* tag = d + p;
        uint32_t sz = le32(d + p + 4);
        p += 8;
        if (p + sz > len) sz = uint32_t(len - p);
        const uint8_t* b = d + p;
        bool wasPulses = false;
        if (!memcmp(tag, "PULS", 4)) {
            beginBlock();
            bool lv = false;
            size_t i = 0;
            while (i + 2 <= sz) {
                uint32_t count = 1, dur = le16(b + i); i += 2;
                if (dur > 0x8000) {
                    count = dur & 0x7FFF;
                    if (i + 2 > sz) break;
                    dur = le16(b + i); i += 2;
                }
                if (dur >= 0x8000) {
                    if (i + 2 > sz) break;
                    dur = ((dur & 0x7FFF) << 16) | le16(b + i); i += 2;
                }
                for (uint32_t k = 0; k < count; k++) { addLevel(dur, lv); lv = !lv; }
            }
            wasPulses = true;
        } else if (!memcmp(tag, "DATA", 4) && sz >= 8) {
            uint32_t bits = le32(b) & 0x7FFFFFFF;
            bool lv = (le32(b) >> 31) != 0;
            uint32_t tail = le16(b + 4);
            int p0 = b[6], p1 = b[7];
            size_t i = 8;
            if (i + 2 * size_t(p0 + p1) > sz) { p += sz; continue; }
            const uint8_t* s0 = b + i; i += 2 * p0;
            const uint8_t* s1 = b + i; i += 2 * p1;
            const uint8_t* data = b + i;
            size_t bytes = (bits + 7) / 8;
            if (i + bytes > sz) bytes = sz - i;
            // Recognise ROM-speed blocks so they can be fast-loaded.
            bool rom = p0 == 2 && p1 == 2 && bits % 8 == 0 && bytes >= 2 && bytes * 8 == bits &&
                le16(s0) > 700 && le16(s0) < 1000 && le16(s1) > 1450 && le16(s1) < 1950;
            if (lastWasPulses && rom && !blocks.empty()) {
                Block& bk = blocks.back();
                bk.dataStart = pulses.size();
                bk.standard = true;
                bk.data.assign(data, data + bytes);
            } else {
                beginBlock();
            }
            mergeFloor = pulses.size();
            for (uint32_t k = 0; k < bits && k / 8 < bytes; k++) {
                bool one = (data[k / 8] >> (7 - k % 8)) & 1;
                const uint8_t* seq = one ? s1 : s0;
                int n = one ? p1 : p0;
                for (int j = 0; j < n; j++) { addLevel(le16(seq + 2 * j), lv); lv = !lv; }
            }
            addLevel(tail, lv);
        } else if (!memcmp(tag, "PAUS", 4) && sz >= 4) {
            uint32_t v = le32(b);
            beginBlock(true);
            addLevel(v & 0x7FFFFFFF, (v >> 31) != 0);
        } else if (!memcmp(tag, "STOP", 4)) {
            beginBlock(true);
            addPulse(0, KIND_STOP);
        }
        lastWasPulses = wasPulses;
        p += sz;
    }
    if (pulses.empty()) { err = "PZX file contains no tape data"; return false; }
    return true;
}

// CSW: a sampled recording, as run lengths between edges.
bool Tape::loadCSW(const uint8_t* d, size_t len, std::string& err) {
    clear();
    if (len < 0x20 || memcmp(d, "Compressed Square Wave\x1A", 23) != 0) { err = "Not a CSW file"; return false; }
    int major = d[0x17];
    uint32_t rate; int comp; bool high; size_t start;
    if (major == 1) {
        rate = le16(d + 0x19); comp = d[0x1B]; high = d[0x1C] & 1; start = 0x20;
    } else {
        if (len < 0x34) { err = "Truncated CSW file"; return false; }
        rate = le32(d + 0x19); comp = d[0x21]; high = d[0x22] & 1; start = 0x34 + d[0x23];
    }
    if (start > len || !rate) { err = "Truncated CSW file"; return false; }
    beginBlock();
    if (comp == 2) {
        std::vector<uint8_t> raw;
        if (!inflateAll(d + start, len - start, raw)) { err = "Can't unpack this CSW file"; return false; }
        addCsw(raw.data(), raw.size(), rate, high, true);
    } else if (comp == 1) {
        addCsw(d + start, len - start, rate, high, true);
    } else {
        err = "Unknown CSW compression"; return false;
    }
    if (pulses.empty()) { err = "CSW file contains no tape data"; return false; }
    addPause(1000);
    return true;
}

bool Tape::loadTZX(const uint8_t* d, size_t len, std::string& err) {
    clear();
    if (len < 10 || memcmp(d, "ZXTape!\x1A", 8) != 0) { err = "Not a TZX file"; return false; }
    size_t p = 10;
    size_t loopStart = 0; int loopCount = 0;
    auto need = [&](size_t n) { return p + n <= len; };
    while (p < len) {
        uint8_t id = d[p++];
        switch (id) {
        case 0x10: {   // standard speed data
            if (!need(4)) goto truncated;
            uint32_t pause = le16(d + p), bl = le16(d + p + 2);
            p += 4;
            if (!need(bl)) goto truncated;
            uint32_t pilotCount = (bl && (d[p] & 0x80)) ? 3223 : 8063;
            addStandardBlock(d + p, bl, pause, 2168, 667, 735, 855, 1710, pilotCount, 8, true);
            p += bl;
            break;
        }
        case 0x11: {   // turbo speed data
            if (!need(18)) goto truncated;
            const uint8_t* h = d + p;
            uint32_t bl = le24(h + 15);
            p += 18;
            if (!need(bl)) goto truncated;
            addStandardBlock(d + p, bl, le16(h + 13), le16(h), le16(h + 2), le16(h + 4),
                             le16(h + 6), le16(h + 8), le16(h + 10), h[12] ? h[12] : 8, false);
            p += bl;
            break;
        }
        case 0x12: {   // pure tone
            if (!need(4)) goto truncated;
            uint32_t pl = le16(d + p), n = le16(d + p + 2);
            p += 4;
            Block b; b.start = pulses.size(); blocks.push_back(b);
            for (uint32_t i = 0; i < n; i++) addPulse(pl);
            break;
        }
        case 0x13: {   // pulse sequence
            if (!need(1)) goto truncated;
            uint32_t n = d[p++];
            if (!need(n * 2)) goto truncated;
            Block b; b.start = pulses.size(); blocks.push_back(b);
            for (uint32_t i = 0; i < n; i++) addPulse(le16(d + p + i * 2));
            p += n * 2;
            break;
        }
        case 0x14: {   // pure data
            if (!need(10)) goto truncated;
            const uint8_t* h = d + p;
            uint32_t bl = le24(h + 7);
            p += 10;
            if (!need(bl)) goto truncated;
            Block b; b.start = b.dataStart = pulses.size(); blocks.push_back(b);
            if (bl) addData(d + p, bl, le16(h), le16(h + 2), h[4] ? h[4] : 8);
            addPause(le16(h + 5));
            p += bl;
            break;
        }
        case 0x15: {   // direct recording
            if (!need(8)) goto truncated;
            const uint8_t* h = d + p;
            uint32_t tps = le16(h), pause = le16(h + 2), used = h[4] ? h[4] : 8, bl = le24(h + 5);
            p += 8;
            if (!need(bl)) goto truncated;
            Block b; b.start = pulses.size(); blocks.push_back(b);
            int cur = -1; uint32_t run = 0;
            for (uint32_t i = 0; i < bl; i++) {
                int bits = (i == bl - 1) ? used : 8;
                for (int k = 0; k < bits; k++) {
                    int v = (d[p + i] >> (7 - k)) & 1;
                    if (v != cur && run) { addPulse(run, cur ? KIND_HIGH : KIND_LOW); run = 0; }
                    cur = v; run += tps;
                }
            }
            if (run) addPulse(run, cur ? KIND_HIGH : KIND_LOW);
            addPause(pause);
            p += bl;
            break;
        }
        case 0x18: {   // CSW recording
            if (!need(4)) goto truncated;
            uint32_t bl = le32(d + p);
            if (!need(4 + size_t(bl)) || bl < 10) goto truncated;
            const uint8_t* h = d + p + 4;
            uint32_t pause = le16(h), rate = le24(h + 2), comp = h[5];
            beginBlock();
            const uint8_t* body = h + 10;
            size_t n = bl - 10;
            if (comp == 2) {
                std::vector<uint8_t> raw;
                if (inflateAll(body, n, raw)) addCsw(raw.data(), raw.size(), rate, false, false);
            } else {
                addCsw(body, n, rate, false, false);
            }
            addPause(pause);
            p += 4 + bl;
            break;
        }
        case 0x19: {   // generalized data
            if (!need(4)) goto truncated;
            uint32_t bl = le32(d + p);
            if (!need(4 + size_t(bl))) goto truncated;
            addGeneralized(d + p + 4, bl);
            p += 4 + bl;
            break;
        }
        case 0x4B: {   // Kansas City: skipped
            if (!need(4)) goto truncated;
            p += 4 + le32(d + p);
            break;
        }
        case 0x20: {   // pause or stop
            if (!need(2)) goto truncated;
            uint32_t ms = le16(d + p); p += 2;
            Block b; b.start = pulses.size(); b.silent = true; blocks.push_back(b);
            if (ms == 0) addPulse(0, KIND_STOP); else addPause(ms);
            break;
        }
        case 0x21: if (!need(1)) goto truncated; p += 1 + d[p]; break;     // group start
        case 0x22: case 0x27: break;                                       // group end, return
        case 0x23: p += 2; break;                                          // jump (ignored)
        case 0x24: if (!need(2)) goto truncated; loopCount = le16(d + p); p += 2; loopStart = pulses.size(); break;
        case 0x25: {   // loop end: repeat the pulses since the loop start
            size_t end = pulses.size();
            for (int i = 1; i < loopCount; i++)
                for (size_t k = loopStart; k < end; k++) { Pulse q = pulses[k]; addPulse(q.len, q.kind); }
            loopCount = 0;
            break;
        }
        case 0x26: if (!need(2)) goto truncated; p += 2 + le16(d + p) * 2; break;
        case 0x28: if (!need(2)) goto truncated; p += 2 + le16(d + p); break;
        case 0x2A: p += 4; { Block b; b.start = pulses.size(); b.silent = true; blocks.push_back(b); } addPulse(0, KIND_STOP); break;
        case 0x2B: if (!need(5)) goto truncated; addPulse(0, d[p + 4] ? KIND_HIGH : KIND_LOW); p += 5; break;
        case 0x30: if (!need(1)) goto truncated; p += 1 + d[p]; break;
        case 0x31: if (!need(2)) goto truncated; p += 2 + d[p + 1]; break;
        case 0x32: if (!need(2)) goto truncated; p += 2 + le16(d + p); break;
        case 0x33: if (!need(1)) goto truncated; p += 1 + d[p] * 3; break;
        case 0x35: if (!need(20)) goto truncated; p += 20 + le32(d + p + 16); break;
        case 0x5A: p += 9; break;
        case 0x16: case 0x17: case 0x34: case 0x40:   // deprecated blocks with length
            if (!need(4)) goto truncated;
            p += 4 + le32(d + p);
            break;
        default:
            // Unknown block: per spec, newer blocks start with a 32-bit length.
            if (!need(4)) goto truncated;
            p += 4 + le32(d + p);
            break;
        }
    }
    if (pulses.empty()) { err = "TZX file contains no tape data"; return false; }
    return true;
truncated:
    if (pulses.empty()) { err = "Truncated TZX file"; return false; }
    return true;   // play what we have
}

void Tape::ensureLeadIn(uint32_t ms) {
    uint32_t want = ms * MS;
    if (!pulses.empty() && pulses[0].kind == KIND_LOW && pulses[0].len >= want) return;
    pulses.insert(pulses.begin(), Pulse{want, KIND_LOW});
    for (Block& b : blocks) { b.start++; b.dataStart++; }
    Block lead; lead.start = 0; lead.silent = true;
    blocks.insert(blocks.begin(), lead);
}

void Tape::advance(int dt) {
    while (playing && dt > 0) {
        if (remaining > dt) { remaining -= dt; return; }
        dt -= (int)remaining;
        remaining = 0;
        if (pos >= pulses.size()) { playing = false; return; }
        const Pulse& p = pulses[pos++];
        switch (p.kind) {
            case KIND_TOGGLE: level = !level; break;
            case KIND_LOW: level = false; break;
            case KIND_HIGH: level = true; break;
            case KIND_STOP: playing = false; return;
        }
        remaining = p.len;
    }
}

const Tape::Block* Tape::currentStandardBlock() const {
    size_t i = 0, cur = SIZE_MAX;
    for (; i < blocks.size(); i++) {
        if (blocks[i].start <= pos) cur = i; else break;
    }
    if (cur == SIZE_MAX) return nullptr;
    // Step over pause/stop blocks sitting in front of the data.
    while (cur < blocks.size() && blocks[cur].silent) cur++;
    if (cur >= blocks.size()) return nullptr;
    const Block& b = blocks[cur];
    if (b.standard && pos <= b.dataStart) return &b;
    return nullptr;
}

void Tape::skipPast(const Block* b) {
    size_t next = pulses.size();
    for (size_t i = 0; i + 1 < blocks.size(); i++)
        if (&blocks[i] == b) { next = blocks[i + 1].start; break; }
    pos = next;
    remaining = 0;
    level = false;
}
