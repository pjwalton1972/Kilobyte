// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Ethernet controller inside UniNorth (Apple's GMAC, which is Sun's GEM) with a Broadcom BCM5221 on its MII bus,
// on the private network of core/netstack.h. OpenBIOS lists it and Mac OS and Linux have drivers for it.
#include "imac.h"
#include <algorithm>
#include <cstring>

enum : uint32_t {
    CFG = 0x0004, STAT = 0x000C, IMASK = 0x0010, IACK = 0x0014, STAT2 = 0x001C, SWRST = 0x1010,
    TX_KICK = 0x2000, TX_CFG = 0x2004, TX_LOW = 0x2008, TX_DONE = 0x2100, TX_FSZ = 0x2118,
    RX_CFG = 0x4000, RX_LOW = 0x4004, RX_KICK = 0x4100, RX_DONE = 0x4104, RX_FSZ = 0x4120,
    MAC_TXRST = 0x6000, MAC_RXRST = 0x6004, MAC_TXSTAT = 0x6010, MAC_RXSTAT = 0x6014, MAC_CSTAT = 0x6018, MAC_TXMASK = 0x6020, MAC_RXMASK = 0x6024, MAC_CMASK = 0x6028,
    MAC_TXCFG = 0x6030, MAC_RXCFG = 0x6034, MAC_XIF = 0x603C, MAC_ADDR = 0x6080, MAC_HASH = 0x60C0, MAC_RXFRAMES = 0x6118,
    MIF_FRAME = 0x620C, MIF_CFG = 0x6210, MIF_MASK = 0x6214, MIF_STATUS = 0x6218, PCS_CTRL = 0x9000,
    INTME = 1, TXALL = 2, TXDONE = 4, RXDONE = 0x10, RXNOBUF = 0x20, LATCHED = 0x7F, S_TXMAC = 0x4000, S_RXMAC = 0x8000, S_MAC = 0x10000, S_MIF = 0x20000,
    RINGSZ = 0x1E
};

