// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// SJ Research MDFS file server: a Z80 box with 256K of banked RAM, an 8K boot
// ROM, a Z8430 CTC, a Z8440 SIO (Econet in SDLC mode on channel A, a serial
// printer / utility-mode terminal on B), an HD146818 clock, an MB8877A floppy
// controller and a TTL SCSI port. Worked out from SJ's schematic and the
// MDFS 1.03 boot ROM.
//
// Ports (low 8 bits):
//   00/01      SCSI data / bus status (reading or writing 00 in a transfer
//              phase acknowledges the byte; each REQ clocks CTC channel 0)
//   04-07      MB8877A (command/status, track, sector, data); DRQ -> NMI,
//              INTRQ -> SIO channel B SYNC (RR0 bit 4 low while it's raised)
//   30-33      SIO: A data, A control, B data, B control
//   34         out: bits 4-7 = 16K RAM bank at C000 (0-2 are 0000-BFFF);
//              in: bit 2 = front button (0 = pressed), bit 7 = key (0 = utility)
//   35/36 in   floppy motor on / off;  36 out: parallel printer data
//   37 out     drive select (bits 0-3), side (bit 4)
//   38-3B      CTC channels 0-3 (1 is clocked by the clock chip's IRQ, 0 by
//              SCSI selection of the host)
//   3C/3D      HD146818 address / data
//   08-0F, 48-4F, 28-2F, 68-6F   two 74LS259s: A0-A2 = bit, A6 = value
#pragma once
#include <cstdint>
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <ctime>
#include <functional>
#include <vector>
#include "../../core/z80.h"
#include "../../core/wd177x.h"
#include "../../core/econet.h"
#include "../../core/scsidisk.h"
#include <deque>

struct MdfsCtc {
    uint8_t ctrl[4]{}, tc[4]{}, vector = 0;
    int count[4]{};
    int pre[4]{};
    bool wantTc[4]{}, ip[4]{};
    std::function<void(int)> zc = [](int) {};
    void write(int c, uint8_t v) {
        if (wantTc[c]) { tc[c] = v; count[c] = v ? v : 256; pre[c] = 0; wantTc[c] = false; ctrl[c] &= ~0x02; return; }
        if (!(v & 1)) { if (c == 0) vector = v & 0xF8; return; }
        ctrl[c] = v;
        if (v & 0x04) wantTc[c] = true;
        if ((v & 0x02) || !(v & 0x80)) ip[c] = false;
    }
    uint8_t read(int c) const { return uint8_t(count[c]); }
    bool running(int c) const { return !(ctrl[c] & 0x02) && !wantTc[c] && (ctrl[c] & 1); }
    void dec(int c) {
        if (--count[c] <= 0) { count[c] = tc[c] ? tc[c] : 256; if (ctrl[c] & 0x80) ip[c] = true; zc(c); }
    }
    void tick(int cycles) {
        for (int c = 0; c < 4; c++) {
            if (!running(c) || (ctrl[c] & 0x40)) continue;        // counter mode counts trigger edges
            int p = (ctrl[c] & 0x20) ? 256 : 16;
            pre[c] += cycles;
            while (pre[c] >= p) { pre[c] -= p; dec(c); }
        }
    }
    void trigger(int c) { if (running(c) && (ctrl[c] & 0x40)) dec(c); }
};

