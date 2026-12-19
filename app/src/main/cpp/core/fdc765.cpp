// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include <cstdlib>
#include "fdc765.h"
#include <cstring>
#include <algorithm>

// ---------------------------------------------------------------- disk images

static inline uint16_t le16(const uint8_t* p) { return p[0] | (p[1] << 8); }

bool Disk::load(const uint8_t* d, size_t len, std::string& err) {
    if (len < 256) { err = "Not a .DSK disk image"; return false; }
    bool ext = memcmp(d, "EXTENDED", 8) == 0;
    if (!ext && memcmp(d, "MV - CPC", 8) != 0) { err = "Not a .DSK disk image"; return false; }
    numTracks = d[0x30];
    numSides = d[0x31] ? d[0x31] : 1;
    if (numSides > 2 || numTracks == 0) { err = "Unsupported .DSK layout"; return false; }
    trk.assign(numTracks * numSides, Track());
    size_t p = 256;
    uint32_t stdSize = le16(d + 0x32);
    for (int i = 0; i < numTracks * numSides; i++) {
        uint32_t size = ext ? d[0x34 + i] * 256u : stdSize;
        if (size == 0) continue;                       // unformatted track
        if (p + 256 > len) break;
        const uint8_t* t = d + p;
        if (memcmp(t, "Track-Info", 10) != 0) { p += size; continue; }
        int nsec = t[0x15];
        int trackN = t[0x14];
        Track& tr = trk[i];
        tr.filler = t[0x17];
        size_t dp = p + 256;
        for (int s = 0; s < nsec && s < 29; s++) {
            const uint8_t* si = t + 0x18 + s * 8;
            Disk::Sector sec;
            sec.c = si[0]; sec.h = si[1]; sec.r = si[2]; sec.n = si[3];
            sec.st1 = si[4]; sec.st2 = si[5];
            size_t slen = ext ? le16(si + 6) : (size_t(128) << std::min(trackN, 6));
            if (dp + slen > len) slen = dp < len ? len - dp : 0;
            sec.data.assign(d + dp, d + dp + slen);
            dp += slen;
            tr.sectors.push_back(std::move(sec));
        }
        p += size;
    }
    modified = false;
    return true;
}

std::vector<uint8_t> Disk::save() const {
    std::vector<uint8_t> out(256, 0);
    const char* magic = "EXTENDED CPC DSK File\r\nDisk-Info\r\n";
    memcpy(out.data(), magic, strlen(magic));
    memcpy(out.data() + 0x22, "Kilobyte      ", 14);
    out[0x30] = numTracks;
    out[0x31] = numSides;
    for (int i = 0; i < numTracks * numSides; i++) {
        const Track& tr = trk[i];
        if (tr.sectors.empty()) { out[0x34 + i] = 0; continue; }
        std::vector<uint8_t> t(256, 0);
        memcpy(t.data(), "Track-Info\r\n", 12);
        t[0x10] = i / numSides;
        t[0x11] = i % numSides;
        t[0x14] = tr.sectors[0].n;
        t[0x15] = (uint8_t)tr.sectors.size();
        t[0x16] = 0x4E;
        t[0x17] = tr.filler;
        for (size_t s = 0; s < tr.sectors.size() && s < 29; s++) {
            const Disk::Sector& sec = tr.sectors[s];
            uint8_t* si = t.data() + 0x18 + s * 8;
            si[0] = sec.c; si[1] = sec.h; si[2] = sec.r; si[3] = sec.n;
            si[4] = sec.st1; si[5] = sec.st2;
            si[6] = sec.data.size() & 0xFF; si[7] = sec.data.size() >> 8;
            t.insert(t.end(), sec.data.begin(), sec.data.end());
        }
        while (t.size() % 256) t.push_back(0);
        out[0x34 + i] = t.size() / 256;
        out.insert(out.end(), t.begin(), t.end());
    }
    return out;
}

Disk::Track* Disk::track(int cyl, int side) {
    if (cyl < 0 || cyl >= numTracks || side < 0 || side >= numSides) return nullptr;
    return &trk[cyl * numSides + side];
}

// ---------------------------------------------------------------- controller

enum : uint8_t { MSR_RQM = 0x80, MSR_DIO = 0x40, MSR_EXM = 0x20, MSR_CB = 0x10 };

