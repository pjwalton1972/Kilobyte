// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "atarist.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstring>
#include <ctime>
#include <cstdio>
#include <cstdlib>

namespace {
constexpr int MFP_CLOCK = 2457600;
constexpr double CYCLES_PER_SAMPLE = double(AtariST::CLOCK) / Machine::SAMPLE_RATE;
const int PRESCALE[8] = {0, 4, 10, 16, 50, 64, 100, 200};
// MFP channel for each GPIP bit
const int GPIP_CHANNEL[8] = {0, 1, 2, 3, 6, 7, 14, 15};
uint8_t bcd(int v) { return uint8_t(((v / 10) << 4) | (v % 10)); }
}

AtariST::AtariST(const uint8_t* roms, size_t romLen) : cpu(this) {
    for (int i = 0; i < 4; i++) {
        tosRoms[i].assign(TOS_SIZE, 0xFF);
        size_t off = size_t(i) * TOS_SIZE;
        if (romLen >= off + TOS_SIZE) memcpy(tosRoms[i].data(), roms + off, TOS_SIZE);
    }
    ym.setClock(2000000.0, SAMPLE_RATE);
    for (auto& p : fb) p = 0xFF000000;
    powerOn();
}

void AtariST::powerOn() {
    tos = tosRoms[tosIndex()].data();
    memset(ram, 0, sizeof ram);
    // A "warm" start: the memory size is already known, so TOS skips its slow
    // memory test (phystop, memcntlr and the magic numbers that make it valid).
    auto put32 = [&](uint32_t a, uint32_t v) { ram[a] = uint8_t(v >> 24); ram[a + 1] = uint8_t(v >> 16); ram[a + 2] = uint8_t(v >> 8); ram[a + 3] = uint8_t(v); };
    put32(0x420, 0x752019F3);
    ram[0x424] = memConfig;
    put32(0x42E, RAM);
    put32(0x43A, 0x237698AA);
    put32(0x51A, 0x5555AAAA);
    memset(palette, 0, sizeof palette);
    res = 0; syncMode = 0x02;
    videoBase = 0; videoCounter = 0;
    line = 0; lineCycle = 0; frameCycles = 0;
    vblPending = hblPending = false;
    mfp = Mfp{};
    mfp.inputs = 0xFE;                 // nothing pending; colour monitor (GPIP7 high); the printer not busy (GPIP0 low)
    mfpFrac = 0;
    aciaCr = 0; aciaSr = 0x02; aciaRx = 0;
    ikbdReset();
    ym.reset();
    ymPortA = 0xFF;
    dmaMode = 0; dmaAddr = 0; dmaSectors = 0; dmaError = false;
    acsiActive = false; acsiIrq = false; acsiStatus = 0;
    fdcStatus = 0; fdcTrack = 0; fdcSector = 1; fdcData = 0; fdcCmd = 0;
    fdcHead = 0; fdcDir = 1; fdcBusy = 0; motorTimer = 0; fdcIrq = false;
    cpu.reset();
}

void AtariST::reset() { powerOn(); }

void AtariST::resetDevices() {
    // The RESET instruction: the peripherals start again, memory is kept.
    mfp = Mfp{};
    mfp.inputs = 0xFE;                 // as at power on: the printer not busy (GPIP0 low)
    aciaCr = 0; aciaSr = 0x02;
    ym.reset();
    updateIpl();
}

// ------------------------------------------------------------------ memory

// The I/O addresses an ST answers with a bus error: the STE's and Mega ST's
// extra chips (DMA sound, blitter, joypads...). Elsewhere it just reads nothing.
bool AtariST::stBusErrorIo(uint32_t a) {
    return (a >= 0xFF8900 && a < 0xFF8B00) || (a >= 0xFF8C00 && a < 0xFF8E00) || (a >= 0xFF9000 && a < 0xFFFA00);
}

uint8_t AtariST::read8(uint32_t a) {
    a &= 0xFFFFFF;
    if (a < 8) return tos[a];
    if (a < RAM) {
        if (a < 0x800 && !(cpu.sr & M68000::S)) { { busError = true; lastBusError = a; } return 0xFF; }
        return ram[a];
    }
    if (a < 0x400000) return 0xFF;                       // beyond the RAM fitted
    if (a >= 0xFC0000 && a < 0xFF0000) return tos[a - 0xFC0000];
    if (a >= 0xFA0000 && a < 0xFC0000) return 0xFF;      // no cartridge
    if (a >= 0xFF8000) {
        if (!(cpu.sr & M68000::S)) { { busError = true; lastBusError = a; } return 0xFF; }
        if (a == 0xFF8001) return memConfig;
        if (a >= 0xFF8200 && a < 0xFF8300) {
            switch (a & 0xFF) {
                case 0x01: return uint8_t(videoBase >> 16);
                case 0x03: return uint8_t(videoBase >> 8);
                case 0x05: return uint8_t(videoCounter >> 16);
                case 0x07: return uint8_t(videoCounter >> 8);
                case 0x09: return uint8_t(videoCounter);
                case 0x0A: return uint8_t(syncMode | 0xFC);
                case 0x60: return uint8_t(res | 0xFC);
            }
            if ((a & 0xFF) >= 0x40 && (a & 0xFF) < 0x60) {
                uint16_t p = palette[((a & 0xFF) - 0x40) >> 1];
                return (a & 1) ? uint8_t(p) : uint8_t((p >> 8) | 0xF8);
            }
            return 0xFF;
        }
        if (a >= 0xFF8600 && a < 0xFF8610) {
            int r = a & 0x0F;
            if (r == 4 || r == 5 || r == 6 || r == 7) { uint16_t v = dmaRead(r & 6); return (a & 1) ? uint8_t(v) : uint8_t(v >> 8); }
            if (r == 9) return uint8_t(dmaAddr >> 16);
            if (r == 11) return uint8_t(dmaAddr >> 8);
            if (r == 13) return uint8_t(dmaAddr);
            return 0xFF;
        }
        if (a >= 0xFF8800 && a < 0xFF8900) {
            if ((a & 3) == 0) return ym.read();
            return 0xFF;
        }
        if (a >= 0xFFFA00 && a < 0xFFFA40) {
            if (a & 1) return mfpRead((a & 0x3F) >> 1);
            return 0xFF;
        }
        if (a >= 0xFFFC00 && a < 0xFFFC08) {
            switch (a & 7) {
                case 0: return aciaSr;
                case 2: {
                    uint8_t v = aciaRx;
                    aciaSr &= uint8_t(~0x81);
                    aciaUpdateIrq();
                    return v;
                }
                case 4: return 0x02;                     // MIDI: nothing received
                case 6: return 0x00;
            }
            return 0xFF;
        }
        if (stBusErrorIo(a)) { busError = true; lastBusError = a; }
        return 0xFF;
    }
    { busError = true; lastBusError = a; }
    return 0xFF;
}

