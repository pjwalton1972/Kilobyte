// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Greaseweazle protocol (see greaseweazle.h).
#include "greaseweazle.h"
#include <chrono>
#include <algorithm>
#include <cstring>
#include <utility>

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif
#if (defined(__APPLE__) && TARGET_OS_OSX) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__HAIKU__)
#define GW_POSIX 1
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#ifdef __APPLE__
#include <IOKit/serial/ioss.h>
#endif
#elif defined(_WIN32)
#define GW_WINDOWS 1
#include <windows.h>
#endif

namespace {
enum Cmd { GetInfo = 0, Seek = 2, Head = 3, SetParams = 4, GetParams = 5, Motor = 6, ReadFlux = 7, WriteFlux = 8, GetFluxStatus = 9,
           Select = 12, Deselect = 13, SetBusType = 14, Reset = 16, GetPin = 20 };
}

std::string Greaseweazle::ackText(int code) {
    static const char* t[] = {"Okay", "Bad command", "No index pulse (is a disc in the drive?)", "Track 0 not found (the head didn't reach track 0: check the drive setting, the cable and the step rate)",
                              "Flux overflow", "Flux underflow", "The disc is write protected", "No drive selected",
                              "No bus type set", "Invalid drive unit", "Invalid pin", "Invalid cylinder",
                              "Out of SRAM", "Out of Flash"};
    if (code >= 0 && code < int(sizeof t / sizeof *t)) return t[code];
    return "Error " + std::to_string(code);
}

std::string Greaseweazle::description() const {
    std::string m = hwModel == 1 ? "F1" : hwModel == 4 ? (hwSub ? "V4." + std::to_string(hwSub) : "V4") : hwModel == 7 ? "F7" : "";
    return "Greaseweazle" + (m.empty() ? std::string() : " " + m) + ", firmware " + std::to_string(major) + "." + std::to_string(minor);
}

#ifdef GW_POSIX

std::vector<std::string> Greaseweazle::candidatePorts() {
    std::vector<std::string> out;
#ifdef __HAIKU__
    const std::string dir = "/dev/ports/";
#else
    const std::string dir = "/dev/";
#endif
    DIR* d = opendir(dir.c_str());
    if (!d) return out;
    while (dirent* e = readdir(d)) {
        std::string n = e->d_name;
#ifdef __APPLE__
        if (n.rfind("cu.usbmodem", 0) == 0) out.push_back("/dev/" + n);
#else
        if (n.rfind(
#ifdef __HAIKU__
                    "usb",
#else
                    "ttyACM",
#endif
                    0) == 0) out.push_back(dir + n);
#endif
    }
    closedir(d);
    return out;
}

bool Greaseweazle::setBaud(int baud) {
    termios t{};
    if (tcgetattr(fd, &t) != 0) return false;
#ifdef __APPLE__
    // macOS: any rate through IOSSIOSPEED
    if (baud == 9600) { cfsetspeed(&t, B9600); return tcsetattr(fd, TCSANOW, &t) == 0; }
    speed_t s = speed_t(baud);
    return ioctl(fd, IOSSIOSPEED, &s) == 0;
#else
    // Linux: the standard rates only (10000 isn't one: B9600 is near enough to say "reset")
    cfsetspeed(&t, baud == 9600 ? B9600 : B19200);
    return tcsetattr(fd, TCSANOW, &t) == 0;
#endif
}

bool Greaseweazle::openPort(const std::string& p, std::string& err) {
    fd = ::open(p.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) { err = p + ": " + strerror(errno); return false; }
    termios t{};
    tcgetattr(fd, &t);
    cfmakeraw(&t);
    t.c_cflag |= CLOCAL | CREAD;
    t.c_cc[VMIN] = 0; t.c_cc[VTIME] = 0;
    cfsetspeed(&t, B9600);
    tcsetattr(fd, TCSANOW, &t);
    port = p;
    return true;
}

void Greaseweazle::close() {
    if (fd >= 0) { ::close(fd); fd = -1; }
}