struct MdfsSio {
    uint8_t wr[2][8]{}, ptr[2]{};
    bool extIP[2]{}, rxIP[2]{}, txIP[2]{};
    uint8_t rr0[2] = {0x2C, 0x2C}, rr0Latched[2] = {0x2C, 0x2C};
    bool latched[2]{};
    int txBusy[2]{};
    uint8_t rxData[2]{};
    std::vector<uint8_t> rxQueue[2];
    // SDLC (channel A, Econet): bytes of a frame arriving (the last flagged
    // end of frame), the frame going out, and RR1
    struct SdlcByte { uint8_t b; bool first, eof; };
    std::vector<SdlcByte> sdlcRx;
    std::vector<uint8_t> txFrame;
    bool spIP[2]{}, txFull[2]{}, txIdle[2]{};
    // How long a frame waits for its next byte. The program drops RTS after the
    // last one, so while RTS is up there's more to come, however long its timer
    // or the hard disc holds it up; ended there, half a message would go out.
    static constexpr int UNDERRUN_GRACE = 1500, HELD_UP = 120000;
    int heldUp[2]{};
    uint8_t txHold[2]{}, rr1[2] = {0x01, 0x01};
    int sdlcByteCycles = 192;           // 32us a byte, as the ADLC model's wire
    std::function<void(const std::vector<uint8_t>&)> sendFrame = [](const std::vector<uint8_t>&) {};
    bool sdlc(int c) const { return (wr[c][4] & 0x30) == 0x20; }
    int rxGap[2]{};
    int byteCycles = 600;               // one character's time on the wire (roughly)
    std::function<void(int, uint8_t)> txByte = [](int, uint8_t) {};
    uint8_t rr0Now(int c) const { return latched[c] ? rr0Latched[c] : rr0[c]; }
    // an input pin moved (bit of RR0: 3 DCD, 4 SYNC, 5 CTS)
    void setInput(int c, uint8_t bit, bool on) {
        uint8_t n = on ? uint8_t(rr0[c] | bit) : uint8_t(rr0[c] & ~bit);
        if (n == rr0[c]) return;
        rr0[c] = n;
        if (!latched[c] && (wr[c][1] & 1)) { latched[c] = true; rr0Latched[c] = n; extIP[c] = true; }
    }
    void control(int c, uint8_t v) {
        int p = ptr[c]; ptr[c] = 0;
        if (p == 0) {
            ptr[c] = v & 7;
            switch ((v >> 3) & 7) {
                case 1: if (c == 0) { txFrame.clear(); txIdle[0] = false; } break;       // abort the frame
                case 2: latched[c] = false; extIP[c] = false; break;           // reset ext/status interrupts
                case 3: for (auto& r : wr[c]) r = 0; extIP[c] = rxIP[c] = txIP[c] = spIP[c] = false; latched[c] = false;
                        txFull[c] = txIdle[c] = false; txBusy[c] = 0; if (c == 0) { sdlcRx.clear(); txFrame.clear(); } break;
                case 5: txIP[c] = false; break;
                case 6: rr1[c] = sdlc(c) ? 0x07 : 0x01; spIP[c] = false; break;        // error reset
                default: break;
            }
            if ((v & 0xC0) == 0xC0) rr0[c] &= ~0x40;                                // reset Tx underrun/EOM latch
            return;
        }
        wr[c][p] = v;
        // A character that came while receive interrupts were off interrupts
        // as they're turned on. (Forgotten, it was never read, and the server
        // heard nothing more.)
        if (p == 1 && (v & 0x18) && (rr0[c] & 1)) { if (sdlc(c) && (rr1[c] & 0x80)) spIP[c] = true; else rxIP[c] = true; }
        // Receiver off: a frame part way in is lost. Hunting for a flag: what's
        // left of the frame being read is skipped. (Kept, it would hold the
        // line busy for ever, with the server waiting for it to clear.)
        if (p == 3 && c == 0 && sdlc(0) && (!(v & 1) || ((v & 0x10) && !sdlcRx.empty() && !sdlcRx.front().first))) {
            sdlcRx.clear(); rr0[0] &= ~1; rxIP[0] = spIP[0] = false;
        }
    }
    void data(int c, uint8_t v) {
        txIP[c] = false;
        if (!sdlc(c)) { txBusy[c] = byteCycles; txByte(c, v); return; }
        if (!txBusy[c] || txIdle[c]) { txFrame.push_back(v); txBusy[c] = sdlcByteCycles; txIdle[c] = false; if (wr[c][1] & 0x02) txIP[c] = true; }
        else { txHold[c] = v; txFull[c] = true; }
    }
    uint8_t readData(int c) { rxIP[c] = false; spIP[c] = false; rr0[c] &= ~1; return rxData[c]; }
    uint8_t status(int c) {
        int p = ptr[c]; ptr[c] = 0;
        if (p == 2 && c == 1) return vectorOut();
        if (p == 1) return rr1[c];
        uint8_t r = rr0Now(c);
        bool empty = sdlc(c) ? !txFull[c] : !txBusy[c];
        return uint8_t((r & ~0x45) | (rr0[c] & 0x41) | (empty ? 0x04 : 0));
    }
    void tick(int cycles) {
        for (int c = 0; c < 2; c++) {
            if (txBusy[c] && (txBusy[c] -= cycles) <= 0) {
                txBusy[c] = 0;
                if (!sdlc(c)) { if (wr[c][1] & 0x02) txIP[c] = true; }
                else if (txFull[c]) {                                           // the next byte to the shift register
                    txFrame.push_back(txHold[c]); txFull[c] = false; txBusy[c] = sdlcByteCycles;
                    if (wr[c][1] & 0x02) txIP[c] = true;
                } else if (!txFrame.empty() && !txIdle[c]) {
                    // nothing to send: a frame ends here. (The chip would
                    // underrun at once; a short grace stands in for the
                    // real machine's tighter interrupt timing.)
                    txIdle[c] = true; txBusy[c] = UNDERRUN_GRACE; heldUp[c] = 0;
                } else if (!txFrame.empty() && (wr[c][5] & 0x02) && heldUp[c] < HELD_UP) {
                    txBusy[c] = 100; heldUp[c] += 100;
                } else if (!txFrame.empty()) {                                  // underrun: CRC, flag, end of message
                    txIdle[c] = false;
                    std::vector<uint8_t> f; f.swap(txFrame);
                    rr0[c] |= 0x40;
                    if (!latched[c] && (wr[c][1] & 1)) { latched[c] = true; rr0Latched[c] = rr0[c]; extIP[c] = true; }
                    sendFrame(f);
                }
            }
            if (rxGap[c] > 0) rxGap[c] -= cycles;
            if (c == 0 && sdlc(0)) {
                if (!sdlcRx.empty() && rxGap[0] <= 0 && !(rr0[0] & 1) && (wr[0][3] & 1)) {
                    SdlcByte e = sdlcRx.front(); sdlcRx.erase(sdlcRx.begin());
                    rxData[0] = e.b; rr0[0] |= 1; rxGap[0] = sdlcByteCycles;
                    int mode = (wr[0][1] >> 3) & 3;
                    if (e.eof) { rr1[0] = 0x87; if (mode) spIP[0] = true; }
                    else if (mode >= 2 || (mode == 1 && e.first)) rxIP[0] = true;
                }
                continue;
            }
            if (!rxQueue[c].empty() && rxGap[c] <= 0 && !(rr0[c] & 1) && (wr[c][3] & 1)) {
                rxData[c] = rxQueue[c].front(); rxQueue[c].erase(rxQueue[c].begin());
                rr0[c] |= 1; rxGap[c] = byteCycles;
                if (wr[c][1] & 0x18) rxIP[c] = true;
            }
        }
    }
    // the highest source pending, as status-affects-vector codes it, or -1
    int pending() const {
        if (spIP[0]) return 7;
        if (rxIP[0]) return 6;
        if (txIP[0] && (wr[0][1] & 2)) return 4;
        if (extIP[0] && (wr[0][1] & 1)) return 5;
        if (spIP[1]) return 3;
        if (rxIP[1]) return 2;
        if (txIP[1] && (wr[1][1] & 2)) return 0;
        if (extIP[1] && (wr[1][1] & 1)) return 1;
        return -1;
    }
    bool irq() const { return pending() >= 0; }
    void acknowledge() {
        switch (pending()) {
            case 4: txIP[0] = false; break;
            case 0: txIP[1] = false; break;
            case 5: extIP[0] = false; break;
            case 1: extIP[1] = false; break;
            default: break;                                                     // receive: cleared by reading the data
        }
    }
    uint8_t vectorOut() const {
        uint8_t v = wr[1][2];
        if (!(wr[1][1] & 0x04)) return v;
        int code = pending(); if (code < 0) code = 3;                          // (no interrupt reads as B special)
        return uint8_t((v & 0xF1) | (code << 1));
    }
};

