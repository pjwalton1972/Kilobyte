// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "triplex.h"
#include "../../core/hosttime.h"
#include <algorithm>
#include <ctime>

namespace {
constexpr int SP_HZ = 1000000, HOST_HZ = 8000000;
constexpr int FRAME_SP = 19968;                              // 312 lines of 64 us
constexpr int VBLANK_SP = FRAME_SP * 256 / 312, VSYNC_SP = FRAME_SP * 270 / 312, VSYNC_END = FRAME_SP * 274 / 312;
int bcd(int v) { return v / 10 * 16 + v % 10; }
int unbcd(int v) { return (v >> 4) * 10 + (v & 15); }
}  // namespace

Triplex::Triplex(const uint8_t* r, size_t len) : cpu(&bus), sp(this) {
    memcpy(rom, r, std::min(len, ROM_LEN));
    bus.m = this;
    cpu.m68010 = true;
    scsi.target[0] = &manta;
    scc.link = &serial; scc.linkCh = 0; scc.dcdAlways = true; scc.cpuHz = HOST_HZ; scc.brgHz = 4915200;
    net = std::make_unique<NetStack>();
    lance.net = net.get();
    // a ROM file with a serial number after it (four bytes) has a computer to go with it
    if (len >= ROM_LEN + 4) setSerial(uint32_t(r[ROM_LEN]) << 24 | r[ROM_LEN + 1] << 16 | r[ROM_LEN + 2] << 8 | r[ROM_LEN + 3]);
    rtcSet();
    reset();
}

void Triplex::rtcSet() {
    // 1998 has 2026's days of the week: Torch's software knows nothing of 2000,
    // so the year is the last one before it with the same calendar.
    time_t now = time(nullptr);
    struct tm t{};
    gmtime_r(&now, &t);
    auto leap = [](int y) { return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0); };
    auto jan1 = [](int y) { y--; return (1 + y + y / 4 - y / 100 + y / 400) % 7; };
    int year = t.tm_year + 1900, y = year;
    if (year > 1999) for (y = 1999; y > 1971 && (leap(y) != leap(year) || jan1(y) != jan1(year)); y--) {}
    t.tm_year = y - 1900;
    rtcSeconds = utcSeconds(t);
}

void Triplex::reset() {
    held = true;
    off = false;
    resetHostDevices();
    memset(seg, 0, sizeof seg); memset(ast, 0, sizeof ast); memset(acc, 0, sizeof acc);
    dp = gsr = lsr = idp = rdp = 0; ivr = 0x0F;
    seg[0].spaceMask = 0xFF; seg[0].status = 1;             // from a reset, everything is where it says
    flushTlb();
    memset(crtc, 0, sizeof crtc); crtcReg = 0;
    for (auto& t : ptm) t = Timer();
    ptm[0].cr = 1;
    aciaCr = 3; aciaFull = false; aciaWait = 0; mouseBytes.clear(); mouseX = mouseY = 0;
    sp.rx.clear(); sp.irq1 = false;
    port1 = 0xFF; vsyncIrq = false;
    cmos[0x0B] = 0x06; cmos[0x0C] = 0; cmos[0x0A] = 0x20;
    frameSp = 0; hostBudget = 0;
    sp.reset();
}

void Triplex::resetHostDevices() {
    for (auto& c : dma) { uint8_t pcs = c.csr & 1; c = Channel(); c.csr = pcs; }
    dmaGcr = 0; dmaCredit = 0;
    scsi.reset();
    manta.small = false;
    scc.reset();
    lance.reset();
    if (net) net->reset();
}

// ------------------------------------------------------------------ the memory manager

int Triplex::findSegment(uint16_t page, uint8_t space) const {
    for (int i = 0; i < 32; i++) {
        const Segment& s = seg[i];
        if ((s.status & 1) && !((page ^ s.base) & s.mask) && !((space ^ s.space) & s.spaceMask)) return i;
    }
    return -1;
}

uint32_t Triplex::translate(uint32_t a, uint8_t fc, bool write, bool& wp) {
    const uint16_t page = uint16_t(a >> 8);
    const uint32_t tag = uint32_t(fc & 7) << 16 | page;
    Tlb& t = tlb[(page ^ (page >> 9) ^ (fc << 8)) & 2047];
    if (t.tag != tag) {
        int i = findSegment(page, ast[fc & 7]);
        if (i < 0) return FAULT;
        seg[i].status |= 0x80;                                // used
        t.tag = tag;
        t.page = uint16_t((page & ~seg[i].mask) | (seg[i].phys & seg[i].mask));
        t.writable = !(seg[i].status & 0x02);
    }
    wp = !t.writable;
    if (write && wp) return FAULT;
    return uint32_t(t.page) << 8 | (a & 0xFF);
}