static int commandLength(uint8_t c) {
    switch (c & 0x1F) {
        case 0x02: case 0x05: case 0x06: case 0x09: case 0x0C:
        case 0x11: case 0x19: case 0x1D: return 9;
        case 0x03: return 3;
        case 0x04: case 0x07: case 0x0A: return 2;
        case 0x08: return 1;
        case 0x0D: return 6;
        case 0x0F: return 3;
        default: return 1;
    }
}

void Fdc765::reset() {
    phase = CMD;
    cmd.clear(); result.clear(); buf.clear();
    cmdLen = resPos = bufPos = 0;
    for (auto& p : intPending) p = false;
    for (auto& w : seekWait) w = 0;
    execResult = false;
    motor = false;
}

uint8_t Fdc765::readStatus() const {
    if (execWait > 0 && phase != CMD) return MSR_CB;      // still finding the sector
    switch (phase) {
        case CMD: return MSR_RQM | (cmd.empty() ? 0 : MSR_CB);
        case EXEC_READ: return MSR_RQM | MSR_DIO | MSR_EXM | MSR_CB;
        case EXEC_WRITE: return MSR_RQM | MSR_EXM | MSR_CB;
        case RESULT: return MSR_RQM | MSR_DIO | MSR_CB;
    }
    return MSR_RQM;
}

uint8_t Fdc765::readData() {
    if (execWait > 0 && phase != CMD) return 0xFF;
    if (phase == EXEC_READ) {
        uint8_t v = bufPos < buf.size() ? buf[bufPos++] : 0xFF;
        if (bufPos >= buf.size()) { phase = RESULT; tcLate = true; }
        return v;
    }
    if (phase == RESULT) {
        execResult = false;
        tcLate = false;
        uint8_t v = resPos < result.size() ? result[resPos++] : 0xFF;
        if (resPos >= result.size()) { phase = CMD; cmd.clear(); }
        return v;
    }
    return 0xFF;
}

void Fdc765::writeData(uint8_t v) {
    if (phase == CMD) {
        if (cmd.empty()) cmdLen = commandLength(v);
        cmd.push_back(v);
        if (cmd.size() >= cmdLen) execute();
        return;
    }
    if (phase == EXEC_WRITE) {
        if (bufPos < buf.size()) buf[bufPos++] = v;
        if (bufPos >= buf.size()) {
            if ((cmd[0] & 0x1F) == 0x0D) finishFormat(); else { finishWrite(); tcLate = true; }
        }
    }
}

void Fdc765::finish(uint8_t st0, uint8_t st1, uint8_t st2, uint8_t c, uint8_t h, uint8_t r, uint8_t n) {
    result = {st0, st1, st2, c, h, r, n};
    resPos = 0;
    phase = RESULT;
    execResult = true;
}

void Fdc765::terminalCount() {
    // Terminal count arriving just after the last byte (while the chip still
    // reads the CRC) still ends the command normally.
    if (phase == RESULT && execResult && resPos == 0 && tcLate && result.size() >= 2) {
        result[0] &= 0x3F; result[1] &= uint8_t(~0x80);
        tcLate = false;
        return;
    }
    if (phase == EXEC_READ) {
        // a normal end: the sector after the last one read
        size_t secLen = opN ? (size_t(128) << std::min<int>(opN, 7)) : 128;
        int done = int((bufPos + secLen - 1) / secLen);
        if (result.size() >= 7) {
            result[0] &= 0x3F; result[1] &= uint8_t(~0x80);
            result[5] = uint8_t(cmd[4] + done);
        }
        phase = RESULT; execResult = true;
    } else if (phase == EXEC_WRITE) {
        if ((cmd[0] & 0x1F) == 0x0D) { finishFormat(); return; }
        // only the sectors the CPU filled are written
        size_t p = 0, keep = 0;
        while (keep < writeTargets.size() && p < bufPos) p += writeTargets[keep++].len;
        writeTargets.resize(keep);
        if (keep) opR = writeTargets.back().s->r + 1;
        finishWrite();
        if (result.size() >= 2) { result[0] &= 0x3F; result[1] &= uint8_t(~0x80); }
    }
}