bool Greaseweazle::writeAll(const uint8_t* d, size_t n) {
    while (n) {
        ssize_t w = ::write(fd, d, n);
        if (w < 0) {
            if (errno == EAGAIN || errno == EINTR) { pollfd pf{fd, POLLOUT, 0}; poll(&pf, 1, 1000); continue; }
            return false;
        }
        d += w; n -= size_t(w);
    }
    return true;
}

bool Greaseweazle::readAll(uint8_t* d, size_t n, int timeoutMs) {
    while (n) {
        pollfd pf{fd, POLLIN, 0};
        int r = poll(&pf, 1, timeoutMs);
        if (r <= 0) return false;
        ssize_t g = ::read(fd, d, n);
        if (g < 0) { if (errno == EAGAIN || errno == EINTR) continue; return false; }
        if (g == 0) return false;
        d += g; n -= size_t(g);
    }
    return true;
}

long Greaseweazle::readSome(uint8_t* d, size_t n, int timeoutMs) {
    for (;;) {
        pollfd pf{fd, POLLIN, 0};
        int r = poll(&pf, 1, timeoutMs);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return r;
        ssize_t g = ::read(fd, d, n);
        if (g < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        return g > 0 ? long(g) : -1;
    }
}

// Clear out a half-finished exchange: the host tools set 10000 baud, then 9600.
bool Greaseweazle::resetComms() {
    tcflush(fd, TCIOFLUSH);
    setBaud(10000);
    setBaud(9600);
    usleep(20000);
    tcflush(fd, TCIFLUSH);
    return true;
}

#elif defined(GW_WINDOWS)

// The COM ports there are, the USB ones first (Windows' own serial driver for USB devices, usbser).
std::vector<std::string> Greaseweazle::candidatePorts() {
    std::vector<std::string> usb, rest;
    HKEY k;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &k) != ERROR_SUCCESS) return usb;
    for (DWORD i = 0;; i++) {
        char name[256], value[256];
        DWORD nl = sizeof name, vl = sizeof value - 1, type = 0;
        if (RegEnumValueA(k, i, name, &nl, nullptr, &type, reinterpret_cast<BYTE*>(value), &vl) != ERROR_SUCCESS) break;
        if (type != REG_SZ) continue;
        value[vl] = 0;
        (strstr(name, "USBSER") || strstr(name, "usbser") ? usb : rest).push_back(value);
    }
    RegCloseKey(k);
    usb.insert(usb.end(), rest.begin(), rest.end());
    return usb;
}

bool Greaseweazle::setBaud(int baud) {
    DCB d{};
    d.DCBlength = sizeof d;
    if (!GetCommState(handle, &d)) return false;
    d.BaudRate = DWORD(baud);
    d.fBinary = TRUE; d.ByteSize = 8; d.Parity = NOPARITY; d.StopBits = ONESTOPBIT;
    d.fParity = d.fOutxCtsFlow = d.fOutxDsrFlow = d.fDsrSensitivity = d.fOutX = d.fInX = d.fNull = d.fAbortOnError = FALSE;
    d.fDtrControl = DTR_CONTROL_ENABLE; d.fRtsControl = RTS_CONTROL_ENABLE;
    return SetCommState(handle, &d) != 0;
}

bool Greaseweazle::openPort(const std::string& p, std::string& err) {
    HANDLE h = CreateFileA(("\\\\.\\" + p).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        err = p + (e == ERROR_ACCESS_DENIED ? " is in use by another program" : e == ERROR_FILE_NOT_FOUND ? " isn't there" : " couldn't be opened (error " + std::to_string(e) + ")");
        return false;
    }
    handle = h; fd = 0; port = p;
    SetupComm(h, 1 << 16, 1 << 16);
    if (!setBaud(9600)) { err = p + " isn't a serial port that can be set up"; close(); return false; }
    return true;
}

void Greaseweazle::close() {
    if (handle) { CloseHandle(handle); handle = nullptr; }
    fd = -1;
}

bool Greaseweazle::writeAll(const uint8_t* d, size_t n) {
    COMMTIMEOUTS t{};
    t.WriteTotalTimeoutConstant = 10000;
    if (!SetCommTimeouts(handle, &t)) return false;
    while (n) {
        DWORD w = 0;
        if (!WriteFile(handle, d, DWORD(n), &w, nullptr) || !w) return false;
        d += w; n -= w;
    }
    return true;
}

