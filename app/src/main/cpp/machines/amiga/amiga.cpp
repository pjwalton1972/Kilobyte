// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "amiga.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <zlib.h>
#include <ctime>
#include "../../third_party/xdms/dms_mem.h"

namespace {

const bool dbg = getenv("AMIDBG") != nullptr;
constexpr int CCK_PER_SEC = Amiga::CLOCK / 2;
// One MFM word passes the head every 32 µs: 113.5 colour clocks.
constexpr int DISK_WORD_CCK2 = 227;                  // in half colour clocks
constexpr int TRACK_WORDS = 6334;
constexpr int ADF_SIZE = 901120;

// MFM: data bits sit in the even positions; add the clock bits between them.
uint32_t mfmClocks(uint32_t v, uint32_t prev) {
    v &= 0x55555555;
    uint32_t c = ~((v << 1) | (v >> 1) | ((prev & 1) << 31)) & 0xAAAAAAAA;
    return v | c;
}


}  // namespace

Amiga::Amiga(const uint8_t* roms, size_t len) : cpu(this) {
    if (len >= 0x40000) kick13.assign(roms, roms + 0x40000);
    if (len >= 0x40000 + 0x80000) kick204.assign(roms + 0x40000, roms + 0xC0000);
    if (len >= 0xC0000 + 0x80000) kick31.assign(roms + 0xC0000, roms + 0x140000);
    chip.assign(0x200000, 0);
    printer.autoLineFeed = false;      // printer.device ends lines with LF CR itself
    slow.assign(0x80000, 0);
    for (auto& p : fb) p = 0xFF000000;
    powerOn();
}

void Amiga::powerOn() {
    if (model == MODEL_A1200 && kick31.empty()) model = MODEL_A500;
    bool plus = model == MODEL_A500PLUS && !kick204.empty();
    bool a1200 = model == MODEL_A1200;
    kick = a1200 ? kick31.data() : plus ? kick204.data() : kick13.data();
    kickMask = (plus || a1200) ? 0x7FFFF : 0x3FFFF;
    chipMask = a1200 ? 0x1FFFFF : plus ? 0xFFFFF : 0x7FFFF;
    cpu.m68020 = cpu.m68010 = a1200;
    bplcon3 = dBplcon3 = 0x0C00; bplcon4 = dBplcon4 = 0x0011; fmode = dFmode = 0; diwhigh = 0; diwhighValid = false;
    gayleCs = gayleIrq = gayleInten = gayleCfg = gayleIdCount = 0;
    ideStatus = hdImage.empty() ? 0x00 : 0x50; ideError = 0; ideDevCtl = 0; ideBufLen = ideBufPos = 0; ideSectorsLeft = 0;
    hdBoard = !a1200 && !hdImage.empty(); hdBoardBase = 0; hdHold = false;
    if (kick13.empty()) { kick13.assign(0x40000, 0xFF); kick = kick13.data(); }
    std::fill(chip.begin(), chip.end(), 0);
    std::fill(slow.begin(), slow.end(), 0);
    overlay = true;
    dmacon = intena = intreq = adkcon = 0;
    potgo = 0;
    hpos = 0; vpos = 0; lof = true; cpuFrac = 0;
    copState = COP_STOP; copDanger = false; copDelay = 0;
    bltBusy = 0; bltPending = false; bltZero = true;
    bplcon0 = bplcon1 = bplcon2 = 0;
    for (auto& p : bplpt) p = 0;
    vdiw = false; fetchStart = -1;
    events.clear();
    memset(color, 0, sizeof color); memset(dColor, 0, sizeof dColor);
    dBplcon0 = dBplcon1 = dBplcon2 = 0;
    for (auto& s : spr) s = Sprite();
    for (auto& a : aud) a = Audio();
    for (auto& c : cia) c = Cia();
    cia[0].pra = 0xFF; cia[0].ddra = 0;
    eclockFrac = 0;
    keyQueue.clear(); kbWaitAck = false; kbTimer = CCK_PER_SEC; kbAckTimer = 0;
    keyQueue.push_back(0xFD); keyQueue.push_back(0xFE);   // power-up key stream
    keysDown = 0;
    for (Disk& dsk : drv) {
        dsk.motor = false; dsk.selected = false; dsk.cyl = 0; dsk.side = 0; dsk.trackCyl = -1; dsk.trackDirty = false;
        dsk.changed = true;
    }
    dskDmaLeft = 0; dsklen = dsklenPrev = 0; dsksync = 0x4489;
    lastCiaBPrb = 0xFF;
    memset(lineBits, 0, sizeof lineBits); lineBitsMin = LINE_BITS; lineBitsMax = 0;
    clxdat = 0; clxcon = 0;
    cpu.reset();
    updateIpl();
}

void Amiga::reset() { powerOn(); }

void Amiga::resetDevices() {
    // The RESET instruction resets the CIAs (bringing back the ROM overlay) and
    // quietens the custom chips.
    for (auto& c : cia) c = Cia();
    overlay = true;
    hdBoard = !aga() && !hdImage.empty(); hdBoardBase = 0;      // to be configured again
    intena = 0; dmacon = 0;
    updateIpl();
}

// ------------------------------------------------------------------ memory map

uint8_t Amiga::read8(uint32_t a) {
    a &= 0xFFFFFF;
    if (aga() && ((a >= 0xDA0000 && a < 0xDC0000) || (a >= 0xDE0000 && a < 0xDF0000))) return gayleRead(a);
    if (a < 0x200000) return overlay && a < 0x80000 ? kick[a & kickMask] : chip[a & chipMask];
    if (a >= 0xBF0000 && a < 0xC00000) {
        if ((a & 1) && !(a & 0x1000)) return ciaRead(0, (a >> 8) & 15);
        if (!(a & 1) && !(a & 0x2000)) return ciaRead(1, (a >> 8) & 15);
        return 0xFF;
    }
    if (a >= 0xC00000 && a < 0xC80000 && model == MODEL_A500) return slow[a & 0x7FFFF];
    if (a >= 0xDF0000 && a < 0xE00000) { uint16_t v = customRead(a & 0x1FE); return (a & 1) ? uint8_t(v) : uint8_t(v >> 8); }
    if (a >= 0xF80000) return kick[a & kickMask];
    if (onBoard(a)) return boardRead(a);
    if (a >= 0xE80000 && a < 0xF00000) return 0xFF;
    return 0;
}

uint16_t Amiga::read16(uint32_t a) {
    a &= 0xFFFFFF;
    if (aga() && ((a >= 0xDA0000 && a < 0xDC0000) || (a >= 0xDE0000 && a < 0xDF0000))) {
        if (a >= 0xDA0000 && a < 0xDA2004) return ideRead16(a);
        return uint16_t(gayleRead(a) << 8 | gayleRead(a + 1));
    }
    if (a < 0x200000) {
        if (overlay && a < 0x80000) { uint32_t o = a & kickMask; return uint16_t(kick[o] << 8 | kick[o + 1]); }
        return chipRead16(a);
    }
    if (a >= 0xBF0000 && a < 0xC00000) {
        uint8_t hi = !(a & 0x2000) ? ciaRead(1, (a >> 8) & 15) : 0xFF;
        uint8_t lo = !(a & 0x1000) ? ciaRead(0, (a >> 8) & 15) : 0xFF;
        return uint16_t(hi << 8 | lo);
    }
    if (a >= 0xC00000 && a < 0xC80000 && model == MODEL_A500) { uint32_t o = a & 0x7FFFF; return uint16_t(slow[o] << 8 | slow[o + 1]); }
    if (a >= 0xDF0000 && a < 0xE00000) return customRead(a & 0x1FE);
    if (a >= 0xF80000) { uint32_t o = a & kickMask; return uint16_t(kick[o] << 8 | kick[o + 1]); }
    if (onBoard(a)) return uint16_t(boardRead(a) << 8 | boardRead(a + 1));
    if (a >= 0xE80000 && a < 0xF00000) return 0xFFFF;
    return 0;
}

void Amiga::write8(uint32_t a, uint8_t v) {
    a &= 0xFFFFFF;
    if (aga() && ((a >= 0xDA0000 && a < 0xDC0000) || (a >= 0xDE0000 && a < 0xDF0000))) { gayleWrite(a, v); return; }
    if (a < 0x200000) { chip[a & chipMask] = v; return; }
    if (a >= 0xBF0000 && a < 0xC00000) {
        if ((a & 1) && !(a & 0x1000)) ciaWrite(0, (a >> 8) & 15, v);
        if (!(a & 1) && !(a & 0x2000)) ciaWrite(1, (a >> 8) & 15, v);
        return;
    }
    if (a >= 0xC00000 && a < 0xC80000 && model == MODEL_A500) { slow[a & 0x7FFFF] = v; return; }
    // A byte written to a custom register lands in both halves.
    if (a >= 0xDF0000 && a < 0xE00000) { customWrite(a & 0x1FE, uint16_t(v << 8 | v)); return; }
    if (onBoard(a)) boardWrite(a, v);
}

void Amiga::write16(uint32_t a, uint16_t v) {
    a &= 0xFFFFFF;
    if (aga() && ((a >= 0xDA0000 && a < 0xDC0000) || (a >= 0xDE0000 && a < 0xDF0000))) {
        if (a >= 0xDA0000 && a < 0xDA2004) { ideWrite16(a, v); return; }
        gayleWrite(a, uint8_t(v >> 8));
        return;
    }
    if (a < 0x200000) { chipWrite16(a, v); return; }
    if (a >= 0xBF0000 && a < 0xC00000) {
        if (!(a & 0x2000)) ciaWrite(1, (a >> 8) & 15, uint8_t(v >> 8));
        if (!(a & 0x1000)) ciaWrite(0, (a >> 8) & 15, uint8_t(v));
        return;
    }
    if (a >= 0xC00000 && a < 0xC80000 && model == MODEL_A500) { uint32_t o = a & 0x7FFFF; slow[o] = uint8_t(v >> 8); slow[o + 1] = uint8_t(v); return; }
    if (a >= 0xDF0000 && a < 0xE00000) { customWrite(a & 0x1FE, v); return; }
    if (onBoard(a)) boardWrite16(a, v);
}

// ------------------------------------------------------------------ custom registers

uint16_t Amiga::customRead(uint32_t reg) {
    switch (reg) {
        case 0x002: return uint16_t((dmacon & 0x07FF) | (bltBusy > 0 || bltPending ? 0x4000 : 0) | (bltZero ? 0x2000 : 0));
        case 0x004: return uint16_t((lof ? 0x8000 : 0) | (aga() ? 0x2200 : model == MODEL_A500PLUS ? 0x2000 : 0) | ((vpos >> 8) & 7));
        case 0x006: return uint16_t((vpos & 0xFF) << 8 | (hpos & 0xFF));
        case 0x008: return 0;
        case 0x00A: return uint16_t((mouseY & 0xFF) << 8 | (mouseX & 0xFF));
        case 0x00C: {
            bool r = joy & JOY_RIGHT, l = joy & JOY_LEFT, d = joy & JOY_DOWN, u = joy & JOY_UP;
            return uint16_t((r ? 2 : 0) | (l ? 0x200 : 0) | ((d != r) ? 1 : 0) | ((u != l) ? 0x100 : 0));
        }
        case 0x00E: { uint16_t v = uint16_t(clxdat | 0x8000); clxdat = 0; return v; }
        case 0x010: return adkcon;
        case 0x012: case 0x014: return 0;
        case 0x016: {
            uint16_t v = 0xFF00;
            for (int b = 0; b < 4; b++) {
                int out = 9 + 2 * b, dat = 8 + 2 * b;
                if (potgo & (1 << out)) v = uint16_t((v & ~(1 << dat)) | (potgo & (1 << dat)));
            }
            // The right button joins the line to ground, even when it's an output held high, as Intuition has it.
            if (mouseButtons & 2) v &= uint16_t(~0x0400);
            return v;
        }
        case 0x018:                                           // SERDATR
            if (!serial.enabled) return 0x3000;
            return uint16_t((intreq & 0x0800 ? 0x4000 : 0) | (serTxFull ? 0 : 0x2000) | (serTxTime > 0 ? 0 : 0x1000) | 0x0800 | serRx);
        case 0x01A: return dskbytr;
        case 0x01C: return intena;
        case 0x01E: return intreq;
        case 0x07C: return aga() ? 0x00F8 : model == MODEL_A500PLUS ? 0xFFFC : 0xFFFF;
        default: return 0xFFFF;
    }
}

