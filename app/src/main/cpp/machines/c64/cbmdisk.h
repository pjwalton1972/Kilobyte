// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Commodore DOS file access on .D64 images, for the "virtual drive" fast
// loading used by the C64 and VIC-20 (KERNAL LOAD trap).
#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace cbmdisk {

struct File { std::string name; uint8_t type; std::vector<uint8_t> data; };   // data starts with the load address

inline int offset(int track, int sector) {
    int off = 0;
    for (int t = 1; t < track; t++) off += t <= 17 ? 21 : t <= 24 ? 19 : t <= 30 ? 18 : 17;
    return (off + sector) * 256;
}

inline bool readChain(const std::vector<uint8_t>& d64, int t, int s, std::vector<uint8_t>& out) {
    out.clear();
    for (int guard = 0; t != 0 && guard < 800; guard++) {
        int off = offset(t, s);
        if (off < 0 || off + 256 > (int)d64.size()) return !out.empty();
        const uint8_t* p = &d64[off];
        if (p[0] == 0) {
            for (int i = 2; i <= p[1] && i < 256; i++) out.push_back(p[i]);
            return true;
        }
        out.insert(out.end(), p + 2, p + 256);
        t = p[0]; s = p[1];
    }
    return !out.empty();
}

inline std::vector<File> files(const std::vector<uint8_t>& d64, bool withData = true) {
    std::vector<File> out;
    if (d64.size() < 174848) return out;
    int t = 18, s = 1;
    for (int guard = 0; t != 0 && guard < 20; guard++) {
        int off = offset(t, s);
        if (off + 256 > (int)d64.size()) break;
        const uint8_t* sec = &d64[off];
        for (int e = 0; e < 8; e++) {
            const uint8_t* ent = sec + e * 32;
            uint8_t type = ent[2];
            if ((type & 7) == 0 || !(type & 0x80)) continue;
            File f{"", type, {}};
            for (int i = 5; i < 21 && ent[i] != 0xA0; i++) f.name += (char)ent[i];
            if ((type & 7) == 2 && withData) readChain(d64, ent[3], ent[4], f.data);
            else if ((type & 7) == 2) {     // just the load address
                int o = offset(ent[3], ent[4]);
                if (o + 4 <= (int)d64.size()) f.data = {d64[o + 2], d64[o + 3]};
            }
            out.push_back(std::move(f));
        }
        t = sec[0]; s = sec[1];
    }
    return out;
}

// The directory as a BASIC program (what LOAD"$",8 gives).
inline std::vector<uint8_t> directory(const std::vector<uint8_t>& d64, uint16_t loadAddr) {
    std::vector<uint8_t> o = {uint8_t(loadAddr & 0xFF), uint8_t(loadAddr >> 8)};
    auto line = [&](int number, const std::string& text) {
        o.push_back(0x01); o.push_back(0x01);
        o.push_back(number & 0xFF); o.push_back(number >> 8);
        for (char c : text) o.push_back((uint8_t)c);
        o.push_back(0);
    };
    int off = offset(18, 0);
    std::string head = "\x12\"";
    for (int i = 0; i < 16; i++) { uint8_t c = d64[off + 0x90 + i]; head += (char)(c == 0xA0 ? ' ' : c); }
    head += "\" ";
    head += (char)d64[off + 0xA2]; head += (char)d64[off + 0xA3];
    head += " 2A";
    line(0, head);
    int t = 18, s = 1;
    for (int guard = 0; t != 0 && guard < 20; guard++) {
        const uint8_t* sec = &d64[offset(t, s)];
        for (int e = 0; e < 8; e++) {
            const uint8_t* ent = sec + e * 32;
            uint8_t type = ent[2];
            if ((type & 7) == 0) continue;
            int blocks = ent[30] | (ent[31] << 8);
            std::string txt = blocks < 10 ? "   " : blocks < 100 ? "  " : " ";
            std::string name;
            for (int i = 5; i < 21 && ent[i] != 0xA0; i++) name += (char)ent[i];
            txt += "\"" + name + "\"";
            txt += std::string(std::max(0, 17 - (int)name.size()), ' ');
            static const char* types[] = {"DEL", "SEQ", "PRG", "USR", "REL", "???", "???", "???"};
            txt += types[type & 7];
            line(blocks, txt);
        }
        t = sec[0]; s = sec[1];
    }
    int free = 0;
    for (int tr = 1; tr <= 35; tr++) if (tr != 18) free += d64[off + 4 * tr];
    line(free, "BLOCKS FREE.");
    o.push_back(0); o.push_back(0);
    return o;
}

