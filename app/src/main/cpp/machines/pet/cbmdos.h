// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Commodore DOS on disk images, for the PET's IEEE-488 disk drives at the
// level of the drive's own commands: .D64 (2040/4040, 1541 format), .D80
// (8050) and .D82 (8250). Files are read and written in the image itself
// (BAM, directory, sector chains), so the image can be saved back.
#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

class CbmImage {
public:
    enum Kind { NONE, D64, D80, D82 };
    Kind kind = NONE;
    std::vector<uint8_t> img;
    bool dirty = false;

    bool open(const uint8_t* data, size_t len);
    void close() { kind = NONE; img.clear(); dirty = false; }
    bool loaded() const { return kind != NONE; }

    struct Entry {
        int sector = -1, index = 0;       // where the entry is (image offset of its sector, 0-7)
        std::string name;                 // PETSCII, without padding
        uint8_t type = 0;                 // directory type byte
        int track = 0, sec = 0, blocks = 0;
    };
    std::vector<Entry> directory() const;
    bool readFile(const Entry& e, std::vector<uint8_t>& out) const;
    // Writes a new file (type 1 SEQ, 2 PRG, 3 USR); false if the disk or directory is full.
    bool writeFile(const std::string& name, uint8_t type, const std::vector<uint8_t>& data);
    void scratch(const Entry& e);
    bool rename(const Entry& e, const std::string& name);
    int blocksFree() const;
    std::string diskName() const;
    std::string diskId() const;
    std::string dosType() const;      // "2A" or "2C"
    // A blank formatted image of this kind.
    void format(const std::string& name, const std::string& id);
    static std::vector<uint8_t> blank(Kind k, const std::string& name, const std::string& id);

    int tracks() const { return kind == D64 ? (img.size() >= 196608 ? 40 : 35) : kind == D80 ? 77 : 154; }
    int sectors(int t) const;
    int offset(int t, int s) const;   // -1 if outside the image
    int dirTrack() const { return kind == D64 ? 18 : 39; }

private:
    uint8_t* bam(int t);              // the track's BAM entry: free count then the bitmap
    const uint8_t* bam(int t) const { return const_cast<CbmImage*>(this)->bam(t); }
    bool isFree(int t, int s) const;
    void setUsed(int t, int s, bool used);
    bool allocate(int& t, int& s, int nearT, int nearS, int interleave);
};

// The drive's command interpreter and channels, as seen over IEEE-488.
class CbmDrive {
public:
    CbmImage disk;
    int device = 8;
    std::string status = "73,CBM DOS V2.7,00,00";   // read from channel 15
    bool busy = false;                               // a file transfer is in progress (for the light)
    int filesClosed = 0;                             // counts LOAD-style reads finished

    void reset();
    void open(int sa, const std::vector<uint8_t>& name);
    void close(int sa);
    void write(int sa, uint8_t b);                   // a data byte for an open channel
    void command(const std::vector<uint8_t>& cmd);   // channel 15
    // The next byte to send on a channel; false when there is nothing (the computer times out).
    bool peek(int sa, uint8_t& b, bool& last);
    void advance(int sa);

private:
    const char* kindName() const;
    struct Channel {
        bool open = false, writing = false;
        std::vector<uint8_t> data;
        size_t pos = 0;
        std::string name;
        uint8_t type = 2;
        bool replace = false;
    };
    Channel ch[16];
public:
    std::vector<uint8_t> statusBuf;
    size_t statusPos = 0;
    void setStatus(int code, const char* text, int a = 0, int b = 0);
    static bool match(const std::string& pattern, const std::string& name);
    std::vector<uint8_t> listing(const std::string& pattern);
};
