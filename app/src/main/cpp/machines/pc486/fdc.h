// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Intel 82077AA floppy controller (AT mode) with two drives taking raw
// sector images (160K to 2.88M); data moves by DMA channel 2.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
#include "chipset.h"

struct Fdc82077 {
    struct Drive {
        std::vector<uint8_t> data;
        int cyls = 80, heads = 2, spt = 18;
        int cyl = 0;
        bool changed = true;            // disk change line
        bool dirty = false;
        bool present() const { return !data.empty(); }
    } drives[2];
    uint8_t dor = 0;
    uint8_t cmd[10] = {};
    int cmdLen = 0, cmdPos = 0;
    uint8_t res[10] = {};
    int resLen = 0, resPos = 0;
    bool irqLine = false;
    int resetSenses = 0;
    uint8_t st0 = 0;
    bool intPending = false;
    int irqDelayUs = 0;                 // seek/recalibrate/transfer completion
    int busyDrive = -1;                 // the drive stepping (its busy bit in the MSR)
    uint8_t configure = 0x20;
    bool locked = false;
    uint8_t rate = 0;                   // data rate select (3F7h / DSR): 0 500K, 1 300K, 2 250K, 3 1M
    Dma8237* dma = nullptr;

    static bool geometry(size_t size, int& c, int& h, int& s) {
        switch (size) {
        case 163840: c = 40; h = 1; s = 8; return true;
        case 184320: c = 40; h = 1; s = 9; return true;
        case 327680: c = 40; h = 2; s = 8; return true;
        case 368640: c = 40; h = 2; s = 9; return true;
        case 737280: c = 80; h = 2; s = 9; return true;
        case 1228800: c = 80; h = 2; s = 15; return true;
        case 1474560: c = 80; h = 2; s = 18; return true;
        case 1720320: c = 80; h = 2; s = 21; return true;
        case 1763328: c = 82; h = 2; s = 21; return true;
        case 2949120: c = 80; h = 2; s = 36; return true;
        }
        return false;
    }
    // Can the controller read the disk at the data rate that's set? The BIOS and
    // the operating systems work out what's in the drive from which rate fails.
    bool rateOk(const Drive& d) const {
        if (d.spt > 24) return rate == 3;
        if (d.spt > 12) return rate == 0;
        return rate == 2 || rate == 1;
    }
    // The drive type for the CMOS: a 1.44 MB drive, unless the disk needs another.
    int cmosType(int d) const {
        const Drive& x = drives[d];
        if (!x.present()) return 4;
        if (x.cyls <= 42) return 1;
        return x.spt == 15 ? 2 : x.spt > 24 ? 5 : 4;
    }
    bool insert(int d, const uint8_t* p, size_t n) {
        int c, h, s;
        if (!geometry(n, c, h, s)) return false;
        drives[d].data.assign(p, p + n);
        drives[d].cyls = c; drives[d].heads = h; drives[d].spt = s;
        drives[d].changed = true; drives[d].dirty = false;
        return true;
    }
    void eject(int d) { drives[d].data.clear(); drives[d].changed = true; }

    void reset() {
        cmdLen = cmdPos = resLen = resPos = 0;
        intPending = false; irqLine = false; irqDelayUs = 0;
        if (!locked) configure = 0x20;
    }

    uint8_t msr() const {
        if (resPos < resLen) return irqDelayUs > 0 ? 0x10 : 0xD0;   // executing; then RQM, DIO, busy
        uint8_t seeking = irqDelayUs > 0 && busyDrive >= 0 ? uint8_t(1 << busyDrive) : 0;
        if (cmdPos > 0) return uint8_t(0x90 | seeking);   // RQM, busy
        return uint8_t(0x80 | seeking);
    }

    uint8_t read(int reg) {
        switch (reg) {
        case 2: return dor;
        case 3: return 0;
        case 4: return msr();
        case 5: {
            if (resPos < resLen && irqDelayUs <= 0) {
                uint8_t v = res[resPos++];
                irqLine = false; intPending = false;       // reading the result drops the interrupt
                if (resPos >= resLen) { resPos = resLen = 0; }
                return v;
            }
            return 0xFF;
        }
        case 7: {
            Drive& d = drives[dor & 1];
            return uint8_t(d.changed || !d.present() ? 0x80 : 0x00);
        }
        }
        return 0xFF;
    }