uint16_t AtariST::read16(uint32_t a) {
    a &= 0xFFFFFF;
    if (a < RAM && a >= 8) {
        if (a < 0x800 && !(cpu.sr & M68000::S)) { { busError = true; lastBusError = a; } return 0xFFFF; }
        return uint16_t(ram[a] << 8 | ram[a + 1]);
    }
    if (a >= 0xFC0000 && a < 0xFF0000) return uint16_t(tos[a - 0xFC0000] << 8 | tos[a - 0xFC0000 + 1]);
    if (a == 0xFF8604 || a == 0xFF8606) {
        if (!(cpu.sr & M68000::S)) { { busError = true; lastBusError = a; } return 0xFFFF; }
        return dmaRead(a & 6);
    }
    if (a >= 0xFF8240 && a < 0xFF8260) {
        if (!(cpu.sr & M68000::S)) { { busError = true; lastBusError = a; } return 0xFFFF; }
        return palette[(a - 0xFF8240) >> 1];
    }
    uint8_t hi = read8(a);
    uint8_t lo = read8(a + 1);
    return uint16_t(hi << 8 | lo);
}

void AtariST::write8(uint32_t a, uint8_t v) {
    a &= 0xFFFFFF;
    if (a < RAM) {
        if (a < 0x800 && !(cpu.sr & M68000::S)) { { busError = true; lastBusError = a; } return; }
        if (a >= 8) ram[a] = v;
        return;
    }
    if (a < 0xFF8000) {
        if (a >= 0x400000) { busError = true; lastBusError = a; }
        return;
    }
    if (!(cpu.sr & M68000::S)) { { busError = true; lastBusError = a; } return; }
    if (a == 0xFF8001) { memConfig = v; return; }
    if (a >= 0xFF8200 && a < 0xFF8300) {
        switch (a & 0xFF) {
            case 0x01: videoBase = (videoBase & 0x00FF00) | (uint32_t(v) << 16); return;
            case 0x03: videoBase = (videoBase & 0xFF0000) | (uint32_t(v) << 8); return;
            case 0x0A: syncMode = v & 3; return;
            case 0x60: res = v & 3; return;
        }
        if ((a & 0xFF) >= 0x40 && (a & 0xFF) < 0x60) {
            uint16_t& p = palette[((a & 0xFF) - 0x40) >> 1];
            p = (a & 1) ? uint16_t((p & 0xFF00) | v) : uint16_t((p & 0x00FF) | (v << 8));
            p &= 0x0777;
            return;
        }
        return;
    }
    if (a >= 0xFF8600 && a < 0xFF8610) {
        int r = a & 0x0F;
        if (r == 9) { dmaAddr = (dmaAddr & 0x00FFFF) | (uint32_t(v & 0x3F) << 16); return; }
        if (r == 11) { dmaAddr = (dmaAddr & 0xFF00FF) | (uint32_t(v) << 8); return; }
        if (r == 13) { dmaAddr = (dmaAddr & 0xFFFF00) | (v & 0xFE); return; }
        if (r == 5 || r == 7) { dmaWrite(r & 6, v); return; }       // the low byte of the word registers
        return;
    }
    if (a >= 0xFF8800 && a < 0xFF8900) {
        if ((a & 3) == 0) ym.select(v);
        else if ((a & 3) == 2) {
            if (ym.selected() == 14) {
                // port A bit 5: the printer's strobe; port B (register 15) holds the byte
                if ((ymPortA & 0x20) && !(v & 0x20)) printer.put(ym.regs[15]);
                ymPortA = v;
            }
            ym.write(v);
        }
        return;
    }
    if (a >= 0xFFFA00 && a < 0xFFFA40) {
        if (a & 1) mfpWrite((a & 0x3F) >> 1, v);
        return;
    }
    if (a >= 0xFFFC00 && a < 0xFFFC08) {
        switch (a & 7) {
            case 0:
                aciaCr = v;
                if ((v & 3) == 3) { aciaSr = 0x02; }      // master reset
                aciaUpdateIrq();
                return;
            case 2: ikbdCommand(v); return;
            default: return;                              // MIDI out: ignored
        }
    }
    if (stBusErrorIo(a)) { busError = true; lastBusError = a; }
}

void AtariST::write16(uint32_t a, uint16_t v) {
    a &= 0xFFFFFF;
    if (a < RAM && a >= 8) {
        if (a < 0x800 && !(cpu.sr & M68000::S)) { { busError = true; lastBusError = a; } return; }
        ram[a] = uint8_t(v >> 8); ram[a + 1] = uint8_t(v);
        return;
    }
    if (a == 0xFF8604 || a == 0xFF8606) {
        if (!(cpu.sr & M68000::S)) { { busError = true; lastBusError = a; } return; }
        dmaWrite(a & 6, v);
        return;
    }
    if (a >= 0xFF8240 && a < 0xFF8260) {
        if (!(cpu.sr & M68000::S)) { { busError = true; lastBusError = a; } return; }
        palette[(a - 0xFF8240) >> 1] = v & 0x0777;
        return;
    }
    write8(a, uint8_t(v >> 8));
    if (busError) return;
    write8(a + 1, uint8_t(v));
}

// ------------------------------------------------------------------ interrupts

