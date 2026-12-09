// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "cbmdos.h"
#include <cstdio>
#include <cstring>

// ---------------------------------------------------------------- image

bool CbmImage::open(const uint8_t* data, size_t len) {
    Kind k = NONE;
    if (len == 174848 || len == 175531 || len == 196608 || len == 197376) k = D64;
    else if (len == 533248 || len == 535331) k = D80;
    else if (len == 1066496 || len == 1070662) k = D82;
    if (k == NONE) return false;
    kind = k;
    size_t keep = k == D64 ? (len >= 196608 ? 196608 : 174848) : k == D80 ? 533248 : 1066496;
    img.assign(data, data + keep);
    dirty = false;
    return true;
}

int CbmImage::sectors(int t) const {
    if (kind == D64) return t <= 17 ? 21 : t <= 24 ? 19 : t <= 30 ? 18 : 17;
    int tt = t > 77 ? t - 77 : t;
    return tt <= 39 ? 29 : tt <= 53 ? 27 : tt <= 64 ? 25 : 23;
}

int CbmImage::offset(int t, int s) const {
    if (kind == NONE || t < 1 || t > tracks() || s < 0 || s >= sectors(t)) return -1;
    int off = 0;
    for (int i = 1; i < t; i++) off += sectors(i);
    off = (off + s) * 256;
    return off + 256 <= (int)img.size() ? off : -1;
}

uint8_t* CbmImage::bam(int t) {
    if (kind == D64) {
        int h = offset(18, 0);
        if (t <= 35) return &img[h + 4 + 4 * (t - 1)];
        return &img[h + 0xC0 + 4 * (t - 36)];   // 40-track images (SpeedDOS layout)
    }
    int blk = (t - 1) / 50;
    return &img[offset(38, blk * 3) + 6 + 5 * ((t - 1) % 50)];
}

bool CbmImage::isFree(int t, int s) const {
    const uint8_t* b = bam(t);
    return (b[1 + s / 8] >> (s & 7)) & 1;
}

void CbmImage::setUsed(int t, int s, bool used) {
    uint8_t* b = bam(t);
    bool wasFree = (b[1 + s / 8] >> (s & 7)) & 1;
    if (used && wasFree) { b[1 + s / 8] &= uint8_t(~(1 << (s & 7))); b[0]--; }
    if (!used && !wasFree) { b[1 + s / 8] |= uint8_t(1 << (s & 7)); b[0]++; }
}

bool CbmImage::allocate(int& t, int& s, int nearT, int nearS, int interleave) {
    auto tryTrack = [&](int tr, int start) {
        int n = sectors(tr);
        if (bam(tr)[0] == 0) return false;
        for (int i = 0; i < n; i++) {
            int sec = (start + i) % n;
            if (isFree(tr, sec)) { t = tr; s = sec; setUsed(tr, sec, true); return true; }
        }
        return false;
    };
    int dt = dirTrack();
    if (nearT > 0 && nearT != dt && tryTrack(nearT, (nearS + interleave) % sectors(nearT))) return true;
    for (int d = 1; d < tracks(); d++) {
        for (int sign = -1; sign <= 1; sign += 2) {
            int tr = dt + sign * d;
            if (tr < 1 || tr > tracks() || tr == dt) continue;
            if (tryTrack(tr, 0)) return true;
        }
    }
    return false;
}

int CbmImage::blocksFree() const {
    int n = 0;
    for (int t = 1; t <= tracks(); t++) if (t != dirTrack()) n += bam(t)[0];
    return n;
}

std::string CbmImage::diskName() const {
    int h = offset(dirTrack(), 0);
    int o = kind == D64 ? 0x90 : 6;
    std::string s;
    for (int i = 0; i < 16; i++) s += char(img[h + o + i]);
    return s;
}

std::string CbmImage::diskId() const {
    int h = offset(dirTrack(), 0);
    int o = kind == D64 ? 0xA2 : 0x18;
    return std::string{char(img[h + o]), char(img[h + o + 1])};
}

