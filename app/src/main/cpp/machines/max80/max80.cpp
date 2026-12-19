// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "max80.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <ctime>

namespace {
constexpr uint32_t BLACK = 0xFF060806, GREEN = 0xFF9CFFB0;
// The tick: 8 MHz / 2^17 = 61.035 Hz; tick n comes at cycle n * NUM / DEN.
constexpr uint64_t IRQ_NUM = uint64_t(Max80::CLOCK) * 131072ULL, IRQ_DEN = 8000000ULL;
// split so the products fit in 64 bits (no __int128 on 32-bit ARM)
uint64_t tickCycle(uint64_t n) { return n / IRQ_DEN * IRQ_NUM + n % IRQ_DEN * IRQ_NUM / IRQ_DEN; }
uint64_t tickCount(uint64_t c) { return c / IRQ_NUM * IRQ_DEN + c % IRQ_NUM * IRQ_DEN / IRQ_NUM; }
constexpr int FIRST_T = Max80::CLOCK / 500;
constexpr int INDEX_T = Max80::CLOCK / 500;

uint16_t crc16(uint16_t crc, const uint8_t* p, int n) {
    while (n--) {
        crc ^= *p++ << 8;
        for (int i = 0; i < 8; i++) crc = (crc & 0x8000) ? uint16_t(crc << 1 ^ 0x1021) : uint16_t(crc << 1);
    }
    return crc;
}
}

Max80::Max80(const uint8_t* r, size_t len) : cpu(this) {
    memset(rom, 0xFF, sizeof rom);
    if (r) memcpy(rom, r, std::min(len, sizeof rom));
    powerOn();
}

void Max80::powerOn() {
    // RAM powers up with a pattern, not zeros
    for (int c = 0; c < 4; c++)
        for (int i = 0; i < 0x8000; i++) ram[c][i] = (i & 0x80) ? 0xFF : 0x00;
    memset(video, 0x20, sizeof video);
    memset(font1, 0, sizeof font1);
    memset(font2, 0, sizeof font2);
    memset(crtc, 0, sizeof crtc);
    crtcIdx = 0;
    vlatch = pioA = pioB = 0;
    pioMask[0] = pioMask[1] = pioMpend[0] = pioMpend[1] = 0;
    tickFlag = false;
    memset(keys, 0, sizeof keys);
    memset(typed, 0, sizeof typed);
    base = 0; ticks = 0; frames = 0;
    Fdc f; fdc = f;
    motorUntil = 0; trkPend = secPend = -1;
    rtcSet = false;
    sioPtr[0] = sioPtr[1] = 0;
    beepEnd = 0;
    typeQueue.clear(); typePhase = 0; typeDown = false;
    cpu.reset();
    cpu.t = 0;
    // The boot device: 1 = 5.25-inch floppy, 2 = 8-inch floppy, by the disk in A
    dipsw = 1;
    if (disks[0].loaded)
        for (int c = 0; c < MAXCYL; c++)
            if (disks[0].trk[c][0].present) { dipsw = disks[0].trk[c][0].fast ? 2 : 1; break; }
}

void Max80::reset() { powerOn(); }

// ------------------------------------------------------------------ memory

uint8_t* Max80::window(int off) {
    switch (vlatch & 7) {
        case 0: case 1: return nullptr;          // the ROM, or RAM
        case 2: case 3: return &video[0x400 + off];
        case 4: case 5: return &font1[off];
        default: return &font2[off];
    }
}

uint8_t Max80::read(uint16_t a) {
    if ((a >> 12) == (vlatch >> 4)) {
        int off = a & 0xFFF;
        if (off < 0x400) {
            if (uint8_t* w = window(off)) return *w;
            if ((vlatch & 7) == 0) return rom[off & 0x1FF];
        } else if (off >= 0xC00) {
            return video[(off - 0xC00) & 0x3FF];
        } else if (off >= 0x800 && off < 0x900) {
            uint8_t r = 0;
            for (int i = 0; i < 8; i++) if (off & (1 << i)) r |= keys[i] | typed[i];
            return r;
        } else if (off >= 0x7E0 && off < 0x800) {
            return ioRead(off);
        }
        return ram[0][a & 0x7FFF];   // the block's RAM is always chunk A1
    }
    return *ramAt(a);
}

void Max80::write(uint16_t a, uint8_t v) {
    if ((a >> 12) == (vlatch >> 4)) {
        int off = a & 0xFFF;
        if (off < 0x400) {
            if (uint8_t* w = window(off)) { *w = v; return; }
            if ((vlatch & 7) == 0) return;
        } else if (off >= 0xC00) {
            video[off - 0xC00] = v;
            return;
        }
        ram[0][a & 0x7FFF] = v;      // RAM first: a VLATCH write may move the block
        if (off >= 0x7D0 && off < 0x800) ioWrite(off, v);
        return;
    }
    *ramAt(a) = v;
}

uint8_t Max80::ioRead(int off) {
    switch (off & ~3) {
        case 0x7E0: {    // system flags: tick, display timing, 5-inch motor, 8-inch single-sided
            int htotal = crtc[0] + 1, lines = (crtc[9] & 0x1F) + 1;
            int fh = ((crtc[4] & 0x7F) + 1) * lines + (crtc[5] & 0x1F);
            uint64_t ch = now() * 3 / 8, line = ch / std::max(1, htotal);
            bool disp = ch % htotal < crtc[1] && fh > 0 && line % fh < uint64_t((crtc[6] & 0x7F) * lines);
            uint8_t r = (tickFlag ? 0x80 : 0) | (disp ? 0x40 : 0) | (now() < motorUntil ? 0x20 : 0);
            if (fdc.eight && curDisk() && curDisk()->one) r |= 0x10;
            if (!(off & 1)) tickFlag = false;
            return r;
        }
        case 0x7E4: {    // SIO: channel A is the WiFi modem; transmitter always empty
            int ch = (off >> 1) & 1;
            if (!(off & 1)) {
                if (ch == 0 && sioRxAvail) { sioRxAvail = false; return sioRx; }
                return 0;
            }
            if (ch == 0 && !sioRxAvail && serial.pending() && (sioWr3A & 1)) { sioRx = serial.take(); sioRxAvail = true; }
            uint8_t r = 0;
            if (sioPtr[ch] == 0) r = uint8_t(0x2C | (ch == 0 && sioRxAvail ? 0x01 : 0));
            else if (sioPtr[ch] == 1) r = 0x01;
            else if (sioPtr[ch] == 2) r = sioWr2;
            sioPtr[ch] = 0;
            return r;
        }
        case 0x7E8: return 0x30;                 // printer: bits 7-4 BUSY, OUT OF PAPER, SELECTED, FAULT (high = none): ready
        case 0x7EC: return uint8_t(~fdcRead(off & 3));
        case 0x7F0: return 0xFF;                 // SASI data: nothing attached
        case 0x7F4:
            fdcTick();
            return (fdc.drq ? 0 : 0x80) | (fdc.intrq ? 0 : 0x40);
        case 0x7F8: return dipsw;
        default: return pioRead(off & 3);
    }
}