uint32_t Triplex::mapped(uint32_t a, bool write) {
    bool wp = false;
    uint32_t p = translate(a, bus.fc, write, wp);
    if (p == FAULT) {
        if (traceMmu) fprintf(stderr, "[mmu] %s %06X fc %d pc %06X%s\n", write ? "write" : "read", a, bus.fc, cpu.pc, wp ? " protected" : "");
        bus.busError = true;
    }
    return p;
}

// Registers, at odd and even bytes of 0A0000h: 00-1E (even) the address space
// numbers for each function code, 20-28 the accumulator, 29 the descriptor
// pointer, 2B the interrupt vector, 2D and 2F the global and local status, 31
// the segment's status, 39 and 3B the interrupting and result descriptors;
// reading 3D translates what's in the accumulator, and 3F loads a descriptor from it.
uint8_t Triplex::mmuRead(int r) {
    Segment& s = seg[dp & 31];
    if (r < 0x20) return r & 1 ? 0 : ast[r >> 1];
    if (r <= 0x28) return acc[r - 0x20];
    switch (r) {
        case 0x29: return dp;
        case 0x2B: return ivr;
        case 0x2D: return gsr;
        case 0x2F: return lsr;
        case 0x31: return s.status;
        case 0x39: return idp;
        case 0x3B: return rdp;
        case 0x3D: {
            uint16_t page = uint16_t(acc[0] << 8 | acc[1]);
            int i = findSegment(page, acc[6]);
            if (i < 0) { lsr = 0; gsr = 0; return 0xFF; }
            uint16_t to = uint16_t((page & ~seg[i].mask) | (seg[i].phys & seg[i].mask));
            acc[4] = uint8_t(to >> 8); acc[5] = uint8_t(to);
            dp = rdp = uint8_t(i);
            lsr = uint8_t(0x80 | (seg[i].status & 0x0F)); gsr = 0x80;
            return 0;
        }
        case 0x3F:
            s.base = uint16_t(acc[0] << 8 | acc[1]); s.mask = uint16_t(acc[2] << 8 | acc[3]); s.phys = uint16_t(acc[4] << 8 | acc[5]);
            s.space = acc[6]; s.status = acc[7]; s.spaceMask = acc[8];
            flushTlb();
            if (traceMmu) fprintf(stderr, "[mmu] %d: %04X/%04X -> %04X space %02X/%02X status %02X (pc %06X)\n", dp & 31, s.base, s.mask, s.phys, s.space, s.spaceMask, s.status, cpu.pc);
            return 0;
        default: return 0;
    }
}

void Triplex::mmuWrite(int r, uint8_t v) {
    if (r < 0x20) { if (!(r & 1)) { ast[r >> 1] = v; flushTlb(); } return; }
    if (r <= 0x28) { acc[r - 0x20] = v; return; }
    switch (r) {
        case 0x29: dp = v & 31; break;
        case 0x2B: ivr = v; break;
        case 0x2D: gsr = v; break;
        case 0x2F: lsr = v; break;
        case 0x31: seg[dp & 31].status = v; flushTlb(); break;
    }
}

// ------------------------------------------------------------------ the 68010's memory

uint8_t Triplex::hostRead8(uint32_t a) {
    uint32_t p = mapped(a, false);
    if (p - RAM_AT < RAM_SIZE) return ram[p - RAM_AT];
    if (p == FAULT) return 0xFF;
    if (p < 0x10000) return vram[p];
    if (p >= 0x300000) { bus.busError = true; return 0xFF; }
    return deviceRead(p);
}

uint16_t Triplex::hostRead16(uint32_t a) {
    uint32_t p = mapped(a, false);
    if (p - RAM_AT < RAM_SIZE) { const uint8_t* q = &ram[p - RAM_AT]; return uint16_t(q[0] << 8 | q[1]); }
    if (p == FAULT) return 0xFFFF;
    if (p < 0x10000) return uint16_t(vram[p] << 8 | vram[p + 1]);
    if (p >= 0x300000) { bus.busError = true; return 0xFFFF; }
    if ((p & 0xFE0000) == 0x0C0000) return lance.read(p & 2);
    uint8_t h = deviceRead(p);
    return uint16_t(h << 8 | deviceRead(p + 1));
}

