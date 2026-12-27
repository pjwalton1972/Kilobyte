// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "media.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <stdexcept>

namespace media {

using Bytes = std::vector<uint8_t>;

namespace {

// ------------------------------------------------------------------ blank disks

const int SPT[41] = {0, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21,
                     19, 19, 19, 19, 19, 19, 19, 18, 18, 18, 18, 18, 18, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17};
int d64Off(int t, int s) { int o = 0; for (int x = 1; x < t; x++) o += SPT[x]; return (o + s) * 256; }

std::string upper(std::string s) { for (auto& c : s) c = char(toupper(uint8_t(c))); return s; }

Bytes d64(const std::string& name) {
    Bytes d(174848);
    int b = d64Off(18, 0);
    d[size_t(b)] = 18; d[size_t(b) + 1] = 1; d[size_t(b) + 2] = 0x41;
    for (int t = 1; t <= 35; t++) {
        int n = SPT[t], free = n;
        for (int s = 0; s < n; s++) {
            if (t == 18 && s <= 1) { free--; continue; }
            d[size_t(b + 4 * t + 1 + s / 8)] |= uint8_t(1 << (s % 8));
        }
        d[size_t(b + 4 * t)] = uint8_t(free);
    }
    std::string n = upper(name).substr(0, 16);
    for (int i = 0; i < 16; i++) d[size_t(b + 0x90 + i)] = i < int(n.size()) ? uint8_t(n[size_t(i)]) : 0xA0;
    d[size_t(b) + 0xA0] = 0xA0; d[size_t(b) + 0xA1] = 0xA0;
    d[size_t(b) + 0xA2] = '0'; d[size_t(b) + 0xA3] = '1'; d[size_t(b) + 0xA4] = 0xA0;
    d[size_t(b) + 0xA5] = '2'; d[size_t(b) + 0xA6] = 'A';
    for (int i = 0xA7; i <= 0xAA; i++) d[size_t(b + i)] = 0xA0;
    d[size_t(d64Off(18, 1) + 1)] = 0xFF;
    return d;
}

// An extended DSK of 512-byte sectors, every one E5 (an empty CP/M
// directory); spec, if given, starts the first sector (a PCW disc specification).
static Bytes edsk(int tracks, int sides, int perTrack, const std::vector<int>& ids, const std::vector<uint8_t>& spec = {}) {
    const int trackSize = 256 + perTrack * 512;
    Bytes d(size_t(256 + tracks * sides * trackSize));
    const char* head = "EXTENDED CPC DSK File\r\nDisk-Info\r\n";
    for (int i = 0; head[i]; i++) d[size_t(i)] = uint8_t(head[i]);
    const char* by = "Kilobyte      ";
    for (int i = 0; by[i]; i++) d[size_t(0x22 + i)] = uint8_t(by[i]);
    d[0x30] = uint8_t(tracks); d[0x31] = uint8_t(sides);
    for (int i = 0; i < tracks * sides; i++) d[size_t(0x34 + i)] = uint8_t(trackSize >> 8);
    for (int t = 0; t < tracks; t++) for (int h = 0; h < sides; h++) {
        size_t o = size_t(256 + (t * sides + h) * trackSize);
        const char* ti = "Track-Info\r\n";
        for (int i = 0; ti[i]; i++) d[o + size_t(i)] = uint8_t(ti[i]);
        d[o + 0x10] = uint8_t(t); d[o + 0x11] = uint8_t(h);
        d[o + 0x14] = 2; d[o + 0x15] = uint8_t(perTrack); d[o + 0x16] = 0x4E; d[o + 0x17] = 0xE5;
        int first = 0;
        for (size_t k = 0; k < ids.size(); k++) {
            size_t e = o + 0x18 + k * 8;
            d[e] = uint8_t(t); d[e + 1] = uint8_t(h); d[e + 2] = uint8_t(ids[k]); d[e + 3] = 2; d[e + 7] = 2;
            if (ids[k] == 1) first = int(k);
        }
        std::fill(d.begin() + long(o + 256), d.begin() + long(o + size_t(trackSize)), uint8_t(0xE5));
        if (!spec.empty() && t == 0 && h == 0) std::copy(spec.begin(), spec.end(), d.begin() + long(o + 256 + size_t(first) * 512));
    }
    return d;
}

// An ImageDisk file, every sector compressed to E5. Each track: cylinder,
// head, mode (2: 250 kbps FM, single density; 5: 250 kbps MFM, double), its
// sector numbers and size.
struct ImdTrack { int c, h, mode; std::vector<int> ids; int size; };
static Bytes imd(const std::vector<ImdTrack>& tracks) {
    Bytes out;
    const char* head = "IMD 1.18: 01/01/2026 00:00:00\r\nKilobyte blank disc";
    for (int i = 0; head[i]; i++) out.push_back(uint8_t(head[i]));
    out.push_back(0x1A);
    for (const ImdTrack& t : tracks) {
        out.push_back(uint8_t(t.mode)); out.push_back(uint8_t(t.c)); out.push_back(uint8_t(t.h | 0x40));
        out.push_back(uint8_t(t.ids.size()));
        out.push_back(uint8_t(t.size == 128 ? 0 : t.size == 256 ? 1 : t.size == 512 ? 2 : 3));
        for (int id : t.ids) out.push_back(uint8_t(id));
        for (size_t k = 0; k < t.ids.size(); k++) out.push_back(uint8_t(t.h));     // the head map
        for (size_t k = 0; k < t.ids.size(); k++) { out.push_back(2); out.push_back(0xE5); }
    }
    return out;
}
static std::vector<int> range(int a, int b) { std::vector<int> v; for (int i = a; i <= b; i++) v.push_back(i); return v; }
static Bytes imdPlain(int tracks, int sides, int mode, const std::vector<int>& ids, int size) {
    std::vector<ImdTrack> t;
    for (int c = 0; c < tracks; c++) for (int h = 0; h < sides; h++) t.push_back({c, h, mode, ids, size});
    return imd(t);
}

// A CPCEMU .DSK: 40 tracks of nine 512-byte sectors, filled with E5.
Bytes cpcDsk(int firstId) {
    const int tracks = 40, trackSize = 256 + 9 * 512;
    Bytes d(size_t(256 + tracks * trackSize));
    const char* head = "MV - CPCEMU Disk-File\r\nDisk-Info\r\n";
    memcpy(d.data(), head, strlen(head));
    memcpy(&d[0x22], "KilobyteDuo", 11);
    d[0x30] = tracks; d[0x31] = 1;
    d[0x32] = uint8_t(trackSize & 0xFF); d[0x33] = uint8_t(trackSize >> 8);
    static const int order[9] = {0, 5, 1, 6, 2, 7, 3, 8, 4};
    for (int t = 0; t < tracks; t++) {
        size_t o = size_t(256 + t * trackSize);
        memcpy(&d[o], "Track-Info\r\n", 12);
        d[o + 0x10] = uint8_t(t); d[o + 0x11] = 0;
        d[o + 0x14] = 2; d[o + 0x15] = 9; d[o + 0x16] = 0x4E; d[o + 0x17] = 0xE5;
        for (int s = 0; s < 9; s++) {
            size_t e = o + 0x18 + size_t(s) * 8;
            d[e] = uint8_t(t); d[e + 1] = 0; d[e + 2] = uint8_t(firstId + order[s]); d[e + 3] = 2;
        }
        std::fill(d.begin() + long(o) + 256, d.begin() + long(o) + trackSize, 0xE5);
    }
    return d;
}

// Acorn DFS: an empty catalogue.
Bytes dfs(int tracks, const std::string& name) {
    int sectors = tracks * 10;
    Bytes d(size_t(sectors) * 256);
    std::string t = (upper(name) + std::string(12, ' ')).substr(0, 12);
    memcpy(&d[0], t.data(), 8);
    memcpy(&d[256], t.data() + 8, 4);
    d[256 + 6] = uint8_t((sectors >> 8) & 3);
    d[256 + 7] = uint8_t(sectors & 0xFF);
    return d;
}

int adfsSum(const Bytes& b, int o) {
    int total = 255;
    for (int i = 254; i >= 0; i--) { if (total > 255) total = (total + 1) & 255; total += b[size_t(o + i)]; }
    return total & 255;
}

Bytes adfs(int tracks, int sides) {
    int secs = tracks * sides * 16;
    Bytes d(size_t(secs) * 256);
    Bytes m = adfsMap(secs);
    std::copy(m.begin(), m.end(), d.begin());
    return d;
}

Bytes jv3(int tracks, int sectors) {
    Bytes d(size_t(2901 * 3 + 1), 0xFF);
    int n = 0;
    for (int t = 0; t < tracks; t++) for (int s = 1; s <= sectors; s++) {
        d[size_t(n * 3)] = uint8_t(t); d[size_t(n * 3 + 1)] = uint8_t(s); d[size_t(n * 3 + 2)] = 0x80; n++;
    }
    d.resize(d.size() + size_t(tracks * sectors * 256), 0);
    return d;
}

Bytes fat12(int total, int perCluster, int rootEntries, int fatSectors, int perTrack, int heads, int mediaByte, bool msx) {
    Bytes d(size_t(total) * 512);
    const uint8_t boot[] = {0xEB, 0x3C, 0x90, 'K', 'I', 'L', 'O', 'B', 'Y', 'T', 'E'};
    memcpy(d.data(), boot, sizeof boot);
    auto w16 = [&](int o, int v) { d[size_t(o)] = uint8_t(v & 0xFF); d[size_t(o) + 1] = uint8_t(v >> 8); };
    w16(0x0B, 512); d[0x0D] = uint8_t(perCluster); w16(0x0E, 1); d[0x10] = 2;
    w16(0x11, rootEntries); w16(0x13, total); d[0x15] = uint8_t(mediaByte); w16(0x16, fatSectors);
    w16(0x18, perTrack); w16(0x1A, heads);
    d[0x08] = 0x4B; d[0x09] = 0x44; d[0x0A] = 0x55;          // a serial number for TOS
    d[0x1FE] = 0x55; d[0x1FF] = 0xAA;
    d[0x3E] = 0xCD; d[0x3F] = 0x18; d[0x40] = 0xEB; d[0x41] = 0xFE;   // booting it: INT 18h
    if (msx) { d[0] = d[1] = d[2] = 0; d[0x3E] = d[0x3F] = d[0x40] = d[0x41] = 0; }
    for (int f = 0; f < 2; f++) {
        size_t o = size_t(1 + f * fatSectors) * 512;
        d[o] = uint8_t(mediaByte); d[o + 1] = 0xFF; d[o + 2] = 0xFF;
    }
    return d;
}

// Atari 800: an .ATR formatted for DOS 2.0S.
Bytes atr() {
    Bytes d(16 + 720 * 128);
    d[0] = 0x96; d[1] = 0x02;
    int paragraphs = 720 * 128 / 16;
    d[2] = uint8_t(paragraphs & 0xFF); d[3] = uint8_t(paragraphs >> 8);
    d[4] = 0x80; d[5] = 0;
    size_t v = size_t(16 + (360 - 1) * 128);
    d[v] = 2;
    d[v + 1] = uint8_t(707 & 0xFF); d[v + 2] = uint8_t(707 >> 8);
    d[v + 3] = uint8_t(707 & 0xFF); d[v + 4] = uint8_t(707 >> 8);
    for (int s = 0; s < 720; s++) {
        bool free = s >= 4 && (s < 360 || s > 368);
        if (free) d[v + 10 + size_t(s) / 8] |= uint8_t(0x80 >> (s % 8));
    }
    return d;
}

// TI-99: a V9T9 sector dump, single sided single density.
Bytes ti99(const std::string& name) {
    Bytes d(360 * 256);
    std::string n = (upper(name) + std::string(10, ' ')).substr(0, 10);
    memcpy(d.data(), n.data(), 10);
    d[10] = 0x01; d[11] = 0x68; d[12] = 9;
    memcpy(&d[13], "DSK", 3);
    d[16] = ' '; d[17] = 40; d[18] = 1; d[19] = 1;
    d[0x38] = 0x03;
    for (int i = 0x38 + 45; i < 0xEC; i++) d[size_t(i)] = 0xFF;
    return d;
}

enum Id {
    D64 = 1, PLUS3, CPC, DFS40, DFS80, ATOM, MSX720, MSX360, PC144, PC720, PC360, ST720, ST360, ATR, TI99, APPLE2, IIGS,
    MAC800, MAC400, AMIGA, ARC, VICTOR, DRAGON1, DRAGON2, COCO, ADFS1, ADFS2, TRS1, TRS3, SEDORIC, ADFS40,
    PCW180, PCW720, NB800, NB400, NB200,
    LYNXCPM, OSBSD, OSBDD, KAYPRO, RM380, RM480, NIMBUS, SORCERER, TRIPLEX, M20A, M20B, M20C, C900F, BBCCPM, ALTAIR8
};

}  // namespace

Bytes adfsMap(int secs) {
    Bytes d(7 * 256);
    auto put3 = [&](int o, int v) { d[size_t(o)] = uint8_t(v); d[size_t(o) + 1] = uint8_t(v >> 8); d[size_t(o) + 2] = uint8_t(v >> 16); };
    put3(0, 7); put3(0xFC, secs); put3(256, secs - 7);
    d[256 + 0xFB] = 0x42; d[256 + 0xFC] = 0x13; d[256 + 0xFE] = 3;
    d[0xFF] = uint8_t(adfsSum(d, 0));
    d[256 + 0xFF] = uint8_t(adfsSum(d, 256));
    int r = 512;
    d[size_t(r)] = 1; memcpy(&d[size_t(r) + 1], "Hugo", 4);
    std::string s1 = "$" + std::string(9, '\r'), s2 = "$" + std::string(18, '\r');
    memcpy(&d[size_t(r) + 0x4CC], s1.data(), s1.size());
    put3(r + 0x4D6, 2);
    memcpy(&d[size_t(r) + 0x4D9], s2.data(), s2.size());
    d[size_t(r) + 0x4FA] = 1; memcpy(&d[size_t(r) + 0x4FB], "Hugo", 4);
    return d;
}

std::vector<BlankKind> blankKinds(const std::string& f) {
    using K = BlankKind;
    if (f == "c64" || f == "c128" || f == "vic20" || f == "plus4") return {K{"1541 disk (.D64, 170K)", "d64", "SAVE \"NAME\",8 writes to it", "", D64}};
    if (f == "spectrum") return {K{"+3 disk (.DSK, 180K)", "dsk", "Use it on the +3: SAVE \"NAME\"", "", PLUS3},
                                 K{"CP/M 2.2 system disk (.DSK)", "dsk", "Starts by itself, with a drive M: in memory. CAPS LOCK is capitals, both shifts with a letter are CTRL", "disks/cpm22-plus3.dsk", 0}};
    if (f == "cpc") return {K{"Data format disk (.DSK, 180K)", "dsk", "SAVE \"NAME\" writes to it", "", CPC},
                            K{"CP/M 2.2 system disc (.DSK)", "dsk", "Starts by itself: DIR lists it, and |CPM starts it again", "disks/cpm22-cpc.dsk", 0}};
    if (f == "pcw") return {K{"180K disc (.DSK, CF2)", "dsk", "Formatted: drive A, or B on the 8256", "", PCW180},
                            K{"720K disc (.DSK, CF2DD)", "dsk", "Formatted: drive B on the 8512", "", PCW720},
                            K{"CP/M 2.2 system disc (.DSK)", "dsk", "Starts by itself, with a drive M: in memory. PIP copies files, SHIFT LOCK is capitals", "disks/cpm22-pcw.dsk", 0}};
    if (f == "lynx") return {K{"Lynx DOS disc (.LDF, 800K)", "ldf", "Formatted by Lynx DOS: XROM, then EXT SAVE writes to it", "disks/lynxdos.ldf", 0},
                             K{"CP/M disc (.LDF, 200K)", "ldf", "Formatted for CP/M on the Lynx 128K", "", LYNXCPM}};
    if (f == "osborne1") return {K{"Single density (.IMD, 100K)", "imd", "Formatted for CP/M: drive B", "", OSBSD},
                                 K{"Double density (.IMD, 185K)", "imd", "Formatted for CP/M, with the double density upgrade", "", OSBDD},
                                 K{"CP/M 2.2 system disc (.IMD)", "imd", "Starts by itself, in double density. It uses the Osborne's own ROM. WIDTH 80 makes lines longer than the screen", "disks/cpm22-osborne1.imd", 0}};
    if (f == "osbexec") return {K{"Double density (.IMD, 185K)", "imd", "Formatted for CP/M: drive B", "", OSBDD},
                                K{"Single density (.IMD, 100K)", "imd", "Formatted for CP/M, Osborne 1 style", "", OSBSD}};
    if (f == "kaypro") return {K{"Single sided (.IMD, 191K)", "imd", "Formatted for CP/M: drive B", "", KAYPRO},
                               K{"CP/M 2.2 system disc (.IMD)", "imd", "Starts by itself. It uses the Kaypro's own ROM, and its 191K discs", "disks/cpm22-kaypro.imd", 0}};
    if (f == "rm380z") return {K{"Single density (.IMD, 80K)", "imd", "Formatted for CP/M: drive B", "", RM380}};
    if (f == "rm480z") return {K{"MQ2 disc (.IMD, 40 track double sided)", "imd", "Formatted for CP/M: drive B", "", RM480}};
    if (f == "nimbus") return {K{"720K (.IMG)", "img", "Formatted for MS-DOS: ready to use", "", NIMBUS}};
    if (f == "newbrain") {
        const char* n = "Formatted for NewBrain CP/M: drive B with a two-drive system disc";
        return {K{"800K disc (.DSK, 80 track double sided)", "dsk", n, "", NB800}, K{"400K disc (.DSK, 40 track double sided)", "dsk", n, "", NB400},
                K{"200K disc (.DSK, 40 track single sided)", "dsk", n, "", NB200}};
    }
    if (f == "bbc") return {K{"DFS 40 track (.SSD, 100K)", "ssd", "SAVE \"NAME\" writes to it", "", DFS40},
                            K{"DFS 80 track (.SSD, 200K)", "ssd", "SAVE \"NAME\" writes to it", "", DFS80},
                            K{"ADFS S, 40 track (.ADF, 160K)", "adf", "Formatted for ADFS: *ADFS, then SAVE \"NAME\"", "", ADFS40},
                            K{"ADFS M, 80 track (.ADF, 320K)", "adf", "Formatted for ADFS: *ADFS, then SAVE \"NAME\"", "", ADFS1},
                            K{"ADFS L, double sided (.ADL, 640K)", "adl", "Formatted for ADFS: *ADFS, then SAVE \"NAME\"", "", ADFS2},
                            K{"CP/M 2.2 system disc (.DSD, for the Z80 Second Processor)", "dsd", "Starts by itself: DIR lists it, and *CPM starts it again", "disks/cpm22-bbcz80.dsd", 0},
                            K{"CP/M data disc (.DSD, 400K)", "dsd", "Empty, for files: best in drive B, with the CP/M system disc in A", "", BBCCPM}};
    if (f == "c900") return {K{"1.2M floppy (.IMG)", "img", "Blank: /etc/mkfs /dev/fd1 2392 prepares it", "", C900F}};
    if (f == "m20") return {K{"320K disc (.IMG)", "img", "Formatted for CP/M-8000; PCOS's VFORMAT prepares it for PCOS", "", M20A},
                            K{"160K disc, one side (.IMG)", "img", "For the first M20s", "", M20B},
                            K{"640K disc, 80 tracks (.IMG)", "img", "For the later drives", "", M20C}};
    if (f == "triplex") return {K{"720K floppy (.IMG)", "img", "Unformatted: /etc/mkfs /dev/fdsk/0 1440 prepares it", "", TRIPLEX}};
    if (f == "altair") return {K{"8-inch disc (.DSK, 330K)", "dsk", "Formatted for CP/M: drive B", "", ALTAIR8},
                               K{"CP/M 2.2 system disc (.DSK)", "dsk", "Starts by itself. For the Altair and the IMSAI, with the disc cards they both have here", "disks/cpm22-altair.dsk", 0}};
    if (f == "sorcerer") return {K{"Micropolis disc (.DSK, 325K)", "dsk", "Formatted for CP/M: drive B", "", SORCERER},
                                 K{"CP/M 2.2 system disc (.DSK)", "dsk", "Starts by itself. Exidy's own CP/M discs work in the other drives. SHIFT LOCK is capitals", "disks/cpm22-sorcerer.dsk", 0}};
    if (f == "acornsys") return {K{"Acorn DOS 40 track (.SSD, 100K)", "ssd", "SAVE \"NAME\" writes to it", "", DFS40},
                                 K{"Acorn DOS 80 track (.SSD, 200K)", "ssd", "SAVE \"NAME\" writes to it", "", DFS80}};
    if (f == "atom") return {K{"Atom DOS disk (.DSK, 100K)", "dsk", "*SAVE writes to it", "", ATOM}};
    if (f == "msx") return {K{"720K disk (.DSK)", "dsk", "SAVE \"NAME\" writes to it", "", MSX720}, K{"360K disk (.DSK)", "dsk", "SAVE \"NAME\" writes to it", "", MSX360}};
    if (f == "pc" || f == "pc486" || f == "pentium" || f == "pc1512" || f == "pc1640") return {K{"1.44 MB (.IMG)", "img", "Formatted: ready to use", "", PC144}, K{"720K (.IMG)", "img", "Formatted: ready to use", "", PC720},
                           K{"360K (.IMG)", "img", "Formatted: ready to use", "", PC360}};
    if (f == "atarist") return {K{"Double sided (.ST, 720K)", "st", "Formatted: ready to use", "", ST720}, K{"Single sided (.ST, 360K)", "st", "Formatted: ready to use", "", ST360}};
    if (f == "atari800") return {K{"DOS 2 disk (.ATR, 90K)", "atr", "Formatted for DOS 2: SAVE \"D:NAME\"", "", ATR}};
    if (f == "ti99") return {K{"Single sided (.DSK, 90K)", "dsk", "Formatted: SAVE DSK1.NAME", "", TI99}};
    if (f == "apple2") return {K{"5.25\" disk (.DSK, 140K)", "dsk", "Unformatted: INIT HELLO in DOS 3.3 formats it", "", APPLE2}};
    if (f == "apple2gs") return {K{"3.5\" disk (.PO, 800K)", "po", "Unformatted: the Finder offers to initialise it", "", IIGS}};
    if (f == "mac") return {K{"800K disk", "dsk", "Unformatted: the Mac offers to initialise it", "", MAC800}, K{"400K disk", "dsk", "Unformatted: the Mac offers to initialise it", "", MAC400}};
    if (f == "amiga") return {K{"880K disk (.ADF)", "adf", "Unformatted: Format it from the Workbench", "", AMIGA}};
    if (f == "archimedes") return {K{"800K disk (.ADF)", "adf", "Unformatted: format it with !Format", "", ARC}};
    if (f == "victor9k") return {K{"Single sided (.IMG, 600K)", "img", "Unformatted: FORMAT B: (or A:) prepares it", "", VICTOR}};
    if (f == "dragon") return {K{"DragonDOS 40 track (.DSK, 180K)", "dsk", "Unformatted: DSKINIT formats it", "", DRAGON1},
                               K{"DragonDOS 40 track double sided (.DSK, 360K)", "dsk", "Unformatted: DSKINIT formats it", "", DRAGON2}};
    if (f == "coco") return {K{"Disk BASIC 35 track (.DSK, 156K)", "dsk", "Unformatted: DSKINI0 formats it", "", COCO}};
    if (f == "electron") return {K{"ADFS 320K (.ADF)", "adf", "Formatted for ADFS: *ADFS, then SAVE \"NAME\"", "", ADFS1},
                                 K{"ADFS 640K (.ADL)", "adl", "Formatted for ADFS: *ADFS, then SAVE \"NAME\"", "", ADFS2},
                                 K{"DFS 80 track (.SSD, 200K)", "ssd", "Formatted for DFS: *DISC, then SAVE \"NAME\"", "", DFS80}};
    if (f == "trs80") return {K{"Model I single density (.DSK, JV1, 87K)", "dsk", "Unformatted: your DOS's FORMAT prepares it", "", TRS1},
                              K{"Model III double density (.DSK, JV3, 180K)", "dsk", "Unformatted: your DOS's FORMAT prepares it", "", TRS3}};
    if (f == "oric") return {K{"Sedoric 4 disk (.DSK, 80 track double sided)", "dsk", "Boots Sedoric: SAVE \"NAME\" writes to it", "disks/sedoric4.dsk", SEDORIC}};
    return {};
}

Bytes makeBlank(int id, const std::string& name) {
    switch (id) {
        case D64: return d64(name);
        case PLUS3: return cpcDsk(0x01);
        case CPC: return cpcDsk(0xC1);
        case DFS40: return dfs(40, name);
        case DFS80: return dfs(80, name);
        case ATOM: return dfs(40, name);
        case MSX720: return fat12(1440, 2, 112, 3, 9, 2, 0xF9, true);
        case MSX360: return fat12(720, 2, 112, 2, 9, 1, 0xF8, true);
        case PC144: return fat12(2880, 1, 224, 9, 18, 2, 0xF0, false);
        case PC720: return fat12(1440, 2, 112, 3, 9, 2, 0xF9, false);
        case PC360: return fat12(720, 2, 112, 2, 9, 2, 0xFD, false);
        case ST720: return fat12(1440, 2, 112, 3, 9, 2, 0xF9, false);
        case ST360: return fat12(720, 2, 112, 2, 9, 1, 0xF8, false);
        case ATR: return atr();
        case TI99: return ti99(name);
        case APPLE2: return Bytes(143360);
        case IIGS: return Bytes(819200);
        case MAC800: return Bytes(819200);
        case MAC400: return Bytes(409600);
        case AMIGA: return Bytes(901120);
        case ARC: return Bytes(819200);
        case VICTOR: return Bytes(1224 * 512);
        case DRAGON1: return Bytes(184320);
        case DRAGON2: return Bytes(368640);
        case COCO: return Bytes(161280);
        case ADFS1: return adfs(80, 1);
        case ADFS2: return adfs(80, 2);
        case ADFS40: return adfs(40, 1);
        case TRS1: return Bytes(35 * 2560);
        case TRS3: return jv3(40, 18);
        case PCW180: return edsk(40, 1, 9, {1, 2, 3, 4, 5, 6, 7, 8, 9});
        case PCW720: return edsk(80, 2, 9, {1, 2, 3, 4, 5, 6, 7, 8, 9}, {3, 0x81, 80, 9, 2, 1, 4, 4, 0x2A, 0x52, 0, 0, 0, 0, 0, 0});
        case NB800: return edsk(80, 2, 10, {1, 6, 2, 7, 3, 8, 4, 9, 5, 10});
        case NB400: return edsk(43, 2, 10, {1, 6, 2, 7, 3, 8, 4, 9, 5, 10});
        case NB200: return edsk(43, 1, 10, {1, 6, 2, 7, 3, 8, 4, 9, 5, 10});
        case C900F: return Bytes(1224704);
        case BBCCPM: return Bytes(409600, 0xE5);
        case M20A: case M20B: case M20C: {
            Bytes d(id == M20A ? 286720 : id == M20B ? 143360 : 655360, 0xE5);
            for (size_t i = 0; i < 4096; i++) if (i & 0x80) d[i] = 0;                // the first track's sectors: 128 bytes, each in 256
            return d;
        }
        case TRIPLEX: return Bytes(737280);
        case ALTAIR8: {
            // 77 tracks of 32 sectors of 137 bytes, as CP/M has them (tools/cpm/altair.asm says how), all E5
            Bytes o(77 * 32 * 137);
            for (int t = 0; t < 77; t++) for (int s = 0; s < 32; s++) {
                uint8_t* p = &o[size_t(t * 32 + (t < 6 ? s : s * 17 % 32)) * 137];
                p[0] = uint8_t(0x80 | t);
                const uint8_t sum = uint8_t(128 * 0xE5);
                if (t < 6) { p[2] = 1; memset(p + 3, 0xE5, 128); p[131] = 0xFF; p[132] = sum; }
                else { p[1] = uint8_t(s); p[2] = 1; p[4] = uint8_t(sum + 1); memset(p + 7, 0xE5, 128); p[135] = 0xFF; }
            }
            return o;
        }
        case SORCERER: {
            // 77 tracks of 16 sectors: FF, track, sector, 10 zeroes, the data, a checksum
            Bytes o(77 * 16 * 270);
            for (int t = 0; t < 77; t++) for (int s = 0; s < 16; s++) {
                uint8_t* p = &o[size_t(t * 16 + s) * 270];
                p[0] = 0xFF; p[1] = uint8_t(t); p[2] = uint8_t(s);
                memset(p + 13, 0xE5, 256);
                int sum = 0;
                for (int i = 1; i < 269; i++) sum = (sum & 0xFF) + (sum >> 8) + p[i];
                p[269] = uint8_t(sum);
            }
            return o;
        }
        case LYNXCPM: return Bytes(204800, 0xE5);
        case OSBSD: return imdPlain(40, 1, 2, range(1, 10), 256);
        case OSBDD: return imdPlain(40, 1, 5, range(1, 5), 1024);
        case KAYPRO: return imdPlain(40, 1, 5, range(0, 9), 512);
        case RM380: return imdPlain(40, 1, 2, range(1, 16), 128);
        case RM480: {
            std::vector<ImdTrack> t;
            for (int c = 0; c < 40; c++) for (int h = 0; h < 2; h++)
                t.push_back(c == 0 ? ImdTrack{c, h, 2, range(1, 16), 128} : ImdTrack{c, h, 5, range(1, 9), 512});
            return imd(t);
        }
        case NIMBUS: return fat12(1440, 2, 112, 3, 9, 2, 0xF9, false);
        default: return {};
    }
}

// ------------------------------------------------------------------ catalogues

namespace {

// Reads that fail outside the image abandon the catalogue (as the Kotlin's exceptions do).
struct Img {
    const Bytes& d;
    int u8(long o) const { if (o < 0 || size_t(o) >= d.size()) throw std::out_of_range("disk"); return d[size_t(o)]; }
    int le16(long o) const { return u8(o) | u8(o + 1) << 8; }
    int be16(long o) const { return u8(o) << 8 | u8(o + 1); }
    Bytes range(long a, long b) const { if (a < 0 || b < a || size_t(b) > d.size()) throw std::out_of_range("disk"); return Bytes(d.begin() + a, d.begin() + b); }
    // text, top bit masked, trailing spaces and NULs trimmed
    std::string ascii(long o, int n, int mask = 0x7F) const {
        std::string s;
        for (int i = 0; i < n; i++) s += char(u8(o + i) & mask);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\0')) s.pop_back();
        return s;
    }
};

bool typable(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s) if (uint8_t(c) < 32 || uint8_t(c) > 126) return false;
    return true;
}

Entry entry(const std::string& name, const std::string& kind, const std::string& cmd, bool has) { return Entry{name, kind, has ? cmd : "", has}; }

std::string hexs(int v) { char b[16]; snprintf(b, sizeof b, "%X", v); return b; }
std::string hex2(int v) { char b[16]; snprintf(b, sizeof b, "%02X", v); return b; }

std::string petscii(const Img& m, long o, int n) {
    std::string s;
    for (int i = 0; i < n; i++) {
        int c = m.u8(o + i);
        if (c == 0xA0) break;
        if (c >= 0x41 && c <= 0x5A) s += char(c);
        else if (c >= 0xC1 && c <= 0xDA) s += char(c - 0x80);
        else if (c >= 0x20 && c <= 0x3F) s += char(c);
        else s += '?';
    }
    return s;
}

bool cbm(const Img& m, const std::string& family, int model, Catalog& out) {
    if (m.d.size() < 174848) return false;
    int bam = d64Off(18, 0);
    out.title = petscii(m, bam + 0x90, 16);
    bool basic4 = family == "pet" && model >= 4000;
    int t = 18, s = 1, guard = 0;
    while (t != 0 && guard++ < 40) {
        if (t > 41) throw std::out_of_range("disk");     // off the end of the track table
        long o = d64Off(t, s);
        if (size_t(o) + 256 > m.d.size()) break;
        for (int i = 0; i < 8; i++) {
            long e = o + i * 32;
            int type = m.u8(e + 2);
            if (!(type & 0x80) || !(type & 7)) continue;
            std::string name = petscii(m, e + 5, 16);
            static const char* kinds[] = {"?", "SEQ", "PRG", "USR", "REL", "?", "?", "?"};
            std::string kind = kinds[type & 7];
            bool prg = (type & 7) == 2 && typable(name);
            std::string cmd = basic4 ? "DLOAD\"" + name + "\"\nRUN\n" : family == "pet" ? "LOAD\"" + name + "\",8\nRUN\n" : "LOAD\"" + name + "\",8,1\nRUN\n";
            out.entries.push_back(entry(name, kind, cmd, prg));
        }
        t = m.u8(o); s = m.u8(o + 1);
    }
    bool anyPrg = false;
    for (auto& e : out.entries) if (e.kind == "PRG") anyPrg = true;
    if (anyPrg && family != "pet") out.entries.insert(out.entries.begin(), entry("(the first program)", "PRG", "LOAD\"*\",8,1\nRUN\n", true));
    return true;
}

bool dfs(const Img& m, bool atom, Catalog& out, bool system = false) {
    if (m.d.size() < 512) return false;
    int n = m.u8(0x105) / 8;
    if (m.u8(0x105) % 8 != 0 || n > 31) return false;
    std::string title = m.ascii(0, 8) + m.ascii(0x100, 4);
    for (int i = 0; i < n; i++) {
        long o = 8 + i * 8;
        std::string name = m.ascii(o, 7);
        char dir = char(m.u8(o + 7) & 0x7F);
        long mo = 0x108 + i * 8;
        int mixed = m.u8(mo + 6);
        int load = m.le16(mo) | (((mixed >> 2) & 3) << 16);
        int exec = m.le16(mo + 2) | (((mixed >> 6) & 3) << 16);
        std::string full = dir == '$' || (system && dir == ' ') ? name : std::string(1, dir) + "." + name;
        std::string cmd;
        bool has = typable(full);
        if (has) {
            // the Acorn System's DOS runs a file by its name; BASIC's programs load at &3000
            if (system) cmd = exec == 0xC2B2 && load < 0xC000 ? "GO C2B2\nLOAD \"" + full + "\"\nRUN\n" : full + "\n";
            else if (atom) cmd = exec == 0xC2B2 ? "LOAD\"" + full + "\"\nRUN\n" : "*RUN\"" + full + "\"\n";
            else {
                int e16 = exec & 0xFFFF;
                std::string lname = upper(name);
                if (e16 == 0x8023 || e16 == 0x801F || e16 == 0x8000) cmd = "CHAIN\"" + full + "\"\n";
                else if (lname == "!BOOT") cmd = "*EXEC " + full + "\n";
                else if (e16 == 0xFFFF) cmd = "*TYPE " + full + "\n";
                else cmd = "*RUN " + full + "\n";
            }
        }
        int e16 = exec & 0xFFFF;
        std::string kind = (!atom && e16 >= 0x8000 && e16 <= 0x80FF) ? "BASIC" : ((atom || (system && load < 0xC000)) && exec == 0xC2B2) ? "BASIC" : hexs(load & 0xFFFF) + "/" + hexs(e16);
        out.entries.push_back(entry(full, kind, cmd, has));
    }
    // the title, trimmed both ends
    size_t a = title.find_first_not_of(" \t\r\n"), b = title.find_last_not_of(" \t\r\n");
    out.title = a == std::string::npos ? "" : title.substr(a, b - a + 1);
    return true;
}

const int PRODOS_SECTORS[16] = {0, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 15};

bool dos33(const Img& m, Catalog& out) {
    long vtoc = 17 * 16 * 256;
    int t = m.u8(vtoc + 1), s = m.u8(vtoc + 2), guard = 0;
    while (t != 0 && guard++ < 40) {
        long o = long(t * 16 + s) * 256;
        for (int i = 0; i < 7; i++) {
            long e = o + 0x0B + i * 35;
            int ft = m.u8(e);
            if (ft == 0 || ft == 0xFF) continue;
            std::string name = m.ascii(e + 3, 30);
            int type = m.u8(e + 2) & 0x7F;
            std::string kind = "?", cmd;
            bool has = false;
            if (type == 0) kind = "TEXT";
            else if (type == 1) { kind = "INTEGER"; cmd = "RUN " + name + "\n"; has = true; }
            else if (type == 2) { kind = "APPLESOFT"; cmd = "RUN " + name + "\n"; has = true; }
            else if (type == 4) { kind = "BINARY"; cmd = "BRUN " + name + "\n"; has = true; }
            out.entries.push_back(entry(name, kind, cmd, has && typable(name)));
        }
        t = m.u8(o + 1); s = m.u8(o + 2);
    }
    out.title = "DOS 3.3";
    return true;
}

bool apple(const Img& m, Catalog& out) {
    if (m.d.size() >= 143360) {
        long vtoc = 17 * 16 * 256;
        if (m.u8(vtoc + 3) == 3 && m.u8(vtoc + 1) == 17) return dos33(m, out);
    }
    auto blockPo = [&](int b) { return m.range(long(b) * 512, long(b) * 512 + 512); };
    auto blockDo = [&](int b) {
        int t = b / 8, k = b % 8, s1 = PRODOS_SECTORS[k * 2], s2 = PRODOS_SECTORS[k * 2 + 1];
        Bytes x = m.range(long(t * 16 + s1) * 256, long(t * 16 + s1) * 256 + 256);
        Bytes y = m.range(long(t * 16 + s2) * 256, long(t * 16 + s2) * 256 + 256);
        x.insert(x.end(), y.begin(), y.end());
        return x;
    };
    for (int r = 0; r < 2; r++) {
        auto block = [&](int b) { return r == 0 ? blockPo(b) : blockDo(b); };
        Bytes b2 = block(2);
        if ((b2[4] >> 4) == 0xF && b2[0x23] == 0x27) {
            int b = 2, guard = 0;
            bool first = true;
            while (b != 0 && guard++ < 64) {
                Bytes blk = block(b);
                for (int i = 0; i < 13; i++) {
                    int e = 4 + i * 0x27;
                    int st = blk[size_t(e)];
                    if (st == 0) continue;
                    std::string name;
                    for (int j = 0; j < (st & 15); j++) name += char(blk[size_t(e + 1 + j)]);
                    if (first && i == 0) { out.title = "/" + name; continue; }
                    if ((st >> 4) == 0xD) { out.entries.push_back(entry(name + "/", "DIR", "", false)); continue; }
                    int ft = blk[size_t(e + 0x10)];
                    if (ft == 0xFC) out.entries.push_back(entry(name, "BASIC", "RUN " + name + "\n", true));
                    else if (ft == 0x06) out.entries.push_back(entry(name, "BINARY", "BRUN " + name + "\n", true));
                    else if (ft == 0xFF) out.entries.push_back(entry(name, "SYSTEM", "-" + name + "\n", true));
                    else if (ft == 0x04) out.entries.push_back(entry(name, "TEXT", "", false));
                    else out.entries.push_back(entry(name, hex2(ft), "", false));
                }
                first = false;
                b = blk[2] | blk[3] << 8;
            }
            return true;
        }
    }
    return false;
}

// The sectors of a CPCEMU/extended .DSK, by track, side and ID.
struct Dsk {
    std::map<long, Bytes> sectors;
    explicit Dsk(const Img& m) {
        bool ext = m.d.size() >= 8 && memcmp(m.d.data(), "EXTENDED", 8) == 0;
        int tracks = m.u8(0x30), sides = m.u8(0x31);
        long off = 0x100;
        for (int i = 0; i < tracks * sides; i++) {
            int size = ext ? m.u8(0x34 + i) * 256 : m.le16(0x32);
            if (size == 0) continue;
            if (size_t(off) + 0x100 > m.d.size() || memcmp(&m.d[size_t(off)], "Track", 5) != 0) { off += size; continue; }
            int track = m.u8(off + 0x10), side = m.u8(off + 0x11), n = m.u8(off + 0x15);
            long so = off + 0x100;
            for (int k = 0; k < n; k++) {
                long info = off + 0x18 + k * 8;
                int id = m.u8(info + 2);
                int len = ext ? m.le16(info + 6) : 128 << m.u8(info + 3);
                if (size_t(so + len) <= m.d.size()) sectors[long(track * 2 + side) << 8 | id] = m.range(so, so + len);
                so += len;
            }
            off += size;
        }
    }
    const Bytes* sector(int track, int id, int side = 0) const {
        auto it = sectors.find(long(track * 2 + side) << 8 | id);
        return it == sectors.end() ? nullptr : &it->second;
    }
};

bool cpm(const Img& m, bool plus3, Catalog& out) {
    if (m.d.size() < 0x100) return false;
    if (memcmp(m.d.data(), "EXTENDED", 8) != 0 && memcmp(m.d.data(), "MV - CPC", 8) != 0) return false;
    Dsk dsk(m);
    Bytes raw;
    bool found = false;
    for (auto [t, id] : {std::pair<int, int>{0, 0xC1}, {2, 0x41}, {1, 0x01}}) {
        bool all = true;
        for (int k = 0; k < 4; k++) if (!dsk.sector(t, id + k)) all = false;
        if (!all) continue;
        for (int k = 0; k < 4; k++) { const Bytes* s = dsk.sector(t, id + k); raw.insert(raw.end(), s->begin(), s->end()); }
        found = true;
        break;
    }
    if (!found) return false;
    Img r{raw};
    std::vector<std::pair<std::string, std::string>> names;     // in first-seen order, no repeats
    for (size_t e = 0; e < raw.size() / 32; e++) {
        long o = long(e) * 32;
        if (r.u8(o) > 15 || r.u8(o + 12) != 0) continue;
        std::string name = r.ascii(o + 1, 8), ext = r.ascii(o + 9, 3);
        if (name.empty()) continue;
        std::string full = ext.empty() ? name : name + "." + ext;
        auto it = std::find_if(names.begin(), names.end(), [&](auto& p) { return p.first == full; });
        if (it == names.end()) names.push_back({full, ext}); else it->second = ext;
    }
    for (auto& [full, ext] : names) {
        bool has = typable(full);
        out.entries.push_back(entry(full, ext.empty() ? "file" : ext, plus3 ? "LOAD \"" + full + "\"\n" : "RUN\"" + full + "\n", has));
    }
    out.title = plus3 ? "+3DOS" : "AMSDOS";
    return true;
}

bool fat(const Img& m, Catalog& out) {
    if (m.d.size() < 0x2000) return false;
    if (m.le16(11) != 512) return false;
    int reserved = m.le16(14), fats = m.u8(16), rootEntries = m.le16(17), spf = m.le16(22);
    long root = long(reserved + fats * spf) * 512;
    for (int i = 0; i < rootEntries; i++) {
        long o = root + i * 32;
        if (size_t(o) + 32 > m.d.size()) break;
        int f = m.u8(o);
        if (f == 0) break;
        if (f == 0xE5 || (m.u8(o + 11) & 0x18)) continue;
        std::string name = m.ascii(o, 8), ext = m.ascii(o + 8, 3);
        std::string full = ext.empty() ? name : name + "." + ext, ue = upper(ext), cmd;
        if (ue == "BAS" || ue == "ASC") cmd = "RUN\"" + full + "\"\n";
        else if (ue == "BIN") cmd = "BLOAD\"" + full + "\",R\n";
        out.entries.push_back(entry(full, ext.empty() ? "file" : ext, cmd, !cmd.empty() && typable(full)));
    }
    out.title = m.ascii(3, 8);
    return true;
}

Bytes dragonData(const Bytes& d, int& sides) {
    if (d.size() > 12 && d[0] == 'd' && d[1] == 'k') {
        size_t hdr = size_t(d[2] | d[3] << 8);
        sides = std::max(1, int(d[9]));
        if (hdr > d.size()) throw std::out_of_range("disk");
        return Bytes(d.begin() + long(hdr), d.end());
    }
    sides = d.size() >= 368640 ? 2 : 1;
    return d;
}

bool dragonDos(const Bytes& d0, Catalog& out) {
    int sides;
    Bytes d = dragonData(d0, sides);
    Img m{d};
    long trackSize = 18L * 256 * sides, dirTrack = 20 * trackSize;
    for (int sec = 2; sec < 18; sec++) {
        long o = dirTrack + sec * 256;
        if (size_t(o) + 256 > d.size()) break;
        bool end = false;
        for (int i = 0; i < 10; i++) {
            long e = o + i * 25;
            int flag = m.u8(e);
            if (flag & 0x08) { end = true; break; }
            if ((flag & 0x80) || (flag & 0x20)) continue;
            std::string name = m.ascii(e + 1, 8), ext = m.ascii(e + 9, 3);
            if (name.empty()) continue;
            std::string full = ext.empty() ? name : name + "." + ext, cmd;
            if (ext == "BAS") cmd = "RUN\"" + full + "\"\n";
            else if (ext == "BIN") cmd = "LOAD\"" + full + "\"\nEXEC\n";
            out.entries.push_back(entry(full, ext.empty() ? "file" : ext, cmd, !cmd.empty() && typable(full)));
        }
        if (end) break;
    }
    out.title = "DragonDOS";
    return true;
}

bool rsDos(const Bytes& d0, Catalog& out) {
    int sides;
    Bytes d = dragonData(d0, sides);
    Img m{d};
    long dir = 17L * 18 * 256;
    for (int sec = 2; sec < 11; sec++) {
        long o = dir + sec * 256;
        if (size_t(o) + 256 > d.size()) break;
        bool end = false;
        for (int i = 0; i < 8; i++) {
            long e = o + i * 32;
            int first = m.u8(e);
            if (first == 0xFF) { end = true; break; }
            if (first == 0) continue;
            std::string name = m.ascii(e, 8), ext = m.ascii(e + 8, 3);
            std::string full = ext.empty() ? name : name + "." + ext;
            int t = m.u8(e + 11);
            if (t == 0) out.entries.push_back(entry(full, "BASIC", "RUN\"" + full + "\"\n", typable(full)));
            else if (t == 2) out.entries.push_back(entry(full, "ML", "LOADM\"" + full + "\":EXEC\n", typable(full)));
            else out.entries.push_back(entry(full, "DATA", "", false));
        }
        if (end) break;
    }
    out.title = "Disk BASIC";
    return true;
}

bool ti99(const Img& m, Catalog& out) {
    if (m.d.size() < 92160 / 2) return false;
    out.title = m.ascii(0, 10);
    for (int i = 0; i < 127; i++) {
        int fdr = m.be16(256 + i * 2);
        if (fdr == 0) break;
        long o = long(fdr) * 256;
        if (size_t(o) + 256 > m.d.size()) break;
        std::string name = m.ascii(o, 10);
        bool program = m.u8(o + 12) & 1;
        out.entries.push_back(entry(name, program ? "PROGRAM" : "DATA", "OLD DSK1." + name + "\nRUN\n", program && typable(name)));
    }
    return true;
}

bool atariDos(const Img& m, Catalog& out) {
    if (m.d.size() < 16 || m.le16(0) != 0x0296) return false;
    int secSize = m.le16(4);
    auto sector = [&](int n) { return 16L + (n <= 3 ? long(n - 1) * 128 : 3L * 128 + long(n - 4) * secSize); };
    bool stop = false;
    for (int s = 361; s <= 368 && !stop; s++) {
        long o = sector(s);
        for (int i = 0; i < 8; i++) {
            long e = o + i * 16;
            if (size_t(e) + 16 > m.d.size()) { stop = true; break; }
            int f = m.u8(e);
            if (f == 0) { stop = true; break; }
            if ((f & 0x80) || !(f & 0x40)) continue;
            std::string name = m.ascii(e + 5, 8), ext = m.ascii(e + 13, 3);
            std::string full = ext.empty() ? name : name + "." + ext;
            out.entries.push_back(entry(full, ext.empty() ? "file" : ext, "RUN \"D:" + full + "\"\n", ext == "BAS" && typable(full)));
        }
    }
    out.title = "DOS 2";
    return true;
}

}  // namespace

bool readCatalog(const std::string& f, int model, const Bytes& d, Catalog& out) {
    out = Catalog();
    Img m{d};
    try {
        if (f == "c64" || f == "c128" || f == "vic20" || f == "plus4" || f == "pet") return cbm(m, f, model, out);
        if (f == "bbc" || f == "electron") return dfs(m, false, out);
        if (f == "atom") return dfs(m, true, out);
        if (f == "acornsys") return dfs(m, false, out, true);
        if (f == "apple2") return apple(m, out);
        if (f == "cpc") return cpm(m, false, out);
        if (f == "spectrum") return cpm(m, true, out);
        if (f == "msx") return fat(m, out);
        if (f == "dragon") return dragonDos(d, out);
        if (f == "coco") return rsDos(d, out);
        if (f == "ti99") return ti99(m, out);
        if (f == "atari800") return atariDos(m, out);
    } catch (const std::exception&) {
        out = Catalog();
    }
    return false;
}

}  // namespace media