void Max80::ioWrite(int off, uint8_t v) {
    switch (off & ~3) {
        case 0x7D8: mlatchWrite(v); break;
        case 0x7DC: vlatch = v; break;
        case 0x7E0:
            if (off & 1) { if (crtcIdx < sizeof crtc) crtc[crtcIdx] = v; }
            else crtcIdx = v & 0x1F;
            break;
        case 0x7E4: {
            int ch = (off >> 1) & 1;
            if (!(off & 1)) { if (ch == 0) serial.send(v); break; }
            if (sioPtr[ch]) {
                if (ch == 1 && sioPtr[ch] == 2) sioWr2 = v;
                if (ch == 0 && sioPtr[ch] == 3) sioWr3A = v;
                sioPtr[ch] = 0;
            } else sioPtr[ch] = v & 7;
            break;
        }
        case 0x7E8: printer.put(v); break;     // the parallel printer port
        case 0x7EC: fdcWrite(off & 3, uint8_t(~v)); break;
        case 0x7F8: {   // the beep, to the fourth tick after the write
            // With drive A empty the boot ROM beeps on and on for a disk:
            // kept quiet here, it waits silently instead
            if (!disks[0].loaded) break;
            uint64_t k = tickCount(now()) + 1;
            beepEnd = tickCycle(k + 3);
            break;
        }
        case 0x7FC: pioWrite(off & 3, v); break;
        default: break;
    }
}

// ------------------------------------------------------------------ PIO and clock chip

void Max80::pioWrite(int reg, uint8_t v) {
    int port = reg >> 1;
    if (reg & 1) {
        if (pioMpend[port]) { pioMask[port] = v; pioMpend[port] = 0; }
        else if ((v & 0x0F) == 0x0F && (v >> 6) == 3) pioMpend[port] = 1;
        return;
    }
    if (port == 0) pioA = v;
    else { rtcSync(); pioB = v; }    // TIME SET is not held: the clock cannot be set
}

uint8_t Max80::pioRead(int reg) {
    if (reg & 1) return 0xFF;
    if (reg == 0) return (pioA & ~pioMask[0]) | (rtcRead() & pioMask[0]);
    return pioB;
}

