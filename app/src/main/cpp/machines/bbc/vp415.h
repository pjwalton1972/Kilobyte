// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Philips VP415 LaserVision player of the BBC Domesday system (the BBC
// Master AIV), as its SCSI side sees it: the data on the disc (a read-only SCSI
// unit, 256-byte sectors, read by Acorn's VFS) and its F-codes, the player's
// control language, sent and read back through two group 6 SCSI commands
// (&CA write F-code, &C8 read F-code).
//
// The disc is a BeebSCSI LUN image (scsiN.dat), with its .dsc (the mode sense
// descriptor) and .ucd (the 5-character user code that says which disc side it
// is) beside it if there are any. The player's replies are those of the BBC
// Master AIV User Guide, section 6.10: A0 search done (FxxxxxR/Q), A1 search
// done and playing (FxxxxxN), A2 stop register reached (FxxxxxS), A3 passed
// (FxxxxxI), S spun up (,1), O tray open, F/C/D/P/U/= replies to ?F ?C ?D ?P
// ?U ?=, X when there's no answer. Pictures go at 25 a second (PAL CAV).
#pragma once
#include "../pc486/ide.h"
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>

struct Vp415 {
    DiskImage disc;
    std::string discPath;
    uint8_t dsc[22] = {};
    bool haveDsc = false;
    char userCode[5] = {'0', '0', '0', '0', '0'};
    bool haveUserCode = false;

    // the player
    bool on = true;               // spun up
    bool trayOpen = false;
    int picture = 1;              // where the head is
    double frac = 0;              // part of a picture, while playing
    int playDir = 0;              // 0 still, 1 forward, -1 reverse
    int overlay = 1;              // VP1..VP5
    bool video = true, audio1 = true, audio2 = true;
    int stopAt = 0;               // FxxxxxS: halt there, reply A2
    int passAt = 0;               // FxxxxxI: reply A3 when passed
    // a search under way
    int searchTo = 0;
    double searchDone = 0;        // when it's there (clock seconds)
    const char* searchReply = nullptr;
    bool searchPlay = false;
    double clock = 0;             // seconds, as the emulated machine runs
    std::deque<std::string> replies;
    FILE* log = nullptr;          // what was asked and answered, for finding out what Domesday wants

    bool loaded() const { return disc.present() && !trayOpen; }
    uint32_t sectors() const { return disc.present() ? uint32_t(disc.size / 256) : 0; }

    // A disc side: the LUN image, and its .dsc/.ucd beside it (scsi0.dat, scsi0.dsc, scsi0.ucd).
    bool insert(const std::string& path, std::string& err) {
        disc.close();
        if (!disc.open(path, false)) { err = "Couldn't open " + path; return false; }
        if (disc.size < 256 * 100) { disc.close(); err = "That's too small to be a LaserVision disc image"; return false; }
        discPath = path;
        std::string base = path;
        size_t dot = base.rfind('.');
        if (dot != std::string::npos && base.find('/', dot) == std::string::npos) base.resize(dot);
        haveDsc = readFile(base + ".dsc", dsc, 22);
        if (!haveDsc) makeDsc();
        haveUserCode = readFile(base + ".ucd", reinterpret_cast<uint8_t*>(userCode), 5);
        trayOpen = false; on = true;
        picture = 1; frac = 0; playDir = 0; stopAt = passAt = 0; searchTo = 0; searchReply = nullptr;
        replies.clear();
        note("insert %s (%u sectors)%s%s", path.c_str(), sectors(), haveDsc ? ", .dsc" : "", haveUserCode ? ", .ucd" : "");
        return true;
    }
    void eject() {
        note("eject");
        disc.close(); discPath.clear(); trayOpen = false;
        replies.clear();
    }

    // The emulated machine's time goes by: play, and finish searches.
    void advance(double seconds) {
        clock += seconds;
        if (searchReply && clock >= searchDone) {
            picture = searchTo; frac = 0;
            playDir = searchPlay ? 1 : 0;
            reply(searchReply);
            searchReply = nullptr;
        }
        if (playDir && !searchReply) {
            frac += seconds * 25.0;
            while (frac >= 1) {
                frac -= 1;
                picture += playDir;
                if (picture < 1) { picture = 1; playDir = 0; }
                if (passAt && picture == passAt) { reply("A3"); passAt = 0; }
                if (stopAt && picture == stopAt) { playDir = 0; reply("A2"); stopAt = 0; }
                if (!playDir) break;
            }
        }
    }

    // An F-code from the computer (the block, CR-terminated and null-padded).
    void fcode(const uint8_t* b, int n) {
        std::string s;
        for (int i = 0; i < n && b[i] != 0x0D && b[i]; i++) s += char(b[i] & 0x7F);
        note("F-code '%s'", s.c_str());
        if (trayOpen) { if (!s.empty() && s[0] == '?') reply("O"); return; }
        size_t i = 0;
        while (i < s.size()) i = one(s, i);
    }

    // What the computer reads back: one reply, CR-terminated, or just CR if none.
    void readReply(uint8_t* out, int n) {
        memset(out, 0, size_t(n));
        std::string r;
        if (!replies.empty()) { r = replies.front(); replies.pop_front(); note("reply '%s'", r.c_str()); }
        size_t k = 0;
        for (; k < r.size() && int(k) < n - 1; k++) out[k] = uint8_t(r[k]);
        out[k] = 0x0D;
    }

