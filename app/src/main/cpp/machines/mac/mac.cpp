// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "mac.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace {

// 6-and-2 GCR: 64 disk bytes for 6-bit values (the same table as the Apple II's).
const uint8_t GCR[64] = {
    0x96, 0x97, 0x9A, 0x9B, 0x9D, 0x9E, 0x9F, 0xA6, 0xA7, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF, 0xB2, 0xB3,
    0xB4, 0xB5, 0xB6, 0xB7, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF, 0xCB, 0xCD, 0xCE, 0xCF, 0xD3,
    0xD6, 0xD7, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF, 0xE5, 0xE6, 0xE7, 0xE9, 0xEA, 0xEB, 0xEC,
    0xED, 0xEE, 0xEF, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF,
};
int ungcr(uint8_t b) {
    static int8_t t[256];
    static bool init = false;
    if (!init) { memset(t, -1, sizeof t); for (int i = 0; i < 64; i++) t[GCR[i]] = int8_t(i); init = true; }
    return t[b];
}

// A disk byte takes 16 µs at 500 kbit/s.
constexpr int NIB_CYC = 125;
constexpr int SECTOR_BYTES = 524;            // 12 tag bytes + 512 data

// Encode a 524-byte sector into 699 six-bit values plus four checksum values,
// with the Sony driver's three running checksums.
void nibblize(const uint8_t* in, uint8_t* nib, uint8_t* csum) {
    uint8_t b1[175], b2[175], b3[175];
    uint32_t c1 = 0, c2 = 0, c3 = 0;
    int i = 0, j = 0;
    for (;;) {
        c1 = (c1 & 0xFF) << 1;
        if (c1 & 0x100) c1++;
        uint8_t v = in[i++];
        c3 += v;
        if (c1 & 0x100) { c3++; c1 &= 0xFF; }
        b1[j] = uint8_t(v ^ c1);
        v = in[i++];
        c2 += v;
        if (c3 > 0xFF) { c2++; c3 &= 0xFF; }
        b2[j] = uint8_t(v ^ c3);
        if (i == SECTOR_BYTES) break;
        v = in[i++];
        c1 += v;
        if (c2 > 0xFF) { c1++; c2 &= 0xFF; }
        b3[j] = uint8_t(v ^ c2);
        j++;
    }
    b3[174] = 0;
    int k = 0;
    for (int n = 0; n < 175; n++) {
        nib[k++] = uint8_t(((b1[n] & 0xC0) >> 2) | ((b2[n] & 0xC0) >> 4) | ((b3[n] & 0xC0) >> 6));
        nib[k++] = b1[n] & 0x3F;
        nib[k++] = b2[n] & 0x3F;
        if (n != 174) nib[k++] = b3[n] & 0x3F;
    }
    csum[0] = uint8_t(((c1 & 0xC0) >> 6) | ((c2 & 0xC0) >> 4) | ((c3 & 0xC0) >> 2));
    csum[1] = c3 & 0x3F;
    csum[2] = c2 & 0x3F;
    csum[3] = c1 & 0x3F;
}

// The reverse; false if the checksums don't match.
bool denibblize(const uint8_t* nib, const uint8_t* csum, uint8_t* out) {
    uint8_t b1[175], b2[175], b3[175];
    int k = 0;
    for (int n = 0; n < 175; n++) {
        uint8_t w4 = nib[k++];
        b1[n] = uint8_t(nib[k++] | ((w4 << 2) & 0xC0));
        b2[n] = uint8_t(nib[k++] | ((w4 << 4) & 0xC0));
        b3[n] = n != 174 ? uint8_t(nib[k++] | ((w4 << 6) & 0xC0)) : 0;
    }
    uint32_t c1 = 0, c2 = 0, c3 = 0;
    int i = 0;
    for (int j = 0;; j++) {
        c1 = (c1 & 0xFF) << 1;
        if (c1 & 0x100) c1++;
        uint8_t v = uint8_t(b1[j] ^ (c1 & 0xFF));
        c3 += v;
        if (c1 & 0x100) { c3++; c1 &= 0xFF; }
        out[i++] = v;
        v = uint8_t(b2[j] ^ c3);
        c2 += v;
        if (c3 > 0xFF) { c2++; c3 &= 0xFF; }
        out[i++] = v;
        if (i == SECTOR_BYTES) break;
        v = uint8_t(b3[j] ^ c2);
        c1 += v;
        if (c2 > 0xFF) { c1++; c2 &= 0xFF; }
        out[i++] = v;
    }
    uint8_t c4 = uint8_t(((c1 & 0xC0) >> 6) | ((c2 & 0xC0) >> 4) | ((c3 & 0xC0) >> 2));
    return csum[0] == c4 && csum[1] == (c3 & 0x3F) && csum[2] == (c2 & 0x3F) && csum[3] == (c1 & 0x3F);
}

uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
void put32(uint8_t* p, uint32_t v) { p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v); }

// DiskCopy 4.2 checksum: add each big-endian word, rotate right one bit.
uint32_t dcSum(const uint8_t* p, size_t n) {
    uint32_t s = 0;
    for (size_t i = 0; i + 1 < n; i += 2) {
        s += uint32_t(p[i] << 8 | p[i + 1]);
        s = (s >> 1) | (s << 31);
    }
    return s;
}

const bool dbgIo = getenv("MACDBG") != nullptr;

}  // namespace