int Max80::rtcDays() const {
    static const uint8_t d[13] = { 31, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int m = rtcReg[10] * 10 + rtcReg[9];
    if (m == 2 && (rtcReg[8] & 4)) return 29;
    return m <= 12 ? d[m] : 31;
}

void Max80::rtcTick() {
    uint8_t* r = rtcReg;
    if (++r[0] < 10) return;
    r[0] = 0; if (++r[1] < 6) return;
    r[1] = 0; if (++r[2] < 10) return;
    r[2] = 0; if (++r[3] < 6) return;
    r[3] = 0;
    int h = (r[5] & 3) * 10 + r[4] + 1;
    if (h < 24) { r[4] = h % 10; r[5] = (h / 10) | 8; return; }
    r[4] = 0; r[5] = 8;
    r[6] = (r[6] + 1) % 7;
    int leap = r[8] & 4, d = (r[8] & 3) * 10 + r[7] + 1;
    if (d <= rtcDays()) { r[7] = d % 10; r[8] = (d / 10) | leap; return; }
    r[7] = 1;
    r[8] = r[9] == 2 && r[10] == 0 ? 0 : leap;
    int m = r[10] * 10 + r[9] + 1;
    if (m <= 12) { r[9] = m % 10; r[10] = m / 10; return; }
    r[9] = 1; r[10] = 0;
    int y = (r[12] * 10 + r[11] + 1) % 100;
    r[11] = y % 10; r[12] = y / 10;
}

void Max80::rtcSync() {
    uint64_t sec = now() / CLOCK;
    if (!rtcSet) {
        time_t t = time(nullptr);
        struct tm tm;
        localtime_r(&t, &tm);
        uint8_t v[13] = { uint8_t(tm.tm_sec % 10), uint8_t(tm.tm_sec / 10),
            uint8_t(tm.tm_min % 10), uint8_t(tm.tm_min / 10), uint8_t(tm.tm_hour % 10),
            uint8_t((tm.tm_hour / 10) | 8), uint8_t(tm.tm_wday), uint8_t(tm.tm_mday % 10),
            uint8_t((tm.tm_mday / 10) | (tm.tm_year % 4 || tm.tm_mon > 1 ? 0 : 4)),
            uint8_t((tm.tm_mon + 1) % 10), uint8_t((tm.tm_mon + 1) / 10),
            uint8_t(tm.tm_year % 10), uint8_t((tm.tm_year / 10) % 10) };
        memcpy(rtcReg, v, 13);
        rtcSet = true;
        rtcSec = sec;
    }
    while (rtcSec < sec) { rtcTick(); rtcSec++; }
}

uint8_t Max80::rtcRead() {
    if (!(pioB & 0x20)) return 0x0F;
    rtcSync();
    int a = pioB & 0x0F;
    return a < 13 ? rtcReg[a] : 0x0F;
}

// ------------------------------------------------------------------ floppy controller

void Max80::regCommit(bool all) {
    if (trkPend >= 0 && (all || now() >= trkAt)) { fdc.track = uint8_t(trkPend); trkPend = -1; }
    if (secPend >= 0 && (all || now() >= secAt)) { fdc.sector = uint8_t(secPend); secPend = -1; }
}

Max80::Track* Max80::curTrack() {
    Disk* d = curDisk();
    if (!d) return nullptr;
    Track* t = &d->trk[fdc.pos[fdc.drive]][fdc.side];
    if (!t->present || t->mfm != bool(fdc.dd) || t->fast != bool(fdc.eight)) return nullptr;
    return t;
}

int Max80::trackBytes() const {
    if (fdc.eight) return fdc.dd ? 10416 : 5208;
    return fdc.dd ? 6250 : 3125;
}

void Max80::trackFromStream(Track& t, const uint8_t* b, int n) {
    std::vector<Sector> sec;
    int cyl = 0, head = 0;
    for (int i = 0; i + 6 < n && sec.size() < 64; i++) {
        if (b[i] != 0xFE || (fdc.dd && (i == 0 || b[i - 1] != 0xF5))) continue;
        int size = 128 << (b[i + 4] & 3), j;
        for (j = i + 6; j < n && j < i + 6 + 64; j++)
            if ((b[j] == 0xFB || b[j] == 0xF8) && (!fdc.dd || b[j - 1] == 0xF5)) break;
        if (j >= n || j >= i + 6 + 64 || j + 1 + size > n) continue;
        if (sec.empty()) { cyl = b[i + 1]; head = b[i + 2]; }
        Sector s;
        s.id = b[i + 3];
        s.deleted = b[j] == 0xF8;
        s.data.assign(b + j + 1, b + j + 1 + size);
        sec.push_back(std::move(s));
        i = j + size;
    }
    t = Track();
    if (sec.empty()) return;
    t.present = true;
    t.mfm = fdc.dd;
    t.fast = fdc.eight;
    t.cylId = cyl;
    t.headId = head;
    t.sec = std::move(sec);
}

int Max80::streamFromTrack(const Track* t, uint8_t* b, int max) {
    int n = 0, gap = fdc.dd ? 0x4E : 0xFF, sync = fdc.dd ? 12 : 6;
    auto put = [&](int v) { if (n < max) b[n++] = uint8_t(v); };
    auto run = [&](int v, int k) { for (int r = 0; r < k; r++) put(v); };
    run(gap, fdc.dd ? 80 : 40);
    for (size_t s = 0; t && s < t->sec.size(); s++) {
        const Sector& sp = t->sec[s];
        int size = int(sp.data.size());
        int code = size == 128 ? 0 : size == 256 ? 1 : size == 512 ? 2 : 3;
        uint8_t id[8] = { 0xA1, 0xA1, 0xA1, 0xFE, uint8_t(t->cylId), uint8_t(t->headId), sp.id, uint8_t(code) };
        uint8_t mark[4] = { 0xA1, 0xA1, 0xA1, uint8_t(sp.deleted ? 0xF8 : 0xFB) };
        int pre = fdc.dd ? 0 : 3;
        run(0, sync);
        for (int k = pre; k < 8; k++) put(id[k]);
        uint16_t crc = crc16(0xFFFF, id + pre, 8 - pre);
        put(crc >> 8); put(crc & 0xFF);
        run(gap, fdc.dd ? 22 : 11);
        run(0, sync);
        for (int k = pre; k < 4; k++) put(mark[k]);
        crc = crc16(crc16(0xFFFF, mark + pre, 4 - pre), sp.data.data(), size);
        if (sp.bad) crc ^= 0xFFFF;
        for (int k = 0; k < size; k++) put(sp.data[k]);
        put(crc >> 8); put(crc & 0xFF);
        run(gap, fdc.dd ? 24 : 12);
    }
    while (n < max) put(gap);
    return n;
}

void Max80::fdcDone(uint8_t status) {
    if (fdc.raPend) { fdc.raPend = 0; fdc.sector = fdc.raVal; }
    fdc.busy = false;
    fdc.drq = false;
    fdc.drqAt = 0;
    fdc.intrq = true;
    fdc.status = status | (fdc.lost ? 0x04 : 0);
    fdc.buf = nullptr;
}

// A disk is on the connector of its kind: 8-inch tracks are 500 kbit/s MFM or 250 FM.
bool Max80::onConnector() {
    Disk* d = curDisk();
    if (!d) return false;
    for (int c = 0; c < MAXCYL; c++)
        for (int h = 0; h < 2; h++)
            if (d->trk[c][h].present) return d->trk[c][h].fast == bool(fdc.eight);
    return true;
}

bool Max80::turning() { return onConnector() && (fdc.eight || now() < motorUntil); }
bool Max80::fdcReady() { return fdc.eight ? onConnector() : true; }

void Max80::type1Status() {
    uint8_t s = 0;
    if (!fdcReady()) s |= 0x80;
    if (fdc.headLoaded) s |= 0x20;
    if (turning() && now() % revT() < uint64_t(INDEX_T)) s |= 0x02;
    if (onConnector() && fdc.pos[fdc.drive] == 0) s |= 0x04;
    if (onConnector() && disks[fdc.drive].wprot) s |= 0x40;
    fdc.status = s | fdc.t1err;
}

Max80::Sector* Max80::findSector() {
    Track* t = curTrack();
    if (!t || t->cylId != fdc.track) return nullptr;
    if (fdc.sideCmp >= 0 && (t->headId & 1) != fdc.sideCmp) return nullptr;
    for (auto& s : t->sec) if (s.id == fdc.sector) return &s;
    return nullptr;
}

void Max80::startSector() {
    Sector* s = findSector();
    if (!s || (s->missing && !fdc.writing)) { fdcDone(0x10); return; }
    fdc.cur = s;
    if (fdc.writing) {
        disks[fdc.drive].changed = true;
        s->deleted = uint8_t(fdc.wdel);
        s->missing = s->bad = 0;
    }
    fdc.buf = s->data.data();
    fdc.len = int(s->data.size());
    fdc.idx = 0;
    if (fdc.writing) {
        fdc.drq = true;
        fdc.deadline = now() + FIRST_T;
    } else {
        fdc.drq = false;
        fdc.drqAt = now() + 2000 + now() % 1024;
    }
    fdc.status = 0x03 | (!fdc.writing && s->deleted ? 0x20 : 0);
}

void Max80::fdcCommand(uint8_t cmd) {
    regCommit(true);
    if (!fdc.d8) fdc.intrq = false;
    fdc.t1err = 0;
    fdc.lost = 0;
    fdc.drqAt = 0;
    fdc.raPend = 0;
    fdc.fi = 0;
    fdc.cur = nullptr;
    fdc.sideCmp = -1;
    if ((cmd & 0xF0) == 0xD0) {        // force interrupt
        if (!fdc.busy) { fdc.drq = false; fdc.type1 = true; type1Status(); }
        fdc.busy = false;
        fdc.wtrack = 0;
        fdc.status &= ~0x01;
        fdc.buf = nullptr;
        fdc.fi = cmd & 0x0F;
        if (!fdc.fi) fdc.d8 = 0;
        if (cmd & 0x08) { fdc.intrq = true; fdc.d8 = 1; }
        fdc.fiIndex = fdc.drive >= 0 ? (now() / revT() + 1) * revT() : 0;
        return;
    }
    if (!(cmd & 0x80)) {               // type I: restore, seek, step
        int d = fdc.drive, move = 0;
        fdc.type1 = true;
        fdc.headLoaded = (cmd & 0x08) != 0;
        switch (cmd >> 4) {
            case 0: fdc.track = 0; break;
            case 1: move = fdc.data - fdc.track; fdc.track = fdc.data; break;
            default:
                if ((cmd >> 5) == 2) fdc.dir = 1;
                else if ((cmd >> 5) == 3) fdc.dir = -1;
                move = fdc.dir;
                if (cmd & 0x10) fdc.track = uint8_t(fdc.track + fdc.dir);
                break;
        }
        if (d >= 0 && d < 4) {
            int to = (cmd >> 4) == 0 ? 0 : fdc.pos[d] + move;
            fdc.pos[d] = std::clamp(to, 0, MAXCYL - 1);
        }
        if (!onConnector() && (cmd >> 4) == 0) fdc.t1err = 0x10;
        if ((cmd & 0x04) && !fdc.t1err) {
            Track* t = curTrack();
            if (!t || !turning() || t->cylId != fdc.track) fdc.t1err = 0x10;
        }
        type1Status();
        fdc.busy = false;
        fdc.intrq = true;
        return;
    }
    fdc.type1 = false;
    fdc.headLoaded = true;
    if (!fdcReady()) { fdcDone(0x80); return; }
    if (!turning()) {     // 5-inch, no disk or stopped: busy until forced
        fdc.busy = true;
        fdc.drq = false;
        fdc.buf = nullptr;
        fdc.wtrack = 0;
        fdc.status = 0x01;
        return;
    }
    if (((cmd >> 5) == 5 || (cmd & 0xF0) == 0xF0) && disks[fdc.drive].wprot) { fdcDone(0x40); return; }
    switch (cmd >> 5) {
        case 4: case 5:                // read / write sector
            fdc.busy = true;
            fdc.writing = cmd & 0x20;
            fdc.wdel = fdc.writing && (cmd & 1);
            fdc.multi = cmd & 0x10;
            fdc.sideCmp = (cmd & 0x02) ? (cmd >> 3) & 1 : -1;
            startSector();
            break;
        case 6: {                      // read address
            Track* t = curTrack();
            if (!t || t->sec.empty()) { fdcDone(0x10); break; }
            Sector& s = t->sec[size_t(t->rot++) % t->sec.size()];
            int size = int(s.data.size());
            int code = size == 128 ? 0 : size == 256 ? 1 : size == 512 ? 2 : 3;
            uint8_t id[8] = { 0xA1, 0xA1, 0xA1, 0xFE, uint8_t(t->cylId), uint8_t(t->headId), s.id, uint8_t(code) };
            int pre = fdc.dd ? 0 : 3;
            uint16_t crc = crc16(0xFFFF, id + pre, 8 - pre);
            memcpy(fdc.idbuf, id + 4, 4);
            fdc.idbuf[4] = crc >> 8;
            fdc.idbuf[5] = crc & 0xFF;
            fdc.buf = fdc.idbuf;
            fdc.len = 6;
            fdc.idx = 0;
            fdc.writing = 0;
            fdc.multi = 0;
            fdc.busy = true;
            fdc.drq = true;
            fdc.deadline = now() + FIRST_T;
            fdc.status = 0x03;
            fdc.raPend = 1;
            fdc.raVal = uint8_t(t->cylId);
            break;
        }
        case 7:                        // read track (E0), write track (F0)
            fdc.len = trackBytes();
            fdc.idx = 0;
            fdc.writing = cmd & 0x10;
            fdc.wtrack = fdc.writing;
            fdc.wtDrive = fdc.drive;
            fdc.multi = 0;
            if (!fdc.writing) streamFromTrack(curTrack(), trackbuf.data(), fdc.len);
            else memset(trackbuf.data(), 0, fdc.len);
            fdc.buf = trackbuf.data();
            fdc.busy = true;
            fdc.drq = true;
            fdc.deadline = now() + FIRST_T;
            fdc.status = 0x03;
            break;
    }
}

void Max80::byteDone(bool lost) {
    uint8_t rtype = fdc.writing ? 0 : (fdc.status & 0x20) | (fdc.cur && fdc.cur->bad ? 0x08 : 0);
    if (++fdc.idx < fdc.len) {
        fdc.deadline = lost ? fdc.deadline + byteT() : now() + byteT();
        return;
    }
    if (fdc.wtrack) {
        fdc.wtrack = 0;
        if (fdc.drive == fdc.wtDrive && curDisk()) {
            trackFromStream(disks[fdc.drive].trk[fdc.pos[fdc.drive]][fdc.side], trackbuf.data(), fdc.len);
            disks[fdc.drive].changed = true;
        }
        fdcDone(0);
        return;
    }
    if (fdc.multi && !(rtype & 0x08)) {
        fdc.sector++;
        startSector();
        return;
    }
    fdcDone(rtype);
}

void Max80::fdcTick() {
    regCommit(false);
    if ((fdc.fi & 0x04) && turning() && now() >= fdc.fiIndex) {
        fdc.intrq = true;
        fdc.fiIndex += (now() - fdc.fiIndex) / revT() * revT() + revT();
    }
    if (fdc.drqAt && now() >= fdc.drqAt) {
        fdc.drq = true;
        fdc.deadline = fdc.drqAt + byteT();
        fdc.drqAt = 0;
    }
    while (fdc.drq && fdc.buf && now() > fdc.deadline) {
        fdc.lost = 1;
        fdc.status |= 0x04;
        if (fdc.wtrack && fdc.idx == 0) { fdc.wtrack = 0; fdcDone(0); break; }
        if (fdc.writing) fdc.buf[fdc.idx] = 0;
        byteDone(true);
    }
}

uint8_t Max80::fdcRead(int reg) {
    fdcTick();
    switch (reg) {
        case 0:
            if (!fdc.fi && !fdc.d8) fdc.intrq = false;
            if (fdc.type1) { type1Status(); return fdc.status | (fdc.busy ? 1 : 0); }
            return (fdc.status & ~0x83) | (fdcReady() ? 0 : 0x80) | (fdc.busy ? 1 : 0) | (fdc.drq ? 2 : 0);
        case 1: return fdc.track;
        case 2: return fdc.sector;
        default:
            if (fdc.drq && fdc.buf && !fdc.writing) { fdc.data = fdc.buf[fdc.idx]; byteDone(false); }
            else if (!fdc.buf) fdc.drq = false;
            return fdc.data;
    }
}

void Max80::fdcWrite(int reg, uint8_t v) {
    fdcTick();
    switch (reg) {
        case 0: fdcCommand(v); break;
        case 1: if (trkPend < 0) { trkPend = v; trkAt = now() + regCommitT(); } break;
        case 2: if (secPend < 0) secAt = now() + regCommitT(); secPend = v; break;
        default:
            fdc.data = v;
            if (fdc.drq && fdc.buf && fdc.writing) { fdc.buf[fdc.idx] = v; byteDone(false); }
            else if (!fdc.buf) fdc.drq = false;
            break;
    }
}

void Max80::mlatchWrite(uint8_t v) {
    bool wasReady = fdcReady();
    switch (v & 0x0F) {
        case 1: fdc.drive = 0; break;
        case 2: fdc.drive = 1; break;
        case 4: fdc.drive = 2; break;
        case 8: fdc.drive = 3; break;
        default: fdc.drive = -1; break;
    }
    fdc.side = (v >> 4) & 1;
    fdc.dd = (v >> 6) & 1;
    fdc.eight = (v >> 5) & 1;
    if (!fdc.eight) motorUntil = now() + uint64_t(CLOCK) / 1000 * 3146;   // 192 ticks
    if (((fdc.fi & 0x02) && wasReady && !fdcReady()) || ((fdc.fi & 0x01) && !wasReady && fdcReady()))
        fdc.intrq = true;
}

// ------------------------------------------------------------------ .IMD images

bool Max80::parseImd(Disk& d, const uint8_t* b, size_t n) {
    d = Disk();
    size_t i = 0;
    if (n < 4 || memcmp(b, "IMD", 3) != 0) return false;
    while (i < n && b[i] != 0x1A) i++;
    i++;
    while (i + 5 <= n) {
        int mode = b[i], cyl = b[i + 1], head = b[i + 2], ns = b[i + 3];
        if (b[i + 4] > 6 || mode > 5 || (head & 0x3E) || cyl >= MAXCYL) return false;
        size_t size = size_t(128) << b[i + 4];
        i += 5;
        if (i + ns > n) return false;
        const uint8_t* smap = b + i; i += ns;
        const uint8_t *cmap = nullptr, *hmap = nullptr;
        if (head & 0x80) { if (i + ns > n) return false; cmap = b + i; i += ns; }
        if (head & 0x40) { if (i + ns > n) return false; hmap = b + i; i += ns; }
        if (!ns) continue;
        Track& t = d.trk[cyl][head & 1];
        if (t.present) return false;
        t.present = true;
        t.mfm = mode >= 3;
        t.fast = mode % 3 == 0;
        t.cylId = cmap ? cmap[0] : cyl;
        t.headId = hmap ? hmap[0] : (head & 1);
        t.sec.resize(ns);
        for (int s = 0; s < ns; s++) {
            if (i >= n) return false;
            int kind = b[i++];
            if (kind > 8) return false;
            size_t need = kind == 0 ? 0 : (kind & 1) ? size : 1;
            if (i + need > n) return false;
            Sector& sp = t.sec[s];
            sp.id = smap[s];
            sp.missing = kind == 0;
            sp.bad = kind >= 5;
            if (kind == 0) sp.data.assign(size, 0xE5);
            else if (kind & 1) { sp.data.assign(b + i, b + i + size); i += size; }
            else sp.data.assign(size, b[i++]);
            sp.deleted = kind == 3 || kind == 4 || kind == 7 || kind == 8;
        }
    }
    d.one = true;
    bool any = false, tracks = false;
    for (int c = 0; c < MAXCYL; c++) {
        if (d.trk[c][1].present) d.one = false;
        if (d.trk[c][0].present) any = true;
        if (d.trk[c][0].present || d.trk[c][1].present) tracks = true;
    }
    if (!tracks) {          // just the header: a blank, unformatted disk (both sides) for FORMAT
        d.one = false;
        any = true;
    }
    d.loaded = any;
    return any;
}

std::vector<uint8_t> Max80::blankImd() {
    const char* hdr = "IMD 1.18: 01/01/2026 00:00:00\r\nBlank disk made by Kilobyte (LOBO MAX-80)\r\n\x1a";
    return std::vector<uint8_t>(hdr, hdr + strlen(hdr));
}

// DMK: a 16-byte header, then each raw track behind 64 ID pointers (bit 15
// double density, low 14 bits the FEh's offset). Single-density bytes are
// stored twice unless header byte 4 bit 6 or 7 says otherwise.
bool Max80::parseDmk(Disk& d, const uint8_t* b, size_t n) {
    d = Disk();
    if (n < 16) return false;
    int ntracks = b[1], tlen = b[2] | b[3] << 8, flags = b[4];
    if (ntracks == 0 || ntracks > MAXCYL * 2 || tlen < 128 || tlen > 0x4000) return false;
    int sides = (flags & 0x10) ? 1 : 2;
    bool sdOnce = flags & 0xC0;
    bool fast = tlen > 0x2000;      // 8-inch tracks are about 10K
    for (int t = 0; t < ntracks * sides; t++) {
        size_t baseOff = 16 + size_t(t) * tlen;
        if (baseOff + tlen > n) break;
        const uint8_t* trk = b + baseOff;
        int cyl = sides == 2 ? t / 2 : t, head = sides == 2 ? t % 2 : 0;
        if (cyl >= MAXCYL) break;
        Track tr;
        for (int e = 0; e < 64; e++) {
            int ptr = trk[e * 2] | trk[e * 2 + 1] << 8;
            if (!ptr) break;
            bool dd = ptr & 0x8000;
            int off = ptr & 0x3FFF, step = dd || sdOnce ? 1 : 2;
            auto at = [&](int k) -> int { int i = off + k * step; return i < tlen ? trk[i] : -1; };
            if (off < 128 || at(0) != 0xFE) continue;
            uint8_t idf[8] = { 0xA1, 0xA1, 0xA1 };
            bool bad = false;
            for (int k = 0; k < 5; k++) { int v = at(k); if (v < 0) bad = true; idf[3 + k] = uint8_t(v); }
            if (bad || at(6) < 0) continue;
            int pre = dd ? 0 : 3;
            if (crc16(0xFFFF, idf + pre, 8 - pre) != (at(5) << 8 | at(6))) continue;
            int size = 128 << (idf[7] & 3), k = 7;
            while (k < 7 + 64 && !(at(k) >= 0xF8 && at(k) <= 0xFB)) k++;
            if (k >= 7 + 64 || at(k + 2 + size) < 0) continue;
            Sector s;
            s.id = idf[6];
            int mark = at(k);
            s.deleted = mark == 0xF8 || mark == 0xF9;
            s.data.resize(size);
            for (int q = 0; q < size; q++) s.data[q] = uint8_t(at(k + 1 + q));
            std::vector<uint8_t> chk = { 0xA1, 0xA1, 0xA1, uint8_t(mark) };
            uint16_t c = crc16(crc16(0xFFFF, chk.data() + pre, 4 - pre), s.data.data(), size);
            s.bad = c != (at(k + 1 + size) << 8 | at(k + 2 + size));
            if (tr.sec.empty()) { tr.cylId = idf[4]; tr.headId = idf[5]; tr.mfm = dd; }
            tr.sec.push_back(std::move(s));
        }
        if (tr.sec.empty()) continue;
        tr.present = true;
        tr.fast = fast;
        d.trk[cyl][head] = std::move(tr);
    }
    d.one = true;
    bool any = false;
    for (int c = 0; c < MAXCYL; c++) {
        if (d.trk[c][1].present) d.one = false;
        if (d.trk[c][0].present) any = true;
    }
    d.loaded = any;
    return any;
}

std::vector<uint8_t> Max80::writeImd(const Disk& d) {
    std::vector<uint8_t> o;
    const char* hdr = "IMD 1.18: 01/01/2026 00:00:00\r\nWritten by Kilobyte (LOBO MAX-80)\r\n\x1a";
    o.insert(o.end(), hdr, hdr + strlen(hdr));
    for (int c = 0; c < MAXCYL; c++)
        for (int h = 0; h < 2; h++) {
            const Track& t = d.trk[c][h];
            if (!t.present || t.sec.empty()) continue;
            size_t size = t.sec[0].data.size();
            int code = 0;
            while ((size_t(128) << code) < size) code++;
            bool mixed = false;
            for (auto& s : t.sec) if (s.data.size() != size) mixed = true;
            if (mixed) continue;
            bool cmap = t.cylId != c, hmap = t.headId != h;
            o.push_back(uint8_t(t.mfm * 3 + (t.fast ? 0 : 2)));
            o.push_back(uint8_t(c));
            o.push_back(uint8_t(h | (cmap ? 0x80 : 0) | (hmap ? 0x40 : 0)));
            o.push_back(uint8_t(t.sec.size()));
            o.push_back(uint8_t(code));
            for (auto& s : t.sec) o.push_back(s.id);
            if (cmap) for (size_t s = 0; s < t.sec.size(); s++) o.push_back(uint8_t(t.cylId));
            if (hmap) for (size_t s = 0; s < t.sec.size(); s++) o.push_back(uint8_t(t.headId));
            for (auto& s : t.sec) {
                if (s.missing) { o.push_back(0); continue; }
                bool same = std::all_of(s.data.begin(), s.data.end(), [&](uint8_t x) { return x == s.data[0]; });
                o.push_back(uint8_t((same ? 2 : 1) + (s.deleted ? 2 : 0) + (s.bad ? 4 : 0)));
                if (same) o.push_back(s.data[0]);
                else o.insert(o.end(), s.data.begin(), s.data.end());
            }
        }
    return o;
}

bool Max80::loadDrive(int d, const uint8_t* data, size_t len, std::string& err) {
    if (d < 0 || d > 1) return false;
    if (fdc.buf && fdc.drive == d) fdcDone(0);
    Disk nd;
    bool imd = len >= 3 && memcmp(data, "IMD", 3) == 0;
    if (!(imd ? parseImd(nd, data, len) : parseDmk(nd, data, len))) {
        err = "That isn't an .IMD or .DMK disk image the MAX-80 can read";
        return false;
    }
    disks[d] = std::move(nd);
    return true;
}

bool Max80::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext != "imd" && ext != "dmk") { err = "The MAX-80 takes .IMD and .DMK floppy images"; return false; }
    if (!loadDrive(0, data, len, err)) return false;
    if (autoStart) powerOn();
    return true;
}

