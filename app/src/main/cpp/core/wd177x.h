// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Western Digital 1770/1772/1793/2797 floppy disk controller, at the level of
// sectors: disks are sector images with a fixed layout (tracks x sides x
// sectors of one size). Type I (restore/seek/step), II (read/write sector,
// one or many), III (read address, write track = format, read track) and IV
// (force interrupt). DRQ is held until the CPU takes or gives the byte (so a
// slow CPU loop never loses data), and INTRQ is raised at the end of each
// command. The machine wires DRQ/INTRQ to its interrupts and ticks the chip
// with CPU cycles.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

struct WdDisk {
    std::vector<uint8_t> data;            // sector image (side 0 then 1 for each track)
    int tracks = 40, sides = 1, sectors = 18, secSize = 256, firstSector = 1;
    int headerBytes = 0;                  // bytes before the sectors (kept as they are)
    bool dirty = false, writeProtect = false;
    // Sectors placed one by one (JV3 and other images with a sector table):
    // when there are any, they're used instead of the fixed layout.
    struct Sec { int track, side, id, size; long offset; bool deleted; int fm = -1; };   // fm: 1 FM, 0 MFM, -1 not known
    std::vector<Sec> secs;
    int deletedTrack = -1;                // a track whose sectors all have the deleted mark (JV1's directory)
    // Raw MFM tracks (Oric MFM_DISK): each track's bytes as they are on the
    // disk; the sector table is found from its ID and data marks, and a
    // sector written gets its CRC again.
    int rawTrackLen = 0, rawTrackBase = 0, rawTracks = 0, rawSides = 0, rawGeometry = 1;
    long rawOffset(int track, int side) const {
        if (track < 0 || track >= rawTracks || side < 0 || side >= rawSides) return -1;
        long i = rawGeometry == 1 ? long(side) * rawTracks + track : long(track) * rawSides + side;
        long o = rawTrackBase + i * rawTrackLen;
        return o + rawTrackLen <= long(data.size()) ? o : -1;
    }
    static uint16_t crc16(const uint8_t* p, size_t n, uint16_t c = 0xFFFF) {
        while (n--) { c ^= uint16_t(*p++ << 8); for (int k = 0; k < 8; k++) c = uint16_t((c & 0x8000) ? (c << 1) ^ 0x1021 : c << 1); }
        return c;
    }
    void parseRawTrack(int track, int side) {
        secs.erase(std::remove_if(secs.begin(), secs.end(), [&](const Sec& s) { return s.track == track && s.side == side; }), secs.end());
        long base = rawOffset(track, side);
        if (base < 0) return;
        const uint8_t* t = data.data() + base;
        int n = rawTrackLen;
        for (int i = 3; i + 7 < n; i++) {
            if (t[i] != 0xFE || t[i - 1] != 0xA1 || t[i - 2] != 0xA1) continue;
            int id = t[i + 3], size = 128 << (t[i + 4] & 3);
            // the data mark within the next 60 bytes
            for (int j = i + 7; j < i + 60 && j + size + 2 < n; j++) {
                if ((t[j] == 0xFB || t[j] == 0xF8) && t[j - 1] == 0xA1 && t[j - 2] == 0xA1) {
                    secs.push_back({track, side, id, size, base + j + 1, t[j] == 0xF8});
                    i = j + size;
                    break;
                }
            }
        }
    }
    void parseRaw() { secs.clear(); for (int sd = 0; sd < rawSides; sd++) for (int tr = 0; tr < rawTracks; tr++) parseRawTrack(tr, sd); }
    // after a sector has been written: its CRC (over A1 A1 A1, the mark and the data)
    void sectorWritten(long off, int size) {
        if (!rawTrackLen || off < 4) return;
        uint8_t head[4] = {0xA1, 0xA1, 0xA1, data[size_t(off - 1)]};
        uint16_t c = crc16(head, 4);
        c = crc16(data.data() + off, size_t(size), c);
        if (off + size + 2 <= long(data.size())) { data[size_t(off + size)] = uint8_t(c >> 8); data[size_t(off + size + 1)] = uint8_t(c); }
    }
    bool present() const { return !data.empty(); }
    // fm: the controller's recording mode (1 FM, 0 MFM, -1 any); a sector
    // recorded the other way isn't seen.
    bool find(int track, int side, int sector, long& off, int& size, bool& deleted, int fm = -1) const {
        if (!secs.empty()) {
            for (const Sec& s : secs)
                if (s.track == track && s.side == side && s.id == sector && (fm < 0 || s.fm < 0 || s.fm == fm)) { off = s.offset; size = s.size; deleted = s.deleted; return true; }
            return false;
        }
        off = offset(track, side, sector);
        size = secSize;
        deleted = track == deletedTrack;
        return off >= 0;
    }
    // The ID passing under the head at a fraction (0..1) of a turn from the index.
    int idAt(int track, int side, double frac, int& size, int fm = -1) const {
        std::vector<const Sec*> on;
        for (const Sec& s : secs) if (s.track == track && s.side == side && (fm < 0 || s.fm < 0 || s.fm == fm)) on.push_back(&s);
        if (!on.empty()) {
            const Sec* s = on[std::min(on.size() - 1, size_t(frac * on.size()))];
            size = s->size; return s->id;
        }
        if (!secs.empty()) return -1;
        if (track >= tracks || side >= sides || sectors <= 0) return -1;
        size = secSize;
        return firstSector + std::min(sectors - 1, int(frac * sectors));
    }
    // how many sector IDs a track has (for timing Read Address)
    int idCount(int track, int side, int fm = -1) const {
        if (!secs.empty()) {
            int n = 0;
            for (const Sec& s : secs) if (s.track == track && s.side == side && (fm < 0 || s.fm < 0 || s.fm == fm)) n++;
            return n;
        }
        return (track < tracks && side < sides) ? sectors : 0;
    }
    int firstId(int track, int side, int& size, int fm = -1) const {
        if (!secs.empty()) {
            for (const Sec& s : secs) if (s.track == track && s.side == side && (fm < 0 || s.fm < 0 || s.fm == fm)) { size = s.size; return s.id; }
            return -1;
        }
        size = secSize;
        return (track < tracks && side < sides) ? firstSector : -1;
    }
    long offset(int track, int side, int sector) const {
        if (track < 0 || track >= tracks || side < 0 || side >= sides) return -1;
        int s = sector - firstSector;
        if (s < 0 || s >= sectors) return -1;
        long o = headerBytes + ((long(track) * sides + side) * sectors + s) * secSize;
        return o + secSize <= long(data.size()) ? o : -1;
    }
};