void Triplex::hostWrite8(uint32_t a, uint8_t v) {
    uint32_t p = mapped(a, true);
    if (p - RAM_AT < RAM_SIZE) { ram[p - RAM_AT] = v; return; }
    if (p == FAULT) return;
    if (p < 0x10000) { vram[p] = v; return; }
    if (p >= 0x300000) { bus.busError = true; return; }
    deviceWrite(p, v);
}

void Triplex::hostWrite16(uint32_t a, uint16_t v) {
    uint32_t p = mapped(a, true);
    if (p - RAM_AT < RAM_SIZE) { ram[p - RAM_AT] = uint8_t(v >> 8); ram[p - RAM_AT + 1] = uint8_t(v); return; }
    if (p == FAULT) return;
    if (p < 0x10000) { vram[p] = uint8_t(v >> 8); vram[p + 1] = uint8_t(v); return; }
    if (p >= 0x300000) { bus.busError = true; return; }
    if ((p & 0xFE0000) == 0x0C0000) { lance.write(p & 2, v, phys); updateIpl(); return; }
    deviceWrite(p, uint8_t(v >> 8)); deviceWrite(p + 1, uint8_t(v));
}

uint8_t Triplex::deviceRead(uint32_t p) {
    uint8_t v = 0;
    switch (p >> 17) {
        case 2: if (!(p & 1)) v = scc.read(p & 4 ? 0 : 1, !(p & 2)); break;              // 040000h: B's data and control, then A's
        case 4: v = dmaRead(p & 0xFF); break;
        case 5: v = mmuRead(p & 0xFF); break;
        case 6: v = uint8_t(p & 1 ? lance.read(p & 2) : lance.read(p & 2) >> 8); break;
        case 7: if (!(p & 1)) { v = scsi.read((p >> 1) & 7); scsi.checkIrq(); } break;
    }
    if (traceIo && (p >> 17) != 5) fprintf(stderr, "[io] read  %06X = %02X (pc %06X)\n", p, v, cpu.pc);
    updateIpl();
    return v;
}

void Triplex::deviceWrite(uint32_t p, uint8_t v) {
    if (traceIo && (p >> 17) != 5) fprintf(stderr, "[io] write %06X = %02X (pc %06X)\n", p, v, cpu.pc);
    switch (p >> 17) {
        case 2: if (!(p & 1)) scc.write(p & 4 ? 0 : 1, !(p & 2), v); break;
        case 4: dmaWrite(p & 0xFF, v); break;
        case 5: mmuWrite(p & 0xFF, v); break;
        case 7: if (!(p & 1)) { scsi.write((p >> 1) & 7, v); scsi.checkIrq(); } break;
    }
    updateIpl();
}

uint16_t Triplex::physRead16(uint32_t a) {
    a &= 0xFFFFFE;
    if (a - RAM_AT < RAM_SIZE) return uint16_t(ram[a - RAM_AT] << 8 | ram[a - RAM_AT + 1]);
    if (a < 0x10000) return uint16_t(vram[a] << 8 | vram[a + 1]);
    return 0xFFFF;
}
void Triplex::physWrite16(uint32_t a, uint16_t v) {
    a &= 0xFFFFFE;
    if (a - RAM_AT < RAM_SIZE) { ram[a - RAM_AT] = uint8_t(v >> 8); ram[a - RAM_AT + 1] = uint8_t(v); }
    else if (a < 0x10000) { vram[a] = uint8_t(v >> 8); vram[a + 1] = uint8_t(v); }
}

// ------------------------------------------------------------------ interrupts

void Triplex::updateIpl() {
    int l = 0;
    bool d = false;
    for (auto& c : dma) d = d || dmaIrq(c);
    if (lance.irq()) l = 2;
    if (d) l = 3;
    if (scsi.irq) l = 4;
    if (scc.irq()) l = 5;
    if (vsyncIrq) l = 6;
    cpu.setIpl(l);
}

int Triplex::iack(int level) {
    int v = Bus68k::AUTOVECTOR;
    if (level == 6) vsyncIrq = false;
    if (level == 3) for (auto& c : dma) if (dmaIrq(c)) { v = (c.csr & 0x10) ? c.eiv : c.niv; break; }
    updateIpl();
    return v;
}

// ------------------------------------------------------------------ the DMA controller