int AtariST::iack(int level) {
    if (level == 6) {
        int ch = mfpPending();
        if (ch < 0) return 24;                            // spurious
        if (ch >= 8) {
            mfp.ipra &= uint8_t(~(1 << (ch - 8)));
            if (mfp.vr & 8) mfp.isra |= uint8_t(1 << (ch - 8));
        } else {
            mfp.iprb &= uint8_t(~(1 << ch));
            if (mfp.vr & 8) mfp.isrb |= uint8_t(1 << ch);
        }
        updateIpl();
        return (mfp.vr & 0xF0) | ch;
    }
    if (level == 4) vblPending = false;
    if (level == 2) hblPending = false;
    updateIpl();
    return Bus68k::AUTOVECTOR;
}

void AtariST::updateIpl() {
    int l = 0;
    if (hblPending) l = 2;
    if (vblPending) l = 4;
    if (mfpPending() >= 0) l = 6;
    cpu.setIpl(l);
}

// ------------------------------------------------------------------ MFP 68901

int AtariST::mfpPending() const {
    uint16_t pend = uint16_t((mfp.ipra & mfp.imra) << 8 | (mfp.iprb & mfp.imrb));
    if (!pend) return -1;
    uint16_t isr = uint16_t(mfp.isra << 8 | mfp.isrb);
    for (int ch = 15; ch >= 0; ch--) {
        if (isr & (1 << ch)) return -1;                   // something higher is being served
        if (pend & (1 << ch)) return ch;
    }
    return -1;
}

void AtariST::mfpRequest(int ch) {
    if (ch >= 8) { if (mfp.iera & (1 << (ch - 8))) mfp.ipra |= uint8_t(1 << (ch - 8)); }
    else { if (mfp.ierb & (1 << ch)) mfp.iprb |= uint8_t(1 << ch); }
    updateIpl();
}

void AtariST::mfpInput(int bit, bool level) {
    uint8_t mask = uint8_t(1 << bit);
    bool old = mfp.inputs & mask;
    if (old == level) return;
    if (level) mfp.inputs |= mask; else mfp.inputs &= uint8_t(~mask);
    // The edge that interrupts: AER 1 = rising, 0 = falling.
    bool rising = mfp.aer & mask;
    if (level == rising && !(mfp.ddr & mask)) mfpRequest(GPIP_CHANNEL[bit]);
}

uint8_t AtariST::mfpRead(int reg) {
    switch (reg) {
        case 0: return uint8_t((mfp.inputs & ~mfp.ddr) | (mfp.gpip & mfp.ddr));
        case 1: return mfp.aer;
        case 2: return mfp.ddr;
        case 3: return mfp.iera;
        case 4: return mfp.ierb;
        case 5: return mfp.ipra;
        case 6: return mfp.iprb;
        case 7: return mfp.isra;
        case 8: return mfp.isrb;
        case 9: return mfp.imra;
        case 10: return mfp.imrb;
        case 11: return mfp.vr;
        case 12: return mfp.tcr[0];
        case 13: return mfp.tcr[1];
        case 14: return uint8_t((mfp.tcr[2] << 4) | mfp.tcr[3]);
        case 15: case 16: case 17: case 18: return mfp.tcount[reg - 15];
        case 20: return mfp.ucr;
        case 21: return mfp.rsr;
        case 22: return uint8_t(mfp.tsr | (txFull ? 0 : 0x80));   // transmitter buffer empty
        case 23: mfp.rsr &= uint8_t(~0x80); return udrRx;
        default: return 0;
    }
}

void AtariST::mfpWrite(int reg, uint8_t v) {
    switch (reg) {
        case 0: mfp.gpip = v; break;
        case 1: mfp.aer = v; break;
        case 2: mfp.ddr = v; break;
        case 3: mfp.iera = v; mfp.ipra &= v; break;
        case 4: mfp.ierb = v; mfp.iprb &= v; break;
        case 5: mfp.ipra &= v; break;
        case 6: mfp.iprb &= v; break;
        case 7: mfp.isra &= v; break;
        case 8: mfp.isrb &= v; break;
        case 9: mfp.imra = v; break;
        case 10: mfp.imrb = v; break;
        case 11: mfp.vr = v; break;
        case 12: mfp.tcr[0] = v & 0x0F; if (v & 0x10) mfp.tcount[0] = mfp.tdr[0]; break;
        case 13: mfp.tcr[1] = v & 0x0F; if (v & 0x10) mfp.tcount[1] = mfp.tdr[1]; break;
        case 14: mfp.tcr[2] = (v >> 4) & 7; mfp.tcr[3] = v & 7; break;
        case 15: case 16: case 17: case 18: {
            int t = reg - 15;
            mfp.tdr[t] = v;
            if (mfp.tcr[t] == 0) mfp.tcount[t] = v;        // a stopped timer loads at once
            break;
        }
        case 20: mfp.ucr = v; break;
        case 21: mfp.rsr = v; break;
        case 22: mfp.tsr = v; break;
        case 23: if (serial.enabled) { udrTx = v; txFull = true; } break;
        default: break;
    }
    updateIpl();
}

void AtariST::mfpTimerTick(int t) {
    static const int CHANNEL[4] = {13, 8, 5, 4};
    if (--mfp.tcount[t] == 0) {
        mfp.tcount[t] = mfp.tdr[t];
        mfpRequest(CHANNEL[t]);
    }
}

void AtariST::mfpRun(int cycles) {
    mfpFrac += uint64_t(cycles) * MFP_CLOCK;
    uint32_t n = uint32_t(mfpFrac / CLOCK);
    mfpFrac %= CLOCK;
    if (!n) return;
    if (serial.enabled) usartRun(n);
    for (int t = 0; t < 4; t++) {
        int mode = mfp.tcr[t];
        if (mode == 0 || mode >= 8) continue;              // stopped, or event count / pulse width
        int pre = PRESCALE[mode & 7];
        mfp.prescaleCnt[t] += n;
        while (mfp.prescaleCnt[t] >= uint32_t(pre)) {
            mfp.prescaleCnt[t] -= pre;
            mfpTimerTick(t);
        }
    }
}

// ------------------------------------------------------------------ MFP USART (WiFi modem)