Mac::Mac(const uint8_t* roms, size_t len) : cpu(this) {
    ram.assign(RAM_MAX, 0);
    rom.assign(0x20000, 0xFF);
    if (len >= 0x20000) memcpy(rom.data(), roms, 0x20000);
    if (len >= 0x20000 + 819200) system6.assign(roms + 0x20000, roms + 0x20000 + 819200);
    if (len >= 0x20000 + 2 * 819200) system3.assign(roms + 0x20000 + 819200, roms + 0x20000 + 2 * 819200);
    drives[0].present = drives[1].present = true;
    powerOn();
}

void Mac::powerOn() {
    ramSize = model == MODEL_512KE ? 0x80000 : RAM_MAX;
    std::fill(ram.begin(), ram.end(), 0);
    overlay = true;
    via.reset();
    via.inA = 0xFF; via.inB = 0xFF;
    lastPortB = 0xFF;
    scc = Scc{};
    keyQueue.clear(); kbCmd = -1; kbTimer = 0; kbInquiryLeft = 0; keysDown = 0;
    rtcCount = 0; rtcState = 0; rtcReading = false;
    mouseDx = mouseDy = 0;
    iwmLines = 0; iwmMode = 0; iwmLastPos = -1;
    scsi.reset(); scsi.target[0] = &hd;
    lineCycle = 0; line = 0; viaFrac = 0; secondTimer = 0;
    diskSeen = false;
    rtcSeconds = uint32_t(time(nullptr) + 2082844800u);  // seconds since 1904
    {
        time_t t = time(nullptr);
        struct tm lt;
        localtime_r(&t, &lt);
        rtcSeconds += uint32_t(lt.tm_gmtoff);
    }
    // The internal drive always holds the bundled System disk.
    const auto& sys = model == MODEL_512KE ? system3 : system6;
    if (model != MODEL_512KE && hdBootable() && drives[0].image == sys) { drives[0] = Drive(); }
    if (!sys.empty() && !(model != MODEL_512KE && hdBootable())) {
        Drive& d = drives[0];
        bool keep = !d.image.empty() && d.image.size() == sys.size() && d.dirty;
        (void)keep;
        d.image = sys; d.tags.assign(sys.size() / 512 * 12, 0); d.dc42 = false;
        d.inserted = true; d.locked = false; d.dirty = false;
    }
    for (auto& d : drives) {
        d.track = 0; d.motor = false; d.cachedTrack = -1; d.nibsDirty = false; d.switched = false;
        if (!d.image.empty()) d.inserted = true;
    }
    cpu.reset();
    updateIrq();
}

void Mac::reset() { powerOn(); }

void Mac::resetDevices() {
    // The RESET instruction: the VIA and the overlay go back to their power-on state.
    via.reset();
    overlay = true;
}

// ------------------------------------------------------------------ memory map

uint8_t Mac::read8(uint32_t a) {
    a &= 0xFFFFFF;
    if (a < 0x400000) return overlay ? rom[a & 0x1FFFF] : ram[a & (ramSize - 1)];
    if (a < 0x580000) return (a >= 0x440000 && model != MODEL_512KE) ? 0 : rom[a & 0x1FFFF];  // the Plus: no ROM there, so it finds its SCSI
    if (a < 0x600000) return scsiRead(a);
    if (a < 0x800000) return ram[a & (ramSize - 1)];
    if (a < 0xA00000) return (a & 1) ? 0xFF : sccRead(a);
    if (a < 0xC00000) return 0xFF;
    if (a < 0xE00000) return (a & 1) ? iwmRead((a >> 9) & 15) : 0xFF;
    if (a >= 0xE80000 && a < 0xF00000) return (a & 1) ? 0xFF : viaRead((a >> 9) & 15);
    return 0xFF;
}

uint16_t Mac::read16(uint32_t a) {
    a &= 0xFFFFFF;
    if (a < 0x400000) {
        if (overlay) { uint32_t o = a & 0x1FFFF; return uint16_t(rom[o] << 8 | rom[o + 1]); }
        uint32_t o = a & (ramSize - 1);
        return uint16_t(ram[o] << 8 | ram[o + 1]);
    }
    if (a < 0x580000) {
        if (a >= 0x440000 && model != MODEL_512KE) return 0;
        uint32_t o = a & 0x1FFFF; return uint16_t(rom[o] << 8 | rom[o + 1]);
    }
    if (a >= 0x600000 && a < 0x800000) { uint32_t o = a & (ramSize - 1); return uint16_t(ram[o] << 8 | ram[o + 1]); }
    // I/O: each chip sits on one half of the data bus.
    if (a >= 0xC00000 && a < 0xE00000) return uint16_t(0xFF00 | iwmRead((a >> 9) & 15));
    if (a >= 0x800000 && a < 0xA00000) return uint16_t(sccRead(a) << 8 | 0xFF);
    if (a >= 0xE80000 && a < 0xF00000) return uint16_t(viaRead((a >> 9) & 15) << 8 | 0xFF);
    if (a >= 0x580000 && a < 0x600000) { uint8_t v = scsiRead(a); return uint16_t(v << 8 | v); }
    return 0xFFFF;
}

void Mac::write8(uint32_t a, uint8_t v) {
    a &= 0xFFFFFF;
    if (a < 0x400000) { if (!overlay) ram[a & (ramSize - 1)] = v; return; }
    if (a < 0x580000) return;
    if (a < 0x600000) { scsiWrite(a, v); return; }
    if (a < 0x800000) { ram[a & (ramSize - 1)] = v; return; }
    if (a < 0xA00000) return;
    if (a < 0xC00000) { if (a & 1) sccWrite(a, v); return; }
    if (a < 0xE00000) { if (a & 1) iwmWrite((a >> 9) & 15, v); return; }
    if (a >= 0xE80000 && a < 0xF00000) { if (!(a & 1)) viaWrite((a >> 9) & 15, v); return; }
}