long Greaseweazle::readSome(uint8_t* d, size_t n, int timeoutMs) {
    // back at once with whatever is there, or with the first byte to come within the time
    COMMTIMEOUTS t{};
    t.ReadIntervalTimeout = MAXDWORD; t.ReadTotalTimeoutMultiplier = MAXDWORD; t.ReadTotalTimeoutConstant = DWORD(timeoutMs);
    DWORD g = 0;
    if (!SetCommTimeouts(handle, &t) || !ReadFile(handle, d, DWORD(n), &g, nullptr)) return -1;
    return long(g);
}

bool Greaseweazle::readAll(uint8_t* d, size_t n, int timeoutMs) {
    while (n) {
        long g = readSome(d, n, timeoutMs);
        if (g <= 0) return false;
        d += g; n -= size_t(g);
    }
    return true;
}

bool Greaseweazle::resetComms() {
    PurgeComm(handle, PURGE_RXCLEAR | PURGE_TXCLEAR | PURGE_RXABORT | PURGE_TXABORT);
    setBaud(10000);
    setBaud(9600);
    Sleep(20);
    PurgeComm(handle, PURGE_RXCLEAR);
    return true;
}

#else   // no serial ports here

long Greaseweazle::readSome(uint8_t*, size_t, int) { return -1; }

std::vector<std::string> Greaseweazle::candidatePorts() { return {}; }
bool Greaseweazle::setBaud(int) { return false; }
bool Greaseweazle::openPort(const std::string&, std::string& err) { err = "Greaseweazles aren't supported on this system yet"; return false; }
void Greaseweazle::close() { fd = -1; }
bool Greaseweazle::writeAll(const uint8_t*, size_t) { return false; }
bool Greaseweazle::readAll(uint8_t*, size_t, int) { return false; }
bool Greaseweazle::resetComms() { return false; }

#endif

bool Greaseweazle::cmd(const std::vector<uint8_t>& c, std::string& err, int timeoutMs) {
    if (!writeAll(c.data(), c.size())) { err = "Couldn't write to the Greaseweazle"; return false; }
    uint8_t r[2];
    if (!readAll(r, 2, timeoutMs)) {
        err = "The Greaseweazle didn't answer";
        resetComms();                                    // so a late answer can't confuse the next command
        return false;
    }
    if (r[0] != c[0]) { err = "The Greaseweazle answered out of step"; resetComms(); return false; }
    if (r[1]) { err = ackText(r[1]); return false; }
    return true;
}

bool Greaseweazle::getInfo(std::string& err) {
    if (!cmd({GetInfo, 3, 0}, err)) return false;
    uint8_t b[32];
    if (!readAll(b, 32)) { err = "No information from the Greaseweazle"; return false; }
    major = b[0]; minor = b[1];
    bool mainFirmware = b[2] != 0;
    freq = uint32_t(b[4] | b[5] << 8 | b[6] << 16 | uint32_t(b[7]) << 24);
    hwModel = b[8]; hwSub = b[9];
    if (!mainFirmware) { err = "The Greaseweazle is in its update mode"; return false; }
    if (major == 0 && minor < 31) { err = "The Greaseweazle's firmware is too old: update it with \"gw update\""; return false; }
    if (!freq) freq = 72000000;
    return true;
}

bool Greaseweazle::open(const std::string& p, std::string& err) {
    close();
    std::vector<std::string> ports = p.empty() ? candidatePorts() : std::vector<std::string>{p};
    if (ports.empty()) { err = "No Greaseweazle found: is it plugged in?"; return false; }
    std::string last;
    for (auto& q : ports) {
        if (!openPort(q, last)) continue;
        resetComms();
        if (getInfo(last)) return true;
        close();
    }
    err = last.empty() ? "No Greaseweazle answered" : last;
    return false;
}

bool Greaseweazle::selectDrive(int bus, int unit, std::string& err) {
    if (!cmd({Reset, 2}, err)) return false;
    if (!cmd({SetBusType, 3, uint8_t(bus)}, err)) return false;
    if (!cmd({Select, 3, uint8_t(unit)}, err)) return false;
    curUnit = unit;
    return true;
}