inline bool matchName(const std::string& name, const std::vector<uint8_t>& pat) {
    size_t i = 0;
    for (; i < pat.size(); i++) {
        if (pat[i] == '*') return true;
        if (i >= name.size()) return false;
        if (pat[i] != '?' && pat[i] != (uint8_t)name[i]) return false;
    }
    return i == name.size();
}

inline int sectorsOn(int track) { return track <= 17 ? 21 : track <= 24 ? 19 : track <= 30 ? 18 : 17; }

// BAM on 18/0: for track t, a free count then three bitmap bytes (1 = free).
inline bool bamFree(const std::vector<uint8_t>& d64, int t, int s) {
    return d64[offset(18, 0) + 4 * t + 1 + s / 8] & (1 << (s % 8));
}
inline void bamSet(std::vector<uint8_t>& d64, int t, int s, bool free) {
    int o = offset(18, 0) + 4 * t;
    uint8_t& b = d64[o + 1 + s / 8];
    bool was = b & (1 << (s % 8));
    if (was == free) return;
    if (free) { b |= uint8_t(1 << (s % 8)); d64[o]++; } else { b &= uint8_t(~(1 << (s % 8))); d64[o]--; }
}

// Free a file's sector chain.
inline void freeChain(std::vector<uint8_t>& d64, int t, int s) {
    for (int guard = 0; t >= 1 && t <= 35 && guard < 800; guard++) {
        int off = offset(t, s);
        if (s >= sectorsOn(t) || off + 256 > (int)d64.size()) break;
        bamSet(d64, t, s, true);
        int nt = d64[off], ns = d64[off + 1];
        t = nt; s = ns;
    }
}

// A free sector as the 1541 picks them: tracks nearest the directory first,
// interleave 10 within a track. False when the disk is full.
inline bool allocate(std::vector<uint8_t>& d64, int& t, int& s, int prevT = 0, int prevS = 0) {
    static const int order[34] = {17, 19, 16, 20, 15, 21, 14, 22, 13, 23, 12, 24, 11, 25, 10, 26, 9, 27, 8, 28, 7, 29, 6, 30, 5, 31, 4, 32, 3, 33, 2, 34, 1, 35};
    if (prevT) {                                           // stay on the track, 10 sectors on
        int n = sectorsOn(prevT);
        for (int k = 0; k < n; k++) {
            int c = (prevS + 10 + k) % n;
            if (bamFree(d64, prevT, c)) { t = prevT; s = c; bamSet(d64, t, s, false); return true; }
        }
    }
    for (int tr : order) {
        if (d64[offset(18, 0) + 4 * tr] == 0) continue;
        for (int c = 0; c < sectorsOn(tr); c++)
            if (bamFree(d64, tr, c)) { t = tr; s = c; bamSet(d64, t, s, false); return true; }
    }
    return false;
}

