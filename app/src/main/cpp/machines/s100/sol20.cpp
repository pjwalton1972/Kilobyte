// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "sol20.h"
#include "../../core/zip.h"
#include <algorithm>
#include <cstring>

Sol20::Sol20(const uint8_t* roms, size_t len) : cpu(this) {
    memcpy(rom, roms, std::min(len, sizeof rom));
    reset();
}

void Sol20::reset() {
    cpu.reset();
    shadow = true;
    fa = 1; fc = 0; fe = 0;
    termOn = false; tRow = tCol = tEsc = 0;
    keyQueue.clear(); keyGap = 0;
    tapeDav = false; tapeWait = 0;
    serDav = false;
}

// ------------------------------------------------------------------ the bus

uint8_t Sol20::read(uint16_t a) {
    const uint8_t* monitor = rom + (model == DPMON ? 0x800 : 0);
    if (a >= 0xC000 && a < 0xC800) { shadow = false; return monitor[a - 0xC000]; }
    if (shadow && a < 0x800) return monitor[a];
    if (ns.mapped(a)) return ns.read(a);
    return ram[a];
}

void Sol20::write(uint16_t a, uint8_t v) {
    if (a >= 0xC000 && a < 0xC800) return;
    if (ns.mapped(a)) return;
    ram[a] = v;
}

uint8_t Sol20::in(uint8_t port) {
    switch (port) {
        case 0xF8: return uint8_t(0x80 | (serDav ? 0x40 : 0));          // the serial port: transmitter empty, data available
        case 0xF9: serDav = false; return serByte;
        case 0xFA: return uint8_t(0x22 | 0x80 | (tapeDav ? 0x40 : 0) | (fa & 1));   // (bit 2 low: the printer is ready)
        case 0xFB: tapeDav = false; return tapeByte;
        case 0xFC: fa |= 1; keyGap = CLOCK / 60; return fc;
        case 0xFD: return 0;
        case 0xFF: return 0xFF;                                         // the sense switches, all off
        case 0xF0: return helios.in(port);                              // the Helios II's status
        // a North Star Horizon's first serial port (an 8251), for CP/M discs set up for the
        // Horizon: the keyboard in, the screen out (bit 0 may send, bit 1 received, bit 7 DSR)
        case 0x02: if (!(fa & 1)) { fa |= 1; keyGap = CLOCK / 60; return fc; } return 0;
        case 0x03: return uint8_t(0x85 | (fa & 1 ? 0 : 0x02));
        case 0x05: return 0x85;                                         // (its second port: nothing comes)
    }
    return 0xFF;
}

bool Sol20::driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    if (ext == "svh" || ext == "raw" || Helios::isImage(data, len)) {
        if (!helios.load(d, data, len, err)) return false;
        ns.eject(d);
        return true;
    }
    if (!ns.load(d, data, len, err)) return false;
    helios.eject(d);
    return true;
}

// The Horizon-style port's output: a terminal (the ADM-3A's codes) drawn straight into
// the screen memory, scrolling with the scroll register as SOLOS does
void Sol20::termPut(uint8_t c) {
    auto at = [&](int r, int col) -> uint8_t& { return ram[0xCC00 + (((fe << 6) + r * COLS + col) & 0x3FF)]; };
    if (!termOn) {
        // take over from SOLOS: its cursor is the character with bit 7 set
        termOn = true; tRow = ROWS - 1; tCol = 0;
        for (int r = 0; r < ROWS; r++)
            for (int col = 0; col < COLS; col++)
                if (at(r, col) & 0x80) { tRow = r; tCol = col; at(r, col) &= 0x7F; }
    }
    auto lineFeed = [&] {
        if (tRow < ROWS - 1) { tRow++; return; }
        fe = uint8_t((fe + 1) & 15);
        for (int col = 0; col < COLS; col++) at(ROWS - 1, col) = ' ';
    };
    at(tRow, std::min(tCol, COLS - 1)) &= 0x7F;
    c &= 0x7F;
    if (tEsc == 1) tEsc = c == '=' ? 2 : 0;
    else if (tEsc == 2) { tRow = std::clamp(c - 32, 0, ROWS - 1); tEsc = 3; }
    else if (tEsc == 3) { tCol = std::clamp(c - 32, 0, COLS - 1); tEsc = 0; }
    else switch (c) {
        case 0x0D: tCol = 0; break;
        case 0x0A: lineFeed(); break;
        case 0x08: if (tCol > 0) tCol = std::min(tCol, COLS) - 1; break;
        case 0x0B: if (tRow > 0) tRow--; break;
        case 0x0C: if (tCol < COLS - 1) tCol++; break;
        case 0x1E: tRow = 0; tCol = 0; break;
        case 0x1A:
            for (int r = 0; r < ROWS; r++) for (int col = 0; col < COLS; col++) at(r, col) = ' ';
            tRow = 0; tCol = 0;
            break;
        case 0x1B: tEsc = 1; break;
        default:
            if (c < 0x20 || c == 0x7F) break;
            if (tCol >= COLS) { tCol = 0; lineFeed(); }              // (wrapping only when there's more)
            at(tRow, tCol++) = c;
    }
    at(tRow, std::min(tCol, COLS - 1)) |= 0x80;                      // the cursor
}