    void write(int reg, uint8_t v) {
        switch (reg) {
        case 2: {
            bool wasReset = !(dor & 4);
            dor = v;
            if (!(v & 4)) { reset(); }
            else if (wasReset) {
                // Leaving reset: an interrupt, then four SENSE INTERRUPTs.
                resetSenses = 4;
                st0 = 0xC0;
                raise(0);
            }
            break;
        }
        case 7: rate = v & 3; break;
        case 4: rate = v & 3; if (v & 0x80) { reset(); resetSenses = 4; st0 = 0xC0; raise(0); } break;
        case 5: writeData(v); break;
        default: break;
        }
    }

    void raise(int delayUs) {
        intPending = true;
        if (delayUs <= 0) { if (dor & 8) irqLine = true; }
        else irqDelayUs = delayUs;
    }

    void tick(int us) {
        if (irqDelayUs > 0) {
            irqDelayUs -= us;
            if (irqDelayUs <= 0) { irqDelayUs = 0; if (intPending && (dor & 8)) irqLine = true; }
        }
    }

    static int paramCount(uint8_t c) {
        switch (c & 0x1F) {
        case 0x03: return 3;
        case 0x04: return 2;
        case 0x07: return 2;
        case 0x08: return 1;
        case 0x0F: return 3;
        case 0x05: case 0x06: case 0x09: case 0x0C: case 0x11: case 0x19: case 0x1D: return 9;
        case 0x0A: return 2;
        case 0x0D: return 6;
        case 0x0E: return 1;
        case 0x10: return 1;
        case 0x12: return 2;
        case 0x13: return 4;
        case 0x14: return 1;
        case 0x18: return 1;
        default: return 1;
        }
    }

    void writeData(uint8_t v) {
        if (resPos < resLen) return;
        if (cmdPos == 0) cmdLen = paramCount(v);
        cmd[cmdPos++] = v;
        if (cmdPos >= cmdLen) { busyDrive = -1; execute(); cmdPos = 0; }
    }

    void result(std::initializer_list<uint8_t> r) {
        resLen = 0; resPos = 0;
        for (uint8_t b : r) res[resLen++] = b;
    }

    void execute() {
        uint8_t c = cmd[0];
        int dn = cmd[1] & 1;
        Drive& d = drives[dn];
        switch (c & 0x1F) {
        case 0x03: return;                                  // SPECIFY
        case 0x04:                                          // SENSE DRIVE STATUS
            result({ uint8_t(0x20 | (d.cyl == 0 ? 0x10 : 0) | (d.heads > 1 ? 0x08 : 0) | (cmd[1] & 7)) });
            return;
        case 0x07:                                          // RECALIBRATE
            d.cyl = 0;
            st0 = uint8_t(0x20 | dn); busyDrive = dn;
            if (d.present()) d.changed = false;
            raise(2000);
            return;
        case 0x0F:                                          // SEEK
            d.cyl = cmd[2];
            st0 = uint8_t(0x20 | (cmd[1] & 7)); busyDrive = dn;
            if (d.present()) d.changed = false;
            raise(2000);
            return;
        case 0x08:                                          // SENSE INTERRUPT
            irqLine = false;
            if (resetSenses > 0) {
                int i = 4 - resetSenses;
                resetSenses--;
                intPending = resetSenses > 0;
                result({ uint8_t(0xC0 | i), uint8_t(drives[i & 1].cyl) });
                return;
            }
            if (!intPending) { result({ 0x80 }); return; }
            intPending = false;
            result({ st0, uint8_t(drives[st0 & 1].cyl) });
            return;
        case 0x06: case 0x05: case 0x0C: case 0x09: transfer((c & 0x1F) == 0x05 || (c & 0x1F) == 0x09); return;
        case 0x0A: {                                        // READ ID
            int head = (cmd[1] >> 2) & 1;
            if (!d.present() || !rateOk(d) || head >= d.heads) { result({ uint8_t(0x40 | (cmd[1] & 7)), 0x01, 0x00, uint8_t(d.cyl), uint8_t(head), 1, 2 }); raise(500); return; }
            result({ uint8_t(cmd[1] & 7), 0, 0, uint8_t(d.cyl), uint8_t(head), 1, 2 });
            raise(500);
            return;
        }
        case 0x0D: format(); return;
        case 0x0E: result({ uint8_t(drives[0].cyl), uint8_t(drives[1].cyl), 0, 0, 0xAF, 0x02, 0x12, 0x1B, uint8_t(locked ? 0x80 : 0), configure }); return;
        case 0x10: result({ 0x90 }); return;
        case 0x12: return;
        case 0x13: configure = cmd[2]; return;
        case 0x14: locked = (c & 0x80) != 0; result({ uint8_t(locked ? 0x10 : 0) }); return;
        default: result({ 0x80 }); return;
        }
    }

