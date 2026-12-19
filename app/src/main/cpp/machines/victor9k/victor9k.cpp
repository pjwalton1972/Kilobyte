// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "victor9k.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstring>

namespace {

const uint8_t GCR5[16] = {0x0A, 0x0B, 0x12, 0x13, 0x0E, 0x0F, 0x16, 0x17, 0x09, 0x19, 0x1A, 0x1B, 0x0D, 0x1D, 0x1E, 0x15};
const int CELL_SIZE[9] = {1789, 1896, 2009, 2130, 2272, 2428, 2613, 2847, 2961};
const int SPT[2][80] = {
    {19, 19, 19, 19, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17,
     16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 14, 14, 14, 14, 14, 14,
     14, 14, 14, 14, 14, 14, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 12, 12, 12, 12, 12, 12, 12, 12, 12},
    {18, 18, 18, 18, 18, 18, 18, 18, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 16, 16, 16, 16, 16, 16, 16, 16,
     16, 16, 16, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 13, 13,
     13, 13, 13, 13, 13, 13, 13, 13, 13, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 11, 11, 11, 11, 11}};
int zoneOf(int s, int c) {
    static const int Z0[9] = {0, 4, 16, 27, 38, 48, 60, 71, 80}, Z1[9] = {0, 0, 8, 19, 30, 40, 52, 63, 75};
    const int* z = s ? Z1 : Z0;
    int zone = 0;
    for (int i = 0; i < 9; i++) if (c >= z[i]) zone = i;
    if (!s && zone == 8) zone = 7;
    return zone;
}
inline int bitOf(int v, int n) { return (v >> n) & 1; }
inline uint8_t gcrDecode(uint8_t e, uint16_t i) {
    return uint8_t((bitOf(e, 6) << 7) | (bitOf(i, 7) << 6) | (e & 0x33) | (bitOf(e, 2) << 3) | (i & 0x04));
}
inline uint16_t gcrEncode(uint8_t e, uint16_t i) {
    return uint16_t(((e & 0xC0) << 2) | (i & 0x80) | ((e & 0x3C) << 1) | (i & 0x04) | (e & 0x03));
}

}  // namespace

Victor9k::Victor9k(const uint8_t* roms, size_t len) : cpu(this) {
    memset(rom, 0xFF, sizeof rom); memset(gcrRom, 0xFF, sizeof gcrRom);
    memset(scpRom, 0, sizeof scpRom); memset(kbRom, 0, sizeof kbRom);
    if (len >= 0x2000) memcpy(rom, roms, 0x2000);
    if (len >= 0x2800) memcpy(gcrRom, roms + 0x2000, 0x800);
    if (len >= 0x2C00) memcpy(scpRom, roms + 0x2800, 0x400);
    if (len >= 0x3000) memcpy(kbRom, roms + 0x2C00, 0x400);
    // As MAME does: skip the SCP self test and the ROM checksum check.
    rom[0x11AB] = 0xC3;
    for (int i = 0x1D51; i <= 0x1D54; i++) rom[i] = 0x90;

    kbCpu = std::make_unique<Mcs48>(kbRom, 0x400, 64);
    kbCpu->p1In = [this]() {
        uint8_t d = 0xFF;
        auto row = [&](int r) { uint8_t v = 0xFF; for (int b = 0; b < 8; b++) if (keys[r * 8 + b]) v &= uint8_t(~(1 << b)); return v; };
        if (keyLatch < 12) d &= row(keyLatch);
        if (!y12) d &= row(12);
        return d;
    };
    kbCpu->p1Out = [this](uint8_t v) { kbP1 = v; };
    kbCpu->p2Out = [this](uint8_t v) {
        if (!(v & 1)) { keyLatch = kbP1 & 15; y12 = v & 4; }
        kbrdy = v & 2;
        kbdata = v & 8;
        via2.setCB1(kbrdy);
        via2.setCB2(kbdata);
    };
    kbCpu->t1In = [this]() { return kbT1(); };

    scp = std::make_unique<Mcs48>(scpRom, 0x400, 64);
    scp->p1In = [this]() {
        uint8_t l0 = uint8_t((via4.ora & via4.ddra) | ~via4.ddra) & 15, l1 = uint8_t((via4.orb & via4.ddrb) | ~via4.ddrb) & 15;
        return uint8_t((l1 << 4) | l0);
    };
    scp->p1Out = [this](uint8_t v) { scpP1 = v; };
    scp->p2In = [this]() {
        uint8_t out = uint8_t((via6.orb & via6.ddrb) | ~via6.ddrb);
        return uint8_t(0x3F | ((out & 1) << 6) | ((out & 2) << 6));
    };
    scp->p2Out = [this](uint8_t v) {
        scpP2 = v;
        for (int d = 0; d < 2; d++) {
            bool start = v & (d ? 4 : 1), stop = v & (d ? 8 : 2);
            if (start && !stop) motor[d] = true;
            else if (stop) motor[d] = false;
        }
    };
    scp->busOut = [this](uint8_t v) {
        if (scpP2 & 0x20) da[0] = v;
        if (scpP2 & 0x10) da[1] = v;
    };
    scp->t0In = [this]() { return tach[0]; };
    scp->t1In = [this]() { return tach[1]; };
    reset();
}

