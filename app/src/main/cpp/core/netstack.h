// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A virtual LAN with a router to the internet, for emulated network cards.
//
// Android doesn't let an app put raw frames on the WiFi, so (like QEMU's
// user-mode networking) the emulated computer gets a private network:
// 10.0.2.15 by DHCP, gateway 10.0.2.2 (which is also the phone itself,
// 127.0.0.1), DNS at 10.0.2.3. Its TCP and UDP connections are carried out
// through ordinary sockets; names are looked up with the system resolver.
// Ping works where the system allows unprivileged ICMP sockets.
//
// All of it runs on the emulator's thread: send() takes the card's
// frames, poll() moves data, and receive() hands frames to the card.
#pragma once
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

class NetStack {
public:
    NetStack();
    ~NetStack();
    NetStack(const NetStack&) = delete;
    NetStack& operator=(const NetStack&) = delete;

    // An Ethernet frame from the emulated computer.
    void send(const uint8_t* frame, size_t len);
    // Do socket work (call often: every emulated frame is fine).
    void poll();
    // Next frame for the emulated computer, if any.
    bool receive(std::vector<uint8_t>& frame);
    bool pending() const { return !toGuest.empty(); }
    // Give a frame back (the card had no room): it comes first next time.
    void unreceive(std::vector<uint8_t>&& f) { toGuest.push_front(std::move(f)); }
    // Forget every connection (the computer was reset).
    void reset();

    // Connections from outside to a port of the emulated computer
    // (hostPort on the phone goes to guestPort on 10.0.2.15).
    bool forwardTcp(int hostPort, int guestPort);

    static constexpr uint32_t NET = 0x0A000200, GATEWAY = 0x0A000202, DNS = 0x0A000203, GUEST = 0x0A00020F;

    struct Tcp;
    struct Udp;
    struct Dns;
    struct Ping;

private:
    uint8_t gwMac[6] = { 0x52, 0x55, 0x0A, 0x00, 0x02, 0x02 };
    uint8_t guestMac[6] = { 0, 0, 0, 0, 0, 0 };
    bool guestMacKnown = false;
    std::deque<std::vector<uint8_t>> toGuest;
    std::vector<std::unique_ptr<Tcp>> tcps;
    std::vector<std::unique_ptr<Udp>> udps;
    std::vector<std::shared_ptr<Dns>> dnss;
    std::vector<std::unique_ptr<Ping>> pings;
    struct Listener { int fd; int guestPort; };
    std::vector<Listener> listeners;
    uint16_t ipId = 1;
    uint16_t nextPort = 40000;

    void arp(const uint8_t* p, size_t n);
    void ipv4(const uint8_t* p, size_t n);
    void icmp(const uint8_t* ip, size_t ipLen, const uint8_t* p, size_t n);
    void udp(const uint8_t* ip, const uint8_t* p, size_t n);
    void tcp(const uint8_t* ip, const uint8_t* p, size_t n);
    void dhcp(const uint8_t* p, size_t n);
    void dns(uint32_t src, uint16_t sport, const uint8_t* p, size_t n);

    // Frames to the guest
    void emitIp(uint8_t proto, uint32_t src, uint32_t dst, const uint8_t* payload, size_t n);
    void emitUdp(uint32_t src, uint16_t sport, uint32_t dst, uint16_t dport, const uint8_t* data, size_t n);
public:
    void emitTcp(uint32_t src, uint16_t sport, uint32_t dst, uint16_t dport, uint32_t seq, uint32_t ack,
                 uint8_t flags, uint16_t window, const uint8_t* data, size_t n, bool mss = false);
private:
    void pollTcp(Tcp& c);
    void closeTcp(size_t i);
};