// The USART is clocked by timer D's output, divided by 16 (TOS: 9600 baud is
// prescaler 4, data 2). Bytes move at that rate; DCD (GPIP 1) and CTS (GPIP 2)
// come from the modem, low = active.
void AtariST::usartRun(uint32_t n) {
    int pre = PRESCALE[mfp.tcr[3] & 7];
    int data = mfp.tdr[3] ? mfp.tdr[3] : 256;
    int div = (mfp.ucr & 0x80) ? 16 : 1;
    int64_t byteT = int64_t(pre ? pre : 4) * data * 2 * div * 10;
    mfpInput(1, !serial.carrier);
    mfpInput(2, false);
    if (usartTx > 0) usartTx -= n;
    if (txFull && usartTx <= 0 && (mfp.tsr & 1)) {
        serial.send(udrTx);
        txFull = false;
        usartTx = byteT;
        mfpRequest(10);                              // transmit buffer empty
    }
    if (usartRx > 0) usartRx -= n;
    if (usartRx <= 0 && (mfp.rsr & 1) && !(mfp.rsr & 0x80) && serial.pending()) {
        udrRx = serial.take();
        mfp.rsr |= 0x80;                             // buffer full
        usartRx = byteT;
        mfpRequest(12);                              // receive buffer full
    }
}

// ------------------------------------------------------------------ ACIA and the IKBD

void AtariST::aciaUpdateIrq() {
    bool irq = (aciaSr & 0x01) && (aciaCr & 0x80);
    if (irq) aciaSr |= 0x80; else aciaSr &= uint8_t(~0x80);
    mfpInput(4, !irq);
}

void AtariST::ikbdReset() {
    ikbdOut.clear();
    ikbdCmd.clear();
    ikbdMouseMode = 0;
    ikbdJoyEvents = true; ikbdJoyEnabled = true;
    ikbdYBottom = false; ikbdPaused = false;
    mouseThreshX = mouseThreshY = 1;
    mouseDx = mouseDy = 0;
    lastMouseButtons = 0;
    lastJoy0 = lastJoy1 = 0;
}

uint8_t AtariST::joyByte(uint8_t bits) const {
    uint8_t v = 0;
    if (bits & JOY_UP) v |= 1;
    if (bits & JOY_DOWN) v |= 2;
    if (bits & JOY_LEFT) v |= 4;
    if (bits & JOY_RIGHT) v |= 8;
    if (bits & JOY_FIRE) v |= 0x80;
    return v;
}

void AtariST::ikbdCommand(uint8_t b) {
    ikbdCmd.push_back(b);
    uint8_t c = ikbdCmd[0];
    auto need = [&](size_t n) { return ikbdCmd.size() >= n + 1; };
    switch (c) {
        case 0x80: if (!need(1)) return; if (ikbdCmd[1] == 0x01) { ikbdReset(); ikbdSend(0xF1); } break;
        case 0x07: if (!need(1)) return; break;                       // mouse button action
        case 0x08: ikbdMouseMode = 0; break;
        case 0x09:
            if (!need(4)) return;
            ikbdMouseMode = 1;
            absMaxX = (ikbdCmd[1] << 8) | ikbdCmd[2];
            absMaxY = (ikbdCmd[3] << 8) | ikbdCmd[4];
            break;
        case 0x0A: if (!need(2)) return; ikbdMouseMode = 2; break;
        case 0x0B: if (!need(2)) return; mouseThreshX = std::max<int>(1, ikbdCmd[1]); mouseThreshY = std::max<int>(1, ikbdCmd[2]); break;
        case 0x0C: if (!need(2)) return; absScaleX = std::max<int>(1, ikbdCmd[1]); absScaleY = std::max<int>(1, ikbdCmd[2]); break;
        case 0x0D: {
            int btn = 0;
            ikbdSend(0xF7);
            ikbdSend(uint8_t(btn));
            ikbdSend(uint8_t(absX >> 8)); ikbdSend(uint8_t(absX));
            ikbdSend(uint8_t(absY >> 8)); ikbdSend(uint8_t(absY));
            break;
        }
        case 0x0E:
            if (!need(5)) return;
            absX = (ikbdCmd[2] << 8) | ikbdCmd[3];
            absY = (ikbdCmd[4] << 8) | ikbdCmd[5];
            break;
        case 0x0F: ikbdYBottom = true; break;
        case 0x10: ikbdYBottom = false; break;
        case 0x11: ikbdPaused = false; break;
        case 0x12: ikbdMouseMode = 3; break;
        case 0x13: ikbdPaused = true; break;
        case 0x14: ikbdJoyEvents = true; ikbdJoyEnabled = true; break;
        case 0x15: ikbdJoyEvents = false; ikbdJoyEnabled = true; break;
        case 0x16:
            ikbdSend(0xFD);
            ikbdSend(joyByte(0));
            ikbdSend(joyByte(joy1));
            break;
        case 0x17: if (!need(1)) return; break;
        case 0x18: break;
        case 0x19: if (!need(6)) return; break;
        case 0x1A: ikbdJoyEnabled = false; break;
        case 0x1B: if (!need(6)) return; break;
        case 0x1C: {
            time_t now = time(nullptr);
            struct tm t;
            localtime_r(&now, &t);
            ikbdSend(0xFC);
            ikbdSend(bcd(t.tm_year % 100)); ikbdSend(bcd(t.tm_mon + 1)); ikbdSend(bcd(t.tm_mday));
            ikbdSend(bcd(t.tm_hour)); ikbdSend(bcd(t.tm_min)); ikbdSend(bcd(std::min(t.tm_sec, 59)));
            break;
        }
        case 0x20: {
            if (!need(3)) return;
            size_t n = ikbdCmd[3];
            if (ikbdCmd.size() < 4 + n) return;
            break;
        }
        case 0x21: if (!need(2)) return; ikbdSend(0xF6); ikbdSend(0x20); for (int i = 0; i < 6; i++) ikbdSend(0); break;
        case 0x22: if (!need(2)) return; break;
        default:
            if (c >= 0x87 && c <= 0x9A) {
                ikbdSend(0xF6);
                ikbdSend(c);
                for (int i = 0; i < 6; i++) ikbdSend(0);
            }
            break;
    }
    ikbdCmd.clear();
}