void Victor9k::reset() {
    cpu.reset();
    pic = Pic();
    hdPhase = HD_FREE; hdBus = 0; hdCtrl = 0; hdIrq = false; hdDma = 0;
    for (auto& p : pit) p = PitCh();
    memset(crtc, 0, sizeof crtc);
    for (Via6522* v : {&via1, &via2, &via3, &via4, &via5, &via6}) v->reset();
    via1.inB = 0xDF;                     // the printer: not busy (PB5), ACK and SELECT high
    kbCpu->reset();
    scp->reset();
    scpReset = true;
    motor[0] = motor[1] = false;
    shift = 0; bitCounter = 0; syncBitCounter = 0; syncByteCounter = 0;
    brdy = syncLine = synLine = lbrdy = true;
    cpu.testAsserted = false;
    memset(keys, 0, sizeof keys);
}

int Victor9k::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return 1;
        case OPT_DISK_LOADED: return disk.empty() && hdd.empty() ? 0 : 1;
        case OPT_DISK_MODIFIED: {
            if (!disk.empty()) { for (auto& t : tracks) if (t.dirty) return 1; return diskDirty ? 1 : 0; }
            return hddDirty ? 1 : 0;
        }
        case OPT_DRIVE_BUSY: return motor[0] ? 1 : 0;
        default: return 0;
    }
}

void Victor9k::setKey(int key, bool down) {
    if (key >= 0 && key < 13 * 8) keys[key] = down;
}

bool Victor9k::kbT1() {
    bool via2irq = via2.irq();
    bool kback = !(!(kbrdy && !via2irq) && !(kbackctl && via2irq));
    return !kback;
}

// ------------------------------------------------------------------ 8259 / 8253

void Victor9k::Pic::write(int a, uint8_t v) {
    if (a == 0) {
        if (v & 0x10) { icw1 = v; imr = 0; isr = 0; irr = 0; icwStep = 1; return; }
        if (v & 0x08) { readIsr = (v & 3) == 3; return; }                 // OCW3
        if ((v & 0xE0) == 0x20) {                                            // non-specific EOI
            for (int i = 0; i < 8; i++) if (isr & (1 << i)) { isr &= uint8_t(~(1 << i)); break; }
        } else if ((v & 0xE0) == 0x60) isr &= uint8_t(~(1 << (v & 7)));    // specific EOI
        return;
    }
    switch (icwStep) {
        case 1: vec = v & 0xF8; icwStep = (icw1 & 2) ? ((icw1 & 1) ? 3 : 0) : 2; break;
        case 2: icwStep = (icw1 & 1) ? 3 : 0; break;
        case 3: icwStep = 0; break;
        default: imr = v; break;
    }
}

uint8_t Victor9k::Pic::read(int a) const { return a ? imr : (readIsr ? isr : irr); }

void Victor9k::Pic::setIr(int n, bool level) {
    uint8_t bit = uint8_t(1 << n);
    if (level && !(lastIr & bit)) irr |= bit;                                // edge triggered
    if (level) lastIr |= bit; else lastIr &= uint8_t(~bit);
}

int Victor9k::Pic::pending() const {
    uint8_t req = irr & ~imr;
    for (int i = 0; i < 8; i++) {
        if (isr & (1 << i)) return -1;                                       // a higher priority is in service
        if (req & (1 << i)) return i;
    }
    return -1;
}

uint8_t Victor9k::Pic::ack() {
    int n = pending();
    if (n < 0) return uint8_t(vec | 7);
    irr &= uint8_t(~(1 << n));
    isr |= uint8_t(1 << n);
    return uint8_t(vec | n);
}

bool Victor9k::intr() { return pic.pending() >= 0; }
uint8_t Victor9k::inta() { return pic.ack(); }

void Victor9k::pitWrite(int a, uint8_t v) {
    if (a == 3) {
        int ch = v >> 6;
        if (ch == 3) return;
        PitCh& p = pit[ch];
        if (((v >> 4) & 3) == 0) { p.latch = p.count; p.latched = true; p.readLow = true; return; }
        p.rw = (v >> 4) & 3; p.mode = (v >> 1) & 7; p.lowNext = true; p.loaded = false;
        p.out = p.mode != 0;
        return;
    }
    PitCh& p = pit[a];
    if (p.rw == 1) p.reload = v;
    else if (p.rw == 2) p.reload = uint16_t(v << 8);
    else if (p.lowNext) { p.reload = uint16_t((p.reload & 0xFF00) | v); p.lowNext = false; return; }
    else { p.reload = uint16_t((p.reload & 0xFF) | (v << 8)); p.lowNext = true; }
    p.count = p.reload; p.loaded = true;
    if (p.mode == 0) p.out = false;
}

uint8_t Victor9k::pitRead(int a) {
    if (a == 3) return 0xFF;
    PitCh& p = pit[a];
    uint16_t v = p.latched ? p.latch : p.count;
    uint8_t r;
    if (p.rw == 1) r = uint8_t(v);
    else if (p.rw == 2) r = uint8_t(v >> 8);
    else { r = p.readLow ? uint8_t(v) : uint8_t(v >> 8); p.readLow = !p.readLow; }
    if (p.readLow || p.rw != 3) p.latched = false;
    return r;
}