struct MdfsRtc {
    uint8_t reg[64]{};
    uint8_t addr = 0;
    long ticks = 0, secTicks = 0;
    bool irq = false;
    void setTime() {
        time_t t = time(nullptr); struct tm tm; localtime_r(&t, &tm);
        auto enc = [&](int v) { return (reg[0x0B] & 4) ? uint8_t(v) : uint8_t((v / 10) << 4 | (v % 10)); };
        reg[0] = enc(tm.tm_sec); reg[2] = enc(tm.tm_min); reg[4] = enc(tm.tm_hour);
        reg[6] = enc(tm.tm_wday + 1); reg[7] = enc(tm.tm_mday); reg[8] = enc(tm.tm_mon + 1); reg[9] = enc(tm.tm_year % 100);
    }
    uint8_t read() {
        if (addr < 10) setTime();
        if (addr == 0x0C) { uint8_t v = reg[0x0C]; reg[0x0C] = 0; irq = false; return v; }
        if (addr == 0x0D) return 0x80;                      // battery fine
        if (addr == 0x0A) return reg[0x0A] & 0x7F;          // never mid-update
        return reg[addr & 63];
    }
    void write(uint8_t v) { if (addr != 0x0C && addr != 0x0D) reg[addr & 63] = v; }
    // the update-ended interrupt once a second, and the periodic one
    void tick(int cycles, double hz) {
        secTicks += cycles;
        if (secTicks >= long(hz)) {
            secTicks -= long(hz);
            reg[0x0C] |= 0x10;
            if (reg[0x0B] & 0x10) { reg[0x0C] |= 0x80; irq = true; }
        }
        int rate = reg[0x0A] & 15;
        if (!rate) return;
        double period = rate <= 2 ? hz * (1 << (rate + 6)) / 32768.0 : hz * (1 << (rate - 1)) / 32768.0;
        ticks += cycles;
        if (ticks >= period) {
            ticks -= long(period);
            reg[0x0C] |= 0x40;
            if (reg[0x0B] & 0x40) { reg[0x0C] |= 0x80; irq = true; }
        }
    }
};