static uint32_t le(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
static void putLe(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = uint8_t(v >> (8 * i)); }
static int ringOf(uint32_t cfg) { return 32 << std::min<uint32_t>(cfg >> 1 & 15, 8); }
// The Internet's checksum before its last step: all the 16-bit pieces added up, with the carries added back in.
static uint32_t addUp(const uint8_t* p, size_t n) {
    uint32_t s = 0;
    for (size_t i = 0; i < n; i++) s += i & 1 ? p[i] : uint32_t(p[i]) << 8;
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    return s;
}

void Gem::reset(bool power) {
    uint32_t mac[3] = { 0x6D61, 0x694D, 0x024B };            // 02:4B:69:4D:6D:61
    if (!power) std::copy_n(&r[MAC_ADDR / 4], 3, mac);
    memset(r, 0, sizeof r); std::copy_n(mac, 3, &r[MAC_ADDR / 4]);
    r[IMASK / 4] = 0xFFFFFFFFu; r[MAC_TXMASK / 4] = r[MAC_RXMASK / 4] = r[MAC_CMASK / 4] = 0xFFFFu; r[MIF_MASK / 4] = 0xFFFFu;
    r[TX_FSZ / 4] = 0x90; r[RX_FSZ / 4] = 0x140;             // 9K and 20K, in 64s
    if (power) { net.reset(); resetPhy(); at = ~0ull; }
}

void Gem::resetPhy() {
    memset(phy, 0, sizeof phy);
    phy[0] = 0x3100; phy[1] = 0x782D; phy[2] = 0x0040; phy[3] = 0x61E4;      // 100 Mb/s both ways at once, and the cable's in
    phy[4] = 0x01E1; phy[5] = 0x45E1; phy[6] = 1; phy[0x18] = 0x0003; phy[0x19] = 0x8505;
}

uint32_t Gem::status() const {
    uint32_t s = (r[STAT / 4] & LATCHED) | r[TX_DONE / 4] << 19;
    if (r[MAC_TXSTAT / 4] & ~r[MAC_TXMASK / 4]) s |= S_TXMAC;
    if (r[MAC_RXSTAT / 4] & ~r[MAC_RXMASK / 4]) s |= S_RXMAC;
    if (r[MAC_CSTAT / 4] & ~r[MAC_CMASK / 4]) s |= S_MAC;
    if (r[MIF_STATUS / 4] & 0xFFFF & ~r[MIF_MASK / 4]) s |= S_MIF;
    return s;
}
bool Gem::irq() const { return status() & 0x7FFFF & ~r[IMASK / 4]; }

uint32_t Gem::read(uint32_t o) {
    o &= ~3u;
    if (o >= sizeof r) return 0;
    uint32_t v = r[o / 4];
    switch (o) {
    case STAT: v = status(); r[STAT / 4] = 0; break;         // reading it takes the interrupt away
    case STAT2: v = status(); break;
    case MAC_TXSTAT: case MAC_RXSTAT: case MAC_CSTAT: r[o / 4] = 0; break;
    case MIF_STATUS: r[o / 4] &= 0xFFFF0000u; break;
    case MIF_CFG: v |= 0x100; break;                         // there's something on the first MII bus
    default: break;
    }
    return v;
}

void Gem::write(uint32_t o, uint32_t v) {
    o &= ~3u;
    if (o >= sizeof r) return;
    switch (o) {
    case STAT: case STAT2: case TX_DONE: case RX_DONE: case TX_FSZ: case RX_FSZ: case MIF_STATUS: return;
    case IACK: r[STAT / 4] &= ~(v & LATCHED); return;
    case SWRST:
        if ((v & 3) == 3) { reset(false); return; }
        if (v & 1) r[TX_CFG / 4] = r[TX_KICK / 4] = r[TX_DONE / 4] = 0;
        if (v & 2) r[RX_CFG / 4] = r[RX_KICK / 4] = r[RX_DONE / 4] = 0;
        return;                                              // done already
    case MAC_TXRST: r[MAC_TXCFG / 4] = 0; return;
    case MAC_RXRST: r[MAC_RXCFG / 4] = 0; return;
    case PCS_CTRL: r[o / 4] = v & ~0x8200u; return;
    case TX_LOW: r[o / 4] = v & ~0x7FFu; r[TX_DONE / 4] = r[TX_KICK / 4] = 0; return;
    case RX_LOW: r[o / 4] = v & ~0x7FFu; r[RX_DONE / 4] = r[RX_KICK / 4] = 0; return;
    case TX_KICK: r[o / 4] = v & uint32_t(ringOf(r[TX_CFG / 4]) - 1); send(); return;
    case RX_KICK: r[o / 4] = v & uint32_t(ringOf(r[RX_CFG / 4]) - 1); return;
    case TX_CFG: case MAC_TXCFG: r[o / 4] = v; send(); return;
    case MIF_FRAME: {                                        // a register of the Broadcom's, read or written
        const int who = int(v >> 23 & 31), reg = int(v >> 18 & 31);
        if ((v >> 28 & 3) == 2) v = (v & 0xFFFF0000u) | (who ? 0xFFFFu : phy[reg]);
        else if (!who) {
            const uint16_t d = uint16_t(v);
            if (reg == 0) { if (d & 0x8000) resetPhy(); else phy[0] = d & ~0x0200; }
            else if (reg != 1 && reg != 2 && reg != 3 && reg != 5 && reg != 6 && reg != 0x19) phy[reg] = d;
        }
        r[o / 4] = v | 0x10000; return;
    }
    case MIF_CFG:
        // Told to keep an eye on one of its registers: all of it is news the first time.
        if ((v & 2) && !(r[o / 4] & 2)) { const uint16_t live = v >> 10 & 31 ? 0xFFFF : phy[v >> 3 & 31]; r[MIF_STATUS / 4] = uint32_t(live) << 16 | live; }
        r[o / 4] = v; return;
    default: r[o / 4] = v; return;
    }
}

// The frames in the ring as far as the driver says there are.
void Gem::send() {
    if (!(r[TX_CFG / 4] & 1) || !(r[MAC_TXCFG / 4] & 1)) return;
    const uint32_t ring = uint32_t(ringOf(r[TX_CFG / 4])); uint32_t& done = r[TX_DONE / 4]; bool any = false;
    for (uint32_t guard = 0; done != r[TX_KICK / 4] && guard < ring; guard++) {
        const uint8_t* d = memory(r[TX_LOW / 4] + done * 16, 16);
        done = (done + 1) & (ring - 1); any = true;
        if (!d) continue;
        const uint32_t c = le(d), n = c & 0x7FFF;
        if (c & 0x80000000u) { frame.clear(); sum = c; }
        if (const uint8_t* p = memory(le(d + 8), n)) if (frame.size() + n <= 16384) frame.insert(frame.end(), p, p + n);
        if (le(d + 4) & 1) r[STAT / 4] |= INTME;
        if (!(c & 0x40000000u)) continue;
        if (sum & 0x20000000u) {
            const size_t from = sum >> 15 & 0x3F, to = sum >> 21 & 0xFF;
            if (from < frame.size() && to + 2 <= frame.size()) { const uint32_t s = addUp(&frame[from], frame.size() - from) ^ 0xFFFF; frame[to] = uint8_t(s >> 8); frame[to + 1] = uint8_t(s); }
        }
        if (r[MAC_XIF / 4] & 2) receive(frame.data(), frame.size());         // to itself
        else if (frame.size() >= 14) net.send(frame.data(), frame.size());
        r[MAC_TXSTAT / 4] |= 1; frame.clear();
    }
    if (any) r[STAT / 4] |= TXDONE | TXALL;
}

bool Gem::wanted(const uint8_t* f) const {
    const uint32_t c = r[MAC_RXCFG / 4];
    if (c & 8) return true;
    const uint32_t a[3] = { uint32_t(f[4] << 8 | f[5]), uint32_t(f[2] << 8 | f[3]), uint32_t(f[0] << 8 | f[1]) };
    if (a[0] == 0xFFFF && a[1] == 0xFFFF && a[2] == 0xFFFF) return true;
    if (!(f[0] & 1)) return std::equal(a, a + 3, &r[MAC_ADDR / 4]) || std::equal(a, a + 3, &r[MAC_ADDR / 4 + 3]);
    if (c & 0x10) return true;
    if (!(c & 0x20)) return false;
    uint32_t crc = 0xFFFFFFFFu;
    for (int i = 0; i < 6; i++) { crc ^= f[i]; for (int b = 0; b < 8; b++) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0); }
    crc >>= 24;
    return r[MAC_HASH / 4 + (crc >> 4)] >> (15 - (crc & 15)) & 1;
}

