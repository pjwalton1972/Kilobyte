// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Torch's Manta board: a SCSI target with the Triple X's hard disc (unit 0)
// and floppy drive (unit 2). A key disc is a 720K floppy whose last track has
// sixteen 128-byte sectors with the computer's serial number.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "../../core/bigdisk.h"

struct Manta {
    BigDisk hard;
    // the floppy: its 512-byte sectors in order, and the key disc's last track
    std::vector<uint8_t> floppy, special;
    bool floppyChanged = false, floppyIn = false, floppyWritable = true;
    bool small = false;                         // 128-byte sectors chosen (MODE SELECT)

    // what the SCSI chip's bus asks of a target
    bool dataOut = false;
    uint8_t status = 0;
    bool present() const { return hard.present() || floppyIn; }
    void startCommand() { cdbLen = 0; want = 6; buf.clear(); pos = 0; dataOut = false; outTo = -1; status = 0; }
    size_t dataLeft() const { return buf.size() - pos; }
    uint8_t dataIn() { return pos < buf.size() ? buf[pos++] : 0; }
    void dataOutByte(uint8_t b) { if (pos < buf.size()) buf[pos++] = b; if (pos == buf.size()) finishOut(); }
    bool commandByte(uint8_t b) {
        if (!cdbLen) { int g = b >> 5; want = g == 1 || g == 2 ? 10 : g == 5 ? 12 : 6; }
        if (cdbLen < 16) cdb[cdbLen] = b;
        if (++cdbLen < want) return false;
        execute();
        return true;
    }
    bool loadFloppy(const uint8_t* d, size_t n, bool imd, std::string& err);
    void ejectFloppy() { floppy.clear(); special.clear(); floppyIn = floppyChanged = false; small = false; }
    void removeHard() { hard.close(); }
    // The serial number on a key disc (0 if it isn't one).
    uint32_t serialNumber() const {
        return special.size() >= 36 && !memcmp(special.data(), "KRN, CMB & PRW are the greatest", 31)
            ? uint32_t(special[32]) << 24 | special[33] << 16 | special[34] << 8 | special[35] : 0;
    }
    uint64_t commands = 0;                      // counts, for the disc light

private:
    uint8_t cdb[16] = {};
    int cdbLen = 0, want = 6;
    std::vector<uint8_t> buf;
    size_t pos = 0;
    int outTo = -1;                             // 0 hard disc, 2 floppy, 3 MODE SELECT
    uint32_t outLba = 0;
    uint8_t senseKey = 0, asc = 0;
    void sense(uint8_t key, uint8_t code) { senseKey = key; asc = code; status = key ? 2 : 0; }
    void execute();
    void finishOut();
    bool readFloppy(uint32_t lba, uint32_t n);
};