void Amiga::customWrite(uint32_t reg, uint16_t v, bool fromCopper) {
    (void)fromCopper;
    auto setHi = [](uint32_t& p, uint16_t v) { p = (p & 0xFFFF) | (uint32_t(v & 0x1F) << 16); };   // 2 MB of chip RAM
    auto setLo = [](uint32_t& p, uint16_t v) { p = (p & 0x1F0000) | (v & 0xFFFE); };
    if (reg >= 0x180 && reg < 0x1C0) { colorWrite(int(reg), v); return; }
    if (reg >= 0x0E0 && reg < (aga() ? 0x100u : 0x0F8u)) {
        fetchUpTo(hpos);
        int p = (reg - 0x0E0) >> 2;
        if (reg & 2) setLo(bplpt[p], v); else setHi(bplpt[p], v);
        return;
    }
    if (reg >= 0x120 && reg < 0x140) {
        int n = (reg - 0x120) >> 2;
        if (reg & 2) setLo(spr[n].pt, v); else setHi(spr[n].pt, v);
        return;
    }
    if (reg >= 0x140 && reg < 0x180) {
        int n = (reg - 0x140) >> 3, r = reg & 6;
        Sprite& s = spr[n];
        if (r == 0) { s.pos = v; s.vstart = (s.pos >> 8) | ((s.ctl & 4) << 6); }
        if (r == 2) { s.ctl = v; s.vstart = (s.pos >> 8) | ((s.ctl & 4) << 6); s.vstop = (s.ctl >> 8) | ((s.ctl & 2) << 7); s.dmaActive = false; }
        deniseWrite(uint16_t(reg), v);
        return;
    }
    if (reg >= 0x0A0 && reg < 0x0E0) {
        Audio& a = aud[(reg - 0x0A0) >> 4];
        switch (reg & 0xE) {
            case 0x0: a.lc = (a.lc & 0xFFFF) | (uint32_t(v & 0x1F) << 16); break;
            case 0x2: a.lc = (a.lc & 0x1F0000) | (v & 0xFFFE); break;
            case 0x4: a.len = v; break;
            case 0x6: a.per = v; break;
            case 0x8: a.vol = v & 0x7F; if (a.vol > 64) a.vol = 64; break;
            case 0xA:
                a.dat = v;
                // Played by the CPU (no DMA): two bytes, then an interrupt asks for more.
                if (!dmaOn((reg - 0x0A0) >> 4) && a.state == 0) { a.buf = v; a.state = 2; a.counter = std::max<int>(a.per, 64); }
                break;
        }
        return;
    }
    switch (reg) {
        case 0x020: setHi(dskpt, v); break;
        case 0x022: setLo(dskpt, v); break;
        case 0x024:
            if (!(v & 0x8000)) { dskDmaLeft = 0; }
            else if (dsklenPrev & 0x8000) {
                // Written twice with DMA on: start reading or writing.
                dskDmaLeft = v & 0x3FFF;
                dskDmaWrite = v & 0x4000;
                dskWaitSync = !dskDmaWrite && (adkcon & 0x0400);
                if (dbg) fprintf(stderr, "disk DMA %s %d words to %06X cyl %d side %d sync %d\n", dskDmaWrite ? "write" : "read", dskDmaLeft, dskpt, dsk.cyl, dsk.side, dskWaitSync);
            }
            dsklenPrev = v; dsklen = v;
            break;
        case 0x02A: lof = v & 0x8000; break;
        case 0x02E: copDanger = v & 2; break;
        case 0x034: potgo = v; break;
        case 0x030: if (serial.enabled) { serTxData = uint8_t(v); serTxFull = true; } break;   // SERDAT
        case 0x032: serper = v; break;                                                        // SERPER
        case 0x040: bltcon0 = v; break;
        case 0x042: bltcon1 = v; break;
        case 0x044: bltafwm = v; break;
        case 0x046: bltalwm = v; break;
        case 0x048: setHi(bltpt[2], v); break;
        case 0x04A: setLo(bltpt[2], v); break;
        case 0x04C: setHi(bltpt[1], v); break;
        case 0x04E: setLo(bltpt[1], v); break;
        case 0x050: setHi(bltpt[0], v); break;
        case 0x052: setLo(bltpt[0], v); break;
        case 0x054: setHi(bltpt[3], v); break;
        case 0x056: setLo(bltpt[3], v); break;
        case 0x058: {
            int h = v & 0x3F, vv = v >> 6;
            blitStart(h ? h : 64, vv ? vv : 1024);
            break;
        }
        case 0x05A: if (ecs()) bltcon0 = uint16_t((bltcon0 & 0xFF00) | (v & 0xFF)); break;
        case 0x05C: if (ecs()) bltsizeV = v & 0x7FFF; break;
        case 0x05E: if (ecs()) { int h = v & 0x7FF; blitStart(h ? h : 2048, bltsizeV ? bltsizeV : 32768); } break;
        case 0x060: bltmod[2] = int16_t(v & 0xFFFE); break;
        case 0x062: bltmod[1] = int16_t(v & 0xFFFE); break;
        case 0x064: bltmod[0] = int16_t(v & 0xFFFE); break;
        case 0x066: bltmod[3] = int16_t(v & 0xFFFE); break;
        case 0x070: bltdat[2] = v; break;
        case 0x072: bltdat[1] = v; break;
        case 0x074: bltdat[0] = v; break;
        case 0x07E: dsksync = v; break;
        case 0x080: setHi(cop1lc, v); break;
        case 0x082: setLo(cop1lc, v); break;
        case 0x084: setHi(cop2lc, v); break;
        case 0x086: setLo(cop2lc, v); break;
        case 0x088: copPc = cop1lc; copState = COP_FETCH; copDelay = 2; break;
        case 0x08A: copPc = cop2lc; copState = COP_FETCH; copDelay = 2; break;
        case 0x08E: diwstrt = v; diwhighValid = false; deniseWrite(uint16_t(reg), v); break;
        case 0x090: diwstop = v; diwhighValid = false; deniseWrite(uint16_t(reg), v); break;
        case 0x1E4: if (ecs()) { diwhigh = v; diwhighValid = true; deniseWrite(uint16_t(reg), v); } break;
        case 0x106: if (aga()) { bplcon3 = v; deniseWrite(uint16_t(reg), v); } break;
        case 0x10C: if (aga()) { bplcon4 = v; deniseWrite(uint16_t(reg), v); } break;
        case 0x1FC: if (aga()) { fetchUpTo(hpos); fmode = v; deniseWrite(uint16_t(reg), v); } break;
        case 0x092: fetchUpTo(hpos); ddfstrt = v & 0xFC; break;
        case 0x094: fetchUpTo(hpos); ddfstop = v & 0xFC; break;
        case 0x096: {
            fetchUpTo(hpos);
            uint16_t old = dmacon;
            if (v & 0x8000) dmacon |= v & 0x07FF; else dmacon &= uint16_t(~(v & 0x07FF));
            if (bltPending && dmaOn(6)) { bltPending = false; blitStart(bltsizeH, bltsizeV); }
            if ((old ^ dmacon) & 0x020F) audioDmaChange();
            break;
        }
        case 0x098: clxcon = v; break;
        case 0x09A:
            if (v & 0x8000) intena |= v & 0x7FFF; else intena &= uint16_t(~(v & 0x7FFF));
            updateIpl();
            break;
        case 0x09C:
            if (v & 0x8000) intreq |= v & 0x7FFF; else intreq &= uint16_t(~(v & 0x7FFF));
            ciaIrqCheck();
            updateIpl();
            break;
        case 0x09E: if (v & 0x8000) adkcon |= v & 0x7FFF; else adkcon &= uint16_t(~(v & 0x7FFF)); break;
        case 0x100: fetchUpTo(hpos); bplcon0 = v; deniseWrite(uint16_t(reg), v); break;
        case 0x102: fetchUpTo(hpos); bplcon1 = v; deniseWrite(uint16_t(reg), v); break;
        case 0x104: bplcon2 = v; deniseWrite(uint16_t(reg), v); break;
        case 0x108: fetchUpTo(hpos); bpl1mod = int16_t(v & 0xFFFE); break;
        case 0x10A: fetchUpTo(hpos); bpl2mod = int16_t(v & 0xFFFE); break;
        default: break;
    }
}

void Amiga::updateIpl() {
    int level = 0;
    if (intena & 0x4000) {
        uint16_t a = intena & intreq & 0x3FFF;
        if (a & 0x2000) level = 6;
        else if (a & 0x1800) level = 5;
        else if (a & 0x0780) level = 4;
        else if (a & 0x0070) level = 3;
        else if (a & 0x0008) level = 2;
        else if (a & 0x0007) level = 1;
    }
    cpu.setIpl(level);
}

// ------------------------------------------------------------------ copper

bool Amiga::copperCompare(uint16_t ir1, uint16_t ir2) const {
    int vp = ir1 >> 8, hp = ir1 & 0xFE;
    int ve = ((ir2 >> 8) & 0x7F) | 0x80, he = ir2 & 0xFE;
    int v = vpos & 0xFF, h = hpos & 0xFE;
    bool ok;
    if ((v & ve) > (vp & ve)) ok = true;
    else if ((v & ve) == (vp & ve)) ok = (h & he) >= (hp & he);
    else ok = false;
    if (ok && !(ir2 & 0x8000) && (bltBusy > 0 || bltPending)) ok = false;
    return ok;
}

void Amiga::copperCycle() {
    if (copDelay > 0) { copDelay--; return; }
    switch (copState) {
        case COP_STOP: return;
        case COP_FETCH: {
            copIr1 = chipRead16(copPc);
            copIr2 = chipRead16(copPc + 2);
            copPc += 4;
            if (!(copIr1 & 1)) {
                uint32_t reg = copIr1 & 0x1FE;
                if (reg < 0x40 && !copDanger) { copState = COP_STOP; return; }
                if (reg < 0x20) { copState = COP_STOP; return; }
                customWrite(reg, copIr2, true);
                copDelay = 1;                               // two DMA slots per instruction
            } else if (!(copIr2 & 1)) {
                copState = COP_WAIT;
                copDelay = 1;
            } else {
                if (copperCompare(copIr1, copIr2)) copPc += 4;   // SKIP
                copDelay = 1;
            }
            return;
        }
        case COP_WAIT:
            if (copperCompare(copIr1, copIr2)) { copState = COP_FETCH; copDelay = 1; }
            return;
        default: return;
    }
}

// ------------------------------------------------------------------ blitter

void Amiga::blitStart(int h, int v) {
    bltsizeH = uint16_t(h); bltsizeV = uint16_t(v);
    if (!dmaOn(6)) { bltPending = true; return; }
    bltPending = false;
    bltZero = true;
    int words;
    if (bltcon1 & 1) { blitLine(v); words = v * 4; }
    else {
        blitArea(h, v);
        int ch = ((bltcon0 >> 11) & 1) + ((bltcon0 >> 10) & 1) + ((bltcon0 >> 9) & 1) + ((bltcon0 >> 8) & 1);
        words = h * v * std::max(2, ch);
    }
    bltBusy = std::max(4, words);
    if (dbg) fprintf(stderr, "blit %s %dx%d con %04X/%04X A%06X B%06X C%06X D%06X pc %06X adat %04X fw %04X lw %04X bdat %04X\n", (bltcon1 & 1) ? "line" : "area", h, v, bltcon0, bltcon1, bltpt[0], bltpt[1], bltpt[2], bltpt[3], cpu.pc, bltdat[0], bltafwm, bltalwm, bltdat[1]);
}

void Amiga::blitArea(int w, int h) {
    bool useA = bltcon0 & 0x800, useB = bltcon0 & 0x400, useC = bltcon0 & 0x200, useD = bltcon0 & 0x100;
    int ash = bltcon0 >> 12, bsh = bltcon1 >> 12;
    uint8_t mt = uint8_t(bltcon0);
    bool desc = bltcon1 & 2;
    bool fill = bltcon1 & 0x18, efe = bltcon1 & 0x10;
    int inc = desc ? -2 : 2;
    uint32_t pa = bltpt[0], pb = bltpt[1], pc = bltpt[2], pd = bltpt[3];
    uint16_t preva = 0, prevb = 0;
    uint16_t bhold = 0;
    for (int y = 0; y < h; y++) {
        bool fc = bltcon1 & 4;
        for (int x = 0; x < w; x++) {
            uint16_t a = useA ? chipRead16(pa) : bltdat[0];
            if (useA) { bltdat[0] = a; pa += inc; }
            uint16_t am = a;
            if (x == 0) am &= bltafwm;
            if (x == w - 1) am &= bltalwm;
            uint16_t ahold = desc ? uint16_t((am << ash) | (ash ? (preva >> (16 - ash)) : 0))
                                  : uint16_t((uint32_t(preva) << 16 | am) >> ash);
            preva = am;
            if (useB) {
                uint16_t b = chipRead16(pb); pb += inc;
                bltdat[1] = b;
                bhold = desc ? uint16_t((b << bsh) | (bsh ? (prevb >> (16 - bsh)) : 0))
                             : uint16_t((uint32_t(prevb) << 16 | b) >> bsh);
                prevb = b;
            } else if (x == 0 && y == 0) {
                bhold = desc ? uint16_t(bltdat[1] << bsh) : uint16_t(bltdat[1] >> bsh);
            }
            uint16_t c = useC ? chipRead16(pc) : bltdat[2];
            if (useC) { bltdat[2] = c; pc += inc; }
            uint16_t d = 0;
            for (int bit = 0; bit < 8; bit++) {
                if (!(mt & (1 << bit))) continue;
                uint16_t t = uint16_t(((bit & 4) ? ahold : ~ahold) & ((bit & 2) ? bhold : ~bhold) & ((bit & 1) ? c : ~c));
                d |= t;
            }
            if (fill) {
                uint16_t out = 0;
                for (int i = 0; i < 16; i++) {
                    bool b = d & (1 << i);
                    bool o = efe ? (fc != b) : (fc || b);
                    fc = fc != b;
                    if (o) out |= uint16_t(1 << i);
                }
                d = out;
            }
            if (d) bltZero = false;
            if (useD) { chipWrite16(pd, d); pd += inc; }
        }
        if (useA) pa += desc ? -bltmod[0] : bltmod[0];
        if (useB) pb += desc ? -bltmod[1] : bltmod[1];
        if (useC) pc += desc ? -bltmod[2] : bltmod[2];
        if (useD) pd += desc ? -bltmod[3] : bltmod[3];
    }
    bltpt[0] = pa & 0x1FFFFE; bltpt[1] = pb & 0x1FFFFE; bltpt[2] = pc & 0x1FFFFE; bltpt[3] = pd & 0x1FFFFE;
}

