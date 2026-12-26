// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Which computer a file is for: the same rules as Machines.forFile in the
// Android app (Machines.kt). `hint` is the running computer's family, which
// decides what the file itself can't.
#include "detect.h"
#include "profiles.h"
#include <algorithm>
#include <cstring>
#include <set>
#include <zlib.h>
#include "../../app/src/main/cpp/machines/s100/s100.h"
#include "../../app/src/main/cpp/machines/s100/helios.h"

namespace {

using Bytes = std::vector<uint8_t>;

bool starts(const Bytes& d, const char* s, size_t at = 0) {
    size_t n = strlen(s);
    return d.size() >= at + n && memcmp(d.data() + at, s, n) == 0;
}
int u8(const Bytes& d, size_t o) { return o < d.size() ? d[o] : 0; }
uint32_t be32(const Bytes& d, size_t o) { return uint32_t(u8(d, o)) << 24 | uint32_t(u8(d, o + 1)) << 16 | uint32_t(u8(d, o + 2)) << 8 | uint32_t(u8(d, o + 3)); }

bool isOricDisk(const Bytes& d) { return d.size() >= 256 && (starts(d, "MFM_DISK") || starts(d, "ORICDISK")); }
bool isCpcDsk(const Bytes& d) { return d.size() >= 0x200 && (starts(d, "MV - CPC") || starts(d, "EXTENDED")); }
// The sum of a PCW start-up disc's track 0 sector 1, or -1 if it isn't an Amstrad DSK with one.
int pcwBootSum(const Bytes& d) {
    if (!isCpcDsk(d) || d.size() < 0x300) return -1;
    bool ext = memcmp(d.data(), "EXTENDED", 8) == 0;
    size_t t = 0x100;
    if (memcmp(d.data() + t, "Track-Info", 10) != 0) return -1;
    int n = u8(d, t + 0x15);
    size_t off = t + 0x100;
    for (int i = 0; i < n && i < 29; i++) {
        size_t e = t + 0x18 + size_t(i) * 8;
        size_t size = ext ? size_t(u8(d, e + 6) | (u8(d, e + 7) << 8)) : size_t(128) << std::min(u8(d, t + 0x14) & 7, 6);
        if (u8(d, e + 2) == 1) {
            if (size < 512 || off + 512 > d.size()) return -1;
            unsigned sum = 0;
            for (size_t k = 0; k < 512; k++) sum += d[off + k];
            return int(sum & 0xFF);
        }
        off += size;
    }
    return -1;
}
// A PCW start-up disc: track 0 sector 1 adds up to FFh, as the PCW's loader wants
// (01h for the 9512's).
bool isPcwBootDisk(const Bytes& d) { int s = pcwBootSum(d); return s == 0xFF || s == 0x01; }
// An Acorn System's DOS disc: something in its catalogue starts at System BASIC's entry, &C2B2.
bool isAcornSystemDisc(const Bytes& d) {
    if (d.size() < 512 || (d[0x105] & 7)) return false;
    for (int i = 0; i < d[0x105] / 8; i++) if (d[size_t(0x10A + i * 8)] == 0xB2 && d[size_t(0x10B + i * 8)] == 0xC2) return true;
    return false;
}

// A NewBrain tape file: blocks of 00, a 16-bit length, the data and a 12-byte trailer, the first naming the file.
bool isNewBrainTape(const Bytes& d) {
    if (d.size() < 16 || d.size() > 1000000 || d[0] != 0) return false;
    size_t n = d[1] | (d[2] << 8);
    if (n == 0 || n > 64 || 3 + n + 12 > d.size()) return false;
    for (size_t i = 3; i < 3 + n; i++) if (d[i] < 0x20 || d[i] > 0x7E) return false;
    return true;
}
// A Camputers Lynx tape (Pale/Jynx .TAP): a name in quotes, then B, M or A.
bool isLynxTap(const Bytes& d) {
    size_t i = 0;
    while (i < d.size() && d[i] == 0xA5) i++;
    if (i >= d.size() || d[i] != 0x22) return false;
    size_t j = i + 1;
    while (j < d.size() && j < i + 40 && d[j] != 0x22) { if (d[j] < 0x20 || d[j] > 0x7E) return false; j++; }
    return j + 1 < d.size() && d[j] == 0x22 && (d[j + 1] == 'A' || d[j + 1] == 'B' || d[j + 1] == 'M');
}
// A Spectrum .TAP: a header block (19 bytes, flag 0) or, for headerless loaders, any first block whose
// length fits the file and whose bytes XOR to nothing.
bool isSpectrumTap(const Bytes& d, bool header) {
    if (d.size() < 4) return false;
    size_t n = size_t(d[0]) | size_t(d[1]) << 8;
    if (n < 2 || n + 2 > d.size() || (header && (n != 19 || d[2] != 0))) return false;
    uint8_t x = 0;
    for (size_t i = 0; i < n; i++) x ^= d[2 + i];
    return x == 0;
}
bool isPlus3Disk(const Bytes& d) { if (!isCpcDsk(d)) return false; int r = u8(d, 0x11A); return r >= 1 && r <= 9; }
bool isTiDisk(const Bytes& d) { return d.size() >= 92160 && d.size() % 256 == 0 && starts(d, "DSK", 0x0D); }
bool isC900Disc(size_t n) { return n == 21307392 || (n >= 1180000 && n <= 1224704); }
bool isTriplexDisk(const Bytes& d) { return d.size() > 13 && !memcmp(&d[2], "XpArTiTiOnS", 11); }
bool isPlexusDisk(const Bytes& d) { return d.size() >= 0x30 && d[0x1A] == 'p' && d[0x1B] == 'd' && d[0x20] == '/'; }

bool isMacDisk(const Bytes& d) {
    if ((d.size() == 409600 || d.size() == 819200) &&
        ((d[1024] == 0x42 && d[1025] == 0x44) || (d[1024] == 0xD2 && d[1025] == 0xD7))) return true;
    if (d.size() < 0x54 || d[0x52] != 1 || d[0x53] != 0 || d[0] > 63) return false;
    uint32_t size = be32(d, 0x40);
    return size == 409600 || size == 819200;
}
bool isMacHardDisk(const std::string& ext, const Bytes& d) {
    return ext == "hda" || (d.size() > 1474560 && d.size() >= 2 && d[0] == 'E' && d[1] == 'R');
}
bool isLisaDisk(const Bytes& d) {
    if (d.size() < 0x54 || d[0x52] != 1 || d[0x53] != 0 || d[0] > 63) return false;
    uint32_t size = be32(d, 0x40), tags = be32(d, 0x44);
    if (size >= 4000000) return true;
    if ((size != 409600 && size != 819200) || tags == 0 || d.size() < 0x54 + 1026) return false;
    int sig = u8(d, 0x54 + 1024) << 8 | u8(d, 0x54 + 1025);
    return sig != 0x4244 && sig != 0xD2D7;
}
bool isPcDisk(const Bytes& d) {
    static const std::set<size_t> sizes = {163840, 184320, 327680, 368640, 737280, 1228800, 1474560};
    return sizes.count(d.size()) && (d[0] == 0xEB || d[0] == 0xE9) && d[11] == 0 && d[12] == 2;
}
bool isTrs80Tape(const Bytes& d) {
    size_t p = 0;
    while (p < d.size() && (d[p] == 0 || d[p] == 0x55)) p++;
    return p >= 1 && p < d.size() && (d[p] == 0xA5 || d[p] == 0x7F);
}
bool isAmigaHardFile(const Bytes& d) {
    if (d.size() < 65536) return false;
    for (int b = 0; b < 16; b++) if (starts(d, "RDSK", size_t(b) * 512)) return true;
    return starts(d, "DOS") || starts(d, "PFS") || starts(d, "SFS");
}
bool isArchimedesDisk(size_t size) {
    static const std::set<size_t> sizes = {819200, 655360, 327680, 163840, 737280, 1638400};
    return sizes.count(size) != 0;
}
bool isArchimedesHardDisc(const Bytes& d) {
    if (d.size() < 0xE00) return false;
    int sum = 0;
    for (int i = 510; i >= 0; i--) sum = (sum & 0xFF) + (sum >> 8) + d[0xC00 + i];
    int secSize = d[0xDC0];
    return (sum & 0xFF) == d[0xDFF] && (secSize == 8 || secSize == 9);
}
bool isApple2HardDisk(const std::string& ext, size_t size) {
    return ext == "hdv" || ((ext == "po" || ext == "2mg" || ext == "2img") && size > 819264);
}
bool isIigsVolume(const std::string& ext, size_t size) {
    return ext == "2mg" || ext == "2img" || ext == "hdv" || (ext == "po" && size != 143360);
}

// A UEF tape's target machine (chunk &0005: 1 = Electron, 4 = Atom), or -1.
int uefTarget(const Bytes& d0) {
    Bytes d = d0;
    if (d0.size() > 2 && d0[0] == 0x1F && d0[1] == 0x8B) {
        d.clear();
        z_stream z{};
        if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK) return -1;
        z.next_in = const_cast<Bytef*>(d0.data());
        z.avail_in = uInt(d0.size());
        uint8_t buf[65536];
        int r;
        do {
            z.next_out = buf; z.avail_out = sizeof buf;
            r = inflate(&z, Z_NO_FLUSH);
            d.insert(d.end(), buf, buf + (sizeof buf - z.avail_out));
        } while (r == Z_OK && d.size() < (1u << 20));
        inflateEnd(&z);
    }
    size_t p = 12;
    while (p + 6 <= d.size()) {
        int id = d[p] | d[p + 1] << 8;
        uint32_t n = uint32_t(d[p + 2]) | uint32_t(d[p + 3]) << 8 | uint32_t(d[p + 4]) << 16 | uint32_t(d[p + 5]) << 24;
        if (id == 0x0005 && n >= 1 && p + 6 < d.size()) return d[p + 6] & 0x0F;
        if (id >= 0x0100 || n > 0x7FFFFFFF) break;
        p += 6 + n;
    }
    return -1;
}

