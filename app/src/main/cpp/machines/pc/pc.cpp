// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "pc.h"
#include "pc_hdrom.h"
#include "pcdisk.h"
#include "../../core/state.h"
#include "../../core/stateio.h"
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace {
// Debug output for the desktop test harness (environment variables IODBG, FDCDBG)
const bool dbgIo = getenv("IODBG") != nullptr;
const bool dbgFdc = getenv("FDCDBG") != nullptr;

const uint32_t RGBI[16] = {
    0xFF000000, 0xFF0000AA, 0xFF00AA00, 0xFF00AAAA, 0xFFAA0000, 0xFFAA00AA, 0xFFAA5500, 0xFFAAAAAA,
    0xFF555555, 0xFF5555FF, 0xFF55FF55, 0xFF55FFFF, 0xFFFF5555, 0xFFFF55FF, 0xFFFFFF55, 0xFFFFFFFF,
};
constexpr int PIT_DIV = 4;                     // the PIT runs at CPU clock / 4 (1.19318 MHz)
constexpr double CYCLES_PER_SAMPLE = double(Pc::CLOCK) / Machine::SAMPLE_RATE;

// ASCII -> XT scan code (bit 8: needs shift)
int scanFor(char ch) {
    static const char* lower = "\0\0" "1234567890-=\0\0qwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
    static const char* upper = "\0\0" "!@#$%^&*()_+\0\0QWERTYUIOP{}\r\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
    if (ch == '\n') ch = '\r';
    if (ch == '\b') return 0x0E;
    if (ch == 27) return 0x01;
    for (int i = 2; i < 0x3A; i++) {
        if (lower[i] && lower[i] == ch) return i;
        if (upper[i] && upper[i] == ch) return i | 0x100;
    }
    return -1;
}
}

Pc::Pc(const uint8_t* roms, size_t romLen, int ams) : amstrad(ams != 0), pc1640(ams == 1640), cpu(this) {
    memset(biosXt, 0xFF, sizeof biosXt);
    memset(biosTandy, 0xFF, sizeof biosTandy);
    memset(font, 0, sizeof font);
    memset(bios1512, 0xFF, sizeof bios1512);
    memset(font1512, 0, sizeof font1512);
    memset(egaRom, 0xFF, sizeof egaRom);
    if (pc1640) {
        if (romLen >= 0x4000) memcpy(bios1512, roms, 0x4000);
        if (romLen >= 0xC000) memcpy(egaRom, roms + 0x4000, 0x8000);
        if (romLen > 0xC000) freedos.assign(roms + 0xC000, roms + romLen);
        vga = std::make_unique<Vga>();
        vga->ega = true;
    } else if (amstrad) {
        if (romLen >= 0x4000) memcpy(bios1512, roms, 0x4000);
        if (romLen >= 0x6000) memcpy(font1512, roms + 0x4000, 0x2000);
        if (romLen > 0x6000) freedos.assign(roms + 0x6000, roms + romLen);
    }
    if (amstrad) {
        cpuHz = CLOCK_1512;
        // The NVR as the BIOS leaves it after its first start (its default
        // options), so a new machine keeps the host's time instead of being
        // reset to 1980 and asking for the date; with a 64K RAM disk (byte 37,
        // in 2K blocks), the C: drive GEM's start-up files expect. Byte 20 is
        // the checksum: bytes 20-63 add up to AAh.
        static const uint8_t NVR[64 - 10] = {
            0x20, 0x02, 0x00, 0x80, 0x00, 0x00,
            0x01, 0x01, 0x01, 0x78, 0x45, 0x0D, 0x1C, 0x07, 0x22, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
            0xFF, 0x0A, 0x0A, 0x60, 0x07, 0x20, 0xE3, 0xE3, 0xBA,
        };
        memcpy(rtcRam + 10, NVR, sizeof NVR);
    } else {
        if (romLen >= 0x10000) memcpy(biosXt, roms, 0x10000);
        if (romLen >= 0x20000) memcpy(biosTandy, roms + 0x10000, 0x10000);
        if (romLen >= 0x20000 + sizeof font) memcpy(font, roms + 0x20000, sizeof font);
        if (romLen > 0x20800) freedos.assign(roms + 0x20800, roms + romLen);
    }
    memset(hdRom, 0, sizeof hdRom);
    memcpy(hdRom, PC_HDROM_BODY, sizeof PC_HDROM_BODY);
    hdRom[sizeof hdRom - 1] = PC_HDROM_SUM;
    for (int i = 0; i < 16; i++) palette[i] = RGBI[i];
    for (auto& p : fb) p = 0xFF000000;
    // XT switch block 1 (read as the equipment byte): IPL floppy, no 8087,
    // 256K on the planar, CGA 80x25, two floppy drives.
    switches = 0x6D;
    powerOn();
}

void Pc::powerOn() {
    if (vga) { vga->reset(); vga->ega = true; }
    bios = tandy ? biosTandy : biosXt;
    memset(ram, 0, sizeof ram);
    memset(cgaRam, 0, sizeof cgaRam);
    memset(amsVram, 0, sizeof amsVram);
    amsPlane = 0x0F; amsRdsel = 0; amsBorder = 0; amsToggle = false;
    status1 = status2 = 0;
    amsMouseX = amsMouseY = 0;
    rtcIndex = 0;
    if (!rtcTime) rtcTime = time(nullptr);
    rtcCycles = 0; rtcPeriodic = 0;
    pic = Pic{};
    pic.imr = 0xFF;
    for (auto& p : pit) { p = PitCh{}; p.gate = true; p.out = true; }
    pit[2].gate = false;
    pitFrac = 0;
    portB = 0;
    kbLatch = 0; kbFull = false; kbDelay = 0; kbResetTimer = 0;
    kbQueue.clear();
    for (auto& d : dma) d = DmaCh{};
    dmaFlip = false; dmaMask = 0x0F; dmaStatus = 0; dmaCmd = 0;
    for (auto& d : drives) { d.cyl = 0; d.pcn = 0; }
    dor = 0;
    fdcCmdPos = fdcCmdLen = fdcResPos = fdcResLen = 0;
    fdcBusy = false; fdcIrqDelay = 0; fdcSenses = 0; fdcIntPending = false;
    hdStatus = 0;
    hdRomMapped = true;
    uart = Uart{}; uart.lsr = 0x60;
    com2.setup(&serial, CLOCK); com2.reset(); com2Irq = false;
    mouseQueue.clear(); mouseResetTimer = 0; uartRxTimer = 0;
    mouseDx = mouseDy = 0; mouseSentButtons = mouseButtons;
    crtcIndex = 0; memset(crtc, 0, sizeof crtc);
    cgaMode = 0; cgaColor = 0;
    frameCyc = 0; lineDone = 0;
    vaIndex = 0; vaPaletteMask = 0x0F; vaBorder = 0; vaMode = 0;
    for (int i = 0; i < 16; i++) vaPalette[i] = uint8_t(i);
    pageReg = 0x3F;
    tandyA0 = 0;
    psg = Psg{};
    for (int i = 0; i < 4; i++) psg.vol[i] = 15;
    psg.lfsr = 0x4000;
    for (auto& t : joyTimer) t = 0;
    typeQueue.clear(); typeWait = 0;
    frames = 0; lastDiskFrame = -1000;
    booting = true;
    keyWaits = 0;
    cpu.reset();
    // Skip the long memory count-up: the BIOS takes this as a warm (Ctrl-Alt-Del) start.
    if (fastBoot) { ram[0x472] = 0x34; ram[0x473] = 0x12; }
}

void Pc::reset() { powerOn(); }

// ------------------------------------------------------------------ memory

uint32_t Pc::videoBase() const {
    // Tandy: the display comes from system RAM (the top 128K holds the pages).
    int page = pageReg & 7;
    if ((pageReg & 0xC0) == 0xC0) page &= 6;
    return 0x80000 + page * 0x4000;
}

const uint8_t* Pc::vram(uint32_t off) const {
    if (!tandy) return &cgaRam[off & 0x3FFF];
    bool wide = (pageReg & 0xC0) == 0xC0;
    return &ram[(videoBase() + (off & (wide ? 0x7FFF : 0x3FFF))) % RAM_SIZE];
}

uint8_t Pc::read(uint32_t a) {
    a &= 0xFFFFF;
    if (pc1640) {
        if (a < 0xA0000) return ram[a];                     // 640K
        if (a < 0xC0000) return vga->memRead(a);
        if (a < 0xC8000) return egaRom[a - 0xC0000];
        if (hdRomMapped && a >= 0xC8000 && a < 0xC8800) return hdRom[a - 0xC8000];
        if (a >= 0xF0000) return bios1512[a & 0x3FFF];       // 16K, repeated through F0000-FFFFF
        return 0xFF;
    }
    if (amstrad) {
        if (a < 0x80000) return ram[a];                     // 512K
        if (a >= 0xB8000 && a < 0xBC000) {
            uint32_t o = a - 0xB8000;
            switch (amsMode()) {
                case 2: return amsVram[(o << 2) | 3];
                case 3: return amsVram[(o << 2) | (amsRdsel ^ 3)];
                default: return amsVram[o];
            }
        }
        if (hdRomMapped && a >= 0xC8000 && a < 0xC8800) return hdRom[a - 0xC8000];
        if (a >= 0xFC000) return bios1512[a - 0xFC000];
        return 0xFF;
    }
    if (a < RAM_SIZE) return ram[a];
    if (a >= 0xB8000 && a < 0xC0000) {
        if (!tandy) return cgaRam[a & 0x3FFF];
        if (tandyA0 & 1) return 0xFF;
        bool wide = (pageReg & 0xC0) == 0xC0;
        int page = (pageReg >> 3) & 7;
        if (wide) page &= 6;
        return ram[0x80000 + page * 0x4000 + (a & (wide ? 0x7FFF : 0x3FFF))];
    }
    if (hdRomMapped && a >= 0xC8000 && a < 0xC8800) return hdRom[a - 0xC8000];
    if (a >= 0xF0000) return bios[a - 0xF0000];
    return 0xFF;
}

void Pc::write(uint32_t a, uint8_t v) {
    a &= 0xFFFFF;
    if (dbgWatch && (a == dbgWatch || a == dbgWatch + 1)) fprintf(stderr, "W %05X=%02X at %04X:%04X\n", a, v, cpu.sr[1], cpu.ip);
    if (pc1640) {
        if (a < 0xA0000) ram[a] = v;
        else if (a < 0xC0000) vga->memWrite(a, v);
        return;
    }
    if (amstrad) {
        if (a < 0x80000) { ram[a] = v; return; }
        if (a >= 0xB8000 && a < 0xBC000) {
            uint32_t o = a - 0xB8000;
            switch (amsMode()) {
                case 2: for (int k = 0; k < 4; k++) amsVram[(o << 2) | k] = v; break;
                case 3:
                    // plane write mask: bit 0 blue (byte 3) .. bit 3 intensity (byte 0)
                    for (int k = 0; k < 4; k++) if (amsPlane & (1 << k)) amsVram[(o << 2) | (3 - k)] = v;
                    break;
                default: amsVram[o] = v; break;
            }
        }
        return;
    }
    if (a < RAM_SIZE) { ram[a] = v; return; }
    if (a >= 0xB8000 && a < 0xC0000) {
        if (!tandy) { cgaRam[a & 0x3FFF] = v; return; }
        if (tandyA0 & 1) return;
        bool wide = (pageReg & 0xC0) == 0xC0;
        int page = (pageReg >> 3) & 7;
        if (wide) page &= 6;
        ram[0x80000 + page * 0x4000 + (a & (wide ? 0x7FFF : 0x3FFF))] = v;
    }
}

// ------------------------------------------------------------------ 8259 PIC

