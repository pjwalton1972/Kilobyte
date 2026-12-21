// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Acorn's Winchester interface on the BBC's 1 MHz bus (&FC40-&FC43) with a
// SASI hard disc behind an Adaptec ACB-4000 style controller: 256-byte
// sectors, as ADFS uses them. The disc is a memory-mapped image file.
//
//   &FC40  data (read/write through a latch)
//   &FC41  status: bit 7 C/D, 6 I/O, 5 REQ, 4 IRQ, 1 BSY, 0 MSG
//   &FC42  write: SEL strobe (select the drive whose ID bit is on the bus)
//   &FC43  write: interrupt enable (bit 0)
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#ifdef SCSI_TRACE
#include <cstdio>
#endif
#include "../pc486/ide.h"
#include "../../core/stateio.h"
#include "vp415.h"

struct AcornScsi {
    DiskImage* disc = nullptr;
    enum Phase : uint8_t { BUSFREE, SELECTION, COMMAND, DATAIN, DATAOUT, STATUS, MESSAGE } phase = BUSFREE;
    bool sel = false, irqEnable = false;
    uint8_t latch = 0xFF;                // the data bus output latch: reads back when the target isn't driving it
    uint8_t cmd[10] = {};
    int cmdLen = 6, cmdPos = 0;
    uint8_t buf[256 * 2] = {};
    int bufPos = 0, bufLen = 0;
    uint32_t block = 0, blocks = 0;
    uint8_t status = 0, sense = 0;
    uint32_t senseBlock = 0;
    bool dirty = false;

    // The Domesday system's LaserVision player (the AIV's SCSI): when there is
    // one, it's the target on the bus, in place of the hard disc.
    Vp415* lv = nullptr;

    bool present() const { return lv || (disc && disc->present()); }
    uint32_t sectors() const { return lv ? lv->sectors() : disc && disc->present() ? uint32_t(disc->size / 256) : 0; }

    void reset() { phase = BUSFREE; sel = false; latch = 0xFF; irqEnable = false; cmdPos = 0; bufPos = bufLen = 0; }

    bool irq() const { return irqEnable && phase != BUSFREE && phase != SELECTION; }

    uint8_t read(int r) {
        if (!present()) return 0xFF;
        switch (r & 3) {
        case 0: return readData();
        default: {
            // The status register; &FC42/&FC43 read it too (only A0 is decoded for reads).
            uint8_t s = 0x20;                    // REQ: the target is always ready at once
            bool cd = phase == COMMAND || phase == STATUS || phase == MESSAGE;
            bool io = phase == DATAIN || phase == STATUS || phase == MESSAGE;
            if (cd) s |= 0x80;
            if (io) s |= 0x40;
            if (irq()) s |= 0x10;
            if (phase != BUSFREE) s |= 0x02;
            if (phase == MESSAGE) s |= 0x01;
            // At &FC42, bit 7 says the bus is in a data phase (Amcom's WFS
            // tests it to keep transferring).
            if ((r & 3) >= 2) s = uint8_t((s & 0x7F) | ((phase == DATAIN || phase == DATAOUT) ? 0x80 : 0));
            return s;
        }
        }
    }

    // &FC40 sets the data latch (and passes a byte in the command and data-out
    // phases); &FC42 strobes SEL: the drive (ID bit 0 on the bus) answers with BSY.
    void write(int r, uint8_t v) {
        if (!present()) return;
        switch (r & 3) {
        case 0: latch = v; writeData(v); break;
        case 1: break;
        case 2: if (phase == BUSFREE && ((latch & 1) || (lv && latch))) { phase = COMMAND; cmdPos = 0; cmdLen = 6; } break;
        case 3: irqEnable = v & 1; break;
        }
    }

    uint8_t readData() {
        switch (phase) {
        case DATAIN: {
            uint8_t v = buf[bufPos++];
            if (bufPos >= bufLen) {
                if (blocks > 1) { blocks--; block++; loadBlock(); }
                else { blocks = 0; phase = STATUS; }
            }
            return v;
        }
        case STATUS: phase = MESSAGE; return status;
        case MESSAGE: phase = BUSFREE; return 0;
        default: return latch;
        }
    }

    void writeData(uint8_t v) {
        switch (phase) {
        case BUSFREE: case SELECTION: return;
        case COMMAND:
            if (cmdPos == 0) cmdLen = (v >= 0x20 && v < 0x40) ? 10 : 6;
            cmd[cmdPos++] = v;
            if (cmdPos >= cmdLen) execute();
            return;
        case DATAOUT:
            buf[bufPos++] = v;
            if (bufPos >= bufLen) dataOutDone();
            return;
        default: return;              // the target isn't taking data: just the latch
        }
    }

