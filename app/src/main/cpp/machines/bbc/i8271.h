// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
// The Intel 8271 floppy disc controller, as the original BBC Micro Model B
// and Model A had it (with Acorn's DFS 0.90 or 1.20), in non-DMA mode: each
// byte it wants or has raises its interrupt, the BBC's NMI.
//
// At &FE80-&FE87: 0 status (read) / command (write), 1 result / parameter,
// 2 reset (write), 4 data. A command's top two bits select drive 0 or 1;
// the second surface (DFS drives 2 and 3) is chosen by bit 5 of the drive
// control output port, special register &23.
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

class I8271 {
public:
    // Where sector s of track t on surface (side) h is in the disc image, or
    // -1 when the disc in the drive hasn't got it. drive is 0 or 1.
    std::function<int(int drive, int t, int h, int s)> sector;
    std::function<bool(int drive)> ready;             // a disc in that drive
    std::vector<uint8_t>* images[2] = {nullptr, nullptr};     // the drives' discs
    std::function<void(int drive)> written;           // that disc has been written to
    // A real disc (through a Greaseweazle): wait says the track isn't here yet (ask again
    // shortly); writable says whether the track can be written; wroteTrack follows each write.
    std::function<bool(int drive, int t, int h)> wait, writable;
    std::function<void(int drive, int t, int h)> wroteTrack;
    // Formatting a real disc: the IDs (4 bytes a sector) and the sector size; returns -1
    // to leave it to the image, 0 when done, 1 when the disc is write protected.
    std::function<int(int drive, int t, int h, const uint8_t* ids, int count, int size)> formatTrack;
    std::function<bool(int drive, int t, int h)> settled;   // the formatted track is on the real disc

    void reset() {
        status = result = data = 0;
        cmd = 0; nParams = needed = 0;
        phase = IDLE; timer = 0;
        memset(regs, 0, sizeof regs);
        regs[0x10] = regs[0x11] = regs[0x18] = regs[0x19] = 0xFF;    // no bad tracks
        motor = 0;
    }

    bool irq() const { return status & 0x08; }
    bool busy() const { return (status & 0x80) || motor > 0; }

    uint8_t read(int reg) {
        switch (reg & 7) {
            case 0: return status;
            case 1: status &= ~0x18; return result;                // reading the result clears the interrupt
            case 4: status &= ~0x0C; return data;                  // and a byte taken clears the request
            default: return 0xFF;
        }
    }

    void write(int reg, uint8_t v) {
        switch (reg & 7) {
            case 0:
                if (status & 0x80) return;
                cmd = v; nParams = 0;
                needed = paramCount(v & 0x3F);
                status = 0x80;
                status &= ~0x18;
                if (!needed) start();
                break;
            case 1:
                if (!(status & 0x80) || nParams >= needed) return;
                params[nParams++] = v;
                if (nParams == needed) start();
                break;
            case 2:
                if (v & 1) reset();
                break;
            case 4:
                data = v; status &= ~0x0C; dataIn = true;
                break;
        }
    }

    // Each 2 MHz cycle.
    void tick() {
        if (motor > 0) motor--;
        if (timer <= 0 || --timer > 0) return;
        step();
    }

    void save(std::vector<uint8_t>& w) const {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(this) + offsetof(I8271, status);
        w.insert(w.end(), p, p + (offsetof(I8271, endState) - offsetof(I8271, status)));
        w.insert(w.end(), buf, buf + sizeof buf);
    }
    bool load(const uint8_t* d, size_t n) {
        size_t s = offsetof(I8271, endState) - offsetof(I8271, status);
        if (n != s + sizeof buf) return false;
        memcpy(reinterpret_cast<uint8_t*>(this) + offsetof(I8271, status), d, s);
        memcpy(buf, d + s, sizeof buf);
        return true;
    }

    uint8_t currentTrack(int drive) const { return regs[drive ? 0x1A : 0x12]; }

private:
    enum Phase : uint8_t { IDLE, SEEKING, READING, WRITING, FORMATTING, READ_ID, VERIFYING, FINISH };

