// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Which computer a file is for: the same rules as Machines.forFile in the
// Android app (Machines.kt). `hint` is the running computer's family, which
// decides what the file itself can't.
#include "detect.h"
#include "profiles.h"
#include <cstring>
#include <set>
#include <zlib.h>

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
bool isPlus3Disk(const Bytes& d) { if (!isCpcDsk(d)) return false; int r = u8(d, 0x11A); return r >= 1 && r <= 9; }
bool isTiDisk(const Bytes& d) { return d.size() >= 92160 && d.size() % 256 == 0 && starts(d, "DSK", 0x0D); }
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
    if (ext == "dsk") {
        if (is("msx") || is("atom") || is("apricot") || is("ti99") || is("dragon") || is("coco") || is("trs80") || is("oric")) return h();
        if (isOricDisk(d)) return "oric";
        if (isTiDisk(d)) return "ti99";
        if (starts(d, "ACT Apricot disk image")) return "apricot";
        if (isCpcDsk(d) && (is("spectrum") || (!is("cpc") && isPlus3Disk(d)))) return "spectrum";
        if (is("mac") || isMacDisk(d)) return "mac";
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
    if (ext == "ssd" || ext == "dsd") return is("electron") ? "electron" : "bbc";
    if (ext == "adf") {
        if (is("electron")) return "electron";
        if (is("archimedes") || (!is("amiga") && isArchimedesDisk(d.size()))) return "archimedes";
        return "amiga";
    }
    if (ext == "adl") return is("electron") ? "electron" : "archimedes";
    if (ext == "tap") {
        if (is("atom")) return "atom";
        bool c64raw = starts(d, "C64-TAPE-RAW");
        if (!d.empty() && d[0] == 0x16 && !c64raw) return "oric";
        if (!c64raw) return "spectrum";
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
    if (ext == "td0") return "rainbow";
    if (ext == "iso" || ext == "cue") return "pc486";
    if ((ext == "img" || ext == "ima" || ext == "vfd" || ext == "flp" || ext == "hdd" || ext == "vhd" || ext == "hdf") && is("pc486")) return "pc486";

    if (ext == "img" || ext == "ima") {
        if (ext == "img" && is("rainbow")) return "rainbow";
        if (ext == "img" && (is("plexus") || isPlexusDisk(d))) return "plexus";
        if ((is("victor9k") || is("apricot")) && ext == "img") return h();
        return is("mac") || isMacDisk(d) || isMacHardDisk(ext, d) ? "mac" : "pc";
    }
    if (ext == "hda") return "mac";
    if (ext == "hd") return "atarist";
    if (ext == "image" || ext == "dc42" || ext == "dc4" || ext == "diskcopy" || ext == "dc")
        return is("lisa") || (!is("mac") && isLisaDisk(d)) ? "lisa" : "mac";
    if (ext == "hdd") return is("victor9k") || is("apricot") ? h() : "pc";
    if (ext == "hdf") {
        if (is("amiga") || (!is("archimedes") && !is("pc") && isAmigaHardFile(d))) return "amiga";
        if (is("archimedes") || (!is("pc") && isArchimedesHardDisc(d))) return "archimedes";
        return "pc";
    }
    if (ext == "imd") return is("rainbow") ? "rainbow" : "max80";
    if (ext == "dmk") return "max80";
    if (ext == "cas") {
        if (is("msx") || (d.size() >= 4 && d[0] == 0x1F && d[1] == 0xA6 && d[2] == 0xDE && d[3] == 0xBA)) return "msx";
        if (is("dragon") || is("coco") || is("atari") || is("trs80")) return h();
        if (starts(d, "FUJI")) return "atari";
        return isTrs80Tape(d) ? "trs80" : "dragon";
    }
    if (ext == "rom") {
        if (is("dragon") || is("coco") || is("msx")) return h();
        return d.size() >= 2 && d[0] == 'A' && d[1] == 'B' ? "msx" : "atari";
    }
    if (ext == "ccc") return is("coco") ? "coco" : "dragon";
    if (ext == "uef") {
        if (is("electron") || is("bbc") || is("atom")) return h();
        switch (uefTarget(d)) { case 1: return "electron"; case 4: return "atom"; default: return "bbc"; }
    }
    if (ext == "crt") return d.size() >= 16 && starts(d, "C64 CARTRIDGE") ? "c64" : "vic20";
    if (ext == "bin") return is("ti99") ? "ti99" : byType(ext);
    return byType(ext);
}
