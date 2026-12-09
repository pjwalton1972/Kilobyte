// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A Hayes-compatible "WiFi modem" on the emulated computer's serial port, as
// in the Android app (WifiModem.kt): ATDT host:port opens a TCP connection
// (telnet BBSes), +++ returns to command mode, ATH hangs up.
#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class Modem {
public:
    struct Entry { std::string name, host; int port; };
    std::vector<Entry> phonebook;

    ~Modem();
    // Bytes from the computer in; bytes for the computer back. Once a frame.
    std::vector<uint8_t> exchange(const std::vector<uint8_t>& fromMachine);
    bool carrier() const { return connected; }
    void hangUp();
    void dial(const std::string& host, int port);

private:
    std::mutex lock;
    std::vector<uint8_t> toMachine, outBuf;
    std::string line, lastDial;
    std::atomic<int> sock{-1};
    std::atomic<bool> online{false}, connected{false}, dialling{false};
    std::atomic<int> generation{0};
    bool echo = true, verbose = true, quiet = false, telnet = true;
    int plusCount = 0;
    uint64_t lastDataTime = 0, plusTime = 0;

    void input(int b, uint64_t now);
    void command(const std::string& s);
    void info();
    void reply(const char* text, int code);
    void push(const void* p, size_t n);
    void push(const std::string& s) { push(s.data(), s.size()); }
    void reader(int fd, int gen);
    void negotiate(int cmd, int opt);
    void sendRaw(const uint8_t* p, size_t n);
};