void Mac::write16(uint32_t a, uint16_t v) {
    a &= 0xFFFFFF;
    if (a < 0x400000) {
        if (overlay) return;
        uint32_t o = a & (ramSize - 1);
        ram[o] = uint8_t(v >> 8); ram[o + 1] = uint8_t(v);
        return;
    }
    if (a >= 0x600000 && a < 0x800000) {
        uint32_t o = a & (ramSize - 1);
        ram[o] = uint8_t(v >> 8); ram[o + 1] = uint8_t(v);
        return;
    }
    if (a >= 0xA00000 && a < 0xC00000) { sccWrite(a | 1, uint8_t(v)); return; }
    if (a >= 0xC00000 && a < 0xE00000) { iwmWrite((a >> 9) & 15, uint8_t(v)); return; }
    if (a >= 0xE80000 && a < 0xF00000) { viaWrite((a >> 9) & 15, uint8_t(v >> 8)); return; }
    if (a >= 0x580000 && a < 0x600000) { scsiWrite(a, uint8_t(v)); return; }
}

// ------------------------------------------------------------------ VIA

uint8_t Mac::viaRead(int reg) {
    uint8_t b = 0x87;                                  // RTC data and sound enable read back as outputs
    if (rtcReading && !(via.ddrb & 1)) b = uint8_t((b & ~1) | (rtcDataOut ? 1 : 0));
    if (!mouseButton) b |= 0x08;
    if (mouseX2) b |= 0x10;
    if (mouseY2) b |= 0x20;
    if (lineCycle >= 256) b |= 0x40;                   // horizontal blanking
    via.inB = b;
    via.inA = 0xFF;
    return via.read(reg);
}

void Mac::viaWrite(int reg, uint8_t v) {
    if (dbgIo && reg != 13) fprintf(stderr, "VIA w%X=%02X pc=%06X\n", reg, v, cpu.pc);
    via.write(reg, v);
    switch (reg) {
        case 0: case 2: portBChanged(); break;
        case 1: case 3: case 15: overlay = (portAOut() & 0x10) != 0; break;
        case 10:
            // Shift out under the keyboard's clock: a command for the keyboard.
            if ((via.acr & 0x1C) == 0x1C) { kbCmd = v; kbTimer = 2600; kbInquiryLeft = 0; }
            break;
    }
    updateIrq();
}

void Mac::portBChanged() {
    uint8_t b = portBOut();
    bool enabled = !(b & 4);
    bool clk = b & 2;
    if (!enabled) {
        rtcCount = 0; rtcState = 0; rtcReading = false;
    } else if (clk && !(lastPortB & 2)) {
        // Rising clock edge: one bit in or out, most significant first.
        if (rtcReading) {
            rtcDataOut = (rtcShift >> (7 - rtcCount)) & 1;
            if (++rtcCount == 8) { rtcCount = 0; rtcReading = false; rtcState = 0; }
        } else {
            rtcShift = uint8_t((rtcShift << 1) | (b & 1));
            if (++rtcCount == 8) { rtcCount = 0; rtcByte(rtcShift); }
        }
    }
    lastPortB = b;
}

void Mac::rtcByte(uint8_t b) {
    auto readValue = [&](int addr) -> uint8_t {
        if (addr >= 0x100 && addr < 0x104) return uint8_t(rtcSeconds >> ((addr - 0x100) * 8));
        if (addr < 0x100) return pram[addr];
        return 0;
    };
    auto startRead = [&](int addr) { rtcShift = readValue(addr); rtcReading = true; rtcCount = 0; };
    if (rtcState == 2) {                               // data for a write
        if (rtcAddr >= 0x100 && rtcAddr < 0x104) {
            int sh = (rtcAddr - 0x100) * 8;
            rtcSeconds = (rtcSeconds & ~(0xFFu << sh)) | (uint32_t(b) << sh);
        } else if (rtcAddr < 0x100) {
            pram[rtcAddr] = b;
        }
        rtcState = 0;
        return;
    }
    if (rtcState == 1) {                               // second byte of an extended command
        int addr = ((rtcCmd & 7) << 5) | ((b >> 2) & 0x1F);
        if (rtcCmd & 0x80) { startRead(addr); rtcState = 0; }
        else { rtcAddr = addr; rtcState = 2; }
        return;
    }
    rtcCmd = b;
    if ((b & 0x78) == 0x38) { rtcState = 1; return; }
    int addr;
    if ((b & 0x60) == 0x00) addr = 0x100 + ((b >> 2) & 3);           // seconds
    else if ((b & 0x7C) == 0x30) addr = 0x200;                         // test register
    else if ((b & 0x7C) == 0x34) addr = 0x201;                         // write protect
    else if ((b & 0x70) == 0x20) addr = 0x08 + ((b >> 2) & 3);
    else if (b & 0x40) addr = 0x10 + ((b >> 2) & 0x0F);
    else addr = 0x202;
    if (b & 0x80) startRead(addr);
    else { rtcAddr = addr; rtcState = 2; }
}

// ------------------------------------------------------------------ keyboard

void Mac::setKey(int key, bool down) {
    if (key < 0 || key > 0x7F) return;
    keysDown = std::max(0, keysDown + (down ? 1 : -1));
    if (keyQueue.size() > 32) return;
    uint8_t up = down ? 0 : 0x80;
    if (key >= 0x40) {
        keyQueue.push_back(0x79);
        keyQueue.push_back(uint8_t(((key & 0x3F) << 1) | 1 | up));
    } else {
        keyQueue.push_back(uint8_t((key << 1) | 1 | up));
    }
}

