// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// NEC uPD765 floppy disk controller with .DSK disk images (standard and
// extended CPCEMU formats). Used by the Amstrad CPC 6128, later the +3.
#pragma once
#include <cstdint>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

class Disk {
public:
    struct Sector {
        uint8_t c = 0, h = 0, r = 0, n = 2, st1 = 0, st2 = 0;
        std::vector<uint8_t> data;
    };
    struct Track {
        std::vector<Sector> sectors;
        uint8_t filler = 0xE5;
    };

    bool load(const uint8_t* d, size_t len, std::string& err);
    std::vector<uint8_t> save() const;            // extended DSK
    Track* track(int cyl, int side);
    int tracks() const { return numTracks; }
    int sides() const { return numSides; }
    bool modified = false;

private:
    int numTracks = 0, numSides = 1;
    std::vector<Track> trk;                       // index = cyl * sides + side
};

class Fdc765 {
public:
    void reset();
    void insert(int drive, std::unique_ptr<Disk> d) { disk[drive & 1] = std::move(d); }
    void eject(int drive) { disk[drive & 1].reset(); }
    Disk* drive(int n) { return disk[n & 1].get(); }

    uint8_t readStatus() const;
    uint8_t readData();
    void writeData(uint8_t v);
    void setMotor(bool on) { motor = on; }
    bool motorOn() const { return motor; }

    int cylinder(int drive) const { return pcn[drive & 1]; }
    void setCylinder(int drive, int c) { pcn[drive & 1] = c; }

private:
    enum Phase { CMD, EXEC_READ, EXEC_WRITE, RESULT } phase = CMD;
    std::unique_ptr<Disk> disk[2];
    bool motor = false;
    std::vector<uint8_t> cmd, result, buf;
    size_t cmdLen = 0, resPos = 0, bufPos = 0;
    int pcn[2] = {0, 0};
    int idIndex[2] = {0, 0};
    bool intPending = false;
    uint8_t intSt0 = 0, intPcn = 0;

    // state of the read/write/format in progress
    int opDrive = 0, opSide = 0, opCyl = 0;
    uint8_t opH = 0, opR = 0, opN = 0, opEot = 0;
    struct Target { Disk::Sector* s; size_t len; };
    std::vector<Target> writeTargets;

    void execute();
    void finish(uint8_t st0, uint8_t st1, uint8_t st2, uint8_t c, uint8_t h, uint8_t r, uint8_t n);
    void readData(bool deleted);
    void writeDataCmd();
    void finishWrite();
    void formatTrack();
    void finishFormat();
    bool ready(int d) const { return disk[d & 1] != nullptr; }
};