void Pc::irq(int n, bool level) {
    uint8_t bit = uint8_t(1 << n);
    if (level && !(pic.lines & bit)) pic.irr |= bit;        // edge triggered
    if (level) pic.lines |= bit; else pic.lines &= uint8_t(~bit);
}

bool Pc::intr() {
    uint8_t pending = pic.irr & uint8_t(~pic.imr);
    if (!pending) return false;
    for (int i = 0; i < 8; i++) {
        if (pic.isr & (1 << i)) return false;              // a higher priority one is in service
        if (pending & (1 << i)) return true;
    }
    return false;
}

uint8_t Pc::inta() {
    uint8_t pending = pic.irr & uint8_t(~pic.imr);
    for (int i = 0; i < 8; i++) {
        if (pending & (1 << i)) {
            pic.irr &= uint8_t(~(1 << i));
            if (!pic.autoEoi) pic.isr |= uint8_t(1 << i);
            return uint8_t(pic.vector + i);
        }
    }
    return uint8_t(pic.vector + 7);                         // spurious
}

void Pc::picWrite(int port, uint8_t v) {
    if (port == 0) {
        if (v & 0x10) {                                     // ICW1
            pic.icw[0] = v; pic.icwStep = 1;
            pic.imr = 0; pic.isr = 0; pic.irr = 0; pic.readIsr = 0;
            return;
        }
        if (v & 0x08) {                                     // OCW3
            if ((v & 3) == 2) pic.readIsr = 0;
            if ((v & 3) == 3) pic.readIsr = 1;
            return;
        }
        int cmd = v >> 5;                                    // OCW2
        if (cmd == 1 || cmd == 5) {                          // non-specific EOI
            for (int i = 0; i < 8; i++) if (pic.isr & (1 << i)) { pic.isr &= uint8_t(~(1 << i)); break; }
        } else if (cmd == 3 || cmd == 7) {
            pic.isr &= uint8_t(~(1 << (v & 7)));
        }
        return;
    }
    switch (pic.icwStep) {
        case 1:
            pic.vector = v & 0xF8;
            pic.icwStep = (pic.icw[0] & 2) ? ((pic.icw[0] & 1) ? 3 : 0) : 2;
            return;
        case 2:
            pic.icwStep = (pic.icw[0] & 1) ? 3 : 0;
            return;
        case 3:
            pic.autoEoi = (v & 2) ? 1 : 0;
            pic.icwStep = 0;
            return;
        default:
            pic.imr = v;
    }
}

uint8_t Pc::picRead(int port) {
    if (port == 1) return pic.imr;
    return pic.readIsr ? pic.isr : pic.irr;
}

// ------------------------------------------------------------------ 8253 PIT

void Pc::pitSetOut(int ch, bool v) {
    if (pit[ch].out == v) return;
    pit[ch].out = v;
    if (ch == 0) irq(0, v);
}

void Pc::pitWrite(int port, uint8_t v) {
    if (port == 3) {
        int ch = v >> 6;
        if (ch == 3) return;
        PitCh& p = pit[ch];
        int rw = (v >> 4) & 3;
        if (rw == 0) {
            if (!p.latched) { p.latch = p.count; p.latched = true; p.readHigh = false; }
            return;
        }
        p.rw = uint8_t(rw);
        int mode = (v >> 1) & 7;
        if (mode > 5) mode -= 4;
        p.mode = uint8_t(mode);
        p.writeHigh = false; p.readHigh = false; p.latched = false;
        p.counting = false; p.loaded = false;
        pitSetOut(ch, mode != 0);
        return;
    }
    PitCh& p = pit[port];
    bool complete = false;
    if (p.rw == 1) { p.reload = v; complete = true; }
    else if (p.rw == 2) { p.reload = uint16_t(v << 8); complete = true; }
    else {
        if (!p.writeHigh) { p.lowByte = v; p.writeHigh = true; if (p.mode == 0) pitSetOut(port, false); }
        else { p.reload = uint16_t(p.lowByte | (v << 8)); p.writeHigh = false; complete = true; }
    }
    if (!complete) return;
    p.loaded = true;
    if (p.mode == 0 || p.mode == 4 || !p.counting) {
        p.count = p.reload;
        if (p.mode == 3) p.count &= 0xFFFE;
        p.counting = true;
        if (p.mode == 0) pitSetOut(port, false);
        if (p.mode == 2 || p.mode == 3) pitSetOut(port, true);
    }
}

uint8_t Pc::pitRead(int port) {
    if (port == 3) return 0xFF;
    PitCh& p = pit[port];
    uint16_t v = p.latched ? p.latch : p.count;
    uint8_t res;
    if (p.rw == 1) { res = uint8_t(v); p.latched = false; }
    else if (p.rw == 2) { res = uint8_t(v >> 8); p.latched = false; }
    else {
        if (!p.readHigh) { res = uint8_t(v); p.readHigh = true; }
        else { res = uint8_t(v >> 8); p.readHigh = false; p.latched = false; }
    }
    return res;
}

void Pc::pitTick(int ch, int n) {
    PitCh& p = pit[ch];
    if (!p.counting || n <= 0) return;
    if (!p.gate && (p.mode == 0 || p.mode == 2 || p.mode == 3 || p.mode == 4)) {
        if (p.mode == 2 || p.mode == 3) pitSetOut(ch, true);
        return;
    }
    int period = p.reload ? p.reload : 0x10000;
    switch (p.mode) {
        case 0: case 1: case 4: case 5: {
            int c = p.count ? p.count : 0x10000;
            if (n >= c) {
                if (p.mode == 0 || p.mode == 1) pitSetOut(ch, true);
                else { pitSetOut(ch, false); pitSetOut(ch, true); }
                p.count = uint16_t(0x10000 - ((n - c) & 0xFFFF));
            } else p.count = uint16_t(c - n);
            break;
        }
        case 2: {
            int c = p.count ? p.count : 0x10000;
            while (n >= c) {
                n -= c;
                pitSetOut(ch, false);
                pitSetOut(ch, true);
                c = period;
            }
            c -= n;
            p.count = uint16_t(c);
            if (c == 1) pitSetOut(ch, false);
            break;
        }
        case 3: {
            int dec = 2 * n;
            int c = p.count ? p.count : 0x10000;
            while (dec >= c) {
                dec -= c;
                bool high = !p.out;
                pitSetOut(ch, high);
                c = (period & 1) ? (high ? period + 1 : period - 1) : period;
                if (c <= 0) c = 2;
            }
            c -= dec;
            p.count = uint16_t(c);
            break;
        }
    }
}

void Pc::pitRun(int clocks) {
    for (int i = 0; i < 3; i++) pitTick(i, clocks);
}

// ------------------------------------------------------------------ keyboard

void Pc::setKey(int key, bool down) {
    if (key <= 0 || key > 0x1FF) return;
    booting = false;
    if (key >= 0x100) {
        // The separate cursor and editing keys (0x1xx = the keypad key they duplicate).
        // The XT only has the keypad ones; the Tandy keyboard sends its own codes.
        if (tandy) {
            switch (key) {
                case 0x148: key = 0x29; break;   // up
                case 0x150: key = 0x4A; break;   // down
                case 0x14B: key = 0x2B; break;   // left
                case 0x14D: key = 0x4E; break;   // right
                case 0x147: key = 0x58; break;   // home
                case 0x14F: key = 0x4F; break;   // end
                case 0x149: key = 0x49; break;   // page up
                case 0x151: key = 0x51; break;   // page down
                case 0x152: key = 0x55; break;   // insert
                case 0x153: key = 0x53; break;   // delete
                case 0x11C: key = 0x57; break;   // keypad enter
                case 0x157: key = 0x59; break;   // F11
                case 0x158: key = 0x5A; break;   // F12
                default: key &= 0xFF;
            }
        } else {
            if (key == 0x157 || key == 0x158) return;    // no F11/F12 on the XT
            key &= 0xFF;
        }
    } else if (tandy && key == 0x53) key = 0x56;        // keypad . (Del) on the Tandy
    kbQueue.push_back(uint8_t(down ? key : (key | 0x80)));
}

void Pc::kbPoll(int cycles) {
    if (kbResetTimer > 0) {
        kbResetTimer -= cycles;
        if (kbResetTimer <= 0) { kbQueue.clear(); kbQueue.push_back(0xAA); }
    }
    if (kbFull) {
        // Software that never acknowledges through port 61h would block the keyboard
        // for good; let the next key through after about 50 ms, as 86Box does.
        kbFullCycles += cycles;
        if (kbFullCycles > 240000) { kbFull = false; irq(1, false); }
    } else kbFullCycles = 0;
    if (kbDelay > 0) { kbDelay -= cycles; return; }
    if (kbFull || kbQueue.empty()) return;
    if (!tandy && ((portB & 0x80) || !(portB & 0x40))) return;   // held clear, or clock held low
    kbLatch = kbQueue.front();
    kbQueue.erase(kbQueue.begin());
    kbFull = true;
    kbDelay = 3000;
    irq(1, true);
}

void Pc::typeText(const std::string& s) { typeQueue += s; }

void Pc::typeStep() {
    if (!booting && !pendingType.empty()) { typeQueue += pendingType; pendingType.clear(); }
    if (typeQueue.empty()) return;
    if (typeWait > 0) { typeWait--; return; }
    if (kbQueue.size() > 0) return;
    char ch = typeQueue[0];
    typeQueue.erase(0, 1);
    if (ch == '\x01') { typeWait = 30; return; }                // pause
    int sc = scanFor(ch);
    if (sc < 0) return;
    if (sc & 0x100) kbQueue.push_back(0x2A);
    kbQueue.push_back(uint8_t(sc));
    kbQueue.push_back(uint8_t(sc | 0x80));
    if (sc & 0x100) kbQueue.push_back(0xAA);
    typeWait = ch == '\r' ? 8 : 1;
}

// ------------------------------------------------------------------ 8237 DMA

int Pc::dmaTransfer(int ch, uint8_t* buf, int len, bool toMemory) {
    DmaCh& d = dma[ch];
    if (dmaMask & (1 << ch)) return -1;
    int type = (d.mode >> 2) & 3;                            // 0 verify, 1 write memory, 2 read memory
    bool dec = d.mode & 0x20;
    int done = 0;
    while (done < len) {
        uint32_t addr = (uint32_t(d.page) << 16) | d.addr;
        if (type == 1 && toMemory) write(addr, buf[done]);
        else if (type == 2 && !toMemory) buf[done] = read(addr);
        done++;
        d.addr = uint16_t(d.addr + (dec ? -1 : 1));
        if (d.count == 0) {
            dmaStatus |= uint8_t(1 << ch);
            if (d.mode & 0x10) { d.addr = d.baseAddr; d.count = d.baseCount; }
            else { d.count = 0xFFFF; dmaMask |= uint8_t(1 << ch); }
            return done | 0x10000;                           // terminal count
        }
        d.count--;
    }
    return done;
}

// ------------------------------------------------------------------ floppy disks

bool Pc::fdcGeometry(Drive& d) {
    struct G { size_t size; int c, h, s; };
    static const G GEOMS[] = {
        {163840, 40, 1, 8}, {184320, 40, 1, 9}, {327680, 40, 2, 8}, {368640, 40, 2, 9},
        {737280, 80, 2, 9}, {1228800, 80, 2, 15}, {1474560, 80, 2, 18}, {2949120, 80, 2, 36},
    };
    for (auto& g : GEOMS) if (d.data.size() == g.size) { d.cyls = g.c; d.heads = g.h; d.spt = g.s; return true; }
    // Unknown size: trust the boot sector's BPB.
    if (d.data.size() >= 512 && d.data[510] == 0x55 && d.data[511] == 0xAA) {
        int spt = d.data[24] | (d.data[25] << 8), heads = d.data[26] | (d.data[27] << 8);
        if (spt > 0 && spt <= 40 && heads > 0 && heads <= 2) {
            d.spt = spt; d.heads = heads;
            d.cyls = int((d.data.size() / 512 + spt * heads - 1) / (spt * heads));
            return d.cyls <= 84;
        }
    }
    return false;
}