class Mdfs;
// The box on the virtual Econet: frames to and from the SIO's channel A.
struct MdfsNet : EconetStation {
    Mdfs* m;
    explicit MdfsNet(Mdfs* box) : m(box) {}
    uint8_t econetId() const override;
    void econetReceive(const std::vector<uint8_t>& f) override;
};

class Mdfs : public Z80Bus {
public:
    static constexpr double HZ = 6000000.0;
    uint8_t rom[0x2000]{};
    std::vector<uint8_t> ram = std::vector<uint8_t>(0x40000);
    bool romIn = true, inNmi = false;
    uint8_t bankReg = 0;
    uint8_t panel = 0x84;               // IN 34: bit 2 button (0 = pressed), bit 7 key (0 = utility)
    Z80 cpu{this};
    MdfsCtc ctc;
    MdfsSio sio;
    MdfsRtc rtc;
    Wd177x fdc;
    WdDisk floppy[4];
    uint8_t driveReg = 0;
    // latch 0 (08-0F/48-4F): bits 0-3 LEDs, 4 ?, 5 ACK, 6 SEL, 7 ?
    // latch 1 (28-2F/68-6F): bits 0-1 LEDs, 2 ?, 4 RST, 5 BSY, 7 ROM off
    uint8_t latch[2]{};
    uint8_t scsiData = 0;
    bool scsiTrig = false;
    // the hard disc on the SCSI bus (ID 0) and the bus phase it's driving
    ScsiDisk hd;
    int hdId = 0;
    enum { BUS_FREE, BUS_SELECTED, BUS_COMMAND, BUS_DATA_IN, BUS_DATA_OUT, BUS_STATUS, BUS_MESSAGE };
    int busPhase = BUS_FREE;
    bool req = false;
    long long reqAt = 0;
    bool scsiTrace = false;
    void scheduleReq(int delay) { reqAt = cycles + delay; }
    void scsiTick() {
        if (reqAt && cycles >= reqAt) { reqAt = 0; req = true; scsiLines(); }
    }
    // a byte moved by the host's read or write of port 00
    uint8_t scsiTransfer(bool write, uint8_t v) {
        if (!req) return scsiData;
        reqDrop();
        const int NEXT = 4, TURN = 300;                         // the target's delays, in CPU cycles
        switch (busPhase) {
            case BUS_COMMAND:
                if (!write) break;
                if (hd.commandByte(v)) {
                    if (scsiTrace) { printf("SCSI cmd"); for (int i = 0; i < hd.cdbLen; i++) printf(" %02X", hd.cdb[i]); printf(" -> status %02X, %zu bytes\n", hd.status, hd.buf.size()); }
                    busPhase = hd.dataLeft() ? (hd.dataOut ? BUS_DATA_OUT : BUS_DATA_IN) : BUS_STATUS;
                    scheduleReq(TURN);
                } else scheduleReq(NEXT);
                break;
            case BUS_DATA_IN:
                v = hd.dataIn();
                if (!hd.dataLeft()) { busPhase = BUS_STATUS; scheduleReq(TURN); } else scheduleReq(NEXT);
                return v;
            case BUS_DATA_OUT:
                if (!write) break;
                hd.dataOutByte(v);
                if (!hd.dataLeft()) { busPhase = BUS_STATUS; scheduleReq(TURN); } else scheduleReq(NEXT);
                break;
            case BUS_STATUS:
                busPhase = BUS_MESSAGE; scheduleReq(TURN);
                return hd.status;
            case BUS_MESSAGE:
                busPhase = BUS_FREE; reqAt = 0;
                return 0x00;                                        // command complete
        }
        return scsiData;
    }
    long long cycles = 0;
    static constexpr int SIO_DEV = -1;
    std::vector<int> ius;               // devices in service: the SIO, CTC channels 0-3
    bool lastRtc = false, lastDrq = false, lastIntrq = false;
    std::function<void(uint8_t)> parallel = [](uint8_t) {};
    // Econet: frames waiting to be heard, and what the wire is doing (IN 34
    // bit 0 is high while the line is held, through a four-way handshake)
    MdfsNet net{this};
    bool onNet = false;
    struct Pending { std::vector<uint8_t> f; long long at; };
    std::deque<Pending> netIn;
    long long lastFrameAt = -1000000000LL;
    int wirePhase = 0;                  // 0 idle, 1 scout sent, 2 scout acked, 3 data sent
    static constexpr long TURNAROUND = 1200, HOLD = long(HZ * 0.06), GAP = 2000;
    void wireSeen(const std::vector<uint8_t>& f) {
        bool ack = f.size() == 4;
        if (ack) wirePhase = (wirePhase == 1) ? 2 : 0;
        else if (f[0] == 0xFF) wirePhase = 0;                       // broadcast: no handshake
        else if (wirePhase == 2) wirePhase = 3;
        else if (wirePhase == 1) wirePhase = 0;                     // an immediate operation's reply
        else wirePhase = 1;
        lastFrameAt = cycles;
    }
    bool lineBusy() const {
        if (!netIn.empty() || !sio.sdlcRx.empty() || !sio.txFrame.empty()) return true;
        if ((sio.wr[0][5] & 0x0A) == 0x0A) return true;            // our own RTS: flag fill
        return cycles - lastFrameAt < (wirePhase ? HOLD : GAP);
    }
    void attachNet(bool on) {
        if (on == onNet) return;
        onNet = on;
        if (on) Econet::net().attach(&net); else Econet::net().detach(&net);
    }
    // A frame for the box runs it on at once (up to a few milliseconds, or
    // until it answers), so that it acks inside the sender's timeouts
    // however the machines' frames interleave; the time is paid back from
    // the box's next slice.
    long long ahead = 0;
    bool running = false, stopOnTx = false, sent = false;
    static constexpr long RUN_AHEAD = 120000;
    void netReceive(const std::vector<uint8_t>& f) {
        wireSeen(f);
        netIn.push_back({f, cycles + TURNAROUND});
        if (running) return;
        long long start = cycles;
        stopOnTx = true; sent = false;
        run(RUN_AHEAD + long(f.size()) * sio.sdlcByteCycles * 3);   // (a long frame takes as long again to read in, and longer when the hard disc's busy)
        stopOnTx = false;
        ahead += cycles - start;
    }
    // Run a slice of real time (less whatever was run ahead).
    void runSlice(long n) {
        long long pay = std::min<long long>(ahead, n);
        ahead -= pay;
        if (n - pay > 0) run(long(n - pay));
    }
    void netTick() {
        if ((sio.wr[0][5] & 0x0A) == 0x0A || !sio.txFrame.empty()) return;      // sending: it can't hear
        if (netIn.empty() || !sio.sdlcRx.empty() || (sio.rr0[0] & 1) || netIn.front().at > cycles) return;
        Pending p = std::move(netIn.front());
        netIn.pop_front();
        const auto& f = p.f;
        if (!sio.sdlc(0) || !(sio.wr[0][3] & 1) || f.size() < 2) return;
        if ((sio.wr[0][3] & 0x04) && f[0] != sio.wr[0][6] && f[0] != 0xFF) return;   // address search
        for (size_t i = 0; i < f.size(); i++) sio.sdlcRx.push_back({f[i], i == 0, false});
        sio.sdlcRx.push_back({0, false, false});                    // the CRC
        sio.sdlcRx.push_back({0, false, true});
    }
    // debugging
    bool trace = false;
    std::function<void()> pcHook;
    std::function<void(bool, uint8_t, uint8_t)> ioHook;
    uint16_t watchAddr = 0;
    std::function<void(uint16_t, uint8_t)> watchHook;

