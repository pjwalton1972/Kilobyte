// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// North Star's floppy disc controllers, the most common discs on the Sol-20
// and on many Altairs and IMSAIs: 5.25-inch hard-sectored discs, 35 tracks of
// 10 sectors, as .NSI images. The card is the one the disc in drive 1 needs:
//  - single density (MDS-A, 1977), 256-byte sectors, 89,600-byte images:
//    E800h-E9FFh its boot PROM, EA00h + a byte writes that byte, EB00h + a
//    command (bit 7 motors on, bit 6 read a byte, bit 5 the B status, bits 2-4
//    the command, bits 0-1 its argument);
//  - double density (MDS-AD), 512-byte sectors (and single-density discs in
//    the other drives), 179,200 or (double-sided) 358,400 bytes: E800h its
//    boot PROM, E900h + a byte writes that byte, EA00h + orders (density, side,
//    step direction and step, the drive), EB00h + a command and what to return
//    (the A, B or C status, or a byte read).
// The card is driven by reads alone. Its boot PROMs here are our own: they
// start the motors, step to track 0, read sector 4 and start it as North
// Star's did (single density: loaded at 2000h, started at 2004h; double: at
// the page its first byte gives, started at that page + 0Ah). EX E800 (or
// EXAMINE E800, RUN). North Star DOS was set up for each machine's console by
// patching its jumps at page + 0Dh-18h, so the boot points them at the PROM's
// own routines for this machine (SOLOS on the Sol, the 88-2SIO on the Altair
// and IMSAI): a DOS disc from any machine then works. The single-density PROM
// also has North Star's disc routine at E91Eh, which that DOS calls.
// Behaviour follows SIMH's s100_mdsa and s100_mdsad (Mike Douglas, Howard
// Harte; MIT-style licence), read for reference; the code is new.
#pragma once
#include "../../core/stateio.h"
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

class NorthStar {
public:
    explicit NorthStar(bool onSol) : sol(onSol) {}
    static constexpr uint16_t BASE = 0xE800;
    static constexpr int DRIVES = 4, TRACKS = 35, SECTORS = 10;
    static constexpr size_t SD = 89600, DD = 179200, QD = 358400;
    static bool isImage(size_t len) { return len == SD || len == DD || len == QD; }

    // The card only answers once a North Star disc has been put in (so its 1K stays RAM otherwise)
    bool active() const { for (auto& d : drv) if (!d.img.empty()) return true; return false; }
    bool mapped(uint16_t a) const { return a >= BASE && a < BASE + 0x400 && active(); }

    bool load(int d, const uint8_t* data, size_t len, std::string& err) {
        if (d < 0 || d >= DRIVES) { err = "No such drive"; return false; }
        if (!isImage(len)) { err = "Not a North Star disc image (89,600, 179,200 or 358,400 bytes)"; return false; }
        drv[d].img.assign(data, data + len);
        drv[d].modified = false;
        if (d == 0) single = len == SD;        // the controller drive 1's disc was made on
        drv[d].track = 0; drv[d].sector = 0; drv[d].wait = 0;
        return true;
    }
    void eject(int d) { if (d >= 0 && d < DRIVES) { drv[d].img.clear(); drv[d].modified = false; } }
    bool loaded(int d) const { return d >= 0 && d < DRIVES && !drv[d].img.empty(); }
    bool modified(int d) const { return d >= 0 && d < DRIVES && drv[d].modified; }
    std::vector<uint8_t> image(int d) { if (d < 0 || d >= DRIVES) return {}; drv[d].modified = false; return drv[d].img; }
    bool busy() const { return motors; }
    bool singleDensity() const { return single; }