// One frame for the Mac; false if there's nowhere to put it yet.
bool Gem::receive(const uint8_t* f, size_t n) {
    if (!(r[RX_CFG / 4] & 1) || !(r[MAC_RXCFG / 4] & 1) || n < 14 || !wanted(f)) return true;
    const uint32_t ring = uint32_t(ringOf(r[RX_CFG / 4])); uint32_t& done = r[RX_DONE / 4];
    // The ring is used up one entry short of the driver's mark; on the mark, all of it is free (Linux relies on that).
    const uint32_t at = r[RX_LOW / 4] + done * 16; uint8_t* d = memory(at, 16);
    if (((done + 1) & (ring - 1)) == r[RX_KICK / 4] || (d && !(le(d) & 0x80000000u))) { r[STAT / 4] |= RXNOBUF; return false; }
    std::vector<uint8_t> b(f, f + n); if (b.size() < 60) b.resize(60);
    const size_t skip = r[RX_CFG / 4] >> 13 & 0x7F, offset = r[RX_CFG / 4] >> 10 & 7;
    const uint32_t s = skip < b.size() ? addUp(&b[skip], b.size() - skip) ^ 0xFFFF : 0xFFFF;
    if (!(r[MAC_RXCFG / 4] & 4)) {                           // with the check at its end
        uint32_t crc = 0xFFFFFFFFu;
        for (uint8_t x : b) { crc ^= x; for (int i = 0; i < 8; i++) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0); }
        crc = ~crc; for (int i = 0; i < 4; i++) b.push_back(uint8_t(crc >> (8 * i)));
    }
    done = (done + 1) & (ring - 1);
    if (!d) return true;
    // How big the buffer is isn't looked at (Mac OS leaves it at 0): the longest frame allowed is what counts.
    const uint32_t to = le(d + 8) + uint32_t(offset), most = std::max<uint32_t>(r[0x6054 / 4] & 0x7FFF, 64);
    if (b.size() > most) b.resize(most);
    if (uint8_t* p = memory(to, uint32_t(b.size()))) { std::copy(b.begin(), b.end(), p); written(to, uint32_t(b.size())); }
    putLe(d, uint32_t(b.size()) << 16 | s); putLe(d + 4, 0); written(at, 8);
    r[STAT / 4] |= RXDONE; r[MAC_RXSTAT / 4] |= 1; r[MAC_RXFRAMES / 4] = (r[MAC_RXFRAMES / 4] + 1) & 0xFFFF;
    return true;
}

// Now and then: what has come in from the network.
void Gem::poll() {
    net.poll();
    std::vector<uint8_t> f;
    for (int i = 0; i < 64 && net.pending(); i++) {
        net.receive(f);
        if (!receive(f.data(), f.size())) { net.unreceive(std::move(f)); break; }
    }
}

void Gem::serialize(StateIO& s) { s.sparse(reinterpret_cast<uint8_t*>(r), sizeof r); s.arr(phy); s.v(at); if (!s.saving) frame.clear(); }