void Fdc765::execute() {
    // a read, write, format or read ID waits for its sector to come round
    switch (cmd[0] & 0x1F) {
        case 0x02: case 0x05: case 0x06: case 0x09: case 0x0A: case 0x0C: case 0x0D: case 0x11: case 0x19: case 0x1D:
            execWait = stepT; break;
    }
    uint8_t op = cmd[0] & 0x1F;
    int d = cmd.size() > 1 ? (cmd[1] & 1) : 0;
    int side = cmd.size() > 1 ? ((cmd[1] >> 2) & 1) : 0;
    uint8_t st0base = d | (side << 2);
    switch (op) {
    case 0x03:                                   // specify
        phase = CMD; cmd.clear();
        break;
    case 0x04: {                                 // sense drive status
        uint8_t st3 = st0base;
        if (ready(d) && (motor || !readyNeedsMotor)) {
            st3 |= 0x20;
            if (disk[d]->sides() > 1) st3 |= 0x08;
        }
        if (pcn[d] == 0) st3 |= 0x10;
        result = {st3};
        resPos = 0; phase = RESULT;
        break;
    }
    case 0x07:                                   // recalibrate
        seekWait[d & 3] = stepT * std::max(1, pcn[d]);
        pcn[d] = 0;
        intPending[d & 3] = true; intSt0[d & 3] = 0x20 | d | (ready(d) ? 0 : 0x48); intPcn[d & 3] = 0;
        phase = CMD; cmd.clear();
        break;
    case 0x0F: {                                 // seek
        int ncn = cmd[2];
        if (ready(d)) ncn = std::min(ncn, std::max(0, (driveTracks[d] ? driveTracks[d] : disk[d]->tracks()) - 1));
        seekWait[d & 3] = stepT * std::max(1, std::abs(ncn - pcn[d]));
        pcn[d] = ncn;
        intPending[d & 3] = true; intSt0[d & 3] = 0x20 | d | (ready(d) ? 0 : 0x48); intPcn[d & 3] = uint8_t(ncn);
        phase = CMD; cmd.clear();
        break;
    }
    case 0x08:                                   // sense interrupt status
        if (int k = seekDone(); k >= 0) { result = {intSt0[k], intPcn[k]}; intPending[k] = false; }
        else result = {0x80};
        resPos = 0; phase = RESULT;
        break;
    case 0x0A: {                                 // read ID
        if (!ready(d)) { finish(0x48 | st0base, 0, 0, 0, 0, 0, 0); break; }
        Disk::Track* t = disk[d]->track(discTrack(d), side);
        if (!t || t->sectors.empty()) { finish(0x40 | st0base, 0x01, 0, 0, 0, 0, 0); break; }
        Disk::Sector& s = t->sectors[idIndex[d]++ % t->sectors.size()];
        finish(st0base, 0, 0, s.c, s.h, s.r, s.n);
        break;
    }
    case 0x06: case 0x0C: case 0x02: case 0x11: case 0x19: case 0x1D:
        readData(op == 0x0C);
        break;
    case 0x05: case 0x09:
        writeDataCmd();
        break;
    case 0x0D:
        formatTrack();
        break;
    default:                                     // invalid command
        result = {0x80};
        resPos = 0; phase = RESULT;
        break;
    }
}

void Fdc765::readData(bool) {
    opDrive = cmd[1] & 1; opSide = (cmd[1] >> 2) & 1;
    uint8_t c = cmd[2], h = cmd[3], r = cmd[4], n = cmd[5], eot = cmd[6];
    uint8_t st0base = opDrive | (opSide << 2);
    if (!ready(opDrive)) { finish(0x48 | st0base, 0, 0, c, h, r, n); return; }
    Disk::Track* t = disk[opDrive]->track(discTrack(opDrive), opSide);
    buf.clear(); bufPos = 0;
    bool isTrackRead = (cmd[0] & 0x1F) == 0x02;
    uint8_t st1 = 0, st2 = 0;
    int count = 0;
    if (!t || t->sectors.empty()) { finish(0x40 | st0base, 0x01, 0, c, h, r, n); return; }
    for (;;) {
        Disk::Sector* s = nullptr;
        if (isTrackRead) {
            if (count < (int)t->sectors.size()) s = &t->sectors[count];
        } else {
            for (auto& sec : t->sectors) if (sec.r == r) { s = &sec; break; }
        }
        if (!s) {
            if (count == 0) { finish(0x40 | st0base, 0x04, 0, c, h, r, n); return; }
            break;
        }
        size_t want = n ? (size_t(128) << std::min<int>(n, 7)) : cmd[8];
        size_t have = s->data.size();
        for (size_t i = 0; i < want; i++) buf.push_back(i < have ? s->data[i] : t->filler);
        count++;
        st1 |= s->st1 & 0x25;          // CRC/data errors kept for copy-protected disks
        st2 |= s->st2 & 0x61;
        if ((s->st1 & 0x20) || (s->st2 & 0x20)) break;   // stop on data error
        if (r == eot || (isTrackRead && count >= (int)t->sectors.size())) break;
        r++;
    }
    // On the CPC the terminal-count line isn't connected, so a successful read
    // still ends with "end of cylinder" (ST0 = 0x40, ST1 = 0x80).
    result = {uint8_t(0x40 | st0base), uint8_t(st1 | 0x80), st2, c, h, r, n};
    resPos = 0;
    opN = n;
    phase = buf.empty() ? RESULT : EXEC_READ;
    execResult = true;
}