    static int paramCount(int c) {
        switch (c) {
            case 0x0A: case 0x0E: case 0x12: case 0x16: case 0x1E: return 2;
            case 0x0B: case 0x0F: case 0x13: case 0x17: case 0x1B: case 0x1F: return 3;
            case 0x00: case 0x04: return 5;               // scan data (not used by the DFS): finishes at once
            case 0x23: return 5;                          // format
            case 0x29: return 1;                          // seek
            case 0x2C: return 0;                          // read drive status
            case 0x35: return 4;                          // specify
            case 0x3A: return 2;                          // write special register
            case 0x3D: return 1;                          // read special register
            default: return 0;
        }
    }

    int drive() const { return (cmd & 0x80) ? 1 : 0; }
    int side() const { return (regs[0x23] & 0x20) ? 1 : 0; }

    // The physical track for a logical one: the 8271 steps over its bad tracks.
    int physical(int t) const {
        int d = drive(), p = t;
        uint8_t b1 = regs[d ? 0x18 : 0x10], b2 = regs[d ? 0x19 : 0x11];
        if (b1 != 0xFF && t >= b1) p++;
        if (b2 != 0xFF && t >= b2) p++;
        return p;
    }

    void finish(uint8_t res, bool interrupt = true) {
        result = res;
        phase = IDLE;
        status = uint8_t(0x10 | (interrupt ? 0x08 : 0));
        motor = 4000000;                              // the drive light stays on a couple of seconds
    }

    // Seek to a logical track, then go on in phase next after the head has moved.
    void seekThen(int t, Phase next) {
        int d = drive();
        int from = regs[d ? 0x1A : 0x12];
        int steps = std::abs(physical(t) - physical(from));
        regs[d ? 0x1A : 0x12] = uint8_t(t);
        phase = next;
        timer = 400 + steps * 6000 + (motor > 0 ? 0 : 40000);
        motor = 4000000;
    }

    void start() {
        int c = cmd & 0x3F;
        track = params[0];
        sec = params[1];
        count = 1; size = 128;
        if (c == 0x0B || c == 0x0F || c == 0x13 || c == 0x17 || c == 0x1F) {
            count = params[2] & 0x1F; size = 128 << (params[2] >> 5);
            if (!count) count = 32;
        }
        pos = 0; dataIn = false;
        switch (c) {
            case 0x0A: case 0x0B: case 0x0E: case 0x0F: seekThen(track, WRITING); break;
            case 0x12: case 0x13: case 0x16: case 0x17: seekThen(track, READING); break;
            case 0x1E: case 0x1F: seekThen(track, VERIFYING); break;
            case 0x1B: count = params[2]; sec = 0; seekThen(track, READ_ID); break;
            case 0x23: count = params[2] & 0x1F; size = 128 << (params[2] >> 5); seekThen(track, FORMATTING); break;
            case 0x29: seekThen(track, FINISH); break;
            case 0x2C: {                                  // read drive status: no interrupt
                uint8_t s = 0;
                if (ready && ready(0)) s |= 0x04;
                if (ready && ready(1)) s |= 0x40;
                if (!regs[drive() ? 0x1A : 0x12]) s |= 0x02;    // track 0
                finish(s, false);
                break;
            }
            case 0x35: status = 0; phase = IDLE; break;   // specify: no result
            case 0x3A: regs[params[0] & 0xFF] = params[1]; status = 0; phase = IDLE; break;
            case 0x3D: finish(regs[params[0] & 0xFF], false); break;
            default: finish(0); break;
        }
    }

    bool waiting() {                                  // a real disc's track still being read
        if (wait && wait(drive(), physical(track), side())) { timer = 2000; return true; }
        return false;
    }

    bool fetch() {                                    // sector sec into buf, false if it isn't there
        int off = sector ? sector(drive(), physical(track), side(), sec) : -1;
        const std::vector<uint8_t>* image = images[drive()];
        if (off < 0 || !image) return false;
        for (int i = 0; i < size && i < (int)sizeof buf; i++) buf[i] = off + i < (int)image->size() ? (*image)[off + i] : 0;
        return true;
    }

