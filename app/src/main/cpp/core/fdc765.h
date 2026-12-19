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
    // The drives only say they're ready (sense drive status) while their motor
    // turns: the PCW9512's BIOS waits for that after switching it off.
    bool readyNeedsMotor = false;
    bool readyInterrupts = false;   // report READY changes with an interrupt (the PCW's BIOS notices disc changes so)
    bool motorOn() const { return motor; }

    // The INT line (the CPC leaves it unconnected; the PCW wires it to INT or
    // NMI): a seek or recalibrate finished, a byte waiting in the execution
    // phase (non-DMA mode), or a read, write or format's result waiting.
    bool irq() const { return seekDone() >= 0 || (execWait <= 0 && (phase == EXEC_READ || phase == EXEC_WRITE || (phase == RESULT && execResult))); }
    // Timed seeks (the PCW): a seek's interrupt comes after the head has moved,
    // stepT CPU cycles a track; tick() moves time on. Untimed (the CPC), it is
    // there at once.
    void setStepTime(int t) { stepT = t; }
    // An 80-track drive (the PCW8512's drive B): the head can go to track 79,
    // and a 40-track disc's track n lies under tracks 2n and 2n + 1, so the
    // BIOS double-steps for it. 0: the drive follows the disc.
    void setDriveTracks(int drive, int t) { driveTracks[drive & 1] = t; }
    void tick(int dt) {
        for (int i = 0; i < 4; i++) if (seekWait[i] > 0) seekWait[i] -= dt;
        if (execWait > 0) execWait -= dt;
        if (readyInterrupts && phase == CMD && cmd.empty()) {
            // The 765 polls the drives while idle: a READY line that changes (a disc put in
            // or taken out, a motor coming up to speed) interrupts, ST0 = C0h + the drive.
            for (int d = 0; d < 2; d++) {
                bool r = ready(d) && (motor || !readyNeedsMotor);
                if (r == lastReady[d]) continue;
                lastReady[d] = r;
                if (!intPending[d]) { intPending[d] = true; intSt0[d] = uint8_t(0xC0 | d | (r ? 0 : 0x08)); intPcn[d] = uint8_t(pcn[d]); seekWait[d] = 0; }
            }
        }
    }
    // the first drive whose seek or recalibrate has ended with its interrupt not yet sensed
    int seekDone() const { for (int i = 0; i < 4; i++) if (intPending[i] && seekWait[i] <= 0) return i; return -1; }
    // Terminal count: end a read or write early, as a normal finish.
    void terminalCount();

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
    // each drive seeks on its own: its own time left, interrupt, ST0 and cylinder
    bool intPending[4] = {};
    bool lastReady[2] = {};
    bool execResult = false;
    int stepT = 0, seekWait[4] = {}, execWait = 0;
    int driveTracks[2] = {0, 0};
    int discTrack(int d) const {
        int c = pcn[d & 1];
        return driveTracks[d & 1] >= 80 && disk[d & 1] && disk[d & 1]->tracks() <= 42 ? c / 2 : c;
    }   // execWait: finding the sector
    bool tcLate = false;            // a read or write's data all moved; TC may still come
    uint8_t intSt0[4] = {}, intPcn[4] = {};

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