void Victor9k::pitTick(int ch, int n) {
    PitCh& p = pit[ch];
    if (!p.loaded) return;
    int period = p.reload ? p.reload : 0x10000;
    for (int i = 0; i < n; i++) {
        switch (p.mode) {
            case 0: case 1:
                if (p.count == 1) p.out = true;
                p.count--;
                break;
            case 3: case 7:
                p.count = uint16_t(p.count - 2);
                if (p.count == 0 || p.count > period) { p.out = !p.out; p.count = uint16_t(period); }
                break;
            default:                                                          // mode 2: rate generator
                if (--p.count == 1) p.out = false;
                else if (p.count == 0) { p.out = true; p.count = uint16_t(period); }
                break;
        }
    }
}

// ------------------------------------------------------------------ memory

uint8_t Victor9k::read(uint32_t a) {
    a &= 0xFFFFF;
    if (a < RAM_SIZE) return ram[a];
    if (a < 0xE0000) return 0xFF;
    if (a >= 0xF8000) return rom[a & 0x1FFF];
    if (a >= 0xF0000 && a < 0xF2000) return vram[a & 0xFFF];
    switch (a & 0xFFFE0) {
        case 0xE0000: return pic.read(a & 1);
        case 0xE0020: return pitRead(a & 3);
        case 0xE0040: return mpscRead(a & 3);
        case 0xE8000: return (a & 1) ? (crtcSel < 18 ? crtc[crtcSel] : 0) : 0x00;
        case 0xE8020: return via1.read(a & 15);
        case 0xE8040: {
            via2.inA = uint8_t(0x3F | (kbdata ? 0x40 : 0) | (vsync ? 0x80 : 0));
            uint8_t v = via2.read(a & 15);
            updateIrqs();
            return v;
        }
        case 0xE8060: return 0;                                              // MC6852 (sound codec)
        case 0xE8080: return via3.read(a & 15);
        case 0xE80A0: fdcViaInputs(); return via4.read(a & 15);
        case 0xE80C0: fdcViaInputs(); return via6.read(a & 15);
        case 0xEF300: case 0xEF320: case 0xEF340: case 0xEF360: case 0xEF380: case 0xEF3A0: case 0xEF3C0: case 0xEF3E0:
            return hdRead(a & 0xFF);
        case 0xE80E0: {
            fdcViaInputs();
            lbrdy = true; cpu.testAsserted = false;
            return via5.read(a & 15);
        }
        default: return 0xFF;
    }
}

void Victor9k::write(uint32_t a, uint8_t v) {
    a &= 0xFFFFF;
    if (a < RAM_SIZE) { ram[a] = v; return; }
    if (a < 0xE0000) return;
    if (a >= 0xF0000 && a < 0xF2000) { vram[a & 0xFFF] = v; return; }
    switch (a & 0xFFFE0) {
        case 0xE0000: pic.write(a & 1, v); return;
        case 0xE0020: pitWrite(a & 3, v); return;
        case 0xE0040: mpscWrite(a & 3, v); return;
        case 0xE8000: if (a & 1) { if (crtcSel < 18) crtc[crtcSel] = v; } else crtcSel = v & 31; return;
        case 0xE8020: {
            // The parallel printer port: data on port A, STROBE on PB0; a byte
            // printed as STROBE goes low, then ACK (CA1) for the next.
            auto pb0 = [this] { return ((via1.orb & via1.ddrb) | ~via1.ddrb) & 1; };
            int before = pb0();
            via1.write(a & 15, v);
            if (before && !pb0()) { printer.put(uint8_t((via1.ora & via1.ddra) | ~via1.ddra)); via1.flagCA1(); updateIrqs(); }
            return;
        }
        case 0xE8040:
            via2.write(a & 15, v);
            kbackctl = ((via2.orb & via2.ddrb) | ~via2.ddrb) & 2;
            updateIrqs();
            return;
        case 0xE8080: via3.write(a & 15, v); return;
        case 0xE80A0: {
            via4.write(a & 15, v);
            uint8_t pa = uint8_t((via4.ora & via4.ddra) | ~via4.ddra), pb = uint8_t((via4.orb & via4.ddrb) | ~via4.ddrb);
            stepper(0, pa >> 4);
            stepper(1, pb >> 4);
            return;
        }
        case 0xE80C0: {
            via6.write(a & 15, v);
            uint8_t pa = uint8_t((via6.ora & via6.ddra) | ~via6.ddra);
            int newSide = (pa >> 4) & 1;
            if (newSide != side || ((pa >> 5) & 1) != drive) {
                side = newSide; drive = (pa >> 5) & 1;
            }
            bool run = (via6.ddrb & 4) && !(via6.orb & 4);
            if (run && scpReset) scp->reset();
            scpReset = !run;
            return;
        }
        case 0xE80E0:
            lbrdy = true; cpu.testAsserted = false;
            via5.write(a & 15, v);
            return;
        case 0xEF300: case 0xEF320: case 0xEF340: case 0xEF360: case 0xEF380: case 0xEF3A0: case 0xEF3C0: case 0xEF3E0:
            hdWrite(a & 0xFF, v);
            return;
        default: return;
    }
}

