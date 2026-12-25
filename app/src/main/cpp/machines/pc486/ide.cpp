// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// IDE controller: ATA hard disks and ATAPI CD-ROM drives.
#include "ide.h"
#include <cstdio>
#include <cctype>
#include <algorithm>
#if defined(_WIN32) || defined(__SWITCH__) || defined(__vita__)
#define NO_MAPPING 1        // no memory-mapped files on Windows (here) or the consoles
#else
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#endif

// ---------------------------------------------------------------- DiskImage

static bool seekTo(FILE* f, uint64_t at) {
#ifdef _WIN32
    return _fseeki64(f, int64_t(at), SEEK_SET) == 0;
#else
    return fseeko(f, off_t(at), SEEK_SET) == 0;
#endif
}

bool DiskImage::open(const std::string& p, bool rw) {
    close();
#ifndef NO_MAPPING
    int d = ::open(p.c_str(), rw ? O_RDWR : O_RDONLY);
    if (d < 0 && rw) { d = ::open(p.c_str(), O_RDONLY); rw = false; }
    if (d < 0) return false;
    struct stat st;
    if (fstat(d, &st) != 0 || st.st_size <= 0) { ::close(d); return false; }
    if (uint64_t(st.st_size) <= SIZE_MAX) {
        void* m = mmap(nullptr, size_t(st.st_size), rw ? (PROT_READ | PROT_WRITE) : PROT_READ, MAP_SHARED, d, 0);
        if (m != MAP_FAILED) { data = static_cast<uint8_t*>(m); mapped = true; fd = d; size = uint64_t(st.st_size); }
    }
    if (!mapped) ::close(d);
#endif
    if (!mapped) {
        file = fopen(p.c_str(), rw ? "r+b" : "rb");
        if (!file && rw) { file = fopen(p.c_str(), "rb"); rw = false; }
        if (!file) return false;
#ifdef _WIN32
        _fseeki64(file, 0, SEEK_END);
        long long len = _ftelli64(file);
#else
        fseeko(file, 0, SEEK_END);
        long long len = (long long)ftello(file);
#endif
        if (len <= 0) { fclose(file); file = nullptr; return false; }
        size = uint64_t(len);
    }
    writable = rw;
    path = p;
    dirty = false;
    return true;
}

void DiskImage::close() {
#ifndef NO_MAPPING
    if (mapped) { munmap(data, size_t(size)); ::close(fd); }
#endif
    if (file) fclose(file);
    file = nullptr; data = nullptr; size = 0; mapped = false; fd = -1; mem.clear(); dirty = false; path.clear();
}

bool DiskImage::read(uint64_t at, void* to, size_t n) const {
    if (at > size || n > size - at) return false;
    if (data) { memcpy(to, data + at, n); return true; }
    return seekTo(file, at) && fread(to, 1, n, file) == n;
}

bool DiskImage::write(uint64_t at, const void* from, size_t n) {
    if (!writable || at > size || n > size - at) return false;
    dirty = true;
    if (data) { memcpy(data + at, from, n); return true; }
    return seekTo(file, at) && fwrite(from, 1, n, file) == n;
}

bool DiskImage::clear() {
    const std::vector<uint8_t> zero(65536, 0);
    bool ok = true;
    for (uint64_t at = 0; ok && at < size; at += zero.size()) ok = write(at, zero.data(), size_t(std::min<uint64_t>(zero.size(), size - at)));
    return ok;
}

bool DiskImage::flush() {
    if (!dirty) return true;
    bool ok = false;
    if (file) ok = fflush(file) == 0;
#ifndef NO_MAPPING
    if (mapped) { msync(data, size_t(size), MS_ASYNC); ok = true; }
#endif
    if (ok) dirty = false;
    return ok;
}

// ---------------------------------------------------------------- CdImage

bool CdImage::openIso(const std::string& p) {
    clear();
    auto* f = new DiskImage();
    if (!f->open(p, false)) { delete f; return false; }
    files.push_back(f);
    Track t;
    t.sectorSize = 2048;
    // A raw image (2352-byte sectors starting with the sync pattern)?
    static const uint8_t sync[12] = { 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0 };
    uint8_t head[16];
    if (f->size >= 2352 && f->size % 2352 == 0 && f->read(0, head, 16) && memcmp(head, sync, 12) == 0) {
        t.sectorSize = 2352; t.dataOffset = head[15] == 2 ? 24 : 16;
    }
    t.length = uint32_t(f->size / t.sectorSize);
    tracks.push_back(t);
    totalSectors = t.length;
    name = p;
    return true;
}

static int msfToLba(int m, int s, int f) { return (m * 60 + s) * 75 + f; }