    Mdfs() {
        fdc.cyclesPerByte = 32 * HZ / 1e6;
        fdc.stepCycles = int(HZ * 0.006);
        fdc.settleCycles = int(HZ * 0.015);
        fdc.readyWithoutDrive = true;
        fdc.headLoadCycles = int(HZ * 0.055);
        for (auto& d : floppy) { d.tracks = 80; d.sides = 2; d.sectors = 5; d.secSize = 1024; d.firstSector = 0; }
        sio.sendFrame = [this](const std::vector<uint8_t>& f) {
            wireSeen(f);
            sent = true;
            // One wire: what came while the box was sending wasn't heard. (A
            // scout sent twice would otherwise be taken for the data after it.)
            netIn.clear();
            if (onNet && f.size() >= 4) Econet::net().transmit(&net, f);
        };
    }
    ~Mdfs() { attachNet(false); }
    bool loadRom(const uint8_t* p, size_t n) { if (n < 0x2000) return false; memcpy(rom, p, 0x2000); return true; }
    // Power on. Without saved settings the front button is held while it
    // starts, so the clock chip's memory gets SJ's defaults (station 254).
    // Then either the file server starts at once (no 30-second wait for
    // someone to choose), or, with the key turned, utility mode: SJ's menu
    // on the serial port.
    int bootStep = 0;
    long long bootAt = 0;
    bool bootUtility = false;
    void powerOn(bool utility = false, bool keepSettings = false) {
        reset();
        bootUtility = utility;
        panel = keepSettings ? 0x84 : 0x80;
        bootStep = 1; bootAt = cycles;
    }
    void bootSteps() {
        if (bootStep == 1 && cycles - bootAt > 200000) { panel = 0x84; bootStep = 2; }
        else if (bootStep == 2 && cpu.PC == 0x020D && !romIn) {
            if (!bootUtility) { ram[0x204E] = 0; bootStep = 0; }
            else { panel = 0x00; bootStep = 3; bootAt = cycles; }      // press the button, key at utility
        } else if (bootStep == 3 && cycles - bootAt > 3000000) { panel = 0x04; bootStep = 0; }
    }
    // The front panel's key while it's running: SYST lets the system manager do what SJ's software keeps
    // for that (the password file, the clock). A box switched on with it there goes to utility mode, so
    // starting puts it back at RUN.
    bool atSyst() const { return !(panel & 0x80); }
    bool turnKey(bool syst) {
        if (bootStep) return false;                                       // still starting
        panel = uint8_t(syst ? panel & ~0x80 : panel | 0x80);
        return true;
    }
    // the clock chip's battery-backed memory (SJ's settings and its checksum)
    static constexpr int NV_FIRST = 0x0E, NV_SIZE = 50;
    void getSettings(uint8_t* out) const { memcpy(out, rtc.reg + NV_FIRST, NV_SIZE); }
    void setSettings(const uint8_t* in) { memcpy(rtc.reg + NV_FIRST, in, NV_SIZE); }
    void reset() {
        ius.clear(); romIn = true; inNmi = false; busPhase = BUS_FREE; req = false; reqAt = 0; latch[0] = latch[1] = 0; bankReg = 0;
        cpu.reset(); fdc.reset(); fdc.drive = nullptr;
    }

