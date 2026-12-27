// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A real Amiga floppy in a real 3.5" drive, through a Greaseweazle, for the
// emulated Amiga to use as DF0: or DF1:. (The BBC's discs have livedisc.h.)
//
// The Amiga reads and writes raw MFM, so what goes between is a track's cells
// from one index pulse to the next. AmigaDOS tracks are put together again from
// their sectors, clean; any other track (a game's own format) is given as read.
//
// A thread of its own does the slow work: the track that's wanted, then ones
// waiting to be written, then the next ones along before they're asked for.
#pragma once
#include "amigamfm.h"
#include "greaseweazle.h"
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class LiveTracks {
public:
    using Cells = amigamfm::Cells;
    using Ptr = std::shared_ptr<const Cells>;
    static constexpr int CYLS = 84;

    ~LiveTracks() { disconnect(); }
    // bus and unit as Greaseweazle::selectDrive. An empty drive will do: a disc can go in later.
    bool connect(const std::string& port, int bus, int unit, std::string& err);
    void disconnect();                                   // writes anything still waiting first
    bool connected() const { return thread.joinable(); }
    std::string status() const;

    // ---- the emulator's side. Null while a track is on its way: ask again soon.
    Ptr get(int cyl, int side);
    // The Amiga has written to this track: what it is now, and the cell it started writing at.
    void wrote(int cyl, int side, Ptr cells, size_t start);
    bool unsure() const { return suspect.load(); }        // the disc may not be the one it was: ask with get() before using a track
    bool discIn() const { return present.load(); }
    bool writeProtected() const { return wprot.load(); }
    int changes() const { return changed.load(); }       // goes up each time a disc goes in or out
    void looked() { asked = nowMs(); probe = true; }     // the Amiga stepped the head, to see if there's a disc now
    void busy() { asked = nowMs(); }                     // the Amiga's motor is on: keep the real one going
    void discChanged();                                  // someone says so

    // ---- copying the whole disc to an .ADF
    void copyStart();
    void copyStop() { copying = false; }
    // Tracks done of 160, and sectors that couldn't be read; at 160, adf has it. -1: not copying.
    int copyProgress(std::vector<uint8_t>* adf, int& badSectors);

private:
    struct T {
        Ptr cells;                                       // null: not read yet
        bool standard = false;                           // all eleven sectors read well
        amigamfm::Track sectors;
        uint32_t gen = 0, saved = 0;                     // writes by the Amiga, and those on the disc
        size_t start = 0;
        long long written = 0;
        int errors = 0;                                  // sectors missing or bad
    };
    Greaseweazle gw;
    int bus = 1, unit = 0;
    std::vector<T> trk{size_t(CYLS * 2)};
    std::thread thread;
    std::atomic<bool> running{false}, present{false}, wprot{false}, probe{false}, copying{false}, recheck{false};
    std::atomic<int> changed{0};
    std::atomic<long long> asked{0};
    mutable std::mutex m;
    std::condition_variable cv;
    std::string lastError, activity;
    int curCyl = -1, lastTrack = 0, copyAt = 0;
    int wanted = -1;                                     // the track the Amiga's head is over, and since when
    long long wantedAt = 0;
    bool motorOn = false, chgWorks = false;              // chgWorks: pin 34 says when the disc's been out (PC drives)
    std::atomic<bool> suspect{false};                    // the motor has stopped since the tracks were read
    double rpm = 300;

    void run();
    bool spinUp(std::string& err);
    bool readTrack(int tr, amigamfm::Track& t, Ptr& raw, std::string& err);
    bool fetch(int tr);
    bool store(int tr);
    bool sameDisc();
    void newDisc(bool in);
    bool stillIn();
    bool freshStart(std::string& err);
    bool startAgain(std::string& err);
    void motorOff();
    void say(const std::string& s);
    static long long nowMs();
};