uint8_t Triplex::dmaRead(int r) {
    Channel& c = dma[r >> 6];
    auto byte = [](uint32_t v, int i) { return uint8_t(v >> (24 - 8 * i)); };
    r &= 63;
    if (r >= 0x0C && r < 0x10) return byte(c.mar, r - 0x0C);
    if (r >= 0x14 && r < 0x18) return byte(c.dar, r - 0x14);
    if (r >= 0x1C && r < 0x20) return byte(c.bar, r - 0x1C);
    switch (r) {
        case 0x00: return c.csr;
        case 0x01: return c.cer;
        case 0x04: return c.dcr;
        case 0x05: return c.ocr;
        case 0x06: return c.scr;
        case 0x07: return c.ccr;
        case 0x0A: return uint8_t(c.mtc >> 8);
        case 0x0B: return uint8_t(c.mtc);
        case 0x1A: return uint8_t(c.btc >> 8);
        case 0x1B: return uint8_t(c.btc);
        case 0x25: return c.niv;
        case 0x27: return c.eiv;
        case 0x29: return c.mfc;
        case 0x2D: return c.cpr;
        case 0x31: return c.dfc;
        case 0x39: return c.bfc;
        case 0x3F: return dmaGcr;
    }
    return 0xFF;
}

void Triplex::dmaWrite(int r, uint8_t v) {
    Channel& c = dma[r >> 6];
    auto put = [&](uint32_t& to, int i) { int s = 24 - 8 * i; to = (to & ~(0xFFu << s)) | uint32_t(v) << s; };
    r &= 63;
    if (r >= 0x0C && r < 0x10) { put(c.mar, r - 0x0C); return; }
    if (r >= 0x14 && r < 0x18) { put(c.dar, r - 0x14); return; }
    if (r >= 0x1C && r < 0x20) { put(c.bar, r - 0x1C); return; }
    switch (r) {
        case 0x00: c.csr &= uint8_t(~(v & 0xF6)); if (v & 0x10) c.cer = 0; break;
        case 0x04: c.dcr = v; break;
        case 0x05: c.ocr = v; break;
        case 0x06: c.scr = v; break;
        case 0x07:
            c.ccr = v & 0x7F;
            if (v & 0x80) { c.csr = uint8_t((c.csr & 0x03) | 0x08); }
            if ((v & 0x10) && (c.csr & 0x08)) { c.csr = uint8_t((c.csr & ~0x08) | 0x90); c.cer = 0x11; }     // software abort
            break;
        case 0x0A: c.mtc = uint16_t((c.mtc & 0xFF) | v << 8); break;
        case 0x0B: c.mtc = uint16_t((c.mtc & 0xFF00) | v); break;
        case 0x1A: c.btc = uint16_t((c.btc & 0xFF) | v << 8); break;
        case 0x1B: c.btc = uint16_t((c.btc & 0xFF00) | v); break;
        case 0x25: c.niv = v; break;
        case 0x27: c.eiv = v; break;
        case 0x29: c.mfc = v; break;
        case 0x2D: c.cpr = v; break;
        case 0x31: c.dfc = v; break;
        case 0x39: c.bfc = v; break;
        case 0x3F: dmaGcr = v; break;
    }
}

void Triplex::dmaDone(Channel& c) { c.csr = uint8_t((c.csr & ~0x08) | 0x80); }

// The serial chip's requests: channel 1 its A side's receiver, 2 A's
// transmitter (on the DTR pin), 3 whichever of B's it has been set to.
bool Triplex::serialDrq(int ch) const {
    if (ch == 2) return scc.wr[0][14] & 0x04;
    const int side = ch == 1 ? 0 : 1;
    const uint8_t w = scc.wr[side][1];
    if ((w & 0xC0) != 0xC0) return false;
    return w & 0x20 ? scc.rxAvail[side] : true;
}

// Channel 0 moves a byte each time the SCSI chip asks (about 500K a second), the others for the serial ports.
void Triplex::dmaRun(int cycles) {
    if (!((dma[0].csr | dma[1].csr | dma[2].csr | dma[3].csr) & 0x08)) return;
    dmaCredit = std::min(dmaCredit + cycles, 400);
    for (int ch = 0; ch < 4; ch++) {
        Channel& c = dma[ch];
        auto asking = [&] { return (c.csr & 0x08) && (ch ? serialDrq(ch) : scsi.drq()); };
        while (dmaCredit >= 16 && asking()) {
            dmaCredit -= 16;
            const bool in = c.ocr & 0x80;
            // the memory function code: the addresses go through the memory manager, as the 68010's do
            bool wp;
            uint32_t p = translate(c.mar & 0xFFFFFF, c.mfc & 7, in, wp);
            if (p == FAULT || p >= 0x300000) { c.csr = uint8_t((c.csr & ~0x08) | 0x90); c.cer = 0x09; break; }
            uint16_t w = physRead16(p);
            if (!in && !ch && (!scsi.req || !scsi.phaseMatch())) break;
            if (in) {
                uint8_t b = ch ? scc.read(ch == 3 ? 1 : 0, true) : scsi.dmaRead();
                physWrite16(p, p & 1 ? uint16_t((w & 0xFF00) | b) : uint16_t((w & 0xFF) | b << 8));
            } else {
                uint8_t b = uint8_t(p & 1 ? w : w >> 8);
                if (ch) { scc.write(ch == 3 ? 1 : 0, true, b); dmaCredit -= 200; } else scsi.dmaWrite(b);
            }
            int step = (c.scr >> 2) & 3;
            if (step == 1) c.mar++; else if (step == 2) c.mar--;
            if (--c.mtc == 0) { dmaDone(c); if (!ch) scsi.eop(); }
            if (!ch) scsi.checkIrq();
        }
    }
    updateIpl();
}