    uint8_t* at(uint16_t a) {
        if (a < 0xC000) return &ram[a];
        // the floppy's NMI handler reaches the bank in the low nibble (the
        // "DMA" bank) until its RETN
        size_t bank = inNmi ? (bankReg & 15) : (bankReg >> 4);
        return &ram[bank * 0x4000 + (a & 0x3FFF)];
    }
    uint8_t read(uint16_t a) override { return (romIn && a < 0x2000) ? rom[a] : *at(a); }
    void write(uint16_t a, uint8_t v) override { if (watchHook && a == watchAddr) watchHook(a, v); *at(a) = v; }

    // SCSI bus status (active low): 0 RST, 1 SEL, 2 I/O, 3 C/D, 4 MSG, 5 REQ, 6 BSY, 7 ACK
    uint8_t scsiStatus() const {
        uint8_t s = 0xFF;
        if (latch[1] & 0x10) s &= ~0x01;
        if (latch[0] & 0x40) s &= ~0x02;
        if (latch[1] & 0x20) s &= ~0x40;
        if (latch[0] & 0x20) s &= ~0x80;
        if (busPhase != BUS_FREE) s &= ~0x40;                       // the target's BSY
        if (req) s &= ~0x20;
        switch (busPhase) {                                         // I/O (bit 2), C/D (bit 3), MSG (bit 4)
            case BUS_COMMAND: s &= ~0x08; break;
            case BUS_DATA_IN: s &= ~0x04; break;
            case BUS_STATUS: s &= ~0x0C; break;
            case BUS_MESSAGE: s &= ~0x1C; break;
            default: break;
        }
        return s;
    }
    // CTC channel 0 counts selections of the host's own ID (SEL with data bit 7)
    void scsiLines() {
        // CTC channel 0's input: REQ, gated by latch bits 7 and 4 (the
        // driver closes the gate while it handles a byte and opens it
        // again after); the self-test also sees SEL with data bit 7
        bool sel = latch[0] & 0x40;
        bool t = (sel && (scsiData & 0x80)) || (req && (latch[0] & 0x90) == 0x90);
        if (t && !scsiTrig) ctc.trigger(0);
        scsiTrig = t;
        if (latch[1] & 0x10) { busPhase = BUS_FREE; req = false; reqAt = 0; return; }        // RST
        if (busPhase == BUS_FREE && sel && hd.present() && (scsiData & 0x80) && (scsiData & (1 << hdId))) busPhase = BUS_SELECTED;
        else if (busPhase == BUS_SELECTED && !sel) { busPhase = BUS_COMMAND; hd.startCommand(); scheduleReq(300); }
    }
    void reqDrop() { req = false; scsiLines(); }