bool CdImage::openCue(const std::string& cuePath, std::string& err) {
    clear();
    FILE* cf = fopen(cuePath.c_str(), "rb");
    if (!cf) { err = "Can't open the CUE sheet"; return false; }
    std::string dir;
    size_t slash = cuePath.find_last_of('/');
    if (slash != std::string::npos) dir = cuePath.substr(0, slash + 1);
    char line[1024];
    int curFile = -1;
    Track* cur = nullptr;
    struct Pending { Track t; int index1 = -1; };
    std::vector<Pending> pend;
    while (fgets(line, sizeof line, cf)) {
        char* s = line;
        while (*s == ' ' || *s == '\t') s++;
        std::string l(s);
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r' || l.back() == ' ')) l.pop_back();
        std::string up = l;
        for (auto& c : up) c = char(toupper(c));
        if (up.rfind("FILE", 0) == 0) {
            size_t q1 = l.find('"'), q2 = l.rfind('"');
            std::string fn;
            if (q1 != std::string::npos && q2 > q1) fn = l.substr(q1 + 1, q2 - q1 - 1);
            else { size_t sp = l.find(' '); size_t sp2 = l.rfind(' '); fn = l.substr(sp + 1, sp2 - sp - 1); }
            auto* f = new DiskImage();
            std::string full = (fn.size() && fn[0] == '/') ? fn : dir + fn;
            if (!f->open(full, false)) {
                // Try a case-insensitive match in the same folder.
                delete f; fclose(cf); clear();
                err = "Can't open " + fn + " (put it next to the CUE sheet)";
                return false;
            }
            files.push_back(f);
            curFile = int(files.size()) - 1;
        } else if (up.rfind("TRACK", 0) == 0) {
            Pending p;
            int no = 0; char type[64] = {};
            sscanf(l.c_str() + 5, "%d %63s", &no, type);
            std::string ty(type);
            for (auto& c : ty) c = char(toupper(c));
            p.t.number = no;
            p.t.file = curFile;
            if (ty == "AUDIO") { p.t.audio = true; p.t.sectorSize = 2352; p.t.dataOffset = 0; }
            else if (ty == "MODE1/2048") { p.t.sectorSize = 2048; p.t.dataOffset = 0; }
            else if (ty == "MODE1/2352") { p.t.sectorSize = 2352; p.t.dataOffset = 16; }
            else if (ty == "MODE2/2352") { p.t.sectorSize = 2352; p.t.dataOffset = 24; }
            else if (ty == "MODE2/2336") { p.t.sectorSize = 2336; p.t.dataOffset = 8; }
            else { p.t.sectorSize = 2352; p.t.dataOffset = 16; }
            pend.push_back(p);
            cur = &pend.back().t;
        } else if (up.rfind("INDEX", 0) == 0 && !pend.empty()) {
            int idx = 0, m = 0, sec = 0, fr = 0;
            if (sscanf(l.c_str() + 5, "%d %d:%d:%d", &idx, &m, &sec, &fr) == 4 && idx == 1)
                pend.back().index1 = msfToLba(m, sec, fr);
        }
    }
    fclose(cf);
    (void)cur;
    if (pend.empty() || files.empty()) { clear(); err = "No tracks in the CUE sheet"; return false; }
    // Lay the tracks out: each file's tracks are consecutive within it.
    uint32_t discLba = 0;
    for (size_t i = 0; i < pend.size(); i++) {
        Track t = pend[i].t;
        if (t.file < 0) { clear(); err = "Bad CUE sheet"; return false; }
        uint64_t off = uint64_t(std::max(0, pend[i].index1)) * t.sectorSize;
        uint64_t end = files[t.file]->size;
        if (i + 1 < pend.size() && pend[i + 1].t.file == t.file) end = uint64_t(std::max(0, pend[i + 1].index1)) * t.sectorSize;
        if (off > end) off = end;
        t.fileOffset = off;
        t.length = uint32_t((end - off) / t.sectorSize);
        // Pregaps between files count on the disc (2 seconds before audio after data).
        if (i > 0 && pend[i - 1].t.file != t.file && t.audio) discLba += 0;
        t.start = discLba;
        discLba += t.length;
        tracks.push_back(t);
    }
    totalSectors = discLba;
    name = cuePath;
    return true;
}

const CdImage::Track* CdImage::trackFor(uint32_t lba) const {
    for (auto& t : tracks) if (lba >= t.start && lba < t.start + t.length) return &t;
    return nullptr;
}

bool CdImage::readData(uint32_t lba, uint8_t* out) const {
    const Track* t = trackFor(lba);
    if (!t || t->audio) return false;
    const DiskImage* f = files[t->file];
    uint64_t off = t->fileOffset + uint64_t(lba - t->start) * t->sectorSize + t->dataOffset;
    return f->read(off, out, 2048);
}

bool CdImage::readRaw(uint32_t lba, uint8_t* out) const {
    const Track* t = trackFor(lba);
    if (!t) return false;
    const DiskImage* f = files[t->file];
    uint64_t off = t->fileOffset + uint64_t(lba - t->start) * t->sectorSize;
    if (t->sectorSize == 2352) return f->read(off, out, 2352);
    // Build a Mode 1 sector around the 2048 bytes.
    memset(out, 0, 2352);
    static const uint8_t sync[12] = { 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0 };
    memcpy(out, sync, 12);
    uint32_t a = lba + 150;
    auto bcd = [](int v) { return uint8_t(((v / 10) << 4) | (v % 10)); };
    out[12] = bcd(int(a / 4500)); out[13] = bcd(int((a / 75) % 60)); out[14] = bcd(int(a % 75)); out[15] = 1;
    return f->read(off + t->dataOffset, out + 16, 2048);
}

// ---------------------------------------------------------------- devices

static void putString(uint16_t* w, int words, const std::string& s) {
    std::string p = s;
    p.resize(size_t(words) * 2, ' ');
    for (int i = 0; i < words; i++) w[i] = uint16_t((uint8_t(p[2 * i]) << 8) | uint8_t(p[2 * i + 1]));
}

void IdeDevice::setSignature() {
    nsect = 1; sector = 1;
    if (kind == CDROM) { lcyl = 0x14; hcyl = 0xEB; }
    else { lcyl = 0; hcyl = 0; }
    select &= 0xF0;
}

void IdeDevice::reset() {
    error = 1;
    setSignature();
    status = kind == CDROM ? 0x00 : (kind == DISK ? 0x50 : 0x00);
    bufPos = bufLen = 0; cmd = 0; remainingSectors = 0; irqPending = false; dma = DMA_NONE; atapiDma = false;
    if (kind == DISK) { curHeads = heads; curSpt = spt; }
    playing = false; paused = false;
}

void IdeDevice::identify(bool canDma) {
    uint16_t* w = reinterpret_cast<uint16_t*>(buf);
    memset(w, 0, 512);
    w[0] = 0x0040;
    w[1] = uint16_t(std::min<uint32_t>(cyls, 16383)); w[3] = uint16_t(heads); w[6] = uint16_t(spt);
    putString(w + 10, 10, "KB486HD0001");
    putString(w + 23, 4, "1.0");
    putString(w + 27, 20, model);
    w[47] = uint16_t(0x8000 | 16);
    w[49] = 0x0200;
    w[51] = 0x0200;
    w[53] = 0x0007;
    uint32_t cc = uint32_t(std::min<uint64_t>(sectors / (curHeads * curSpt), sectors > 16383ull * 16 * 63 ? 16383 : 65535));
    w[54] = uint16_t(cc); w[55] = uint16_t(curHeads); w[56] = uint16_t(curSpt);
    uint32_t chsCap = cc * curHeads * curSpt;
    w[57] = uint16_t(chsCap); w[58] = uint16_t(chsCap >> 16);
    w[59] = uint16_t(0x0100 | multiple);
    uint32_t l28 = uint32_t(std::min<uint64_t>(sectors, 0x0FFFFFFF));
    w[60] = uint16_t(l28); w[61] = uint16_t(l28 >> 16);
    w[64] = 0x0003;
    w[65] = w[66] = w[67] = w[68] = 120;
    w[80] = 0x007E;
    w[82] = 0x4000; w[83] = uint16_t(0x4000 | (sectors > 0x0FFFFFFF ? 0x0400 : 0)); w[84] = 0x4000;
    w[85] = 0x4000; w[86] = uint16_t(sectors > 0x0FFFFFFF ? 0x0400 : 0); w[87] = 0x4000;
    if (canDma) { w[49] |= 0x0100; w[53] = 0x0003; w[63] = uint16_t(0x0007 | (0x0100 << mwdma)); }
    w[100] = uint16_t(sectors); w[101] = uint16_t(sectors >> 16); w[102] = uint16_t(sectors >> 32);
}