// The service processor's bell: PROCINT, on channel 0's PCL pin.
void Triplex::bell(bool level) {
    Channel& c = dma[0];
    if (level) c.csr |= 1;
    else { if (c.csr & 1) c.csr |= 2; c.csr &= uint8_t(~1); }
    updateIpl();
}

// ------------------------------------------------------------------ the service processor's side

void Triplex::spPort1Out(uint8_t v) {
    uint8_t was = port1;
    port1 = v;
    if ((was ^ v) & 0x08) {
        held = v & 0x08;
        if (!held) { resetHostDevices(); cpu.reset(); cpu.vbr = 0; hostBudget = 0; }
    }
    if ((was ^ v) & 0x10) bell(v & 0x10);
    if ((was & 2) && !(v & 2)) off = true;                    // the power supply's control
}

uint8_t Triplex::spRead(uint16_t a) {
    if (a >= 0xC000) return rom[a - 0xC000];
    if (a >= 0x4000) return vram[(port1 & 4 ? 0x8000 : 0) + a - 0x4000];
    switch (a >> 8) {
        case 1:
            switch (a & 7) {
                case 0: return 0;
                case 1: {
                    uint8_t v = 0;
                    for (int i = 0; i < 3; i++) if (ptm[i].flag) { v |= uint8_t(1 << i); if (ptm[i].cr & 0x40) v |= 0x80; }
                    return v;
                }
                case 2: case 4: case 6: { Timer& t = ptm[(a & 7) / 2 - 1]; t.flag = false; ptmLsb = uint8_t(t.count); return uint8_t(t.count >> 8); }
                default: return ptmLsb;
            }
        case 2:
            if (a & 1) { aciaFull = false; spIrq(); return aciaRx; }
            return uint8_t(0x02 | (aciaFull ? 1 : 0) | (aciaFull && (aciaCr & 0x80) ? 0x80 : 0));      // (DCD low: there's a mouse)
        case 3: return a < 0x340 ? rtcRead(a & 63) : 0;
        case 4:
            if (a & 1) return crtcReg >= 12 && crtcReg < 18 ? crtc[crtcReg] : 0;
            return uint8_t(frameSp >= VBLANK_SP ? 0xA0 : 0x80);
        case 5: return palette[a & 15];
    }
    return 0;
}

void Triplex::spWrite(uint16_t a, uint8_t v) {
    if (a >= 0xC000) return;
    if (a >= 0x4000) { vram[(port1 & 4 ? 0x8000 : 0) + a - 0x4000] = v; return; }
    switch (a >> 8) {
        case 1:
            switch (a & 7) {
                case 0:
                    if (ptm[1].cr & 1) {
                        bool held1 = ptm[0].cr & 1;
                        ptm[0].cr = v;
                        if ((v & 1) || held1) for (auto& t : ptm) { t.count = t.latch; t.flag = false; t.part = 0; }
                    } else ptm[2].cr = v;
                    break;
                case 1: ptm[1].cr = v; break;
                case 2: case 4: case 6: ptmMsb = v; break;
                default: { Timer& t = ptm[(a & 7) / 2 - 1]; t.latch = uint16_t(ptmMsb << 8 | v); t.count = t.latch; t.flag = false; break; }
            }
            spIrq();
            break;
        case 2:
            if (!(a & 1)) { aciaCr = v; if ((v & 3) == 3) aciaFull = false; spIrq(); }
            break;
        case 3: if (a < 0x340) rtcWrite(a & 63, v); break;
        case 4: if (a & 1) crtc[crtcReg] = v; else crtcReg = v & 31; break;
        case 5: palette[a & 15] = v; break;
    }
}

