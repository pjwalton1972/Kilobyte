// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A SCSI hard disk (target) and the image file behind it, shared by the
// machines with SCSI or SCSI-like (ACSI) disks. The bus side is up to the
// host adapter: it hands the target a command block, then moves the data
// phase bytes, then takes the status byte.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>

struct ScsiDisk {
    std::vector<uint8_t> data;              // the whole image, 512-byte blocks
    std::vector<uint8_t> chunkDirty;        // one flag per 64K
    bool dirty = false;
    std::string vendor = "SEAGATE ", product = "ST225N          ", rev = "1.0 ";

    bool present() const { return !data.empty(); }
    uint32_t blocks() const { return uint32_t(data.size() / 512); }

    // ---- the command in progress
    uint8_t cdb[16] = {};
    int cdbLen = 0, cdbWant = 6;
    std::vector<uint8_t> buf;                 // data phase bytes
    size_t pos = 0;
    bool dataOut = false;                     // host -> disk
    uint32_t outLba = 0;                      // where data-out bytes go (WRITE)
    int outKind = 0;                          // 1 = WRITE, 2 = MODE SELECT (discarded)
    uint8_t status = 0;
    uint8_t senseKey = 0, asc = 0;
    uint32_t senseInfo = 0;

    void clear() { data.clear(); chunkDirty.clear(); dirty = false; }

    bool load(const uint8_t* d, size_t n) {
        if (n < 512 * 16) return false;
        data.assign(d, d + (n & ~size_t(511)));
        chunkDirty.assign((data.size() + 0xFFFF) >> 16, 0);
        dirty = false;
        return true;
    }

    int attachFile(const std::string& path) {
        FILE* f = fopen(path.c_str(), "rb");
        if (!f) return 1;
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        std::vector<uint8_t> d;
        if (n > 0) { d.resize(size_t(n)); if (fread(d.data(), 1, d.size(), f) != d.size()) d.clear(); }
        fclose(f);
        return load(d.data(), d.size()) ? 0 : 1;
    }

    int flushFile(const std::string& path) {
        if (!dirty || data.empty()) return 0;
        FILE* f = fopen(path.c_str(), "r+b");
        bool whole = false;
        if (f) { fseek(f, 0, SEEK_END); whole = size_t(ftell(f)) != data.size(); }
        else { f = fopen(path.c_str(), "wb"); whole = true; if (!f) return 1; }
        bool ok = true;
        for (size_t c = 0; c < chunkDirty.size(); c++) {
            if (!whole && !chunkDirty[c]) continue;
            size_t at = c << 16, n = std::min<size_t>(0x10000, data.size() - at);
            if (fseek(f, long(at), SEEK_SET) != 0 || fwrite(data.data() + at, 1, n, f) != n) { ok = false; break; }
            chunkDirty[c] = 0;
        }
        if (fclose(f) != 0) ok = false;
        if (ok) dirty = false;
        return ok ? 0 : 1;
    }

    std::vector<uint8_t> take() {
        dirty = false;
        std::fill(chunkDirty.begin(), chunkDirty.end(), 0);
        return data;
    }

    // ---- command phase
    void startCommand() { cdbLen = 0; cdbWant = 6; buf.clear(); pos = 0; dataOut = false; outKind = 0; status = 0; }

    // Feed one command byte; true when the command block is complete (and executed).
    bool commandByte(uint8_t b) {
        if (cdbLen == 0) {
            int group = b >> 5;
            cdbWant = group == 0 ? 6 : (group == 1 || group == 2) ? 10 : group == 5 ? 12 : 6;
        }
        if (cdbLen < 16) cdb[cdbLen] = b;
        if (++cdbLen < cdbWant) return false;
        execute();
        return true;
    }

    // Data phase: what's left to move, and the bytes themselves.
    size_t dataLeft() const { return buf.size() - pos; }
    uint8_t dataIn() { return pos < buf.size() ? buf[pos++] : 0; }
    void dataOutByte(uint8_t b) {
        if (pos < buf.size()) buf[pos++] = b;
        if (pos == buf.size()) finishOut();
    }