    uint8_t in(uint16_t port) override {
        uint8_t p = port & 0xFF, v = inner(p);
        if (ioHook) ioHook(false, p, v);
        return v;
    }
    uint8_t inner(uint8_t p) {
        switch (p) {
            case 0x00: return scsiTransfer(false, 0);
            case 0x01: return scsiStatus();
            case 0x04: case 0x05: case 0x06: case 0x07: return fdc.read(p & 3);
            case 0x30: return sio.readData(0);
            case 0x31: return sio.status(0);
            case 0x32: return sio.readData(1);
            case 0x33: return sio.status(1);
            case 0x34: return uint8_t(0x7A | panel | (lineBusy() ? 1 : 0));
            case 0x35: case 0x36: return 0xFF;                          // floppy motor on / off
            case 0x38: case 0x39: case 0x3A: case 0x3B: return ctc.read(p & 3);
            case 0x3D: return rtc.read();
        }
        if (trace) printf("IN  %02X pc=%04X\n", p, cpu.PC);
        return 0xFF;
    }
    void out(uint16_t port, uint8_t v) override {
        uint8_t p = port & 0xFF;
        if (ioHook) ioHook(true, p, v);
        switch (p) {
            case 0x00: scsiData = v; scsiTransfer(true, v); scsiLines(); return;
            case 0x04: case 0x05: case 0x06: case 0x07: fdc.write(p & 3, v); return;
            case 0x30: case 0x32: sio.data(p == 0x30 ? 0 : 1, v); return;
            case 0x31: sio.control(0, v); return;
            case 0x33: sio.control(1, v); return;
            case 0x34: bankReg = v; return;
            case 0x36: parallel(v); ctc.trigger(3); return;      // the printer's ACK clocks CTC channel 3
            case 0x37: selectDrive(v); return;
            case 0x38: case 0x39: case 0x3A: case 0x3B: ctc.write(p & 3, v); return;
            case 0x3C: rtc.addr = v & 63; return;
            case 0x3D: rtc.write(v); return;
        }
        if ((p & 0xB8) == 0x08 || (p & 0xB8) == 0x28) {
            int l = (p >> 5) & 1, bit = p & 7;
            bool on = p & 0x40;
            uint8_t old = latch[l];
            latch[l] = on ? uint8_t(latch[l] | (1 << bit)) : uint8_t(latch[l] & ~(1 << bit));
            if (l == 1 && bit == 7) romIn = !on;
            if (old != latch[l]) scsiLines();
            return;
        }
        if (trace) printf("OUT %02X=%02X pc=%04X\n", p, v, cpu.PC);
    }
    void selectDrive(uint8_t v) {
        driveReg = v;
        fdc.drive = nullptr;
        for (int i = 0; i < 4; i++) if (v & (1 << i)) { fdc.drive = &floppy[i]; break; }
        fdc.side = (v >> 4) & 1;
    }
    bool blocked(int dev) const { for (int d : ius) if (d <= dev) return true; return false; }