void Fdc765::writeDataCmd() {
    opDrive = cmd[1] & 1; opSide = (cmd[1] >> 2) & 1;
    uint8_t c = cmd[2], h = cmd[3], r = cmd[4], n = cmd[5], eot = cmd[6];
    uint8_t st0base = opDrive | (opSide << 2);
    if (!ready(opDrive)) { finish(0x48 | st0base, 0, 0, c, h, r, n); return; }
    Disk::Track* t = disk[opDrive]->track(discTrack(opDrive), opSide);
    writeTargets.clear();
    if (t) {
        for (;;) {
            Disk::Sector* s = nullptr;
            for (auto& sec : t->sectors) if (sec.r == r) { s = &sec; break; }
            if (!s) break;
            size_t len = n ? (size_t(128) << std::min<int>(n, 7)) : cmd[8];
            writeTargets.push_back({s, len});
            if (r == eot) break;
            r++;
        }
    }
    if (writeTargets.empty()) { finish(0x40 | st0base, 0x04, 0, c, h, cmd[4], n); return; }
    size_t total = 0;
    for (auto& w : writeTargets) total += w.len;
    buf.assign(total, 0);
    bufPos = 0;
    opR = r; opH = h; opN = n; opCyl = c;
    phase = EXEC_WRITE;
}

void Fdc765::finishWrite() {
    size_t p = 0;
    for (auto& w : writeTargets) {
        if (w.s->data.size() < w.len) w.s->data.resize(w.len);
        memcpy(w.s->data.data(), buf.data() + p, w.len);
        p += w.len;
    }
    disk[opDrive]->modified = true;
    uint8_t st0base = opDrive | (opSide << 2);
    result = {uint8_t(0x40 | st0base), 0x80, 0, uint8_t(opCyl), opH, opR, opN};
    resPos = 0;
    phase = RESULT;
    execResult = true;
}

void Fdc765::formatTrack() {
    opDrive = cmd[1] & 1; opSide = (cmd[1] >> 2) & 1;
    opN = cmd[2];
    int sectors = cmd[3];
    uint8_t st0base = opDrive | (opSide << 2);
    if (!ready(opDrive) || !disk[opDrive]->track(discTrack(opDrive), opSide)) {
        finish(0x48 | st0base, 0, 0, 0, 0, 0, opN);
        return;
    }
    buf.assign(sectors * 4, 0);
    bufPos = 0;
    phase = sectors ? EXEC_WRITE : RESULT;
    if (!sectors) finish(st0base, 0, 0, 0, 0, 0, opN);
}

void Fdc765::finishFormat() {
    Disk::Track* t = disk[opDrive]->track(discTrack(opDrive), opSide);
    uint8_t filler = cmd[5];
    t->sectors.clear();
    t->filler = filler;
    for (size_t i = 0; i + 3 < buf.size(); i += 4) {
        Disk::Sector s;
        s.c = buf[i]; s.h = buf[i + 1]; s.r = buf[i + 2]; s.n = buf[i + 3];
        s.data.assign(size_t(128) << std::min<int>(s.n, 6), filler);
        t->sectors.push_back(std::move(s));
    }
    disk[opDrive]->modified = true;
    uint8_t st0base = opDrive | (opSide << 2);
    Disk::Sector& last = t->sectors.back();
    finish(st0base, 0, 0, last.c, last.h, last.r, last.n);
}