void Mac::kbReply(uint8_t v) {
    via.sr = v;
    via.ifr |= 0x04;
    kbCmd = -1;
    updateIrq();
}

void Mac::kbPoll(int cycles) {
    if (kbCmd < 0) return;
    // The keyboard can only answer once the VIA is shifting in under its clock.
    if (kbCmd >= 0x100 && (via.acr & 0x1C) != 0x0C) { kbTimer = 1600; return; }
    if (kbTimer > 0) {
        kbTimer -= cycles;
        if (kbTimer > 0) return;
        if (kbCmd < 0x100) {
            // The command has been clocked out.
            via.ifr |= 0x04;
            updateIrq();
            if (kbCmd == 0x10) kbInquiryLeft = CLOCK / 4;
            kbCmd |= 0x100;
            kbTimer = 1600;
            return;
        }
    }
    int cmd = kbCmd & 0xFF;
    auto next = [&]() -> uint8_t {
        uint8_t v = keyQueue.front();
        keyQueue.erase(keyQueue.begin());
        return v;
    };
    switch (cmd) {
        case 0x10:                                     // Inquiry: wait for a key
            if (!keyQueue.empty()) kbReply(next());
            else if ((kbInquiryLeft -= cycles) <= 0) kbReply(0x7B);
            break;
        case 0x14: kbReply(keyQueue.empty() ? 0x7B : next()); break;   // Instant
        case 0x16: keyQueue.clear(); kbReply(0x0B); break;             // Model: M0110A
        case 0x36: kbReply(0x7D); break;                               // Test: ACK
        default: kbReply(0x7B); break;
    }
}

// ------------------------------------------------------------------ SCC (mouse)

uint8_t Mac::sccRr0(int ch) const {
    return uint8_t((ch == 0 && scc.rxAvail ? 0x01 : 0) | 0x04 | 0x40 | (scc.dcd[ch] ? 0x08 : 0) | 0x20);
}

// The modem port's bytes from the WiFi modem, at the rate set by the baud-rate
// generator (3.6864 MHz RTxC / (2 x (time constant + 2)) / clock mode).
void Mac::sccSerial(int cycles) {
    if (scc.rxTime > 0) { scc.rxTime -= cycles; return; }
    if (scc.rxAvail || !serial.pending() || !(scc.wr[0][3] & 1)) return;
    scc.rxA = serial.take();
    scc.rxAvail = true;
    if (scc.wr[0][1] & 0x18) scc.rxIP = true;
    int tc = scc.wr[0][12] | (scc.wr[0][13] << 8);
    static const int MODE[4] = {1, 16, 32, 64};
    double baud = 3686400.0 / (2.0 * (tc + 2) * MODE[(scc.wr[0][4] >> 6) & 3]);
    scc.rxTime = int32_t(CLOCK * 10.0 / std::max(50.0, baud));
    updateIrq();
}

bool Mac::sccIrq() const {
    if (!(scc.wr[0][9] & 0x08)) return false;
    if (scc.rxIP || scc.txIP) return true;
    for (int ch = 0; ch < 2; ch++)
        if (scc.extPending[ch] && (scc.wr[ch][1] & 0x01)) return true;
    return false;
}

uint8_t Mac::sccRead(uint32_t a) {
    int ch = (a & 2) ? 0 : 1;                          // A1: 1 = channel A
    if (a & 4) {                                        // data
        if (ch != 0) return 0;
        scc.rxAvail = false; scc.rxIP = false;
        updateIrq();
        return scc.rxA;
    }
    int r = scc.ptr ? scc.ptr : 0;
    scc.ptr = 0;
    switch (r) {
        case 0: return sccRr0(ch);
        case 1: return 0x01;                            // all sent
        case 2: {
            uint8_t v = scc.wr[0][2];
            if (ch == 1) {
                int code = scc.rxIP ? 6 : scc.txIP ? 4 : scc.extPending[0] && (scc.wr[0][1] & 1) ? 5 : scc.extPending[1] && (scc.wr[1][1] & 1) ? 1 : 3;
                v = uint8_t((v & 0xF1) | (code << 1));
            }
            return v;
        }
        case 3:
            if (ch != 0) return 0;
            return uint8_t((scc.rxIP ? 0x20 : 0) | (scc.txIP ? 0x10 : 0) | (scc.extPending[0] && (scc.wr[0][1] & 1) ? 0x08 : 0) |
                           (scc.extPending[1] && (scc.wr[1][1] & 1) ? 0x01 : 0));
        case 10: return 0;
        case 15: return scc.wr[ch][15];
        default: return 0;
    }
}

void Mac::sccWrite(uint32_t a, uint8_t v) {
    int ch = (a & 2) ? 0 : 1;
    if (a & 4) {                                        // data: channel A goes to the modem
        if (ch == 0 && serial.enabled) {
            serial.send(v);
            if (scc.wr[0][1] & 0x02) { scc.txIP = true; updateIrq(); }
        }
        return;
    }
    int r = scc.ptr;
    scc.ptr = 0;
    if (r == 0) {
        scc.ptr = v & 7;
        if (((v >> 3) & 7) == 1) scc.ptr |= 8;          // point high
        if (((v >> 3) & 7) == 5 && ch == 0) { scc.txIP = false; updateIrq(); return; }   // reset Tx interrupt pending
        if (((v >> 3) & 7) == 2) {                      // reset ext/status interrupts
            scc.extPending[ch] = false;
            // Leave the handler time to read X2/Y2 before the mouse moves again.
            mouseTimer = std::max(mouseTimer, 1500);
        }
        updateIrq();
        return;
    }
    if (r == 9) {
        scc.wr[0][9] = scc.wr[1][9] = v;
        if ((v & 0xC0) == 0xC0) {                        // hardware reset
            for (int c = 0; c < 2; c++) { memset(scc.wr[c], 0, 16); scc.extPending[c] = false; }
        } else if (v & 0xC0) {
            int c = (v & 0x80) ? 0 : 1;
            uint8_t w9 = scc.wr[c][9];
            memset(scc.wr[c], 0, 16);
            scc.wr[c][9] = w9;
            scc.extPending[c] = false;
        }
        updateIrq();
        return;
    }
    if (r == 2) { scc.wr[0][2] = scc.wr[1][2] = v; return; }
    scc.wr[ch][r] = v;
    updateIrq();
}