bool Max80::driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    if (ext != "imd" && ext != "dmk") { err = "The MAX-80 takes .IMD and .DMK floppy images"; return false; }
    if (d == 0 && fdc.buf && fdc.drive == 0) fdcDone(0);
    if (d == 1 && fdc.buf && fdc.drive == 1) fdcDone(0);
    return loadDrive(d, data, len, err);
}

std::vector<uint8_t> Max80::driveImage(int d) {
    if (d < 0 || d > 1 || !disks[d].loaded) return {};
    return writeImd(disks[d]);
}

void Max80::driveEject(int d) {
    if (d < 0 || d > 1) return;
    if (fdc.buf && fdc.drive == d) fdcDone(0);
    disks[d] = Disk();
}

std::vector<uint8_t> Max80::diskImage() {
    if (!disks[0].loaded) return {};
    return writeImd(disks[0]);
}

void Max80::diskEject() {
    if (fdc.buf && fdc.drive == 0) fdcDone(0);
    disks[0] = Disk();
}

int Max80::getOption(int id) const {
    switch (id) {
        case OPT_DISK_LOADED: return disks[0].loaded ? 1 : 0;
        case OPT_DISK_MODIFIED: return disks[0].changed ? 1 : 0;
        case OPT_DRIVE_BUSY: return fdc.busy ? 1 : 0;
        default: return 0;
    }
}