long Pc::sectorOffset(const Drive& d, int c, int h, int s) const {
    if (c < 0 || c >= d.cyls || h < 0 || h >= d.heads || s < 1 || s > d.spt) return -1;
    long off = ((long(c) * d.heads + h) * d.spt + (s - 1)) * 512L;
    if (off + 512 > long(d.data.size())) return -1;
    return off;
}

bool Pc::insertDisk(int n, const uint8_t* data, size_t len, std::string& err) {
    if (n < 0 || n > 1) return false;
    Drive d;
    d.data.assign(data, data + len);
    if (!fdcGeometry(d)) { err = "That doesn't look like a PC floppy disk image"; return false; }
    d.cyl = std::min(drives[n].cyl, d.maxCyl());
    d.pcn = drives[n].pcn;
    drives[n] = std::move(d);
    return true;
}

uint8_t Pc::fdcStatus() const {
    if (fdcResLen) return 0xD0;                               // RQM, DIO, busy
    if (fdcBusy) return 0x10;
    if (fdcCmdPos) return 0x90;
    return 0x80;
}

uint8_t Pc::fdcReadData() {
    if (!fdcResLen) return 0xFF;
    uint8_t v = fdcRes[fdcResPos++];
    if (fdcResPos >= fdcResLen) { fdcResLen = fdcResPos = 0; }
    return v;
}

void Pc::fdcWriteData(uint8_t v) {
    if (fdcResLen || fdcBusy) return;
    if (fdcCmdPos == 0) {
        static const int LEN[32] = {1, 1, 9, 3, 2, 9, 9, 2, 1, 9, 2, 1, 9, 6, 1, 3,
                                    1, 9, 1, 1, 1, 1, 1, 1, 1, 9, 1, 1, 1, 9, 1, 1};
        fdcCmdLen = LEN[v & 0x1F];
    }
    fdcCmd[fdcCmdPos++] = v;
    if (fdcCmdPos >= fdcCmdLen) { fdcCmdPos = 0; fdcExecute(); }
}

void Pc::fdcExecute() {
    lastDiskFrame = frames;
    if (dbgFdc) { fprintf(stderr, "FDC"); for (int i = 0; i < fdcCmdLen; i++) fprintf(stderr, " %02X", fdcCmd[i]); fprintf(stderr, " dor=%02X imr=%02X\n", dor, pic.imr); }
    int op = fdcCmd[0] & 0x1F;
    int drv = fdcCmd[1] & 3, head = (fdcCmd[1] >> 2) & 1;
    if (op != 0x08) fdcSenses = 0;                      // the reset's drive polling is over
    auto result = [&](std::initializer_list<uint8_t> r) {
        fdcResLen = 0; fdcResPos = 0;
        for (uint8_t b : r) fdcRes[fdcResLen++] = b;
    };
    switch (op) {
        case 0x03: return;                                    // SPECIFY
        case 0x04: {                                          // SENSE DRIVE STATUS
            uint8_t st3 = uint8_t((fdcCmd[1] & 7) | 0x20);
            if (drv >= 2 || drives[drv].cyl == 0) st3 |= 0x10;
            if (drv < 2 && drives[drv].heads == 2) st3 |= 0x08;
            result({st3});
            return;
        }
        case 0x07:                                            // RECALIBRATE
            if (drv < 2) { drives[drv].cyl = 0; drives[drv].pcn = 0; }
            fdcSt0 = uint8_t(0x20 | drv | (drv >= 2 ? 0x50 : 0));
            fdcIntPending = true;
            fdcRaise();
            return;
        case 0x0F:                                            // SEEK
            if (drv < 2) {
                Drive& d = drives[drv];
                d.cyl = std::max(0, std::min(d.maxCyl(), d.cyl + (fdcCmd[2] - d.pcn)));
                d.pcn = fdcCmd[2];
            }
            fdcSt0 = uint8_t(0x20 | (head << 2) | drv);
            fdcIntPending = true;
            fdcRaise();
            return;
        case 0x08: {                                          // SENSE INTERRUPT
            if (fdcSenses > 0) {
                int d = 4 - fdcSenses;
                fdcSenses--;
                result({uint8_t(0xC0 | d), uint8_t(d < 2 ? drives[d].pcn : 0)});
            } else if (fdcIntPending) {
                fdcIntPending = false;
                int d = fdcSt0 & 3;
                result({fdcSt0, uint8_t(d < 2 ? drives[d].pcn : 0)});
            } else result({0x80});
            return;
        }
        case 0x0A: {                                          // READ ID
            if (drv >= 2 || drives[drv].data.empty()) { fdcBusy = true; return; }
            result({uint8_t((head << 2) | drv), 0, 0, uint8_t(drives[drv].cyl), uint8_t(head), 1, 2});
            fdcRaise();
            return;
        }
        case 0x02: case 0x05: case 0x06: case 0x09: case 0x0C: {   // READ/WRITE DATA
            if (drv >= 2 || drives[drv].data.empty()) { fdcBusy = true; return; }   // no disk: times out
            Drive& d = drives[drv];
            int c = fdcCmd[2], h = fdcCmd[3], r = fdcCmd[4], n = fdcCmd[5], eot = fdcCmd[6];
            bool mt = fdcCmd[0] & 0x80;
            bool writing = op == 0x05 || op == 0x09;
            uint8_t st0 = uint8_t((head << 2) | drv), st1 = 0, st2 = 0;
            if (op == 0x02) r = 1;
            uint8_t buf[512];
            bool tc = false;
            for (;;) {
                long off = (c == d.cyl && n == 2) ? sectorOffset(d, c, head, r) : -1;
                if (off < 0) { st0 |= 0x40; st1 |= 0x04; if (c != d.cyl) st2 |= 0x10; break; }
                int got;
                if (writing) {
                    got = dmaTransfer(2, buf, 512, false);
                    if (got < 0) { st0 |= 0x40; st1 |= 0x10; break; }    // overrun
                    memcpy(&d.data[off], buf, size_t(got & 0xFFFF));
                    d.dirty = true;
                } else {
                    memcpy(buf, &d.data[off], 512);
                    got = dmaTransfer(2, buf, 512, true);
                    if (got < 0) { st0 |= 0x40; st1 |= 0x10; break; }
                }
                if (got & 0x10000) { tc = true; }
                // Next sector
                if (r >= std::max(eot, d.spt)) {          // lenient: a DPT left at 8 or 9 sectors still reads the whole track
                    if (mt && head == 0 && d.heads > 1) { head = 1; h = 1; r = 1; }
                    else { c++; r = 1; if (!tc) { st0 |= 0x40; st1 |= 0x80; } break; }
                } else r++;
                if (tc) break;
            }
            st0 = uint8_t((st0 & ~0x04) | (head << 2));
            result({st0, st1, st2, uint8_t(c), uint8_t(h), uint8_t(r), uint8_t(n)});
            fdcRaise();
            return;
        }
        case 0x0D: {                                          // FORMAT TRACK
            if (drv >= 2 || drives[drv].data.empty()) { fdcBusy = true; return; }
            Drive& d = drives[drv];
            int sc = fdcCmd[3];
            uint8_t fill = fdcCmd[5];
            for (int i = 0; i < sc; i++) {
                uint8_t id[4];
                if (dmaTransfer(2, id, 4, false) < 0) break;
                long off = sectorOffset(d, id[0], id[1], id[2]);
                if (off >= 0) { memset(&d.data[off], fill, 512); d.dirty = true; }
            }
            result({uint8_t((head << 2) | drv), 0, 0, uint8_t(d.cyl), uint8_t(head), 1, 2});
            fdcRaise();
            return;
        }
        default:
            result({0x80});
            return;
    }
}

// ------------------------------------------------------------------ hard disk

bool Pc::attachHardDisk(const uint8_t* data, size_t len, std::string& err) {
    if (len < 512 * 17 * 4 * 2) { err = "That hard disk image is too small"; return false; }
    hd.assign(data, data + len);
    hdDirty = false;
    hdHeads = 0; hdSpt = 0;
    if (hd[510] == 0x55 && hd[511] == 0xAA) {
        for (int p = 0; p < 4; p++) {
            const uint8_t* e = &hd[0x1BE + p * 16];
            if (e[4] == 0) continue;
            int heads = e[5] + 1, spt = e[6] & 0x3F;
            if (heads >= 1 && spt >= 1) { hdHeads = heads; hdSpt = spt; break; }
        }
    }
    if (!hdHeads) {
        if (len % (4 * 17 * 512) == 0 && len <= 1024L * 4 * 17 * 512) { hdHeads = 4; hdSpt = 17; }
        else { hdHeads = 16; hdSpt = 63; }
    }
    hdCyls = int(std::min<size_t>(1024, len / (size_t(hdHeads) * hdSpt * 512)));
    return true;
}

void Pc::hdInt13() {
    int ah = cpu.r[I8088::AX] >> 8, al = cpu.r[I8088::AX] & 0xFF;
    int dl = cpu.r[I8088::DX] & 0xFF;
    auto finish = [&](int status) {
        hdStatus = uint8_t(status);
        ram[0x474] = uint8_t(status);
        cpu.r[I8088::AX] = uint16_t((status << 8) | (cpu.r[I8088::AX] & 0xFF));
        if (status) cpu.flags |= I8088::CF; else cpu.flags &= uint16_t(~I8088::CF);
    };
    if (hd.empty() || dl != 0x80) {
        if (ah == 0x08) { cpu.r[I8088::DX] = 0; }
        finish(0x01);
        return;
    }
    int cx = cpu.r[I8088::CX];
    int cyl = ((cx >> 8) & 0xFF) | ((cx & 0xC0) << 2);
    int sec = cx & 0x3F;
    int head = cpu.r[I8088::DX] >> 8;
    switch (ah) {
        case 0x00: case 0x09: case 0x0C: case 0x0D: case 0x10: case 0x11: case 0x14: case 0x04: case 0x05:
            finish(0); return;
        case 0x01:
            cpu.r[I8088::AX] = hdStatus; finish(0); cpu.r[I8088::AX] = hdStatus; return;
        case 0x08: {
            int maxCyl = hdCyls - 1;
            cpu.r[I8088::CX] = uint16_t(((maxCyl & 0xFF) << 8) | ((maxCyl >> 2) & 0xC0) | hdSpt);
            cpu.r[I8088::DX] = uint16_t(((hdHeads - 1) << 8) | 1);
            finish(0);
            return;
        }
        case 0x15: {
            long sectors = long(hdCyls) * hdHeads * hdSpt;
            cpu.r[I8088::CX] = uint16_t(sectors >> 16); cpu.r[I8088::DX] = uint16_t(sectors);
            finish(0);
            cpu.r[I8088::AX] = 0x0300;
            return;
        }
        case 0x02: case 0x03: {
            if (sec < 1 || sec > hdSpt || head >= hdHeads || cyl >= hdCyls) { finish(0x04); return; }
            long lba = (long(cyl) * hdHeads + head) * hdSpt + sec - 1;
            uint16_t es = cpu.sr[I8088::ES], bx = cpu.r[I8088::BX];
            int done = 0;
            for (; done < al; done++) {
                long off = (lba + done) * 512;
                if (off + 512 > long(hd.size())) break;
                for (int i = 0; i < 512; i++) {
                    uint32_t addr = ((uint32_t(es) << 4) + uint16_t(bx + done * 512 + i)) & 0xFFFFF;
                    if (ah == 0x02) write(addr, hd[off + i]);
                    else hd[off + i] = read(addr);
                }
            }
            if (ah == 0x03 && done) hdDirty = true;
            finish(done == al ? 0 : 0x04);
            cpu.r[I8088::AX] = uint16_t((cpu.r[I8088::AX] & 0xFF00) | done);
            return;
        }
        default:
            finish(0x01);
    }
}

