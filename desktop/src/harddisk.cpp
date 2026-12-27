// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "harddisk.h"
#include "machines/amiga/amiga.h"
#include "machines/apple2gs/apple2gs.h"
#include "machines/archimedes/archimedes.h"
#include "machines/lisa/lisa.h"
#include "machines/pc/pcdisk.h"
#include <zlib.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#include <io.h>
#endif

namespace {

using Bytes = std::vector<uint8_t>;
using Asset = std::function<Bytes(const std::string&)>;

bool writeAll(const std::string& path, const Bytes& d) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(d.data(), 1, d.size(), f) == d.size();
    return fclose(f) == 0 && ok;
}

// A sparse file of `size` bytes with `head` at the start.
bool writeSparse(const std::string& path, uint64_t size, const std::vector<std::pair<uint64_t, Bytes>>& parts) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
#ifdef _WIN32
    DWORD got = 0;                      // NTFS leaves the empty parts out if it's asked to
    DeviceIoControl(HANDLE(_get_osfhandle(_fileno(f))), FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &got, nullptr);
    auto seek = [f](uint64_t at) { return _fseeki64(f, int64_t(at), SEEK_SET) == 0; };
#else
    auto seek = [f](uint64_t at) { return fseeko(f, off_t(at), SEEK_SET) == 0; };
#endif
    bool ok = true;
    for (auto& [off, d] : parts) ok = ok && seek(off) && fwrite(d.data(), 1, d.size(), f) == d.size();
    ok = ok && seek(size - 1) && fputc(0, f) != EOF;
    return fclose(f) == 0 && ok;
}

const char* PC_AUTOEXEC = "@ECHO OFF\r\nPROMPT $P$G\r\nPATH C:\\;A:\\\r\nCTMOUSE >NUL\r\n";

// DOS from the app's FreeDOS floppy, plus CONFIG.SYS and AUTOEXEC.BAT.
std::vector<pcdisk::File> freedosFiles(const Bytes& floppy, const char* config, const std::string& autoexec) {
    std::vector<pcdisk::File> sys, files;
    pcdisk::listFiles(floppy, sys, true);
    for (auto& s : sys) if (s.path != "AUTOEXEC.BAT" && (!config || s.path != "CONFIG.SYS")) files.push_back(std::move(s));
    if (config) files.push_back({"CONFIG.SYS", Bytes(config, config + strlen(config))});
    files.push_back({"AUTOEXEC.BAT", Bytes(autoexec.begin(), autoexec.end())});
    return files;
}

// An empty disk with a PC partition table and one FAT16 partition (EmuTOS and
// PCs use it as it is): FatHardDisk.kt.
bool fat16Disk(const std::string& path, int megabytes) {
    int total = megabytes * 2048;
    int start = total > 65536 ? 2048 : 63;
    int psecs = total - start, spc = 4;
    while (psecs / spc > 65524) spc *= 2;
    int rootEntries = 512, rootSecs = rootEntries * 32 / 512, spf = 1;
    while (true) {
        int clusters = (psecs - 1 - 2 * spf - rootSecs) / spc;
        if (spf * 512 >= (clusters + 2) * 2) break;
        spf++;
    }
    Bytes mbr(512), bs(512);
    auto le16 = [](Bytes& b, int o, int v) { b[size_t(o)] = uint8_t(v); b[size_t(o) + 1] = uint8_t(v >> 8); };
    auto le32 = [&](Bytes& b, int o, uint32_t v) { le16(b, o, int(v & 0xFFFF)); le16(b, o + 2, int(v >> 16)); };
    mbr[447] = 1; mbr[448] = 1; mbr[450] = psecs > 65535 ? 0x06 : 0x04;
    mbr[451] = 0xFE; mbr[452] = 0xFF; mbr[453] = 0xFF;
    le32(mbr, 454, uint32_t(start)); le32(mbr, 458, uint32_t(psecs));
    mbr[510] = 0x55; mbr[511] = 0xAA;
    bs[0] = 0xEB; bs[1] = 0x3C; bs[2] = 0x90;
    memcpy(&bs[3], "KILOBYTE", 8);
    le16(bs, 11, 512); bs[13] = uint8_t(spc); le16(bs, 14, 1); bs[16] = 2; le16(bs, 17, rootEntries);
    le16(bs, 19, psecs < 65536 ? psecs : 0); bs[21] = 0xF8; le16(bs, 22, spf);
    le16(bs, 24, 32); le16(bs, 26, 64); le32(bs, 28, uint32_t(start)); le32(bs, 32, psecs >= 65536 ? uint32_t(psecs) : 0);
    bs[36] = 0x80; bs[38] = 0x29; le32(bs, 39, 0x4B44554F);
    memcpy(&bs[43], "NO NAME    FAT16   ", 19);
    bs[510] = 0x55; bs[511] = 0xAA;
    Bytes fat = {0xF8, 0xFF, 0xFF, 0xFF};
    return writeSparse(path, uint64_t(total) * 512, {{0, mbr}, {uint64_t(start) * 512, bs},
        {uint64_t(start + 1) * 512, fat}, {uint64_t(start + 1 + spf) * 512, fat}});
}