// A Sorcerer .BIN program: 7 bytes, its name, 1Ah, then where it starts and ends, which its length must agree with.
bool isSorcererProgram(const Bytes& d) {
    size_t i = 7;
    while (i < d.size() && i < 40 && d[i] != 0x1A) i++;
    if (i + 8 > d.size() || i >= 40) return false;
    int from = d[i + 3] | d[i + 4] << 8, to = d[i + 5] | d[i + 6] << 8, n = int(d.size() - i) - 7;
    return to >= from && to - from <= n && to - from >= n - 128;
}

int loadAddress(const Bytes& d) { return d.size() >= 2 ? d[0] | d[1] << 8 : -1; }

// Load address of the first program on a .D64 disk (-1 if unknown).
int firstFileAddress(const Bytes& d) {
    auto off = [](int t, int s) {
        int o = 0;
        for (int x = 1; x < t; x++) o += x <= 17 ? 21 : x <= 24 ? 19 : x <= 30 ? 18 : 17;
        return size_t(o + s) * 256;
    };
    if (d.size() < 174848) return -1;
    size_t dir = off(18, 1);
    for (int e = 0; e < 8; e++) {
        size_t ent = dir + size_t(e) * 32;
        if ((d[ent + 2] & 7) != 2) continue;
        int t = d[ent + 3], s = d[ent + 4];
        if (t == 0 || t > 40) return -1;
        size_t o = off(t, s);
        if (o + 4 > d.size()) return -1;
        return d[o + 2] | d[o + 3] << 8;
    }
    return -1;
}