void Amiga::blitLine(int n) {
    uint8_t mt = uint8_t(bltcon0);
    int shift = bltcon0 >> 12;
    int16_t acc = int16_t(bltpt[0]);
    bool sign = bltcon1 & 0x40;
    bool sud = bltcon1 & 0x10, sul = bltcon1 & 0x08, aul = bltcon1 & 0x04, sing = bltcon1 & 0x02;
    uint32_t p = bltpt[2];
    uint16_t tex = bltdat[1];
    int texShift = bltcon1 >> 12;
    tex = uint16_t((tex >> texShift) | (tex << (16 - texShift)));
    bool oneDot = false;
    auto incx = [&]() { if (++shift == 16) { shift = 0; p += 2; } };
    auto decx = [&]() { if (shift-- == 0) { shift = 15; p -= 2; } };
    auto incy = [&]() { p += bltmod[2]; oneDot = false; };
    auto decy = [&]() { p -= bltmod[2]; oneDot = false; };
    for (int i = 0; i < n; i++) {
        uint16_t a = uint16_t(bltdat[0] >> shift);
        uint16_t b = (tex & 1) ? 0xFFFF : 0;
        uint16_t c = chipRead16(p);
        uint16_t d = 0;
        for (int bit = 0; bit < 8; bit++) {
            if (!(mt & (1 << bit))) continue;
            d |= uint16_t(((bit & 4) ? a : ~a) & ((bit & 2) ? b : ~b) & ((bit & 1) ? c : ~c));
        }
        if (d) bltZero = false;
        if (!sing || !oneDot) chipWrite16(p, d);
        oneDot = true;
        if (!sign) acc = int16_t(acc + bltmod[0]); else acc = int16_t(acc + bltmod[1]);
        // SUD set: x is the major axis and y moves "sometimes" (HRM octant table).
        if (!sign) {
            if (sud) { if (sul) decy(); else incy(); }
            else { if (sul) decx(); else incx(); }
        }
        if (sud) { if (aul) decx(); else incx(); }
        else { if (aul) decy(); else incy(); }
        sign = acc < 0;
        tex = uint16_t((tex << 1) | (tex >> 15));
    }
    bltpt[0] = uint16_t(acc) | (bltpt[0] & 0x1F0000);
    bltpt[2] = bltpt[3] = p & 0x1FFFFE;
    bltcon0 = uint16_t((bltcon0 & 0x0FFF) | (shift << 12));
    bltcon1 = uint16_t((bltcon1 & ~0x40) | (sign ? 0x40 : 0));
}

// ------------------------------------------------------------------ bitplanes

int Amiga::planeCount(uint16_t con0) const {
    int n = (con0 >> 12) & 7;
    if (aga()) { if (con0 & 0x10) n = 8; return n; }
    if (n > 6) n = 4;
    if ((con0 & 0x8000) && n > 4) n = 4;
    return n;
}

void Amiga::lineFetchSetup() {
    int vstart = diwstrt >> 8;
    int vstop = (diwstop >> 8) | ((diwstop & 0x8000) ? 0 : 0x100);
    if (diwhighValid) {
        vstart |= (diwhigh & 7) << 8;
        vstop = (diwstop >> 8) | ((diwhigh >> 8) & 7) << 8;
    }
    if (vpos == vstart) vdiw = true;
    if (vpos == vstop) vdiw = false;
    if (lineBitsMax > lineBitsMin) memset(lineBits + lineBitsMin, 0, size_t(lineBitsMax - lineBitsMin));
    lineBitsMin = LINE_BITS; lineBitsMax = 0;
    fetchStart = -1; fetchWords = 0; fetchDone = 0;
    if (!vdiw || vpos < 0x19 || !dmaOn(8)) return;
    int planes = planeCount(bplcon0);
    if (planes == 0) return;
    int start = std::max<int>(0x18, ddfstrt), stop = std::min<int>(0xD8, ddfstop);
    if (stop < start) return;
    fetchRes = (aga() || ecs()) && (bplcon0 & 0x40) ? 2 : (bplcon0 & 0x8000) ? 1 : 0;
    fetchHires = fetchRes;
    static const int MULT[4] = {1, 2, 2, 4};
    fetchMult = aga() ? MULT[fmode & 3] : 1;
    int base = fetchRes == 0 ? 8 : fetchRes == 1 ? 4 : 2;      // CCKs per unit at 1x
    fetchUnit = base * fetchMult;
    fetchPlanes = planes;
    // Fetches come in blocks of 8 CCKs (times the fetch mode); the block holding
    // DDFSTOP is finished.
    int block = 8 * fetchMult;
    int blocks = (stop - start) / block + 1;
    // Hires at 1x runs half a block further: (stop - start) / 4 + 2 words, in whole
    // blocks (DDFSTRT 3C, DDFSTOP D0 is Workbench's 640 pixels: 40 words, not 38)
    if (fetchRes == 1 && fetchMult == 1) blocks = ((stop - start) / 4 + 3) / 2;
    fetchStart = start;
    fetchWords = blocks * (block / fetchUnit);                  // units, each fetchMult words a plane
}

void Amiga::fetchUpTo(int h) {
    if (fetchStart < 0) return;
    int pw = fetchRes == 0 ? 4 : fetchRes == 1 ? 2 : 1;       // super-hires pixels per pixel
    int lead = fetchRes == 0 ? 68 : fetchRes == 1 ? 36 : 20;   // display pipeline, super-hires pixels
    while (fetchDone < fetchWords) {
        int t = fetchStart + fetchDone * fetchUnit + fetchUnit - 1;
        if (t >= h) return;
        int base = 8 * (fetchStart + fetchDone * fetchUnit) + lead;
        uint16_t c1 = bplcon1;
        int d1 = ((c1 & 15) << 2) | (aga() ? (((c1 >> 10) & 3) << 6 | ((c1 >> 8) & 3)) : 0);
        int d2 = (((c1 >> 4) & 15) << 2) | (aga() ? (((c1 >> 14) & 3) << 6 | ((c1 >> 12) & 3)) : 0);
        for (int p = 0; p < fetchPlanes; p++) {
            int x = base + ((p & 1) ? d2 : d1);              // scroll delays, in super-hires pixels
            int x0 = x;
            uint8_t bit = uint8_t(1 << p);
            for (int w = 0; w < fetchMult; w++) {
                uint16_t word = chipRead16(bplpt[p]);
                bplpt[p] = (bplpt[p] + 2) & chipMask & ~1u;
                for (int i = 0; i < 16; i++, x += pw) {
                    if (x < 0 || x + pw > LINE_BITS) continue;
                    if (word & (0x8000 >> i)) for (int k = 0; k < pw; k++) lineBits[x + k] |= bit;
                }
            }
            lineBitsMin = std::min(lineBitsMin, std::max(0, x0));
            lineBitsMax = std::max(lineBitsMax, std::min(LINE_BITS, x));
        }
        fetchDone++;
        if (fetchDone == fetchWords) {
            for (int p = 0; p < fetchPlanes; p++)
                bplpt[p] = (bplpt[p] + ((p & 1) ? bpl2mod : bpl1mod)) & chipMask & ~1u;
        }
    }
}

// ------------------------------------------------------------------ sprites (Agnus DMA)

void Amiga::spriteDma() {
    if (!dmaOn(5) || vpos < 0x19) return;
    static const int SW[4] = {1, 2, 2, 4};
    int sw = aga() ? SW[(fmode >> 2) & 3] : 1;                  // words per data fetch
    for (int n = 0; n < 8; n++) {
        // A display fetch that starts early steals the later sprites' slots.
        if (fetchStart >= 0 && fetchStart <= 0x15 + 4 * n + 2 && fetchMult == 1) continue;
        Sprite& s = spr[n];
        int hx = 4 * (0x15 + 4 * n) + 2;
        auto ctlWords = [&]() {
            uint16_t pos = chipRead16(s.pt), ctl = chipRead16(s.pt + 2 * sw);
            s.pt = (s.pt + 4 * sw) & chipMask & ~1u;
            s.pos = pos; s.ctl = ctl;
            s.vstart = (pos >> 8) | ((ctl & 4) << 6);
            s.vstop = (ctl >> 8) | ((ctl & 2) << 7);
            events.push_back({hx, uint16_t(0x140 + 8 * n), pos});
            events.push_back({hx, uint16_t(0x142 + 8 * n), ctl});
        };
        auto dataWords = [&]() {
            uint64_t a = 0, b = 0;
            for (int w = 0; w < sw; w++) a = (a << 16) | chipRead16(s.pt + 2 * w);
            for (int w = 0; w < sw; w++) b = (b << 16) | chipRead16(s.pt + 2 * (sw + w));
            s.pt = (s.pt + 4 * sw) & chipMask & ~1u;
            // Left-aligned in 64 bits; event 0x4000 | n << 4 | k: k 0/1 A high/low, 2/3 B high/low, 4 width.
            a <<= 64 - 16 * sw; b <<= 64 - 16 * sw;
            uint16_t base = uint16_t(0x4000 | n << 4);
            events.push_back({hx, uint16_t(base | 4), uint32_t(16 * sw)});
            events.push_back({hx, uint16_t(base | 2), uint32_t(b >> 32)});
            events.push_back({hx, uint16_t(base | 3), uint32_t(b)});
            events.push_back({hx, uint16_t(base | 1), uint32_t(a)});
            events.push_back({hx, uint16_t(base | 0), uint32_t(a >> 32)});
        };
        if (vpos == 0x19) { ctlWords(); s.dmaActive = false; continue; }
        if (s.dmaActive) {
            if (vpos == s.vstop) { ctlWords(); s.dmaActive = false; if (vpos == s.vstart && s.vstart != s.vstop) { s.dmaActive = true; } }
            else { dataWords(); continue; }
        }
        if (!s.dmaActive && vpos == s.vstart && s.vstart != s.vstop) { s.dmaActive = true; dataWords(); }
    }
}

// ------------------------------------------------------------------ Denise / Lisa

void Amiga::deniseWrite(uint16_t reg, uint16_t v) {
    int hx = 4 * hpos + 2;
    events.push_back({hx, reg, v});
}

// Colour registers: 32 of 12 bits, or on the A1200 256 of 24 bits through
// BPLCON3's bank select and its LOCT (low nibbles) bit.
void Amiga::colorWrite(int reg, uint16_t v) {
    int n = (reg - 0x180) >> 1;
    uint32_t c;
    if (aga()) {
        n += 32 * ((bplcon3 >> 13) & 7);
        uint32_t old = color[n];
        if (bplcon3 & 0x200) {
            // Low nibbles only.
            uint32_t r = (v >> 8) & 15, g = (v >> 4) & 15, b = v & 15;
            c = (old & 0xF0F0F0) | r << 16 | g << 8 | b;
        } else c = rgb12(v);                           // high nibbles, low nibbles copied
    } else c = rgb12(v & 0xFFF);
    color[n] = c;
    events.push_back({4 * hpos + 2, uint16_t(0x1000 + n), c});
}