class Wd177x {
public:
    WdDisk* drive = nullptr;              // the selected drive (nullptr = none)
    int side = 0;
    int headTrack = 0;
    // the drive's last track: the head stops there (a 40-track drive's end
    // stop is a little past 40, which some disc systems use to tell 40 from 80)
    int maxHead = 83;
    double cyclesPerByte = 32;            // CPU cycles a byte takes (32 us double density)
    int stepCycles = 6000, settleCycles = 2000;
    bool intrq = false, drq = false;
    // MB8877A as SJ wired it: ready is tied on (no drive selected still
    // reads as ready, with no track 0 or index), and the head-loaded bit
    // comes on a while after a type I command that loads the head.
    bool readyWithoutDrive = false;
    int headLoadCycles = 0;
    // CPU cycles per turn of the disc (300 rpm at 1 MHz by default)
    int indexCycles = 200000;
    // Recording mode the controller is set to, for discs that say how each sector
    // was recorded: 1 FM (single density), 0 MFM, -1 not modelled.
    int fm = -1;
    // Read Address gives the ID under the head as the disc turns (else always the first)
    bool rotatingIds = false;
    uint8_t status = 0, track = 0, sector = 1, data = 0, cmd = 0;

    void reset() { status = 0x24 & ~0x20; track = 0; sector = 1; data = 0; intrq = drq = false; phase = 0; timer = 0; headTrack = 0; }