void Mac::setMouse(int dx, int dy, int buttons) {
    mouseDx = std::max(-2000, std::min(2000, mouseDx + dx));
    mouseDy = std::max(-2000, std::min(2000, mouseDy + dy));
    mouseButton = buttons & 1;
}

void Mac::mousePoll(int cycles) {
    if ((mouseTimer -= cycles) > 0) return;
    mouseTimer = 1000;
    // Quadrature: each step flips X1 (DCD A) or Y1 (DCD B), with X2/Y2 on the VIA
    // telling which way. The ROM's interrupt handler counts the steps.
    if (mouseDx && !scc.extPending[0]) {
        int dir = mouseDx > 0 ? 1 : -1;
        scc.dcd[0] = !scc.dcd[0];
        mouseX2 = dir > 0 ? !scc.dcd[0] : scc.dcd[0];
        mouseDx -= dir;
        if (scc.wr[0][15] & 0x08) scc.extPending[0] = true;
    }
    if (mouseDy && !scc.extPending[1]) {
        int dir = mouseDy > 0 ? 1 : -1;
        scc.dcd[1] = !scc.dcd[1];
        mouseY2 = dir > 0 ? scc.dcd[1] : !scc.dcd[1];
        mouseDy -= dir;
        if (scc.wr[1][15] & 0x08) scc.extPending[1] = true;
    }
    updateIrq();
}

// ------------------------------------------------------------------ IWM and Sony drives

long Mac::sectorIndex(const Drive& d, int t, int side, int s) const {
    long block = 0;
    for (int i = 0; i < t; i++) block += sectorsOnTrack(i) * d.sides;
    return block + side * sectorsOnTrack(t) + s;
}

void Mac::buildTrack(Drive& d, int t, int side) {
    d.nibs.clear();
    d.cachedTrack = t; d.cachedSide = side; d.nibsDirty = false;
    if (!d.inserted || side >= d.sides) { d.nibs.assign(6000, 0xFF); return; }
    int n = sectorsOnTrack(t);
    auto put = [&](uint8_t b) { d.nibs.push_back(b); };
    for (int i = 0; i < 24; i++) put(0xFF);
    uint8_t fmt = d.sides == 2 ? 0x22 : 0x02;
    uint8_t sideByte = uint8_t((side ? 0x20 : 0) | ((t >> 6) & 1));
    for (int p = 0; p < n; p++) {
        int s = (p & 1) ? p / 2 + (n + 1) / 2 : p / 2;    // 2:1 interleave
        // Address field
        for (int i = 0; i < 6; i++) put(0xFF);
        put(0xD5); put(0xAA); put(0x96);
        uint8_t tr = t & 0x3F;
        put(GCR[tr]); put(GCR[s]); put(GCR[sideByte]); put(GCR[fmt & 0x3F]);
        put(GCR[(tr ^ s ^ sideByte ^ fmt) & 0x3F]);
        put(0xDE); put(0xAA);
        for (int i = 0; i < 6; i++) put(0xFF);
        // Data field
        uint8_t sec[SECTOR_BYTES] = {};
        long idx = sectorIndex(d, t, side, s);
        if ((idx + 1) * 12 <= long(d.tags.size())) memcpy(sec, &d.tags[idx * 12], 12);
        if ((idx + 1) * 512 <= long(d.image.size())) memcpy(sec + 12, &d.image[idx * 512], 512);
        uint8_t nib[699], cs[4];
        nibblize(sec, nib, cs);
        put(0xD5); put(0xAA); put(0xAD); put(GCR[s]);
        for (auto x : nib) put(GCR[x]);
        for (auto x : cs) put(GCR[x]);
        put(0xDE); put(0xAA); put(0xFF);
    }
    for (int i = 0; i < 40; i++) put(0xFF);
}