void AtariST::setKey(int key, bool down) {
    if (key <= 0 || key > 0x7F) return;
    if (ikbdPaused) return;
    ikbdSend(uint8_t(down ? key : (key | 0x80)));
}

void AtariST::setMouse(int dx, int dy, int buttons) {
    mouseDx += dx;
    mouseDy += dy;
    mouseButtons = buttons & 3;
}

void AtariST::ikbdPoll(int cycles) {
    // Report mouse and joystick changes, in the mode the program asked for.
    if (!ikbdPaused && ikbdOut.size() < 6) {
        int buttons = mouseButtons | ((joy1 & JOY_FIRE) && !ikbdJoyEnabled ? 1 : 0);
        if (ikbdMouseMode == 0) {
            bool move = std::abs(mouseDx) >= mouseThreshX || std::abs(mouseDy) >= mouseThreshY;
            if (move || buttons != lastMouseButtons) {
                int dx = std::max(-128, std::min(127, mouseDx));
                int dy = std::max(-128, std::min(127, mouseDy));
                mouseDx -= dx; mouseDy -= dy;
                if (ikbdYBottom) dy = -dy;
                // Header: 0xF8 + right button (bit 0) + left button (bit 1).
                ikbdSend(uint8_t(0xF8 | ((buttons & 1) ? 2 : 0) | ((buttons & 2) ? 1 : 0)));
                ikbdSend(uint8_t(dx));
                ikbdSend(uint8_t(dy));
                lastMouseButtons = buttons;
            }
        } else if (ikbdMouseMode == 1) {
            absX = std::max(0, std::min(absMaxX, absX + mouseDx / absScaleX));
            absY = std::max(0, std::min(absMaxY, absY + (ikbdYBottom ? -mouseDy : mouseDy) / absScaleY));
            mouseDx = mouseDy = 0;
        } else if (ikbdMouseMode == 2) {
            // Keycode mode: cursor keys for movement
            if (mouseDx > 8) { ikbdSend(0x4D); ikbdSend(0xCD); mouseDx = 0; }
            if (mouseDx < -8) { ikbdSend(0x4B); ikbdSend(0xCB); mouseDx = 0; }
            if (mouseDy > 8) { ikbdSend(0x50); ikbdSend(0xD0); mouseDy = 0; }
            if (mouseDy < -8) { ikbdSend(0x48); ikbdSend(0xC8); mouseDy = 0; }
        } else {
            mouseDx = mouseDy = 0;
        }
        if (ikbdJoyEnabled && ikbdJoyEvents && joy1 != lastJoy1) {
            ikbdSend(0xFF);
            ikbdSend(joyByte(joy1));
            lastJoy1 = joy1;
        }
    }
    // Send one byte at a time, at the IKBD's 7812.5 baud.
    if (ikbdDelay > 0) { ikbdDelay -= cycles; return; }
    if (ikbdOut.empty() || (aciaSr & 0x01)) return;
    aciaRx = ikbdOut.front();
    ikbdOut.pop_front();
    aciaSr |= 0x01;
    aciaUpdateIrq();
    ikbdDelay = 10240;
}

// ------------------------------------------------------------------ DMA and the WD1772

bool AtariST::parseDisk(const uint8_t* d, size_t len, Disk& out, std::string& err) {
    out = Disk();
    if (len >= 10 && d[0] == 0x0E && d[1] == 0x0F) {
        // MSA: a header, then each track run-length packed
        int spt = d[2] << 8 | d[3], sides = (d[4] << 8 | d[5]) + 1;
        int first = d[6] << 8 | d[7], last = d[8] << 8 | d[9];
        if (spt < 1 || spt > 22 || sides < 1 || sides > 2 || last < first || last > 85) { err = "That MSA file looks damaged"; return false; }
        out.spt = spt; out.sides = sides; out.tracks = last + 1; out.msa = true;
        out.data.assign(size_t(out.tracks) * sides * spt * 512, 0);
        size_t p = 10;
        size_t tlen = size_t(spt) * 512;
        for (int t = first; t <= last; t++) for (int s = 0; s < sides; s++) {
            if (p + 2 > len) { err = "That MSA file is cut short"; return false; }
            size_t n = size_t(d[p] << 8 | d[p + 1]);
            p += 2;
            uint8_t* dst = &out.data[(size_t(t) * sides + s) * tlen];
            if (n == tlen) { if (p + n > len) { err = "That MSA file is cut short"; return false; } memcpy(dst, d + p, n); p += n; continue; }
            size_t end = p + n, o = 0;
            while (p < end && o < tlen && p < len) {
                uint8_t b = d[p++];
                if (b == 0xE5 && p + 3 <= len) {
                    uint8_t v = d[p]; size_t cnt = size_t(d[p + 1] << 8 | d[p + 2]); p += 3;
                    while (cnt-- && o < tlen) dst[o++] = v;
                } else dst[o++] = b;
            }
            p = end;
        }
        return true;
    }
    // .ST: raw sectors; the geometry from the boot sector, else the size.
    if (len < 512 * 9 * 40) { err = "That doesn't look like an Atari ST disk image"; return false; }
    out.data.assign(d, d + len);
    int spt = d[24] | (d[25] << 8), sides = d[26] | (d[27] << 8);
    int total = d[19] | (d[20] << 8);
    if (spt >= 8 && spt <= 22 && sides >= 1 && sides <= 2 && total > 0) {
        out.spt = spt; out.sides = sides;
        out.tracks = int((len / 512) / (size_t(spt) * sides));
    } else {
        size_t secs = len / 512;
        out.sides = 2; out.spt = 9;
        for (int s : {9, 10, 11}) for (int sd : {2, 1}) for (int t : {80, 81, 82, 83}) if (secs == size_t(s) * sd * t) { out.spt = s; out.sides = sd; }
        out.tracks = int(secs / (size_t(out.spt) * out.sides));
    }
    return true;
}