void IdeDevice::identifyPacket(bool canDma) {
    uint16_t* w = reinterpret_cast<uint16_t*>(buf);
    memset(w, 0, 512);
    w[0] = 0x85C0;
    putString(w + 10, 10, "KB486CD0001");
    putString(w + 23, 4, "1.0");
    putString(w + 27, 20, "KILOBYTE CD-ROM");
    w[49] = 0x0200;
    w[51] = 0x0200;
    w[53] = 0x0003;
    w[64] = 0x0003;
    w[65] = w[66] = w[67] = w[68] = 120;
    w[71] = 30; w[72] = 30;
    w[80] = 0x001E;
    if (canDma) { w[49] |= 0x0100; w[63] = uint16_t(0x0007 | (0x0100 << mwdma)); }
}

// ---------------------------------------------------------------- channel

void IdeChannel::writeControl(uint8_t v) {
    bool wasReset = control & 4;
    control = v;
    if ((v & 4) && !wasReset) {
        for (auto& d : dev) if (d.kind != IdeDevice::NONE) { d.reset(); d.status = 0x80; }
    } else if (!(v & 4) && wasReset) {
        for (auto& d : dev) if (d.kind != IdeDevice::NONE) { d.status = d.kind == IdeDevice::DISK ? 0x50 : 0x00; d.setSignature(); d.error = 1; }
        for (auto& d : dev) d.select = 0xA0;             // drive 0 is selected
    }
    updateIrq();
}

uint8_t IdeChannel::read(int reg) {
    IdeDevice& d = cur();
    if (d.kind == IdeDevice::NONE) {
        // No device: the bus floats, but the drive/head register reads back.
        if (reg == 6) return d.select;
        if (reg == 7) return 0;
        return dev[0].kind != IdeDevice::NONE || dev[1].kind != IdeDevice::NONE ? 0 : 0xFF;
    }
    bool hob = (control & 0x80) != 0;
    switch (reg) {
    case 1: return d.error;
    case 2: return hob ? d.hobNsect : d.nsect;
    case 3: return hob ? d.hobSector : d.sector;
    case 4: return hob ? d.hobLcyl : d.lcyl;
    case 5: return hob ? d.hobHcyl : d.hcyl;
    case 6: return d.select;
    case 7: d.irqPending = false; updateIrq(); return d.status;
    }
    return 0xFF;
}

void IdeChannel::write(int reg, uint8_t v) {
    if (reg == 7) {
        IdeDevice& d = cur();
        if (d.kind == IdeDevice::NONE) return;
        if ((d.status & 0x80) && v != 0x08) return;
        command(d, v);
        return;
    }
    control &= 0x7F;
    for (auto& d : dev) {
        switch (reg) {
        case 1: d.feature = v; break;
        case 2: d.hobNsect = d.nsect; d.nsect = v; break;
        case 3: d.hobSector = d.sector; d.sector = v; break;
        case 4: d.hobLcyl = d.lcyl; d.lcyl = v; break;
        case 5: d.hobHcyl = d.hcyl; d.hcyl = v; break;
        case 6: d.select = uint8_t(v | 0xA0); break;
        }
    }
    updateIrq();
}

uint64_t IdeChannel::curLba(IdeDevice& d) const {
    if (d.select & 0x40) {
        if (d.cmd == 0x24 || d.cmd == 0x34 || d.cmd == 0x29 || d.cmd == 0x39 || d.cmd == 0x42 || d.cmd == 0x25 || d.cmd == 0x35)
            return uint64_t(d.sector) | (uint64_t(d.lcyl) << 8) | (uint64_t(d.hcyl) << 16)
                 | (uint64_t(d.hobSector) << 24) | (uint64_t(d.hobLcyl) << 32) | (uint64_t(d.hobHcyl) << 40);
        return uint64_t(d.sector) | (uint64_t(d.lcyl) << 8) | (uint64_t(d.hcyl) << 16) | (uint64_t(d.select & 15) << 24);
    }
    uint32_t c = d.lcyl | (d.hcyl << 8), h = d.select & 15, s = d.sector;
    if (!s) return ~0ull;
    return (uint64_t(c) * d.curHeads + h) * d.curSpt + (s - 1);
}

void IdeChannel::setLba(IdeDevice& d, uint64_t l) {
    if (d.select & 0x40) {
        d.sector = uint8_t(l); d.lcyl = uint8_t(l >> 8); d.hcyl = uint8_t(l >> 16);
        if (d.cmd == 0x24 || d.cmd == 0x34 || d.cmd == 0x29 || d.cmd == 0x39 || d.cmd == 0x25 || d.cmd == 0x35) { d.hobSector = uint8_t(l >> 24); d.hobLcyl = uint8_t(l >> 32); d.hobHcyl = uint8_t(l >> 40); }
        else d.select = uint8_t((d.select & 0xF0) | ((l >> 24) & 15));
        return;
    }
    uint32_t s = uint32_t(l % d.curSpt) + 1;
    uint32_t t = uint32_t(l / d.curSpt);
    uint32_t h = t % d.curHeads, c = t / d.curHeads;
    d.sector = uint8_t(s); d.lcyl = uint8_t(c); d.hcyl = uint8_t(c >> 8);
    d.select = uint8_t((d.select & 0xF0) | h);
}

void IdeChannel::abort(IdeDevice& d) {
    d.error = 0x04;
    d.status = 0x51;
    d.bufPos = d.bufLen = 0;
    raise(d);
}