    uint8_t read(uint16_t a) {
        if (single) return readSD(a);
        Drive& d = drv[ds];
        switch ((a >> 8) & 3) {
            case 0: return (sol ? BOOT_SOL : BOOT_ALTAIR)[a & 0xFF];
            case 1: {                                   // write data: the byte is the address's low half
                int len = d.secLen(), raw = len == 512 ? 32 + 2 + 512 + 1 : 16 + 1 + 256 + 1, dataAt = len == 512 ? 34 : 17;
                count++;
                if (count < raw) wbuf[count] = uint8_t(a);
                if (count == raw - 1 && !d.img.empty()) {
                    long o = offset(d);
                    if (o >= 0 && size_t(o) + size_t(len) <= d.img.size()) { memcpy(d.img.data() + o, wbuf + dataAt, size_t(len)); d.modified = true; }
                }
                return 0;
            }
            case 2: {                                   // orders
                dd = (a >> 7) & 1; ss = (a >> 6) & 1; dp = (a >> 5) & 1;
                bool prev = st;
                st = (a >> 4) & 1;
                switch (a & 0x0F) { case 2: ds = 1; break; case 4: ds = 2; break; case 8: ds = 3; break; default: ds = 0; }
                Drive& n = drv[ds];
                if (!st && prev) {                      // a step, as the step line falls
                    if (!dp) { if (n.track > 0) n.track--; }
                    else if (n.track < TRACKS - 1) n.track++;
                }
                return 0;
            }
        }
        // a command, and the status or data to return
        switch (a & 0x0F) {
            case 0:                                     // (each look moves the disc on: ten to a sector)
                if (++d.wait == 10) {
                    sf = true; re = false; bd = false; d.wait = 0;
                    if (++d.sector >= SECTORS) { d.sector = 0; ix = true; } else ix = false;
                } else if (d.wait == 2) wi = true;
                else if (d.wait == 3) { wi = false; re = true; bd = true; }
                break;
            case 1: sf = false; count = 0; break;       // reset the sector flag
            case 5: motors = true; break;
            case 7: motors = false; break;
        }
        uint8_t v = uint8_t((sf ? 0x80 : 0) | (ix ? 0x40 : 0) | (d.secLen() == 512 ? 0x20 : 0) | (motors ? 0x10 : 0));
        switch ((a >> 4) & 0x0F) {
            case 1: return uint8_t(v | (wi ? 8 : 0) | (re ? 4 : 0) | (bd ? 1 : 0));
            case 2: return uint8_t(v | (d.track == 0 ? 1 : 0));
            case 3: return uint8_t(v | (d.sector & 0x0F));
            case 4: {                                   // a byte from the sector, then its checksum
                int len = d.secLen();
                if (count == 0) {
                    memset(rbuf, 0xE5, sizeof rbuf);
                    long o = offset(d);
                    if (o >= 0 && size_t(o) + size_t(len) <= d.img.size()) memcpy(rbuf, d.img.data() + o, size_t(len));
                    sum = 0;
                }
                uint8_t b;
                if (count < len) { b = rbuf[count]; sum ^= b; sum = uint8_t(sum << 1 | sum >> 7); }
                else b = sum;
                count++;
                return b;
            }
        }
        return v;
    }

    void io(StateIO& s) {
        for (auto& d : drv) { s.bytes(d.img, 1 << 20); s.v(d.modified); s.v(d.track); s.v(d.sector); s.v(d.wait); }
        s.v(ds); s.v(dd); s.v(ss); s.v(dp); s.v(st); s.v(sf); s.v(ix); s.v(wi); s.v(re); s.v(bd); s.v(motors);
        s.v(count); s.v(sum); s.arr(rbuf); s.arr(wbuf);
        s.v(single); s.v(stepDir); s.v(stepLine);
        if (ds < 0 || ds >= DRIVES) ds = 0;
    }

private:
    struct Drive {
        std::vector<uint8_t> img;
        bool modified = false;
        int track = 0, sector = 0, wait = 0;
        int secLen() const { return img.size() == SD ? 256 : 512; }
    };
    Drive drv[DRIVES];
    bool sol;
    bool single = false, stepDir = false, stepLine = false;
    int ds = 0;
    bool dd = false, ss = false, dp = false, st = false;
    bool sf = false, ix = false, wi = false, re = false, bd = false, motors = false;
    int count = 0;
    uint8_t sum = 0;
    uint8_t rbuf[512] = {}, wbuf[600] = {};