long AtariST::sectorOffset(int track, int side, int sector) const {
    if (disk.data.empty() || track < 0 || track >= disk.tracks || side >= disk.sides || sector < 1 || sector > disk.spt) return -1;
    return ((long(track) * disk.sides + side) * disk.spt + sector - 1) * 512L;
}

uint16_t AtariST::dmaRead(int reg) {
    if (reg == 6) return uint16_t((dmaError ? 0 : 1) | (dmaSectors ? 2 : 0));
    if (dmaMode & 0x10) return dmaSectors;
    if (dmaMode & 0x08) {                                  // ACSI: the status byte
        if (acsiIrq) { acsiIrq = false; if (!fdcIrq) mfpInput(5, true); }
        return acsiStatus;
    }
    switch ((dmaMode >> 1) & 3) {
        case 0:
            fdcIrq = false;
            mfpInput(5, true);
            return uint16_t(fdcStatus | (motorTimer > 0 ? 0x80 : 0));
        case 1: return fdcTrack;
        case 2: return fdcSector;
        default: return fdcData;
    }
}

void AtariST::dmaWrite(int reg, uint16_t v) {
    if (reg == 6) {
        if ((v ^ dmaMode) & 0x100) { dmaError = false; dmaSectors = 0; }    // toggling the direction resets the DMA
        dmaMode = v;
        return;
    }
    if (dmaMode & 0x10) { dmaSectors = uint8_t(v); return; }
    if (dmaMode & 0x08) { acsiByte(uint8_t(v), !(dmaMode & 0x02)); return; }
    switch ((dmaMode >> 1) & 3) {
        case 0: fdcCommand(uint8_t(v)); break;
        case 1: if (!(fdcStatus & 1)) fdcTrack = uint8_t(v); break;
        case 2: if (!(fdcStatus & 1)) fdcSector = uint8_t(v); break;
        default: fdcData = uint8_t(v); break;
    }
}

// ACSI: the first byte (A1 low) carries the device number and the opcode;
// the controller answers each byte with an interrupt. ICD's extended
// commands (opcode 0x1F) are followed by a full SCSI command block.
void AtariST::acsiByte(uint8_t b, bool first) {
    if (first) {
        acsiActive = false;
        if ((b >> 5) != 0 || !hd.present()) return;       // nobody there: the host times out
        acsiActive = true;
        hd.startCommand();
        if ((b & 0x1F) == 0x1F) { hd.cdbWant = 99; hd.cdbLen = -1; }   // ICD: the SCSI command follows
        else if (hd.commandByte(uint8_t(b & 0x1F))) { acsiTransfer(); return; }
    } else {
        if (!acsiActive) return;
        if (hd.cdbLen < 0) { hd.cdbLen = 0; }                // ICD: this is the real opcode
        if (hd.commandByte(b)) { acsiTransfer(); return; }
    }
    acsiIrq = true;
    mfpInput(5, false);
}

// The command block is complete: move its data by DMA, then post the status.
void AtariST::acsiTransfer() {
    acsiActive = false;
    size_t room = size_t(dmaSectors) * 512;
    if (hd.dataOut) {
        size_t n = std::min(hd.buf.size(), room);
        for (size_t i = 0; i < n; i++) { uint32_t a = (dmaAddr + uint32_t(i)) & 0xFFFFFF; hd.buf[i] = a < RAM ? ram[a] : 0; }
        hd.pos = hd.buf.size();
        hd.finishOut();
        dmaAddr = (dmaAddr + uint32_t(n)) & 0xFFFFFF;
        dmaSectors = uint8_t(dmaSectors - (n + 511) / 512);
    } else if (!hd.buf.empty()) {
        size_t n = std::min(hd.buf.size(), room);
        for (size_t i = 0; i < n; i++) { uint32_t a = (dmaAddr + uint32_t(i)) & 0xFFFFFF; if (a < RAM && a >= 8) ram[a] = hd.buf[i]; }
        dmaAddr = (dmaAddr + uint32_t((n + 15) & ~size_t(15))) & 0xFFFFFF;
        dmaSectors = uint8_t(dmaSectors - std::min<size_t>(dmaSectors, (n + 511) / 512));
    }
    acsiStatus = hd.status;
    acsiIrq = true;
    mfpInput(5, false);
}

void AtariST::fdcCommand(uint8_t c) {
    if ((c & 0xF0) == 0xD0) {                              // force interrupt
        fdcBusy = 0;
        fdcStatus &= uint8_t(~1);
        if (c & 0x0F) { fdcIrq = true; mfpInput(5, false); }
        return;
    }
    if (fdcStatus & 1) return;                             // busy
    fdcIrq = false;
    mfpInput(5, true);
    fdcCmd = c;
    fdcStatus = 0x01;
    motorTimer = CLOCK * 2;
    fdcBusy = (c & 0x80) ? 3000 : 1500;
    if (!(c & 0x80)) {
        // Type I: moves now (the status is checked once it's done).
        int steps = 0;
        if ((c & 0xF0) == 0x00) { steps = fdcHead; fdcHead = 0; fdcTrack = 0; }
        else if ((c & 0xF0) == 0x10) {
            int delta = int(fdcData) - int(fdcTrack);
            fdcHead = std::max(0, std::min(85, fdcHead + delta));
            fdcTrack = fdcData;
            steps = std::abs(delta);
        } else {
            if ((c & 0xE0) == 0x40) fdcDir = 1;
            else if ((c & 0xE0) == 0x60) fdcDir = -1;
            fdcHead = std::max(0, std::min(85, fdcHead + fdcDir));
            if (c & 0x10) fdcTrack = uint8_t(fdcTrack + fdcDir);
            steps = 1;
        }
        fdcBusy += steps * 400;
    }
}