void Sol20::out(uint8_t port, uint8_t v) {
    switch (port) {
        case 0xF9: serial.send(v); break;
        case 0xFB: if ((fa & 0xC0) && saved.size() < (1u << 22)) saved.push_back(v); break;   // recording
        case 0xFA: fa = uint8_t((fa & 1) | (v & 0xF0)); break;           // bits 7, 6: the cassette motors
        case 0xFE: fe = v; break;
        case 0xF1: case 0xF3: case 0xF4: case 0xF5: case 0xF6: case 0xF7:   // the Helios II (its DMA reaches all memory but the ROM)
            helios.out(port, v, [this](uint16_t a) { return read(a); }, [this](uint16_t a, uint8_t b) { write(a, b); });
            break;
        case 0x02: termPut(v); break;
        case 0xFD: printer.put(v); break;                                 // the parallel port, with the printer on it
    }
}

// ------------------------------------------------------------------ keys

void Sol20::setKey(int key, bool down) {
    if (key == KEY_SHIFT) { shift = down; return; }
    if (key == KEY_CTRL) { ctrl = down; return; }
    if (!down) return;
    if (key == KEY_UPPER) { upper = !upper; return; }
    typeKey(key);
}

void Sol20::typeKey(int key) {
    int c;
    switch (key) {
        // the Sol keyboard's own codes
        case KEY_MODE: c = 0x80; break;
        case KEY_CLEAR: c = 0x8B; break;
        case KEY_HOME: c = 0x8E; break;
        case KEY_LEFT: c = 0x81; break;
        case KEY_RIGHT: c = 0x93; break;
        case KEY_UP: c = 0x97; break;
        case KEY_DOWN: c = 0x9A; break;
        default:
            if (key < 0 || key > 0x7F) return;
            c = key;
            if (c >= 'a' && c <= 'z') c -= 32;
            if (c >= 'A' && c <= 'Z') {
                if (ctrl) c &= 0x1F;
                else if (!upper && !shift) c += 32;
            } else if (ctrl && (c == '[' || c == '\\' || c == ']' || c == '@' || c == '^' || c == '_')) c &= 0x1F;
            else if (shift) {
                // (the Sol's keyboard: an ASCII terminal's shifted symbols, as on its keys)
                static const char FROM[] = "1234567890:-^;@[]\\,./";
                static const char TO[]   = "!\"#$%&'()_*=~+`{}|<>?";
                const char* p = strchr(FROM, c);
                if (p && c) c = uint8_t(TO[p - FROM]);
            }
    }
    if (keyQueue.size() < 4096) keyQueue.push_back(uint8_t(c));
}

// ------------------------------------------------------------------ tapes

// The Sol's header checksum, as SOLOS works it out
static uint8_t solSum(uint8_t sum, uint8_t d) {
    d = uint8_t(d - sum);
    sum = d;
    d ^= sum;
    d ^= 0xFF;
    return uint8_t(d - sum);
}