void Amiga::renderLine() {
    int y = vpos - FIRST_LINE;
    bool draw = y >= 0 && 2 * y + 1 < H;
    bool lace = bplcon0 & 4;
    uint32_t* row = draw ? fb + (2 * y + (lace && !lof ? 1 : 0)) * W : nullptr;
    size_t ev = 0, nev = events.size();
    auto apply = [&](const DEvent& e) {
        uint16_t r = e.reg;
        if (r >= 0x1000 && r < 0x1100) { dColor[r - 0x1000] = e.val; return; }
        if ((r & 0xF000) == 0x4000) {
            // Sprite data fetched by DMA (16, 32 or 64 bits wide).
            Sprite& s = spr[(r >> 4) & 7];
            switch (r & 7) {
                case 0: s.dData = (s.dData & 0xFFFFFFFFull) | uint64_t(e.val) << 32; s.armed = true; break;
                case 1: s.dData = (s.dData & ~0xFFFFFFFFull) | e.val; break;
                case 2: s.dDatb = (s.dDatb & 0xFFFFFFFFull) | uint64_t(e.val) << 32; break;
                case 3: s.dDatb = (s.dDatb & ~0xFFFFFFFFull) | e.val; break;
                case 4: s.width = int(e.val); break;
            }
            return;
        }
        if (r >= 0x140 && r < 0x180) {
            Sprite& s = spr[(r - 0x140) >> 3];
            switch (r & 6) {
                case 0: s.dPos = uint16_t(e.val); break;
                case 2: s.dCtl = uint16_t(e.val); s.armed = false; break;
                case 4: s.dData = uint64_t(e.val & 0xFFFF) << 48; s.width = 16; s.armed = true; break;
                case 6: s.dDatb = uint64_t(e.val & 0xFFFF) << 48; break;
            }
            return;
        }
        switch (r) {
            case 0x100: dBplcon0 = uint16_t(e.val); break;
            case 0x102: dBplcon1 = uint16_t(e.val); break;
            case 0x104: dBplcon2 = uint16_t(e.val); break;
            case 0x106: dBplcon3 = uint16_t(e.val); break;
            case 0x10C: dBplcon4 = uint16_t(e.val); break;
            case 0x1FC: dFmode = uint16_t(e.val); break;
        }
    };
    int hstart = (diwstrt & 0xFF) * 2, hstop = ((diwstop & 0xFF) | 0x100) * 2;
    if (diwhighValid) {
        hstart = ((diwstrt & 0xFF) | ((diwhigh & 0x20) << 3)) * 2;
        hstop = ((diwstop & 0xFF) | ((diwhigh & 0x2000) >> 5)) * 2;
    }
    uint32_t ham = dColor[0];
    bool anySprite = false;
    for (auto& s : spr) if (s.armed || s.shiftLeft) anySprite = true;
    for (size_t i = 0; i < nev; i++) if ((events[i].reg >= 0x140 && events[i].reg < 0x180) || (events[i].reg & 0xF000) == 0x4000) anySprite = true;
    if (!draw && !anySprite && clxcon == 0) {
        for (; ev < nev; ev++) apply(events[ev]);
        events.clear();
        return;
    }
    static const int PF2OF[8] = {0, 2, 4, 8, 16, 32, 64, 128};
    int sprPix[8] = {};
    for (int x = 0; x < W; x++) {
        int hx = FIRST_X + x;
        while (ev < nev && events[ev].hx <= hx) apply(events[ev++]);
        // Sprites shift one lores pixel per two hires pixels (or one hires pixel on the A1200 with SPRES).
        int spres = aga() ? (dBplcon3 >> 6) & 3 : 0;
        bool sprHires = spres >= 2;
        if (anySprite && (sprHires || !(hx & 1))) {
            for (int n = 0; n < 8; n++) {
                Sprite& s = spr[n];
                int hs = ((s.dPos & 0xFF) << 1) | (s.dCtl & 1);              // lores
                int hsHires = (hs << 1) | (aga() ? (s.dCtl >> 4) & 1 : 0);
                bool start = sprHires ? (hx == hsHires + 2) : ((hx >> 1) == hs + 1);
                if (s.armed && start) { s.shA = s.dData; s.shB = s.dDatb; s.shiftLeft = s.width; }
                if (s.shiftLeft > 0) {
                    sprPix[n] = int((s.shA >> 63) & 1) | int((s.shB >> 62) & 2);
                    s.shA <<= 1; s.shB <<= 1;
                    s.shiftLeft--;
                } else sprPix[n] = 0;
            }
        }
        bool inDiw = vdiw && hx >= hstart && hx < hstop;
        bool ecsena = dBplcon0 & 1;
        if (!inDiw) {
            if (row) row[x] = 0xFF000000u | ((aga() && ecsena && (dBplcon3 & 0x20)) ? 0 : dColor[0]);
            continue;
        }
        int planes = planeCount(dBplcon0);
        uint8_t bits = uint8_t(lineBits[2 * hx] & ((1 << planes) - 1));
        if (planes == 8) bits = lineBits[2 * hx];
        uint32_t pfColor = dColor[0];
        bool pf1 = false, pf2 = false;          // non-transparent playfield pixels
        bool dpf = dBplcon0 & 0x400;
        bool front2 = dBplcon2 & 0x40;
        int pfPri;                               // sprite pairs below this number are in front
        uint8_t xorMask = aga() ? uint8_t(dBplcon4 >> 8) : 0;
        if (dpf) {
            int i1 = (bits & 1) | ((bits >> 1) & 2) | ((bits >> 2) & 4) | ((bits >> 3) & 8);
            int i2 = ((bits >> 1) & 1) | ((bits >> 2) & 2) | ((bits >> 3) & 4) | ((bits >> 4) & 8);
            pf1 = i1 != 0; pf2 = i2 != 0;
            bool use2 = pf2 && (front2 || !pf1);
            int off2 = aga() ? PF2OF[(dBplcon3 >> 10) & 7] : 8;
            if (use2) { pfColor = dColor[(off2 + i2) & 0xFF]; pfPri = (dBplcon2 >> 3) & 7; }
            else if (pf1) { pfColor = dColor[i1]; pfPri = dBplcon2 & 7; }
            else pfPri = 7;
        } else if ((dBplcon0 & 0x800) && aga() && planes == 8) {
            // HAM8: the two low planes say what to do with the other six.
            int ctl = bits & 3, val = bits >> 2;
            switch (ctl) {
                case 0: ham = dColor[(val ^ (xorMask >> 2)) & 0x3F]; break;
                case 1: ham = (ham & 0xFFFF00) | uint32_t(val << 2) | (ham & 3); break;
                case 2: ham = (ham & 0x00FFFF) | uint32_t(val << 2 | ((ham >> 16) & 3)) << 16; break;
                case 3: ham = (ham & 0xFF00FF) | uint32_t(val << 2 | ((ham >> 8) & 3)) << 8; break;
            }
            pfColor = ham;
            pf1 = bits != 0;
            pfPri = (dBplcon2 >> 3) & 7;
        } else if ((dBplcon0 & 0x800) && planes >= 5 && planes <= 6) {
            int ctl = (bits >> 4) & 3, val = bits & 15;
            switch (ctl) {
                case 0: ham = dColor[val]; break;
                case 1: ham = (ham & 0xFFFF00) | uint32_t(val * 17); break;
                case 2: ham = (ham & 0x00FFFF) | uint32_t(val * 17) << 16; break;
                case 3: ham = (ham & 0xFF00FF) | uint32_t(val * 17) << 8; break;
            }
            pfColor = ham;
            pf1 = bits != 0;
            pfPri = (dBplcon2 >> 3) & 7;
        } else {
            bool ehb = planes == 6 && !(aga() && (dBplcon2 & 0x200));
            if (ehb && (bits & 0x20)) pfColor = (dColor[(bits ^ xorMask) & 31] >> 1) & 0x7F7F7F;
            else pfColor = dColor[(bits ^ xorMask) & 0xFF];
            pf1 = bits != 0;
            pfPri = (dBplcon2 >> 3) & 7;
        }
        uint32_t out = pfColor;
        if (anySprite) {
            int sprCol = -1, pair = -1;
            int ebank = aga() ? ((dBplcon4 >> 4) & 15) * 16 : 16, obank = aga() ? (dBplcon4 & 15) * 16 : 16;
            for (int k = 0; k < 4 && sprCol < 0; k++) {
                int a = sprPix[2 * k], b = sprPix[2 * k + 1];
                if (spr[2 * k + 1].dCtl & 0x80) {
                    int idx = a | (b << 2);
                    if (idx) { sprCol = obank + idx; pair = k; }
                } else if (a) { sprCol = ebank + 4 * k + a; pair = k; }
                else if (b) { sprCol = obank + 4 * k + b; pair = k; }
            }
            if (sprCol >= 0 && (!(pf1 || pf2) || pair < pfPri)) out = dColor[sprCol & 0xFF];
            // Collisions
            uint16_t c = 0;
            int enb = (clxcon >> 6) & 0x3F, mvb = clxcon & 0x3F;
            bool m1 = ((bits ^ mvb) & enb & 0x15) == 0, m2 = ((bits ^ mvb) & enb & 0x2A) == 0;
            bool grp[4];
            for (int k = 0; k < 4; k++) grp[k] = sprPix[2 * k] || ((clxcon & (0x1000 << k)) && sprPix[2 * k + 1]);
            if (m1 && m2) c |= 1;
            for (int k = 0; k < 4; k++) if (grp[k]) { if (m1) c |= uint16_t(2 << k); if (m2) c |= uint16_t(0x20 << k); }
            if (grp[0] && grp[1]) c |= 0x200;
            if (grp[0] && grp[2]) c |= 0x400;
            if (grp[0] && grp[3]) c |= 0x800;
            if (grp[1] && grp[2]) c |= 0x1000;
            if (grp[1] && grp[3]) c |= 0x2000;
            if (grp[2] && grp[3]) c |= 0x4000;
            clxdat |= c;
        }
        if (row) row[x] = 0xFF000000u | out;
    }
    for (; ev < nev; ev++) apply(events[ev]);
    events.clear();
    if (row && !lace) memcpy(row + W, row, W * sizeof(uint32_t));
}

// ------------------------------------------------------------------ Paula: audio

void Amiga::audioDmaChange() {
    for (int n = 0; n < 4; n++) {
        Audio& a = aud[n];
        bool on = dmaOn(n);
        if (on && !a.dmaWas) {
            a.pt = a.lc; a.lenLeft = a.len ? a.len : 0x10000;
            a.buf = chipRead16(a.pt); a.pt = (a.pt + 2) & 0x1FFFFE;
            if (--a.lenLeft == 0) { a.pt = a.lc; a.lenLeft = a.len ? a.len : 0x10000; }
            a.state = 2;
            a.counter = std::max<int>(a.per, 64);
            intreq |= uint16_t(0x80 << n);
            updateIpl();
        } else if (!on && a.dmaWas) {
            a.state = 0;
        }
        a.dmaWas = on;
    }
}

void Amiga::audioTick(int nck) {
    for (int n = 0; n < 4; n++) {
        Audio& a = aud[n];
        if (a.state == 0) continue;
        a.counter -= nck;
        while (a.counter <= 0) {
            a.counter += std::max<int>(a.per, 64);
            if (a.state == 2) { a.out = int8_t(a.buf >> 8); a.state = 3; }
            else {
                a.out = int8_t(a.buf);
                if (a.dmaWas) {
                    a.buf = chipRead16(a.pt); a.pt = (a.pt + 2) & 0x1FFFFE;
                    if (--a.lenLeft <= 0) {
                        a.pt = a.lc; a.lenLeft = a.len ? a.len : 0x10000;
                        intreq |= uint16_t(0x80 << n);
                        updateIpl();
                    }
                    a.state = 2;
                } else {
                    // CPU-fed: ask for the next word.
                    a.state = 0;
                    intreq |= uint16_t(0x80 << n);
                    updateIpl();
                    break;
                }
            }
        }
    }
}

void Amiga::audioSample() {
    int s = 0;
    for (auto& a : aud) s += a.out * int(a.vol);
    double x = s * 0.9;
    // The A500's fixed low-pass filter (about 4.5 kHz), plus the LED filter.
    double k = (cia[0].pra & 2) ? 0.47 : 0.33;
    filtL += (x - filtL) * k;
    dcBlock = filtL - dcIn + dcBlock * 0.999;
    dcIn = filtL;
    if (audioOut && audioN < audioMax) audioOut[audioN++] = int16_t(std::max(-32000.0, std::min(32000.0, dcBlock)));
}

// ------------------------------------------------------------------ Paula: disk

void Amiga::buildTrack(Disk& dsk) {
    dsk.track.assign(TRACK_WORDS, 0xAAAA);
    dsk.trackCyl = dsk.cyl; dsk.trackSide = dsk.side; dsk.trackDirty = false;
    if (!dsk.inserted || dsk.cyl > 79) return;
    int tr = dsk.cyl * 2 + dsk.side;
    size_t w = 0;
    uint32_t prev = 0;
    auto putLong = [&](uint32_t v) {
        if (w + 1 < dsk.track.size()) { dsk.track[w] = uint16_t(v >> 16); dsk.track[w + 1] = uint16_t(v); }
        w += 2;
        prev = v;
    };
    auto putOddEven = [&](uint32_t v) {
        uint32_t o = mfmClocks(v >> 1, prev); putLong(o);
        uint32_t e = mfmClocks(v, prev); putLong(e);
    };
    for (int s = 0; s < 11; s++) {
        size_t sectorStart = w;
        dsk.track[w++] = 0xAAAA; dsk.track[w++] = 0xAAAA;
        dsk.track[w++] = 0x4489; dsk.track[w++] = 0x4489;
        prev = 0x4489;
        uint32_t info = 0xFF000000u | uint32_t(tr) << 16 | uint32_t(s) << 8 | uint32_t(11 - s);
        putOddEven(info);
        for (int i = 0; i < 4; i++) putLong(mfmClocks(0, prev));      // label, odd
        for (int i = 0; i < 4; i++) putLong(mfmClocks(0, prev));      // label, even
        // Header checksum: the data bits of the info and label longs.
        uint32_t hsum = 0;
        for (size_t k = sectorStart + 4; k < sectorStart + 4 + 20; k += 2) hsum ^= uint32_t(dsk.track[k]) << 16 | dsk.track[k + 1];
        hsum &= 0x55555555;
        putOddEven(hsum);
        const uint8_t* data = &dsk.image[(size_t(tr) * 11 + s) * 512];
        uint32_t dsum = 0;
        uint32_t enc[256];
        uint32_t pv = 0;   // placeholder for clocks; recomputed below once checksum is placed
        (void)pv;
        for (int i = 0; i < 128; i++) {
            uint32_t v = uint32_t(data[4 * i]) << 24 | uint32_t(data[4 * i + 1]) << 16 | uint32_t(data[4 * i + 2]) << 8 | data[4 * i + 3];
            enc[i] = (v >> 1) & 0x55555555;
            enc[128 + i] = v & 0x55555555;
        }
        for (auto e : enc) dsum ^= e;
        putOddEven(dsum);
        for (int i = 0; i < 256; i++) putLong(mfmClocks(enc[i], prev));
    }
    // Clock bit at the join of the gap with the last sector.
    (void)prev;
}