void Pc::clockInt1a() {
    int ah = cpu.r[I8088::AX] >> 8;
    auto bcd = [](int v) { return uint16_t(((v / 10) << 4) | (v % 10)); };
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    cpu.flags &= uint16_t(~I8088::CF);
    switch (ah) {
        case 0x00:
            cpu.r[I8088::CX] = uint16_t(ram[0x46E] | (ram[0x46F] << 8));
            cpu.r[I8088::DX] = uint16_t(ram[0x46C] | (ram[0x46D] << 8));
            cpu.r[I8088::AX] = uint16_t((cpu.r[I8088::AX] & 0xFF00) | ram[0x470]);
            ram[0x470] = 0;
            break;
        case 0x01:
            ram[0x46C] = uint8_t(cpu.r[I8088::DX]); ram[0x46D] = uint8_t(cpu.r[I8088::DX] >> 8);
            ram[0x46E] = uint8_t(cpu.r[I8088::CX]); ram[0x46F] = uint8_t(cpu.r[I8088::CX] >> 8);
            ram[0x470] = 0;
            break;
        case 0x02:
            cpu.r[I8088::CX] = uint16_t((bcd(t.tm_hour) << 8) | bcd(t.tm_min));
            cpu.r[I8088::DX] = uint16_t(bcd(std::min(t.tm_sec, 59)) << 8);
            break;
        case 0x04: {
            int year = t.tm_year + 1900;
            cpu.r[I8088::CX] = uint16_t((bcd(year / 100) << 8) | bcd(year % 100));
            cpu.r[I8088::DX] = uint16_t((bcd(t.tm_mon + 1) << 8) | bcd(t.tm_mday));
            break;
        }
        case 0x03: case 0x05: break;                      // setting the clock: ignored
        default: cpu.flags |= I8088::CF; break;
    }
}

bool Pc::bootFrom(int drive) {
    const uint8_t* sec = nullptr;
    if (drive == 0 && !drives[0].data.empty()) sec = drives[0].data.data();
    if (drive == 0x80 && hd.size() >= 512) sec = hd.data();
    if (!sec || sec[510] != 0x55 || sec[511] != 0xAA) return false;
    memcpy(&ram[0x7C00], sec, 512);
    cpu.sr[I8088::CS] = 0; cpu.ip = 0x7C00;
    cpu.sr[I8088::DS] = 0; cpu.sr[I8088::ES] = 0;
    cpu.r[I8088::DX] = uint16_t(drive);
    return true;
}

// ------------------------------------------------------------------ I/O ports

uint8_t Pc::in(uint16_t port) {
    if (pc1640) {
        // The OPT bit (37Ah bit 5) reports on the previous read: 0 after a port
        // on the main board with A7 high, else SW9 (A14 low) or SW10 (A14 high)
        // after a port nothing on the board answers, with A7 low.
        uint16_t a = port & 0x3FF;
        bool decoded = a <= 0x0F || a == 0x20 || a == 0x21 || (a >= 0x40 && a <= 0x43) || (a >= 0x60 && a <= 0x6F) ||
                       a == 0x71 || a == 0x73 || (a >= 0x78 && a <= 0x7F) || (a >= 0x378 && a <= 0x37B) ||
                       (a >= 0x3B0 && a <= 0x3DF) || a == 0x3F4 || a == 0x3F5 || a >= 0x3F8;
        bool was = opt;
        if (decoded) { if (port & 0x80) opt = false; }
        else if (!(port & 0x80)) opt = (sw1640 >> ((port & 0x4000) ? 9 : 8)) & 1;
        if (a == 0x37A) return uint8_t(lptCtrl | (was ? 0x20 : 0) | ((sw1640 & 0x60) << 1));
    }
    port &= 0x3FF;
    if (amstrad) {
        bool handled = false;
        uint8_t v = amsIn(port, handled);
        if (handled) return v;
    }
    if (dbgIo && port != 0x3DA && port != 0x61 && port != 0x40 && port != 0x20 && port != 0x21) fprintf(stderr, "IN %03X at %04X:%04X\n", port, cpu.sr[1], cpu.ip);
    if (port < 0x10) {
        int ch = port >> 1;
        if (port < 8) {
            uint16_t v = (port & 1) ? dma[ch].count : dma[ch].addr;
            uint8_t r = dmaFlip ? uint8_t(v >> 8) : uint8_t(v);
            dmaFlip = !dmaFlip;
            return r;
        }
        if (port == 8) { uint8_t s = dmaStatus; dmaStatus &= 0xF0; return s; }
        return 0xFF;
    }
    if (port == 0x20 || port == 0x21) return picRead(port & 1);
    if (port >= 0x40 && port <= 0x43) return pitRead(port & 3);
    if (port == 0x60) {
        uint8_t v = kbLatch;
        if (tandy) { kbFull = false; irq(1, false); }
        return v;
    }
    if (port == 0x61) return portB;
    if (port == 0x62) {
        uint8_t v = (portB & 0x08) ? uint8_t(switches >> 4) : uint8_t(switches & 0x0F);
        if (pit[2].out) v |= 0x20;
        if (tandy) v = uint8_t((pit[2].out ? 0x20 : 0) | 0x00);
        return v;
    }
    if (port >= 0x80 && port <= 0x8F) {
        switch (port) {
            case 0x87: return dma[0].page;
            case 0x83: return dma[1].page;
            case 0x81: return dma[2].page;
            case 0x82: return dma[3].page;
        }
        return 0xFF;
    }
    if (port == 0x201) {
        uint8_t v = 0xF0;
        if (joy & JOY_FIRE) v &= uint8_t(~0x10);
        for (int i = 0; i < 2; i++) if (joyTimer[i] > 0) v |= uint8_t(1 << i);
        return v;
    }
    if (port >= 0x3D0 && port <= 0x3DF) {
        if ((port & 0x0F) == 0x05 || (port & 0x0F) == 0x01 || (port & 0x0F) == 0x03 || (port & 0x0F) == 0x07) {
            int i = crtcIndex;
            if (i >= 12 && i <= 17) return crtc[i];
            return 0xFF;
        }
        if (port == 0x3DA) {
            int line = frameCyc / LINE, x = frameCyc % LINE;
            int rowh = (crtc[9] & 31) + 1;
            int disp = std::max(1, crtc[6] * rowh);
            int vs = crtc[7] * rowh;
            int hdisp = crtc[0] ? LINE * crtc[1] / (crtc[0] + 1) : 213;
            bool active = line < disp && x < hdisp;
            bool vr = line >= vs && line < vs + 16;
            return uint8_t(0xF0 | (active ? 0 : 1) | (vr ? 8 : 0) | 0x06);
        }
        return 0xFF;
    }
    if (tandy && port == 0xA0) return tandyA0;
    // the printer port (the Tandy's own, a parallel card on the others), with the printer on it
    if (port == 0x378) return lptData;
    if (port == 0x379) return 0xDF;                                 // not busy, selected, paper, no error
    if (port == 0x37A) return uint8_t(lptCtrl | 0xE0);
    if (port == 0x3F4) return fdcStatus();
    if (port == 0x3F5) return fdcReadData();
    if (port >= 0x3F8) return uartRead(port & 7);
    if (port >= 0x2F8 && port < 0x300 && serial.enabled) { uint8_t v = com2.read(port & 7); updateCom2(); return v; }
    if (port == 0x3F7) return 0x00;
    if (port == 0xEE) return hd.empty() ? 0 : 1;
    return 0xFF;
}

void Pc::out(uint16_t port, uint8_t v) {
    port &= 0x3FF;
    if (amstrad && amsOut(port, v)) return;
    if (dbgIo && port != 0x20) fprintf(stderr, "OUT %03X,%02X at %04X:%04X\n", port, v, cpu.sr[1], cpu.ip);
    if (port >= 0x3F8) { uartWrite(port & 7, v); return; }
    if (port >= 0x2F8 && port < 0x300 && serial.enabled) { com2.write(port & 7, v); updateCom2(); return; }
    if (port < 0x10) {
        int ch = port >> 1;
        if (port < 8) {
            DmaCh& d = dma[ch];
            uint16_t& reg = (port & 1) ? d.count : d.addr;
            uint16_t& base = (port & 1) ? d.baseCount : d.baseAddr;
            if (!dmaFlip) reg = uint16_t((reg & 0xFF00) | v); else reg = uint16_t((reg & 0x00FF) | (v << 8));
            base = reg;
            dmaFlip = !dmaFlip;
            return;
        }
        switch (port) {
            case 0x08: dmaCmd = v; break;
            case 0x0A: if (v & 4) dmaMask |= uint8_t(1 << (v & 3)); else dmaMask &= uint8_t(~(1 << (v & 3))); break;
            case 0x0B: dma[v & 3].mode = v; break;
            case 0x0C: dmaFlip = false; break;
            case 0x0D: dmaFlip = false; dmaMask = 0x0F; dmaStatus = 0; dmaCmd = 0; break;
            case 0x0E: dmaMask = 0; break;
            case 0x0F: dmaMask = v & 0x0F; break;
        }
        return;
    }
    if (port == 0x20 || port == 0x21) { picWrite(port & 1, v); return; }
    if (port >= 0x40 && port <= 0x43) { pitWrite(port & 3, v); return; }
    if (port == 0x61) {
        uint8_t old = portB;
        portB = v;
        pit[2].gate = v & 1;
        if (!(v & 1) && (pit[2].mode == 2 || pit[2].mode == 3)) pitSetOut(2, true);
        if (!tandy) {
            if ((v & 0x80) && !(old & 0x80)) { kbFull = false; kbLatch = 0; irq(1, false); }
            if ((v & 0x40) && !(old & 0x40)) kbResetTimer = 2000;   // clock released after a reset pulse
        } else if (v & 0x80) { kbFull = false; irq(1, false); }
        return;
    }
    if (port >= 0x80 && port <= 0x8F) {
        switch (port) {
            case 0x87: dma[0].page = v & 0x0F; break;
            case 0x83: dma[1].page = v & 0x0F; break;
            case 0x81: dma[2].page = v & 0x0F; break;
            case 0x82: dma[3].page = v & 0x0F; break;
        }
        return;
    }
    if (tandy && port >= 0xC0 && port <= 0xC7) { psgWrite(v); return; }
    if (port == 0x201) {
        // Start the joystick one-shots: about 24 us + position.
        auto t = [&](bool lo, bool hi) { return lo ? 120 : hi ? 5200 : 2700; };
        joyTimer[0] = t(joy & JOY_LEFT, joy & JOY_RIGHT);
        joyTimer[1] = t(joy & JOY_UP, joy & JOY_DOWN);
        return;
    }
    if (port >= 0x3D0 && port <= 0x3DF) {
        int p = port & 0x0F;
        if (p == 0x04 || p == 0x00 || p == 0x02 || p == 0x06) { crtcIndex = v & 0x1F; return; }
        if (p == 0x05 || p == 0x01 || p == 0x03 || p == 0x07) { if (crtcIndex < 18) crtc[crtcIndex] = v; return; }
        if (p == 0x08) { cgaMode = v; return; }
        if (p == 0x09) { cgaColor = v; return; }
        if (tandy && p == 0x0A) { vaIndex = v & 0x1F; return; }
        if (tandy && p == 0x0E) {
            if (vaIndex == 0x01) vaPaletteMask = v & 0x0F;
            else if (vaIndex == 0x02) vaBorder = v & 0x0F;
            else if (vaIndex == 0x03) vaMode = v;
            else if (vaIndex >= 0x10) vaPalette[vaIndex & 0x0F] = v & 0x0F;
            return;
        }
        if (tandy && p == 0x0F) { pageReg = v; return; }
        return;
    }
    if (port == 0x3F2 && dbgFdc) { fprintf(stderr, "DOR %02X at %04X:%04X stack", v, cpu.sr[1], cpu.ip); for (int i = 0; i < 12; i++) fprintf(stderr, " %04X", read(cpu.linear(I8088::SS, uint16_t(cpu.r[I8088::SP] + i * 2))) | (read(cpu.linear(I8088::SS, uint16_t(cpu.r[I8088::SP] + i * 2 + 1))) << 8)); fprintf(stderr, "\n"); }
    if (tandy && port == 0xA0) { tandyA0 = v; return; }
    if (port == 0x378) { lptData = v; return; }
    if (port == 0x37A) { lptControl(v); return; }
    if (port == 0x3F2 && dbgTrace && v == 0x18 && !dbgDumped) {
        dbgDumped = true;
        uint32_t last = 0;
        for (int i = 0; i < 4096; i++) { uint32_t e = dbgRing[(dbgPos + i) & 4095]; if (e != last) fprintf(stderr, "T %04X:%04X\n", e >> 16, e & 0xFFFF); last = e; }
    }
    if (port == 0x3F2) {
        uint8_t old = dor;
        dor = v;
        if (!(v & 0x04)) {
            fdcCmdPos = fdcResLen = fdcResPos = 0; fdcBusy = false; fdcIntPending = false;
        } else if (!(old & 0x04)) {
            fdcSenses = 4;
            fdcRaise();
        }
        return;
    }
    if (port == 0x3F5) { fdcWriteData(v); return; }
    if (port == 0xED && hdRomMapped) { clockInt1a(); return; }
    if (port == 0xEE && hdRomMapped) { hdInt13(); return; }
    if (port == 0xEF && hdRomMapped && !hd.empty()) {
        if (hdOnly || !bootFrom(0)) bootFrom(0x80);
        return;
    }
}