void AtariST::fdcFinish() {
    uint8_t c = fdcCmd;
    bool driveA = !(ymPortA & 0x02);
    int side = (ymPortA & 0x01) ? 0 : 1;
    fdcStatus = 0;
    if (!(c & 0x80)) {
        // Type I
        if (fdcHead == 0) fdcStatus |= 0x04;
        fdcStatus |= 0x20;                                 // spun up
        if ((c & 0x04) && (!driveA || disk.data.empty() || fdcHead >= disk.tracks)) fdcStatus |= 0x10;   // verify failed
        if (frames & 1) fdcStatus |= 0x02;                 // index pulse
    } else if ((c & 0xE0) == 0x80 || (c & 0xE0) == 0xA0) {
        // Read / write sector(s)
        bool write = (c & 0xE0) == 0xA0;
        for (;;) {
            long off = driveA && fdcTrack == fdcHead ? sectorOffset(fdcHead, side, fdcSector) : -1;
            if (off < 0) { fdcStatus |= 0x10; break; }
            if (dmaSectors == 0) break;
            if (write) {
                for (int i = 0; i < 512; i++) disk.data[off + i] = dmaAddr + i < RAM ? ram[dmaAddr + i] : 0;
                disk.dirty = true;
            } else {
                for (int i = 0; i < 512; i++) if (dmaAddr + i < RAM && dmaAddr + i >= 8) ram[dmaAddr + i] = disk.data[off + i];
            }
            dmaAddr = (dmaAddr + 512) & 0xFFFFFF;
            dmaSectors--;
            if (!(c & 0x10)) break;
            fdcSector++;
        }
    } else if ((c & 0xF0) == 0xC0) {
        // Read address: the next sector's ID
        if (!driveA || disk.data.empty()) fdcStatus |= 0x10;
        else {
            uint8_t id[6] = {uint8_t(fdcHead), uint8_t(side), 1, 2, 0, 0};
            for (int i = 0; i < 6 && dmaAddr + i < RAM; i++) ram[dmaAddr + i] = id[i];
            fdcSector = uint8_t(fdcHead);
        }
    } else if ((c & 0xF0) == 0xF0) {
        // Write track (formatting): pick the sectors out of the raw track in memory.
        if (driveA && !disk.data.empty() && dmaSectors) {
            uint32_t p = dmaAddr, end = std::min<uint32_t>(dmaAddr + 7000, RAM);
            int idSector = -1;
            while (p + 4 < end) {
                if (ram[p] == 0xF5 && ram[p + 1] == 0xF5 && ram[p + 2] == 0xF5) {
                    uint8_t mark = ram[p + 3];
                    if (mark == 0xFE && p + 8 < end) { idSector = ram[p + 6]; p += 8; continue; }
                    if (mark == 0xFB && idSector > 0) {
                        long off = sectorOffset(fdcHead, side, idSector);
                        if (off >= 0 && p + 4 + 512 <= end) { memcpy(&disk.data[off], &ram[p + 4], 512); disk.dirty = true; }
                        p += 4 + 512;
                        idSector = -1;
                        continue;
                    }
                }
                p++;
            }
        }
    }
    fdcIrq = true;
    mfpInput(5, false);
}

void AtariST::fdcPoll(int cycles) {
    if (motorTimer > 0) motorTimer -= cycles;
    if (fdcBusy > 0) {
        fdcBusy -= cycles;
        if (fdcBusy <= 0) fdcFinish();
    }
}

std::vector<uint8_t> AtariST::diskImage() {
    if (disk.msa) return {};                               // written back as .ST only
    return disk.data;
}

// ------------------------------------------------------------------ video

uint32_t AtariST::rgb(uint16_t c) {
    auto x = [](int v) { return uint32_t((v << 5) | (v << 2) | (v >> 1)); };
    return 0xFF000000 | (x((c >> 8) & 7) << 16) | (x((c >> 4) & 7) << 8) | x(c & 7);
}

void AtariST::renderLine(int y) {
    // y: 0-199 displayed line; each is drawn twice (two framebuffer rows).
    int fy = BORDER_Y + y * 2;
    uint32_t* out = fb + fy * W;
    uint32_t border = rgb(palette[0]);
    for (int x = 0; x < BORDER_X; x++) { out[x] = border; out[W - 1 - x] = border; }
    uint32_t* px = out + BORDER_X;
    uint32_t a = videoCounter;
    if (res == 0) {
        uint32_t pal[16];
        for (int i = 0; i < 16; i++) pal[i] = rgb(palette[i]);
        for (int g = 0; g < 20; g++) {
            uint32_t o = (a + g * 8) % RAM;
            uint16_t p0 = uint16_t(ram[o] << 8 | ram[o + 1]), p1 = uint16_t(ram[o + 2] << 8 | ram[o + 3]);
            uint16_t p2 = uint16_t(ram[o + 4] << 8 | ram[o + 5]), p3 = uint16_t(ram[o + 6] << 8 | ram[o + 7]);
            for (int b = 15; b >= 0; b--) {
                int c = ((p0 >> b) & 1) | (((p1 >> b) & 1) << 1) | (((p2 >> b) & 1) << 2) | (((p3 >> b) & 1) << 3);
                *px++ = pal[c]; *px++ = pal[c];
            }
        }
    } else if (res == 1) {
        uint32_t pal[4];
        for (int i = 0; i < 4; i++) pal[i] = rgb(palette[i]);
        for (int g = 0; g < 40; g++) {
            uint32_t o = (a + g * 4) % RAM;
            uint16_t p0 = uint16_t(ram[o] << 8 | ram[o + 1]), p1 = uint16_t(ram[o + 2] << 8 | ram[o + 3]);
            for (int b = 15; b >= 0; b--) *px++ = pal[((p0 >> b) & 1) | (((p1 >> b) & 1) << 1)];
        }
    } else {
        for (int x = 0; x < 640; x++) px[x] = border;
    }
    memcpy(fb + (fy + 1) * W, out, W * sizeof(uint32_t));
}

void AtariST::endOfLine() {
    int first = firstLine();
    int y = line - first;
    if (y >= 0 && y < 200) {
        renderLine(y);
        videoCounter = (videoCounter + 160) & 0x3FFFFE;
        // Timer B in event count mode counts the end of each displayed line.
        if (mfp.tcr[1] == 8) mfpTimerTick(1);
    } else {
        int row = y + BORDER_Y / 2;
        if (row >= 0 && row < H / 2) {
            uint32_t border = rgb(palette[0]);
            uint32_t* o = fb + row * 2 * W;
            for (int x = 0; x < W * 2; x++) o[x] = border;
        }
    }
    hblPending = true;
    line++;
    if (line >= linesPerFrame()) {
        line = 0;
        frames++;
        vblPending = true;
        videoCounter = videoBase;
    }
    updateIpl();
}

