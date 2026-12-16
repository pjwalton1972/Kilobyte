// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Acorn's Level 3 file server, run as Acorn ran it: on a BBC Model B with a
// 6502 Second Processor and a Winchester, here emulated. The server installs
// it on a new hard disc (with WFSInit) and starts it (answering its date,
// time, drives and stations questions), then leaves it running; its screen
// and keyboard are the admin page's console.
#pragma once
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

class Bbc;

class Level3 {
public:
    enum State { Off, NeedsFiles, Installing, Starting, Running, Failed };

    // dataDir holds roms/ (the BBC's ROMs), level3/ (Acorn's Level 3 files)
    // and the hard disc, level3.hdf.
    explicit Level3(const std::string& dataDir);
    ~Level3();

    // The ROMs and Level 3 files that are missing (empty = none).
    std::vector<std::string> missing() const;
    bool installed() const;               // the hard disc exists

    // Start on the given station (installing first if there's no disc yet).
    void start(int station, int stations, const std::string& discName);
    void stop();
    // Make a new disc (the old one is kept as level3.hdf.old) and start again.
    void reinstall(int station, int stations, const std::string& discName);

    // One 20 ms frame of the emulated BBC (call 50 times a second).
    void frame();

    State state() const { return st; }
    std::string stateText() const;
    std::string message() const { return msg; }
    int station() const { return stn; }
    // The console: the screen's 25 lines and the line the cursor is on.
    std::vector<std::string> screen(int* cursorRow = nullptr) const;
    void type(const std::string& text);    // keys, \r for RETURN
    void flush();                          // write the hard disc out now

private:
    std::string dir;
    std::unique_ptr<Bbc> bbc;
    State st = Off;
    std::string msg;
    int stn = 254, users = 20;
    std::string name = "LEVEL3";
    mutable std::mutex m;
    int flushTimer = 0;

    // A script: wait for a prompt where the cursor is (or text anywhere on
    // the screen), then type the answer.
    struct Step { std::string prompt; std::string answer; bool anywhere = false; };
    std::vector<Step> script;
    size_t stepAt = 0;
    int stepFrames = 0, stepTimeout = 0;
    enum { NONE, INSTALL, BOOT } scriptKind = NONE;

    bool boot();
    bool makeDisc();
    void runInstall();
    void runBoot();
    void scriptFrame();
    std::vector<uint8_t> romSet() const;
    std::string disc() const { return dir + "/level3.hdf"; }
};