void Amiga::flushTrack(Disk& dsk) {
    if (dsk.live) { liveWritten(dsk); return; }
    if (!dsk.trackDirty || dsk.trackCyl < 0 || dsk.trackCyl > 79) { dsk.trackDirty = false; return; }
    dsk.trackDirty = false;
    const auto& t = dsk.track;
    size_t n = t.size();
    auto at = [&](size_t i) { return t[i % n]; };
    auto lng = [&](size_t i) { return uint32_t(at(i)) << 16 | at(i + 1); };
    for (size_t i = 0; i < n; i++) {
        if (at(i) != 0x4489) continue;
        size_t p = i + 1;
        if (at(p) == 0x4489) p++;
        uint32_t info = ((lng(p) & 0x55555555) << 1) | (lng(p + 2) & 0x55555555);
        int tr = (info >> 16) & 0xFF, s = (info >> 8) & 0xFF;
        if ((info >> 24) != 0xFF || s >= 11 || tr != dsk.trackCyl * 2 + dsk.trackSide) continue;
        size_t d = p + 4 + 16 + 4 + 4;                // after info, label, header and data checksums
        uint32_t dsum = ((lng(p + 4 + 16 + 4) & 0x55555555) << 1) | (lng(p + 4 + 16 + 6) & 0x55555555);
        uint8_t out[512];
        uint32_t sum = 0;
        for (int k = 0; k < 128; k++) {
            uint32_t o = lng(d + 2 * k) & 0x55555555, e = lng(d + 256 + 2 * k) & 0x55555555;
            sum ^= o ^ e;
            uint32_t v = (o << 1) | e;
            out[4 * k] = uint8_t(v >> 24); out[4 * k + 1] = uint8_t(v >> 16); out[4 * k + 2] = uint8_t(v >> 8); out[4 * k + 3] = uint8_t(v);
        }
        if (sum != dsum) continue;
        uint8_t* dst = &dsk.image[(size_t(tr) * 11 + s) * 512];
        if (memcmp(dst, out, 512) != 0) { memcpy(dst, out, 512); dsk.dirty = true; }
        i = d + 510;
    }
}

void Amiga::diskTick() {
    // Both drives turn; Paula reads the selected one (DF0 when none is).
    for (int i = 0; i < 2; i++) {
        Disk& d = drv[i];
        if (!d.motor) continue;
        if ((d.wordTimer -= 2) > 0) { d.newWord = false; continue; }
        d.wordTimer += DISK_WORD_CCK2;
        if (d.live) { d.newWord = liveTurn(d, i); continue; }
        if (d.trackCyl != d.cyl || d.trackSide != d.side) { flushTrack(d); buildTrack(d); }
        d.pos++;
        d.newWord = true;                            // a new word under the head this tick
        if (d.pos >= int(d.track.size())) {
            d.pos = 0;
            // index pulse on FLG (DF1's only while it's selected)
            if (d.inserted && (i == 0 || d.selected)) { cia[1].icr |= 0x10; ciaIrqCheck(); }
        }
    }
    Disk& dsk = drv[1].selected && !drv[0].selected ? drv[1] : drv[0];
    if (!dsk.motor || !dsk.newWord) return;
    dsk.newWord = false;
    if (dsk.live) { livePaula(dsk); return; }
    uint16_t w = dsk.inserted ? dsk.track[dsk.pos] : 0;
    bool sync = w == dsksync;
    dskbytr = uint16_t(0x8000 | (dskDmaLeft > 0 && dmaOn(4) ? 0x4000 : 0) | (dskDmaWrite ? 0x2000 : 0) | (sync ? 0x1000 : 0) | (w & 0xFF));
    if (sync) { intreq |= 0x1000; updateIpl(); }
    if (dskDmaLeft <= 0 || !dmaOn(4)) return;
    if (dskDmaWrite) {
        if (dsk.inserted && !dsk.writeProtected) { dsk.track[dsk.pos] = chipRead16(dskpt); dsk.trackDirty = true; }
        dskpt = (dskpt + 2) & 0x1FFFFE;
    } else {
        if (dskWaitSync) { if (sync) dskWaitSync = false; return; }
        chipWrite16(dskpt, w);
        dskpt = (dskpt + 2) & 0x1FFFFE;
    }
    if (--dskDmaLeft == 0) {
        intreq |= 0x0002; updateIpl();
        if (dskDmaWrite) flushTrack(dsk);
    }
}

// ---- a real disk, through a Greaseweazle (core/livetracks.h)

bool Amiga::liveDiscConnect(const std::string& port, int bus, int unit, bool, std::string& err, int drive) {
    if (drive < 0 || drive >= floppyDrives()) { err = "There's no drive DF" + std::to_string(drive) + ":"; return false; }
    liveDiscDisconnect();
    auto l = std::make_unique<LiveTracks>();
    if (!l->connect(port, bus, unit, err)) return false;
    driveEject(drive);
    Disk& d = drv[drive];
    d.live = std::move(l);
    d.liveChanges = d.live->changes() - 1;
    liveFrame(d);
    return true;
}

void Amiga::liveDiscDisconnect() {
    for (int i = 0; i < 2; i++) if (drv[i].live) driveEject(i);
}

bool Amiga::liveDiscCopy(bool start) {
    for (auto& d : drv) if (d.live) {
        if (!start) d.live->copyStop();
        else if (!d.live->discIn()) return false;
        else { liveWritten(d); d.live->copyStart(); }
        return true;
    }
    return false;
}

int Amiga::liveDiscCopied(std::vector<uint8_t>& image, int& bad) {
    for (auto& d : drv) if (d.live) return d.live->copyProgress(&image, bad);
    return -1;
}

// Once a frame: has a disk gone in or out?
void Amiga::liveFrame(Disk& d) {
    if (!d.live) return;
    if (d.motor) d.live->busy();
    d.writeProtected = d.live->writeProtected();
    const int n = d.live->changes();
    if (d.live->unsure() && d.written.empty()) d.liveTrack.reset();
    if (n != d.liveChanges) {
        d.liveChanges = n;
        d.liveTrack.reset(); d.written.clear();
        d.changed = true;
        // one disk straight after another: the Amiga sees the first come out
        d.liveOut = d.inserted ? 75 : 0;
        d.inserted = false;
    }
    if (d.liveOut > 0) { d.liveOut--; return; }
    d.inserted = d.live->discIn();
}

// The next sixteen cells come under the head. False while the track is still on its way.
bool Amiga::liveTurn(Disk& d, int unit) {
    if (!d.inserted) return true;
    if (d.trackCyl != d.cyl || d.trackSide != d.side) {
        liveWritten(d);
        d.liveTrack.reset();
        d.trackCyl = d.cyl; d.trackSide = d.side;
    }
    if (!d.liveTrack && !(d.liveTrack = d.live->get(d.cyl, d.side))) return false;
    d.bitPos += 16;
    if (d.bitPos >= d.liveTrack->size()) {
        d.bitPos %= d.liveTrack->size();
        if (unit == 0 || d.selected) { cia[1].icr |= 0x10; ciaIrqCheck(); }
    }
    return true;
}

// What the Amiga has written to a track goes off to be put on the disk.
void Amiga::liveWritten(Disk& d) {
    if (d.written.empty()) return;
    auto now = std::make_shared<const LiveTracks::Cells>(std::move(d.written));
    d.written.clear();
    d.liveTrack = now;
    d.live->wrote(d.trackCyl, d.trackSide, now, d.writeStart);
}

void Amiga::livePaula(Disk& d) {
    if (!d.inserted || !d.liveTrack) {               // nothing in: nothing read, and what's written goes nowhere
        if (dskDmaLeft > 0 && dmaOn(4) && !(dskWaitSync && !dskDmaWrite)) {
            if (!dskDmaWrite) chipWrite16(dskpt, 0);
            dskpt = (dskpt + 2) & 0x1FFFFE;
            if (--dskDmaLeft == 0) { intreq |= 0x0002; updateIpl(); }
        }
        return;
    }
    if (dskDmaLeft > 0 && dskDmaWrite && dmaOn(4)) {
        if (d.written.empty()) { d.written = *d.liveTrack; d.writeStart = d.bitPos; }
        const uint16_t w = chipRead16(dskpt);
        if (!d.writeProtected) for (size_t i = 0; i < 16; i++) d.written[(d.bitPos + i) % d.written.size()] = (w >> (15 - i)) & 1;
        dskpt = (dskpt + 2) & 0x1FFFFE;
        if (--dskDmaLeft == 0) {
            intreq |= 0x0002; updateIpl();
            if (d.writeProtected) d.written.clear(); else liveWritten(d);
        }
        return;
    }
    const LiveTracks::Cells& c = d.written.empty() ? *d.liveTrack : d.written;
    for (size_t i = 0; i < 16; i++) {
        liveShift = uint16_t(liveShift << 1 | c[(d.bitPos + i) % c.size()]);
        const bool sync = liveShift == dsksync, whole = ++liveBits >= 16;
        if (whole || (sync && (adkcon & 0x0400))) {
            if (whole || dskWaitSync) diskWord(liveShift, sync);
            liveBits = 0;                            // (the sync word lines the rest up with it)
        } else if (sync) { intreq |= 0x1000; updateIpl(); }
    }
}

// A word off a real disk, into Paula
void Amiga::diskWord(uint16_t w, bool sync) {
    dskbytr = uint16_t(0x8000 | (dskDmaLeft > 0 && dmaOn(4) ? 0x4000 : 0) | (sync ? 0x1000 : 0) | (w & 0xFF));
    if (sync) { intreq |= 0x1000; updateIpl(); }
    if (dskDmaLeft <= 0 || !dmaOn(4) || dskDmaWrite) return;
    if (dskWaitSync) { if (sync) dskWaitSync = false; return; }
    chipWrite16(dskpt, w);
    dskpt = (dskpt + 2) & 0x1FFFFE;
    if (--dskDmaLeft == 0) { intreq |= 0x0002; updateIpl(); }
}

// ------------------------------------------------------------------ CIAs

uint8_t Amiga::ciaAPortA() {
    uint8_t v = 0xFF;
    for (const Disk& dsk : drv) {                                        // the selected drives pull the lines low
        if (!dsk.selected) continue;
        if (!dsk.inserted || dsk.changed) v &= uint8_t(~0x04);           // /CHNG
        if (dsk.inserted && dsk.writeProtected) v &= uint8_t(~0x08);   // /WPRO
        if (dsk.cyl == 0) v &= uint8_t(~0x10);                          // /TK0
        v &= uint8_t(~0x20);                                             // /RDY (ID bits are all 1s too: a 3.5" drive)
    }
    if (mouseButtons & 1) v &= uint8_t(~0x40);                          // port 0 fire = left button
    if (joy & JOY_FIRE) v &= uint8_t(~0x80);                            // port 1 fire
    return v;
}

uint8_t Amiga::ciaRead(int n, int reg) {
    Cia& c = cia[n];
    switch (reg) {
        case 0: {
            // (CIA-B port A bits 0-2: the printer's BUSY and POUT low, SEL high: ready)
            uint8_t in = n == 0 ? ciaAPortA() : 0xFC;
            // CIA-B port A: the serial port's /CD, /CTS and /DSR (low = active) from the modem.
            if (n == 1 && serial.enabled) in = uint8_t(in & ~(0x10 | 0x08 | (serial.carrier ? 0x20 : 0)));
            return uint8_t((c.pra & c.ddra) | (in & ~c.ddra));
        }
        case 1: return uint8_t((c.prb & c.ddrb) | (0xFF & ~c.ddrb));
        case 2: return c.ddra;
        case 3: return c.ddrb;
        case 4: return uint8_t(c.ta);
        case 5: return uint8_t(c.ta >> 8);
        case 6: return uint8_t(c.tb);
        case 7: return uint8_t(c.tb >> 8);
        case 8: { uint32_t t = c.todLatched ? c.todLatch : c.tod; c.todLatched = false; return uint8_t(t); }
        case 9: return uint8_t((c.todLatched ? c.todLatch : c.tod) >> 8);
        case 10: if (!c.todLatched) { c.todLatch = c.tod; c.todLatched = true; } return uint8_t(c.todLatch >> 16);
        case 12: return c.sdr;
        case 13: {
            uint8_t v = uint8_t(c.icr | ((c.icr & c.icrMask) ? 0x80 : 0));
            c.icr = 0;
            return v;
        }
        case 14: return c.cra;
        case 15: return c.crb;
        default: return 0xFF;
    }
}

void Amiga::ciaWrite(int n, int reg, uint8_t v) {
    Cia& c = cia[n];
    switch (reg) {
        case 0: c.pra = v; break;
        case 1:
            c.prb = v;
            // CIA-A port B is the parallel port: a write strobes the printer, whose ACK comes back on FLAG
            if (n == 0 && c.ddrb == 0xFF) { printer.put(v); c.icr |= 0x10; ciaIrqCheck(); }
            break;
        case 2: c.ddra = v; break;
        case 3: c.ddrb = v; break;
        case 4: c.taLatch = uint16_t((c.taLatch & 0xFF00) | v); break;
        case 5:
            c.taLatch = uint16_t((c.taLatch & 0x00FF) | (v << 8));
            if (!(c.cra & 1)) c.ta = c.taLatch;
            if (c.cra & 8) { c.ta = c.taLatch; c.cra |= 1; }
            break;
        case 6: c.tbLatch = uint16_t((c.tbLatch & 0xFF00) | v); break;
        case 7:
            c.tbLatch = uint16_t((c.tbLatch & 0x00FF) | (v << 8));
            if (!(c.crb & 1)) c.tb = c.tbLatch;
            if (c.crb & 8) { c.tb = c.tbLatch; c.crb |= 1; }
            break;
        case 8: case 9: case 10: {
            int sh = (reg - 8) * 8;
            if (c.crb & 0x80) c.alarm = (c.alarm & ~(0xFFu << sh)) | (uint32_t(v) << sh);
            else {
                c.tod = (c.tod & ~(0xFFu << sh)) | (uint32_t(v) << sh);
                c.todStopped = reg == 10;
                if (reg == 8) c.todStopped = false;
            }
            break;
        }
        case 12: c.sdr = v; break;
        case 13:
            if (v & 0x80) c.icrMask |= v & 0x1F; else c.icrMask &= uint8_t(~(v & 0x1F));
            break;
        case 14: {
            uint8_t old = c.cra;
            if (v & 0x10) c.ta = c.taLatch;
            c.cra = v & 0xEF;
            // Keyboard handshake: the serial port goes to output and back.
            if (n == 0 && (old & 0x40) && !(v & 0x40) && kbWaitAck) { kbWaitAck = false; kbTimer = 300; }
            break;
        }
        case 15:
            if (v & 0x10) c.tb = c.tbLatch;
            c.crb = v & 0xEF;
            break;
    }
    if (n == 0 && (reg == 0 || reg == 2)) {
        uint8_t out = uint8_t((c.pra & c.ddra) | (~c.ddra & 0x03));
        overlay = out & 1;
    }
    if (n == 1 && (reg == 1 || reg == 3)) {
        // Disk control on CIA-B port B (all active low).
        uint8_t b = uint8_t((c.prb & c.ddrb) | ~c.ddrb);
        for (int i = 0; i < (df1Connected ? 2 : 1); i++) {
            Disk& dsk = drv[i];
            uint8_t bit = uint8_t(0x08 << i);                            // SEL0, SEL1
            bool sel = !(b & bit);
            if (sel && (lastCiaBPrb & bit)) dsk.motor = !(b & 0x80) && dsk.inserted;   // motor latched on select
            dsk.selected = sel;
            dsk.dirIn = !(b & 0x02);
            dsk.side = (b & 0x04) ? 0 : 1;
            if (sel && !(b & 0x01) && (lastCiaBPrb & 0x01)) diskStep(dsk);
        }
        lastCiaBPrb = b;
    }
    ciaIrqCheck();
}