// ------------------------------------------------------------------ sound and the frame

void AtariST::soundRun(int cycles) {
    sampleAcc += cycles;
    while (sampleAcc >= CYCLES_PER_SAMPLE) {
        sampleAcc -= CYCLES_PER_SAMPLE;
        double x = ym.sample();
        dcOut = x - dcIn + 0.995 * dcOut;
        dcIn = x;
        if (audioOut && audioN < audioMax) {
            double s = dcOut * 26000;
            audioOut[audioN++] = int16_t(std::max(-32000.0, std::min(32000.0, s)));
        }
    }
}

void AtariST::step(int c) {
    mfpRun(c);
    soundRun(c);
    ikbdPoll(c);
    fdcPoll(c);
    lineCycle += c;
    while (lineCycle >= cyclesPerLine()) {
        lineCycle -= cyclesPerLine();
        endOfLine();
    }
}

int AtariST::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    static const bool dbg = getenv("STDBG") != nullptr;
    audioOut = audio; audioN = 0; audioMax = maxSamples;
    int startFrame = frames;
    int guard = 0;
    while (frames == startFrame && guard++ < 2000000) {
        uint32_t pc0 = cpu.pc;
        step(cpu.step());
        if (dbg && lastBusError) { fprintf(stderr, "bus error at %06X (pc %06X)\n", lastBusError, pc0); lastBusError = 0; }
    }
    memcpy(pixels, fb, sizeof fb);
    audioOut = nullptr;
    return audioN;
}

// ------------------------------------------------------------------ loading, options, state

bool AtariST::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "hd") {
        if (!hd.load(data, len)) { err = "That hard disk image is too small"; return false; }
        powerOn();
        return true;
    }
    if (ext != "st" && ext != "msa") { err = "Kilobyte can't open ." + ext + " files on the Atari ST"; return false; }
    Disk d;
    if (!parseDisk(data, len, d, err)) return false;
    disk = std::move(d);
    if (autoStart) powerOn();
    return true;
}

void AtariST::setOption(int id, int value) {
    if (id == OPT_MODEL && (value == MODEL_TOS100 || value == MODEL_TOS102 || value == MODEL_TOS104 || value == MODEL_EMUTOS)) {
        if (value != model) { model = value; powerOn(); }
    }
}

int AtariST::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return disk.data.empty() ? 0 : 1;
        case OPT_DISK_MODIFIED: return disk.dirty && !disk.msa ? 1 : 0;
        case OPT_HD_MODIFIED: return hd.dirty ? 1 : 0;
        case OPT_DRIVE_BUSY: return motorTimer > 0 ? 1 : 0;
        default: return 0;
    }
}

std::vector<uint8_t> AtariST::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_ATARIST);
    w.u16(uint16_t(model));
    for (auto x : cpu.d) w.u32(x);
    for (auto x : cpu.a) w.u32(x);
    w.u32(cpu.usp); w.u32(cpu.ssp); w.u32(cpu.pc); w.u16(cpu.sr);
    w.u8(cpu.stopped); w.u8(uint8_t(cpu.ipl));
    w.bytes(ram, sizeof ram);
    w.u8(memConfig);
    for (auto p : palette) w.u16(p);
    w.u8(res); w.u8(syncMode); w.u32(videoBase); w.u32(videoCounter);
    w.u16(uint16_t(line)); w.u16(uint16_t(lineCycle)); w.u8(vblPending); w.u8(hblPending);
    w.bytes(reinterpret_cast<const uint8_t*>(&mfp), sizeof mfp);
    w.u8(aciaCr); w.u8(aciaSr); w.u8(aciaRx);
    w.u8(uint8_t(ikbdMouseMode)); w.u8(ikbdJoyEvents); w.u8(ikbdJoyEnabled); w.u8(ikbdYBottom);
    w.u8(ym.selected()); w.bytes(ym.regs, 16); w.u8(ymPortA);
    w.u16(dmaMode); w.u32(dmaAddr); w.u8(dmaSectors);
    w.u8(fdcStatus); w.u8(fdcTrack); w.u8(fdcSector); w.u8(fdcData); w.u8(uint8_t(fdcHead));
    return w.v;
}

bool AtariST::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_ATARIST) return false;
    int m = r.u16();
    if (m != model) { model = m; tos = tosRoms[tosIndex()].data(); }
    for (auto& x : cpu.d) x = r.u32();
    for (auto& x : cpu.a) x = r.u32();
    cpu.usp = r.u32(); cpu.ssp = r.u32(); cpu.pc = r.u32(); cpu.sr = r.u16();
    cpu.stopped = r.u8(); cpu.ipl = r.u8();
    r.bytes(ram, sizeof ram);
    memConfig = r.u8();
    for (auto& p : palette) p = r.u16();
    res = r.u8(); syncMode = r.u8(); videoBase = r.u32(); videoCounter = r.u32();
    line = r.u16(); lineCycle = r.u16(); vblPending = r.u8(); hblPending = r.u8();
    r.bytes(reinterpret_cast<uint8_t*>(&mfp), sizeof mfp);
    aciaCr = r.u8(); aciaSr = r.u8(); aciaRx = r.u8();
    ikbdMouseMode = r.u8(); ikbdJoyEvents = r.u8(); ikbdJoyEnabled = r.u8(); ikbdYBottom = r.u8();
    uint8_t sel = r.u8(); uint8_t regs[16]; r.bytes(regs, 16);
    for (int i = 0; i < 16; i++) ym.writeReg(i, regs[i]);
    ym.select(sel);
    ymPortA = r.u8();
    dmaMode = r.u16(); dmaAddr = r.u32(); dmaSectors = r.u8();
    fdcStatus = r.u8(); fdcTrack = r.u8(); fdcSector = r.u8(); fdcData = r.u8(); fdcHead = r.u8();
    ikbdOut.clear(); ikbdCmd.clear();
    fdcBusy = 0;
    return r.ok;
}