// Write a file (data starts with the load address for a PRG), replacing one
// of the same name, as SAVE "@0:NAME" would. Returns a CBM DOS error number
// (0 = OK, 72 = disk full).
inline int saveFile(std::vector<uint8_t>& d64, std::string name, const std::vector<uint8_t>& data, uint8_t type = 0x82) {
    if (d64.size() < 174848) return 74;                     // drive not ready
    if (!name.empty() && name[0] == '@') { auto c = name.find(':'); name = c == std::string::npos ? name.substr(1) : name.substr(c + 1); }
    else if (name.size() > 2 && name[1] == ':' && (name[0] == '0' || name[0] == '1')) name = name.substr(2);
    if (auto c = name.find(','); c != std::string::npos) name = name.substr(0, c);
    if (name.size() > 16) name.resize(16);
    if (name.empty()) return 34;                            // syntax error (no name)
    std::vector<uint8_t> backup = d64;
    // an existing file of the same name goes first
    int t = 18, s = 1;
    int freeT = 0, freeS = 0, freeE = -1, lastT = 18, lastS = 1;
    for (int guard = 0; t != 0 && guard < 20; guard++) {
        int off = offset(t, s);
        for (int e = 0; e < 8; e++) {
            uint8_t* ent = &d64[off + e * 32];
            std::string n;
            for (int i = 5; i < 21 && ent[i] != 0xA0; i++) n += (char)ent[i];
            if ((ent[2] & 7) != 0 && n == name) { freeChain(d64, ent[3], ent[4]); ent[2] = 0; }
            if ((ent[2] & 7) == 0 && freeE < 0) { freeT = t; freeS = s; freeE = e; }
        }
        lastT = t; lastS = s;
        t = d64[off]; s = d64[off + 1];
    }
    if (freeE < 0) {                                        // a new directory sector on track 18
        int ns = -1;
        for (int k = 0; k < 19; k++) { int c = (lastS + 3 + k) % 19; if (c != 0 && bamFree(d64, 18, c)) { ns = c; break; } }
        if (ns < 0) { d64 = backup; return 72; }
        bamSet(d64, 18, ns, false);
        int lo = offset(18, lastS);
        d64[lo] = 18; d64[lo + 1] = uint8_t(ns);
        int no = offset(18, ns);
        std::fill(d64.begin() + no, d64.begin() + no + 256, 0);
        d64[no + 1] = 0xFF;
        freeT = 18; freeS = ns; freeE = 0;
    }
    // the data
    int ft = 0, fs = 0, pt = 0, ps = 0, blocks = 0;
    size_t pos = 0;
    do {
        int ct, cs;
        if (!allocate(d64, ct, cs, pt, ps)) { d64 = backup; return 72; }
        if (pt) { int po = offset(pt, ps); d64[po] = uint8_t(ct); d64[po + 1] = uint8_t(cs); }
        else { ft = ct; fs = cs; }
        int o = offset(ct, cs);
        size_t n = std::min<size_t>(254, data.size() - pos);
        std::fill(d64.begin() + o, d64.begin() + o + 256, 0);
        std::copy(data.begin() + pos, data.begin() + pos + n, d64.begin() + o + 2);
        d64[o] = 0; d64[o + 1] = uint8_t(n + 1);
        pos += n; pt = ct; ps = cs; blocks++;
    } while (pos < data.size());
    uint8_t* ent = &d64[offset(freeT, freeS) + freeE * 32];
    std::fill(ent + 2, ent + 32, 0);
    ent[2] = type; ent[3] = uint8_t(ft); ent[4] = uint8_t(fs);
    for (int i = 0; i < 16; i++) ent[5 + i] = i < (int)name.size() ? uint8_t(name[i]) : 0xA0;
    ent[30] = uint8_t(blocks); ent[31] = uint8_t(blocks >> 8);
    return 0;
}

// A newly formatted 35-track disk.
inline std::vector<uint8_t> blankDisk(const std::string& name, const std::string& id) {
    std::vector<uint8_t> d(174848, 0);
    int b = offset(18, 0);
    d[b] = 18; d[b + 1] = 1; d[b + 2] = 0x41;
    for (int t = 1; t <= 35; t++) {
        int n = sectorsOn(t);
        d[b + 4 * t] = uint8_t(n);
        for (int s2 = 0; s2 < n; s2++) d[b + 4 * t + 1 + s2 / 8] |= uint8_t(1 << (s2 % 8));
    }
    bamSet(d, 18, 0, false); bamSet(d, 18, 1, false);
    for (int i = 0; i < 16; i++) d[b + 0x90 + i] = i < (int)name.size() ? uint8_t(name[i]) : 0xA0;
    d[b + 0xA0] = d[b + 0xA1] = 0xA0;
    d[b + 0xA2] = id.size() > 0 ? uint8_t(id[0]) : '0'; d[b + 0xA3] = id.size() > 1 ? uint8_t(id[1]) : '0';
    d[b + 0xA4] = 0xA0; d[b + 0xA5] = '2'; d[b + 0xA6] = 'A';
    for (int i = 0xA7; i <= 0xAA; i++) d[b + i] = 0xA0;
    d[offset(18, 1) + 1] = 0xFF;
    return d;
}

}  // namespace cbmdisk