void Amiga::diskStep(Disk& dsk) {
    if (dsk.dirIn) { if (dsk.cyl < 83) dsk.cyl++; }
    else if (dsk.cyl > 0) dsk.cyl--;
    if (dsk.inserted) dsk.changed = false;
    else if (dsk.live) dsk.live->looked();
}

void Amiga::ciaTick(int n) {
    Cia& c = cia[n];
    bool taUnder = false;
    if (c.cra & 1) {
        if (c.ta == 0) {
            taUnder = true;
            c.icr |= 1;
            c.ta = c.taLatch;
            if (c.cra & 8) c.cra &= uint8_t(~1);
        } else c.ta--;
    }
    if (c.crb & 1) {
        int mode = (c.crb >> 5) & 3;
        if (mode == 0 || (mode == 2 && taUnder)) {
            if (c.tb == 0) {
                c.icr |= 2;
                c.tb = c.tbLatch;
                if (c.crb & 8) c.crb &= uint8_t(~1);
            } else c.tb--;
        }
    }
}

void Amiga::ciaTod(int n) {
    Cia& c = cia[n];
    if (c.todStopped) return;
    c.tod = (c.tod + 1) & 0xFFFFFF;
    if (c.tod == c.alarm) c.icr |= 4;
}

void Amiga::ciaIrqCheck() {
    bool chg = false;
    if (cia[0].icr & cia[0].icrMask & 0x1F) { if (!(intreq & 0x0008)) chg = true; intreq |= 0x0008; }
    if (cia[1].icr & cia[1].icrMask & 0x1F) { if (!(intreq & 0x2000)) chg = true; intreq |= 0x2000; }
    if (chg) updateIpl();
}

// ------------------------------------------------------------------ keyboard

void Amiga::setKey(int key, bool down) {
    if (key < 0 || key > 0x7F) return;
    keysDown = std::max(0, keysDown + (down ? 1 : -1));
    if (keyQueue.size() < 20) keyQueue.push_back(uint8_t(key | (down ? 0 : 0x80)));
}

void Amiga::kbPoll(int n) {
    if (kbWaitAck) {
        // No handshake: give up on this byte after a while.
        if ((kbAckTimer -= n) <= 0) { kbWaitAck = false; kbTimer = 1000; }
        return;
    }
    if (kbTimer > 0) { kbTimer -= n; return; }
    if (keyQueue.empty()) return;
    uint8_t b = keyQueue.front();
    keyQueue.erase(keyQueue.begin());
    cia[0].sdr = uint8_t(~((b << 1) | (b >> 7)));
    cia[0].icr |= 0x08;
    kbWaitAck = true;
    kbAckTimer = CCK_PER_SEC / 7;
    ciaIrqCheck();
}

void Amiga::setMouse(int dx, int dy, int buttons) {
    mouseDx += dx; mouseDy += dy;
    mouseButtons = buttons & 3;
}

// ------------------------------------------------------------------ Gayle and the IDE port (A1200)

namespace {
void put32(uint8_t* p, uint32_t v) { p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v); }
uint32_t get32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
void rdbChecksum(uint8_t* blk) {
    put32(blk + 8, 0);
    uint32_t sum = 0;
    uint32_t n = get32(blk + 4);
    for (uint32_t i = 0; i < n && i < 128; i++) sum += get32(blk + 4 * i);
    put32(blk + 8, uint32_t(-int32_t(sum)));
}
}

// A disk image with a Rigid Disk Block is used as it is. A bare partition (a
// WinUAE-style hardfile) gets a made-up RDB in front so scsi.device finds it:
// one partition, DH0, bootable, with the file system type from its first block.
void Amiga::setHardDisk(const uint8_t* data, size_t len) {
    bool rdb = false;
    for (int b = 0; b < 16 && size_t(b + 1) * 512 <= len; b++)
        if (memcmp(data + b * 512, "RDSK", 4) == 0) rdb = true;
    hdPrefix = rdb ? 0 : 32 * 512;
    hdImage.assign(hdPrefix, 0);
    hdImage.insert(hdImage.end(), data, data + len);
    if (!rdb) {
        uint32_t blocks = uint32_t(len / 512);
        uint32_t cyls = blocks / 32 + 1;                       // 32 blocks a cylinder, the RDB in cylinder 0
        uint8_t* r = hdImage.data();
        memcpy(r, "RDSK", 4);
        put32(r + 4, 64); put32(r + 12, 7); put32(r + 16, 512); put32(r + 20, 0x17);
        put32(r + 24, 0xFFFFFFFF); put32(r + 28, 1); put32(r + 32, 0xFFFFFFFF); put32(r + 36, 0xFFFFFFFF);
        for (int i = 10; i < 16; i++) put32(r + 4 * i, 0xFFFFFFFF);
        put32(r + 64, cyls); put32(r + 68, 32); put32(r + 72, 1); put32(r + 76, 1);
        put32(r + 80, cyls); put32(r + 96, cyls); put32(r + 100, cyls); put32(r + 104, 3);
        put32(r + 128, 0); put32(r + 132, 31); put32(r + 136, 1); put32(r + 140, cyls - 1);
        put32(r + 144, 32); put32(r + 152, 1);
        memcpy(r + 160, "KILOBYTE", 8); memcpy(r + 168, "HARDFILE        ", 16); memcpy(r + 184, "1.0 ", 4);
        rdbChecksum(r);
        uint8_t* p = r + 512;
        memcpy(p, "PART", 4);
        put32(p + 4, 64); put32(p + 12, 7); put32(p + 16, 0xFFFFFFFF); put32(p + 20, 1);
        p[36] = 3; memcpy(p + 37, "DH0", 3);
        uint32_t env[17] = {16, 128, 0, 1, 1, 32, 2, 0, 0, 1, cyls - 1, 30, 0, 0x1FE00, 0x7FFFFFFE, 0,
                            len >= 4 ? get32(data) : 0x444F5301};
        if ((env[16] & 0xFFFFFF00) != 0x444F5300) env[16] = 0x444F5301;
        for (int i = 0; i < 17; i++) put32(p + 128 + 4 * i, env[i]);
        rdbChecksum(p);
    }
    uint32_t total = uint32_t(hdImage.size() / 512);
    hdHeads = 16; hdSecs = 63;
    hdCyl = std::min<uint32_t>(65535, (total + 16 * 63 - 1) / (16 * 63));
    hdChunkDirty.assign((len >> 16) + 1, 0);
    hdDirty = false;
    ideStatus = 0x50;
}

std::vector<uint8_t> Amiga::makeHardDisk(int megabytes, const std::string& name, bool oldFs) {
    uint32_t n = uint32_t(megabytes) * 2048;
    std::vector<uint8_t> img(size_t(n) * 512, 0);
    auto blk = [&](uint32_t b) { return img.data() + size_t(b) * 512; };
    auto checksum = [&](uint32_t b, int at) {
        uint8_t* p = blk(b);
        put32(p + at, 0);
        uint32_t sum = 0;
        for (int i = 0; i < 128; i++) sum += get32(p + 4 * i);
        put32(p + at, uint32_t(-int32_t(sum)));
    };
    memcpy(img.data(), oldFs ? "DOS\0" : "DOS\1", 4);
    uint32_t root = (n + 1) / 2;
    uint32_t nbm = (n - 2 + 127 * 32 - 1) / (127 * 32);
    uint8_t* r = blk(root);
    put32(r + 0x000, 2); put32(r + 0x00C, 0x48); put32(r + 0x138, 0xFFFFFFFF);
    for (uint32_t i = 0; i < nbm && i < 25; i++) put32(r + 0x13C + 4 * i, root + 1 + i);
    // Days since 1978 for the dates.
    uint32_t days = uint32_t((time(nullptr) - 252460800) / 86400);
    for (int off : {0x1A4, 0x1D8, 0x1E4}) put32(r + off, days);
    std::string nm = name.empty() ? "Work" : name.substr(0, 30);
    r[0x1B0] = uint8_t(nm.size());
    memcpy(r + 0x1B1, nm.data(), nm.size());
    put32(r + 0x1FC, 1);
    checksum(root, 0x14);
    for (uint32_t i = 0; i < nbm && i < 25; i++) {
        uint32_t bm = root + 1 + i;
        uint8_t* p = blk(bm);
        for (int k = 0; k < 127; k++) {
            uint32_t word = 0;
            for (int j = 0; j < 32; j++) {
                uint32_t b = 2 + (i * 127 + uint32_t(k)) * 32 + uint32_t(j);
                if (b < n && b != root && !(b > root && b <= root + nbm)) word |= 1u << j;
            }
            put32(p + 4 + 4 * k, word);
        }
        checksum(bm, 0);
    }
    return img;
}

int Amiga::attachHardDiskFile(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return 1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> d;
    if (n >= 65536) { d.resize(size_t(n)); if (fread(d.data(), 1, d.size(), f) != d.size()) d.clear(); }
    fclose(f);
    if (d.empty()) return 1;
    setHardDisk(d.data(), d.size());
    powerOn();
    return 0;
}

int Amiga::flushHardDiskFile(const std::string& path) {
    if (!hdDirty || hdImage.empty()) return 0;
    size_t len = hdImage.size() - hdPrefix;
    FILE* f = fopen(path.c_str(), "r+b");
    bool whole = false;
    if (f) { fseek(f, 0, SEEK_END); whole = size_t(ftell(f)) != len; }
    else { f = fopen(path.c_str(), "wb"); whole = true; if (!f) return 1; }
    bool ok = true;
    for (size_t c = 0; c < hdChunkDirty.size(); c++) {
        if (!whole && !hdChunkDirty[c]) continue;
        size_t at = c << 16;
        if (at >= len) break;
        size_t n = std::min<size_t>(0x10000, len - at);
        if (fseek(f, long(at), SEEK_SET) != 0 || fwrite(hdImage.data() + hdPrefix + at, 1, n, f) != n) { ok = false; break; }
        hdChunkDirty[c] = 0;
    }
    if (fclose(f) != 0) ok = false;
    if (ok) hdDirty = false;
    return ok ? 0 : 1;
}

std::vector<uint8_t> Amiga::takeHardDisk() {
    hdDirty = false;
    std::fill(hdChunkDirty.begin(), hdChunkDirty.end(), 0);
    if (hdImage.empty()) return {};
    return std::vector<uint8_t>(hdImage.begin() + long(hdPrefix), hdImage.end());
}

void Amiga::removeHardDisk() { hdImage.clear(); hdChunkDirty.clear(); hdDirty = false; hdPrefix = 0; ideStatus = 0; }

uint8_t Amiga::gayleRead(uint32_t a) {
    if (dbg) fprintf(stderr, "gayle r %06X pc %06X\n", a, cpu.pc);
    if (a >= 0xDE0000) {
        if ((a & 0xF000) == 0x1000) {
            // Gayle's ID, a bit at a time: $D0.
            uint8_t v = (0xD0 << (gayleIdCount & 7)) & 0x80;
            gayleIdCount++;
            return v;
        }
        return 0;
    }
    if (a >= 0xDA8000) {
        switch ((a >> 12) & 3) {
            case 0: return gayleCs;
            case 1: return gayleIrq;
            case 2: return gayleInten;
            default: return gayleCfg;
        }
    }
    if ((a & 0xFFFF) >= 0x2000 && (a & 0xFFFF) < 0x2020) return ideReadReg(((a & 0x1F) >> 2) & 7);
    if ((a & 0xFFFF) == 0x3018) return hdImage.empty() || (ideReg[6] & 0x10) ? 0xFF : ideStatus;   // alternate status
    return 0xFF;
}

