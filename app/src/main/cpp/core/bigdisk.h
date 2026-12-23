// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A hard disc image too big to hold in memory: it's read from its file as it's
// needed, and what's written is kept (in 64K pieces) until it's flushed.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>
#ifndef _WIN32
#include <sys/types.h>
#endif

class BigDisk {
public:
    BigDisk() = default;
    BigDisk(const BigDisk&) = delete;
    BigDisk& operator=(const BigDisk&) = delete;
    ~BigDisk() { close(); }

    bool open(const std::string& path) {
        close();
        f = fopen(path.c_str(), "rb");
        if (!f) return false;
        if (!seek(f, 0, SEEK_END)) { close(); return false; }
#ifdef _WIN32
        bytes = uint64_t(_ftelli64(f));
#else
        bytes = uint64_t(ftello(f));
#endif
        bytes &= ~uint64_t(511);
        if (!bytes) { close(); return false; }
        name = path;
        return true;
    }
    // An image given as bytes (no file until it's flushed).
    void set(const uint8_t* d, size_t n) {
        close();
        bytes = n & ~size_t(511);
        for (uint64_t at = 0; at < bytes; at += PIECE)
            changed[uint32_t(at / PIECE)].assign(d + at, d + std::min<uint64_t>(at + PIECE, bytes));
    }
    void close() { if (f) fclose(f); f = nullptr; bytes = 0; name.clear(); changed.clear(); lastPiece = -1; }
    bool present() const { return bytes != 0; }
    bool dirty() const { return !changed.empty(); }
    uint32_t blocks() const { return uint32_t(bytes / 512); }

    bool read(uint32_t lba, uint8_t* to, size_t count) {
        for (size_t i = 0; i < count; i++, to += 512) {
            uint64_t at = (uint64_t(lba) + i) * 512;
            const std::vector<uint8_t>* p = piece(uint32_t(at / PIECE));
            if (!p || at % PIECE + 512 > p->size()) return false;
            memcpy(to, p->data() + at % PIECE, 512);
        }
        return true;
    }
    bool write(uint32_t lba, const uint8_t* from, size_t count) {
        for (size_t i = 0; i < count; i++, from += 512) {
            uint64_t at = (uint64_t(lba) + i) * 512;
            uint32_t n = uint32_t(at / PIECE);
            const std::vector<uint8_t>* p = piece(n);
            if (!p || at % PIECE + 512 > p->size()) return false;
            auto c = changed.find(n);
            if (c == changed.end()) c = changed.emplace(n, *p).first;
            memcpy(c->second.data() + at % PIECE, from, 512);
        }
        return true;
    }
    // Write what's changed into the file (a new one is written whole). 0 = done.
    int flush(const std::string& path) {
        if (!present() || changed.empty()) return 0;
        const bool same = f && path == name;
        FILE* o = fopen(path.c_str(), same ? "r+b" : "wb");
        if (!o) return 1;
        bool good = true;
        if (same) for (auto& c : changed) good = good && put(o, c.first, c.second);
        else for (uint32_t n = 0; good && uint64_t(n) * PIECE < bytes; n++) { auto* p = piece(n); good = p && put(o, n, *p); }
        if (fclose(o) != 0) good = false;
        if (!good) return 1;
        return open(std::string(path)) ? 0 : 1;
    }

private:
    static constexpr uint32_t PIECE = 0x10000;
    FILE* f = nullptr;
    std::string name;
    uint64_t bytes = 0;
    std::unordered_map<uint32_t, std::vector<uint8_t>> changed;
    std::vector<uint8_t> last;
    int64_t lastPiece = -1;

    static bool seek(FILE* h, uint64_t at, int from) {
#ifdef _WIN32
        return _fseeki64(h, int64_t(at), from) == 0;
#else
        return fseeko(h, off_t(at), from) == 0;
#endif
    }
    static bool put(FILE* o, uint32_t n, const std::vector<uint8_t>& d) {
        return seek(o, uint64_t(n) * PIECE, SEEK_SET) && fwrite(d.data(), 1, d.size(), o) == d.size();
    }
    const std::vector<uint8_t>* piece(uint32_t n) {
        auto c = changed.find(n);
        if (c != changed.end()) return &c->second;
        if (int64_t(n) == lastPiece) return &last;
        uint64_t at = uint64_t(n) * PIECE;
        if (!f || at >= bytes) return nullptr;
        last.resize(size_t(std::min<uint64_t>(PIECE, bytes - at)));
        lastPiece = -1;
        if (!seek(f, at, SEEK_SET) || fread(last.data(), 1, last.size(), f) != last.size()) return nullptr;
        lastPiece = n;
        return &last;
    }
};