void Triplex::ptmTick(int cycles) {
    if (ptm[0].cr & 1) return;
    for (int i = 0; i < 3; i++) {
        Timer& t = ptm[i];
        int unit = t.cr & 2 ? 3072 : 10000;                   // E, or 307.2 kHz
        if (i == 2 && (t.cr & 1)) unit *= 8;
        t.part += cycles * 3072;
        int n = t.part / unit;
        t.part %= unit;
        if (n > int(t.count)) {
            n -= int(t.count) + 1;
            t.flag = true;
            t.count = uint16_t(t.latch - n % (int(t.latch) + 1));
        } else t.count = uint16_t(t.count - n);
    }
}

void Triplex::spIrq() {
    bool p = false;
    for (auto& t : ptm) p = p || (t.flag && (t.cr & 0x40));
    sp.irq1 = p || (aciaFull && (aciaCr & 0x80)) || (cmos[0x0C] & cmos[0x0B] & 0x70);
}

// ------------------------------------------------------------------ the clock

void Triplex::setNonVolatile(const uint8_t* d, size_t n) {
    static const uint8_t none[4] = {};
    if (n >= 50 && memcmp(d, none, 4)) memcpy(cmos + 14, d, 50);
}

void Triplex::rtcShow() {
    time_t t = time_t(rtcSeconds);
    struct tm v{};
    gmtime_r(&t, &v);
    auto put = [&](int r, int x) { cmos[r] = uint8_t(cmos[0x0B] & 4 ? x : bcd(x)); };
    put(0, v.tm_sec); put(2, v.tm_min); put(6, v.tm_wday + 1); put(7, v.tm_mday); put(8, v.tm_mon + 1); put(9, v.tm_year % 100);
    if (cmos[0x0B] & 2) put(4, v.tm_hour);
    else { put(4, v.tm_hour % 12 ? v.tm_hour % 12 : 12); if (v.tm_hour >= 12) cmos[4] |= 0x80; }
}

uint8_t Triplex::rtcRead(int r) {
    if (r == 0x0A) return uint8_t((cmos[r] & 0x7F) | (rtcCycles > SP_HZ - 2500 && !(cmos[0x0B] & 0x80) ? 0x80 : 0));
    if (r == 0x0C) { uint8_t v = cmos[r]; if (v & cmos[0x0B] & 0x70) v |= 0x80; cmos[r] = 0; spIrq(); return v; }
    if (r == 0x0D) return 0x80;
    return cmos[r];
}

void Triplex::rtcWrite(int r, uint8_t v) {
    if (r == 0x0C || r == 0x0D) return;
    bool setting = cmos[0x0B] & 0x80;
    cmos[r] = v;
    if (r == 0x0B && setting && !(v & 0x80)) {                // the time has been set: carry on from it
        auto get = [&](int k) { int x = cmos[k]; return v & 4 ? x : unbcd(x); };
        struct tm t{};
        t.tm_sec = get(0); t.tm_min = get(2); t.tm_mday = std::clamp(get(7), 1, 31); t.tm_mon = std::clamp(get(8) - 1, 0, 11); t.tm_year = get(9);
        int h = cmos[4];
        if (v & 2) t.tm_hour = get(4);
        else { bool pm = h & 0x80; h &= 0x7F; if (!(v & 4)) h = unbcd(h); t.tm_hour = h % 12 + (pm ? 12 : 0); }
        rtcSeconds = utcSeconds(t);
        rtcCycles = 0;
    } else if (r == 0x0B && !(v & 0x80)) rtcShow();
    spIrq();
}

void Triplex::rtcTick(int cycles) {
    rtcCycles += cycles;
    int rate = cmos[0x0A] & 15;
    if (rate) {
        if (rate < 3) rate += 7;
        int period = int(int64_t(SP_HZ) * (1 << (rate - 1)) / 32768);
        rtcPeriodic += cycles;
        if (rtcPeriodic >= period) { rtcPeriodic -= period; cmos[0x0C] |= 0x40; }
    }
    if (rtcCycles < SP_HZ) return;
    rtcCycles -= SP_HZ;
    if (cmos[0x0B] & 0x80) return;                            // being set
    rtcSeconds++;
    rtcShow();
    cmos[0x0C] |= 0x10;
    auto same = [&](int al, int now) { return cmos[al] >= 0xC0 || cmos[al] == cmos[now]; };
    if (same(1, 0) && same(3, 2) && same(5, 4)) cmos[0x0C] |= 0x20;
}

// ------------------------------------------------------------------ keyboard and mouse