// ------------------------------------------------------------------ floppy

void Victor9k::stepper(int d, uint8_t st) {
    st &= 15;
    uint8_t old = stPhase[d];
    stPhase[d] = st;
    uint8_t pb = uint8_t((via6.orb & via6.ddrb) | ~via6.ddrb);
    if (pb & (d ? 0x80 : 0x40)) return;                                      // stepper disabled
    int t = 0;
    switch (old) {
        case 6: t = st == 0xA ? 1 : st == 5 ? -1 : 0; break;
        case 5: t = st == 6 ? 1 : st == 9 ? -1 : 0; break;
        case 9: t = st == 5 ? 1 : st == 0xA ? -1 : 0; break;
        case 0xA: t = st == 9 ? 1 : st == 6 ? -1 : 0; break;
    }
    cyl[d] = std::max(0, std::min(79, cyl[d] + t));
}

void Victor9k::fdcViaInputs() {
    bool rdy0 = scpP2 & 0x40, rdy1 = scpP2 & 0x80;
    via4.inA = uint8_t(scpP1 & 0x0F);
    via4.inB = uint8_t(scpP1 >> 4);
    via5.inA = gcrDecode(gcrE, gcrI);
    via6.inA = uint8_t((cyl[0] != 0 ? 0x02 : 0) | 0x08 | (syncLine ? 0x80 : 0));
    via6.inB = uint8_t((rdy0 ? 1 : 0) | (rdy1 ? 2 : 0) | 0x08 | (disk.empty() ? 0x10 : 0) | 0x40);
    uint8_t ddr = via6.ddrb, out = via6.orb;
    via5.setCA2((ddr & 1) ? (out & 1) : rdy0);
    via5.setCB2((ddr & 2) ? (out & 2) : rdy1);
}

Victor9k::Track& Victor9k::track(int s, int c) {
    if (tracks.empty()) tracks.resize(160);
    Track& t = tracks[s * 80 + c];
    if (!t.bits.empty()) return t;
    int zone = zoneOf(s, c);
    size_t total = size_t(200000000 / CELL_SIZE[zone]);
    std::vector<uint8_t>& b = t.bits;
    b.reserve(total);
    auto raw = [&](int n, uint32_t v) { for (int i = n - 1; i >= 0; i--) b.push_back(uint8_t((v >> i) & 1)); };
    auto gcr = [&](uint8_t v) { raw(5, GCR5[v >> 4]); raw(5, GCR5[v & 15]); };
    // Image offset: side 0's tracks, then side 1's.
    bool ds = disk.size() >= size_t(2391) * 512;
    long off = 0;
    if (s) for (int tt = 0; tt < 80; tt++) off += SPT[0][tt] * 512;
    for (int tt = 0; tt < c; tt++) off += SPT[s][tt] * 512;
    int n = SPT[s][c];
    bool present = !disk.empty() && (s == 0 || ds);
    for (int sec = 0; sec < n && present; sec++) {
        for (int i = 0; i < 15; i++) raw(10, 0x3FF);
        gcr(0x07);
        uint8_t tid = uint8_t(c + s * 0x80), sid = uint8_t(sec);
        gcr(tid); gcr(sid); gcr(uint8_t(tid + sid));
        for (int i = 0; i < 8; i++) raw(8, 0x55);
        for (int i = 0; i < 5; i++) raw(10, 0x3FF);
        gcr(0x08);
        uint16_t sum = 0;
        for (int i = 0; i < 512; i++) {
            long p = off + sec * 512 + i;
            uint8_t v = p < long(disk.size()) ? disk[p] : 0;
            sum = uint16_t(sum + v);
            gcr(v);
        }
        gcr(uint8_t(sum)); gcr(uint8_t(sum >> 8));
        for (int i = 0; i < 8; i++) raw(8, 0x55);
    }
    while (b.size() < total) b.push_back(uint8_t(b.size() & 1));
    b.resize(total);
    return t;
}