// A Mac SCSI disk: Apple's partition map, the SCSI driver and an empty HFS
// partition the Mac offers to initialise (MacHardDisk.kt).
bool macDisk(const std::string& path, int megabytes, const Bytes& driver) {
    const int DRIVER_START = 64, DRIVER_BLOCKS = 32, VOLUME_START = DRIVER_START + DRIVER_BLOCKS, DRIVER_BYTES = 9392, DRIVER_SUM = 0xF624;
    int blocks = megabytes * 2048;
    Bytes h(size_t(VOLUME_START) * 512);
    auto put16 = [&](int o, int v) { h[size_t(o)] = uint8_t(v >> 8); h[size_t(o) + 1] = uint8_t(v); };
    auto put32 = [&](int o, uint32_t v) { put16(o, int(v >> 16)); put16(o + 2, int(v & 0xFFFF)); };
    auto putStr = [&](int o, const char* s) { memcpy(&h[size_t(o)], s, strlen(s)); };
    put16(0, 0x4552); put16(2, 512); put32(4, uint32_t(blocks)); put16(8, 1); put16(10, 1);
    put16(16, 1); put32(18, DRIVER_START); put16(22, (DRIVER_BYTES + 511) / 512); put16(24, 1);
    auto entry = [&](int i, int start, int count, const char* name, const char* type, int flags) {
        int o = 512 * (1 + i);
        put16(o, 0x504D); put32(o + 4, 3); put32(o + 8, uint32_t(start)); put32(o + 12, uint32_t(count));
        putStr(o + 16, name); putStr(o + 48, type); put32(o + 80, 0); put32(o + 84, uint32_t(count)); put32(o + 88, uint32_t(flags));
    };
    entry(0, VOLUME_START, blocks - VOLUME_START, "MacOS", "Apple_HFS", 0x37);
    entry(1, 1, 63, "Apple", "Apple_partition_map", 0);
    entry(2, DRIVER_START, DRIVER_BLOCKS, "Macintosh", "Apple_Driver43", 0);
    int d = 512 * 3;
    put32(d + 92, 0); put32(d + 96, DRIVER_BYTES); put32(d + 116, DRIVER_SUM); putStr(d + 120, "68000");
    put32(d + 136, 0x00010600); put32(d + 140, 0); put32(d + 144, 1); put32(d + 148, 0x00070000);
    memcpy(&h[size_t(DRIVER_START) * 512], driver.data(), std::min(driver.size(), size_t(DRIVER_BLOCKS) * 512));
    return writeSparse(path, uint64_t(blocks) * 512, {{0, h}});
}

// An old-map ADFS free space map and root directory (BlankDisks.adfsMap).
int adfsSum(const Bytes& b, int o) {
    int total = 255;
    for (int i = 254; i >= 0; i--) { if (total > 255) total = (total + 1) & 255; total += b[size_t(o + i)]; }
    return total & 255;
}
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

HardDiskNew sized(const std::string& label, const std::string& ext, std::function<bool(const std::string&, const std::string&, Asset, std::string&)> f) {
    HardDiskNew n; n.label = label; n.ext = ext; n.make = std::move(f); return n;
}