std::string CbmImage::dosType() const {
    int h = offset(dirTrack(), 0);
    int o = kind == D64 ? 0xA5 : 0x1B;
    return std::string{char(img[h + o]), char(img[h + o + 1])};
}

std::vector<CbmImage::Entry> CbmImage::directory() const {
    std::vector<Entry> out;
    if (!loaded()) return out;
    int t = dirTrack(), s = 1;
    for (int guard = 0; t != 0 && guard < 120; guard++) {
        int off = offset(t, s);
        if (off < 0) break;
        const uint8_t* sec = &img[off];
        for (int e = 0; e < 8; e++) {
            const uint8_t* ent = sec + e * 32;
            Entry x;
            x.sector = off; x.index = e;
            x.type = ent[2];
            if ((x.type & 7) == 0 && !(x.type & 0x80)) continue;   // empty
            for (int i = 5; i < 21 && ent[i] != 0xA0; i++) x.name += char(ent[i]);
            x.track = ent[3]; x.sec = ent[4];
            x.blocks = ent[30] | (ent[31] << 8);
            out.push_back(x);
        }
        t = sec[0]; s = sec[1];
    }
    return out;
}

bool CbmImage::readFile(const Entry& e, std::vector<uint8_t>& out) const {
    out.clear();
    int t = e.track, s = e.sec;
    for (int guard = 0; t != 0 && guard < 5000; guard++) {
        int off = offset(t, s);
        if (off < 0) return !out.empty();
        const uint8_t* p = &img[off];
        if (p[0] == 0) {
            for (int i = 2; i <= p[1] && i < 256; i++) out.push_back(p[i]);
            return true;
        }
        out.insert(out.end(), p + 2, p + 256);
        t = p[0]; s = p[1];
    }
    return true;
}

bool CbmImage::writeFile(const std::string& name, uint8_t type, const std::vector<uint8_t>& data) {
    if (!loaded()) return false;
    int blocks = std::max<int>(1, int((data.size() + 253) / 254));
    // A directory slot first.
    int dt = dirTrack();
    int slot = -1, t = dt, s = 1, lastOff = -1;
    for (int guard = 0; t != 0 && guard < 120 && slot < 0; guard++) {
        int off = offset(t, s);
        if (off < 0) break;
        for (int e = 0; e < 8; e++) {
            uint8_t ty = img[off + e * 32 + 2];
            if ((ty & 7) == 0 && !(ty & 0x80)) { slot = off + e * 32; break; }
        }
        lastOff = off;
        t = img[off]; s = img[off + 1];
    }
    if (slot < 0) {
        // A new directory sector on the directory track.
        if (lastOff < 0 || bam(dt)[0] == 0) return false;
        int n = sectors(dt), ns = -1;
        int cur = img[lastOff] == 0 ? 1 : 1;
        for (int i = 1; i <= n; i++) {
            int cand = (cur + i * 3) % n;
            if (cand != 0 && isFree(dt, cand)) { ns = cand; break; }
        }
        if (ns < 0) for (int i = 1; i < n; i++) if (isFree(dt, i)) { ns = i; break; }
        if (ns < 0) return false;
        if (blocksFree() < blocks) return false;
        setUsed(dt, ns, true);
        img[lastOff] = uint8_t(dt); img[lastOff + 1] = uint8_t(ns);
        int no = offset(dt, ns);
        memset(&img[no], 0, 256);
        img[no + 1] = 0xFF;
        slot = no;
    }
    if (blocksFree() < blocks) return false;
    // The data chain.
    int ft = 0, fs = 0, pt = 0, ps = 0, prevOff = -1;
    int interleave = kind == D64 ? 10 : 6;
    for (int b = 0; b < blocks; b++) {
        int nt, ns;
        if (!allocate(nt, ns, pt, ps, interleave)) return false;
        int off = offset(nt, ns);
        if (prevOff >= 0) { img[prevOff] = uint8_t(nt); img[prevOff + 1] = uint8_t(ns); }
        else { ft = nt; fs = ns; }
        memset(&img[off], 0, 256);
        size_t from = size_t(b) * 254, n = std::min<size_t>(254, data.size() - std::min(data.size(), from));
        if (n) memcpy(&img[off + 2], &data[from], n);
        img[off] = 0; img[off + 1] = uint8_t(n + 1);
        prevOff = off; pt = nt; ps = ns;
    }
    uint8_t* ent = &img[slot];
    ent[2] = uint8_t(0x80 | type);
    ent[3] = uint8_t(ft); ent[4] = uint8_t(fs);
    for (int i = 0; i < 16; i++) ent[5 + i] = i < (int)name.size() ? uint8_t(name[i]) : 0xA0;
    for (int i = 21; i < 30; i++) ent[i] = 0;
    ent[30] = uint8_t(blocks); ent[31] = uint8_t(blocks >> 8);
    dirty = true;
    return true;
}