void IdeChannel::command(IdeDevice& d, uint8_t c) {
    d.cmd = c;
    d.error = 0;
    d.dma = IdeDevice::DMA_NONE;
    d.irqPending = false; updateIrq();
    if (d.kind == IdeDevice::CDROM) {
        switch (c) {
        case 0xA0:   // PACKET
            if ((d.feature & 1) && !canDma) { abort(d); return; }
            d.atapiDma = (d.feature & 1) != 0;
            d.byteLimit = d.lcyl | (d.hcyl << 8);
            if (d.byteLimit == 0 || d.byteLimit == 0xFFFF) d.byteLimit = 0xFFFE;
            d.byteLimit &= ~1;
            d.nsect = 1;               // CoD: send the packet
            d.status = 0x58;
            d.bufPos = 0; d.bufLen = 12;
            d.atapiChunk = 0; d.atapiSectors = 0;
            return;
        case 0xA1: d.identifyPacket(canDma); d.bufPos = 0; d.bufLen = 512; d.status = 0x58; raise(d); return;
        case 0x08: d.reset(); d.status = 0x00; return;
        case 0x90: d.setSignature(); d.error = 1; d.status = 0x00; raise(d); return;
        case 0xEC: d.setSignature(); abort(d); return;
        case 0xEF: setFeatures(d); return;
        case 0xE0: case 0xE1: case 0xE3: case 0xE6: case 0xE7: d.status = 0x50; raise(d); return;
        case 0xE5: d.nsect = 0xFF; d.status = 0x50; raise(d); return;
        default: abort(d); return;
        }
    }
    switch (c) {
    case 0xEC: d.identify(canDma); d.bufPos = 0; d.bufLen = 512; d.status = 0x58; raise(d); return;
    case 0x20: case 0x21: case 0x24: case 0xC4: case 0x29: {
        bool ext = c == 0x24 || c == 0x29;
        uint32_t n = ext ? (d.nsect | (d.hobNsect << 8)) : d.nsect;
        if (!n) n = ext ? 65536 : 256;
        d.remainingSectors = n;
        d.lba = curLba(d);
        diskRead(d);
        return;
    }
    case 0x30: case 0x31: case 0x34: case 0xC5: case 0x39: {
        bool ext = c == 0x34 || c == 0x39;
        uint32_t n = ext ? (d.nsect | (d.hobNsect << 8)) : d.nsect;
        if (!n) n = ext ? 65536 : 256;
        d.remainingSectors = n;
        d.lba = curLba(d);
        if (d.lba == ~0ull || d.lba + n > d.sectors) { d.error = 0x10; d.status = 0x51; raise(d); return; }
        int block = (c == 0xC5 || c == 0x39) ? std::min<int>(d.multiple, int(n)) : 1;
        d.bufPos = 0; d.bufLen = block * 512;
        d.status = 0x58;
        return;
    }
    case 0xC8: case 0xC9: case 0x25: case 0xCA: case 0xCB: case 0x35: {      // READ / WRITE DMA
        if (!canDma) { abort(d); return; }
        bool ext = c == 0x25 || c == 0x35;
        uint32_t n = ext ? (d.nsect | (d.hobNsect << 8)) : d.nsect;
        if (!n) n = ext ? 65536 : 256;
        d.remainingSectors = n;
        d.lba = curLba(d);
        if (d.lba == ~0ull || d.lba + n > d.sectors) { d.error = 0x10; d.status = 0x51; raise(d); return; }
        startDma(d, c == 0xC8 || c == 0xC9 || c == 0x25 ? IdeDevice::DMA_IN : IdeDevice::DMA_OUT);
        return;
    }
    case 0xEF: setFeatures(d); return;
    case 0x40: case 0x41: case 0x42: {
        d.lba = curLba(d);
        uint32_t n = d.nsect ? d.nsect : 256;
        if (d.lba == ~0ull || d.lba + n > d.sectors) { d.error = 0x10; d.status = 0x51; raise(d); return; }
        setLba(d, d.lba + n - 1);
        d.status = 0x50; raise(d); return;
    }
    case 0xC6:
        if (d.nsect == 0 || d.nsect > 16 || (d.nsect & (d.nsect - 1))) { abort(d); return; }
        d.multiple = d.nsect; d.status = 0x50; raise(d); return;
    case 0x91:
        d.curHeads = (d.select & 15) + 1; d.curSpt = d.nsect ? d.nsect : 1;
        d.status = 0x50; raise(d); return;
    case 0x90:
        for (auto& x : dev) if (x.kind != IdeDevice::NONE) { x.setSignature(); x.error = 1; x.status = x.kind == IdeDevice::DISK ? 0x50 : 0; }
        raise(d); return;
    case 0xE5: d.nsect = 0xFF; d.status = 0x50; raise(d); return;
    case 0xF8: setLba(d, d.sectors - 1); d.status = 0x50; raise(d); return;
    case 0x70: case 0xE0: case 0xE1: case 0xE2: case 0xE3: case 0xE6: case 0xE7: case 0xEA:
    case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: case 0x15: case 0x16: case 0x17:
    case 0x18: case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: case 0x1F:
        if (c == 0xE7 || c == 0xEA) d.disk->flush();
        d.status = 0x50; raise(d); return;
    case 0xA1: case 0xA0: abort(d); return;
    default: abort(d); return;
    }
}

// SET FEATURES: the transfer mode matters (IDENTIFY gives it back), the rest is taken as read.
void IdeChannel::setFeatures(IdeDevice& d) {
    if (d.feature == 0x03) {
        int kind = d.nsect >> 3, mode = d.nsect & 7;
        if (kind == 4 && mode <= 2 && canDma) d.mwdma = uint8_t(mode);
        else if (kind > 1) { abort(d); return; }          // no single-word or Ultra DMA
    }
    d.status = 0x50; raise(d);
}

void IdeChannel::diskRead(IdeDevice& d) {
    if (d.lba == ~0ull || d.lba + d.remainingSectors > d.sectors) { d.error = 0x10; d.status = 0x51; raise(d); return; }
    diskNextRead(d);
}

void IdeChannel::diskNextRead(IdeDevice& d) {
    int block = (d.cmd == 0xC4 || d.cmd == 0x29) ? std::min<int>(d.multiple, int(d.remainingSectors)) : 1;
    if (!d.disk->read(d.lba * 512, d.buf, size_t(block) * 512)) { d.error = 0x40; d.status = 0x51; d.bufPos = d.bufLen = 0; raise(d); return; }
    setLba(d, d.lba + block - 1);
    d.lba += block;
    d.remainingSectors -= block;
    d.bufPos = 0; d.bufLen = block * 512;
    d.status = 0x58;
    raise(d);
}

void IdeChannel::diskWriteSector(IdeDevice& d) {
    int block = d.bufLen / 512;
    if (d.disk->writable && !d.disk->write(d.lba * 512, d.buf, size_t(block) * 512)) { d.error = 0x04; d.status = 0x71; d.bufPos = d.bufLen = 0; raise(d); return; }
    setLba(d, d.lba + block - 1);
    d.lba += block;
    d.remainingSectors -= block;
    if (d.remainingSectors) {
        int nb = (d.cmd == 0xC5 || d.cmd == 0x39) ? std::min<int>(d.multiple, int(d.remainingSectors)) : 1;
        d.bufPos = 0; d.bufLen = nb * 512;
        d.status = 0x58;
    } else {
        d.bufPos = d.bufLen = 0;
        d.status = 0x50;
    }
    raise(d);
}

