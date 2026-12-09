// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "ne2000.h"
#include <cstdio>
#include <thread>
#include <chrono>
#include <string>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
static Ne2000 nic; static NetStack net;
static uint8_t MAC[6] = {0x00,0x00,0xE8,0x4B,0x42,0x01};
static void wr16(uint8_t* p, uint16_t v) { p[0] = v >> 8; p[1] = v; }
static void wr32(uint8_t* p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
static uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint16_t csum(const uint8_t* p, size_t n, uint32_t s = 0) { for (size_t i = 0; i + 1 < n; i += 2) s += p[i] << 8 | p[i+1]; if (n & 1) s += p[n-1] << 8; while (s >> 16) s = (s & 0xFFFF) + (s >> 16); return ~s; }
// Driver side: send a frame through the card.
static void txFrame(const std::vector<uint8_t>& f) {
    nic.write(0, 0x22);                              // page 0, start, remote DMA abort cleared
    nic.write(0x0A, f.size() & 0xFF); nic.write(0x0B, f.size() >> 8);
    nic.write(8, 0x00); nic.write(9, 0x40);         // RSAR 0x4000
    nic.write(0, 0x12);                              // remote write
    for (size_t i = 0; i < f.size(); i += 2) nic.writeData(uint16_t(f[i] | ((i + 1 < f.size() ? f[i+1] : 0) << 8)), true);
    nic.write(4, 0x40); nic.write(5, f.size() & 0xFF); nic.write(6, f.size() >> 8);
    nic.write(0, 0x26);                              // transmit
}
static bool rxFrame(std::vector<uint8_t>& out, int waitMs = 3000) {
    for (int t = 0; t < waitMs; t++) {
        nic.poll();
        nic.write(0, 0x62); uint8_t curr = nic.read(7); nic.write(0, 0x22);
        uint8_t bnry = nic.read(3);
        uint8_t next = bnry + 1; if (next >= 0x80) next = 0x46;
        if (next != curr) {
            // read the header
            nic.write(8, 0); nic.write(9, next); nic.write(0x0A, 4); nic.write(0x0B, 0); nic.write(0, 0x0A);
            uint16_t a = nic.readData(true), b = nic.readData(true);
            uint8_t nxt = a >> 8; uint16_t len = b;
            nic.write(8, 4); nic.write(9, next); nic.write(0x0A, (len - 4) & 0xFF); nic.write(0x0B, (len - 4) >> 8); nic.write(0, 0x0A);
            out.clear();
            for (int i = 0; i < len - 4; i += 2) { uint16_t w = nic.readData(true); out.push_back(w & 0xFF); out.push_back(w >> 8); }
            out.resize(len - 4);
            uint8_t nb = nxt - 1; if (nb < 0x46) nb = 0x7F;
            nic.write(3, nb);
            nic.write(7, 0xFF);
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}
static std::vector<uint8_t> ipFrame(uint8_t proto, uint32_t src, uint32_t dst, const std::vector<uint8_t>& pl, const uint8_t* dmac) {
    std::vector<uint8_t> f(14 + 20 + pl.size());
    memcpy(&f[0], dmac, 6); memcpy(&f[6], MAC, 6); wr16(&f[12], 0x0800);
    uint8_t* ip = &f[14]; ip[0] = 0x45; wr16(ip + 2, 20 + pl.size()); ip[8] = 64; ip[9] = proto; wr32(ip + 12, src); wr32(ip + 16, dst);
    wr16(ip + 10, csum(ip, 20)); memcpy(ip + 20, pl.data(), pl.size());
    if (f.size() < 60) f.resize(60);
    return f;
}
static uint16_t l4(uint32_t s, uint32_t d, uint8_t pr, std::vector<uint8_t>& p) { uint8_t ph[12]; wr32(ph, s); wr32(ph+4, d); ph[8]=0; ph[9]=pr; wr16(ph+10, p.size()); uint32_t acc=0; for (int i=0;i<12;i+=2) acc += ph[i]<<8|ph[i+1]; return csum(p.data(), p.size(), acc); }
static std::vector<uint8_t> tcpSeg(uint16_t sp, uint16_t dp, uint32_t seq, uint32_t ack, uint8_t fl, const std::string& d, uint32_t src, uint32_t dst) {
    std::vector<uint8_t> t(20 + d.size()); wr16(&t[0], sp); wr16(&t[2], dp); wr32(&t[4], seq); wr32(&t[8], ack); t[12] = 0x50; t[13] = fl; wr16(&t[14], 8192);
    memcpy(&t[20], d.data(), d.size()); wr16(&t[16], l4(src, dst, 6, t)); return t;
}
int main() {
    // echo server on 127.0.0.1:5555
    int ls = socket(AF_INET, SOCK_STREAM, 0); int one = 1; setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(5555); a.sin_addr.s_addr = htonl(0x7F000001); bind(ls, (sockaddr*)&a, sizeof a); listen(ls, 1);
    std::thread([ls]() { int c = accept(ls, nullptr, nullptr); char b[256]; ssize_t n; while ((n = recv(c, b, sizeof b, 0)) > 0) { std::string s(b, n); for (auto& ch : s) ch = toupper(ch); send(c, s.data(), s.size(), 0); } close(c); }).detach();

    nic.net = &net; nic.reset();
    // Driver init
    nic.write(0, 0x21); nic.write(0x0E, 0x49); nic.write(0x0A, 0); nic.write(0x0B, 0); nic.write(0x0C, 0x04); nic.write(0x0D, 0x02);
    nic.write(1, 0x46); nic.write(2, 0x80); nic.write(3, 0x46); nic.write(7, 0xFF); nic.write(0x0F, 0x3F);
    nic.write(0, 0x61); for (int i = 0; i < 6; i++) nic.write(1 + i, MAC[i]); nic.write(7, 0x47); nic.write(0, 0x22); nic.write(0x0D, 0);
    uint8_t bc[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
    // DHCP discover
    std::vector<uint8_t> d(300, 0); d[0] = 1; d[1] = 1; d[2] = 6; wr32(&d[4], 0x1234); memcpy(&d[28], MAC, 6); wr32(&d[236], 0x63825363); d[240] = 53; d[241] = 1; d[242] = 1; d[243] = 255;
    std::vector<uint8_t> u(8 + d.size()); wr16(&u[0], 68); wr16(&u[2], 67); wr16(&u[4], u.size()); memcpy(&u[8], d.data(), d.size());
    txFrame(ipFrame(17, 0, 0xFFFFFFFF, u, bc));
    std::vector<uint8_t> f;
    bool got = rxFrame(f);
    printf("DHCP offer: %s", got ? "" : "none\n");
    if (got) printf("yiaddr %d.%d.%d.%d (isr ok)\n", f[14+20+8+16], f[14+20+8+17], f[14+20+8+18], f[14+20+8+19]);
    uint8_t gw[6]; memcpy(gw, &f[6], 6);
    // ARP for the gateway
    std::vector<uint8_t> arp(42, 0); memcpy(&arp[0], bc, 6); memcpy(&arp[6], MAC, 6); wr16(&arp[12], 0x0806);
    wr16(&arp[14], 1); wr16(&arp[16], 0x0800); arp[18] = 6; arp[19] = 4; wr16(&arp[20], 1); memcpy(&arp[22], MAC, 6); wr32(&arp[28], 0x0A00020F); wr32(&arp[38], 0x0A000202);
    arp.resize(60); txFrame(arp);
    printf("ARP reply: %s\n", rxFrame(f) && rd16(&f[20]) == 2 ? "yes" : "no");
    // DNS lookup of localhost
    std::vector<uint8_t> q = {0xAB,0xCD,1,0,0,1,0,0,0,0,0,0, 9,'l','o','c','a','l','h','o','s','t',0, 0,1, 0,1};
    std::vector<uint8_t> du(8 + q.size()); wr16(&du[0], 1053); wr16(&du[2], 53); wr16(&du[4], du.size()); memcpy(&du[8], q.data(), q.size());
    wr16(&du[6], l4(0x0A00020F, 0x0A000203, 17, du));
    txFrame(ipFrame(17, 0x0A00020F, 0x0A000203, du, gw));
    if (rxFrame(f)) { const uint8_t* r = &f[14+20+8]; int an = rd16(r + 6); printf("DNS: %d answer(s)", an); if (an) printf(" %d.%d.%d.%d", f[f.size()-4], f[f.size()-3], f[f.size()-2], f[f.size()-1]); printf("\n"); }
    else printf("DNS: no reply\n");
    // TCP to the gateway (the host) port 5555
    uint32_t G = 0x0A00020F, H = 0x0A000202;
    txFrame(ipFrame(6, G, H, tcpSeg(1234, 5555, 1000, 0, 0x02, "", G, H), gw));
    if (!rxFrame(f)) { printf("TCP: no SYN-ACK\n"); return 1; }
    const uint8_t* t = &f[34]; uint32_t sseq = rd32(t + 4); printf("TCP: flags %02x (SYN-ACK=12)\n", t[13]);
    txFrame(ipFrame(6, G, H, tcpSeg(1234, 5555, 1001, sseq + 1, 0x10, "", G, H), gw));
    txFrame(ipFrame(6, G, H, tcpSeg(1234, 5555, 1001, sseq + 1, 0x18, "hello 486", G, H), gw));
    std::string echoed;
    for (int i = 0; i < 4 && echoed.size() < 9; i++) {
        if (!rxFrame(f)) break;
        t = &f[34]; size_t hl = (t[12] >> 4) * 4; size_t tot = rd16(&f[16]) - 20 - hl;
        if (tot) { echoed.append((const char*)t + hl, tot); txFrame(ipFrame(6, G, H, tcpSeg(1234, 5555, 1010, rd32(t + 4) + tot, 0x10, "", G, H), gw)); }
    }
    printf("TCP echo: '%s'\n", echoed.c_str());
    // Bulk: a server that sends 200000 bytes then closes.
    int ls2 = socket(AF_INET, SOCK_STREAM, 0); setsockopt(ls2, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    a.sin_port = htons(5556); bind(ls2, (sockaddr*)&a, sizeof a); listen(ls2, 1);
    std::thread([ls2]() { int c = accept(ls2, nullptr, nullptr); std::string big(200000, 0); for (size_t i = 0; i < big.size(); i++) big[i] = char(i * 7); size_t o = 0; while (o < big.size()) { ssize_t n = send(c, big.data() + o, big.size() - o, 0); if (n <= 0) break; o += n; } close(c); }).detach();
    txFrame(ipFrame(6, G, H, tcpSeg(2000, 5556, 5000, 0, 0x02, "", G, H), gw));
    rxFrame(f); t = &f[34]; uint32_t s2 = rd32(t + 4) + 1;
    txFrame(ipFrame(6, G, H, tcpSeg(2000, 5556, 5001, s2, 0x10, "", G, H), gw));
    size_t got2 = 0; bool bad = false, fin = false; uint32_t expect = s2;
    for (int i = 0; i < 2000 && !fin; i++) {
        if (!rxFrame(f, 2000)) break;
        t = &f[34]; size_t hl = (t[12] >> 4) * 4; size_t tot = rd16(&f[16]) - 20 - hl;
        if (rd32(t + 4) != expect) { txFrame(ipFrame(6, G, H, tcpSeg(2000, 5556, 5001, expect, 0x10, "", G, H), gw)); continue; }
        for (size_t k = 0; k < tot; k++) if ((uint8_t)t[hl + k] != (uint8_t)((got2 + k) * 7)) bad = true;
        got2 += tot; expect += tot;
        if (t[13] & 1) { fin = true; expect++; }
        txFrame(ipFrame(6, G, H, tcpSeg(2000, 5556, 5001, expect, fin ? 0x11 : 0x10, "", G, H), gw));
    }
    printf("TCP bulk: %zu bytes%s%s\n", got2, bad ? " CORRUPT" : " intact", fin ? ", closed" : ", no FIN");
    return 0;
}
