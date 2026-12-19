// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "ttxservice.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace teletext {

namespace {

const uint8_t HAM[16] = {0x15, 0x02, 0x49, 0x5E, 0x64, 0x73, 0x38, 0x2F, 0xD0, 0xC7, 0x8C, 0x9B, 0xA1, 0xB6, 0xFD, 0xEA};
uint8_t parity(uint8_t c) { c &= 0x7F; return uint8_t(c | (__builtin_popcount(c) & 1 ? 0 : 0x80)); }
typedef std::array<uint8_t, 42> Packet;

void mrag(Packet& p, int mag, int row) { p[0] = HAM[(mag & 7) | ((row & 1) << 3)]; p[1] = HAM[(row >> 1) & 15]; }

Packet header(int mag, int page, int subpage) {
    Packet p{};
    mrag(p, mag, 0);
    p[2] = HAM[page & 15]; p[3] = HAM[(page >> 4) & 15];
    int sub = page == 0xFF ? 0x3F7F : subpage;
    p[4] = HAM[sub & 15]; p[5] = HAM[(sub >> 4) & 7]; p[6] = HAM[(sub >> 8) & 15]; p[7] = HAM[(sub >> 12) & 3];
    p[8] = HAM[0]; p[9] = HAM[1];       // C11: magazines in serial (ATS takes only magazine 1 otherwise)
    return p;
}

Packet rowPacket(int mag, int row, const std::string& text) {
    Packet p{};
    mrag(p, mag, row);
    for (int i = 0; i < 40; i++) p[size_t(2 + i)] = parity(i < int(text.size()) ? uint8_t(text[size_t(i)]) : 32);
    return p;
}

// Packet 27/0: where the coloured keys go (any subpage; magazines relative to this one).
Packet fastext(int mag, const std::array<int, 6>& links) {
    Packet p{};
    mrag(p, mag, 27);
    p[2] = HAM[0];
    for (int k = 0; k < 6; k++) {
        int pg = links[size_t(k)] ? links[size_t(k)] : 0x8FF;
        int m = ((pg >> 8) & 7) ^ (mag & 7);
        uint8_t* q = &p[size_t(3 + k * 6)];
        q[0] = HAM[pg & 15]; q[1] = HAM[(pg >> 4) & 15];
        q[2] = HAM[0xF]; q[3] = HAM[0x7 | ((m & 1) << 3)];
        q[4] = HAM[0xF]; q[5] = HAM[0x3 | ((m & 6) << 1)];
    }
    p[39] = HAM[0xF];
    return p;
}

// A line of a .tti: its controls as ESC + (code + 0x40), or the raw codes.
std::string unescape(const std::string& raw, size_t most) {
    std::string r;
    for (size_t i = 0; i < raw.size() && r.size() < most; i++) {
        uint8_t ch = uint8_t(raw[i]);
        if (ch == 0x1B && i + 1 < raw.size()) { r += char((uint8_t(raw[++i]) - 0x40) & 0x1F); continue; }
        r += char(ch & 0x7F);
    }
    return r;
}

}  // namespace

std::vector<TtiPage> parseTti(const std::string& text) {
    std::vector<TtiPage> out;
    TtiPage* cur = nullptr;
    int ct = 0;
    size_t a = 0;
    while (a < text.size()) {
        size_t e = text.find('\n', a);
        std::string line = text.substr(a, e == std::string::npos ? std::string::npos : e - a);
        a = e == std::string::npos ? text.size() : e + 1;
        while (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() < 3 || line[2] != ',') continue;
        std::string cmd = line.substr(0, 2), arg = line.substr(3);
        if (cmd == "PN") {
            unsigned v = unsigned(strtoul(arg.c_str(), nullptr, 16));
            TtiPage p;
            p.num = int(v >> 8) & 0x7FF;
            if (p.num < 0x100) p.num += 0x800;          // (magazine 8 is written 0)
            p.rows.assign(24, std::string());
            if (ct) p.seconds = ct;
            out.push_back(p);
            cur = &out.back();
        } else if (cmd == "CT") {
            ct = atoi(arg.c_str());
            if (ct < 1) ct = 1;
            if (cur) cur->seconds = ct;
        } else if (cmd == "FL" && cur) {
            size_t q = 0;
            for (int k = 0; k < 6; k++) {
                size_t c = arg.find(',', q);
                cur->links[size_t(k)] = int(strtoul(arg.substr(q, c == std::string::npos ? std::string::npos : c - q).c_str(), nullptr, 16));
                if (c == std::string::npos) break;
                q = c + 1;
            }
        } else if (cmd == "OL" && cur) {
            size_t c = arg.find(',');
            if (c == std::string::npos) continue;
            int row = atoi(arg.substr(0, c).c_str());
            if (row < 1 || row > 24) continue;                 // (row 0, the header, is the service's own)
            cur->rows[size_t(row - 1)] = unescape(arg.substr(c + 1), 40);
        }
    }
    if (out.size() > 1) for (size_t i = 0; i < out.size(); i++) { out[i].num = out[0].num; out[i].sub = int(i) + 1; }
    return out;
}