uint16_t IdeChannel::readData16() {
    IdeDevice& d = cur();
    if (!(d.status & 0x08) || d.bufPos >= d.bufLen) return 0xFFFF;
    uint16_t v = uint16_t(d.buf[d.bufPos] | (d.buf[d.bufPos + 1] << 8));
    d.bufPos += 2;
    if (d.bufPos >= d.bufLen) {
        if (d.kind == IdeDevice::CDROM) {
            if (d.cmd == 0xA0) {
                if (d.atapiSectors) atapiNextRead(d);
                else atapiDone(d);
            } else { d.status = 0x50; d.bufLen = d.bufPos = 0; }
            return v;
        }
        if (d.remainingSectors) diskNextRead(d);
        else { d.status = 0x50; d.bufLen = d.bufPos = 0; }
    }
    return v;
}

void IdeChannel::writeData16(uint16_t v) {
    IdeDevice& d = cur();
    if (!(d.status & 0x08) || d.bufPos >= d.bufLen) return;
    d.buf[d.bufPos] = uint8_t(v); d.buf[d.bufPos + 1] = uint8_t(v >> 8);
    d.bufPos += 2;
    if (d.bufPos < d.bufLen) return;
    if (d.kind == IdeDevice::CDROM) {
        if (d.nsect == 1 && d.bufLen == 12 && d.atapiChunk == 0) {
            memcpy(d.packet, d.buf, 12);
            d.status = 0xD0;
            atapiPacket(d);
        } else {
            // End of a data-out phase (MODE SELECT): accept and finish.
            d.atapiChunk = 0;
            atapiDone(d);
        }
        return;
    }
    diskWriteSector(d);
}

// ---------------------------------------------------------------- ATAPI

void IdeChannel::atapiDone(IdeDevice& d) {
    d.nsect = 3;
    d.status = 0x50;
    d.bufPos = d.bufLen = 0;
    d.atapiChunk = 0;
    raise(d);
}

void IdeChannel::atapiError(IdeDevice& d, uint8_t key, uint8_t asc, uint8_t ascq) {
    d.senseKey = key; d.asc = asc; d.ascq = ascq;
    d.error = uint8_t((key << 4) | 0x04);
    d.nsect = 3;
    d.status = 0x51;
    d.bufPos = d.bufLen = 0;
    d.atapiSectors = 0;
    d.atapiChunk = 0;
    raise(d);
}

void IdeChannel::atapiReply(IdeDevice& d, const uint8_t* data, int len, int alloc) {
    int n = std::min(len, alloc);
    if (n <= 0) { atapiDone(d); return; }
    memmove(d.buf, data, size_t(n));
    if (d.atapiDma) { d.bufPos = 0; d.bufLen = n; startDma(d, IdeDevice::DMA_IN); return; }
    if (n & 1) d.buf[n++] = 0;
    d.bufPos = 0; d.bufLen = n;
    d.atapiChunk = n;
    d.lcyl = uint8_t(n); d.hcyl = uint8_t(n >> 8);
    d.nsect = 2;
    d.status = 0x58;
    raise(d);
}

void IdeChannel::atapiNextRead(IdeDevice& d) {
    // Fill the buffer with as many sectors as the host's byte limit allows.
    int per = d.atapiChunk > 0 ? d.atapiChunk : 2048;
    if (d.atapiDma) { d.bufPos = d.bufLen = 0; startDma(d, IdeDevice::DMA_IN); return; }
    int max = std::max(1, std::min(d.byteLimit / per, int(sizeof(d.buf) / per) - 1));
    int n = std::min<int>(max, int(d.atapiSectors));
    for (int i = 0; i < n; i++) {
        bool ok;
        if (per == 2048) ok = d.cd->readData(d.atapiLba + i, d.buf + i * per);
        else ok = d.cd->readRaw(d.atapiLba + i, d.buf + i * per);
        if (!ok) {
            // Past the end, or reading data from an audio track.
            atapiError(d, 5, d.atapiLba + i >= d.cd->totalSectors ? 0x21 : 0x64);
            return;
        }
    }
    d.atapiLba += n;
    d.atapiSectors -= n;
    int bytes = n * per;
    d.bufPos = 0; d.bufLen = bytes;
    d.lcyl = uint8_t(bytes); d.hcyl = uint8_t(bytes >> 8);
    d.nsect = 2;
    d.status = 0x58;
    raise(d);
}

static void lbaToMsf(uint32_t lba, uint8_t* p) {
    lba += 150;
    p[0] = 0; p[1] = uint8_t(lba / 4500); p[2] = uint8_t((lba / 75) % 60); p[3] = uint8_t(lba % 75);
}
static void put32(uint8_t* p, uint32_t v) { p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v); }