std::map<std::string, HardDiskKind> build() {
    std::map<std::string, HardDiskKind> k;

    HardDiskKind pc{"Hard disk (C:)", {"hdd", "vhd", "img", "ima"}, {}, "FreeDOS starts from it"};
    for (int mb : {10, 20, 32, 64, 128})
        pc.news.push_back(sized(std::to_string(mb) + " MB with FreeDOS", "hdd", [mb](const std::string& p, const std::string&, Asset a, std::string& err) {
            Bytes fd = a("pc-freedos.img");
            if (fd.empty()) { err = "The FreeDOS disk isn't in this version"; return false; }
            Bytes img = pcdisk::makeHardDisk(mb, freedosFiles(fd, nullptr, PC_AUTOEXEC), "KILOBYTE", err);
            return !img.empty() && writeAll(p, img);
        }));
    k["pc"] = pc;

    // The 486 and Pentium PCs: the same but for the sizes of the blank ones.
    for (const char* fam : {"pc486", "pentium"}) {
        const bool pentium = !strcmp(fam, "pentium");
        HardDiskKind pc486{"Hard disk (IDE)", {"img", "hdd", "vhd"}, {}, "FreeDOS starts from it"};
        for (int mb : {64, 128, 256, 500})
            pc486.news.push_back(sized(std::to_string(mb) + " MB with FreeDOS", "img", [mb](const std::string& p, const std::string&, Asset a, std::string& err) {
                Bytes fd = a("pc-freedos.img");
                if (fd.empty()) { err = "The FreeDOS disk isn't in this version"; return false; }
                const char* config = "SWITCHES=/F\r\nIDLEHALT=1\r\nSHELL=COMMAND.COM /E:1024 /P\r\nFILES=40\r\nBUFFERS=20\r\nLASTDRIVE=Z\r\n";
                Bytes img = pcdisk::makeHardDisk(mb, freedosFiles(fd, config, std::string(PC_AUTOEXEC) + "SET BLASTER=A220 I5 D1 H5 T6\r\n"), "KILOBYTE", err);
                return !img.empty() && writeAll(p, img);
            }));
        for (int mb : pentium ? std::vector<int>{2000, 4000, 8000} : std::vector<int>{256, 500, 1000, 2000}) {
            HardDiskNew n = sized((mb >= 1000 ? std::to_string(mb / 1000) + " GB" : std::to_string(mb) + " MB") + " blank (install from a CD)", "img",
                [mb](const std::string& p, const std::string&, Asset, std::string&) { return writeSparse(p, uint64_t(mb) << 20, {}); });
            n.bootsFromCd = true;
            pc486.news.push_back(n);
        }
        k[fam] = pc486;
    }

    // The iMac: Drive Setup, on every Mac OS CD, prepares a blank one.
    HardDiskKind imac{"Hard disk (ATA)", {"img", "hdd", "hda"}, {}, "start from a Mac OS CD and prepare it with Drive Setup"};
    for (int gb : {2, 4, 8}) {
        HardDiskNew n = sized(std::to_string(gb) + " GB blank (install from a CD)", "img",
            [gb](const std::string& p, const std::string&, Asset, std::string&) { return writeSparse(p, uint64_t(gb) * 1000 << 20, {}); });
        n.bootsFromCd = true;
        imac.news.push_back(n);
    }
    k["imac"] = imac;

    HardDiskKind apricot{"Winchester disk", {"hdd"}, {}, "FORMAT /S or COPY puts MS-DOS on it"};
    for (int cyl : {306, 612}) {
        apricot.news.push_back(sized(cyl == 306 ? "10 MB" : "20 MB", "hdd", [cyl](const std::string& p, const std::string&, Asset a, std::string& err) {
            Bytes labels = a("apricot-hd-labels.bin");
            if (labels.size() < 1024) { err = "The disk labels aren't in this version"; return false; }
            Bytes head(32 * 512);
            memcpy(head.data(), labels.data() + (cyl > 306 ? 512 : 0), 512);
            for (int fat : {16, 24}) { head[size_t(fat) * 512] = 0xF9; head[size_t(fat) * 512 + 1] = 0xFF; head[size_t(fat) * 512 + 2] = 0xFF; }
            return writeSparse(p, uint64_t(cyl) * 4 * 16 * 512, {{0, head}});
        }));
    }
    k["apricot"] = apricot;

    HardDiskKind bbc{"Winchester (ADFS :0)", {"dat"}, {}, "type *ADFS"};
    for (int mb : {20, 40, 60})
        bbc.news.push_back(sized(std::to_string(mb) + " MB", "dat", [mb](const std::string& p, const std::string&, Asset, std::string&) {
            int secs = mb * 4096 / 132 * 132;
            return writeSparse(p, uint64_t(secs) * 256, {{0, adfsMap(secs)}});
        }));
    k["bbc"] = bbc;

    HardDiskKind arc{"Hard disc (:4)", {"hdf"}, {}, "it's drive :4"};
    for (int mb : {20, 40, 64})
        arc.news.push_back(sized(std::to_string(mb) + " MB", "hdf", [mb](const std::string& p, const std::string& name, Asset, std::string&) {
            return writeAll(p, Archimedes::makeHardDisc(mb, name));
        }));
    k["archimedes"] = arc;

    HardDiskKind amiga{"Hard disk (IDE)", {"hdf"}, {}, "it's DH0:"};
    for (int mb : {50, 100, 250})
        amiga.news.push_back(sized(std::to_string(mb) + " MB", "hdf", [mb](const std::string& p, const std::string& name, Asset, std::string&) {
            return writeAll(p, Amiga::makeHardDisk(mb, name));
        }));
    k["amiga"] = amiga;
    // the A500's: in the old file system, the only one Kickstart 1.3 has
    HardDiskKind a500{"Hard disk (add-on)", {"hdf"}, {}, "it's DH0:, ready to copy Workbench on to"};
    for (int mb : {20, 50, 100})
        a500.news.push_back(sized(std::to_string(mb) + " MB", "hdf", [mb](const std::string& p, const std::string& name, Asset, std::string&) {
            return writeAll(p, Amiga::makeHardDisk(mb, name, true));
        }));
    k["amiga500"] = a500;

    HardDiskKind a2{"Hard disk (slot 7)", {"hdv", "po", "2mg"}, {}, "an empty ProDOS volume"};
    for (int mb : {8, 16, 32})
        a2.news.push_back(sized(std::to_string(mb) + " MB ProDOS volume", "hdv", [mb](const std::string& p, const std::string& name, Asset, std::string&) {
            return writeAll(p, AppleIIgs::makeHardDisk(mb, name));
        }));
    k["apple2"] = a2;
    HardDiskKind gs = a2;
    gs.drive = "Hard disk (SmartPort)";
    gs.exts = {"po", "2mg", "hdv"};
    k["apple2gs"] = gs;

    HardDiskKind st{"Hard disk (ACSI)", {"hd"}, {}, "an empty FAT16 disk: EmuTOS uses it as it is"};
    for (int mb : {32, 128, 256})
        st.news.push_back(sized(std::to_string(mb) + " MB (FAT16)", "hd", [mb](const std::string& p, const std::string&, Asset, std::string&) { return fat16Disk(p, mb); }));
    k["atarist"] = st;

    HardDiskKind mac{"Hard disk (SCSI)", {"hda", "img"}, {}, "when the Mac asks, initialise it"};
    for (int mb : {20, 40, 80})
        mac.news.push_back(sized(std::to_string(mb) + " MB", "hda", [mb](const std::string& p, const std::string&, Asset a, std::string& err) {
            Bytes driver = a("mac-scsi-driver.bin");
            if (driver.empty()) { err = "The Mac SCSI driver isn't in this version"; return false; }
            return macDisk(p, mb, driver);
        }));
    k["mac"] = mac;

    HardDiskKind lisa{"Hard disk (ProFile)", {"dc42", "image"}, {}, "a blank ProFile"};
    lisa.news.push_back(sized("Blank ProFile (10 MB)", "dc42", [](const std::string& p, const std::string&, Asset, std::string&) {
        return writeAll(p, Lisa::makeHardDisk(19456));
    }));
    k["lisa"] = lisa;

    HardDiskKind c900{"Hard disc", {"hdd", "img", "bin"}, {}, "Coherent starts from it"};
    // Michal Pleban's continuation of Commodore's Coherent (BSD licence)
    c900.news.push_back(sized("20 MB with OpenCoherent (log in as root)", "hdd", [](const std::string& p, const std::string&, Asset a, std::string& err) {
        Bytes z = a("disks/c900-opencoherent.imz"), img(21307392);
        z_stream s{};
        if (z.empty() || inflateInit2(&s, 16 + MAX_WBITS) != Z_OK) { err = "OpenCoherent isn't in this version"; return false; }
        s.next_in = z.data(); s.avail_in = uInt(z.size());
        s.next_out = img.data(); s.avail_out = uInt(img.size());
        int r = inflate(&s, Z_FINISH);
        inflateEnd(&s);
        if (r != Z_STREAM_END || s.avail_out) { err = "OpenCoherent's disc is damaged"; return false; }
        return writeAll(p, img);
    }));
    c900.news.push_back(sized("20 MB (blank)", "hdd", [](const std::string& p, const std::string&, Asset, std::string&) { return writeSparse(p, 21307392, {}); }));
    k["c900"] = c900;
    HardDiskKind m20{"Hard disc", {"hdd", "img"}, {}, "drive C in CP/M-8000"};
    m20.news.push_back(sized("9 MB, ready for CP/M", "hdd", [](const std::string& p, const std::string&, Asset, std::string&) { return writeAll(p, Bytes(9123840, 0xE5)); }));
    k["m20"] = m20;
    k["triplex"] = HardDiskKind{"Hard disc", {"img"}, {}, "Unix starts from it"};
    k["plexus"] = HardDiskKind{"Hard disk", {"img"}, {}, ""};
    return k;
}

}  // namespace

const HardDiskKind* hardDiskKind(const std::string& family, int model) {
    static const std::map<std::string, HardDiskKind> kinds = build();
    if (family == "amiga" && model != 1200) return &kinds.at("amiga500");      // a board, not the A1200's IDE port
    if (family == "mac" && model != 1) return nullptr;          // the Plus has the SCSI port
    if (family == "apple2" && model == 7) return nullptr;       // not the //c
    auto it = kinds.find(family);
    return it == kinds.end() ? nullptr : &it->second;
}