    void sense(uint8_t key, uint8_t code, uint32_t info = 0) { status = key ? 0x02 : 0; senseKey = key; asc = code; senseInfo = info; }

    void execute() {
        buf.clear(); pos = 0; dataOut = false; outKind = 0;
        uint8_t op = cdb[0];
        if (!present()) { sense(0x02, 0x3A); return; }   // not ready: no medium
        if ((cdb[1] >> 5) != 0 && op != 0x03 && op != 0x12) { sense(0x05, 0x25); return; }  // LUN not supported
        auto rangeOk = [&](uint32_t lba, uint32_t n) { return uint64_t(lba) + n <= blocks(); };
        switch (op) {
            case 0x00: case 0x01: case 0x0B: case 0x1B: case 0x1E: case 0x2B: case 0x16: case 0x17: case 0x2F: case 0x35:
                sense(0, 0); break;                          // ready / rezero / seek / start-stop / prevent / reserve / verify / sync
            case 0x03: {                                     // REQUEST SENSE
                int n = cdb[4] ? cdb[4] : 4;
                buf.assign(18, 0);
                buf[0] = 0x70 | (senseInfo ? 0x80 : 0); buf[2] = senseKey;
                buf[3] = uint8_t(senseInfo >> 24); buf[4] = uint8_t(senseInfo >> 16); buf[5] = uint8_t(senseInfo >> 8); buf[6] = uint8_t(senseInfo);
                buf[7] = 10; buf[12] = asc;
                buf.resize(std::min<size_t>(size_t(n), buf.size()));
                senseKey = 0; asc = 0; senseInfo = 0; status = 0;
                break;
            }
            case 0x04:                                       // FORMAT UNIT: the image is already "formatted"
                std::fill(data.begin(), data.end(), 0);
                markAll(); sense(0, 0); break;
            case 0x08: case 0x28: {                          // READ(6) / READ(10)
                uint32_t lba, n;
                if (op == 0x08) { lba = uint32_t(cdb[1] & 0x1F) << 16 | cdb[2] << 8 | cdb[3]; n = cdb[4] ? cdb[4] : 256; }
                else { lba = uint32_t(cdb[2]) << 24 | cdb[3] << 16 | cdb[4] << 8 | cdb[5]; n = uint32_t(cdb[7]) << 8 | cdb[8]; }
                if (!rangeOk(lba, n)) { sense(0x05, 0x21, lba); break; }
                buf.assign(data.begin() + size_t(lba) * 512, data.begin() + size_t(lba + n) * 512);
                sense(0, 0);
                break;
            }
            case 0x0A: case 0x2A: case 0x2E: {               // WRITE(6) / WRITE(10) / WRITE AND VERIFY
                uint32_t lba, n;
                if (op == 0x0A) { lba = uint32_t(cdb[1] & 0x1F) << 16 | cdb[2] << 8 | cdb[3]; n = cdb[4] ? cdb[4] : 256; }
                else { lba = uint32_t(cdb[2]) << 24 | cdb[3] << 16 | cdb[4] << 8 | cdb[5]; n = uint32_t(cdb[7]) << 8 | cdb[8]; }
                if (!rangeOk(lba, n)) { sense(0x05, 0x21, lba); break; }
                buf.assign(size_t(n) * 512, 0); dataOut = n > 0; outLba = lba; outKind = 1;
                sense(0, 0);
                break;
            }
            case 0x12: {                                     // INQUIRY
                int n = cdb[4];
                buf.assign(36, 0);
                if ((cdb[1] >> 5) != 0) buf[0] = 0x7F;       // no such LUN
                buf[2] = 1; buf[3] = 1; buf[4] = 31;
                memcpy(&buf[8], vendor.c_str(), std::min<size_t>(8, vendor.size()));
                memcpy(&buf[16], product.c_str(), std::min<size_t>(16, product.size()));
                memcpy(&buf[32], rev.c_str(), std::min<size_t>(4, rev.size()));
                buf.resize(std::min<size_t>(size_t(n), buf.size()));
                sense(0, 0);
                break;
            }
            case 0x15: case 0x55: {                          // MODE SELECT: accept and ignore
                size_t n = op == 0x15 ? cdb[4] : (size_t(cdb[7]) << 8 | cdb[8]);
                buf.assign(n, 0); dataOut = n > 0; outKind = 2; sense(0, 0);
                break;
            }
            case 0x1A: case 0x5A: modeSense(op == 0x5A); break;
            case 0x25: {                                     // READ CAPACITY
                uint32_t last = blocks() - 1;
                buf = { uint8_t(last >> 24), uint8_t(last >> 16), uint8_t(last >> 8), uint8_t(last), 0, 0, 2, 0 };
                sense(0, 0);
                break;
            }
            case 0x3C: buf.assign(4, 0); sense(0, 0); break;  // READ BUFFER (descriptor)
            default: sense(0x05, 0x20); break;               // illegal request: invalid opcode
        }
    }