// The delays (select, step, seek settle, motor, watchdog, ...: little-endian
// 16-bit words) are read, the two changed, and written back; firmwares keep
// from 10 to 16 bytes of them.
bool Greaseweazle::setStepRate(int stepUs, int settleMs, std::string& err) {
    for (int size = 16; size >= 10; size -= 2) {
        std::string e;
        if (!cmd({GetParams, 4, 0, uint8_t(size)}, e)) {
            if (e == ackText(1)) continue;                  // fewer delays in this firmware
            err = e; return false;
        }
        std::vector<uint8_t> d(size_t(size), 0);
        if (!readAll(d.data(), d.size())) { err = "No delays from the Greaseweazle"; return false; }
        d[2] = uint8_t(stepUs); d[3] = uint8_t(stepUs >> 8);
        d[4] = uint8_t(settleMs); d[5] = uint8_t(settleMs >> 8);
        int motorMs = d[6] | d[7] << 8;                     // old drives spin up slowly: give them a second
        if (motorMs < 1000) { d[6] = uint8_t(1000 & 255); d[7] = uint8_t(1000 >> 8); }
        std::vector<uint8_t> c = {SetParams, uint8_t(3 + size), 0};
        c.insert(c.end(), d.begin(), d.end());
        return cmd(c, err);
    }
    err = "Couldn't set the step rate";
    return false;
}

bool Greaseweazle::motor(bool on) {
    std::string e;
    return cmd({Motor, 4, uint8_t(curUnit), uint8_t(on ? 1 : 0)}, e);
}

void Greaseweazle::deselect() {
    std::string e;
    motor(false);
    cmd({Deselect, 2}, e);
}

bool Greaseweazle::seek(int cyl, std::string& err) {
    return cmd({Seek, 3, uint8_t(int8_t(cyl))}, err, 30000);     // finding track 0 slowly can take a while
}

bool Greaseweazle::head(int h, std::string& err) {
    return cmd({Head, 3, uint8_t(h)}, err);
}

int Greaseweazle::pin(int n) {
    std::string e;
    if (!cmd({GetPin, 3, uint8_t(n)}, e)) return -1;
    uint8_t v = 1;
    if (!readAll(&v, 1)) return -1;
    return v ? 1 : 0;
}

bool Greaseweazle::restart(std::string& err) {
    const std::string p = port;
    close();
    return open(p, err);
}

std::string Greaseweazle::signals() {
    std::string s;
    for (auto [n, what] : {std::pair<int, const char*>{8, "index"}, {26, "track 0"}, {28, "write protect"}, {34, "pin 34"}}) {
        const int v = pin(n);
        s += std::string(s.empty() ? "" : ", ") + what + (v < 0 ? " ?" : v ? " high" : " low");
    }
    // two turns' worth of looking at the index line itself: a pulse lasts a few thousandths of a second
    const auto t0 = std::chrono::steady_clock::now();
    int looks = 0, low = 0, pulses = 0, last = 1;
    while (std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(450)) {
        const int v = pin(8);
        if (v < 0) break;
        looks++; low += !v; pulses += last && !v; last = v;
    }
    return s + "; index line: " + std::to_string(pulses) + " pulses in 0.45s (" + std::to_string(low) + " of " + std::to_string(looks) + " looks low)";
}

// With the ribbon the wrong way round at one end, the drive's outputs meet ground: "track 0" stays on
// wherever the head is sent.
bool Greaseweazle::cableReversed() {
    std::string e;
    if (!seek(10, e)) return false;
    const bool stuck = pin(26) == 0;
    seek(0, e);
    return stuck;
}

const char* Greaseweazle::reversedText() {
    return "The drive's cable looks to be the wrong way round at one end (unplug it before turning it). Is its light on all the time?";
}

bool Greaseweazle::writeProtected() { return pin(28) == 0; }         // /WRPROT is active low

