// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Reads the files out of a ZIP archive held in memory (stored or deflated
// entries; others are skipped).
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <zlib.h>

namespace zip {

struct Entry { std::string name; std::vector<uint8_t> data; };

inline bool read(const uint8_t* d, size_t len, std::vector<Entry>& out) {
    auto le16 = [](const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); };
    auto le32 = [](const uint8_t* p) { return uint32_t(p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24); };
    // find the end of central directory
    if (len < 22) return false;
    size_t e = len - 22;
    while (e > 0 && le32(d + e) != 0x06054B50) e--;
    if (le32(d + e) != 0x06054B50) return false;
    size_t n = le16(d + e + 10), cd = le32(d + e + 16);
    for (size_t i = 0; i < n && cd + 46 <= len; i++) {
        if (le32(d + cd) != 0x02014B50) return false;
        int method = le16(d + cd + 10);
        size_t csize = le32(d + cd + 20), usize = le32(d + cd + 24);
        size_t nl = le16(d + cd + 28), xl = le16(d + cd + 30), cl = le16(d + cd + 32);
        size_t lh = le32(d + cd + 42);
        Entry z;
        z.name.assign(reinterpret_cast<const char*>(d + cd + 46), nl);
        cd += 46 + nl + xl + cl;
        if (lh + 30 > len || le32(d + lh) != 0x04034B50) continue;
        size_t off = lh + 30 + le16(d + lh + 26) + le16(d + lh + 28);
        if (off + csize > len || usize > (16u << 20)) continue;
        if (method == 0) z.data.assign(d + off, d + off + csize);
        else if (method == 8) {
            z.data.resize(usize);
            z_stream zs{};
            zs.next_in = const_cast<Bytef*>(d + off); zs.avail_in = uInt(csize);
            zs.next_out = z.data.data(); zs.avail_out = uInt(usize);
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) continue;
            inflate(&zs, Z_FINISH);
            z.data.resize(zs.total_out);
            inflateEnd(&zs);
        } else continue;
        out.push_back(std::move(z));
    }
    return true;
}

}  // namespace zip
