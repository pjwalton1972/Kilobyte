// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Amcom's E-Net file server: a BBC Model B running Amcom's WFS ROM with its
// own Winchester, as Kilobyte runs it. It starts in *REPORT, the network
// monitor, which is the admin page's console.
//
// Its files, in the data folder's enet/: amcom-wfs634b.rom (WFS 6.34B) and
// enet.dat (the Winchester: a new one has the manager, user 00, with the
// password given).
#pragma once
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

class Bbc;

class EnetServer {
public:
    enum State { Off, NeedsFiles, Running, Failed };
    EnetServer(const std::string& dataDir);
    ~EnetServer();

    std::vector<std::string> missing() const;
    bool hasDisc() const;
    bool makeDisc(int mb, const std::string& password, std::string& err);
    void start(int station);
    void stop();
    void frame();
    void flush();

    State state() const { return st; }
    std::string stateText() const;
    std::string message() const { return msg; }
    std::vector<std::string> screen(int* cursorRow = nullptr) const;
    void type(const std::string& text);
    void keepNetTime(bool on);
    // Its network chip (the station that sends its frames), or null.
    class EconetStation* adlc() const;

    // Users, from the Winchester's user table (sector 8: a 32-byte record each,
    // users 00 to &47): password (bytes 0-3), priority (4), the home
    // catalogue's sector (5-6), a name (8-15; a user exists when byte 8 isn't 0).
    struct User { int number, priority, home, sizeK; std::string name, homeName; };
    bool users(std::vector<User>& out, std::string& err);
    // A new user: WFS makes the home subdisc (*DEFSUB, typed at the server's
    // console after *LOGON 00 with the manager's password), then the user is
    // made its owner and their record is written. It runs over a few seconds:
    // busy() and jobMessage() say how it went.
    bool addUser(int number, const std::string& name, const std::string& password, int priority, int sizeK,
                 const std::string& managerPassword, std::string& err);
    // Change a user's password and/or priority (empty / -1 to leave), or remove
    // their record (their home subdisc and its files stay).
    bool editUser(int number, const std::string& password, int priority, std::string& err);
    bool removeUser(int number, std::string& err);
    bool busy() const;
    std::string jobMessage() const;

private:
    std::string data, dir;
    std::unique_ptr<Bbc> bbc;
    State st = Off;
    std::string msg;
    int stn = 251;
    mutable std::mutex m;
    int flushTimer = 0;
    FILE* printer = nullptr;              // the server BBC's printer: enet/printer.txt
    std::string disc() const { return dir + "/enet.dat"; }
public:
    std::string printoutPath() const { return dir + "/printer.txt"; }
private:
    void startLocked(int station);
    // Stops the BBC (its Winchester written out), runs fn on the image, and starts it again.
    bool patchDisc(const std::function<bool(std::vector<uint8_t>&, std::string&)>& fn, std::string& err);
    void jobStep();
    struct Job {
        int step = -1, wait = 0, number = 0, priority = 0, sizeK = 32;
        std::string name, password, manager, sub;
    } job;
    std::string jobMsg;
};