void Triplex::setKey(int key, bool down) {
    if (off) { if (down) reset(); return; }                   // any key switches it on again
    if (key < 1 || key > 90 || sp.rx.size() > 200) return;
    sp.rx.push_back(uint8_t(key | (down ? 0 : 0x80)));
}

void Triplex::setMouse(int dx, int dy, int buttons) {
    mouseX = std::clamp(mouseX + dx, -2000, 2000);
    mouseY = std::clamp(mouseY + dy, -2000, 2000);
    mouseButtons = buttons & 3;
    if (sp.rx.size() < 6 && (mouseX || mouseY || mouseButtons != mouseSent)) {
        // The mouse plugs into the keyboard, which sends its packets between 7Ah and FFh:
        // 80h with the buttons and the signs (twice), then across, then down.
        int x = std::clamp(mouseX, -127, 127), y = std::clamp(mouseY, -127, 127);
        mouseX -= x; mouseY -= y;
        const uint8_t b = uint8_t(0x80 | mouseButtons | (x < 0 ? 8 : 0) | (y < 0 ? 16 : 0));
        for (uint8_t v : {uint8_t(0x7A), b, b, uint8_t(x & 0x7F), uint8_t(y & 0x7F), uint8_t(0xFF)}) sp.rx.push_back(v);
        mouseSent = mouseButtons;
    }
}

// ------------------------------------------------------------------ running

int Triplex::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    if (off) {
        std::fill(pixels, pixels + W * H, 0xFF000000u);
        std::fill(audio, audio + std::min(maxSamples, SAMPLE_RATE / 50), int16_t(0));
        return std::min(maxSamples, SAMPLE_RATE / 50);
    }
    int n = 0;
    while (frameSp < FRAME_SP && !off) {
        int before = frameSp, c = sp.step();
        frameSp += c;
        clocks += uint64_t(c);
        ptmTick(c);
        rtcTick(c);
        if (aciaWait > 0) aciaWait -= c;
        else if (!mouseBytes.empty() && !aciaFull && (aciaCr & 3) != 3) {
            aciaRx = mouseBytes.front(); mouseBytes.pop_front();
            aciaFull = true;
            aciaWait = 8333;                                  // 1200 baud
        }
        spIrq();
        if (before < VSYNC_SP && frameSp >= VSYNC_SP) { sp.capturePin(true); if (!held) { vsyncIrq = true; updateIpl(); } }
        if (before < VSYNC_END && frameSp >= VSYNC_END) sp.capturePin(false);
        sampleAt += c * (double(SAMPLE_RATE) / SP_HZ);
        while (sampleAt >= 1) {
            sampleAt -= 1;
            double x = sp.p21Output() ? (sp.timerOut ? 5000 : -5000) : 0, o = x - dcIn + 0.995 * dcOut;
            dcIn = x; dcOut = o;
            if (n < maxSamples) audio[n++] = int16_t(std::clamp(o, -32000.0, 32000.0));
        }
        if (held) { hostBudget = 0; continue; }
        hostBudget += c * (double(HOST_HZ) / SP_HZ);
        while (hostBudget > 0 && !held) {
            int t = cpu.halted ? 100 : cpu.step();
            hostBudget -= t;
            dmaRun(t);
            scc.tick(t);
            if ((lancePoll -= t) <= 0) { lancePoll = 8000; lance.poll(phys); updateIpl(); }
        }
    }
    frameSp = std::max(0, frameSp - FRAME_SP);
    draw(pixels);
    return n;
}

void Triplex::draw(uint32_t* px) const {
    uint32_t c[16];
    for (int i = 0; i < 16; i++) {
        int v = ~palette[i] & 0xFF;                           // RRRGGGBB, upside down
        c[i] = 0xFF000000u | uint32_t((v >> 5) * 255 / 7) << 16 | uint32_t(((v >> 2) & 7) * 255 / 7) << 8 | uint32_t((v & 3) * 85);
    }
    const int mode = (port1 >> 5) & 3;
    for (int y = 0; y < H; y++) {
        const uint8_t* s = vram + y * 256 + 2;
        uint32_t* o = px + y * W;
        for (int k = 0; k < 180; k++, o += 8) {
            uint8_t b = s[k];
            if (mode == 1) { for (int i = 0; i < 8; i++) o[i] = c[i < 4 ? b >> 4 : b & 15]; }
            else if (mode == 2) { for (int i = 0; i < 8; i++) o[i] = c[(b >> (7 - i)) & 1]; }
            else for (int i = 0; i < 8; i++) o[i] = c[(b >> (6 - (i & 6))) & 3];
        }
    }
}

// ------------------------------------------------------------------ discs, options and state