void Amiga::gayleWrite(uint32_t a, uint8_t v) {
    if (dbg) fprintf(stderr, "gayle w %06X %02X pc %06X\n", a, v, cpu.pc);
    if (a >= 0xDE0000) { if ((a & 0xF000) == 0x1000) gayleIdCount = 0; return; }
    if (a >= 0xDA8000) {
        switch ((a >> 12) & 3) {
            case 0: gayleCs = uint8_t((gayleCs & 0x80) | (v & 0x7F)); break;
            case 1: gayleIrq &= v; break;                       // writing 0 bits clears them
            case 2: gayleInten = v; break;
            default: gayleCfg = v; break;
        }
        return;
    }
    if ((a & 0xFFFF) >= 0x2000 && (a & 0xFFFF) < 0x2020) { ideWriteReg(((a & 0x1F) >> 2) & 7, v); return; }
    if ((a & 0xFFFF) == 0x3018) {
        if ((v & 4) && !(ideDevCtl & 4)) {                      // software reset
            ideStatus = hdImage.empty() ? 0 : 0x50; ideError = 1; ideBufLen = 0; ideSectorsLeft = 0;
            ideReg[2] = ideReg[3] = 1; ideReg[4] = ideReg[5] = 0; ideReg[6] = 0;
        }
        ideDevCtl = v;
    }
}

uint16_t Amiga::ideRead16(uint32_t a) {
    if ((a & 0xFFFF) != 0x2000) return uint16_t(gayleRead(a) << 8 | gayleRead(a + 1));
    if (ideBufPos >= ideBufLen || ideWriting) return 0xFFFF;
    uint16_t v = uint16_t(ideBuf[ideBufPos] << 8 | ideBuf[ideBufPos + 1]);
    ideBufPos += 2;
    if (ideBufPos >= ideBufLen) {
        ideBufLen = 0;
        ideStatus &= ~0x08;
        if (ideSectorsLeft > 0) { if (ideReadSector()) ideIrq(); }
    }
    return v;
}

void Amiga::ideWrite16(uint32_t a, uint16_t v) {
    if ((a & 0xFFFF) != 0x2000) { gayleWrite(a, uint8_t(v >> 8)); return; }
    if (!ideWriting || ideBufPos >= ideBufLen) return;
    ideBuf[ideBufPos] = uint8_t(v >> 8); ideBuf[ideBufPos + 1] = uint8_t(v);
    ideBufPos += 2;
    if (ideBufPos >= ideBufLen) ideWriteSector();
}

uint32_t Amiga::ideLba() const {
    if (ideReg[6] & 0x40) return uint32_t(ideReg[6] & 15) << 24 | uint32_t(ideReg[5]) << 16 | uint32_t(ideReg[4]) << 8 | ideReg[3];
    uint32_t cyl = uint32_t(ideReg[5]) << 8 | ideReg[4];
    return (cyl * uint32_t(hdHeads) + (ideReg[6] & 15)) * uint32_t(hdSecs) + uint32_t(ideReg[3]) - 1;
}

void Amiga::ideSetLba(uint32_t lba) {
    if (ideReg[6] & 0x40) {
        ideReg[3] = uint8_t(lba); ideReg[4] = uint8_t(lba >> 8); ideReg[5] = uint8_t(lba >> 16);
        ideReg[6] = uint8_t((ideReg[6] & 0xF0) | ((lba >> 24) & 15));
        return;
    }
    uint32_t sec = lba % uint32_t(hdSecs) + 1, t = lba / uint32_t(hdSecs);
    uint32_t head = t % uint32_t(hdHeads), cyl = t / uint32_t(hdHeads);
    ideReg[3] = uint8_t(sec); ideReg[4] = uint8_t(cyl); ideReg[5] = uint8_t(cyl >> 8);
    ideReg[6] = uint8_t((ideReg[6] & 0xF0) | head);
}

void Amiga::ideIrq() {
    if (ideDevCtl & 2) return;                                   // nIEN
    gayleCs |= 0x80;
    gayleIrq |= 0x80;
    if (gayleInten & 0x80) { intreq |= 0x0008; updateIpl(); }
}

uint8_t Amiga::ideReadReg(int r) {
    if (hdImage.empty() || (ideReg[6] & 0x10)) return 0xFF;       // no drive (or the absent slave): the bus floats high
    switch (r) {
        case 0: return 0xFF;
        case 1: return ideError;
        case 7: gayleCs &= ~0x80; return ideStatus;
        default: return ideReg[r];   // 2 count, 3 sector, 4/5 cylinder, 6 drive/head
    }
}

void Amiga::ideWriteReg(int r, uint8_t v) {
    if (r == 0) return;
    if (r == 7) { ideCommand(v); return; }
    ideReg[r] = v;
}

bool Amiga::ideReadSector() {
    uint32_t lba = ideLba();
    size_t at = size_t(lba) * 512;
    if (at + 512 > hdImage.size()) {
        if (at >= size_t(hdCyl) * hdHeads * hdSecs * 512) { ideStatus = 0x51; ideError = 0x10; ideSectorsLeft = 0; ideIrq(); return false; }
        memset(ideBuf, 0, 512);
        if (at < hdImage.size()) memcpy(ideBuf, hdImage.data() + at, hdImage.size() - at);
    } else memcpy(ideBuf, hdImage.data() + at, 512);
    ideBufPos = 0; ideBufLen = 512; ideWriting = false;
    ideSectorsLeft--;
    ideSetLba(lba + 1);
    ideReg[2] = uint8_t(ideSectorsLeft);
    ideStatus = 0x58;                                            // DRDY DSC DRQ
    return true;
}

void Amiga::ideWriteSector() {
    uint32_t lba = ideLba();
    size_t at = size_t(lba) * 512;
    if (at >= hdPrefix && at + 512 <= hdImage.size()) {
        if (memcmp(hdImage.data() + at, ideBuf, 512) != 0) {
            memcpy(hdImage.data() + at, ideBuf, 512);
            size_t fo = at - hdPrefix;
            hdChunkDirty[fo >> 16] = 1;
            hdChunkDirty[(fo + 511) >> 16] = 1;
            hdDirty = true;
        }
    } else if (at < hdPrefix && at + 512 <= hdImage.size()) {
        memcpy(hdImage.data() + at, ideBuf, 512);              // the made-up RDB: kept for this session only
    }
    ideSetLba(lba + 1);
    ideSectorsLeft--;
    ideReg[2] = uint8_t(ideSectorsLeft);
    if (ideSectorsLeft > 0) { ideBufPos = 0; ideBufLen = 512; ideStatus = 0x58; }
    else { ideBufLen = 0; ideWriting = false; ideStatus = 0x50; }
    ideIrq();
}

void Amiga::ideCommand(uint8_t c) {
    if (hdImage.empty() || (ideReg[6] & 0x10)) return;
    ideCmd = c;
    ideError = 0;
    int count = ideReg[2] ? ideReg[2] : 256;
    switch (c) {
        case 0xEC: {                                             // IDENTIFY DEVICE
            uint16_t w[256] = {};
            uint32_t total = std::min<uint32_t>(uint32_t(hdImage.size() / 512), uint32_t(hdCyl) * hdHeads * hdSecs);
            w[0] = 0x0040; w[1] = uint16_t(hdCyl); w[3] = uint16_t(hdHeads); w[6] = uint16_t(hdSecs);
            auto str = [&](int at, int words, const char* t) {
                for (int i = 0; i < words * 2; i++) {
                    char ch = *t ? *t++ : ' ';
                    if (i & 1) w[at + i / 2] |= uint8_t(ch); else w[at + i / 2] = uint16_t(uint8_t(ch) << 8);
                }
            };
            str(10, 10, "KB0001"); str(23, 4, "1.0"); str(27, 20, "KILOBYTE DUO HARDFILE");
            w[47] = 0x8010; w[49] = 0x0200; w[51] = 0x0200; w[53] = 1;
            w[54] = uint16_t(hdCyl); w[55] = uint16_t(hdHeads); w[56] = uint16_t(hdSecs);
            w[57] = uint16_t(total); w[58] = uint16_t(total >> 16);
            w[59] = uint16_t(0x100 | ideMultiCount);
            w[60] = uint16_t(total); w[61] = uint16_t(total >> 16);
            // The A1200's data port has its byte lanes the other way round from a PC's,
            // and sector data goes through as it is: so the drive's own words arrive
            // swapped, and scsi.device swaps them back.
            for (int i = 0; i < 256; i++) { ideBuf[2 * i] = uint8_t(w[i]); ideBuf[2 * i + 1] = uint8_t(w[i] >> 8); }
            ideBufPos = 0; ideBufLen = 512; ideWriting = false; ideSectorsLeft = 0;
            ideStatus = 0x58;
            ideIrq();
            return;
        }
        case 0x20: case 0x21: case 0xC4:                         // READ SECTORS / MULTIPLE
            ideSectorsLeft = count;
            if (ideReadSector()) ideIrq();
            return;
        case 0x30: case 0x31: case 0xC5:                         // WRITE SECTORS / MULTIPLE
            ideSectorsLeft = count;
            ideWriting = true; ideBufPos = 0; ideBufLen = 512;
            ideStatus = 0x58;
            return;
        case 0xC6: ideMultiCount = ideReg[2]; ideStatus = 0x50; ideIrq(); return;   // SET MULTIPLE MODE
        case 0x91:                                               // INITIALIZE DEVICE PARAMETERS
            if (ideReg[2]) { hdSecs = ideReg[2]; hdHeads = (ideReg[6] & 15) + 1;
                             hdCyl = int(std::min<size_t>(65535, (hdImage.size() / 512 + size_t(hdHeads * hdSecs) - 1) / size_t(hdHeads * hdSecs))); }
            ideStatus = 0x50; ideIrq(); return;
        case 0x90: ideError = 1; ideStatus = 0x50; ideIrq(); return;   // EXECUTE DIAGNOSTIC
        case 0x40: case 0x41: ideSetLba(ideLba() + uint32_t(count) - 1); ideStatus = 0x50; ideIrq(); return;   // READ VERIFY
        default:
            if ((c & 0xF0) == 0x10 || c == 0x70 || c == 0xEF || (c >= 0xE0 && c <= 0xE7) || c == 0xF8 || c == 0x08) {
                ideStatus = 0x50; ideIrq(); return;              // recalibrate, seek, features, power: fine
            }
            ideError = 0x04; ideStatus = 0x51; ideIrq();         // aborted
            return;
    }
}

// ------------------------------------------------------------------ timing

void Amiga::startFrame() {
    vpos = 0;
    frames++;
    bool playing = false;
    for (int n = 0; n < 4; n++) if (aud[n].state != 0 && aud[n].vol > 0) playing = true;
    soundFrames = playing ? 0 : std::min(soundFrames + 1, 1000);
    if (bplcon0 & 4) lof = !lof; else lof = true;
    intreq |= 0x0020;                                          // vertical blank
    updateIpl();
    copPc = cop1lc; copState = COP_FETCH; copDelay = 2;
    ciaTod(0); ciaIrqCheck();
    // The mouse counters move by at most a hundred a frame, so programs can't miss a wrap.
    int dx = std::max(-100, std::min(100, mouseDx)), dy = std::max(-100, std::min(100, mouseDy));
    mouseX = (mouseX + dx) & 0xFF; mouseY = (mouseY + dy) & 0xFF;
    mouseDx -= dx; mouseDy -= dy;
    vdiw = false;
}

void Amiga::endOfLine() {
    fetchUpTo(LINE_CCK + 16);
    renderLine();
    hpos = 0;
    vpos++;
    ciaTod(1); ciaIrqCheck();
    if (vpos >= linesThisFrame()) startFrame();
    lineFetchSetup();
    spriteDma();
}

void Amiga::cck() {
    // Copper: even slots not taken by the display fetch.
    if ((hpos & 1) == 0 && dmaOn(7) && copState != COP_STOP) {
        bool blocked = false;
        if (fetchStart >= 0 && hpos >= fetchStart && fetchDone < fetchWords) {
            // The planes' slots come at the start of each fetch unit (the rest of a
            // wider AGA unit is free). Lores: -,4,6,2,-,3,5,1 (8 and 7 in the gaps on AGA);
            // hires: 4,2,3,1; super-hires: 2,1. The copper wants the even ones.
            int base = fetchRes == 0 ? 8 : fetchRes == 1 ? 4 : 2;
            int rel = (hpos - fetchStart) % fetchUnit;
            if (rel < base) {
                if (fetchRes == 0) blocked = (rel == 0 && fetchPlanes >= 8) || (rel == 2 && fetchPlanes >= 6) ||
                                             (rel == 4 && fetchPlanes >= 7) || (rel == 6 && fetchPlanes >= 5);
                else if (fetchRes == 1) blocked = (rel == 0 && fetchPlanes >= 4) || (rel == 2 && fetchPlanes >= 3);
                else blocked = rel == 0 && fetchPlanes >= 2;
            }
        }
        if (!blocked) copperCycle();
    }
    if (bltBusy > 0 && --bltBusy == 0) { intreq |= 0x0040; updateIpl(); }
    diskTick();
    if (++eclockFrac >= 5) {
        eclockFrac = 0;
        ciaTick(0); ciaTick(1);
        if ((cia[0].icr | cia[1].icr) & 3) ciaIrqCheck();
        kbPoll(5);
    }
    audioTick(1);
    audioAcc += SAMPLE_RATE;
    if (audioAcc >= CCK_PER_SEC) { audioAcc -= CCK_PER_SEC; audioSample(); }
    if (++hpos >= LINE_CCK) endOfLine();
}