// Solace's virtual tape: "SVT" then lines: C n (carrier, tenths of a second), H name type length load exec
// (a header), D hex bytes (the data, with its checksum after every 256 bytes but the last block's).
int Sol20::parseEnt(const uint8_t* data, size_t len, std::vector<uint8_t>& bytes, int& exec) {
    auto hexDigit = [](uint8_t c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    std::string t(reinterpret_cast<const char*>(data), len);
    for (auto& ch : t) ch = char(toupper(uint8_t(ch)));
    size_t p = t.find("EN");
    if (p == std::string::npos) return -1;
    p += 2;
    while (p < t.size() && t[p] >= 'A' && t[p] <= 'Z' && hexDigit(uint8_t(t[p])) < 0) p++;   // (EN or ENTER)
    auto skipSpace = [&]() { while (p < t.size() && (t[p] == ' ' || t[p] == '\t' || t[p] == '\r' || t[p] == '\n')) p++; };
    auto readHex = [&](int& v) { int n = 0; v = 0; while (p < t.size() && hexDigit(uint8_t(t[p])) >= 0) { v = v * 16 + hexDigit(uint8_t(t[p++])); n++; } return n; };
    skipSpace();
    int start = 0;
    if (!readHex(start)) return -1;
    int addr = start;
    bytes.clear();
    while (p < t.size()) {
        skipSpace();
        if (p >= t.size() || t[p] == '/') break;
        int v, n = readHex(v);
        if (!n) { p++; continue; }
        if (p < t.size() && t[p] == ':') { addr = v; p++; continue; }
        size_t off = size_t(addr++ - start);
        if (off > 0xFFFF) break;
        if (bytes.size() <= off) bytes.resize(off + 1, 0);
        bytes[off] = uint8_t(v);
    }
    if (bytes.empty()) return -1;
    exec = start;
    size_t x = t.find("EX", p);
    if (x != std::string::npos) {
        p = x + 2;
        while (p < t.size() && t[p] >= 'A' && t[p] <= 'Z' && hexDigit(uint8_t(t[p])) < 0) p++;
        skipSpace();
        int v;
        if (readHex(v)) exec = v;
    }
    return start;
}

bool Sol20::loadSvt(const uint8_t* d, size_t len, std::string& err, const std::vector<std::pair<std::string, std::vector<uint8_t>>>* files) {
    if (len < 3 || d[0] != 'S' || d[1] != 'V' || d[2] != 'T') { err = "Not a Solace virtual tape (.SVT)"; return false; }
    std::vector<uint8_t> out;
    std::vector<uint32_t> gaps;
    const uint32_t BYTE_T = uint32_t(CLOCK / 1200 * 11);
    uint32_t pendingGap = 0;
    auto put = [&](uint8_t b) { out.push_back(b); gaps.push_back(BYTE_T + pendingGap); pendingGap = 0; };
    std::string text(reinterpret_cast<const char*>(d), len);
    size_t i = 0;
    auto nextLine = [&]() { size_t e = text.find_first_of("\r\n", i); std::string l = text.substr(i, e == std::string::npos ? std::string::npos : e - i); i = e == std::string::npos ? len : e + 1; return l; };
    nextLine();
    uint8_t sum = 0;
    int length = 0, cc = 0;
    bool inData = false;
    std::string missing;
    auto hexv = [](char ch) { return ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1; };
    auto finish = [&]() { if (cc) { put(sum); cc = 0; } };
    while (i < len) {
        std::string l = nextLine();
        if (l.empty()) continue;
        if (l[0] == 'C') {
            finish();
            pendingGap += uint32_t(atoi(l.c_str() + 1)) * uint32_t(CLOCK / 10);
        } else if (l[0] == 'H') {
            finish();
            size_t p = 1;
            while (p < l.size() && l[p] == ' ') p++;
            uint8_t hdr[16] = {};
            for (int k = 0; k < 5; k++) hdr[k] = ' ';
            for (int k = 0; k < 5 && p < l.size() && l[p] != ' '; k++) hdr[k] = uint8_t(l[p++]);
            hdr[5] = 0;
            int vals[4] = {0, 0, 0, 0};
            for (int v = 0; v < 4; v++) {
                while (p < l.size() && hexv(l[p]) < 0) p++;
                int x = 0;
                while (p < l.size() && hexv(l[p]) >= 0) x = x * 16 + hexv(l[p++]);
                vals[v] = x;
            }
            hdr[6] = uint8_t(vals[0]);
            length = vals[1];
            hdr[7] = uint8_t(length); hdr[8] = uint8_t(length >> 8);
            hdr[9] = uint8_t(vals[2]); hdr[10] = uint8_t(vals[2] >> 8);
            hdr[11] = uint8_t(vals[3]); hdr[12] = uint8_t(vals[3] >> 8);
            uint8_t hs = 0;
            for (uint8_t b : hdr) hs = solSum(hs, b);
            for (int k = 0; k < 100; k++) put(0);
            put(1);
            for (uint8_t b : hdr) put(b);
            put(hs);
            sum = 0; cc = 0;
            inData = length > 0;
        } else if (l[0] == 'F') {
            // a file to put on the tape: an ENT file beside it (in the ZIP), as a program with its header
            finish();
            size_t p = 1;
            while (p < l.size() && l[p] == ' ') p++;
            std::string want = l.substr(p);
            while (!want.empty() && (want.back() == ' ' || want.back() == '\t')) want.pop_back();
            auto low = [](std::string s) { for (auto& ch : s) ch = char(tolower(uint8_t(ch))); size_t k = s.find_last_of('/'); return k == std::string::npos ? s : s.substr(k + 1); };
            const std::vector<uint8_t>* ent = nullptr;
            if (files) for (auto& f : *files) if (low(f.first) == low(want)) ent = &f.second;
            if (!ent) { missing = want; continue; }
            std::vector<uint8_t> bytes;
            int exec = 0, load = parseEnt(ent->data(), ent->size(), bytes, exec);
            if (load < 0) { missing = want; continue; }
            std::string stem = want.substr(0, want.find('.'));
            uint8_t hdr[16] = {' ', ' ', ' ', ' ', ' ', 0};
            for (size_t k = 0; k < 5 && k < stem.size(); k++) hdr[k] = uint8_t(toupper(uint8_t(stem[k])));
            length = int(bytes.size());
            hdr[7] = uint8_t(length); hdr[8] = uint8_t(length >> 8);
            hdr[9] = uint8_t(load); hdr[10] = uint8_t(load >> 8);
            hdr[11] = uint8_t(exec); hdr[12] = uint8_t(exec >> 8);
            uint8_t hs = 0;
            for (uint8_t b : hdr) hs = solSum(hs, b);
            pendingGap += uint32_t(CLOCK / 2);
            for (int k = 0; k < 100; k++) put(0);
            put(1);
            for (uint8_t b : hdr) put(b);
            put(hs);
            uint8_t s = 0;
            for (size_t k = 0; k < bytes.size(); k++) {
                put(bytes[k]);
                s = solSum(s, bytes[k]);
                if (k % 256 == 255 || k + 1 == bytes.size()) { put(s); s = 0; }
            }
            inData = false;
        } else if (l[0] == 'D' && inData) {
            for (size_t p = 1; p + 1 < l.size() && inData; ) {
                if (hexv(l[p]) < 0 || hexv(l[p + 1]) < 0) { p++; continue; }
                uint8_t b = uint8_t(hexv(l[p]) * 16 + hexv(l[p + 1]));
                p += 2;
                put(b);
                cc++;
                if (cc < 257) { length--; sum = solSum(sum, b); }
                else { cc = 0; sum = 0; }               // (the tape's own checksum byte)
                if (!length) inData = false;
            }
        }
    }
    finish();
    if (out.empty()) {
        err = missing.empty() ? "The tape has nothing on it"
                              : "This tape lists its programs as files (" + missing + "): open the ZIP that has them with it";
        return false;
    }
    tape = std::move(out);
    tapeGaps = std::move(gaps);
    tapePos = 0; tapeWait = 0;
    return true;
}

static int hexDigit(uint8_t c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool Sol20::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    char cmd[32];
    if (ext == "svh" || Helios::isImage(data, len)) {
        if (!driveLoad(0, data, len, ext, err)) return false;
        if (autoStart) {
            // boot PTDOS as the Helios's bootstrap does: track 0's first block to 0000h, started at 0004h
            auto b = helios.bootBlock();
            if (b.size() < 8) { err = "This Helios disc has no boot block (it isn't a PTDOS system disc)"; return true; }
            for (size_t i = 0; i < b.size() && i < 0x8000; i++) ram[i] = b[i];
            if (model == DPMON) { cpu.reset(); cpu.PC = 0x0004; shadow = false; }
            else for (const char* p = "EX 4\r"; *p; p++) keyQueue.push_back(uint8_t(*p));
        }
        return true;
    }
    if (ext == "nsi" || NorthStar::isImage(len)) {
        if (!driveLoad(0, data, len, ext, err)) return false;
        if (autoStart) {
            // boot it from the controller's PROM
            if (model == DPMON) { cpu.reset(); cpu.PC = NorthStar::BASE; shadow = false; }
            else for (const char* p = "EX E800\r"; *p; p++) keyQueue.push_back(uint8_t(*p));
        }
        return true;
    }
    if (ext == "svt" || ext == "svz" || ext == "zip") {
        bool ok;
        if (ext == "svt") ok = loadSvt(data, len, err);
        else {
            // a ZIP of a tape and the ENT files its F lines name
            std::vector<zip::Entry> all;
            if (!zip::read(data, len, all)) { err = "Can't read this archive"; return false; }
            std::vector<std::pair<std::string, std::vector<uint8_t>>> files;
            const zip::Entry* svt = nullptr;
            for (auto& e : all) {
                files.push_back({e.name, e.data});
                std::string n = e.name;
                for (auto& ch : n) ch = char(tolower(uint8_t(ch)));
                if (!svt && n.size() > 4 && n.compare(n.size() - 4, 4, ".svt") == 0) svt = &e;
            }
            if (!svt) { err = "No tape (.SVT) in this archive"; return false; }
            ok = loadSvt(svt->data.data(), svt->data.size(), err, &files);
        }
        if (!ok) return false;
        if (autoStart) {
            // XE: load the next program from the tape and run it
            tapeOn = true;
            for (const char* p = "XE\r"; *p; p++) keyQueue.push_back(uint8_t(*p));
        }
        return true;
    }
    if (ext == "hex") {
        int start = -1, lowest = 0x10000;
        bool any = false;
        size_t i = 0;
        while (i < len) {
            while (i < len && data[i] != ':') i++;
            if (i >= len) break;
            i++;
            auto byteAt = [&](size_t p) { return p + 1 < len && hexDigit(data[p]) >= 0 && hexDigit(data[p + 1]) >= 0 ? hexDigit(data[p]) * 16 + hexDigit(data[p + 1]) : -1; };
            int n = byteAt(i), ah = byteAt(i + 2), al = byteAt(i + 4), type = byteAt(i + 6);
            if (n < 0 || ah < 0 || al < 0 || type < 0) { err = "Not an Intel HEX file"; return false; }
            uint16_t a = uint16_t(ah << 8 | al);
            if (type == 0) {
                for (int k = 0; k < n; k++) { int b = byteAt(i + 8 + size_t(k) * 2); if (b < 0) { err = "A broken line in the HEX file"; return false; } write(uint16_t(a + k), uint8_t(b)); }
                lowest = std::min(lowest, int(a)); any = true;
            } else if (type == 1) { if (a) start = a; break; }
            i += 8 + size_t(n) * 2;
        }
        if (!any) { err = "The HEX file holds nothing to load"; return false; }
        if (autoStart) { snprintf(cmd, sizeof cmd, "EX %X\r", unsigned(start >= 0 ? start : lowest)); for (const char* p = cmd; *p; p++) keyQueue.push_back(uint8_t(*p)); }
        return true;
    }
    if (ext == "ent") {
        std::vector<uint8_t> bytes;
        int exec = 0, start = parseEnt(data, len, bytes, exec);
        if (start < 0) { err = "Not an ENT file"; return false; }
        for (size_t k = 0; k < bytes.size(); k++) write(uint16_t(start + int(k)), bytes[k]);
        if (autoStart) { snprintf(cmd, sizeof cmd, "EX %X\r", unsigned(exec)); for (const char* q = cmd; *q; q++) keyQueue.push_back(uint8_t(*q)); }
        return true;
    }
    err = "The Sol-20 takes tapes (.SVT, or a ZIP of one with its files) and programs (.HEX, .ENT)";
    return false;
}

void Sol20::setOption(int id, int value) {
    if (id == OPT_FAST_LOAD) fastLoad = value != 0;
    if (id == OPT_MODEL) { int m = value == DPMON ? DPMON : SOLOS; if (m != model) { model = m; memset(ram, 0, sizeof ram); reset(); } }
}

int Sol20::getOption(int id) const {
    if (id == OPT_MODEL) return model;
    if (id == OPT_FAST_LOAD) return fastLoad;
    if (id == OPT_TAPE_MODIFIED) return !saved.empty();
    return 0;
}

// What was saved, as Solace's text: each file's header (H) and its bytes (D, the tape's checksums kept)
std::vector<uint8_t> Sol20::tapeImage() {
    std::string s = "SVT1: Saved by Kilobyte\r\n";
    size_t i = 0;
    char line[96];
    while (i < saved.size()) {
        while (i < saved.size() && saved[i] == 0) i++;             // the leader
        if (i >= saved.size() || saved[i] != 1 || i + 18 > saved.size()) break;
        const uint8_t* h = &saved[i + 1];
        std::string name;
        for (int k = 0; k < 5 && h[k] && h[k] != ' '; k++) name += char(h[k]);
        int length = h[7] | h[8] << 8;
        snprintf(line, sizeof line, "C 50\r\nH %-5s %02X %04X %04X %04X\r\n", name.c_str(), h[6], length, h[9] | h[10] << 8, h[11] | h[12] << 8);
        s += line;
        i += 18;
        // the data: a checksum after each 256 bytes and after the last
        size_t n = size_t(length) + (size_t(length) + 255) / 256;
        size_t end = std::min(saved.size(), i + n);
        for (size_t k = i; k < end; k += 16) {
            s += "D";
            for (size_t j = k; j < std::min(end, k + 16); j++) { snprintf(line, sizeof line, " %02X", saved[j]); s += line; }
            s += "\r\n";
        }
        i = end;
    }
    return std::vector<uint8_t>(s.begin(), s.end());
}

// ------------------------------------------------------------------ running

int Sol20::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    frames++;
    const int budget = CLOCK / FPS;
    const int perSample = CLOCK / SAMPLE_RATE;
    samples.clear();
    cpu.t = 0;
    while (cpu.t < budget) {
        int c = cpu.step();
        // a typed key, once the last has been read
        if (keyGap > 0) keyGap -= c;
        if ((fa & 1) && keyGap <= 0 && !keyQueue.empty()) { fc = keyQueue.front(); keyQueue.pop_front(); fa &= ~1; }
        // the tape, while a motor runs
        if (tapeOn && (fa & 0xC0) && tapePos < tape.size()) {
            tapeWait += c;
            // (fast loading: the next byte as soon as SOLOS has taken the last)
            if (fastLoad ? (!tapeDav && tapeWait >= 200) : tapeWait >= int(tapeGaps[tapePos])) { tapeWait = 0; tapeByte = tape[tapePos++]; tapeDav = true; }
        }
        if (!serDav && serial.pending()) { serByte = serial.take(); serDav = true; }
        sampleAcc += c;
        while (sampleAcc >= perSample) { sampleAcc -= perSample; samples.push_back(cpu.inte ? 3000 : -3000); }
    }
    render(pixels);
    int n = std::min(maxSamples, int(samples.size()));
    // (the line idles at one level: take out its constant so silence is silence)
    long mean = 0;
    for (int i = 0; i < n; i++) mean += samples[size_t(i)];
    if (n) mean /= n;
    bool still = true;
    for (int i = 1; i < n; i++) if (samples[size_t(i)] != samples[0]) { still = false; break; }
    if (audio) for (int i = 0; i < n; i++) audio[i] = still ? 0 : int16_t(samples[size_t(i)] - mean);
    return n;
}