// ------------------------------------------------------------------ keyboard

void Max80::setKey(int key, bool down) {
    if (key < 0 || key >= 64) return;
    if (down) keys[key >> 3] |= uint8_t(1 << (key & 7));
    else keys[key >> 3] &= uint8_t(~(1 << (key & 7)));
}

bool Max80::keyFor(int ch, int& row, int& bit, bool& shift, bool& ctrl) const {
    static const char* row3 = "[\\]^_";
    static const char* row5 = "89:;,-./";
    static const char* shifted = "!\"#$%&'()*+<=>?";
    static const char* unshift = "1234567890:;,-./";
    shift = ctrl = false;
    if (ch >= 'a' && ch <= 'z') { row = (ch - 'a' + 1) / 8; bit = (ch - 'a' + 1) % 8; return true; }
    if (ch >= 'A' && ch <= 'Z') { keyFor(ch - 'A' + 'a', row, bit, shift, ctrl); shift = true; return true; }
    if (ch == '\r' || ch == '\n') { row = 6; bit = 0; return true; }
    if (ch == '\b') { row = 6; bit = 1; return true; }
    if (ch == 3) { row = 6; bit = 2; return true; }
    if (ch == 0x1B) { row = 7; bit = 5; return true; }
    if (ch >= 1 && ch <= 26) { keyFor(ch - 1 + 'a', row, bit, shift, ctrl); shift = false; ctrl = true; return true; }
    if (ch == '@') { row = 0; bit = 0; return true; }
    if (ch == ' ') { row = 6; bit = 7; return true; }
    if (ch && strchr("`{|}~", ch)) { keyFor(ch ^ 0x20, row, bit, shift, ctrl); shift = true; return true; }
    if (ch >= '0' && ch <= '7') { row = 4; bit = ch - '0'; return true; }
    if (ch && strchr(row5, ch)) { row = 5; bit = int(strchr(row5, ch) - row5); return true; }
    if (ch && strchr(row3, ch)) { row = 3; bit = 3 + int(strchr(row3, ch) - row3); return true; }
    if (ch && strchr(shifted, ch)) {
        int i = int(strchr(shifted, ch) - shifted);
        keyFor(unshift[i < 9 ? i : i + 1], row, bit, shift, ctrl);
        shift = true;
        return true;
    }
    return false;
}