void CbmImage::scratch(const Entry& e) {
    int t = e.track, s = e.sec;
    for (int guard = 0; t != 0 && guard < 5000; guard++) {
        int off = offset(t, s);
        if (off < 0) break;
        setUsed(t, s, false);
        int nt = img[off], ns = img[off + 1];
        t = nt; s = ns;
    }
    img[e.sector + e.index * 32 + 2] = 0;
    dirty = true;
}

bool CbmImage::rename(const Entry& e, const std::string& name) {
    uint8_t* ent = &img[e.sector + e.index * 32];
    for (int i = 0; i < 16; i++) ent[5 + i] = i < (int)name.size() ? uint8_t(name[i]) : 0xA0;
    dirty = true;
    return true;
}

std::vector<uint8_t> CbmImage::blank(Kind k, const std::string& name, const std::string& id) {
    CbmImage c;
    c.kind = k;
    c.img.assign(k == D64 ? 174848 : k == D80 ? 533248 : 1066496, 0);
    c.format(name, id);
    return c.img;
}

void CbmImage::format(const std::string& name, const std::string& id) {
    std::fill(img.begin(), img.end(), 0);
    auto pad = [&](uint8_t* p, const std::string& s, int n) { for (int i = 0; i < n; i++) p[i] = i < (int)s.size() ? uint8_t(s[i]) : 0xA0; };
    std::string i2 = id.size() >= 2 ? id.substr(0, 2) : id + std::string(2 - id.size(), '0');
    if (kind == D64) {
        uint8_t* h = &img[offset(18, 0)];
        h[0] = 18; h[1] = 1; h[2] = 'A';
        for (int t = 1; t <= 35; t++) {
            uint8_t* b = &h[4 + 4 * (t - 1)];
            int n = sectors(t);
            b[0] = uint8_t(n);
            for (int s = 0; s < n; s++) b[1 + s / 8] |= uint8_t(1 << (s & 7));
        }
        if (tracks() == 40) for (int t = 36; t <= 40; t++) {
            uint8_t* b = &h[0xC0 + 4 * (t - 36)];
            b[0] = 17; b[1] = b[2] = 0xFF; b[3] = 0x01;
        }
        pad(h + 0x90, name, 16);
        h[0xA0] = h[0xA1] = 0xA0;
        h[0xA2] = uint8_t(i2[0]); h[0xA3] = uint8_t(i2[1]);
        h[0xA4] = 0xA0; h[0xA5] = '2'; h[0xA6] = 'A';
        for (int i = 0xA7; i <= 0xAA; i++) h[i] = 0xA0;
        setUsed(18, 0, true); setUsed(18, 1, true);
        uint8_t* d = &img[offset(18, 1)];
        d[1] = 0xFF;
    } else {
        int blocksN = (tracks() + 49) / 50;
        uint8_t* h = &img[offset(39, 0)];
        h[0] = 38; h[1] = 0; h[2] = 'C';
        pad(h + 6, name, 16);
        h[22] = h[23] = 0xA0;
        h[24] = uint8_t(i2[0]); h[25] = uint8_t(i2[1]);
        h[26] = 0xA0; h[27] = '2'; h[28] = 'C';
        for (int i = 29; i <= 32; i++) h[i] = 0xA0;
        for (int b = 0; b < blocksN; b++) {
            uint8_t* p = &img[offset(38, b * 3)];
            if (b + 1 < blocksN) { p[0] = 38; p[1] = uint8_t((b + 1) * 3); }
            else { p[0] = 39; p[1] = 1; }
            p[2] = 'C';
            p[4] = uint8_t(1 + 50 * b);
            p[5] = uint8_t(std::min(51 + 50 * b, tracks() + 1));
            for (int t = 1 + 50 * b; t < p[5]; t++) {
                uint8_t* e = &p[6 + 5 * (t - 1 - 50 * b)];
                int n = sectors(t);
                e[0] = uint8_t(n);
                for (int s = 0; s < n; s++) e[1 + s / 8] |= uint8_t(1 << (s & 7));
            }
        }
        for (int b = 0; b < blocksN; b++) setUsed(38, b * 3, true);
        setUsed(39, 0, true); setUsed(39, 1, true);
        uint8_t* d = &img[offset(39, 1)];
        d[1] = 0xFF;
    }
    dirty = true;
}

