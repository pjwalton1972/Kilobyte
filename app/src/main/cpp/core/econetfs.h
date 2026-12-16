// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A built-in Econet file server (Acorn FS protocol, as spoken by NFS 3 and
// ANFS 4) serving a folder on the phone. It sits on the virtual Econet as a
// station of its own (254 by default) and does the four-way handshake itself.
//
// Files keep their load and execution addresses in ".inf" files beside them
// (the usual convention for Acorn files on other computers). Anyone can log
// on with any name; everyone shares the folder, which is "$".
#pragma once
#include <cstdint>
#include <cstdio>
#include <deque>
#include <map>
#include <string>
#include <vector>
#include "econet.h"

class EconetFileServer : public EconetStation {
public:
    EconetFileServer();
    ~EconetFileServer() override;

    // Serve this folder (empty = switch the server off).
    void serve(const std::string& folder, uint8_t station = 254);
    const std::string& folder() const { return root; }

    uint8_t econetId() const override { return root.empty() ? 0 : id; }
    void econetReceive(const std::vector<uint8_t>& f) override;
    void econetTick(int cycles) override;
    bool selfClocked() const override { return false; }

private:
    uint8_t id = 254;
    std::string root;

    // ---- the link layer: four-way handshakes in and out
    struct Incoming { bool waiting = false; uint8_t ctrl = 0, port = 0; int timer = 0; };
    std::map<uint8_t, Incoming> incoming;             // by the sending station
    struct Outgoing { uint8_t stn, ctrl, port; std::vector<uint8_t> data; };
    std::deque<Outgoing> outq;
    enum { TX_IDLE, TX_SCOUT, TX_DATA } txState = TX_IDLE;
    int txTimer = 0, txTries = 0, txGap = 0;
    // Acknowledgements wait a moment, as a real server takes time to answer
    // (clients set up Tube transfers in that time).
    std::deque<std::pair<int, std::vector<uint8_t>>> later;
    void send(const std::vector<uint8_t>& f) { Econet::net().transmit(this, f); }
    void startTx();
    void reply(uint8_t stn, uint8_t port, uint8_t ctrl, const std::vector<uint8_t>& data) { outq.push_back({stn, ctrl, port, data}); }

    // ---- the file server
    struct Handle {
        bool used = false, dir = false, write = false;
        std::string path;             // host path
        FILE* f = nullptr;
        uint32_t ptr = 0;
        int seq = 2;                  // last sequence bit seen (2 = none yet)
    };
    struct Session {
        bool loggedOn = false;
        std::string user;
        Handle h[8];
        int urd = 0, csd = 0, lib = 0;           // handle numbers 1-8
        uint8_t boot = 0;
        bool system = true;                       // may write anywhere (without a user file, everyone may)
        std::string home;                         // with a user file: the user's own directory (host path)
    };
    // SJ Research MDFS's user file, $.%PASSWORDS: a 64-byte header, then a
    // 64-byte record per user (name, password, boot option, flags, URD and
    // library), ended by &FF; URD and library are strings after the records.
    struct MdfsUser { int index; std::string name, pass, urd, lib; uint8_t boot, flags; };
    bool mdfsUsers(std::vector<MdfsUser>& users, std::vector<uint8_t>* raw = nullptr);
    std::string mdfsPath(const std::string& acorn);   // an Acorn path from the file ("$.X", ":DISC.$.X")
    bool mayWrite(Session& s, const std::string& path);
    bool mayRead(Session& s, const std::string& path);
    std::map<uint8_t, Session> sessions;
    struct Bulk { bool used = false; uint8_t stn, ackPort, replyPort, ctrl; std::string path; int handle = 0; uint32_t length, got; FILE* f = nullptr; };
    Bulk bulk[16];                                    // ports &A0-&AF
    std::map<uint8_t, uint8_t> bootOpt;               // per station

    void command(uint8_t stn, uint8_t ctrl, const std::vector<uint8_t>& d);
    void bulkData(uint8_t stn, uint8_t port, uint8_t ctrl, const std::vector<uint8_t>& d);
    void error(uint8_t stn, uint8_t port, uint8_t code, const char* msg, uint8_t ctrl = 0x80);
    void ok(uint8_t stn, uint8_t port, std::vector<uint8_t> extra = {}, uint8_t ctrl = 0x80, uint8_t code = 0);
    void cli(Session& s, uint8_t stn, uint8_t port, const std::vector<uint8_t>& d);
    std::map<std::string, std::string> passwords();
    std::string password(const std::string& user);
    void setPassword(const std::string& user, const std::string& pass);

    // ---- names and paths
    int newHandle(Session& s, const std::string& path, bool dir, FILE* f, bool write);
    void closeHandle(Session& s, int n);
    static int handleNo(uint8_t mask);                // a handle byte (one bit per handle) to 1-8
    static uint8_t handleMask(int n) { return n ? uint8_t(1 << (n - 1)) : 0; }
    std::string dirOf(Session& s, uint8_t handle, int fallback);
    // Resolve an Acorn path relative to a directory: "" if a directory on the way is missing.
    // found says whether the last element exists; its host path is returned either way.
    std::string resolve(Session& s, const std::string& base, std::string name, bool& found, bool& isDir);
    std::string findIn(const std::string& dir, const std::string& acornName, bool wild);
    std::vector<std::string> listDir(const std::string& dir);    // host names, Acorn order
    static std::string acornName(const std::string& host);
    static std::string hostName(const std::string& acorn);
    static bool match(const std::string& pattern, const std::string& name);
    struct Info { uint32_t load = 0, exec = 0, length = 0; uint8_t access = 0x0F; bool dir = false; uint8_t day = 1, monthYear = 1; };
    Info info(const std::string& path);
    void setInfo(const std::string& path, uint32_t load, uint32_t exec, int access = -1);
    static std::string infPath(const std::string& path) { return path + ".inf"; }
    std::string acornPath(const std::string& host);  // "$.DIR.NAME"
    static std::string text(const std::vector<uint8_t>& d, size_t from);   // up to CR
    static void dateBytes(time_t t, uint8_t& day, uint8_t& monthYear);
};
