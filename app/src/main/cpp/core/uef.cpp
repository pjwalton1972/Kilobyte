// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "uef.h"
#include <zlib.h>
#include <algorithm>
#include <cstring>

static float uefFloat(const uint8_t* p) {
    uint32_t u = p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24);
    float f;
    memcpy(&f, &u, 4);
    return f;
}

bool uefParse(const uint8_t* d, size_t len, std::vector<uint16_t>& events, std::string& err) {
    std::vector<uint8_t> raw;
    if (len >= 2 && d[0] == 0x1F && d[1] == 0x8B) {
        z_stream z{};
        if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK) { err = "Can't decompress the tape"; return false; }
        z.next_in = const_cast<uint8_t*>(d);
        z.avail_in = (uInt)len;
        uint8_t buf[16384];
        int r;
        do {
            z.next_out = buf; z.avail_out = sizeof buf;
            r = inflate(&z, Z_NO_FLUSH);
            raw.insert(raw.end(), buf, buf + (sizeof buf - z.avail_out));
        } while (r == Z_OK);
        inflateEnd(&z);
        if (r != Z_STREAM_END) { err = "The tape file is damaged"; return false; }
        d = raw.data(); len = raw.size();
    }
    if (len < 12 || memcmp(d, "UEF File!", 9) != 0) { err = "Not a .UEF tape file"; return false; }
    std::vector<uint16_t> ev;
    size_t p = 12;
    while (p + 6 <= len) {
        int id = d[p] | (d[p + 1] << 8);
        size_t n = d[p + 2] | (d[p + 3] << 8) | (d[p + 4] << 16) | (size_t(d[p + 5]) << 24);
        p += 6;
        if (p + n > len) n = len - p;
        const uint8_t* c = d + p;
        auto tones = [&](int cycles) { int k = std::max(1, cycles / 20); ev.insert(ev.end(), k, 0x100); };
        switch (id) {
            case 0x100: for (size_t i = 0; i < n; i++) ev.push_back(c[i]); break;
            case 0x104:
                if (n >= 3) for (size_t i = 3; i < n; i++) ev.push_back(c[0] == 7 ? (c[i] & 0x7F) : c[i]);
                break;
            case 0x110: if (n >= 2) tones(c[0] | (c[1] << 8)); break;
            case 0x111:
                if (n >= 4) { tones(c[0] | (c[1] << 8)); ev.push_back(0xAA); tones(c[2] | (c[3] << 8)); }
                break;
            case 0x112: if (n >= 2) { int k = std::max(1, (c[0] | (c[1] << 8)) / 20); ev.insert(ev.end(), k, 0x200); } break;
            case 0x113: if (n >= 4) { float b = uefFloat(c); ev.push_back(0x300 | std::max(1, std::min(255, int(b / 10)))); } break;
            case 0x116:
                if (n >= 4) { float s = uefFloat(c); int k = std::max(1, std::min(100000, int(s * 120))); ev.insert(ev.end(), k, 0x200); }
                break;
            default: break;
        }
        p += n;
    }
    if (ev.empty()) { err = "The tape is empty"; return false; }
    events = std::move(ev);
    return true;
}

int uefFirstExec(const std::vector<uint16_t>& tapeEvents) {
    for (size_t i = 0; i + 30 < tapeEvents.size(); i++) {
        if (tapeEvents[i] != 0x2A) continue;
        size_t j = i + 1;
        int k = 0;
        while (k < 11 && j < tapeEvents.size() && tapeEvents[j] != 0 && tapeEvents[j] < 0x100) { j++; k++; }
        if (k == 0 || k > 10 || j + 9 >= tapeEvents.size() || tapeEvents[j] != 0) continue;
        j++;
        bool ok = true;
        for (int q = 0; q < 8; q++) if (tapeEvents[j + q] >= 0x100) ok = false;
        if (!ok) continue;
        return tapeEvents[j + 4] | (tapeEvents[j + 5] << 8);
    }
    return -1;
}


std::vector<uint8_t> uefWrite(const std::vector<uint16_t>& ev) {
    std::vector<uint8_t> o = {'U', 'E', 'F', ' ', 'F', 'i', 'l', 'e', '!', 0, 10, 0};
    auto chunk = [&](int id, const std::vector<uint8_t>& c) {
        o.push_back(uint8_t(id)); o.push_back(uint8_t(id >> 8));
        uint32_t n = uint32_t(c.size());
        for (int i = 0; i < 4; i++) o.push_back(uint8_t(n >> (8 * i)));
        o.insert(o.end(), c.begin(), c.end());
    };
    auto cycles = [&](int id, size_t count) {          // 20 cycles (half-bits) a byte time
        while (count) {
            size_t k = std::min<size_t>(count, 3000);
            uint32_t c = uint32_t(k * 20);
            chunk(id, {uint8_t(c), uint8_t(c >> 8)});
            count -= k;
        }
    };
    size_t i = 0;
    while (i < ev.size()) {
        uint16_t e = ev[i];
        size_t j = i;
        if (e < 0x100) {
            std::vector<uint8_t> b;
            while (j < ev.size() && ev[j] < 0x100) b.push_back(uint8_t(ev[j++]));
            chunk(0x100, b);
        } else if (e == 0x100 || e == 0x200) {
            while (j < ev.size() && ev[j] == e) j++;
            cycles(e == 0x100 ? 0x110 : 0x112, j - i);
        } else {
            float f = float((e & 0xFF) * 10);
            uint32_t u; memcpy(&u, &f, 4);
            chunk(0x113, {uint8_t(u), uint8_t(u >> 8), uint8_t(u >> 16), uint8_t(u >> 24)});
            j = i + 1;
        }
        i = j;
    }
    return o;
}