void IdeChannel::atapiPacket(IdeDevice& d) {
    const uint8_t* p = d.packet;
    uint8_t out[2048];
    bool media = d.cd && d.cd->present() && !d.trayOpen;
    auto needMedia = [&]() -> bool {
        if (!media) { atapiError(d, 2, 0x3A); return false; }
        if (d.mediaChanged) { d.mediaChanged = false; atapiError(d, 6, 0x28); return false; }
        return true;
    };
    d.atapiSectors = 0;
    d.atapiChunk = 0;
    switch (p[0]) {
    case 0x00:   // TEST UNIT READY
        if (!needMedia()) return;
        atapiDone(d); return;
    case 0x03: { // REQUEST SENSE
        memset(out, 0, 18);
        out[0] = 0x70; out[2] = d.senseKey; out[7] = 10; out[12] = d.asc; out[13] = d.ascq;
        d.senseKey = d.asc = d.ascq = 0;
        atapiReply(d, out, 18, p[4]);
        return;
    }
    case 0x12: { // INQUIRY
        memset(out, 0, 36);
        out[0] = 0x05; out[1] = 0x80; out[2] = 0x00; out[3] = 0x21; out[4] = 31;
        memcpy(out + 8, "KILOBYTE", 8); memcpy(out + 16, "CD-ROM          ", 16); memcpy(out + 32, "1.0 ", 4);
        atapiReply(d, out, 36, p[4]);
        return;
    }
    case 0x1A: case 0x5A: {  // MODE SENSE (6/10)
        int page = p[2] & 0x3F;
        int alloc = p[0] == 0x1A ? p[4] : (p[7] << 8 | p[8]);
        memset(out, 0, 64);
        int n = 8;
        auto addCaps = [&]() {
            uint8_t* q = out + n;
            q[0] = 0x2A; q[1] = 0x12; q[2] = 0x03; q[3] = 0; q[4] = 0x71; q[5] = 0xFF; q[6] = 0x29; q[7] = 0x03;
            q[8] = 0x02; q[9] = 0xC2; q[10] = 0x01; q[11] = 0x00; q[12] = 0x00; q[13] = 0x00; q[14] = 0x02; q[15] = 0xC2;
            n += 20;
        };
        auto addAudio = [&]() {
            uint8_t* q = out + n;
            q[0] = 0x0E; q[1] = 0x0E; q[2] = 0x04; q[8] = 1; q[9] = 0xFF; q[10] = 2; q[11] = 0xFF;
            n += 16;
        };
        auto addErr = [&]() { uint8_t* q = out + n; q[0] = 0x01; q[1] = 0x06; n += 8; };
        if (page == 0x2A) addCaps();
        else if (page == 0x0E) addAudio();
        else if (page == 0x01) addErr();
        else if (page == 0x3F) { addErr(); addAudio(); addCaps(); }
        else { atapiError(d, 5, 0x24); return; }
        out[0] = uint8_t((n - 2) >> 8); out[1] = uint8_t(n - 2);
        out[2] = media ? 0x01 : 0x70;
        if (p[0] == 0x1A) {
            // 6-byte form: 4-byte header.
            memmove(out + 4, out + 8, size_t(n - 8));
            n -= 4; out[0] = uint8_t(n - 1); out[1] = media ? 0x01 : 0x70; out[2] = 0; out[3] = 0;
        }
        atapiReply(d, out, n, alloc);
        return;
    }
    case 0x15: case 0x55: {  // MODE SELECT: take the parameter list and ignore it
        int len = p[0] == 0x15 ? p[4] : (p[7] << 8 | p[8]);
        if (!len) { atapiDone(d); return; }
        d.bufPos = 0; d.bufLen = (len + 1) & ~1; d.atapiChunk = -1;
        if (d.atapiDma) { startDma(d, IdeDevice::DMA_OUT); return; }
        d.lcyl = uint8_t(len); d.hcyl = uint8_t(len >> 8);
        d.nsect = 0;
        d.status = 0x58;
        raise(d);
        return;
    }
    case 0x1B: atapiDone(d); return;   // START STOP UNIT
    case 0x1E: atapiDone(d); return;   // PREVENT ALLOW
    case 0x25: { // READ CAPACITY
        if (!needMedia()) return;
        put32(out, d.cd->totalSectors - 1); put32(out + 4, 2048);
        atapiReply(d, out, 8, 8);
        return;
    }
    case 0x28: case 0xA8: { // READ (10/12)
        if (!needMedia()) return;
        uint32_t lba = uint32_t(p[2] << 24 | p[3] << 16 | p[4] << 8 | p[5]);
        uint32_t n = p[0] == 0x28 ? uint32_t(p[7] << 8 | p[8]) : uint32_t(p[6] << 24 | p[7] << 16 | p[8] << 8 | p[9]);
        if (!n) { atapiDone(d); return; }
        if (uint64_t(lba) + n > d.cd->totalSectors) { atapiError(d, 5, 0x21); return; }
        d.playing = false;
        d.atapiLba = lba; d.atapiSectors = n; d.atapiChunk = 2048;
        atapiNextRead(d);
        return;
    }
    case 0xBE: case 0xB9: { // READ CD / READ CD MSF
        if (!needMedia()) return;
        uint32_t lba, n;
        if (p[0] == 0xBE) { lba = uint32_t(p[2] << 24 | p[3] << 16 | p[4] << 8 | p[5]); n = uint32_t(p[6] << 16 | p[7] << 8 | p[8]); }
        else { uint32_t s = uint32_t(msfToLba(p[3], p[4], p[5]) - 150), e = uint32_t(msfToLba(p[6], p[7], p[8]) - 150); lba = s; n = e > s ? e - s : 0; }
        if (!n) { atapiDone(d); return; }
        int flags = p[9];
        if (flags == 0) { atapiDone(d); return; }
        d.atapiLba = lba; d.atapiSectors = n;
        d.atapiChunk = (flags & 0xF8) == 0x10 ? 2048 : 2352;
        if (d.atapiChunk == 2048 && d.cd->trackFor(lba) && d.cd->trackFor(lba)->audio) d.atapiChunk = 2352;
        atapiNextRead(d);
        return;
    }
    case 0x2B: d.playing = false; atapiDone(d); return;   // SEEK
    case 0x43: { // READ TOC
        if (!needMedia()) return;
        bool msf = (p[1] & 2) != 0;
        int format = p[2] & 0x0F;
        if (!format) format = p[9] >> 6;
        int alloc = p[7] << 8 | p[8];
        int start = p[6];
        int n = 4;
        auto entry = [&](int no, bool audio, uint32_t lba) {
            uint8_t* q = out + n;
            q[0] = 0; q[1] = audio ? 0x10 : 0x14; q[2] = uint8_t(no); q[3] = 0;
            if (msf) lbaToMsf(lba, q + 4); else put32(q + 4, lba);
            n += 8;
        };
        if (format == 0) {
            for (auto& t : d.cd->tracks) if (t.number >= start) entry(t.number, t.audio, t.start);
            if (start <= 0xAA) entry(0xAA, false, d.cd->totalSectors);
            out[2] = uint8_t(d.cd->tracks.front().number); out[3] = uint8_t(d.cd->tracks.back().number);
        } else if (format == 1) {
            out[2] = 1; out[3] = 1;
            entry(d.cd->tracks.front().number, d.cd->tracks.front().audio, 0);
        } else { atapiError(d, 5, 0x24); return; }
        out[0] = uint8_t((n - 2) >> 8); out[1] = uint8_t(n - 2);
        atapiReply(d, out, n, alloc);
        return;
    }
    case 0x42: { // READ SUB-CHANNEL
        int alloc = p[7] << 8 | p[8];
        memset(out, 0, 24);
        out[1] = d.playing ? (d.paused ? 0x12 : 0x11) : 0x15;
        int n = 4;
        if (p[2] & 0x40) {
            uint32_t lba = d.playing ? d.playLba : 0;
            const CdImage::Track* t = media ? d.cd->trackFor(lba) : nullptr;
            out[4] = 1; out[5] = t && t->audio ? 0x10 : 0x14; out[6] = uint8_t(t ? t->number : 1); out[7] = 1;
            if (p[1] & 2) { lbaToMsf(lba, out + 8); uint32_t rel = t ? lba - t->start : 0; out[12] = 0; out[13] = uint8_t(rel / 4500); out[14] = uint8_t((rel / 75) % 60); out[15] = uint8_t(rel % 75); }
            else { put32(out + 8, lba); put32(out + 12, t ? lba - t->start : 0); }
            n = 16;
        }
        out[3] = uint8_t(n - 4);
        atapiReply(d, out, n, alloc);
        return;
    }
    case 0x45: case 0x47: case 0xA5: { // PLAY AUDIO
        if (!needMedia()) return;
        uint32_t s, e;
        if (p[0] == 0x45) { s = uint32_t(p[2] << 24 | p[3] << 16 | p[4] << 8 | p[5]); e = s + uint32_t(p[7] << 8 | p[8]); }
        else if (p[0] == 0xA5) { s = uint32_t(p[2] << 24 | p[3] << 16 | p[4] << 8 | p[5]); e = s + uint32_t(p[6] << 24 | p[7] << 16 | p[8] << 8 | p[9]); }
        else { s = uint32_t(msfToLba(p[3], p[4], p[5]) - 150); e = uint32_t(msfToLba(p[6], p[7], p[8]) - 150); }
        if (s == 0xFFFFFFFFu) s = d.playLba;
        if (e > d.cd->totalSectors) e = d.cd->totalSectors;
        d.playLba = s; d.playEnd = e; d.playing = e > s; d.paused = false; d.audioPos = 2352;
        atapiDone(d);
        return;
    }
    case 0x4B: d.paused = !(p[8] & 1); atapiDone(d); return;   // PAUSE/RESUME
    case 0x4E: d.playing = false; d.paused = false; atapiDone(d); return;   // STOP PLAY
    case 0x4A: { // GET EVENT STATUS NOTIFICATION
        memset(out, 0, 8);
        out[1] = 6; out[2] = 0x04; out[3] = 0x10;
        out[4] = 0; out[5] = media ? 2 : 0;
        atapiReply(d, out, 8, p[7] << 8 | p[8]);
        return;
    }
    case 0x46: { // GET CONFIGURATION
        memset(out, 0, 8);
        out[3] = 4; out[6] = 0; out[7] = media ? 0x08 : 0;
        atapiReply(d, out, 8, p[7] << 8 | p[8]);
        return;
    }
    case 0xBB: atapiDone(d); return;   // SET CD SPEED
    case 0x51: { // READ DISC INFORMATION
        if (!needMedia()) return;
        memset(out, 0, 34);
        out[1] = 32; out[2] = 0x0E; out[3] = 1; out[4] = 1; out[5] = uint8_t(d.cd->tracks.back().number); out[6] = uint8_t(d.cd->tracks.back().number);
        atapiReply(d, out, 34, p[7] << 8 | p[8]);
        return;
    }
    case 0xBD: { // MECHANISM STATUS
        memset(out, 0, 8);
        out[5] = 1;
        atapiReply(d, out, 8, p[8] << 8 | p[9]);
        return;
    }
    default:
        atapiError(d, 5, 0x20);
        return;
    }
}