    void transfer(bool write) {
        int dn = cmd[1] & 1;
        Drive& d = drives[dn];
        int head = (cmd[1] >> 2) & 1;
        int C = cmd[2], H = cmd[3], R = cmd[4], N = cmd[5], EOT = cmd[6];
        bool mt = (cmd[0] & 0x80) != 0;
        auto fail = [&](uint8_t s0, uint8_t s1, uint8_t s2) {
            result({ uint8_t(s0 | (cmd[1] & 7)), s1, s2, uint8_t(C), uint8_t(H), uint8_t(R), uint8_t(N) });
            st0 = uint8_t(s0 | (cmd[1] & 7));
            raise(200);
        };
        if (!d.present() || !rateOk(d)) { fail(0x40, 0x01, 0x00); return; }
        if (N != 2 || C >= d.cyls || H >= d.heads || C != d.cyl) { fail(0x40, 0x04, 0x00); return; }
        uint8_t buf[512];
        int moved = 0;
        for (;;) {
            if (R < 1 || R > d.spt) { fail(0x40, 0x04, 0x00); return; }
            size_t off = (size_t(C * d.heads + H) * d.spt + (R - 1)) * 512;
            if (write) {
                int n = dma->transfer(2, buf, 512, false);
                if (n < 512) break;
                memcpy(&d.data[off], buf, 512);
                d.dirty = true;
            } else {
                memcpy(buf, &d.data[off], 512);
                int n = dma->transfer(2, buf, 512, true);
                if (n < 512) break;
            }
            moved++;
            bool tcHit = dma->tcHit;
            // Next sector.
            if (R >= EOT) {
                R = 1;
                if (mt && H == 0 && d.heads > 1) { H = 1; head = 1; }
                else { C++; H = mt ? 0 : H; break; }
            } else R++;
            if (tcHit) break;
        }
        (void)moved;
        st0 = uint8_t((cmd[1] & 7) | (head << 2));
        result({ st0, 0, 0, uint8_t(C), uint8_t(H), uint8_t(R), uint8_t(N) });
        raise(300);
    }

    void format() {
        int dn = cmd[1] & 1;
        Drive& d = drives[dn];
        int head = (cmd[1] >> 2) & 1;
        int n = cmd[3];
        uint8_t fill = cmd[5];
        if (!d.present()) { result({ uint8_t(0x40 | (cmd[1] & 7)), 0x01, 0, 0, 0, 0, 2 }); raise(0); return; }
        for (int i = 0; i < n; i++) {
            uint8_t id[4];
            if (dma->transfer(2, id, 4, false) < 4) break;
            int C = id[0], H = id[1], R = id[2];
            if (C < d.cyls && H < d.heads && R >= 1 && R <= d.spt) {
                size_t off = (size_t(C * d.heads + H) * d.spt + (R - 1)) * 512;
                memset(&d.data[off], fill, 512);
                d.dirty = true;
            }
        }
        st0 = uint8_t((cmd[1] & 7) | (head << 2));
        result({ st0, 0, 0, uint8_t(d.cyl), uint8_t(head), 1, 2 });
        raise(300);
    }
};