// ------------------------------------------------------------------ Tandy sound (SN76496)

void Pc::psgWrite(uint8_t v) {
    if (v & 0x80) {
        psg.latch = (v >> 4) & 7;
        int ch = psg.latch >> 1;
        if (psg.latch & 1) psg.vol[ch] = v & 0x0F;
        else if (ch == 3) { psg.period[3] = v & 7; psg.lfsr = 0x4000; }
        else psg.period[ch] = uint16_t((psg.period[ch] & 0x3F0) | (v & 0x0F));
    } else {
        int ch = psg.latch >> 1;
        if (psg.latch & 1) psg.vol[ch] = v & 0x0F;
        else if (ch == 3) { psg.period[3] = v & 7; psg.lfsr = 0x4000; }
        else psg.period[ch] = uint16_t((psg.period[ch] & 0x0F) | ((v & 0x3F) << 4));
    }
}

double Pc::psgSample() {
    static const double VOL[16] = {1.0, 0.794, 0.631, 0.501, 0.398, 0.316, 0.251, 0.2, 0.158, 0.126, 0.1, 0.079, 0.063, 0.05, 0.04, 0.0};
    const double clk = 3579545.0 / 16.0 / SAMPLE_RATE;          // tone counter steps per sample
    double s = 0;
    for (int ch = 0; ch < 3; ch++) {
        int p = psg.period[ch] ? psg.period[ch] : 0x400;
        if (p < 2) { s += VOL[psg.vol[ch]] * 0.5; continue; }   // ultrasonic: DC
        psg.phase[ch] += clk / p;
        while (psg.phase[ch] >= 1.0) { psg.phase[ch] -= 1.0; psg.out[ch] = !psg.out[ch]; }
        s += psg.out[ch] ? VOL[psg.vol[ch]] : -VOL[psg.vol[ch]];
    }
    int np = psg.period[3] & 3;
    double nper = np == 3 ? (psg.period[2] ? psg.period[2] : 0x400) : (0x10 << np);
    psg.phase[3] += clk / nper;
    while (psg.phase[3] >= 1.0) {
        psg.phase[3] -= 1.0;
        psg.out[3] = !psg.out[3];
        if (psg.out[3]) {
            bool fb = (psg.period[3] & 4) ? ((psg.lfsr ^ (psg.lfsr >> 1)) & 1) : (psg.lfsr & 1);
            psg.lfsr = uint16_t((psg.lfsr >> 1) | (fb ? 0x4000 : 0));
        }
    }
    s += (psg.lfsr & 1) ? VOL[psg.vol[3]] : -VOL[psg.vol[3]];
    return s * 0.25;
}

// ------------------------------------------------------------------ video

uint32_t Pc::borderColour() const {
    if (amstrad) return palette[(amsMode() == 3 ? amsBorder : cgaColor) & 15];
    if (tandy && (vaMode & 0x04)) return palette[vaBorder & 15];
    if ((cgaMode & 0x12) == 0x12) return palette[0];
    return palette[cgaColor & 15];
}

void Pc::renderLine(int y) {
    if (vga) return;                                    // the EGA draws its own lines
    if (amstrad) { amsRenderLine(y); return; }
    int fy = BORDER_Y + y;
    if (fy >= H) return;
    uint32_t* out = fb + fy * W;
    int rowh = (crtc[9] & 31) + 1;
    int cols = crtc[1];
    uint16_t start = uint16_t((crtc[12] << 8) | crtc[13]);
    int row = y / rowh, sl = y % rowh;
    uint16_t ma = uint16_t(start + row * cols);
    uint32_t border = borderColour();
    for (int x = 0; x < BORDER_X; x++) { out[x] = border; out[W - 1 - x] = border; }
    uint32_t* px = out + BORDER_X;
    if (!(cgaMode & 0x08) || cols <= 0 || cols > 100) { for (int x = 0; x < 640; x++) px[x] = palette[0]; return; }
    uint8_t mask = tandy ? (vaPaletteMask & 15) : 15;
    auto pal = [&](int i) -> uint32_t { return palette[tandy ? (vaPalette[i & mask] & 15) : (i & 15)]; };
    auto gfxByte = [&](uint16_t m, int k, int banks) -> uint8_t {
        return *vram(((uint32_t(m) * 2 + k) & 0x1FFF) + uint32_t(sl % banks) * 0x2000);
    };
    int x0 = 0;
    auto put = [&](uint32_t col, int n) { for (int i = 0; i < n && x0 < 640; i++) px[x0++] = col; };
    bool t16 = tandy && (vaMode & 0x10), t4 = tandy && !(vaMode & 0x10) && (vaMode & 0x08);
    if (t16 && (cgaMode & 0x01)) {
        // Tandy 320x200, 16 colours: 2 bytes (4 pixels) per clock, 4 banks of 8K
        for (int c = 0; c < cols; c++) {
            uint16_t m = uint16_t(ma + c);
            for (int k = 0; k < 2; k++) {
                uint8_t b = gfxByte(m, k, 4);
                put(pal(b >> 4), 2); put(pal(b & 15), 2);
            }
        }
    } else if (t16) {
        // Tandy 160x200, 16 colours
        for (int c = 0; c < cols; c++) {
            uint16_t m = uint16_t(ma + c);
            for (int k = 0; k < 2; k++) {
                uint8_t b = gfxByte(m, k, 4);
                put(pal(b >> 4), 4); put(pal(b & 15), 4);
            }
        }
    } else if (t4) {
        // Tandy 640x200, 4 colours: the first byte holds bit 0 of 8 pixels, the second bit 1
        for (int c = 0; c < cols; c++) {
            uint16_t m = uint16_t(ma + c);
            uint8_t b0 = gfxByte(m, 0, 4), b1 = gfxByte(m, 1, 4);
            for (int i = 7; i >= 0; i--) put(pal(((b0 >> i) & 1) | (((b1 >> i) & 1) << 1)), 1);
        }
    } else if ((cgaMode & 0x01) || !(cgaMode & 0x02)) {
        // Text, 80 (8 pixels a character) or 40 columns (16)
        int cw = (cgaMode & 0x01) ? 1 : 2;
        bool blinkOn = (frames >> 4) & 1;
        uint16_t cursor = uint16_t((crtc[14] << 8) | crtc[15]);
        int cs = crtc[10] & 0x1F, ce = crtc[11] & 0x1F;
        bool cursorOn = (crtc[10] & 0x60) != 0x20 && ((frames >> 3) & 1);
        for (int c = 0; c < cols && x0 < 640; c++) {
            uint16_t a = uint16_t(ma + c);
            const uint8_t* cell = vram((uint32_t(a) * 2) & 0x3FFF);
            uint8_t ch = cell[0], at = *vram((uint32_t(a) * 2 + 1) & 0x3FFF);
            int fg = at & 15, bg = at >> 4;
            if (cgaMode & 0x20) {
                bg &= 7;
                if ((at & 0x80) && !blinkOn) fg = bg;
            }
            uint8_t bits = font[ch * 8 + (sl & 7)];
            if (cursorOn && a == cursor && sl >= cs && sl <= ce) bits = 0xFF;
            uint32_t f = pal(fg), b = pal(bg);
            for (int i = 7; i >= 0; i--) put((bits >> i) & 1 ? f : b, cw);
        }
    } else if (!(cgaMode & 0x10)) {
        // 320x200, 4 colours
        int p[4];
        p[0] = cgaColor & 15;
        int inten = (cgaColor & 0x10) ? 8 : 0;
        if (cgaMode & 0x04) { p[1] = 3 | inten; p[2] = 4 | inten; p[3] = 7 | inten; }
        else if (cgaColor & 0x20) { p[1] = 3 | inten; p[2] = 5 | inten; p[3] = 7 | inten; }
        else { p[1] = 2 | inten; p[2] = 4 | inten; p[3] = 6 | inten; }
        uint32_t cl[4] = {pal(p[0]), pal(p[1]), pal(p[2]), pal(p[3])};
        for (int c = 0; c < cols; c++) {
            uint16_t m = uint16_t(ma + c);
            for (int k = 0; k < 2; k++) {
                uint8_t b = gfxByte(m, k, 2);
                for (int i = 6; i >= 0; i -= 2) put(cl[(b >> i) & 3], 2);
            }
        }
    } else {
        // 640x200, 2 colours
        uint32_t f = pal(cgaColor & 15), b = palette[0];
        for (int c = 0; c < cols; c++) {
            uint16_t m = uint16_t(ma + c);
            for (int k = 0; k < 2; k++) {
                uint8_t v = gfxByte(m, k, 2);
                for (int i = 7; i >= 0; i--) put((v >> i) & 1 ? f : b, 1);
            }
        }
    }
    while (x0 < 640) px[x0++] = border;
}

// ------------------------------------------------------------------ frame

void Pc::soundRun(int cycles) {
    double lvl = ((portB & 0x02) && pit[2].out) ? 1.0 : 0.0;
    levelAcc += lvl * cycles;
    sampleAcc += cycles;
    while (sampleAcc >= CYCLES_PER_SAMPLE) {
        double over = sampleAcc - CYCLES_PER_SAMPLE;
        double avg = (levelAcc - lvl * over) / CYCLES_PER_SAMPLE;
        levelAcc = lvl * over;
        sampleAcc = over;
        double x = avg * 0.6;
        if (tandy) x += psgSample();
        dcOut = x - dcIn + 0.995 * dcOut;
        dcIn = x;
        if (audioOut && audioN < audioMax) {
            double s = dcOut * 14000;
            audioOut[audioN++] = int16_t(std::max(-32000.0, std::min(32000.0, s)));
        }
    }
}