// ---------------------------------------------------------------- bus master

void IdeChannel::resetBus() { control = 0; bmCmd = bmStatus = 0; bmPrd = 0; }

uint32_t IdeChannel::bmRead(int reg, int size) {
    uint32_t v = 0;
    for (int i = 0; i < size; i++) {
        int r = reg + i;
        uint8_t b = r == 0 ? uint8_t(bmCmd) : r == 2 ? uint8_t(bmStatus) : r >= 4 && r < 8 ? uint8_t(bmPrd >> (8 * (r - 4))) : 0;
        v |= uint32_t(b) << (8 * i);
    }
    return v;
}

void IdeChannel::bmWrite(int reg, uint32_t v, int size) {
    for (int i = 0; i < size; i++) {
        int r = reg + i;
        uint8_t b = uint8_t(v >> (8 * i));
        if (r == 0) {
            bool was = bmCmd & BM_START;
            bmCmd = b & (BM_START | BM_TO_MEMORY);
            if (!was && (b & BM_START)) { bmStatus |= BM_ACTIVE; askDma(); }
            else if (was && !(b & BM_START)) bmStatus &= ~BM_ACTIVE;        // stopped, and what's left is lost
        } else if (r == 2) {
            bmStatus = (bmStatus & ~0x60) | (b & 0x60);                     // the drivers' notes: drives set up for DMA
            bmStatus &= ~(b & (BM_ERROR | BM_IRQ));                         // write 1 to clear
        } else if (r >= 4 && r < 8) {
            int s = 8 * (r - 4);
            bmPrd = ((bmPrd & ~(0xFFu << s)) | (uint32_t(b) << s)) & ~3u;
        }
    }
}

bool IdeChannel::prdNext(PrdWalk& w) {
    if (w.last) { w.end = true; return false; }
    uint8_t e[8];
    memRead(w.at, e, 8);
    w.addr = (uint32_t(e[0]) | (uint32_t(e[1]) << 8) | (uint32_t(e[2]) << 16) | (uint32_t(e[3]) << 24)) & (anyByte ? ~0u : ~1u);
    w.left = uint32_t(e[4] | (e[5] << 8)) & (anyByte ? 0xFFFF : 0xFFFE);
    if (!w.left) w.left = 0x10000;
    w.last = (e[7] & 0x80) != 0;
    w.at = (w.at & 0xFFFF0000u) | ((w.at + 8) & 0xFFFF);      // the table doesn't cross 64K
    return true;
}

uint32_t IdeChannel::prdPut(PrdWalk& w, const uint8_t* p, uint32_t n) {
    uint32_t done = 0;
    while (done < n) {
        if (!w.left && !prdNext(w)) break;
        uint32_t k = std::min(n - done, w.left);
        memWrite(w.addr, p + done, k);
        w.addr += k; w.left -= k; done += k;
    }
    return done;
}

uint32_t IdeChannel::prdGet(PrdWalk& w, uint8_t* p, uint32_t n) {
    uint32_t done = 0;
    while (done < n) {
        if (!w.left && !prdNext(w)) break;
        uint32_t k = std::min(n - done, w.left);
        memRead(w.addr, p + done, k);
        w.addr += k; w.left -= k; done += k;
    }
    return done;
}

