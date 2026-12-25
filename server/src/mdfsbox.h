// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// SJ Research's MDFS file server box, emulated as hardware (Kilobyte's Mdfs:
// a Z80, its SIO on the Econet, a floppy and a SCSI hard disc) and running
// SJ's own software from its system floppy. Its serial port, where SJ's
// utility program talks in utility mode, is the admin page's terminal.
//
// Its files, in the data folder's mdfs/: sj-mdfs103.rom (the 8K boot ROM),
// system.dsk (the 800K system floppy, written back as the server changes it),
// hd.img (a SCSI hard disc, if made), settings.bin (its clock chip's memory:
// SJ's settings, such as the station number) and printer.txt.
#pragma once
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

class Mdfs;

class MdfsBox {
public:
    enum State { Off, NeedsFiles, Running, Utility, Failed };
    explicit MdfsBox(const std::string& dir);
    ~MdfsBox();

    std::vector<std::string> missing() const;
    // Start as the file server, or in utility mode (SJ's menu on the terminal).
    void start(int station, bool utility);
    void stop();
    // A new SCSI hard disc (MB): the box restarts in utility mode to format it.
    bool makeHardDisc(int mb, std::string& err);
    // Take the hard disc out: its image is kept beside it (hd.img.old), and the box restarts without it.
    bool removeHardDisc(std::string& err);
    bool hasHardDisc() const;

    // The front panel's key: SYST for the system manager's work, else RUN. False if it isn't up yet.
    bool turnKey(bool syst);
    bool atSyst() const;

    void slice(long cycles);              // run it (at 6 MHz)
    void flush();

    State state() const { return st; }
    std::string stateText() const;
    std::string message() const { return msg; }
    int station() const;
    // What its serial port has sent: from offset 'from' (the reply's end is
    // the next offset); old text is dropped beyond 64K.
    std::string terminal(size_t from, size_t& next) const;
    void type(const std::string& text);

    static long hz();

private:
    std::string dir;
    std::unique_ptr<Mdfs> box;
    State st = Off;
    std::string msg;
    int wantStation = 252;
    mutable std::recursive_mutex m;
    std::string serial;                   // the terminal's text
    size_t serialBase = 0;                // the offset of serial[0]
    FILE* printer = nullptr;
    long flushTimer = 0;
    uint8_t saved[64] = {};
    bool settingsKnown = false;
    bool lastUtility = false;
    long wake = 0;                        // utility mode: RETURN after this many cycles (it sets its speed from one)
    size_t wakeFrom = 0;                  // where the terminal was when the box started

    std::string path(const char* f) const { return dir + "/" + f; }
    void boot(bool utility, bool keep);
    void saveSettings();
};