void Pc::runCycles(int c) {
    pitFrac += c;
    if (pitFrac >= PIT_DIV) { pitRun(pitFrac / PIT_DIV); pitFrac %= PIT_DIV; }
    soundRun(c);
    kbPoll(c);
    uartTick(c);
    if (serial.enabled) { com2.tick(c); updateCom2(); }
    if (fdcIrqDelay > 0) {
        fdcIrqDelay -= c;
        if (fdcIrqDelay <= 0 && (dor & 0x08)) { irq(6, true); irq(6, false); if (dbgFdc) fprintf(stderr, "IRQ6 irr=%02X isr=%02X imr=%02X if=%d\n", pic.irr, pic.isr, pic.imr, (cpu.flags >> 9) & 1); }
    }
    for (auto& t : joyTimer) if (t > 0) t -= c;
    if (amstrad) rtcTick(c);
    frameCyc += c;
    if (vga) {
        // the EGA's scanlines, spread over the bus's frame
        int target = int(int64_t(frameCyc) * vga->totalLines / FRAME);
        while (vgaLine < target && vgaLine < vga->totalLines) { vga->beamLine = vgaLine; vga->renderLine(vgaLine); vgaLine++; }
    }
    while (lineDone < LINES && frameCyc >= (lineDone + 1) * LINE) {
        int rowh = (crtc[9] & 31) + 1;
        int disp = crtc[6] * rowh;
        if (lineDone < disp && lineDone < 200 + BORDER_Y - 4) renderLine(lineDone);
        else if (lineDone < H - BORDER_Y * 2) {
            uint32_t border = borderColour();
            uint32_t* o = fb + (BORDER_Y + lineDone) * W;
            if (BORDER_Y + lineDone < H) for (int x = 0; x < W; x++) o[x] = border;
        }
        lineDone++;
    }
}

int Pc::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    // While the floppy is being read, run several frames' worth at once.
    for (int k = 0; k < 15 && turbo(); k++) {
        audioOut = nullptr;
        runOneFrame();
    }
    audioOut = audio; audioN = 0; audioMax = maxSamples;
    runOneFrame();
    if (vga) {
        // sized as the host was told; it learns the new size next frame
        int w = std::min(curW, vga->outW), h = std::min(curH, vga->outH);
        for (int y = 0; y < curH; y++) {
            uint32_t* dst = pixels + size_t(y) * curW;
            if (y < h) {
                memcpy(dst, &vga->fb[size_t(y) * vga->outW], size_t(w) * 4);
                if (w < curW) std::fill(dst + w, dst + curW, 0xFF000000u);
            } else std::fill(dst, dst + curW, 0xFF000000u);
        }
        curW = vga->outW; curH = vga->outH; curAspect = vga->aspect;
    } else memcpy(pixels, fb, sizeof fb);
    audioOut = nullptr;
    return audioN;
}

void Pc::runOneFrame() {
    typeStep();
    if (vga) { vga->beginFrame(); vgaLine = 0; }
    if (amstrad && joy != amsJoy) {
        // the joystick socket on the keyboard: Fire 2 77h, Fire 1 78h, right 79h, left 7Ah, down 7Bh, up 7Ch
        static const uint8_t bitsFor[5][2] = {{JOY_FIRE, 0x78}, {JOY_RIGHT, 0x79}, {JOY_LEFT, 0x7A}, {JOY_DOWN, 0x7B}, {JOY_UP, 0x7C}};
        for (auto& b : bitsFor) {
            bool now = joy & b[0], was = amsJoy & b[0];
            if (now != was) kbQueue.push_back(uint8_t(now ? b[1] : (b[1] | 0x80)));
        }
        amsJoy = joy;
    }
    // ... until something has been waiting for a key for a second (the DOS prompt, a game's title).
    if (booting) {
        keyWaits = keyPolled ? keyWaits + 1 : 0;
        keyPolled = false;
        if (keyWaits >= 60 || frames > 60 * 60) booting = false;
    }
    while (frameCyc < FRAME) {
        if (booting) {
            if (cpu.ip == (ram[0x58] | (ram[0x59] << 8)) && cpu.sr[I8088::CS] == (ram[0x5A] | (ram[0x5B] << 8)))
                keyPolled = true;
            // INT 18h: no boot disk, so ROM BASIC (or the "no system" message) is next
            if (frames > 10 && cpu.ip == (ram[0x60] | (ram[0x61] << 8)) && cpu.sr[I8088::CS] == (ram[0x62] | (ram[0x63] << 8)))
                booting = false;
        }
        if (dbgTrace) dbgRing[dbgPos++ & 4095] = (uint32_t(cpu.sr[I8088::CS]) << 16) | cpu.ip;
        if (dbgBreak && cpu.ip == (dbgBreak & 0xFFFF) && cpu.sr[I8088::CS] == (dbgBreak >> 16))
            fprintf(stderr, "BRK %04X:%04X AX=%04X BX=%04X CX=%04X DX=%04X SI=%04X DI=%04X DS=%04X ES=%04X SS=%04X SP=%04X\n", cpu.sr[1], cpu.ip, cpu.r[0], cpu.r[3], cpu.r[1], cpu.r[2], cpu.r[6], cpu.r[7], cpu.sr[3], cpu.sr[0], cpu.sr[2], cpu.r[4]);
        int c = cpu.step();
        if (cpuHz != CLOCK) {
            busFrac += int64_t(c) * CLOCK;
            c = int(busFrac / cpuHz);
            busFrac -= int64_t(c) * cpuHz;
            if (c == 0) continue;
        }
        runCycles(c);
    }
    frameCyc -= FRAME;
    lineDone = 0;
    if (vga) while (vgaLine < vga->totalLines) { vga->beamLine = vgaLine; vga->renderLine(vgaLine); vgaLine++; }
    // Top and bottom border
    uint32_t border = borderColour();
    if (!(cgaMode & 0x08)) border = palette[0];
    for (int y = 0; y < BORDER_Y; y++) for (int x = 0; x < W; x++) { fb[y * W + x] = border; fb[(H - 1 - y) * W + x] = border; }
    int rowh = (crtc[9] & 31) + 1;
    int disp = std::min(200, crtc[6] * rowh);
    for (int y = BORDER_Y + disp; y < H - BORDER_Y; y++) for (int x = 0; x < W; x++) fb[y * W + x] = border;
    frames++;
}

// ------------------------------------------------------------------ loading

bool Pc::bootableFloppy(const std::vector<uint8_t>& img) {
    if (img.size() < 512) return false;
    std::vector<pcdisk::File> files;
    if (!pcdisk::listFiles(img, files, false)) return true;            // not DOS: a booter
    for (auto& f : files) {
        if (f.path == "IO.SYS" || f.path == "IBMBIO.COM" || f.path == "KERNEL.SYS" || f.path == "MSDOS.SYS" ||
            f.path == "IBMDOS.COM" || f.path == "IBMIO.COM" || f.path == "DRBIOS.SYS")
            return true;
    }
    // A DOS disk without a system: its boot sector only says so. Anything else
    // in the boot sector is the game's own loader.
    std::string bs(reinterpret_cast<const char*>(img.data()), 512);
    for (auto& s : {"Non-System", "Non-system", "non-system", "NON-SYSTEM", "No system", "Missing operating",
                    "Disk Boot failure", "Not a bootable", "not bootable", "Invalid system", "No ROM BASIC",
                    "Remove disk", "Replace the disk", "Disk error", "Disk I/O error",
                    "IO      SYS", "IBMBIO  COM", "KERNEL  SYS", "MSDOS   SYS", "IBMDOS  COM"})
        if (bs.find(s) != std::string::npos) return false;
    return img[510] != 0x55 || img[511] != 0xAA ? false : true;
}

bool Pc::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    bool floppy = ext == "img" || ext == "ima" || ext == "dsk" || ext == "vfd" || ext == "flp" || ext == "360" || ext == "720";
    if ((floppy && len > 2949120) || ext == "hdd" || ext == "vhd" || ext == "hdf") {
        if (!attachHardDisk(data, len, err)) return false;
        if (autoStart) {
            drives[0] = Drive(); drives[1] = Drive(); gameDrive = 0;
            pendingType.clear();
            hdOnly = false;
            powerOn();
        }
        return true;
    }
    if (!floppy) {
        err = "Kilobyte can't open ." + ext + " files on the PC";
        return false;
    }
    Drive d;
    d.data.assign(data, data + len);
    if (!fdcGeometry(d)) { err = "That doesn't look like a PC floppy disk image"; return false; }
    if (!autoStart) {
        // Changing disks: the game's drive.
        return insertDisk(gameDrive, data, len, err);
    }
    bool bootable = bootableFloppy(d.data);
    bool hdBoots = hd.size() >= 512 && hd[510] == 0x55 && hd[511] == 0xAA;
    drives[1] = Drive();
    pendingType.clear();
    hdOnly = false;
    if (bootable || (!hdBoots && freedos.empty())) {
        insertDisk(0, data, len, err);
        gameDrive = 0;
    } else if (hdBoots) {
        // DOS from the hard disk, the game in A:
        insertDisk(0, data, len, err);
        gameDrive = 0;
        // Our boot hook would try A: first; it isn't bootable, so start from C: instead.
        hdOnly = true;
        pendingType = "A:\rDIR /W\r";
    } else {
        // DOS from the FreeDOS floppy in A:, the game in B:
        insertDisk(0, freedos.data(), freedos.size(), err);
        insertDisk(1, data, len, err);
        gameDrive = 1;
        pendingType = "B:\rDIR /W\r";
    }
    powerOn();
    return true;
}

// ------------------------------------------------------------------ options, state

void Pc::setOption(int id, int value) {
    if (id == OPT_FAST_LOAD) fastDisk = value != 0;
    if (id == OPT_CPU_KHZ) { cpuHz = value >= 4800 ? int64_t(value) * 1000 : amstrad ? CLOCK_1512 : CLOCK; busFrac = 0; }
    if (id == OPT_MODEL && !amstrad) {
        bool t = value == MODEL_TANDY;
        if (t != tandy) { tandy = t; powerOn(); }
    }
}

int Pc::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return tandy ? MODEL_TANDY : MODEL_XT;
        case OPT_CPU_KHZ: return int(cpuHz / 1000);
        case OPT_DISK_LOADED: return drives[gameDrive].data.empty() ? 0 : 1;
        case OPT_DISK_MODIFIED: return drives[gameDrive].dirty ? 1 : 0;
        case OPT_HD_MODIFIED: return hdDirty ? 1 : 0;
        case OPT_DRIVE_BUSY: return (dor & 0x30) ? 1 : 0;
        default: return 0;
    }
}

