// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "wire.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>

#ifdef __linux__
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

// econet-gpio's ioctls (include/econet-gpio-consumer.h in PiEconetBridge)
static constexpr unsigned MAGIC = 0xA9;
#define EG_SET_STATIONS _IOW(MAGIC, 5, unsigned char*)
#define EG_TXERR        _IOR(MAGIC, 8, int)
#define EG_READMODE     _IO(MAGIC, 9)
#define EG_LED          _IOW(MAGIC, 11, char)
#define EG_NETCLOCK     _IOW(MAGIC, 12, uint32_t)
#endif

// transmission results
static constexpr int TX_SUCCESS = 0x00, TX_NOTLISTENING = 0x42, TX_NOCLOCK = 0x43, TX_NOCOPY = 0x53,
                     TX_DATAPROGRESS = 0xFD, TX_INPROGRESS = 0xFE;
static constexpr int HEADER = 12, MAX_PACKET = 32768, RETRIES = 5;

bool WireLink::open(const std::string& device, std::string& err) {
    close();
#ifdef __linux__
    int f = ::open(device.c_str(), O_RDWR);
    if (f < 0) {
        err = errno == EBUSY ? device + " is in use (stop the Pi Econet Bridge's own software first)"
            : errno == ENOENT ? device + " doesn't exist (is the econet-gpio module loaded?)"
            : device + ": " + strerror(errno);
        return false;
    }
    fd = f;
    ioctl(fd, EG_READMODE);
    quit = false;
    th = std::thread([this] { run(); });
    return true;
#else
    err = "The Econet HAT works on Linux only";
    (void)device;
    return false;
#endif
}

void WireLink::close() {
    quit = true;
    cv.notify_all();
    if (th.joinable()) th.join();
#ifdef __linux__
    if (fd >= 0) ::close(fd);
#endif
    fd = -1;
    std::lock_guard<std::mutex> g(m);
    txq.clear(); rxq.clear(); results.clear();
}

void WireLink::setStations(const std::vector<uint8_t>& stations) {
#ifdef __linux__
    if (fd < 0) return;
    // A bit per station, networks 0-255 (we use network 0, the local one).
    static unsigned char map[8192];
    memset(map, 0, sizeof map);
    for (uint8_t s : stations) map[s / 8] |= uint8_t(1 << (s % 8));
    ioctl(fd, EG_SET_STATIONS, map);
#else
    (void)stations;
#endif
}

void WireLink::setClock(double period, double mark) {
#ifdef __linux__
    if (fd < 0 || period <= 0 || mark <= 0) return;
    uint32_t p = uint32_t(period * 4 + 0.5), k = uint32_t(mark * 4 + 0.5);   // in quarter microseconds
    ioctl(fd, EG_NETCLOCK, (p << 16) | k);
#else
    (void)period; (void)mark;
#endif
}

void WireLink::send(const Packet& p) {
    std::lock_guard<std::mutex> g(m);
    if (fd < 0) return;
    txq.push_back(p);
    cv.notify_all();
}

bool WireLink::receive(Packet& p) {
    std::lock_guard<std::mutex> g(m);
    if (rxq.empty()) return false;
    p = std::move(rxq.front());
    rxq.pop_front();
    return true;
}

bool WireLink::result(Result& r) {
    std::lock_guard<std::mutex> g(m);
    if (results.empty()) return false;
    r = std::move(results.front());
    results.pop_front();
    return true;
}

std::string WireLink::status() const {
    std::lock_guard<std::mutex> g(m);
    if (fd < 0) return "Not connected";
    char b[160];
    snprintf(b, sizeof b, "Connected: %u packets sent, %u received, %u not delivered%s", sent, received, failed,
             lastErr == TX_NOCLOCK ? " (no network clock!)" : "");
    return b;
}

void WireLink::run() {
#ifdef __linux__
    std::vector<uint8_t> buf(MAX_PACKET);
    while (!quit) {
        // Anything to send?
        Packet p;
        bool have = false;
        {
            std::unique_lock<std::mutex> g(m);
            if (!txq.empty()) { p = std::move(txq.front()); txq.pop_front(); have = true; }
        }
        if (have) {
            size_t n = std::min(p.data.size(), size_t(MAX_PACKET - HEADER));
            buf[0] = p.dst; buf[1] = 0; buf[2] = p.src; buf[3] = 0;
            buf[4] = p.type; buf[5] = p.port; buf[6] = uint8_t(p.ctrl | 0x80); buf[7] = 0;
            buf[8] = uint8_t(p.seq); buf[9] = uint8_t(p.seq >> 8); buf[10] = uint8_t(p.seq >> 16); buf[11] = uint8_t(p.seq >> 24);
            if (n) memcpy(&buf[HEADER], p.data.data(), n);
            int err = -1;
            for (int t = 0; t < RETRIES && !quit; t++) {
                long w = ::write(fd, buf.data(), n + HEADER);
                err = ioctl(fd, EG_TXERR);
                if (err == TX_NOCLOCK || err == TX_NOCOPY) break;
                if (w == long(n + HEADER)) {
                    auto start = std::chrono::steady_clock::now();
                    while ((err == TX_INPROGRESS || err == TX_DATAPROGRESS) &&
                           std::chrono::steady_clock::now() - start < std::chrono::milliseconds(n > 4096 ? 3000 : 2500)) {
                        std::this_thread::sleep_for(std::chrono::microseconds(100));
                        err = ioctl(fd, EG_TXERR);
                    }
                    if (err == TX_SUCCESS) break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(err == TX_NOTLISTENING ? 20 : 5));
            }
            std::lock_guard<std::mutex> g(m);
            lastErr = err;
            if (err == TX_SUCCESS) sent++; else failed++;
            results.push_back({p.tag, p, err == TX_SUCCESS, err});
            continue;
        }
        // Wait for a packet from the wire (or something to send).
        pollfd pf = {fd, POLLIN, 0};
        if (::poll(&pf, 1, 2) > 0 && (pf.revents & POLLIN)) {
            long n = ::read(fd, buf.data(), buf.size());
            if (n >= HEADER) {
                Packet r;
                r.dst = buf[0]; r.src = buf[2]; r.type = buf[4]; r.port = buf[5]; r.ctrl = uint8_t(buf[6] | 0x80);
                r.seq = uint32_t(buf[8]) | uint32_t(buf[9]) << 8 | uint32_t(buf[10]) << 16 | uint32_t(buf[11]) << 24;
                r.data.assign(buf.begin() + HEADER, buf.begin() + n);
                std::lock_guard<std::mutex> g(m);
                received++;
                if (rxq.size() < 256) rxq.push_back(std::move(r));
            }
        }
    }
#endif
}