// ---------------------------------------------------------------- drive

void CbmDrive::reset() {
    for (auto& c : ch) c = Channel();
    setStatus(73, kindName(), 0, 0);
    busy = false;
}

const char* CbmDrive::kindName() const {
    return disk.kind == CbmImage::D80 ? "CBM DOS V2.5 8050" : disk.kind == CbmImage::D82 ? "CBM DOS V2.7 8250" : "CBM DOS V2.1 4040";
}

void CbmDrive::setStatus(int code, const char* text, int a, int b) {
    char buf[64];
    snprintf(buf, sizeof buf, "%02d,%s,%02d,%02d\r", code, text, a, b);
    statusBuf.assign(buf, buf + strlen(buf));
    statusPos = 0;
}

bool CbmDrive::match(const std::string& pattern, const std::string& name) {
    size_t i = 0;
    for (; i < pattern.size(); i++) {
        if (pattern[i] == '*') return true;
        if (i >= name.size()) return false;
        if (pattern[i] != '?' && pattern[i] != name[i]) return false;
    }
    return i == name.size();
}

static std::string stripDrive(const std::string& s) {
    if (s.size() >= 2 && (s[0] == '0' || s[0] == '1') && s[1] == ':') return s.substr(2);
    if (!s.empty() && s[0] == ':') return s.substr(1);
    return s;
}

std::vector<uint8_t> CbmDrive::listing(const std::string& patternIn) {
    std::string pattern = patternIn.empty() ? "*" : patternIn;
    std::vector<uint8_t> o = {0x01, 0x04};
    auto line = [&](int number, const std::string& text) {
        o.push_back(0x01); o.push_back(0x01);
        o.push_back(uint8_t(number)); o.push_back(uint8_t(number >> 8));
        for (char c : text) o.push_back(uint8_t(c));
        o.push_back(0);
    };
    std::string head = "\x12\"";
    for (char c : disk.diskName()) head += (uint8_t)c == 0xA0 ? ' ' : c;
    head += "\" " + disk.diskId() + " " + disk.dosType();
    line(0, head);
    static const char* types[] = {"DEL", "SEQ", "PRG", "USR", "REL", "???", "???", "???"};
    for (auto& e : disk.directory()) {
        if (!match(pattern, e.name)) continue;
        std::string t;
        if (e.blocks < 10) t += "   "; else if (e.blocks < 100) t += "  "; else if (e.blocks < 1000) t += " ";
        t += "\"" + e.name + "\"";
        while (t.size() < 22) t += ' ';
        t += (e.type & 0x80) ? ' ' : '*';
        t += types[e.type & 7];
        t += (e.type & 0x40) ? '<' : ' ';
        line(e.blocks, t);
    }
    line(disk.blocksFree(), "BLOCKS FREE.             ");
    o.push_back(0); o.push_back(0);
    return o;
}