// The drive has a DMA command: it waits for the bus master (or it was waiting for this).
void IdeChannel::startDma(IdeDevice& d, IdeDevice::Dma way) {
    d.dma = way;
    d.status = 0x58;
    askDma();
}

void IdeChannel::askDma() {
    if (!dmaWaiting() || !dmaReady) return;
    IdeDevice& d = cur();
    uint64_t bytes = d.kind == IdeDevice::DISK ? uint64_t(d.remainingSectors) * 512
                   : d.bufLen ? uint64_t(d.bufLen) : uint64_t(d.atapiSectors) * uint32_t(std::max(d.atapiChunk, 1));
    dmaReady(int(40 + std::min<uint64_t>(bytes, 1u << 26) / 16));      // the command, then 16 MB a second
}

// Move everything the command and the table agree on, then interrupt.
void IdeChannel::runDma() {
    if (!dmaWaiting()) return;
    IdeDevice& d = cur();
    const bool in = d.dma == IdeDevice::DMA_IN;
    if (in != ((bmCmd & BM_TO_MEMORY) != 0)) { bmStatus = (bmStatus & ~BM_ACTIVE) | BM_ERROR; return; }
    PrdWalk w;
    w.at = bmPrd;
    bool complete = true, bad = false;
    if (d.kind == IdeDevice::DISK) {
        while (d.remainingSectors) {
            uint32_t n = std::min<uint32_t>(d.remainingSectors, 128), bytes = n * 512, moved = 0;
            if (in) {
                const uint8_t* p = d.disk->view(d.lba * 512, bytes, d.buf);
                if (!p) { bad = true; break; }
                moved = prdPut(w, p, bytes);
            } else {
                moved = prdGet(w, d.buf, bytes);
                uint32_t whole = moved & ~511u;
                if (whole && d.disk->writable && !d.disk->write(d.lba * 512, d.buf, whole)) { bad = true; break; }
            }
            if (moved < bytes) { complete = false; d.lba += moved / 512; d.remainingSectors -= moved / 512; break; }
            setLba(d, d.lba + n - 1);
            d.lba += n; d.remainingSectors -= n;
        }
        if (bad) { d.dma = IdeDevice::DMA_NONE; d.error = in ? 0x40 : 0x04; d.status = uint8_t(in ? 0x51 : 0x71); }
        else if (complete) { d.dma = IdeDevice::DMA_NONE; d.nsect = 0; d.status = 0x50; }
    } else if (d.bufLen) {                 // a short reply, or a parameter list
        uint32_t n = uint32_t(d.bufLen);
        complete = (in ? prdPut(w, d.buf, n) : prdGet(w, d.buf, n)) == n;
    } else {
        const uint32_t per = uint32_t(d.atapiChunk);
        while (complete && d.atapiSectors) {
            uint32_t n = std::min<uint32_t>(d.atapiSectors, 65536 / per);
            for (uint32_t i = 0; i < n; i++) {
                bool ok = per == 2048 ? d.cd->readData(d.atapiLba + i, d.buf + i * per) : d.cd->readRaw(d.atapiLba + i, d.buf + i * per);
                if (ok) continue;
                bmStatus &= ~BM_ACTIVE;
                d.dma = IdeDevice::DMA_NONE;
                atapiError(d, 5, d.atapiLba + i >= d.cd->totalSectors ? 0x21 : 0x64);
                return;
            }
            complete = prdPut(w, d.buf, n * per) == n * per;
            if (complete) { d.atapiLba += n; d.atapiSectors -= n; }
        }
    }
    if (w.end || (w.last && !w.left)) bmStatus &= ~BM_ACTIVE;        // the table is used up
    if (!complete && !bad) return;         // ...before the drive had finished: it waits, and the driver times out
    if (bad) bmStatus &= ~BM_ACTIVE;
    if (d.kind == IdeDevice::CDROM) { d.dma = IdeDevice::DMA_NONE; atapiDone(d); }
    else raise(d);
}

void IdeChannel::serialize(StateIO& s) {
    s.v(control); s.v(irqLine); s.v(bmCmd); s.v(bmStatus); s.v(bmPrd);
    for (auto& d : dev) {
        s.v(d.cyls); s.v(d.heads); s.v(d.spt); s.v(d.curHeads); s.v(d.curSpt); s.v(d.multiple);
        s.v(d.error); s.v(d.feature); s.v(d.nsect); s.v(d.sector); s.v(d.lcyl); s.v(d.hcyl); s.v(d.select); s.v(d.status);
        s.v(d.hobNsect); s.v(d.hobSector); s.v(d.hobLcyl); s.v(d.hobHcyl);
        s.v(d.bufPos); s.v(d.bufLen); s.v(d.cmd); s.v(d.remainingSectors); s.v(d.lba); s.v(d.irqPending);
        if (d.bufLen < 0 || d.bufLen > int(sizeof d.buf)) { s.ok = false; return; }
        s.raw(d.buf, size_t(d.bufLen));
        s.arr(d.packet); s.v(d.senseKey); s.v(d.asc); s.v(d.ascq); s.v(d.mediaChanged); s.v(d.trayOpen);
        s.v(d.atapiLba); s.v(d.atapiSectors); s.v(d.atapiChunk); s.v(d.byteLimit);
        s.v(d.playing); s.v(d.paused); s.v(d.playLba); s.v(d.playEnd);
        if (!s.saving) d.audioPos = 2352;
    }
}

void IdeChannel::cdAudio(int32_t* out, int n) {
    for (auto& d : dev) {
        if (d.kind != IdeDevice::CDROM || !d.playing || d.paused || !d.cd) continue;
        for (int i = 0; i < n; i++) {
            if (d.audioPos >= 2352) {
                if (d.playLba >= d.playEnd || !d.cd->readRaw(d.playLba, d.audioBuf)) { d.playing = false; break; }
                const CdImage::Track* t = d.cd->trackFor(d.playLba);
                if (!t || !t->audio) memset(d.audioBuf, 0, 2352);
                d.playLba++;
                d.audioPos = 0;
            }
            int16_t l = int16_t(d.audioBuf[d.audioPos] | (d.audioBuf[d.audioPos + 1] << 8));
            int16_t r = int16_t(d.audioBuf[d.audioPos + 2] | (d.audioBuf[d.audioPos + 3] << 8));
            out[2 * i] += l; out[2 * i + 1] += r;
            d.audioPos += 4;
        }
    }
}