void Max80::typeStep() {
    if (typePhase > 0 && --typePhase > 0) return;
    memset(typed, 0, sizeof typed);
    if (typeDown) { typeDown = false; typePhase = 3; return; }
    while (!typeQueue.empty()) {
        int ch = uint8_t(typeQueue[0]);
        typeQueue.erase(0, 1);
        if (ch == 0x01) { typePhase = 60; return; }   // a second's pause
        int row, bit; bool shift, ctrl;
        if (!keyFor(ch, row, bit, shift, ctrl)) continue;
        typed[row] |= uint8_t(1 << bit);
        if (shift) typed[7] |= 0x01;
        if (ctrl) typed[7] |= 0x80;
        typeDown = true;
        typePhase = 3;
        return;
    }
}

// ------------------------------------------------------------------ video

uint8_t Max80::glyphRow(uint8_t b, int r) const {
    if (b < 0x80) return r < 8 ? font1[b * 8 + r] : 0;
    return r < 8 ? font2[(b & 0x3F) * 8 + r] : font2[512 + (b & 0x3F) * 8 + r - 8];
}

void Max80::render() {
    for (auto& p : fb) p = BLACK;
    int htotal = crtc[0] + 1, cols = crtc[1], rows = crtc[6] & 0x7F;
    int mode = crtc[8] & 3, lines = (crtc[9] & 0x1F) + 1;
    int rowh = mode == 1 ? lines * 2 : lines;
    if (htotal < 2 || cols == 0 || rows == 0) return;
    cols = std::min(cols, 80);
    int start = crtc[12] << 8 | crtc[13];
    int x0 = 16 + (640 - cols * 8) / 2;
    int y0 = std::max(0, (H - rows * rowh) / 2);
    for (int r = 0; r < rows; r++)
        for (int c = 0; c < cols; c++) {
            int shown = c, half = 0;
            if (vlatch & 8) { shown = c & ~1; half = c & 1; }
            int addr = (start + r * crtc[1] + shown) & 0x7FF;
            uint8_t b = video[addr];
            for (int l = 0; l < rowh; l++) {
                int y = y0 + r * rowh + l;
                if (y >= H) break;
                int ra = (mode == 1 ? l / 2 : l) & 15;
                uint8_t bits = glyphRow(b, ra);
                uint32_t* p = &fb[y * W + x0 + c * 8];
                for (int d = 0; d < 8; d++) {
                    int bit = (vlatch & 8) ? 7 - (half * 8 + d) / 2 : 7 - d;
                    p[d] = (bits >> bit & 1) ? GREEN : BLACK;
                }
            }
        }
}