bool Greaseweazle::readFlux(int revs, std::vector<uint32_t>& flux, std::vector<uint32_t>& index, std::string& err) {
    flux.clear(); index.clear();
    for (int attempt = 0; attempt < 4; attempt++) {
        std::vector<uint8_t> c = {ReadFlux, 8, 0, 0, 0, 0, uint8_t(revs + 1), 0};
        if (!cmd(c, err)) return false;
        std::vector<uint8_t> dat;
        uint8_t buf[4096];
        for (;;) {
            long g = readSome(buf, sizeof buf, 3000);
            if (g <= 0) { err = g ? "Read error" : "The flux stopped coming"; return false; }
            dat.insert(dat.end(), buf, buf + g);
            if (!dat.empty() && dat.back() == 0) break;
        }
        std::string e2;
        if (!cmd({GetFluxStatus, 2}, e2)) {
            if (e2 == ackText(4) && attempt < 3) continue;           // overflow: try again
            err = e2; return false;
        }
        // decode the stream
        uint32_t ticks = 0;
        uint64_t total = 0;
        size_t i = 0, n = dat.size() - 1;
        auto r28 = [&]() -> uint32_t {
            if (i + 4 > n) { i = n; return 0; }
            uint32_t v = (dat[i] & 254) >> 1;
            v += uint32_t(dat[i + 1] & 254) << 6;
            v += uint32_t(dat[i + 2] & 254) << 13;
            v += uint32_t(dat[i + 3] & 254) << 20;
            i += 4;
            return v;
        };
        while (i < n) {
            uint8_t b = dat[i++];
            if (b == 255) {
                if (i >= n) break;
                uint8_t op = dat[i++];
                if (op == 1) { uint32_t v = r28(); index.push_back(uint32_t(total + ticks + v)); }
                else if (op == 2) ticks += r28();
                else break;
            } else {
                uint32_t v;
                if (b < 250) v = b;
                else { if (i >= n) break; v = 250 + uint32_t(b - 250) * 255 + dat[i++] - 1; }
                ticks += v;
                flux.push_back(ticks);
                total += ticks;
                ticks = 0;
            }
        }
        return true;
    }
    err = ackText(4);
    return false;
}

bool Greaseweazle::writeFlux(const std::vector<uint32_t>& flux, std::string& err) {
    std::vector<uint8_t> dat;
    auto w28 = [&](uint32_t x) {
        dat.push_back(uint8_t(1 | ((x << 1) & 255)));
        dat.push_back(uint8_t(1 | ((x >> 6) & 255)));
        dat.push_back(uint8_t(1 | ((x >> 13) & 255)));
        dat.push_back(uint8_t(1 | ((x >> 20) & 255)));
    };
    uint32_t nfaThresh = uint32_t(150e-6 * freq + 0.5), nfaPeriod = uint32_t(1.25e-6 * freq + 0.5);
    std::vector<uint32_t> all = flux;
    all.push_back(uint32_t(100e-6 * freq + 0.5));                    // a sacrificial last flux
    for (uint32_t v : all) {
        if (v == 0) continue;
        if (v < 250) dat.push_back(uint8_t(v));
        else if (v > nfaThresh) { dat.push_back(255); dat.push_back(2); w28(v); dat.push_back(255); dat.push_back(3); w28(nfaPeriod); }
        else {
            uint32_t high = (v - 250) / 255;
            if (high < 5) { dat.push_back(uint8_t(250 + high)); dat.push_back(uint8_t(1 + (v - 250) % 255)); }
            else { dat.push_back(255); dat.push_back(2); w28(v - 249); dat.push_back(249); }
        }
    }
    dat.push_back(0);
    for (int attempt = 0; attempt < 4; attempt++) {
        if (!cmd({WriteFlux, 4, 1, 1}, err)) return false;           // from the index, to the index
        if (!writeAll(dat.data(), dat.size())) { err = "Couldn't send the flux"; return false; }
        uint8_t sync;
        if (!readAll(&sync, 1, 5000)) { err = "The Greaseweazle didn't finish writing"; return false; }
        std::string e2;
        if (cmd({GetFluxStatus, 2}, e2)) return true;
        if (e2 != ackText(5) || attempt == 3) { err = e2; return false; }
    }
    return false;
}