    void step() {
        switch (phase) {
            case FINISH:
                if (settling && settled && !settled(drive(), physical(track), side())) { timer = 2000; break; }
                settling = false;
                finish(0);
                break;
            case READING:
                if (status & 0x04) { timer = 16; break; }       // the BBC hasn't taken the last byte
                if (pos == 0 && waiting()) break;
                if (pos == 0 && !fetch()) { finish(0x18); break; }      // sector not found
                data = buf[pos++];
                status |= 0x0C;
                if (pos < size) { timer = 128; break; }
                pos = 0; sec++;
                if (--count) { timer = 600; break; }
                phase = FINISH; timer = 200;
                break;
            case VERIFYING:
                if (waiting()) break;
                if (!fetch()) { finish(0x18); break; }
                sec++;
                if (--count) { timer = size * 128; break; }
                finish(0);
                break;
            case WRITING: {
                if (pos == 0 && !dataIn && !(status & 0x04)) {           // ask for the first byte
                    if (waiting()) break;
                    if (writable && !writable(drive(), physical(track), side())) { finish(0x12); break; }    // write protected
                    int off = sector ? sector(drive(), physical(track), side(), sec) : -1;
                    if (off < 0) { finish(0x18); break; }
                    status |= 0x0C; timer = 128; break;
                }
                if (status & 0x04) { timer = 16; break; }
                buf[pos++] = data; dataIn = false;
                if (pos < size) { status |= 0x0C; timer = 128; break; }
                int off = sector(drive(), physical(track), side(), sec);
                std::vector<uint8_t>* image = images[drive()];
                if ((int)image->size() < off + size) image->resize(off + size, 0);
                memcpy(image->data() + off, buf, size);
                if (written) written(drive());
                if (wroteTrack) wroteTrack(drive(), physical(track), side());
                pos = 0; sec++;
                if (--count) { timer = 600; break; }
                phase = FINISH; timer = 200;
                break;
            }
            case FORMATTING: {
                // Four ID bytes a sector (track, head, sector, size) from the BBC,
                // then the sectors are filled with &E5.
                if (pos == 0 && !dataIn && !(status & 0x04)) {
                    if (!(ready && ready(drive()))) { finish(0x10); break; }
                    status |= 0x0C; timer = 128; break;
                }
                if (status & 0x04) { timer = 16; break; }
                ids[pos++ & 127] = data; dataIn = false;
                if (pos < count * 4) { status |= 0x0C; timer = 128; break; }
                if (formatTrack) {
                    int r = formatTrack(drive(), physical(track), side(), ids, count, size);
                    if (r == 1) { finish(0x12); break; }                 // write protected
                    if (r == 2) { finish(0x10); break; }                 // the drive isn't ready
                    if (r == 0) { settling = true; phase = FINISH; timer = 2000; break; }
                }
                std::vector<uint8_t>* image = images[drive()];
                for (int i = 0; i < count; i++) {
                    int off = sector(drive(), physical(track), side(), ids[i * 4 + 2]);
                    if (off < 0) continue;
                    int n = 128 << (ids[i * 4 + 3] & 3);
                    if ((int)image->size() < off + n) image->resize(off + n, 0);
                    memset(image->data() + off, 0xE5, n);
                }
                if (written) written(drive());
                if (wroteTrack) wroteTrack(drive(), physical(track), side());
                phase = FINISH; timer = 2000;
                break;
            }
            case READ_ID:
                if (status & 0x04) { timer = 16; break; }
                if (pos == 0 && waiting()) break;
                if (pos == 0 && !(ready && ready(drive()) && sector && sector(drive(), physical(track), side(), 0) >= 0)) { finish(0x18); break; }
                {
                    int i = pos++;
                    uint8_t id[4] = {uint8_t(track), 0, uint8_t((i / 4) % 10), 1};
                    data = id[i & 3];
                    status |= 0x0C;
                    if (pos < count * 4) { timer = (i & 3) == 3 ? 2400 : 128; break; }
                }
                phase = FINISH; timer = 200;
                break;
            default: break;
        }
    }

public:
    // ---- the state (saved from here to endState)
    uint8_t status = 0, result = 0, data = 0, cmd = 0;
    uint8_t params[5] = {}, nParams = 0, needed = 0;
    uint8_t regs[256] = {};
    Phase phase = IDLE;
    bool dataIn = false;
    int32_t timer = 0, motor = 0;
    int track = 0, sec = 0, count = 0, size = 128, pos = 0;
    uint8_t ids[128] = {};
    uint8_t endState = 0;
    bool settling = false;                            // a formatted track still going onto a real disc (not saved)
    uint8_t buf[2048] = {};
};