const char* byType(const std::string& ext) {
    for (const GenProfile* p = GEN_PROFILES; p->family; p++)
        for (const char* const* t = p->fileTypes; *t; t++) if (ext == *t) return p->family;
    return nullptr;
}

}  // namespace

const char* detectFamily(const std::string& ext, const std::vector<uint8_t>& d, const std::string& hint) {
    auto is = [&](const char* f) { return hint == f; };
    const char* cbm = (is("vic20") || is("plus4") || is("c128") || is("pet")) ? hint.c_str() : "c64";
    auto h = [&]() { return hint.c_str(); };

    if (ext == "sna") return starts(d, "MV - SNA") ? "cpc" : "spectrum";
    if (ext == "rpk") return "ti99";
    if (ext == "vdk") return "dragon";
    if (ext == "jv1" || ext == "jv3") return "trs80";
#ifdef KB_RETROBEEB
    // (of RetroBeeb's computers, only the Atom has these)
    if (ext == "dsk" || ext == "tap") return "atom";
#endif
    if (ext == "dsk") {
        if (is("sorcerer") || (d.size() == 332640 && !isCpcDsk(d))) return "sorcerer";    // 77 tracks of 16 sectors of 270 bytes
        if (is("newbrain")) return h();
        if (is("pcw") || isPcwBootDisk(d)) return "pcw";                // a PCW start-up disc, as on Android
        if (is("msx") || is("atom") || is("apricot") || is("ti99") || is("dragon") || is("coco") || is("trs80") || is("oric") || is("newbrain")) return h();
        // an Altair disc: 77 tracks of 32 sectors of 137 bytes, or the minidisk's 35 of 16 (give or take 4K)
        auto near = [&](size_t n) { return d.size() + 4096 >= n && d.size() <= n + 4096; };
        if (is("altair") || (!isCpcDsk(d) && (near(337568) || near(76720)))) return "altair";
        if (isOricDisk(d)) return "oric";
        if (isTiDisk(d)) return "ti99";
        if (starts(d, "ACT Apricot disk image")) return "apricot";
        if (isCpcDsk(d) && (is("spectrum") || (!is("cpc") && isPlus3Disk(d)))) return "spectrum";
        if (is("mac") || isMacDisk(d)) return "mac";
        if ((is("pc1512") || is("pc1640"))) return h();
        if (is("pc") || isPcDisk(d)) return "pc";
        if (starts(d, "MV - CPC") || starts(d, "EXTENDED")) return "cpc";
        if (d.size() == 143360 || d.size() == 232960) return is("apple2gs") ? "apple2gs" : "apple2";
        return "cpc";
    }
    if (ext == "2mg" || ext == "2img" || ext == "hdv") return is("apple2") && isApple2HardDisk(ext, d.size()) ? "apple2" : "apple2gs";
    if (ext == "po") {
        if (is("apple2") && isApple2HardDisk(ext, d.size())) return "apple2";
        return is("apple2gs") || isIigsVolume(ext, d.size()) ? "apple2gs" : "apple2";
    }
    if (ext == "do" || ext == "woz") return is("apple2gs") ? "apple2gs" : "apple2";
    if (ext == "atm" || ext == "40t" || ext == "atd") return "atom";
    if (ext == "ssd" && !is("electron") && (is("acornsys") || isAcornSystemDisc(d))) return "acornsys";
    if (ext == "ssd" || ext == "dsd") return is("electron") ? "electron" : "bbc";
    if (ext == "t42") return "bbc";
#ifdef KB_RETROBEEB
    // RetroBeeb has no Archimedes or Amiga: ADFS discs are the BBC's (or the Electron's)
    if (ext == "adf" || ext == "adl") return is("electron") ? "electron" : "bbc";
#endif
    if (ext == "adf") {
        if (is("electron")) return "electron";
        if (is("bbc")) return "bbc";
        if (is("archimedes") || (!is("amiga") && isArchimedesDisk(d.size()))) return "archimedes";
        return "amiga";
    }
    if (ext == "adl") return is("electron") ? "electron" : is("bbc") ? "bbc" : "archimedes";
    if (ext == "ldf") return "lynx";
    if (ext == "nbt") return "newbrain";
    if (ext == "hex") return is("sol20") ? "sol20" : "altair";
    if (ext == "nsi") return is("altair") ? "altair" : "sol20";      // North Star discs
    if (ext == "svh" || (ext == "raw" && Helios::isRaw(d.data(), d.size()))) return "sol20";     // Helios discs
    if ((ext == "bas" || ext == "dat") && (is("newbrain") || isNewBrainTape(d))) return "newbrain";
    if (ext == "tap") {
        // A tape that says what it is first, then the computer that's selected.
        bool c64raw = starts(d, "C64-TAPE-RAW");
        if (!c64raw) {
            if (isSpectrumTap(d, true)) return "spectrum";
            if (is("lynx") || is("altair") || is("atom")) return h();
            if (is("spectrum") && isSpectrumTap(d, false)) return "spectrum";
            if (d.size() > 1 && d[0] == 0x16 && d[1] == 0x16) return "oric";
            if (isLynxTap(d)) return "lynx";
            if (S100::isMitsTape(d.data(), d.size())) return "altair";
            if (is("spectrum") || is("oric")) return h();
            return !d.empty() && d[0] == 0x16 && !isSpectrumTap(d, false) ? "oric" : "spectrum";
        }
        if (is("pet")) return "pet";
        if (u8(d, 13) == 1) return "vic20";
        if (u8(d, 13) == 3) return "pet";
        return cbm;
    }
    if (ext == "p00" || ext == "t64") return cbm;
    if (ext == "prg") {
        if (is("plus4") || is("c128") || is("pet")) return h();
        switch (loadAddress(d)) {
            case 0x1C01: return "c128";
            case 0x0801: return "c64";
            case 0x1001: case 0x0401: case 0x1201: case 0xA000: return "vic20";
            default: return cbm;
        }
    }
    if (ext == "d80" || ext == "d82") return "pet";
    if (ext == "d64") {
        if (is("plus4") || is("c128") || is("pet")) return h();
        switch (firstFileAddress(d)) {
            case 0x1C01: return "c128";
            case 0x0801: return "c64";
            case 0x1001: case 0x0401: case 0x1201: return "vic20";
            default: return cbm;
        }
    }
    if (ext == "nib") return is("apple2") || is("apple2gs") ? h() : cbm;
    if (ext == "g64") return cbm;
    // the Osborne and Kaypro floppies are told apart only by the machine already chosen
    if ((ext == "td0" || ext == "img" || ext == "imd") && (is("osborne1") || is("osbexec") || is("kaypro"))) return h();
    if ((ext == "td0" || ext == "imd" || ext == "dsk") && is("newbrain")) return "newbrain";
    if ((ext == "td0" || ext == "imd") && is("pcw")) return "pcw";
    if (ext == "td0") return "rainbow";
    if (ext == "toast" || ext == "cdr") return "imac";
    if (ext == "iso" || ext == "cue") return is("pentium") ? "pentium" : is("imac") ? "imac" : "pc486";
    if ((ext == "img" || ext == "hdd" || ext == "hda") && is("imac")) return h();
    if ((ext == "img" || ext == "ima" || ext == "vfd" || ext == "flp" || ext == "hdd" || ext == "vhd" || ext == "hdf") && (is("pc486") || is("pentium"))) return h();
    // RM: the Nimbus's MS-DOS discs carry "RML" as the boot sector's OEM name (after a .FLP header)
    if (ext == "img" || ext == "flp") {
        size_t o = (d.size() > 13 && d[0] == 'P' && d[1] == 'C' && d[2] == 'M') ? 13 : 0;
        if (is("nimbus") || (d.size() > o + 600 && d[o + 3] == 'R' && d[o + 4] == 'M' && d[o + 5] == 'L')) return "nimbus";
    }
    if ((ext == "img" || ext == "imd") && (is("rm380z") || is("rm480z"))) return h();

    if (ext == "img" || ext == "ima") {
        if (ext == "img" && is("rainbow")) return "rainbow";
        if (ext == "img" && (is("c900") || isC900Disc(d.size()))) return "c900";
        if (ext == "img" && (is("m20") || d.size() == 286720 || d.size() == 284672 || d.size() == 9123840)) return "m20";
        if (ext == "img" && (is("triplex") || isTriplexDisk(d))) return "triplex";
        if (ext == "img" && (is("plexus") || isPlexusDisk(d))) return "plexus";
        if ((is("victor9k") || is("apricot")) && ext == "img") return h();
        return is("mac") || isMacDisk(d) || isMacHardDisk(ext, d) ? "mac" : "pc";
    }
    if (ext == "hda") return "mac";
    if (ext == "hd") return "atarist";
    if (ext == "image" || ext == "dc42" || ext == "dc4" || ext == "diskcopy" || ext == "dc")
        return is("lisa") || (!is("mac") && isLisaDisk(d)) ? "lisa" : "mac";
    if (ext == "hdd" && (is("c900") || d.size() == 21307392)) return "c900";
    if (ext == "hdd" && (is("m20") || d.size() == 9123840)) return "m20";
    if (ext == "hdd") return is("victor9k") || is("apricot") || (is("pc1512") || is("pc1640")) ? h() : "pc";
    if (ext == "hdf") {
        if (is("amiga") || (!is("archimedes") && !is("pc") && isAmigaHardFile(d))) return "amiga";
        if (is("archimedes") || (!is("pc") && isArchimedesHardDisc(d))) return "archimedes";
        return "pc";
    }
    if (ext == "imd") {
        if (is("triplex")) return "triplex";
        if (is("rainbow")) return "rainbow";
        // An Acorn disc: its first track has 10 or 16 sectors of 256 bytes (DFS or ADFS).
        size_t p = 0;
        while (p < d.size() && d[p] != 0x1A) p++;
        p++;
        bool acorn = p + 5 <= d.size() && d[p + 4] == 1 && (d[p + 3] == 10 || d[p + 3] == 16);
        // the Rainbow's RX50: 80 tracks of 10 sectors of 512 bytes (the Kaypro's have 40)
        bool rx50 = p + 5 <= d.size() && d[p + 4] == 2 && d[p + 3] == 10 && d.size() > 300000;
        if (rx50 && !is("bbc") && !is("max80")) return "rainbow";
        return is("bbc") || acorn ? "bbc" : "max80";
    }
    if (ext == "dmk") return "max80";
    if (ext == "cas") {
        if (is("msx") || (d.size() >= 4 && d[0] == 0x1F && d[1] == 0xA6 && d[2] == 0xDE && d[3] == 0xBA)) return "msx";
        if (is("dragon") || is("coco") || is("atari") || is("trs80")) return h();
        if (starts(d, "FUJI")) return "atari";
        return isTrs80Tape(d) ? "trs80" : "dragon";
    }
    if (ext == "rom") {
        if (is("dragon") || is("coco") || is("msx") || is("sorcerer")) return h();
        return d.size() >= 2 && d[0] == 'A' && d[1] == 'B' ? "msx" : "atari";
    }
    if (ext == "ccc") return is("coco") ? "coco" : "dragon";
    if (ext == "uef") {
        if (is("electron") || is("bbc") || is("atom")) return h();
        switch (uefTarget(d)) { case 1: return "electron"; case 4: return "atom"; default: return "bbc"; }
    }
    if (ext == "crt") return d.size() >= 16 && starts(d, "C64 CARTRIDGE") ? "c64" : "vic20";
    if (ext == "bin" && (isC900Disc(d.size()) || (is("c900") && d.size() > 131072))) return "c900";
    if (ext == "bin") return is("ti99") || is("altair") ? hint.c_str() : is("sorcerer") || isSorcererProgram(d) ? "sorcerer" : byType(ext);
    return byType(ext);
}

bool isPcw9512Disk(const std::vector<uint8_t>& d) { return pcwBootSum(d) == 0x01; }