    void finish(bool ok, uint8_t senseCode = 0) {
        status = ok ? 0 : uint8_t(((cmd[1] >> 5) << 5) | 0x02);
        if (!ok) { sense = senseCode; senseBlock = block; }
        phase = STATUS;
    }

    void loadBlock() {
        if (block >= sectors()) { finish(false, 0x21); return; }
        memcpy(buf, (lv ? lv->disc.data : disc->data) + uint64_t(block) * 256, 256);
        bufPos = 0; bufLen = 256;
        phase = DATAIN;
    }

    void execute() {
#ifdef SCSI_TRACE
        fprintf(stderr, "scsi cmd"); for (int i = 0; i < cmdLen; i++) fprintf(stderr, " %02X", cmd[i]); fprintf(stderr, "\n");
#endif
        if (lv) { executeLv(); return; }
        uint32_t lba = (uint32_t(cmd[1] & 0x1F) << 16) | (uint32_t(cmd[2]) << 8) | cmd[3];
        int lun = cmd[1] >> 5;
        if (lun != 0 && cmd[0] != 0x03) { finish(false, 0x25); return; }
        switch (cmd[0]) {
        case 0x00: finish(true); return;                              // TEST UNIT READY
        case 0x01: finish(true); return;                              // REZERO
        case 0x03: {                                                  // REQUEST SENSE
            int n = cmd[4] ? cmd[4] : 4;
            memset(buf, 0, sizeof buf);
            buf[0] = sense; buf[1] = uint8_t(senseBlock >> 16); buf[2] = uint8_t(senseBlock >> 8); buf[3] = uint8_t(senseBlock);
            sense = 0;
            bufPos = 0; bufLen = n > 4 ? 4 : n; blocks = 1;
            phase = DATAIN;
            status = 0;
            return;
        }
        case 0x04:                                                    // FORMAT UNIT: clear the disc
            if (disc->writable) { memset(disc->data, 0, size_t(disc->size)); disc->dirty = dirty = true; }
            finish(true); return;
        case 0x08:                                                    // READ (6)
            block = lba; blocks = cmd[4] ? cmd[4] : 256;
            status = 0;
            loadBlock();
            return;
        case 0x0A:                                                    // WRITE (6)
            block = lba; blocks = cmd[4] ? cmd[4] : 256;
            if (block + blocks > sectors()) { finish(false, 0x21); return; }
            status = 0;
            bufPos = 0; bufLen = 256; phase = DATAOUT;
            return;
        case 0x0B: finish(lba < sectors(), 0x21); return;             // SEEK
        case 0x0F: {                                                  // TRANSLATE: logical to physical
            uint32_t heads = geometryHeads(), spt = 33;
            uint32_t cyl = lba / (heads * spt), rest = lba % (heads * spt);
            memset(buf, 0, 8);
            buf[0] = uint8_t(cyl >> 16); buf[1] = uint8_t(cyl >> 8); buf[2] = uint8_t(cyl); buf[3] = uint8_t(rest / spt); buf[4] = uint8_t(rest % spt);
            bufPos = 0; bufLen = 8; blocks = 1; status = 0; phase = DATAIN;
            return;
        }
        case 0x15:                                                    // MODE SELECT: take and ignore
            bufPos = 0; bufLen = cmd[4] ? cmd[4] : 22; blocks = 1; status = 0;
            phase = DATAOUT;
            return;
        case 0x1A: {                                                  // MODE SENSE: the drive's geometry
            memset(buf, 0, 22);
            buf[3] = 8;
            buf[9] = 0; buf[10] = 1; buf[11] = 0;                     // 256-byte blocks
            uint32_t heads = geometryHeads();
            uint32_t cyls = sectors() / (heads * 33);
            buf[12] = 1; buf[13] = uint8_t(cyls >> 8); buf[14] = uint8_t(cyls); buf[15] = uint8_t(heads);
            buf[16] = buf[13]; buf[17] = buf[14]; buf[18] = buf[13]; buf[19] = buf[14];
            buf[20] = 0; buf[21] = 1;
            int n = cmd[4] ? cmd[4] : 22;
            bufPos = 0; bufLen = n > 22 ? 22 : n; blocks = 1; status = 0;
            phase = DATAIN;
            return;
        }
        case 0x1B: finish(true); return;                              // START/STOP
        case 0x25: {                                                  // READ CAPACITY
            uint32_t last = sectors() - 1;
            memset(buf, 0, 8);
            buf[0] = uint8_t(last >> 24); buf[1] = uint8_t(last >> 16); buf[2] = uint8_t(last >> 8); buf[3] = uint8_t(last);
            buf[6] = 1;                                               // 256-byte blocks
            bufPos = 0; bufLen = 8; blocks = 1; status = 0; phase = DATAIN;
            return;
        }
        case 0x28: case 0x2A: {                                       // READ (10), WRITE (10)
            block = (uint32_t(cmd[2]) << 24) | (uint32_t(cmd[3]) << 16) | (uint32_t(cmd[4]) << 8) | cmd[5];
            blocks = (uint32_t(cmd[7]) << 8) | cmd[8];
            status = 0;
            if (!blocks) { finish(true); return; }
            if (cmd[0] == 0x28) { loadBlock(); return; }
            if (block + blocks > sectors()) { finish(false, 0x21); return; }
            bufPos = 0; bufLen = 256; phase = DATAOUT;
            return;
        }
        case 0x2F: finish(true); return;                              // VERIFY (10)
        default: finish(false, 0x20); return;
        }
    }