// ------------------------------------------------------------------ drawing

void Sol20::render(uint32_t* pixels) {
    const uint32_t ink = 0xFFE8F0E8u, bg = 0xFF060807u;
    std::fill(fb, fb + W * H, bg);
    const uint8_t* chr = rom + 0x1000;                // the 6574
    const bool cursorOn = (frames & 0x08) != 0;
    uint16_t ma = uint16_t(fe << 6);
    for (int y = 0; y < ROWS; y++) {
        for (int ra = 0; ra < CH; ra++) {
            for (int x = 0; x < COLS; x++) {
                uint8_t c = ram[0xCC00 + ((ma + y * COLS + x) & 0x3FF)];
                uint8_t inv = (c & 0x80) && cursorOn ? 0xFF : 0;
                c &= 0x7F;
                uint8_t g;
                bool desc = c == 0x2C || c == 0x3B || c == 0x67 || c == 0x6A || c == 0x70 || c == 0x71 || c == 0x79;
                if (ra == 0) g = inv;
                else if (desc) g = ra < 4 ? inv : uint8_t(chr[(c << 4) | (ra - 4)] ^ inv);
                else g = ra < 10 ? uint8_t(chr[(c << 4) | (ra - 1)] ^ inv) : inv;
                for (int b = 0; b < 9; b++) {
                    bool on = b < 8 ? (g >> (7 - b)) & 1 : inv & 1;
                    if (!on) continue;
                    int px = 16 + x * CW + b, py = 16 + (y * CH + ra) * 2;
                    fb[py * W + px] = ink;
                    fb[(py + 1) * W + px] = 0xFFA8B4A8u;   // (the scan line's softer second half)
                }
            }
        }
    }
    memcpy(pixels, fb, sizeof fb);
}