    uint8_t read(int r) {
        switch (r & 3) {
            case 0: {
                intrq = false;
                uint8_t s = status;
                if (type1) {
                    s = uint8_t(s & ~0x46);
                    if (headTrack == 0 && (drive || !readyWithoutDrive)) s |= 0x04;
                    if (headLoadCycles) s = uint8_t((s & ~0x20) | ((hld && indexClock - hldStart >= uint64_t(headLoadCycles)) ? 0x20 : 0));
                    if (drive && drive->present()) {
                        if (indexClock % uint64_t(indexCycles) < uint64_t(indexCycles / 50)) s |= 0x02;   // the index hole, once a turn
                        if (drive->writeProtect) s |= 0x40;
                    }
                }
                if (!readyWithoutDrive && (!drive || !drive->present())) s |= 0x80;   // not ready
                return s;
            }
            case 1: return track;
            case 2: return sector;
            default:
                if (drq && phase == PH_READ) { drq = false; status &= ~0x02; }
                else if (drq && phase == PH_ADDR) { drq = false; status &= ~0x02; }
                return data;
        }
    }

    void write(int r, uint8_t v) {
        switch (r & 3) {
            case 0: command(v); break;
            case 1: if (!(status & 1)) track = v; break;
            case 2: if (!(status & 1)) sector = v; break;
            default:
                data = v;
                if (drq && (phase == PH_WRITE || phase == PH_FORMAT)) { drq = false; status &= ~0x02; }
                break;
        }
    }

    // Count CPU cycles.
    void tick(int cycles) {
        indexClock += uint64_t(cycles);
        if (phase == 0) return;
        timer -= cycles;
        while (timer <= 0 && phase != 0) step();
    }

    bool busy() const { return status & 1; }

private:
    enum { PH_TYPE1 = 1, PH_READ, PH_WRITE, PH_ADDR, PH_FORMAT, PH_READTRACK };
    int phase = 0;
    double timer = 0;
    bool type1 = true;
    int stepDir = 1;
    uint64_t indexClock = 0, hldStart = 0;
    bool hld = false;
    std::vector<uint8_t> buf;
    size_t pos = 0;
    int waited = 0;
    // A byte not taken (or given) after a good while is lost, as on the chip
    // (which loses it at once): software that only waits for the end of a
    // command doesn't hang, and slow loops still get every byte.
    bool waitCpu() {
        if (!drq) { waited = 0; return false; }
        if (++waited < 64) { timer += cyclesPerByte; return true; }
        drq = false; status = uint8_t((status & ~0x02) | 0x04); waited = 0;
        return false;
    }
    // formatting
    int fmtState = 0, fmtTrack = 0, fmtSide = 0, fmtSector = 0, fmtSize = 0, fmtCount = 0, fmtPos = 0, fmtCrcStart = -1;
    long fmtBytes = 0;

    void finish(uint8_t s) {
        status = uint8_t(s & ~1);
        phase = 0;
        drq = false;
        intrq = true;
    }

    void command(uint8_t v) {
        if ((v & 0xF0) == 0xD0) {                                   // force interrupt
            // busy: the stopped command's status stays (type I only when idle)
            if (!(status & 1)) type1 = true;
            phase = 0; drq = false;
            status &= ~0x03;
            if (v & 0x0F) intrq = true;
            return;
        }
        if (status & 1) return;
        cmd = v;
        intrq = false; drq = false;
        status = 0x01;
        if (!(v & 0x80)) {                                          // type I
            type1 = true;
            hld = (v & 0x0C) != 0; hldStart = indexClock;
            int steps = 0;
            switch (v >> 5) {
                case 0:
                    if (v & 0x10) { steps = data - track; track = data; }   // seek
                    else { steps = -headTrack; track = 0; }                   // restore
                    if (steps) stepDir = steps > 0 ? 1 : -1;
                    break;
                case 1: steps = stepDir; if (v & 0x10) track = uint8_t(track + steps); break;
                case 2: steps = stepDir = 1; if (v & 0x10) track = uint8_t(track + 1); break;
                default: steps = stepDir = -1; if (v & 0x10) track = uint8_t(track - 1); break;
            }
            headTrack = std::max(0, std::min(maxHead, headTrack + steps));
            phase = PH_TYPE1;
            timer = settleCycles + std::abs(steps) * stepCycles;
            return;
        }
        type1 = false;
        timer = settleCycles;
        switch (v >> 4) {
            case 0x8: case 0x9: phase = PH_READ; buf.clear(); break;
            case 0xA: case 0xB: phase = PH_WRITE; buf.clear(); break;
            case 0xC: phase = PH_ADDR; buf.clear(); break;
            case 0xE: phase = PH_READTRACK; break;
            default: phase = PH_FORMAT; fmtState = 0; fmtBytes = 0; fmtPos = 0; fmtCrcStart = -1; break;
        }
    }