std::string Max80::screenText() const {
    std::string s;
    int cols = crtc[1] ? std::min<int>(crtc[1], 80) : 80, rows = (crtc[6] & 0x7F) ? (crtc[6] & 0x7F) : 24;
    int start = crtc[12] << 8 | crtc[13];
    for (int r = 0; r < rows; r++) {
        std::string line;
        for (int c = 0; c < cols; c++) {
            uint8_t b = video[(start + r * crtc[1] + c) & 0x7FF] & 0x7F;
            line += (b >= 0x20 && b < 0x7F) ? char(b) : (b < 0x20 ? char(b + 0x40) : ' ');
        }
        while (!line.empty() && line.back() == ' ') line.pop_back();
        s += line + "\n";
    }
    return s;
}

// ------------------------------------------------------------------ frame

int Max80::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    typeStep();
    const int perFrame = CLOCK / 60;
    const double perCycle = double(SAMPLE_RATE) / CLOCK;
    const double tone = 15625.0 / 8.0 / SAMPLE_RATE;
    int n = 0;
    cpu.t = 0;
    while (cpu.t < perFrame) {
        int32_t t0 = cpu.t;
        cpu.step();
        if (now() >= tickCycle(ticks + 1)) { ticks++; tickFlag = true; }
        if (tickFlag) cpu.interrupt(0xFE);
        sampleAcc += (cpu.t - t0) * perCycle;
        while (sampleAcc >= 1.0) {
            sampleAcc -= 1.0;
            int16_t v = 0;
            if (now() < beepEnd) {
                phase += tone;
                if (phase >= 1.0) phase -= 1.0;
                v = phase < 0.5 ? 5000 : -5000;
            }
            if (n < maxSamples) audio[n++] = v;
        }
    }
    base += uint64_t(cpu.t);
    cpu.t = 0;
    frames++;
    render();
    memcpy(pixels, fb, sizeof fb);
    return n;
}