void Victor9k::flushTracks() {
    // Decode written tracks back into sectors.
    static int8_t INV[32];
    static bool init = false;
    if (!init) { memset(INV, -1, sizeof INV); for (int i = 0; i < 16; i++) INV[GCR5[i]] = int8_t(i); init = true; }
    bool ds = disk.size() >= size_t(2391) * 512;
    for (int idx = 0; idx < int(tracks.size()); idx++) {
        Track& t = tracks[idx];
        if (!t.dirty) continue;
        t.dirty = false;
        int s = idx / 80, c = idx % 80;
        if (s && !ds) continue;
        long off = 0;
        if (s) for (int tt = 0; tt < 80; tt++) off += SPT[0][tt] * 512;
        for (int tt = 0; tt < c; tt++) off += SPT[s][tt] * 512;
        const std::vector<uint8_t>& b = t.bits;
        size_t len = b.size();
        auto byteAt = [&](size_t p, int& v) {
            int hi = 0, lo = 0;
            for (int k = 0; k < 5; k++) hi = (hi << 1) | b[(p + k) % len];
            for (int k = 0; k < 5; k++) lo = (lo << 1) | b[(p + 5 + k) % len];
            if (INV[hi] < 0 || INV[lo] < 0) return false;
            v = (INV[hi] << 4) | INV[lo];
            return true;
        };
        int pendingSector = -1;
        int ones = 0;
        for (size_t p = 0; p < len + 6000; p++) {
            if (b[p % len]) { ones++; continue; }
            if (ones < 10) { ones = 0; continue; }
            ones = 0;
            int id;
            if (!byteAt(p, id)) continue;
            if (id == 0x07) {
                int tid, sid;
                if (byteAt(p + 10, tid) && byteAt(p + 20, sid) && tid == c + s * 0x80) pendingSector = sid;
            } else if (id == 0x08 && pendingSector >= 0 && pendingSector < SPT[s][c]) {
                uint8_t buf[512];
                bool ok = true;
                for (int i = 0; i < 512 && ok; i++) { int v; ok = byteAt(p + 10 + size_t(i) * 10, v); buf[i] = uint8_t(v); }
                long o = off + pendingSector * 512;
                if (ok && o + 512 <= long(disk.size()) && memcmp(&disk[o], buf, 512) != 0) {
                    memcpy(&disk[o], buf, 512);
                    diskDirty = true;
                }
                pendingSector = -1;
            }
        }
    }
}

std::vector<uint8_t> Victor9k::diskImage() {
    // The floppy if there is one, otherwise the hard disk.
    if (!disk.empty()) { flushTracks(); return disk; }
    return hdd;
}

void Victor9k::fdcBits(int n) {
    bool drw = via6.ca2High();                                               // 1 = read
    bool on = motor[drive] && !disk.empty() && drive == 0;
    Track* t = on ? &track(side, cyl[drive]) : nullptr;
    for (int k = 0; k < n; k++) {
        int bit = 0;
        if (t) {
            size_t len = t->bits.size();
            bitPos %= uint32_t(len);
            if (drw) bit = t->bits[bitPos];
            else {
                uint8_t w = uint8_t((shiftWrite >> 9) & 1);
                if (t->bits[bitPos] != w) { t->bits[bitPos] = w; t->dirty = true; }
            }
            bitPos++;
        }
        shift = uint16_t(((shift << 1) | bit) & 0x3FF);
        bool sync = shift != 0x3FF;                                          // low while ten 1s go by
        if (drw) {
            if (!sync) bitCounter = 0;
            else if (syncLine && ++bitCounter == 10) bitCounter = 0;
        } else if (++bitCounter == 10) bitCounter = 0;
        if (sync) { syncBitCounter = 0; syncByteCounter = 9; }
        else if (!syncLine) {
            if (++syncBitCounter == 10) { syncBitCounter = 0; if (++syncByteCounter == 16) syncByteCounter = 0; }
        }
        bool syn = !(syncByteCounter == 15 && syncBitCounter == 9);
        uint8_t wd = uint8_t((via5.orb & via5.ddrb) | ~via5.ddrb);
        if (drw) gcrI = uint16_t(0x400 | shift);
        else gcrI = uint16_t(0x200 | ((wd & 0xF0) << 1) | (via4.ca2High() ? 0x10 : 0) | (wd & 0x0F));
        gcrE = gcrRom[gcrI & 0x7FF];
        bool newBrdy = bitCounter != 9;
        if (!newBrdy) shiftWrite = gcrEncode(gcrE, gcrI);
        else shiftWrite = uint16_t((shiftWrite << 1) & 0x3FF);
        if (newBrdy != brdy) {
            brdy = newBrdy;
            if (!brdy) { lbrdy = false; cpu.testAsserted = true; }
            via5.setCA1(brdy);
        }
        syncLine = sync;
        if (syn != synLine) { synLine = syn; pic.setIr(0, syn); }
    }
}

// ------------------------------------------------------------------ hard disk (SASI)

namespace { enum { S_INP = 0x01, S_CMD = 0x02, S_BSY = 0x04, S_REQ = 0x08, S_MSG = 0x10 }; }

void Victor9k::hdEnter(HdPhase p) {
    hdPhase = p;
    switch (p) {
        case HD_FREE: hdBus = 0; break;
        case HD_SELECTED: hdBus = S_BSY; break;
        case HD_COMMAND: hdBus = S_BSY | S_CMD | S_REQ; hdCmdPos = 0; hdCmdLen = 6; break;
        case HD_DATA_IN: hdBus = S_BSY | S_INP | S_REQ; break;
        case HD_DATA_OUT: hdBus = S_BSY | S_REQ; break;
        case HD_STATUS: hdBus = S_BSY | S_CMD | S_INP | S_REQ; break;
        case HD_MESSAGE: hdBus = S_BSY | S_MSG | S_CMD | S_INP | S_REQ; break;
    }
    if ((hdBus & (S_REQ | S_CMD)) == (S_REQ | S_CMD)) hdIrq = true;
    // DMA moves a whole data phase at once.
    if ((p == HD_DATA_IN || p == HD_DATA_OUT) && (hdCtrl & 0x01)) {
        if (p == HD_DATA_IN) for (; hdPos < hdBuf.size(); hdPos++) write(hdDma++ & 0xFFFFF, hdBuf[hdPos]);
        else for (; hdPos < hdBuf.size(); hdPos++) hdBuf[hdPos] = read(hdDma++ & 0xFFFFF);
        hdDataDone();
    }
}