    // The VP415 (LV-DOS): its disc is a read-only unit; group 6 &CA and &C8
    // carry F-codes to it and its replies back, a 256-byte block each way.
    void executeLv() {
        uint32_t lba = (uint32_t(cmd[1] & 0x1F) << 16) | (uint32_t(cmd[2]) << 8) | cmd[3];
        bool ready = lv->loaded();
        switch (cmd[0]) {
        case 0x00: finish(ready, 0x04); return;                       // TEST UNIT READY
        case 0x01: finish(ready, 0x04); return;
        case 0x03: {                                                  // REQUEST SENSE
            int n = cmd[4] ? cmd[4] : 4;
            memset(buf, 0, sizeof buf);
            buf[0] = sense; buf[1] = uint8_t(senseBlock >> 16); buf[2] = uint8_t(senseBlock >> 8); buf[3] = uint8_t(senseBlock);
            sense = 0;
            bufPos = 0; bufLen = n > 4 ? 4 : n; blocks = 1; phase = DATAIN; status = 0;
            return;
        }
        case 0x08:                                                    // READ (6)
            if (!ready) { finish(false, 0x04); return; }
            block = lba; blocks = cmd[4] ? cmd[4] : 256; status = 0;
            loadBlock();
            return;
        case 0x0B: finish(ready && lba < sectors(), 0x21); return;    // SEEK
        case 0x1A: {                                                  // MODE SENSE: the disc's descriptor
            if (!ready) { finish(false, 0x04); return; }
            memcpy(buf, lv->dsc, 22);
            int n = cmd[4] ? cmd[4] : 22;
            bufPos = 0; bufLen = n > 22 ? 22 : n; blocks = 1; status = 0; phase = DATAIN;
            return;
        }
        case 0x15:                                                    // MODE SELECT: take and ignore
            bufPos = 0; bufLen = cmd[4] ? cmd[4] : 22; blocks = 1; status = 0; phase = DATAOUT;
            return;
        case 0x1B: finish(true); return;                              // START/STOP
        case 0x2F: finish(ready); return;                             // VERIFY
        case 0xCA:                                                    // WRITE F-CODE: a block out
            bufPos = 0; bufLen = 256; blocks = 1; status = 0; phase = DATAOUT;
            return;
        case 0xC8:                                                    // READ F-CODE: the reply, a block in
            lv->readReply(buf, 256);
            bufPos = 0; bufLen = 256; blocks = 1; status = 0; phase = DATAIN;
            return;
        default: finish(false, 0x20); return;                         // writing, formatting...: it's read-only
        }
    }

    uint32_t geometryHeads() const { return sectors() > 33u * 4 * 1024 ? 8 : 4; }

    void dataOutDone() {
        if (lv) {
            if (cmd[0] == 0xCA) lv->fcode(buf, 256);
            finish(true);
            return;
        }
        if (cmd[0] == 0x0A || cmd[0] == 0x2A) {
            if (disc->writable) {
                memcpy(disc->data + uint64_t(block) * 256, buf, 256);
                disc->dirty = dirty = true;
            }
            if (blocks > 1) { blocks--; block++; bufPos = 0; bufLen = 256; return; }
            blocks = 0;
            finish(true);
            return;
        }
        finish(true);
    }

    void serialize(StateIO& s) {
        uint8_t p = phase;
        s.v(p); phase = Phase(p);
        s.v(sel); s.v(irqEnable); s.v(latch); s.arr(cmd); s.v(cmdLen); s.v(cmdPos); s.arr(buf); s.v(bufPos); s.v(bufLen);
        s.v(block); s.v(blocks); s.v(status); s.v(sense); s.v(senseBlock);
        if (bufLen < 0 || bufLen > int(sizeof buf) || bufPos < 0 || bufPos > bufLen) { reset(); }
    }
};
