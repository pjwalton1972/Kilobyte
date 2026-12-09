// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Beta 128 disk interface (as built into the Pentagon 128): a WD1793 floppy
// controller, emulated at the command level, with TR-DOS disks in drive A.
// Disks are .TRD images (16 x 256-byte sectors per track); .SCL archives are
// turned into a fresh .TRD when they're inserted.
#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

class BetaDisk {
public:
    bool insert(const uint8_t* d, size_t dlen, bool scl, std::string& err);
    void eject() { image.clear(); modified = false; }
    bool loaded() const { return !image.empty(); }
    bool modified = false;
    const std::vector<uint8_t>& trd() const { return image; }

    void reset();
    // reg 0-3: command/status, track, sector, data (ports 1F/3F/5F/7F); 4: system (FF).
    uint8_t in(int reg);
    void out(int reg, uint8_t v);
    void tick(int t);
    bool busy() const { return mode != 0; }

    // A few registers for save states.
    uint8_t track = 0, sector = 1, data = 0, system = 0;
    int headCyl = 0;

    static bool sclToTrd(const uint8_t* d, size_t len, std::vector<uint8_t>& out, std::string& err);

private:
    std::vector<uint8_t> image;
    int cyls = 80, sides = 2;

    uint8_t status = 0, cmd = 0;
    int mode = 0;        // 0 idle, 1 type I delay, 2 reading, 3 writing, 4 read address, 5 write track, 6 start delay
    int pending = 0;     // what mode 6 turns into
    int delay = 0;
    bool drq = false, intrq = false, indexIrq = false;
    int idx = 0, len = 0;
    uint8_t buf[6250];
    int wtCount = 0, wtState = 0, wtSector = 0;
    int stepDir = 1;
    uint32_t clock = 0;
    int nextId = 0;

    int drive() const { return system & 3; }
    int side() const { return (system & 0x10) ? 0 : 1; }
    bool ready() const { return drive() == 0 && loaded(); }
    int offset(int sec) const;
    void done(uint8_t extra);
    void startRead();
    void command(uint8_t c);
};