void Victor9k::hdDataDone() {
    if (hdPhase == HD_DATA_OUT && (hdCmd[0] == 0x0A)) {
        size_t off = size_t(hdLba) * 512;
        if (off + hdBuf.size() <= hdd.size()) { memcpy(&hdd[off], hdBuf.data(), hdBuf.size()); hddDirty = true; }
    }
    hdStatus = 0;
    hdEnter(HD_STATUS);
}

void Victor9k::hdExecute() {
    uint8_t op = hdCmd[0];
    hdLba = uint32_t(((hdCmd[1] & 0x1F) << 16) | (hdCmd[2] << 8) | hdCmd[3]);
    int count = hdCmd[4] ? hdCmd[4] : 256;
    hdBuf.clear(); hdPos = 0;
    hdStatus = 0;
    bool present = !hdd.empty();
    switch (op) {
        case 0x08: {                                                        // read
            size_t off = size_t(hdLba) * 512, n = size_t(count) * 512;
            if (!present || off + n > hdd.size()) { hdSense = 0x21; hdStatus = 2; hdEnter(HD_STATUS); return; }
            hdBuf.assign(hdd.begin() + long(off), hdd.begin() + long(off + n));
            hdEnter(HD_DATA_IN);
            return;
        }
        case 0x0A:                                                          // write
            if (!present) { hdSense = 0x04; hdStatus = 2; hdEnter(HD_STATUS); return; }
            hdBuf.assign(size_t(count) * 512, 0);
            hdEnter(HD_DATA_OUT);
            return;
        case 0x03:                                                          // request sense
            hdBuf = {hdSense, uint8_t(hdLba >> 16), uint8_t(hdLba >> 8), uint8_t(hdLba)};
            hdSense = 0;
            hdEnter(HD_DATA_IN);
            return;
        case 0x0C:                                                          // initialise drive characteristics
            hdBuf.assign(8, 0);
            hdEnter(HD_DATA_OUT);
            return;
        default:                                                            // test ready, recalibrate, seek, diagnostics...
            hdStatus = present || op == 0xE0 || op == 0xE4 ? 0 : 2;
            if (!present) hdSense = 0x04;
            hdEnter(HD_STATUS);
            return;
    }
}

uint8_t Victor9k::hdRead(uint32_t off) {
    int reg = off >= 0x80 ? (off & 0xE0) : (off & 0xF0);
    switch (reg) {
        case 0x10: {
            uint8_t v = hdData;
            if (hdPhase == HD_DATA_IN && hdPos < hdBuf.size()) {
                v = hdBuf[hdPos++];
                if (hdPos >= hdBuf.size()) hdDataDone();
            } else if (hdPhase == HD_STATUS) { v = hdStatus; hdEnter(HD_MESSAGE); }
            else if (hdPhase == HD_MESSAGE) { v = 0; hdEnter(HD_FREE); }
            hdData = v;
            return v;
        }
        case 0x20: hdIrq = false; return hdBus;
        case 0x80: return uint8_t(hdDma);
        case 0xA0: return uint8_t(hdDma >> 8);
        case 0xC0: return uint8_t((hdDma >> 16) & 0x0F);
        default: return 0xFF;
    }
}

void Victor9k::hdWrite(uint32_t off, uint8_t v) {
    int reg = off >= 0x80 ? (off & 0xE0) : (off & 0xF0);
    switch (reg) {
        case 0x00:
            hdCtrl = v;
            if (v & 0x20) { hdEnter(HD_FREE); hdIrq = false; hdDma = 0; return; }
            if ((v & 0x10) && hdPhase == HD_FREE && (hdData & 0x01) && !hdd.empty()) hdEnter(HD_SELECTED);
            else if (!(v & 0x10) && hdPhase == HD_SELECTED) hdEnter(HD_COMMAND);
            return;
        case 0x10:
            hdData = v;
            if (hdCtrl & 0x10) {
                hdCtrl &= ~0x10;
                if (hdPhase == HD_FREE && (v & 0x01) && !hdd.empty()) hdEnter(HD_SELECTED);
                return;
            }
            if (hdPhase == HD_COMMAND) {
                if (hdCmdPos == 0) hdCmdLen = (v >> 5) == 1 ? 10 : 6;
                hdCmd[hdCmdPos++] = v;
                if (hdCmdPos >= hdCmdLen) hdExecute();
            } else if (hdPhase == HD_DATA_OUT && hdPos < hdBuf.size()) {
                hdBuf[hdPos++] = v;
                if (hdPos >= hdBuf.size()) hdDataDone();
            }
            return;
        case 0x80: hdDma = (hdDma & ~0xFFu) | v; return;
        case 0xA0: hdDma = (hdDma & ~0xFF00u) | uint32_t(v << 8); return;
        case 0xC0: hdDma = (hdDma & ~0x0F0000u) | uint32_t((v & 0x0F) << 16); return;
        default: return;
    }
}