void CbmDrive::open(int sa, const std::vector<uint8_t>& nameBytes) {
    sa &= 15;
    if (sa == 15) { command(nameBytes); return; }
    Channel& c = ch[sa];
    c = Channel();
    std::string s(nameBytes.begin(), nameBytes.end());
    while (!s.empty() && (s.back() == '\r' || s.back() == ' ')) s.pop_back();
    if (!disk.loaded()) { setStatus(74, "DRIVE NOT READY"); return; }
    if (!s.empty() && s[0] == '#') { c.open = true; setStatus(0, " OK"); return; }
    if (!s.empty() && s[0] == '$') {
        std::string p = s.substr(1);
        size_t colon = p.find(':');
        p = colon == std::string::npos ? std::string() : p.substr(colon + 1);
        c.open = true; c.data = listing(p); c.pos = 0;
        setStatus(0, " OK");
        return;
    }
    bool replace = false;
    if (!s.empty() && s[0] == '@') { replace = true; s = s.substr(1); }
    s = stripDrive(s);
    std::vector<std::string> parts;
    size_t st = 0;
    for (;;) {
        size_t comma = s.find(',', st);
        parts.push_back(s.substr(st, comma == std::string::npos ? std::string::npos : comma - st));
        if (comma == std::string::npos) break;
        st = comma + 1;
    }
    std::string name = parts[0];
    int type = sa == 1 ? 2 : -1;
    char mode = sa == 1 ? 'W' : 'R';
    for (size_t i = 1; i < parts.size(); i++) {
        if (parts[i].empty()) continue;
        char k = parts[i][0];
        if (i == 1 && parts.size() > 2) {
            type = k == 'S' ? 1 : k == 'P' ? 2 : k == 'U' ? 3 : k == 'L' ? 4 : type;
        } else if (k == 'R' || k == 'W' || k == 'A' || k == 'M') mode = k;
        else type = k == 'S' ? 1 : k == 'P' ? 2 : k == 'U' ? 3 : type;
    }
    if (mode == 'W' || mode == 'A') {
        if (type < 0) type = 1;     // SEQ unless asked
        bool exists = false;
        CbmImage::Entry old;
        for (auto& e : disk.directory()) if ((e.type & 7) && e.name == name) { exists = true; old = e; break; }
        if (mode == 'W' && exists && !replace) { setStatus(63, "FILE EXISTS"); return; }
        if (mode == 'A' && !exists) { setStatus(62, "FILE NOT FOUND"); return; }
        c.open = true; c.writing = true; c.name = name; c.type = uint8_t(type); c.replace = exists;
        if (mode == 'A') disk.readFile(old, c.data);
        busy = true;
        setStatus(0, " OK");
        return;
    }
    for (auto& e : disk.directory()) {
        if (!(e.type & 7) || !match(name.empty() ? "*" : name, e.name)) continue;
        if (type >= 0 && (e.type & 7) != type) continue;
        c.open = true; c.name = e.name;
        disk.readFile(e, c.data);
        c.pos = 0;
        busy = true;
        setStatus(0, " OK");
        return;
    }
    setStatus(62, "FILE NOT FOUND");
}

void CbmDrive::close(int sa) {
    sa &= 15;
    if (sa == 15) {
        for (int i = 0; i < 15; i++) if (ch[i].open) close(i);
        return;
    }
    Channel& c = ch[sa];
    if (c.open && c.writing) {
        if (c.replace) for (auto& e : disk.directory()) if ((e.type & 7) && e.name == c.name) { disk.scratch(e); break; }
        if (!disk.writeFile(c.name, c.type, c.data)) setStatus(72, "DISK FULL");
    } else if (c.open && sa == 0) {
        filesClosed++;
    }
    c = Channel();
    busy = false;
}