std::vector<uint8_t> Pc::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(amstrad ? MACHINE_PC1512 : MACHINE_PC);
    w.u8(tandy);
    for (auto x : cpu.r) w.u16(x);
    for (auto x : cpu.sr) w.u16(x);
    w.u16(cpu.ip); w.u16(cpu.flags); w.u8(cpu.halted);
    w.bytes(ram, sizeof ram);
    w.bytes(cgaRam, sizeof cgaRam);
    w.bytes(reinterpret_cast<const uint8_t*>(&pic), sizeof pic);
    w.bytes(reinterpret_cast<const uint8_t*>(pit), sizeof pit);
    w.bytes(reinterpret_cast<const uint8_t*>(dma), sizeof dma);
    w.u8(dmaFlip); w.u8(dmaMask); w.u8(dmaStatus); w.u8(dmaCmd);
    w.u8(portB); w.u8(kbLatch); w.u8(kbFull);
    w.u8(dor); w.u8(uint8_t(drives[0].cyl)); w.u8(uint8_t(drives[1].cyl));
    w.u8(crtcIndex); w.bytes(crtc, sizeof crtc); w.u8(cgaMode); w.u8(cgaColor);
    w.u8(vaIndex); w.u8(vaPaletteMask); w.u8(vaBorder); w.u8(vaMode); w.bytes(vaPalette, 16); w.u8(pageReg);
    w.bytes(reinterpret_cast<const uint8_t*>(&psg), sizeof psg);
    w.u32(uint32_t(frameCyc));
    w.u8(tandyA0);
    w.u8(uint8_t(gameDrive)); w.u8(hdOnly);
    w.bytes(reinterpret_cast<const uint8_t*>(&uart), sizeof uart);
    if (amstrad) {
        w.bytes(amsVram, sizeof amsVram);
        w.u8(amsPlane); w.u8(amsRdsel); w.u8(amsBorder); w.u8(status1); w.u8(status2);
        w.u8(amsMouseX); w.u8(amsMouseY); w.u8(rtcIndex); w.bytes(rtcRam, sizeof rtcRam);
    }
    if (vga) {
        std::vector<uint8_t> blob;
        StateIO io(blob);
        vga->serialize(io);
        w.u32(uint32_t(blob.size()));
        w.bytes(blob.data(), blob.size());
    }
    return w.v;
}

bool Pc::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != (amstrad ? MACHINE_PC1512 : MACHINE_PC)) return false;
    bool t = r.u8();
    if (t != tandy) { tandy = t; bios = tandy ? biosTandy : biosXt; }
    for (auto& x : cpu.r) x = r.u16();
    for (auto& x : cpu.sr) x = r.u16();
    cpu.ip = r.u16(); cpu.flags = r.u16(); cpu.halted = r.u8();
    r.bytes(ram, sizeof ram);
    r.bytes(cgaRam, sizeof cgaRam);
    r.bytes(reinterpret_cast<uint8_t*>(&pic), sizeof pic);
    r.bytes(reinterpret_cast<uint8_t*>(pit), sizeof pit);
    r.bytes(reinterpret_cast<uint8_t*>(dma), sizeof dma);
    dmaFlip = r.u8(); dmaMask = r.u8(); dmaStatus = r.u8(); dmaCmd = r.u8();
    portB = r.u8(); kbLatch = r.u8(); kbFull = r.u8();
    dor = r.u8(); drives[0].cyl = r.u8(); drives[1].cyl = r.u8();
    crtcIndex = r.u8(); r.bytes(crtc, sizeof crtc); cgaMode = r.u8(); cgaColor = r.u8();
    vaIndex = r.u8(); vaPaletteMask = r.u8(); vaBorder = r.u8(); vaMode = r.u8(); r.bytes(vaPalette, 16); pageReg = r.u8();
    r.bytes(reinterpret_cast<uint8_t*>(&psg), sizeof psg);
    frameCyc = int(r.u32());
    tandyA0 = r.u8();
    int gd = r.u8();
    hdOnly = r.u8();
    // Older saves end here, before the serial port was added.
    if (r.i + sizeof uart <= r.n) r.bytes(reinterpret_cast<uint8_t*>(&uart), sizeof uart);
    else uart = Uart{};
    if (amstrad) {
        r.bytes(amsVram, sizeof amsVram);
        amsPlane = r.u8(); amsRdsel = r.u8(); amsBorder = r.u8(); status1 = r.u8(); status2 = r.u8();
        amsMouseX = r.u8(); amsMouseY = r.u8(); rtcIndex = r.u8(); r.bytes(rtcRam, sizeof rtcRam);
    }
    if (vga) {
        uint32_t n = r.u32();
        if (r.i + n <= r.n) {
            StateIO io(r.p + r.i, n);
            vga->serialize(io);
            r.i += n;
        }
    }
    uart.lsr = 0x60;
    mouseQueue.clear(); mouseResetTimer = 0; uartRxTimer = 0;
    // On resuming, the game disk goes back in first: if FreeDOS was in A: and
    // the game in B:, put them back that way.
    if (gd == 1 && drives[1].data.empty() && !drives[0].data.empty() && !freedos.empty()) {
        drives[1] = drives[0];
        std::string err;
        insertDisk(0, freedos.data(), freedos.size(), err);
    }
    gameDrive = gd;
    lineDone = std::min(LINES, frameCyc / LINE);
    kbQueue.clear();
    fdcCmdPos = fdcResLen = fdcResPos = 0; fdcBusy = false;
    hdRomMapped = true;
    return r.ok;
}

// ------------------------------------------------------------------ 8250 UART + serial mouse

namespace {
// One 7N1 byte at 1200 baud, which is what a Microsoft mouse always sends.
constexpr int MOUSE_BYTE = Pc::CLOCK * 9 / 1200;
}

void Pc::setMouse(int dx, int dy, int buttons) {
    if (amstrad) {
        // the counters at 78h (X) and 7Ah (Y, counting up as the mouse goes up);
        // the buttons come through the keyboard as codes 7Eh (left) and 7Dh (right)
        amsMouseX = uint8_t(amsMouseX + dx);
        amsMouseY = uint8_t(amsMouseY - dy);
        int changed = (buttons ^ amsButtons) & 3;
        if (changed & 1) kbQueue.push_back(uint8_t((buttons & 1) ? 0x7E : 0xFE));
        if (changed & 2) kbQueue.push_back(uint8_t((buttons & 2) ? 0x7D : 0xFD));
        amsButtons = buttons & 3;
        return;
    }
    mouseDx += dx;
    mouseDy += dy;
    mouseButtons = buttons & 3;
}

void Pc::updateCom2() {
    bool l = com2.irq();
    if (l != com2Irq) { com2Irq = l; irq(3, l); }
}

void Pc::uartIrq() {
    bool line = (uart.ier & 1 && uart.lsr & 1) || (uart.ier & 2 && uart.thrPending) ||
                (uart.ier & 4 && uart.lsr & 0x1E) || (uart.ier & 8 && uart.msr & 0x0F);
    line = line && (uart.mcr & 0x08);            // OUT2 gates the interrupt onto the bus
    irq(4, line);
    // An 8259 request has to be held until it's acknowledged: one the UART
    // withdraws (its cause read and cleared) never arrives.
    if (!line) pic.irr &= uint8_t(~0x10);
}

uint8_t Pc::uartRead(int reg) {
    bool dlab = uart.lcr & 0x80;
    uint8_t v = 0xFF;
    switch (reg) {
        case 0:
            if (dlab) return uart.dll;
            v = uart.rbr;
            uart.lsr &= uint8_t(~1);
            break;
        case 1: return dlab ? uart.dlm : uart.ier & 0x0F;
        case 2:
            if (uart.ier & 4 && uart.lsr & 0x1E) v = 0x06;
            else if (uart.ier & 1 && uart.lsr & 1) v = 0x04;
            else if (uart.ier & 2 && uart.thrPending) { v = 0x02; uart.thrPending = false; }
            else if (uart.ier & 8 && uart.msr & 0x0F) v = 0x00;
            else v = 0x01;
            break;
        case 3: return uart.lcr;
        case 4: return uart.mcr & 0x1F;
        case 5: v = uart.lsr; uart.lsr &= uint8_t(~0x1E); break;
        case 6: v = uart.msr; uart.msr &= 0xF0; break;
        case 7: return uart.scr;
    }
    uartIrq();
    return v;
}

void Pc::uartWrite(int reg, uint8_t v) {
    bool dlab = uart.lcr & 0x80;
    switch (reg) {
        case 0:
            if (dlab) { uart.dll = v; return; }
            if (uart.mcr & 0x10) {                 // loopback: straight back to the receiver
                if (uart.lsr & 1) uart.lsr |= 0x02;
                uart.rbr = v; uart.lsr |= 1;
            }
            uart.thrPending = true;                // sent at once
            uart.lsr |= 0x60;
            break;
        case 1:
            if (dlab) { uart.dlm = v; return; }
            if ((v & 2) && !(uart.ier & 2)) uart.thrPending = true;
            uart.ier = v & 0x0F;
            break;
        case 3: uart.lcr = v; return;
        case 4: {
            uint8_t old = uart.mcr;
            uart.mcr = v & 0x1F;
            uint8_t msr;
            if (uart.mcr & 0x10) {
                msr = uint8_t(((v & 2) ? 0x10 : 0) | ((v & 1) ? 0x20 : 0) | ((v & 4) ? 0x40 : 0) | ((v & 8) ? 0x80 : 0));
            } else {
                msr = 0x30;                        // the mouse holds CTS and DSR
                // The mouse is powered from RTS and DTR: raising either resets it,
                // and a moment later it says hello with 'M'.
                bool on = (v & 3) == 3, wasOn = (old & 3) == 3;
                if (!on) { mouseQueue.clear(); mouseResetTimer = 0; }
                else if (!wasOn || ((v ^ old) & 2)) {
                    mouseQueue.clear();
                    mouseResetTimer = CLOCK / 100;
                    mouseDx = mouseDy = 0;
                    mouseSentButtons = mouseButtons;
                }
            }
            uint8_t delta = uint8_t(((msr ^ uart.msr) >> 4) & 0x0B);
            if ((uart.msr & 0x40) && !(msr & 0x40)) delta |= 0x04;     // RI trailing edge
            uart.msr = uint8_t(msr | (uart.msr & 0x0F) | delta);
            break;
        }
        case 7: uart.scr = v; return;
        default: return;
    }
    uartIrq();
}

void Pc::uartTick(int cycles) {
    if (amstrad) return;                          // the PC1512's mouse has its own port; nothing on COM1
    if (mouseResetTimer > 0 && (mouseResetTimer -= cycles) <= 0) {
        mouseResetTimer = 0;
        mouseQueue.assign(1, 'M');
    }
    if (uartRxTimer > 0) { uartRxTimer -= cycles; return; }
    bool powered = (uart.mcr & 3) == 3 && !(uart.mcr & 0x10) && mouseResetTimer == 0;
    if (!powered) return;
    if (mouseQueue.empty() && (mouseDx || mouseDy || mouseButtons != mouseSentButtons)) {
        int dx = std::max(-127, std::min(127, mouseDx));
        int dy = std::max(-127, std::min(127, mouseDy));
        mouseDx -= dx; mouseDy -= dy;
        mouseSentButtons = mouseButtons;
        mouseQueue.push_back(uint8_t(0x40 | ((mouseButtons & 1) ? 0x20 : 0) | ((mouseButtons & 2) ? 0x10 : 0) |
                                     ((dy >> 4) & 0x0C) | ((dx >> 6) & 0x03)));
        mouseQueue.push_back(uint8_t(dx & 0x3F));
        mouseQueue.push_back(uint8_t(dy & 0x3F));
    }
    if (mouseQueue.empty()) return;
    if (uart.lsr & 1) uart.lsr |= 0x02;           // the last byte wasn't read in time
    uart.rbr = mouseQueue.front();
    mouseQueue.erase(mouseQueue.begin());
    uart.lsr |= 1;
    uartRxTimer = MOUSE_BYTE;
    uartIrq();
}

// ------------------------------------------------------------------ Amstrad PC1512

int Pc::amsMode() const {
    if (cgaMode & 0x02) return (cgaMode & 0x10) ? 3 : 2;
    return (cgaMode & 0x01) ? 1 : 0;
}