    void modeSense(bool ten) {
        int page = cdb[2] & 0x3F;
        size_t alloc = ten ? (size_t(cdb[7]) << 8 | cdb[8]) : cdb[4];
        uint32_t nb = blocks();
        std::vector<uint8_t> pages;
        auto add = [&](std::initializer_list<uint8_t> p) { pages.insert(pages.end(), p); };
        uint32_t cyl = (nb + 64 * 4 - 1) / (64 * 4);
        if (page == 0x01 || page == 0x3F) add({ 0x01, 0x0A, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 });
        if (page == 0x03 || page == 0x3F) add({ 0x03, 0x16, 0, 1, 0, 0, 0, 0, 0, 0, 0, 64, 2, 0, 0, 1, 0, 0, 0, 0, 0x40, 0, 0, 0 });
        if (page == 0x04 || page == 0x3F) add({ 0x04, 0x16, uint8_t(cyl >> 16), uint8_t(cyl >> 8), uint8_t(cyl), 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x0E, 0x10, 0, 0, 0, 0 });
        if (page == 0x30 || page == 0x3F) {                  // Apple's vendor page: HD SC Setup looks for it
            const char* s = "APPLE COMPUTER, INC   ";
            pages.push_back(0x30); pages.push_back(0x16);
            for (int i = 0; i < 22; i++) pages.push_back(uint8_t(s[i]));
        }
        std::vector<uint8_t> hdr;
        uint8_t bd[8] = { 0, uint8_t(nb >> 16), uint8_t(nb >> 8), uint8_t(nb), 0, 0, 2, 0 };
        if (ten) { size_t len = 6 + 8 + pages.size(); hdr = { uint8_t(len >> 8), uint8_t(len), 0, 0, 0, 0, 0, 8 }; }
        else hdr = { uint8_t(3 + 8 + pages.size()), 0, 0, 8 };
        buf = hdr;
        buf.insert(buf.end(), bd, bd + 8);
        buf.insert(buf.end(), pages.begin(), pages.end());
        if (buf.size() > alloc) buf.resize(alloc);
        sense(0, 0);
    }

    void finishOut() {
        if (outKind == 1) {
            size_t at = size_t(outLba) * 512;
            memcpy(data.data() + at, buf.data(), buf.size());
            for (size_t c = at >> 16; c <= (at + buf.size() - 1) >> 16 && c < chunkDirty.size(); c++) chunkDirty[c] = 1;
            dirty = true;
        }
        outKind = 0;
    }

    // Block access for hosts that aren't SCSI (the Apple II's ProDOS card).
    bool readBlock(uint32_t lba, uint8_t* dst) const {
        if (uint64_t(lba) * 512 + 512 > data.size()) return false;
        memcpy(dst, data.data() + size_t(lba) * 512, 512);
        return true;
    }
    bool writeBlock(uint32_t lba, const uint8_t* src) {
        if (uint64_t(lba) * 512 + 512 > data.size()) return false;
        memcpy(data.data() + size_t(lba) * 512, src, 512);
        chunkDirty[(size_t(lba) * 512) >> 16] = 1;
        dirty = true;
        return true;
    }

    void markAll() { std::fill(chunkDirty.begin(), chunkDirty.end(), 1); dirty = true; }
};