// ------------------------------------------------------------------ interrupts, video

void Victor9k::updateIrqs() {
    pic.setIr(3, via1.irq() || via3.irq() || via4.irq() || via5.irq() || via6.irq());
    pic.setIr(6, via2.irq());
    pic.setIr(7, vsync);
    pic.setIr(2, pit[2].out);
    pic.setIr(4, hdIrq);
}

void Victor9k::render() {
    int cols = crtc[1], rows = crtc[6], lines = (crtc[9] & 31) + 1;
    uint16_t start = uint16_t(((crtc[12] & 0x3F) << 8) | crtc[13]);
    uint16_t cursor = uint16_t(((crtc[14] & 0x3F) << 8) | crtc[15]);
    int curStart = crtc[10] & 31, curEnd = crtc[11] & 31, curMode = (crtc[10] >> 5) & 3;
    bool curOn = curMode == 0 || (curMode >= 2 && (frames & (curMode == 2 ? 8 : 16)));
    uint8_t pb = uint8_t((via2.orb & via2.ddrb) | ~via2.ddrb);
    int brt = (pb >> 2) & 7, cont = pb >> 5;
    double bright = 0.5 + 0.5 * brt / 7.0, low = bright * (0.6 + 0.4 * cont / 7.0);
    auto green = [](double l) { return 0xFF000000u | (uint32_t(l * 0x45) << 16 | uint32_t(l * 0xFF) << 8) | 0x00; };
    // Green phosphor: R 0, G full, B a little.
    uint32_t pens[2] = {0xFF000000u | (uint32_t(low * 0xFF) << 8) | uint32_t(low * 0x45),
                        0xFF000000u | (uint32_t(bright * 0xFF) << 8) | uint32_t(bright * 0x45)};
    (void)green;
    for (auto& p : fb) p = 0xFF000000;
    if (!cols || !rows) return;
    for (int row = 0; row < rows; row++) {
        uint16_t ma = uint16_t(start + row * cols);
        bool hires = ma & 0x2000, dotAddr = ma & 0x1000;
        int width = hires ? 16 : 10;
        for (int ra = 0; ra < lines; ra++) {
            int y = row * lines + ra;
            if (y >= H) break;
            uint32_t* out = fb + y * W;
            int x = 0;
            uint32_t aa = (ma & 0x7FF) << 1;
            for (int sx = 0; sx < cols && x + width <= W; sx++) {
                uint16_t dc = uint16_t(vram[aa & 0xFFF] | (vram[(aa + 1) & 0xFFF] << 8));
                uint32_t ab = ((dotAddr ? 1u : 0u) << 15) | ((dc & 0x7FFu) << 4) | uint32_t(ra & 15);
                uint32_t addr = (ab << 1) & 0xFFFFF;
                uint16_t dd = uint16_t(read(addr) | (read(addr + 1) << 8));
                bool isCursor = ((ma + sx) & 0x3FFF) == (cursor & 0x3FFF) && curOn && ra >= curStart && ra <= curEnd;
                int undln = !((dc & 0x2000) && (dd & 0x8000)) ? 2 : 0;
                int rvs = (dc & 0x8000) ? 4 : 0;
                bool secret = dc & 0x1000, lowint = dc & 0x4000;
                for (int bit = 0; bit < width; bit++) {
                    int px = 0;
                    bool d = ((dd >> bit) & 1) && !secret;
                    switch (rvs | undln | (isCursor ? 1 : 0)) {
                        case 0: case 5: px = 1; break;
                        case 1: case 4: px = 0; break;
                        case 2: case 7: px = d; break;
                        default: px = !d; break;
                    }
                    out[x++] = px ? pens[lowint ? 0 : 1] : 0xFF000000;
                }
                aa = (aa + 2) & 0xFFF;
            }
        }
    }
}

// The 7201: channel A to the WiFi modem; channel B has nothing attached.
uint8_t Victor9k::mpscRead(int r) {
    int ch = r & 1;
    if (!(r & 2)) {                                       // data
        if (ch == 0 && mpscRxAvail) { mpscRxAvail = false; return mpscRx; }
        return 0;
    }
    int reg = mpscPtr[ch]; mpscPtr[ch] = 0;
    if (reg == 0) {
        bool a = ch == 0 && serial.enabled;
        return uint8_t((a && mpscRxAvail ? 0x01 : 0) | 0x04 | (a && serial.carrier ? 0x08 : 0) | (a ? 0x20 : 0));
    }
    if (reg == 1) return 0x01;                            // all sent
    if (reg == 2 && ch == 1) return mpscWr[1][2];
    return 0;
}

void Victor9k::mpscWrite(int r, uint8_t v) {
    int ch = r & 1;
    if (!(r & 2)) {
        if (ch == 0) serial.send(v);
        return;
    }
    int reg = mpscPtr[ch];
    if (reg == 0) {
        mpscPtr[ch] = v & 7;
        if (((v >> 3) & 7) == 3) { for (auto& w : mpscWr[ch]) w = 0; if (ch == 0) mpscRxAvail = false; }
        return;
    }
    mpscWr[ch][reg] = v;
    mpscPtr[ch] = 0;
}

