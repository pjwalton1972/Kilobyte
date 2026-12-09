// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A small ZIP reader: the central directory, then each file stored or
// deflated (zlib's raw inflate).
#include "zipread.h"
#include <zlib.h>

static uint32_t le16(const uint8_t* p) { return p[0] | p[1] << 8; }
static uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | uint32_t(p[3]) << 24; }

bool readZip(const std::vector<uint8_t>& z, std::vector<ZipEntry>& out) {
    if (z.size() < 22) return false;
    size_t eocd = std::string::npos;
    for (size_t i = z.size() - 22; ; i--) {
        if (le32(&z[i]) == 0x06054B50) { eocd = i; break; }
        if (i == 0 || z.size() - i > 65557) break;
    }
    if (eocd == std::string::npos) return false;
    uint32_t count = le16(&z[eocd + 10]), cd = le32(&z[eocd + 16]);
    size_t p = cd;
    for (uint32_t n = 0; n < count; n++) {
        if (p + 46 > z.size() || le32(&z[p]) != 0x02014B50) return false;
        uint32_t method = le16(&z[p + 10]), csize = le32(&z[p + 20]), usize = le32(&z[p + 24]);
        uint32_t nlen = le16(&z[p + 28]), xlen = le16(&z[p + 30]), clen = le16(&z[p + 32]), local = le32(&z[p + 42]);
        if (p + 46 + nlen > z.size()) return false;
        std::string name(reinterpret_cast<const char*>(&z[p + 46]), nlen);
        std::vector<uint8_t> extra;
        if (p + 46 + nlen + xlen <= z.size()) extra.assign(z.begin() + long(p + 46 + nlen), z.begin() + long(p + 46 + nlen + xlen));
        p += 46 + nlen + xlen + clen;
        if (name.empty() || name.back() == '/') continue;
        if (local + 30 > z.size() || le32(&z[local]) != 0x04034B50) return false;
        size_t data = local + 30 + le16(&z[local + 26]) + le16(&z[local + 28]);
        if (data + csize > z.size() || usize > (512u << 20)) continue;
        ZipEntry e{name, {}, std::move(extra)};
        if (method == 0) e.data.assign(z.begin() + long(data), z.begin() + long(data + csize));
        else if (method == 8) {
            e.data.resize(usize);
            z_stream s{};
            if (inflateInit2(&s, -MAX_WBITS) != Z_OK) continue;
            s.next_in = const_cast<Bytef*>(&z[data]); s.avail_in = csize;
            s.next_out = e.data.data(); s.avail_out = usize;
            int r = inflate(&s, Z_FINISH);
            inflateEnd(&s);
            if (r != Z_STREAM_END) continue;
        } else continue;
        out.push_back(std::move(e));
    }
    return true;
}