// (the setting on a line of its own: VBIT2's example file has several commented out with ';')
std::string headerTemplate(const std::string& conf) {
    size_t at = 0;
    while (at < conf.size()) {
        size_t e = conf.find_first_of("\r\n", at);
        if (e == std::string::npos) e = conf.size();
        size_t b = conf.find_first_not_of(" \t", at);
        if (b < e && conf.compare(b, 16, "header_template=") == 0) return conf.substr(b + 16, e - b - 16);
        at = e + 1;
    }
    return "";
}

void PageService::set(std::vector<TtiPage> p, const std::string& h, const std::string& n) {
    std::stable_sort(p.begin(), p.end(), [](const TtiPage& a, const TtiPage& b) { return a.num != b.num ? a.num < b.num : a.sub < b.sub; });
    pages = std::move(p);
    headerText = unescape(h, 64);
    name = n;
    seq.clear();
    at = 0;
}

void PageService::fillHeader(Packet& p, int page, const std::tm& t) const {
    static const char* DAY[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char* MON[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char b[8];
    std::string tmpl = headerText;
    if (tmpl.empty()) {
        std::string n = (name + "        ").substr(0, 8);
        tmpl = n + " %%# %%a %d %%b" + char(3) + "%H:%M/%S";
    }
    std::string s;
    for (size_t i = 0; i < tmpl.size(); i++) {
        if (tmpl.compare(i, 3, "%%#") == 0) { snprintf(b, sizeof b, "%03X", page & 0x7FF); s += (page >> 8) == 0 ? std::string("8") + (b + 1) : std::string(b); i += 2; }
        else if (tmpl.compare(i, 3, "%%a") == 0) { s += DAY[t.tm_wday]; i += 2; }
        else if (tmpl.compare(i, 3, "%%b") == 0) { s += MON[t.tm_mon]; i += 2; }
        else if (tmpl[i] == '%' && i + 1 < tmpl.size()) {
            char c = tmpl[++i];
            int v = c == 'd' || c == 'e' ? t.tm_mday : c == 'm' ? t.tm_mon + 1 : c == 'y' ? t.tm_year % 100 :
                    c == 'H' ? t.tm_hour : c == 'M' ? t.tm_min : c == 'S' ? t.tm_sec : -1;
            if (v < 0) { s += '%'; s += c; continue; }
            snprintf(b, sizeof b, c == 'e' ? "%2d" : "%02d", v);
            s += b;
        } else s += tmpl[i];
    }
    s.resize(32, ' ');
    for (int i = 0; i < 32; i++) p[size_t(10 + i)] = parity(uint8_t(s[size_t(i)]));
}

// The packets go out a page at a time, each carousel showing the subpage
// whose turn it is when its header goes, so a long run of pages never
// holds a carousel back.
void PageService::rebuild(std::time_t now) {
    seq.clear();
    // The next page in order (a page number with its subpages counting once).
    size_t i = at;
    if (i >= pages.size()) i = 0;
    size_t j = i + 1;
    while (j < pages.size() && pages[j].num == pages[i].num) j++;
    at = j >= pages.size() ? 0 : j;
    int secs = std::max(1, pages[i].seconds);
    const TtiPage& pg = pages[i + size_t((now / secs) % long(j - i))];
    int mag = (pg.num >> 8) & 7;
    auto pad = [&]() { while (seq.size() % 16) seq.push_back(Slot{}); };
    Slot ff; ff.used = ff.isHeader = true; ff.page = (mag << 8) | 0xFF; ff.p = header(mag, 0xFF, 0);
    seq.push_back(ff); pad();
    Slot h; h.used = h.isHeader = true; h.page = pg.num; h.p = header(mag, pg.num & 0xFF, pg.sub);
    seq.push_back(h); pad();
    if (pg.links[0] || pg.links[1] || pg.links[2] || pg.links[3]) { Slot l; l.used = true; l.p = fastext(mag, pg.links); seq.push_back(l); }
    for (int r = 0; r < 24; r++) {
        if (pg.rows[size_t(r)].empty()) continue;
        Slot s; s.used = true; s.p = rowPacket(mag, r + 1, pg.rows[size_t(r)]);
        seq.push_back(s);
    }
    seq.push_back(ff);
    pad();
}

void PageService::field(uint8_t pk[16][42], bool present[16]) {
    for (int i = 0; i < 16; i++) present[i] = false;
    if (pages.empty()) return;
    std::time_t now = std::time(nullptr);
    if (seq.empty()) rebuild(now);
    std::tm t{};
#ifdef _WIN32
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    for (int i = 0; i < 16; i++) {
        Slot s = seq.front();
        seq.erase(seq.begin());
        if (s.used) {
            if (s.isHeader) fillHeader(s.p, s.page, t);
            memcpy(pk[i], s.p.data(), 42);
            present[i] = true;
        }
        if (seq.empty()) rebuild(now);
    }
}

}  // namespace teletext