    void note(const char* fmt, ...) {
        if (!log) return;
        fprintf(log, "%9.3f ", clock);
        va_list a;
        va_start(a, fmt);
        vfprintf(log, fmt, a);
        va_end(a);
        fputc('\n', log);
        fflush(log);
    }

private:
    void reply(const std::string& r) { replies.push_back(r); }

    static bool readFile(const std::string& p, uint8_t* out, size_t n) {
        FILE* f = fopen(p.c_str(), "rb");
        if (!f) return false;
        bool ok = fread(out, 1, n, f) == n;
        fclose(f);
        return ok;
    }

    // As BeebSCSI makes one when there's no .dsc: an ACB-4000 style descriptor for the size.
    void makeDsc() {
        memset(dsc, 0, sizeof dsc);
        uint32_t tracks = sectors() / 33, heads = 16;
        while (heads > 1 && tracks % heads) heads--;
        uint32_t cyls = tracks / heads;
        dsc[3] = 8; dsc[10] = 1;                        // 256-byte blocks
        dsc[12] = 1; dsc[13] = uint8_t(cyls >> 8); dsc[14] = uint8_t(cyls); dsc[15] = uint8_t(heads);
        dsc[17] = 128; dsc[19] = 128; dsc[21] = 1;
    }

    static int digits(const std::string& s, size_t& i, int maxLen) {
        int v = 0, n = 0;
        while (i < s.size() && n < maxLen && s[i] >= '0' && s[i] <= '9') { v = v * 10 + (s[i] - '0'); i++; n++; }
        return n ? v : -1;
    }

    void search(int to, const char* doneReply, bool thenPlay) {
        if (to < 1 || to > 79999) { reply("AN"); return; }
        // about a second and a half from one end of the disc to the other
        double t = 0.15 + 1.5 * double(to > picture ? to - picture : picture - to) / 54000.0;
        searchTo = to; searchDone = clock + t; searchReply = doneReply; searchPlay = thenPlay;
        playDir = 0;
    }

    static std::string five(char c, int v) { char b[8]; snprintf(b, sizeof b, "%c%05d", c, v < 0 ? 0 : v % 100000); return b; }

    // One command at s[i]; where the next one starts.
    size_t one(const std::string& s, size_t i) {
        char c = s[i++];
        switch (c) {
        case 'F': {                                           // picture number, then what to do there
            int n = digits(s, i, 5);
            char m = i < s.size() ? s[i++] : 'R';
            if (n < 0) { reply("AN"); break; }
            switch (m) {
            case 'R': case 'Q': search(n, "A0", false); break;
            case 'N': search(n, "A1", true); break;
            case 'S': stopAt = n; break;                      // halt when play gets there: A2
            case 'I': passAt = n; break;                      // say when play passes it: A3
            default: search(n, "A0", false); break;
            }
            break;
        }
        case 'Q': {                                           // chapter: no chapters on Domesday's CAV discs
            digits(s, i, 2);
            if (i < s.size()) i++;
            reply("AN");
            break;
        }
        case 'T': {                                           // time code: CLV only
            digits(s, i, 4);
            if (i < s.size()) i++;
            reply("AN");
            break;
        }
        case 'N': playDir = 1; break;                         // play
        case 'O': playDir = -1; break;                        // play reverse
        case '*': playDir = 0; searchReply = nullptr; break;  // halt (still)
        case '/': playDir = 0; break;                         // pause
        case 'L': playDir = 0; picture++; break;              // still forward one picture
        case 'M': playDir = 0; if (picture > 1) picture--; break;
        case 'U': case 'W': case 'Z': case 'R': case 'S': playDir = (c == 'Z' ? -1 : 1);
            if (c == 'S' || c == 'R') digits(s, i, 3);
            break;
        case 'X': stopAt = passAt = 0; break;                 // clear
        case ',': {                                           // ,0 standby, ,1 on
            char v = i < s.size() ? s[i++] : '1';
            if (v == '1') { on = true; reply("S"); } else on = false;
            break;
        }
        case '\'': trayOpen = true; playDir = 0; reply("O"); break;
        case ':': overlay = 1; video = audio1 = audio2 = true; stopAt = passAt = 0; break;
        case 'A': if (i < s.size()) audio1 = s[i++] == '1'; break;
        case 'B': if (i < s.size()) audio2 = s[i++] == '1'; break;
        case 'E': if (i < s.size()) video = s[i++] == '1'; break;
        case 'V':                                              // VP1..VP5 overlay mode, VPX asks
            if (i < s.size() && s[i] == 'P') {
                i++;
                char v = i < s.size() ? s[i++] : 'X';
                if (v >= '1' && v <= '5') overlay = v - '0';
                else reply(std::string("VP") + char('0' + overlay));
            }
            break;
        case '?': {
            char q = i < s.size() ? s[i++] : 0;
            switch (q) {
            case 'F': reply(five('F', picture)); break;
            case 'C': reply("X"); break;                      // no chapters
            case 'D': reply("X"); break;
            case 'P': reply(five('P', 0)); break;
            case 'U': reply(haveUserCode ? std::string("U") + std::string(userCode, 5) : std::string("X")); break;
            case '=': reply("=00000"); break;
            default: break;
            }
            break;
        }
        // switches with a digit after them that change nothing we show
        case '$': case ')': case 'C': case 'D': case 'H': case 'I': case 'J': case '[': case ']': case '\\': case '_': case '!': case '#':
            if (i < s.size()) i++;
            break;
        case '+': case '-': digits(s, i, 2); break;           // jump forwards/backwards
        default: break;
        }
        return i;
    }
};