void CbmDrive::write(int sa, uint8_t b) {
    Channel& c = ch[sa & 15];
    if (c.open && c.writing) c.data.push_back(b);
}

bool CbmDrive::peek(int sa, uint8_t& b, bool& last) {
    sa &= 15;
    if (sa == 15) {
        if (statusBuf.empty()) setStatus(0, " OK");
        b = statusBuf[statusPos];
        last = statusPos + 1 >= statusBuf.size();
        return true;
    }
    Channel& c = ch[sa];
    if (!c.open || c.writing || c.pos >= c.data.size()) return false;
    b = c.data[c.pos];
    last = c.pos + 1 >= c.data.size();
    return true;
}

void CbmDrive::advance(int sa) {
    sa &= 15;
    if (sa == 15) {
        if (++statusPos >= statusBuf.size()) setStatus(0, " OK");
        return;
    }
    if (ch[sa].open) ch[sa].pos++;
}

void CbmDrive::command(const std::vector<uint8_t>& cmdBytes) {
    std::string cmd(cmdBytes.begin(), cmdBytes.end());
    while (!cmd.empty() && (cmd.back() == '\r' || cmd.back() == ' ')) cmd.pop_back();
    if (cmd.empty()) return;
    char op = cmd[0];
    if (op == 'U') { reset(); return; }
    if (!disk.loaded()) { setStatus(74, "DRIVE NOT READY"); return; }
    size_t colon = cmd.find(':');
    std::string arg = colon == std::string::npos ? std::string() : cmd.substr(colon + 1);
    auto splitEq = [&](std::string& a, std::string& b) {
        size_t eq = arg.find('=');
        if (eq == std::string::npos) return false;
        a = arg.substr(0, eq); b = stripDrive(arg.substr(eq + 1));
        return true;
    };
    switch (op) {
        case 'I': case 'V': setStatus(0, " OK"); return;
        case 'S': {
            int n = 0;
            size_t st = 0;
            for (;;) {
                size_t comma = arg.find(',', st);
                std::string p = stripDrive(arg.substr(st, comma == std::string::npos ? std::string::npos : comma - st));
                for (auto& e : disk.directory()) if ((e.type & 7) && match(p, e.name)) { disk.scratch(e); n++; }
                if (comma == std::string::npos) break;
                st = comma + 1;
            }
            setStatus(1, " FILES SCRATCHED", n, 0);
            return;
        }
        case 'R': {
            std::string to, from;
            if (!splitEq(to, from)) break;
            for (auto& e : disk.directory()) if ((e.type & 7) && e.name == to) { setStatus(63, "FILE EXISTS"); return; }
            for (auto& e : disk.directory()) if ((e.type & 7) && e.name == from) { disk.rename(e, to); setStatus(0, " OK"); return; }
            setStatus(62, "FILE NOT FOUND");
            return;
        }
        case 'C': {
            std::string to, from;
            if (!splitEq(to, from)) break;
            for (auto& e : disk.directory()) if ((e.type & 7) && e.name == to) { setStatus(63, "FILE EXISTS"); return; }
            for (auto& e : disk.directory()) if ((e.type & 7) && e.name == from) {
                std::vector<uint8_t> d;
                disk.readFile(e, d);
                if (!disk.writeFile(to, e.type & 7, d)) setStatus(72, "DISK FULL"); else setStatus(0, " OK");
                return;
            }
            setStatus(62, "FILE NOT FOUND");
            return;
        }
        case 'N': {
            size_t comma = arg.find(',');
            std::string name = arg.substr(0, comma), id = comma == std::string::npos ? disk.diskId() : arg.substr(comma + 1);
            disk.format(name, id);
            setStatus(0, " OK");
            return;
        }
        default: break;
    }
    setStatus(31, "SYNTAX ERROR");
}
