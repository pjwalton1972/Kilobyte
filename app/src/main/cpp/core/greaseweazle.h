// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A Greaseweazle (Keir Fraser's USB floppy controller) on a serial port: its
// command protocol, as its host tools (greaseweazle/usb.py) speak it. Opens
// the port, selects a drive on the IBM/PC or Shugart bus, seeks, and reads
// and writes a track's flux: times between flux changes in sample ticks.
//
// Blocking calls, meant for a thread of their own. Mac and Linux (POSIX serial
// ports); elsewhere open() says it can't.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class Greaseweazle {
public:
    ~Greaseweazle() { close(); }

    // A port name ("/dev/cu.usbmodem..."), or "" for the first Greaseweazle found.
    bool open(const std::string& port, std::string& err);
    void close();
    bool isOpen() const { return fd >= 0; }
    std::string portName() const { return port; }
    std::string description() const;          // "Greaseweazle V4.1, firmware 1.5"
    uint32_t sampleFreq() const { return freq; }

    // The drive: bus 1 = IBM/PC (units 0 = A, 1 = B), 2 = Shugart (units 0-3).
    bool selectDrive(int bus, int unit, std::string& err);
    bool motor(bool on);
    // The head's step rate (us a track) and settling time (ms) after a seek.
    bool setStepRate(int stepUs, int settleMs, std::string& err);
    void deselect();
    bool seek(int cyl, std::string& err);
    bool head(int h, std::string& err);
    // revs revolutions; flux = ticks between changes; index = each index pulse, in ticks from the start
    bool readFlux(int revs, std::vector<uint32_t>& flux, std::vector<uint32_t>& index, std::string& err);
    // One revolution's flux written from the index to the index.
    bool writeFlux(const std::vector<uint32_t>& flux, std::string& err);
    bool writeProtected();

    // Ports that might be Greaseweazles (USB modems).
    static std::vector<std::string> candidatePorts();

private:
    int fd = -1;
    std::string port;
    uint32_t freq = 72000000;
    int major = 0, minor = 0, hwModel = 0, hwSub = 0;
    int curUnit = 0;

    bool openPort(const std::string& p, std::string& err);
    bool setBaud(int baud);
    bool writeAll(const uint8_t* d, size_t n);
    bool readAll(uint8_t* d, size_t n, int timeoutMs = 3000);
    bool cmd(const std::vector<uint8_t>& c, std::string& err, int timeoutMs = 3000);
    bool getInfo(std::string& err);
    bool resetComms();
    static std::string ackText(int code);
};