std::string Sol20::screenText() const {
    std::string s;
    uint16_t ma = uint16_t(fe << 6);
    for (int y = 0; y < ROWS; y++) {
        std::string line;
        for (int x = 0; x < COLS; x++) {
            uint8_t c = ram[0xCC00 + ((ma + y * COLS + x) & 0x3FF)] & 0x7F;
            line += c >= 0x20 && c < 0x7F ? char(c) : ' ';
        }
        while (!line.empty() && line.back() == ' ') line.pop_back();
        s += line + "\n";
    }
    return s;
}

// ------------------------------------------------------------------ saving

void Sol20::io(StateIO& s) {
    s.v(model);
    s.v(cpu.A); s.v(cpu.F); s.v(cpu.B); s.v(cpu.C); s.v(cpu.D); s.v(cpu.E); s.v(cpu.H); s.v(cpu.L);
    s.v(cpu.SP); s.v(cpu.PC); s.v(cpu.inte); s.v(cpu.halted); s.v(cpu.eiDelay);
    s.sparse(ram, sizeof ram);
    s.v(shadow); s.v(fa); s.v(fc); s.v(fe); s.v(upper);
    s.deque(keyQueue); s.v(keyGap);
    s.bytes(tape, 1 << 22);
    std::vector<uint8_t> g(tapeGaps.size() * 4);
    if (s.saving) memcpy(g.data(), tapeGaps.data(), g.size());
    s.bytes(g, 1 << 24);
    if (!s.saving) { tapeGaps.resize(g.size() / 4); memcpy(tapeGaps.data(), g.data(), tapeGaps.size() * 4); }
    uint64_t pos = tapePos; s.v(pos); tapePos = size_t(pos);
    s.v(tapeWait); s.v(tapeOn); s.v(tapeDav); s.v(tapeByte); s.v(serDav); s.v(serByte);
    s.bytes(saved, 1 << 22);
    ns.io(s);
    helios.io(s);
    s.v(termOn); s.v(tRow); s.v(tCol); s.v(tEsc);
    tRow = std::clamp(tRow, 0, ROWS - 1); tCol = std::clamp(tCol, 0, COLS);
}

std::vector<uint8_t> Sol20::saveState() {
    std::vector<uint8_t> out = {'S', 'O', 'L', '2', 4};
    StateIO s(out);
    io(s);
    return out;
}

bool Sol20::loadState(const uint8_t* data, size_t len) {
    if (len < 5 || memcmp(data, "SOL2", 4) != 0 || data[4] != 4) return false;
    StateIO s(data + 5, len - 5);
    io(s);
    if (!s.ok || tape.size() != tapeGaps.size()) { tapeEject(); reset(); return false; }
    if (tapePos > tape.size()) tapePos = tape.size();
    return true;
}