// ------------------------------------------------------------------ state

std::vector<uint8_t> Max80::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_MAX80);
    w.cpu(cpu);
    for (int c = 0; c < 4; c++) w.bytes(ram[c], 0x8000);
    w.bytes(video, sizeof video); w.bytes(font1, sizeof font1); w.bytes(font2, sizeof font2);
    w.u32(uint32_t(base)); w.u32(uint32_t(base >> 32));
    w.u32(uint32_t(ticks)); w.u32(uint32_t(ticks >> 32));
    w.u8(vlatch); w.u8(pioA); w.u8(pioB); w.u8(pioMask[0]); w.u8(pioMask[1]);
    w.bytes(crtc, sizeof crtc); w.u8(crtcIdx); w.u8(tickFlag); w.u8(dipsw);
    w.u8(fdc.track); w.u8(fdc.sector); w.u8(fdc.data); w.u8(uint8_t(fdc.drive + 1));
    w.u8(uint8_t(fdc.side)); w.u8(uint8_t(fdc.dd)); w.u8(uint8_t(fdc.eight));
    for (int i = 0; i < 4; i++) w.u8(uint8_t(fdc.pos[i]));
    w.u8(uint8_t(fdc.dir + 1)); w.u8(fdc.type1); w.u8(fdc.headLoaded);
    for (int d = 0; d < 2; d++) {
        std::vector<uint8_t> img = disks[d].loaded ? writeImd(disks[d]) : std::vector<uint8_t>();
        w.u32(uint32_t(img.size()));
        w.bytes(img.data(), img.size());
        w.u8(disks[d].changed);
    }
    return w.v;
}

bool Max80::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_MAX80) return false;
    r.cpu(cpu);
    for (int c = 0; c < 4; c++) r.bytes(ram[c], 0x8000);
    r.bytes(video, sizeof video); r.bytes(font1, sizeof font1); r.bytes(font2, sizeof font2);
    base = r.u32(); base |= uint64_t(r.u32()) << 32;
    ticks = r.u32(); ticks |= uint64_t(r.u32()) << 32;
    vlatch = r.u8(); pioA = r.u8(); pioB = r.u8(); pioMask[0] = r.u8(); pioMask[1] = r.u8();
    r.bytes(crtc, sizeof crtc); crtcIdx = r.u8(); tickFlag = r.u8(); dipsw = r.u8();
    Fdc f; fdc = f;
    fdc.track = r.u8(); fdc.sector = r.u8(); fdc.data = r.u8(); fdc.drive = int(r.u8()) - 1;
    fdc.side = r.u8(); fdc.dd = r.u8(); fdc.eight = r.u8();
    for (int i = 0; i < 4; i++) fdc.pos[i] = r.u8();
    fdc.dir = int(r.u8()) - 1; fdc.type1 = r.u8(); fdc.headLoaded = r.u8();
    trkPend = secPend = -1;
    for (int d = 0; d < 2; d++) {
        uint32_t n = r.u32();
        if (!r.ok || r.i + n > r.n) return false;
        if (n) parseImd(disks[d], data + r.i, n); else disks[d] = Disk();
        r.i += n;
        disks[d].changed = r.u8();
    }
    motorUntil = 0;
    cpu.t = 0;
    memset(keys, 0, sizeof keys);
    memset(typed, 0, sizeof typed);
    typeQueue.clear();
    return r.ok;
}