uint8_t Pc::amsIn(uint16_t port, bool& handled) {
    handled = true;
    if (pc1640 && port >= 0x3B0 && port <= 0x3DF) {
        if (port == 0x3BA || port == 0x3DA) {
            double pos = double(frameCyc) * vga->totalLines / FRAME;
            vga->beamLine = int(pos);
            vga->beamFrac = pos - vga->beamLine;
        }
        return vga->in(port);
    }
    switch (port) {
        case 0x60:
            if (portB & 0x80) return status1;
            {
                // reading the code acknowledges it
                uint8_t v = kbLatch;
                kbFull = false;
                irq(1, false);
                return v;
            }
        case 0x62: {
            uint8_t v = (portB & 0x04) ? uint8_t(status2 & 0x0F) : uint8_t(status2 >> 4);
            if (pit[2].out) v |= 0x20;
            return v;
        }
        case 0x70: case 0x72: return 0xFF;
        case 0x71: case 0x73: return rtcRead(rtcIndex);
        case 0x78: return amsMouseX;
        case 0x7A: return amsMouseY;
        case 0x378: return lptData;
        // links 1-3 (language), then the printer: no error, selected, no paper out, idle
        case 0x379: return uint8_t((links & 0x07) | 0x08 | 0x10 | 0x40 | 0x80);
        case 0x37A: return uint8_t(lptCtrl | 0x20);
        case 0x3DA: {
            // bit 0 the toggle bit (alternate reads), bit 2 the light pen switch off, bit 3 the frame flyback
            int line = frameCyc / LINE;
            bool flyback = line < 6 || line > 222;
            amsToggle = !amsToggle;
            return uint8_t((amsToggle ? 0 : 1) | 0x04 | (flyback ? 0x08 : 0));
        }
        default: break;
    }
    if (port >= 0x78 && port <= 0x7F) return 0;
    handled = false;
    return 0xFF;
}

bool Pc::amsOut(uint16_t port, uint8_t v) {
    if (pc1640 && port >= 0x3B0 && port <= 0x3DF) { vga->out(port, v); return true; }
    switch (port) {
        case 0x64: status1 = (v & 0x80) ? uint8_t(v ^ 0x8D) : v; return true;
        case 0x65: status2 = v; return true;
        case 0x66: {                                                // soft reset: RAM survives
            std::vector<uint8_t> keep(ram, ram + sizeof ram);
            powerOn();
            memcpy(ram, keep.data(), keep.size());
            return true;
        }
        case 0x70: case 0x72: rtcIndex = v & 0x3F; return true;
        case 0x71: case 0x73: rtcWrite(rtcIndex, v); return true;
        case 0x78: amsMouseX = 0; return true;
        case 0x7A: amsMouseY = 0; return true;
        case 0x83: dma[0].page = dma[1].page = v & 0x0F; return true;
        case 0xA0: case 0xA1: return true;                            // the NMI mask (no 8087 here)
        case 0x378: lptData = v; return true;
        case 0x37A: lptControl(v); return true;
        case 0x3D8: {
            int was = amsMode();
            cgaMode = v;
            int now = amsMode();
            if (now == 3 && was != 3) { amsPlane = 0x0F; amsBorder = 0; }
            if (now != 3) amsRdsel = 0;
            return true;
        }
        case 0x3DD: if (amsMode() == 3) amsPlane = v & 0x0F; return true;
        case 0x3DE: if (amsMode() == 3) amsRdsel = v & 0x03; return true;
        case 0x3DF: amsBorder = v & 0x0F; return true;
        default: break;
    }
    if (port >= 0x78 && port <= 0x7F) return true;
    return false;
}

// The MC146818: the time from the host (BCD or binary, 12 or 24 hours, as
// register B says), registers A-D, and 50 bytes of battery-backed RAM.
uint8_t Pc::rtcRead(int reg) {
    reg &= 0x3F;
    if (reg < 10) {
        time_t t = rtcTime;
        struct tm lt;
        localtime_r(&t, &lt);
        int v = 0;
        switch (reg) {
            case 0: v = lt.tm_sec; break;
            case 2: v = lt.tm_min; break;
            case 4: v = lt.tm_hour;
                if (!(rtcRam[0x0B] & 0x02)) { int h = v % 12; if (h == 0) h = 12; v = h | (v >= 12 ? 0x80 : 0); }
                break;
            case 6: v = lt.tm_wday + 1; break;
            case 7: v = lt.tm_mday; break;
            case 8: v = lt.tm_mon + 1; break;
            case 9: v = lt.tm_year % 100; break;
            default: return rtcRam[reg];                                 // the alarm registers
        }
        if (!(rtcRam[0x0B] & 0x04)) {                                    // BCD
            int pm = v & 0x80;
            v &= 0x7F;
            v = ((v / 10) << 4) | (v % 10) | pm;
        }
        return uint8_t(v);
    }
    switch (reg) {
        case 0x0A: {
            // update in progress for the last 244 us before each second
            bool uip = rtcCycles >= CLOCK - CLOCK / 4096;
            return uint8_t((rtcRam[0x0A] & 0x7F) | (uip ? 0x80 : 0));
        }
        case 0x0C: { uint8_t v = rtcRam[0x0C]; rtcRam[0x0C] = 0; return v; }
        case 0x0D: return 0x80;                                          // the battery is good
        default: return rtcRam[reg];
    }
}

void Pc::rtcWrite(int reg, uint8_t v) {
    reg &= 0x3F;
    if (reg == 0x0C || reg == 0x0D) return;
    rtcRam[reg] = v;
    if (reg < 10 && reg != 1 && reg != 3 && reg != 5) {
        // setting the clock: move its time by the difference in that field
        int now = rtcRead(reg);
        auto bin = [&](int x) { return (rtcRam[0x0B] & 0x04) ? x : ((x >> 4) & 7) * 10 + (x & 15); };
        int want = bin(v & 0x7F), have = bin(now & 0x7F);
        struct tm lt;
        localtime_r(&rtcTime, &lt);
        switch (reg) {
            case 0: lt.tm_sec = want; break;
            case 2: lt.tm_min = want; break;
            case 4: {
                int h = want;
                if (!(rtcRam[0x0B] & 0x02)) { h %= 12; if (v & 0x80) h += 12; }
                lt.tm_hour = h;
                break;
            }
            case 7: lt.tm_mday = want; break;
            case 8: lt.tm_mon = want - 1; break;
            case 9: lt.tm_year = want < 80 ? want + 100 : want; break;
            default: break;
        }
        (void)have;
        lt.tm_isdst = -1;
        time_t t = mktime(&lt);
        if (t != time_t(-1)) rtcTime = t;
    }
}

// The clock runs in emulated time: a second every CLOCK bus cycles, setting
// the update-ended flag (UF) and, at register A's rate, the periodic flag (PF).
void Pc::rtcTick(int cycles) {
    if (rtcRam[0x0B] & 0x80) return;                                   // SET: the clock is stopped
    rtcCycles += cycles;
    if (rtcCycles >= CLOCK) { rtcCycles -= CLOCK; rtcTime++; rtcRam[0x0C] |= 0x10; }
    int rs = rtcRam[0x0A] & 0x0F;
    if (rs) {
        int period = int(int64_t(CLOCK) * (rs <= 2 ? (128 >> (rs - 1)) : (1 << (rs - 1))) / 32768);
        rtcPeriodic -= cycles;
        if (rtcPeriodic <= 0) { rtcPeriodic += std::max(period, 1); rtcRam[0x0C] |= 0x40; }
    }
    if ((rtcRam[0x0C] & 0x70) & (rtcRam[0x0B] & 0x70)) rtcRam[0x0C] |= 0x80;
}

void Pc::amsRenderLine(int y) {
    int fy = BORDER_Y + y;
    if (fy >= H) return;
    uint32_t* out = fb + fy * W;
    uint32_t border = borderColour();
    for (int x = 0; x < BORDER_X; x++) { out[x] = border; out[W - 1 - x] = border; }
    uint32_t* px = out + BORDER_X;
    int rowh = (crtc[9] & 31) + 1;
    int cols = crtc[1];
    if (!(cgaMode & 0x08) || cols <= 0 || cols > 100) { for (int x = 0; x < 640; x++) px[x] = palette[0]; return; }
    uint16_t start = uint16_t((crtc[12] << 8) | crtc[13]);
    int row = y / rowh, ra = y % rowh;
    uint16_t ma = uint16_t(start + row * cols);
    int x0 = 0;
    auto put = [&](uint32_t col, int n) { for (int i = 0; i < n && x0 < 640; i++) px[x0++] = col; };
    int mode = amsMode();
    if (mode <= 1) {
        int cw = mode == 1 ? 1 : 2;
        bool blinkOn = (frames >> 4) & 1;
        uint16_t cursor = uint16_t((crtc[14] << 8) | crtc[15]);
        int cs = crtc[10] & 0x1F, ce = crtc[11] & 0x1F;
        bool cursorOn = (crtc[10] & 0x60) != 0x20 && ((frames >> 3) & 1);
        uint32_t fontOff = uint32_t((links >> 5) & 3) << 11;
        for (int c = 0; c < cols && x0 < 640; c++) {
            uint16_t a = uint16_t(ma + c);
            uint8_t ch = amsVram[(uint32_t(a) * 2) & 0x3FFF], at = amsVram[(uint32_t(a) * 2 + 1) & 0x3FFF];
            int fg = at & 15, bg = at >> 4;
            if (cgaMode & 0x20) {
                bg &= 7;
                if ((at & 0x80) && !blinkOn) fg = bg;
            }
            uint8_t bits = font1512[(fontOff | (ch << 3) | (ra & 7)) & 0x1FFF];
            if (cursorOn && a == cursor && ra >= cs && ra <= ce) bits = 0xFF;
            for (int i = 7; i >= 0; i--) put(palette[(bits >> i) & 1 ? fg : bg], cw);
        }
    } else if (mode == 2) {
        // CGA 320 x 200 in 4 colours
        int p[4];
        p[0] = cgaColor & 15;
        int inten = (cgaColor & 0x10) ? 8 : 0;
        if (cgaColor & 0x20) { p[1] = 3; p[2] = 5; p[3] = 7; }
        else if (cgaMode & 0x04) { p[1] = 3; p[2] = 4; p[3] = 7; }
        else { p[1] = 2; p[2] = 4; p[3] = 6; }
        for (int k = 1; k < 4; k++) p[k] |= inten;
        for (int c = 0; c < cols; c++) {
            uint32_t o = (uint32_t(ra & 1) << 15) | (uint32_t(uint16_t(ma + c) & 0xFFF) << 3);
            uint16_t b = uint16_t((amsVram[o | 3] << 8) | amsVram[o | 7]);
            for (int x = 0; x < 8; x++, b <<= 2) put(palette[p[b >> 14]], 2);
        }
    } else {
        // 640 x 200 in 16 colours: intensity, red, green and blue planes, each enabled by the colour register
        for (int c = 0; c < cols; c++) {
            uint32_t o = (uint32_t(ra & 1) << 15) | (uint32_t(uint16_t(ma + c) & 0xFFF) << 3);
            uint16_t i = (cgaColor & 8) ? uint16_t((amsVram[o | 0] << 8) | amsVram[o | 4]) : 0;
            uint16_t r = (cgaColor & 4) ? uint16_t((amsVram[o | 1] << 8) | amsVram[o | 5]) : 0;
            uint16_t g = (cgaColor & 2) ? uint16_t((amsVram[o | 2] << 8) | amsVram[o | 6]) : 0;
            uint16_t b = (cgaColor & 1) ? uint16_t((amsVram[o | 3] << 8) | amsVram[o | 7]) : 0;
            for (int x = 0; x < 16; x++) {
                int col = ((i >> 12) & 8) | ((r >> 13) & 4) | ((g >> 14) & 2) | (b >> 15);
                put(palette[col], 1);
                i <<= 1; r <<= 1; g <<= 1; b <<= 1;
            }
        }
    }
    while (x0 < 640) px[x0++] = border;
}