void Triplex::setSerial(uint32_t n) {
    static const uint8_t none[4] = {};
    if (!n || memcmp(cmos + 14, none, 4)) return;
    for (int i = 0; i < 4; i++) cmos[14 + i] = uint8_t(n >> (24 - 8 * i));
    // ...and with it the settings for Ethernet and NFS, and an address of its own
    cmos[0x13] |= 0x30;
    const uint8_t mac[6] = {0x02, 0x80, 0xE1, uint8_t(n >> 16), uint8_t(n >> 8), uint8_t(n)};
    memcpy(cmos + 0x14, mac, 6);
}

bool Triplex::driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    if (d) { err = "The Triple X has one floppy drive"; return false; }
    if (!manta.loadFloppy(data, len, ext == "imd", err)) return false;
    setSerial(manta.serialNumber());                          // a key disc gives a computer that has lost its battery its number
    return true;
}

bool Triplex::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "img" && len > 512 * 2880) {
        manta.hard.set(data, len);
        reset();
        return true;
    }
    if (ext != "imd" && ext != "img" && ext != "dsk") { err = "The Triple X takes hard discs (.IMG) and floppy discs (.IMD, .IMG)"; return false; }
    (void)autoStart;
    return driveLoad(0, data, len, ext, err);
}

int Triplex::attachHardDiskFile(const std::string& path) {
    if (!manta.hard.open(path)) return 1;
    reset();
    return 0;
}

std::vector<uint8_t> Triplex::takeHardDisk() {
    std::vector<uint8_t> v;
    if (manta.hard.blocks() > 0x100000) return v;             // (over 512 MB: it's only written to its file)
    v.resize(size_t(manta.hard.blocks()) * 512);
    if (!v.empty()) manta.hard.read(0, v.data(), manta.hard.blocks());
    return v;
}

int Triplex::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return 1;
        case OPT_DISK_LOADED: return manta.floppyIn;
        case OPT_DISK_MODIFIED: return manta.floppyChanged;
        case OPT_HD_MODIFIED: return manta.hard.dirty();
        case OPT_DRIVE_BUSY: return dma[0].csr & 8 ? 1 : 0;
        default: return 0;
    }
}

void Triplex::io(StateIO& s) {
    for (auto& r : cpu.d) s.v(r);
    for (auto& r : cpu.a) s.v(r);
    s.v(cpu.usp); s.v(cpu.ssp); s.v(cpu.pc); s.v(cpu.sr); s.v(cpu.stopped); s.v(cpu.halted); s.v(cpu.vbr); s.v(cpu.sfc); s.v(cpu.dfc);
    s.sparse(ram.data(), ram.size()); s.sparse(vram, sizeof vram);
    s.v(held); s.v(off); s.v(vsyncIrq); s.arr(seg); s.arr(ast); s.arr(acc); s.v(dp); s.v(gsr); s.v(lsr); s.v(ivr); s.v(idp); s.v(rdp);
    s.arr(dma); s.v(dmaGcr);
    s.v(scsi.odr); s.v(scsi.icr); s.v(scsi.mr); s.v(scsi.tcr); s.v(scsi.ser); s.v(scsi.irq); s.v(scsi.endOfDma);
    s.arr(scc.wr); s.v(scc.ptr); s.arr(scc.rx); s.arr(scc.rxAvail); s.arr(scc.rxIP); s.arr(scc.txIP); s.arr(scc.extIP); s.arr(scc.dcdSeen);
    lance.io(s);
    sp.io_(s);
    s.v(port1); s.arr(crtc); s.v(crtcReg); s.arr(palette); s.arr(ptm); s.v(ptmMsb); s.v(ptmLsb);
    s.v(aciaCr); s.v(aciaRx); s.v(aciaFull); s.v(aciaWait); s.arr(cmos); s.v(rtcCycles); s.v(rtcPeriodic); s.v(rtcSeconds);
    s.v(frameSp);
}

std::vector<uint8_t> Triplex::saveState() {
    std::vector<uint8_t> out = {'T', 'R', '3', 'X', 1};
    StateIO s(out);
    io(s);
    return out;
}

bool Triplex::loadState(const uint8_t* data, size_t len) {
    if (len < 5 || memcmp(data, "TR3X\x01", 5) != 0) return false;
    StateIO s(data + 5, len - 5);
    io(s);
    scsi.busFree();
    flushTlb();
    mouseBytes.clear();
    crtcReg &= 31; dp &= 31;
    if (!s.ok || frameSp < 0 || frameSp >= FRAME_SP) { reset(); return false; }
    updateIpl();
    return true;
}