    // The single-density card (see above)
    uint8_t readSD(uint16_t a) {
        Drive& d = drv[ds];
        switch ((a >> 8) & 3) {
            case 0: case 1: return (sol ? SDBOOT_SOL : SDBOOT_ALTAIR)[a & 0x1FF];
            case 2: {
                count++;
                if (count < 16 + 1 + 256 + 1) wbuf[count] = uint8_t(a);
                if (count == 16 + 1 + 256 && !d.img.empty()) {
                    long o = (long(d.track) * SECTORS + d.sector) * 256;
                    if (o >= 0 && size_t(o) + 256 <= d.img.size()) { memcpy(d.img.data() + o, wbuf + 17, 256); d.modified = true; }
                }
                return 0;
            }
        }
        if (a & 0x80) motors = true;
        if (a & 0x40) {                             // a byte from the sector, then its checksum
            if (count == 0) {
                memset(rbuf, 0xE5, 256);
                long o = (long(d.track) * SECTORS + d.sector) * 256;
                if (o >= 0 && size_t(o) + 256 <= d.img.size()) memcpy(rbuf, d.img.data() + o, 256);
                sum = 0;
            }
            uint8_t b;
            if (count < 256) { b = rbuf[count]; sum ^= b; sum = uint8_t(sum << 1 | sum >> 7); }
            else b = sum;
            count++;
            return b;
        }
        switch ((a >> 2) & 7) {
            case 0: ds = (a & 3) ? (a & 3) - 1 : 0; break;      // select drive 1-3
            case 2: {                                           // the step line: a step as it rises
                bool line = a & 1;
                Drive& n = drv[ds];
                if (line && !stepLine) {
                    if (!stepDir) { if (n.track > 0) n.track--; }
                    else if (n.track < TRACKS - 1) n.track++;
                }
                stepLine = line;
                break;
            }
            case 4:                                             // (each look moves the disc on)
                if (++d.wait == 10) {
                    sf = true; wi = true; re = false; bd = false; d.wait = 0;
                    if (++d.sector >= SECTORS) d.sector = 0;
                } else if (d.wait == 2) { wi = false; re = true; }   // (re: ready to write)
                else if (d.wait == 4) bd = true;
                break;
            case 5: sf = false; count = 0; break;
            case 6: motors = false; break;
            case 7: stepDir = a & 1; break;
        }
        Drive& n = drv[ds];
        uint8_t v = uint8_t((sf ? 0x80 : 0) | (wi ? 0x40 : 0) | (motors ? 0x10 : 0));
        if (a & 0x20) return uint8_t(v | (n.sector & 0x0F));
        return uint8_t(v | (re ? 8 : 0) | (bd ? 4 : 0) | (n.track == 0 ? 1 : 0));
    }

    // side 1 of a double-sided disc follows side 0, its tracks the other way round
    long offset(const Drive& d) const {
        long per = long(d.secLen()) * SECTORS;
        if (!ss) return d.track * per + d.sector * d.secLen();
        if (d.img.size() < QD) return -1;
        return (TRACKS - 1 - d.track) * per + per * TRACKS + d.sector * d.secLen();
    }

    // The boot PROMs (our own; see above), whose console routines suit the machine
    static constexpr uint8_t BOOT_SOL[256] = {
#include "northstar_boot_sol.inc"
    };
    static constexpr uint8_t BOOT_ALTAIR[256] = {
#include "northstar_boot_altair.inc"
    };
    static constexpr uint8_t SDBOOT_SOL[512] = {
#include "northstar_sdboot_sol.inc"
    };
    static constexpr uint8_t SDBOOT_ALTAIR[512] = {
#include "northstar_sdboot_altair.inc"
    };
};