// Decode whatever sectors the Mac wrote back into the image.
void Mac::flushTrack(Drive& d) {
    if (!d.nibsDirty || d.cachedTrack < 0) return;
    d.nibsDirty = false;
    const auto& b = d.nibs;
    size_t len = b.size();
    auto at = [&](size_t i) { return b[i % len]; };
    for (size_t i = 0; i < len; i++) {
        if (at(i) != 0xD5 || at(i + 1) != 0xAA || at(i + 2) != 0xAD) continue;
        int s = ungcr(at(i + 3));
        if (s < 0 || s >= sectorsOnTrack(d.cachedTrack)) continue;
        uint8_t nib[699], cs[4];
        bool bad = false;
        for (int k = 0; k < 699 && !bad; k++) { int v = ungcr(at(i + 4 + k)); if (v < 0) bad = true; else nib[k] = uint8_t(v); }
        for (int k = 0; k < 4 && !bad; k++) { int v = ungcr(at(i + 703 + k)); if (v < 0) bad = true; else cs[k] = uint8_t(v); }
        if (bad) continue;
        uint8_t sec[SECTOR_BYTES];
        if (!denibblize(nib, cs, sec)) { if (dbgIo) fprintf(stderr, "flush: bad checksum t%d s%d\n", d.cachedTrack, s); continue; }
        if (dbgIo) fprintf(stderr, "flush: wrote t%d side%d s%d\n", d.cachedTrack, d.cachedSide, s);
        long idx = sectorIndex(d, d.cachedTrack, d.cachedSide, s);
        if ((idx + 1) * 512 > long(d.image.size())) continue;
        if (memcmp(&d.image[idx * 512], sec + 12, 512) != 0) { memcpy(&d.image[idx * 512], sec + 12, 512); d.dirty = true; }
        if ((idx + 1) * 12 <= long(d.tags.size())) memcpy(&d.tags[idx * 12], sec, 12);
    }
}

void Mac::ensureTrack(Drive& d) {
    int side = headSel();
    if (d.cachedTrack == d.track && d.cachedSide == side && !d.nibs.empty()) return;
    flushTrack(d);
    buildTrack(d, d.track, side);
}

int Mac::trackPos(const Drive& d) const {
    return int(((clock - iwmEpoch) / NIB_CYC) % (d.nibs.empty() ? 1 : d.nibs.size()));
}

bool Mac::driveSense(const Drive& d) const {
    int addr = ((iwmLines & 4) ? 8 : 0) | ((iwmLines & 2) ? 4 : 0) | ((iwmLines & 1) ? 2 : 0) | headSel();
    if (!d.present) return true;
    switch (addr) {
        case 0x0: return d.stepIn;                       // DIRTN
        case 0x1: return !d.inserted;                    // CSTIN: low = disk in place
        case 0x2: return true;                           // STEP: low while stepping
        case 0x3: return !(d.inserted && d.locked);      // WRTPRT: low = locked
        case 0x4: return !d.motor;                       // MOTORON: low = on
        case 0x5: return d.track != 0;                   // TK0: low = track 0
        case 0x6: return d.switched;                     // disk switched
        case 0x7: return (clock / 2400) & 1;             // TACH
        case 0x8: case 0x9: return true;                 // RDDATA
        case 0xA: return false;
        case 0xC: return true;                           // SIDES: double-sided drive
        case 0xD: return !(d.inserted && d.motor) ;      // READY: low = ready
        case 0xE: return false;                          // DRVIN: low = installed
        case 0xF: return true;                           // 800K drive
        default: return true;
    }
}

void Mac::driveControl(Drive& d) {
    int addr = ((iwmLines & 2) ? 4 : 0) | ((iwmLines & 1) ? 2 : 0) | headSel();
    bool data = iwmLines & 4;
    if (dbgIo) fprintf(stderr, "drive %d control %d data %d (track %d)\n", int(&d - drives), addr, data, d.track);
    switch (addr) {
        case 0: d.stepIn = data; break;                  // direction: CA2 = 1 towards track 0
        case 1: if (data) d.switched = false; break;
        case 2:
            if (!data) {
                d.track += d.stepIn ? -1 : 1;
                d.track = std::max(0, std::min(79, d.track));
            }
            break;
        case 4: d.motor = !data; if (d.motor) diskSeen = true; break;
        case 6:
            if (data) { flushTrack(d); d.inserted = false; d.motor = false; d.cachedTrack = -1; }
            break;
    }
}

void Mac::iwmAccess(int reg) {
    int lineNo = reg >> 1;
    uint8_t bit = uint8_t(1 << lineNo);
    uint8_t old = iwmLines;
    if (reg & 1) iwmLines |= bit; else iwmLines &= uint8_t(~bit);
    // LSTRB rising: the drive acts on the command set up on CA0-CA2 and SEL.
    if ((iwmLines & 8) && !(old & 8) && (iwmLines & 0x10)) driveControl(curDrive());
    // Starting to write: the first byte goes where the head is now.
    if ((iwmLines & 0x80) && !(old & 0x80)) iwmLastPos = -2;
}

uint8_t Mac::iwmRead(int reg) {
    iwmAccess(reg);
    bool q6 = iwmLines & 0x40, q7 = iwmLines & 0x80, en = iwmLines & 0x10;
    if (!q7 && !q6) {
        if (!en) return 0xFF;
        Drive& d = curDrive();
        if (!d.inserted || !d.motor) return 0x00;
        ensureTrack(d);
        int pos = trackPos(d);
        if (pos == iwmLastPos) return 0x00;              // already read: wait for the next byte
        iwmLastPos = pos;
        return d.nibs[pos];
    }
    if (!q7 && q6) {
        bool sense = en ? driveSense(curDrive()) : true;
        return uint8_t((sense ? 0x80 : 0) | (en ? 0x20 : 0) | (iwmMode & 0x1F));
    }
    if (q7 && !q6) return uint8_t((clock >= iwmWriteReady ? 0x80 : 0) | 0x40 | 0x3F);
    return 0xFF;
}