void Amiga::step(int cycles) {
    clock += uint64_t(cycles);
    cpuFrac += cycles;
    // The A500's 68000 takes two clocks a colour clock. The A1200's 68020 runs at
    // twice the speed and gets through most instructions in fewer clocks: counted
    // in 68000 clocks, about four go by each colour clock.
    int per = aga() ? 4 : 2;
    while (cpuFrac >= per) { cpuFrac -= per; cck(); if (serial.enabled) serialCck(); }
}

// One colour clock of Paula's UART: a bit lasts SERPER + 1 colour clocks.
void Amiga::serialCck() {
    int32_t byteT = int32_t((serper & 0x7FFF) + 1) * ((serper & 0x8000) ? 11 : 10);
    if (serTxTime > 0) serTxTime--;
    if (serTxFull && serTxTime <= 0) {
        serial.send(serTxData);
        serTxFull = false;
        serTxTime = byteT;
        intreq |= 0x0001; updateIpl();                // TBE
    }
    if (serRxTime > 0) serRxTime--;
    if (serRxTime <= 0 && !(intreq & 0x0800) && serial.pending()) {
        serRx = uint16_t(0x100 | serial.take());     // the stop bit comes in as bit 8
        serRxTime = byteT;
        intreq |= 0x0800; updateIpl();                // RBF
    }
}

void Amiga::runOneFrame() {
    int start = frames, guard = 0;
    while (frames == start && guard++ < 2000000) step(cpu.step());
}

int Amiga::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    for (auto& d : drv) liveFrame(d);
    for (int k = 0; k < 8 && turbo(); k++) { audioOut = nullptr; runOneFrame(); }
    audioOut = audio; audioN = 0; audioMax = maxSamples;
    runOneFrame();
    memcpy(pixels, fb, sizeof fb);
    audioOut = nullptr;
    return audioN;
}

// ------------------------------------------------------------------ disks, options, state

bool Amiga::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "hdf" || ext == "hdz") {
        if (len < 65536) { err = "This HDF is too small"; return false; }
        setHardDisk(data, len);
        if (autoStart) powerOn();
        return true;
    }
    std::vector<uint8_t> unz;
    if (len > 18 && data[0] == 0x1F && data[1] == 0x8B) {
        // .ADZ: a gzipped ADF.
        unz.resize(ADF_SIZE + 1);
        z_stream zs{};
        zs.next_in = const_cast<Bytef*>(data); zs.avail_in = uInt(len);
        zs.next_out = unz.data(); zs.avail_out = uInt(unz.size());
        if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) { err = "Can't open this .ADZ file"; return false; }
        inflate(&zs, Z_FINISH);
        unz.resize(zs.total_out);
        inflateEnd(&zs);
        data = unz.data(); len = unz.size();
    } else if (len > 56 && memcmp(data, "DMS!", 4) == 0) {
        // .DMS: a DiskMasher archive.
        unz.assign(ADF_SIZE, 0);
        size_t got = 0;
        int r = dms_unpack(data, len, unz.data(), unz.size(), &got);
        if (r == DMS_ENCRYPTED) { err = "This DMS archive is password protected"; return false; }
        if (r != DMS_OK) { err = "This DMS archive is damaged or uses an unknown packing method"; return false; }
        data = unz.data(); len = ADF_SIZE;
    }
    if (len != ADF_SIZE) { err = len > ADF_SIZE ? "Only standard 880K ADF disks work (no DMS or extended ADFs)" : "Not an Amiga ADF disk (880K)"; return false; }
    Disk& dsk = drv[loadDrive];
    if (dsk.live) driveEject(loadDrive);              // the real drive goes back to being a pretend one
    flushTrack(dsk);
    dsk.image.assign(data, data + len);
    dsk.inserted = true; dsk.dirty = false; dsk.changed = true; dsk.writeProtected = false;
    dsk.trackCyl = -1;
    if (autoStart) powerOn();
    return true;
}

bool Amiga::driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    if (d < 0 || d >= floppyDrives()) { err = "There's no drive DF" + std::to_string(d) + ":"; return false; }
    if (ext == "hdf" || ext == "hdz") { err = "That's a hard disk image"; return false; }
    loadDrive = d;
    bool ok = load(data, len, ext, false, err);
    loadDrive = 0;
    return ok;
}

std::vector<uint8_t> Amiga::driveImage(int d) {
    if (d < 0 || d > 1 || !drv[d].inserted || drv[d].live) return {};
    flushTrack(drv[d]);
    return drv[d].image;
}

void Amiga::driveEject(int d) {
    if (d < 0 || d > 1) return;
    Disk& dsk = drv[d];
    if (dsk.live) { liveWritten(dsk); dsk.live->disconnect(); dsk.live.reset(); dsk.liveTrack.reset(); }
    flushTrack(dsk);
    dsk.image.clear(); dsk.inserted = false; dsk.changed = true; dsk.motor = false; dsk.trackCyl = -1;
}

std::vector<uint8_t> Amiga::diskImage() {
    if (drv[0].live) return {};                       // (it's on the real disk)
    flushTrack(dsk);
    return dsk.image;
}

void Amiga::diskEject() { driveEject(0); }

void Amiga::setOption(int id, int value) {
    if (id == OPT_FAST_LOAD) { fastDisk = value != 0; return; }
    if (id == OPT_SECOND_DRIVE) {                    // takes effect from the next reset, as plugging one in would
        df1Connected = value != 0;
        if (!df1Connected) { driveEject(1); drv[1].selected = false; }
        return;
    }
    if (id == OPT_MODEL && (value == MODEL_A500 || value == MODEL_A500PLUS || (value == MODEL_A1200 && !kick31.empty())) && value != model) {
        model = value;
        removeHardDisk();                            // each has its own
        powerOn();
    }
}

int Amiga::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return dsk.image.empty() ? 0 : 1;
        case OPT_DISK_MODIFIED: return dsk.dirty || dsk.trackDirty ? 1 : 0;
        case OPT_DRIVE_BUSY: return dsk.motor && dsk.inserted ? 1 : 0;
        case OPT_HD_MODIFIED: return hdDirty ? 1 : 0;
        case OPT_HD_UNREADABLE: return !hdImage.empty() && hdUnreadable() ? 1 : 0;
        default: return 0;
    }
}

std::vector<uint8_t> Amiga::saveState() {
    flushTracks();
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(2);
    w.u8(MACHINE_AMIGA);
    w.u16(uint16_t(model));
    for (auto x : cpu.d) w.u32(x);
    for (auto x : cpu.a) w.u32(x);
    w.u32(cpu.usp); w.u32(cpu.ssp); w.u32(cpu.pc); w.u16(cpu.sr); w.u8(cpu.stopped);
    w.u32(cpu.vbr); w.u32(cpu.cacr); w.u8(cpu.sfc); w.u8(cpu.dfc);
    w.bytes(chip.data(), chipMask + 1);
    w.bytes(slow.data(), slow.size());
    w.u8(overlay);
    w.u16(dmacon); w.u16(intena); w.u16(intreq); w.u16(adkcon); w.u16(potgo);
    w.u16(uint16_t(hpos)); w.u16(uint16_t(vpos)); w.u8(lof);
    w.u32(cop1lc); w.u32(cop2lc); w.u32(copPc); w.u8(uint8_t(copState)); w.u16(copIr1); w.u16(copIr2); w.u8(copDanger);
    w.u16(bltcon0); w.u16(bltcon1); w.u16(bltafwm); w.u16(bltalwm);
    for (auto p : bltpt) w.u32(p);
    for (auto m : bltmod) w.u16(uint16_t(m));
    for (auto d : bltdat) w.u16(d);
    w.u32(uint32_t(bltBusy));
    w.u16(bplcon0); w.u16(bplcon1); w.u16(bplcon2); w.u16(bplcon3); w.u16(bplcon4); w.u16(fmode); w.u16(diwhigh); w.u8(diwhighValid);
    for (auto p : bplpt) w.u32(p);
    w.u16(uint16_t(bpl1mod)); w.u16(uint16_t(bpl2mod));
    w.u16(ddfstrt); w.u16(ddfstop); w.u16(diwstrt); w.u16(diwstop); w.u8(vdiw);
    for (auto c : color) w.u32(c);
    for (auto c : dColor) w.u32(c);
    w.u16(dBplcon0); w.u16(dBplcon1); w.u16(dBplcon2); w.u16(dBplcon3); w.u16(dBplcon4); w.u16(dFmode);
    w.u16(clxcon);
    w.bytes(reinterpret_cast<const uint8_t*>(spr), sizeof spr);
    w.bytes(reinterpret_cast<const uint8_t*>(aud), sizeof aud);
    w.bytes(reinterpret_cast<const uint8_t*>(cia), sizeof cia);
    w.u8(uint8_t(dsk.cyl)); w.u8(uint8_t(dsk.side)); w.u8(dsk.motor); w.u8(dsk.selected); w.u8(dsk.dirIn); w.u8(dsk.changed);
    w.u32(dskpt); w.u16(dsklen); w.u16(dsksync); w.u32(uint32_t(dskDmaLeft)); w.u8(dskDmaWrite); w.u8(dskWaitSync);
    w.u8(lastCiaBPrb);
    w.u8(uint8_t(mouseX)); w.u8(uint8_t(mouseY));
    w.bytes(ideReg, sizeof ideReg); w.u8(ideStatus); w.u8(ideError); w.u8(ideDevCtl);
    w.u8(gayleCs); w.u8(gayleIrq); w.u8(gayleInten); w.u8(gayleCfg);
    w.u8(hdBoard); w.u32(hdBoardBase);
    return w.v;
}

bool Amiga::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 2) return false;
    if (r.u8() != MACHINE_AMIGA) return false;
    int m = r.u16();
    if (m != MODEL_A500 && m != MODEL_A500PLUS && !(m == MODEL_A1200 && !kick31.empty())) return false;
    if (m != model) { model = m; powerOn(); }
    for (auto& x : cpu.d) x = r.u32();
    for (auto& x : cpu.a) x = r.u32();
    cpu.usp = r.u32(); cpu.ssp = r.u32(); cpu.pc = r.u32(); cpu.sr = r.u16(); cpu.stopped = r.u8();
    cpu.vbr = r.u32(); cpu.cacr = r.u32(); cpu.sfc = r.u8(); cpu.dfc = r.u8();
    r.bytes(chip.data(), chipMask + 1);
    r.bytes(slow.data(), slow.size());
    overlay = r.u8();
    dmacon = r.u16(); intena = r.u16(); intreq = r.u16(); adkcon = r.u16(); potgo = r.u16();
    hpos = r.u16(); vpos = r.u16(); lof = r.u8();
    cop1lc = r.u32(); cop2lc = r.u32(); copPc = r.u32(); copState = CopState(r.u8()); copIr1 = r.u16(); copIr2 = r.u16(); copDanger = r.u8();
    bltcon0 = r.u16(); bltcon1 = r.u16(); bltafwm = r.u16(); bltalwm = r.u16();
    for (auto& p : bltpt) p = r.u32();
    for (auto& m2 : bltmod) m2 = int16_t(r.u16());
    for (auto& d : bltdat) d = r.u16();
    bltBusy = int(r.u32());
    bplcon0 = r.u16(); bplcon1 = r.u16(); bplcon2 = r.u16(); bplcon3 = r.u16(); bplcon4 = r.u16(); fmode = r.u16(); diwhigh = r.u16(); diwhighValid = r.u8();
    for (auto& p : bplpt) p = r.u32();
    bpl1mod = int16_t(r.u16()); bpl2mod = int16_t(r.u16());
    ddfstrt = r.u16(); ddfstop = r.u16(); diwstrt = r.u16(); diwstop = r.u16(); vdiw = r.u8();
    for (auto& c : color) c = r.u32();
    for (auto& c : dColor) c = r.u32();
    dBplcon0 = r.u16(); dBplcon1 = r.u16(); dBplcon2 = r.u16(); dBplcon3 = r.u16(); dBplcon4 = r.u16(); dFmode = r.u16();
    clxcon = r.u16();
    r.bytes(reinterpret_cast<uint8_t*>(spr), sizeof spr);
    r.bytes(reinterpret_cast<uint8_t*>(aud), sizeof aud);
    r.bytes(reinterpret_cast<uint8_t*>(cia), sizeof cia);
    dsk.cyl = r.u8(); dsk.side = r.u8(); dsk.motor = r.u8(); dsk.selected = r.u8(); dsk.dirIn = r.u8(); dsk.changed = r.u8();
    dskpt = r.u32(); dsklen = r.u16(); dsksync = r.u16(); dskDmaLeft = int(r.u32()); dskDmaWrite = r.u8(); dskWaitSync = r.u8();
    lastCiaBPrb = r.u8();
    mouseX = r.u8(); mouseY = r.u8();
    r.bytes(ideReg, sizeof ideReg); ideStatus = r.u8(); ideError = r.u8(); ideDevCtl = r.u8();
    gayleCs = r.u8(); gayleIrq = r.u8(); gayleInten = r.u8(); gayleCfg = r.u8();
    if (r.left() >= 5) { hdBoard = r.u8(); hdBoardBase = r.u32(); } else hdBoard = false;       // (saved before there was one)
    ideBufLen = 0; ideSectorsLeft = 0;
    for (auto& d : drv) if (d.live) { d.liveTrack.reset(); d.written.clear(); d.changed = true; }      // (it may not be the disk it was)
    dsk.trackCyl = -1;
    dsk.motor = dsk.motor && dsk.inserted;
    drv[1].trackCyl = -1; drv[1].motor = false; drv[1].selected = false;
    events.clear();
    fetchStart = -1;
    keyQueue.clear(); kbWaitAck = false; keysDown = 0;
    updateIpl();
    return r.ok;
}
