// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A real floppy in a real drive, through a Greaseweazle, standing in for a
// disc image: the emulated disc controller sees a flat image (tracks, then
// sides, then sectors of 256 bytes, as an Acorn DSD or ADFS L is laid out)
// whose tracks are read off the disc the first time they're wanted, and
// written back to it, a whole track at a time, soon after they change.
//
// A thread of its own does the slow work. The emulator asks ready(track, side)
// before it touches a track and waits (keeps its controller busy) while that
// says no; after writing sectors it calls wrote(track, side).
#pragma once
#include "fluxcodec.h"
#include "greaseweazle.h"
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class LiveDisc {
public:
    struct Config {
        std::string port;          // "" = the first Greaseweazle found
        int bus = 1;               // 1 IBM/PC (unit 0 = A, 1 = B), 2 Shugart (units 0-3)
        int unit = 0;
        bool drive80 = true;       // an 80-track drive (40-track discs are double-stepped)
    };
    ~LiveDisc() { disconnect(); }

    // Reads the disc's first track to see what it is, sizes image to fit, and starts the thread.
    bool connect(const Config& c, std::vector<uint8_t>* image, std::string& err);
    void disconnect();             // writes anything still waiting first
    bool connected() const { return thread.joinable(); }
    void reread();                 // forget what's been read (another disc in the drive)

    bool mfm() const { return isMfm; }             // can change when another disc goes in
    int sides() const { return nSides; }
    int tracks() const { return nTracks; }
    int sectorsPerTrack() const { return spt; }
    bool writeProtected() const { return wprot; }
    bool blank() const { return unrecognised; }
    // A file to log what's read and written (for finding out what went wrong); "" for none.
    static void setLogFile(const std::string& path);
    static std::string logFile();
    static void logLine(const char* text);
    std::string status() const;

    // The emulator's side, on its own thread.
    bool ready(int track, int side);                   // false: it's being read, ask again soon
    bool hasSector(int track, int side, int sector);   // after ready()
    bool canWrite(int track, int side);                // after ready()
    void wrote(int track, int side);
    // The BBC formatted a track: its sectors (IDs and data, in order) to go on the disc.
    // False if the disc is write protected.
    bool noIndex() const { return lostIndex.load(); }     // the disc isn't turning, or isn't there
    bool formatTrack(int track, int side, const std::vector<flux::Sector>& secs, bool mfm);
    // Whether what the BBC wrote to that track is on the disc now (or couldn't be put there):
    // the controller waits for this after formatting a track, as a real one would.
    bool settled(int track, int side);

    // Where a sector is in the image: room for 16 sectors a track, both sides, whatever the disc.
    int offset(int track, int side, int sector) const { return ((track * 2 + side) * 16 + sector) * 256; }
    static constexpr size_t IMAGE_SIZE = size_t(84) * 2 * 16 * 256;

private:
    enum : uint8_t { UNREAD, WANTED, READ };
    static constexpr int MAXT = 84 * 2;
    struct Track {
        std::atomic<uint8_t> state{UNREAD};
        std::atomic<uint32_t> present{0};              // a bit for each sector read well
        std::atomic<uint32_t> gen{0};                  // counts the emulator's writes
        std::atomic<uint32_t> savedGen{0};
        std::atomic<long long> lastWrite{0};
        std::atomic<long long> readAt{0};              // when an incomplete read finished (0 = it was complete)
        std::atomic<bool> urgent{false};               // write it back at once (formatted: the BBC is waiting)
        bool standard = false;                         // all its sectors, 256 bytes each: safe to write back whole
        std::vector<flux::Sector> ids;                 // each sector's ID and mark, as read
    };

    Greaseweazle gw;
    Config cfg;
    std::vector<uint8_t>* image = nullptr;
    std::atomic<bool> isMfm{false}, doubleStep{false}, redetect{false};
    bool unrecognised = false;                         // track 0 wasn't a BBC disc (blank, perhaps)
    bool wprot = false;
    std::atomic<int> nSides{2}, nTracks{80}, spt{10};
    double rpm = 300;
    Track trk[MAXT];
    int8_t formatMfm[MAXT];                            // a newly formatted track's density, till it's written (-1 none)
    std::thread thread;
    std::atomic<bool> running{false}, flushAll{false};
    mutable std::mutex m;
    std::condition_variable cv;
    std::string lastError, activity;
    long long lastAccess = 0;
    std::atomic<long long> lastAsked{0};              // when the emulator last wanted a track
    bool cached = false;                               // tracks are held from before the motor stopped
    bool motorOn = false;
    int curCyl = -1;

    std::atomic<bool> lostIndex{false};
    bool startAgain(std::string& err);
    void run();
    bool detect(std::string& err);      // what kind of disc is in (from track 0)
    bool readCylinder(int t, std::string& err);
    bool readTrack(int t, int side, int tries, std::vector<flux::Sector>& out, bool mfmEnc, std::string& err, int revs = 2);
    bool writeTrack(int t, int side, std::string& err);
    bool spinUp(std::string& err);
    bool seekTo(int t, int side, std::string& err);
    void setActivity(const std::string& s);
    static long long nowMs();
    void log(const char* fmt, ...);
    static std::string describe(const std::vector<flux::Sector>& secs);
};