    // run for n CPU cycles
    void run(long n) {
        long long end = cycles + n;
        bool was = running;
        running = true;
        while (cycles < end && !(stopOnTx && sent)) {
            if (pcHook) pcHook();
            if (bootStep) bootSteps();
            bool ed = read(cpu.PC) == 0xED;
            uint8_t op2 = ed ? read(uint16_t(cpu.PC + 1)) : 0;
            bool reti = op2 == 0x4D;
            if (op2 == 0x45) inNmi = false;              // RETN
            int t = cpu.step();
            if (t <= 0) t = 4;
            if (reti && !ius.empty()) ius.pop_back();
            cycles += t;
            ctc.tick(t);
            sio.tick(t);
            if (onNet) netTick();
            if (reqAt) scsiTick();
            rtc.tick(t, HZ);
            if (rtc.irq && !lastRtc) ctc.trigger(1);
            lastRtc = rtc.irq;
            fdc.tick(t);
            if (fdc.drq && !lastDrq) { cycles += cpu.nmi(); inNmi = true; }
            lastDrq = fdc.drq;
            if (fdc.intrq != lastIntrq) { sio.setInput(1, 0x10, !fdc.intrq); lastIntrq = fdc.intrq; }
            // maskable interrupts down the daisy chain: SIO, then CTC (whose
            // handlers turn interrupts back on for the network's sake); a
            // device in service holds off itself and those after it until its
            // handler's RETI
            if (cpu.iff1) {
                if (sio.irq() && !blocked(SIO_DEV)) {
                    uint8_t v = sio.vectorOut();
                    int u = cpu.interrupt(v);
                    if (u) { sio.acknowledge(); ius.push_back(SIO_DEV); cycles += u; }
                } else {
                    int c = -1;
                    for (int i = 0; i < 4 && c < 0; i++) if (ctc.ip[i]) c = i;
                    if (c >= 0 && !blocked(c)) {
                        int u = cpu.interrupt(uint8_t(ctc.vector | (c << 1)));
                        if (u) { ctc.ip[c] = false; ius.push_back(c); cycles += u; }
                    }
                }
            }
        }
        running = was;
    }
};

inline uint8_t MdfsNet::econetId() const { return m->sio.sdlc(0) ? m->sio.wr[0][6] : 0; }
inline void MdfsNet::econetReceive(const std::vector<uint8_t>& f) { m->netReceive(f); }