    int curSize = 256;
    bool curDeleted = false;
    long sectorOffset() {
        if (!drive || !drive->present() || track != headTrack) return -1;
        long o; int sz; bool del;
        if (!drive->find(headTrack, side, sector, o, sz, del, fm)) return -1;
        curSize = sz; curDeleted = del;
        return o;
    }

    void step() {
        switch (phase) {
            case PH_TYPE1: {
                uint8_t s = 0x20;                                   // head loaded
                if ((cmd & 0x04) && (!drive || !drive->present() || track != headTrack)) s |= 0x10;   // verify failed
                if (headTrack == 0) s |= 0x04;
                finish(s);
                break;
            }
            case PH_READ: {
                if (buf.empty() && pos == 0) {
                    long o = sectorOffset();
                    if (o < 0) { finish(0x10); return; }            // record not found
                    buf.assign(drive->data.begin() + o, drive->data.begin() + o + curSize);
                    pos = 0;
                }
                if (waitCpu()) return;                              // wait for the CPU
                if (pos < buf.size()) {
                    data = buf[pos++];
                    drq = true; status |= 0x02;
                    timer += cyclesPerByte;
                    return;
                }
                buf.clear(); pos = 0;
                if (cmd & 0x10) {                                   // multiple sectors: on to the next
                    sector++;
                    // past the last sector the chip searches for five turns before giving up
                    // (time for a DMA controller's terminal count to stop it cleanly)
                    if (sectorOffset() < 0) { timer += indexCycles * 5; return; }
                    timer += cyclesPerByte * 40;
                    return;
                }
                finish(curDeleted ? 0x20 : 0);                      // record type: the deleted data mark
                break;
            }
            case PH_WRITE: {
                if (buf.empty() && pos == 0) {
                    if (sectorOffset() < 0) { finish(0x10); return; }
                    if (drive->writeProtect) { finish(0x40); return; }
                    pos = 1;                                        // started: ask for the first byte
                    drq = true; status |= 0x02;
                    timer += cyclesPerByte;
                    return;
                }
                if (waitCpu()) return;
                buf.push_back(data);
                if (long(buf.size()) < curSize) {
                    drq = true; status |= 0x02;
                    timer += cyclesPerByte;
                    return;
                }
                long o = sectorOffset();
                if (o >= 0) { std::copy(buf.begin(), buf.end(), drive->data.begin() + o); drive->dirty = true; drive->sectorWritten(o, curSize); }
                buf.clear(); pos = 0;
                if (cmd & 0x10) {
                    sector++;
                    // as when reading: past the last sector the chip searches for five
                    // turns, time for the program to stop it with a force interrupt
                    if (sectorOffset() < 0) { timer += indexCycles * 5; return; }
                    timer += cyclesPerByte * 40;
                    return;
                }
                finish(0);
                break;
            }
            case PH_ADDR: {
                if (!drive || !drive->present()) { finish(0x10); return; }
                if (buf.empty() && pos == 0) {
                    int sz = 256, id;
                    long wait = 0;
                    if (rotatingIds) {
                        // the next ID to come under the head: the chip waits for it, so
                        // Read Addresses one after another see the sectors in turn
                        int n = drive->idCount(headTrack, side, fm);
                        if (n <= 0) { finish(0x10); return; }
                        double frac = double(indexClock % uint64_t(indexCycles)) / indexCycles;
                        int k = int(frac * n) + 1;
                        double at = double(k) / n;
                        if (k >= n) k = 0;
                        wait = long((at - frac) * indexCycles);
                        id = drive->idAt(headTrack, side, (k + 0.5) / n, sz, fm);
                    } else id = drive->firstId(headTrack, side, sz, fm);
                    if (id < 0) { finish(0x10); return; }
                    int sizeCode = sz == 128 ? 0 : sz == 256 ? 1 : sz == 512 ? 2 : 3;
                    buf = {uint8_t(headTrack), uint8_t(side), uint8_t(id), uint8_t(sizeCode), 0, 0};
                    pos = 0;
                    if (wait > 0) { timer += wait; return; }
                }
                if (waitCpu()) return;
                if (pos < buf.size()) { data = buf[pos++]; drq = true; status |= 0x02; timer += cyclesPerByte; return; }
                sector = uint8_t(headTrack);                        // the track number goes to the sector register
                buf.clear(); pos = 0;
                finish(0);
                break;
            }
            case PH_READTRACK:
                finish(0);
                break;
            case PH_FORMAT: {
                // Write track: the sectors found in the stream (ID mark FE, then data mark FB) are written.
                if (!drive || !drive->present()) { finish(0x80); return; }
                if (drive->writeProtect) { finish(0x40); return; }
                if (fmtBytes == 0) { drq = true; status |= 0x02; fmtBytes = 1; timer += cyclesPerByte; return; }
                if (drq) {
                    // the CPU didn't give a byte in time: the track is done once a revolution has passed
                    if (fmtBytes > 7000) { finish(0); return; }
                    fmtBytes++;
                    timer += cyclesPerByte;
                    return;
                }
                uint8_t b = data;
                fmtBytes++;
                if (drive->rawTrackLen) {
                    // raw tracks: the bytes go on the track as they are (F5 = A1, F6 = C2, F7 = the CRC)
                    long base = drive->rawOffset(headTrack, side);
                    if (base >= 0 && fmtPos < drive->rawTrackLen) {
                        uint8_t* t = drive->data.data() + base;
                        if (b == 0xF5) { if (fmtCrcStart < 0) fmtCrcStart = fmtPos; t[fmtPos++] = 0xA1; }
                        else if (b == 0xF6) t[fmtPos++] = 0xC2;
                        else if (b == 0xF7) {
                            uint16_t c = WdDisk::crc16(t + std::max(0, fmtCrcStart), size_t(fmtPos - std::max(0, fmtCrcStart)));
                            t[fmtPos++] = uint8_t(c >> 8);
                            if (fmtPos < drive->rawTrackLen) t[fmtPos++] = uint8_t(c);
                            fmtCrcStart = -1;
                        } else { if (fmtCrcStart >= 0 && fmtPos - fmtCrcStart > 2000) fmtCrcStart = -1; t[fmtPos++] = b; }
                        drive->dirty = true;
                    }
                    if (fmtPos >= drive->rawTrackLen || fmtBytes > drive->rawTrackLen + 200) {
                        drive->parseRawTrack(headTrack, side);
                        finish(0);
                        return;
                    }
                    drq = true; status |= 0x02;
                    timer += cyclesPerByte;
                    return;
                }
                switch (fmtState) {
                    case 0: if (b == 0xFE) { fmtState = 1; fmtCount = 0; } else if (b == 0xFB && fmtSector) { fmtState = 6; fmtCount = 0; } break;
                    case 1: fmtTrack = b; fmtState++; break;
                    case 2: fmtSide = b; fmtState++; break;
                    case 3: fmtSector = b; fmtState++; break;
                    case 4: fmtSize = b; fmtState = 0; break;
                    case 6: {
                        long o; int sz; bool del;
                        if (drive->find(headTrack, side, fmtSector, o, sz, del) && fmtCount < sz) { drive->data[size_t(o + fmtCount)] = b; drive->dirty = true; }
                        if (++fmtCount >= (128 << (fmtSize & 3))) { fmtState = 0; fmtSector = 0; }
                        break;
                    }
                }
                (void)fmtTrack; (void)fmtSide;
                if (fmtBytes > 6250 + (drive->secSize > 256 ? 3000 : 0)) { finish(0); return; }
                drq = true; status |= 0x02;
                timer += cyclesPerByte;
                break;
            }
        }
    }
};