void Mac::iwmWrite(int reg, uint8_t v) {
    iwmAccess(reg);
    bool q6 = iwmLines & 0x40, q7 = iwmLines & 0x80, en = iwmLines & 0x10;
    if (!(q6 && q7)) return;
    if (!en) { iwmMode = v; return; }
    Drive& d = curDrive();
    if (!d.inserted || !d.motor || d.locked) return;
    ensureTrack(d);
    int pos;
    if (dbgIo && iwmLastPos == -2) fprintf(stderr, "write start t%d side%d pos %d v=%02X\n", d.track, headSel(), trackPos(d), v);
    if (iwmLastPos == -2) pos = trackPos(d);
    else pos = (iwmLastPos + 1) % int(d.nibs.size());
    d.nibs[pos] = v;
    d.nibsDirty = true;
    iwmLastPos = pos;
    // Keep the read position in step with where writing ended.
    iwmEpoch = clock - uint64_t(pos) * NIB_CYC;
    iwmWriteReady = clock + NIB_CYC;
}

// ------------------------------------------------------------------ timing, video, sound

void Mac::updateIrq() {
    // The SCC (level 2) outranks the VIA (level 1); level 3 never happens.
    cpu.setIpl(sccIrq() ? 2 : via.irq() ? 1 : 0);
}

void Mac::endOfLine() {
    // Sound: one byte per line from the sound buffer, played at 22.25 kHz.
    uint32_t sbase = ramSize - ((portAOut() & 0x08) ? 0x300 : 0x5F00);
    uint8_t s = ram[(sbase + uint32_t(line) * 2) & (ramSize - 1)];
    int vol = portAOut() & 7;
    bool on = !(portBOut() & 0x80);
    double x = on ? (int(s) - 128) * vol * 28.0 : 0.0;
    dcLevel += (x - dcLevel) * 0.001;
    int16_t smp = int16_t(std::max(-32000.0, std::min(32000.0, x - dcLevel)));
    audioFrac += SAMPLE_RATE * LINE;
    while (audioFrac >= CLOCK) {
        audioFrac -= CLOCK;
        if (audioOut && audioN < audioMax) audioOut[audioN++] = smp;
    }
    line++;
    if (line == H) {
        renderFrame();
        via.flagCA1();                                  // vertical blanking interrupt
        updateIrq();
    }
    if (line == LINES) { line = 0; frames++; }
}

void Mac::renderFrame() {
    uint32_t base = ramSize - ((portAOut() & 0x40) ? 0x5900 : 0xD900);
    for (int y = 0; y < H; y++) {
        const uint8_t* p = &ram[(base + uint32_t(y) * 64) & (ramSize - 1)];
        uint32_t* o = fb + y * W;
        for (int x = 0; x < 64; x++) {
            uint8_t b = p[x];
            for (int k = 7; k >= 0; k--) *o++ = (b >> k) & 1 ? 0xFF000000 : 0xFFFFFFFF;
        }
    }
}

void Mac::step(int c) {
    clock += uint64_t(c);
    viaFrac += c;
    if (viaFrac >= 10) { via.tick(viaFrac / 10); viaFrac %= 10; }
    kbPoll(c);
    mousePoll(c);
    if (serial.enabled) sccSerial(c);
    if ((secondTimer += c) >= CLOCK) {
        secondTimer -= CLOCK;
        rtcSeconds++;
        via.ifr |= 0x01;                               // one-second interrupt (CA2)
    }
    lineCycle += c;
    while (lineCycle >= LINE) { lineCycle -= LINE; endOfLine(); }
    updateIrq();
}

void Mac::runOneFrame() {
    int start = frames, guard = 0;
    while (frames == start && guard++ < 2000000) step(cpu.step());
}

int Mac::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    for (int k = 0; k < 15 && turbo(); k++) { audioOut = nullptr; runOneFrame(); }
    audioOut = audio; audioN = 0; audioMax = maxSamples;
    runOneFrame();
    memcpy(pixels, fb, sizeof fb);
    audioOut = nullptr;
    return audioN;
}

// ------------------------------------------------------------------ disks, options, state

bool Mac::insertDisk(int n, const uint8_t* data, size_t len, std::string& err) {
    Drive& d = drives[n];
    Drive nd;
    nd.present = true;
    if (len == 409600 || len == 819200) {
        nd.image.assign(data, data + len);
    } else if (len >= 0x54 && data[0x52] == 1 && data[0x53] == 0) {
        uint32_t ds = be32(data + 0x40), ts = be32(data + 0x44);
        if ((ds != 409600 && ds != 819200) || 0x54 + size_t(ds) + ts > len) { err = "This DiskCopy image isn't a 400K or 800K disk"; return false; }
        nd.image.assign(data + 0x54, data + 0x54 + ds);
        if (ts == ds / 512 * 12) nd.tags.assign(data + 0x54 + ds, data + 0x54 + ds + ts);
        nd.dc42 = true;
        nd.dcName.assign(reinterpret_cast<const char*>(data + 1), std::min<size_t>(data[0], 63));
    } else {
        err = "Not a Macintosh 400K or 800K disk image";
        return false;
    }
    nd.sides = nd.image.size() == 819200 ? 2 : 1;
    if (nd.tags.size() != nd.image.size() / 512 * 12) nd.tags.assign(nd.image.size() / 512 * 12, 0);
    nd.inserted = true;
    nd.switched = true;
    nd.track = d.track;
    d = std::move(nd);
    return true;
}

bool Mac::hdBootable() const {
    const auto& d = hd.data;
    if (d.size() < 1024 || d[0] != 'E' || d[1] != 'R') return false;
    for (size_t b = 1; b < 64 && (b + 1) * 512 <= d.size(); b++) {
        const uint8_t* p = &d[b * 512];
        if (p[0] != 'P' || p[1] != 'M') break;
        if (memcmp(p + 48, "Apple_HFS", 10) != 0) continue;
        size_t start = size_t(uint32_t(p[8]) << 24 | p[9] << 16 | p[10] << 8 | p[11]) * 512;
        return start + 2 <= d.size() && d[start] == 'L' && d[start + 1] == 'K';
    }
    return false;
}