int Victor9k::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    const int FRAME = CLOCK / 72;
    const int VSYNC_AT = FRAME - 6000;
    int done = 0;
    const double kbRate = 3579545.0 / 30.0 / CLOCK, scpRate = 5000000.0 / 15.0 / CLOCK;
    while (done < FRAME) {
        int c = cpu.step();
        if (serial.enabled) {
            // the modem's bytes, one per ~1 ms, while the receiver is on
            if (mpscRxTimer > 0) mpscRxTimer -= c;
            else if (!mpscRxAvail && (mpscWr[0][3] & 1) && serial.pending()) {
                mpscRx = serial.take(); mpscRxAvail = true; mpscRxTimer = 5000;
            }
        }
        done += c;
        cycles += c;
        viaAcc += c;
        int vn = viaAcc / 5;
        viaAcc -= vn * 5;
        if (vn) for (Via6522* v : {&via1, &via2, &via3, &via4, &via5, &via6}) v->tick(vn);
        pitAcc += c;
        int pn = pitAcc / 40;                                                 // 125 kHz
        pitAcc -= pn * 40;
        if (pn) { pitTick(2, pn); }
        kbAcc += c * kbRate;
        while (kbAcc >= 1) kbAcc -= kbCpu->step();
        if (!scpReset) {
            // Tach pulses: motor speed from the SCP's DAC value. The speed range
            // is from MAME's victor9k_fdc.cpp (BSD-3-Clause, Curt Coder): see
            // licenses/NOTICES.txt.
            for (int d = 0; d < 2; d++) {
                if (!motor[d]) continue;
                double rpm = 240 + (255 - da[d]) / 255.0 * 190;
                double hz = rpm / 60.0 * 6.4 * 8.0 * 2.0;
                tachPhase[d] += hz * c / CLOCK;
                while (tachPhase[d] >= 1) { tachPhase[d] -= 1; tach[d] = !tach[d]; }
            }
            scpAcc += c * scpRate;
            while (scpAcc >= 1) scpAcc -= scp->step();
        }
        bitAcc += c * 3;                                                      // 468.75 kHz cells
        int bn = bitAcc / 32;
        bitAcc -= bn * 32;
        if (bn) fdcBits(bn);
        bool vs = done >= VSYNC_AT;
        if (vs != vsync) { vsync = vs; }
        updateIrqs();
    }
    vsync = false;
    render();
    frames++;
    memcpy(pixels, fb, sizeof fb);
    int n = std::min(maxSamples, SAMPLE_RATE / 72);
    memset(audio, 0, size_t(n) * sizeof(int16_t));
    return n;
}

// ------------------------------------------------------------------ loading, state

bool Victor9k::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext != "img" && ext != "dsk" && ext != "hdd" && ext != "vhd") { err = "Unsupported file type: ." + ext; return false; }
    if (len > 4 * 1024 * 1024) {                                            // a hard disk image
        hdd.assign(data, data + len);
        hddDirty = false;
        if (autoStart) { disk.clear(); tracks.clear(); reset(); }
        return true;
    }
    if (len != size_t(1224) * 512 && len != size_t(2391) * 512) {
        err = "Victor 9000 disks are 1224 or 2391 sectors of 512 bytes";
        return false;
    }
    disk.assign(data, data + len);
    diskDirty = false;
    tracks.clear();
    if (autoStart) reset();
    return true;
}

std::vector<uint8_t> Victor9k::saveState() {
    flushTracks();
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_VICTOR9K);
    for (int i = 0; i < 8; i++) w.u16(cpu.r[i]);
    for (int i = 0; i < 4; i++) w.u16(cpu.sr[i]);
    w.u16(cpu.ip); w.u16(cpu.flags);
    w.bytes(ram.data(), ram.size());
    w.bytes(vram, sizeof vram);
    w.bytes(crtc, sizeof crtc);
    for (Via6522* v : {&via1, &via2, &via3, &via4, &via5, &via6}) v->save(w);
    w.bytes(&pic.irr, 1); w.bytes(&pic.isr, 1); w.bytes(&pic.imr, 1); w.bytes(&pic.vec, 1);
    w.u8(uint8_t(cyl[0])); w.u8(uint8_t(side));
    return w.v;
}

bool Victor9k::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_VICTOR9K) return false;
    for (int i = 0; i < 8; i++) cpu.r[i] = r.u16();
    for (int i = 0; i < 4; i++) cpu.sr[i] = r.u16();
    cpu.ip = r.u16(); cpu.flags = r.u16();
    r.bytes(ram.data(), ram.size());
    r.bytes(vram, sizeof vram);
    r.bytes(crtc, sizeof crtc);
    for (Via6522* v : {&via1, &via2, &via3, &via4, &via5, &via6}) v->load(r);
    r.bytes(&pic.irr, 1); r.bytes(&pic.isr, 1); r.bytes(&pic.imr, 1); r.bytes(&pic.vec, 1);
    cyl[0] = r.u8(); side = r.u8();
    memset(keys, 0, sizeof keys);
    return r.ok;
}