// A SCSI hard disk image: Apple's partition map ('ER' block 0) or a .HDA file.
static bool isHardDiskImage(const uint8_t* data, size_t len, const std::string& ext) {
    if (ext == "hda") return true;
    return len > 1474560 && data[0] == 'E' && data[1] == 'R';
}

bool Mac::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (isHardDiskImage(data, len, ext)) {
        if (model == MODEL_512KE) { err = "The Mac 512Ke has no SCSI port: switch to the Mac Plus for hard disks"; return false; }
        if (!hd.load(data, len)) { err = "That hard disk image is too small"; return false; }
        powerOn();
        return true;
    }
    if (!insertDisk(1, data, len, err)) return false;
    if (autoStart) powerOn();
    return true;
}

std::vector<uint8_t> Mac::diskImage() {
    Drive& d = drives[1];
    flushTrack(d);
    if (d.image.empty()) return {};
    if (!d.dc42) return d.image;
    std::vector<uint8_t> out(0x54, 0);
    size_t nl = std::min<size_t>(d.dcName.size(), 63);
    out[0] = uint8_t(nl);
    memcpy(&out[1], d.dcName.data(), nl);
    put32(&out[0x40], uint32_t(d.image.size()));
    put32(&out[0x44], uint32_t(d.tags.size()));
    put32(&out[0x48], dcSum(d.image.data(), d.image.size()));
    put32(&out[0x4C], d.tags.size() > 12 ? dcSum(d.tags.data() + 12, d.tags.size() - 12) : 0);
    out[0x50] = d.sides == 2 ? 1 : 0;
    out[0x51] = d.sides == 2 ? 0x22 : 0x02;
    out[0x52] = 1; out[0x53] = 0;
    out.insert(out.end(), d.image.begin(), d.image.end());
    out.insert(out.end(), d.tags.begin(), d.tags.end());
    return out;
}

void Mac::diskEject() {
    Drive& d = drives[1];
    d = Drive();
    d.present = true;
}

void Mac::setOption(int id, int value) {
    if (id == OPT_FAST_LOAD) { fastDisk = value != 0; return; }
    if (id == OPT_MODEL && (value == MODEL_PLUS || value == MODEL_512KE) && value != model) {
        model = value;
        powerOn();
    }
}

int Mac::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return drives[1].image.empty() ? 0 : 1;
        case OPT_DISK_MODIFIED: return drives[1].dirty || drives[1].nibsDirty ? 1 : 0;
        case OPT_HD_MODIFIED: return hd.dirty ? 1 : 0;
        case OPT_DRIVE_BUSY: return (drives[0].motor && drives[0].inserted) || (drives[1].motor && drives[1].inserted) ? 1 : 0;
        default: return 0;
    }
}

std::vector<uint8_t> Mac::saveState() {
    flushTrack(drives[0]);
    flushTrack(drives[1]);
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_MAC);
    w.u8(uint8_t(model));
    for (auto x : cpu.d) w.u32(x);
    for (auto x : cpu.a) w.u32(x);
    w.u32(cpu.usp); w.u32(cpu.ssp); w.u32(cpu.pc); w.u16(cpu.sr);
    w.u8(cpu.stopped);
    w.bytes(ram.data(), ramSize);
    w.u8(overlay);
    via.save(w);
    w.u8(lastPortB);
    w.bytes(pram, sizeof pram);
    w.bytes(reinterpret_cast<const uint8_t*>(&scc), sizeof scc);
    w.u8(iwmLines); w.u8(iwmMode);
    w.u16(uint16_t(line)); w.u16(uint16_t(lineCycle));
    for (auto& d : drives) { w.u8(uint8_t(d.track)); w.u8(d.motor); w.u8(d.stepIn); w.u8(d.inserted); }
    // The System disk travels with the state, so the Mac's view of it stays true.
    w.u32(uint32_t(drives[0].image.size()));
    w.bytes(drives[0].image.data(), drives[0].image.size());
    return w.v;
}

bool Mac::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_MAC) return false;
    int m = r.u8();
    if (m != MODEL_PLUS && m != MODEL_512KE) return false;
    if (m != model) { model = m; powerOn(); }
    for (auto& x : cpu.d) x = r.u32();
    for (auto& x : cpu.a) x = r.u32();
    cpu.usp = r.u32(); cpu.ssp = r.u32(); cpu.pc = r.u32(); cpu.sr = r.u16();
    cpu.stopped = r.u8();
    r.bytes(ram.data(), ramSize);
    overlay = r.u8();
    via.load(r);
    lastPortB = r.u8();
    r.bytes(pram, sizeof pram);
    r.bytes(reinterpret_cast<uint8_t*>(&scc), sizeof scc);
    iwmLines = r.u8(); iwmMode = r.u8();
    line = r.u16(); lineCycle = r.u16();
    for (auto& d : drives) {
        d.track = r.u8(); d.motor = r.u8(); d.stepIn = r.u8(); bool ins = r.u8();
        d.inserted = ins && !d.image.empty();
        d.cachedTrack = -1;
    }
    uint32_t n = r.u32();
    if (n == 819200 || n == 409600) {
        drives[0].image.resize(n);
        r.bytes(drives[0].image.data(), n);
        drives[0].tags.assign(n / 512 * 12, 0);
        drives[0].sides = n == 819200 ? 2 : 1;
    }
    keyQueue.clear(); kbCmd = -1;
    rtcState = 0; rtcCount = 0; rtcReading = false;
    updateIrq();
    return r.ok;
}
