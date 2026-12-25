// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// IDE (ATA) controller channels with hard disks and ATAPI CD-ROM drives.
// Disk and CD images are memory-mapped files (or blocks of memory), so big
// images cost nothing until they're read and writes go straight to the file.
#pragma once
#include "../../core/stateio.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

// ---------------------------------------------------------------- images

// A mapped file where the system can (and the address space allows), otherwise
// the file read and written as needed; never the whole of it in memory.
struct DiskImage {
    uint64_t size = 0;
    bool writable = false;
    bool dirty = false;
    std::string path;

    DiskImage() = default;
    DiskImage(const DiskImage&) = delete;
    DiskImage& operator=(const DiskImage&) = delete;
    ~DiskImage() { close(); }
    bool open(const std::string& p, bool rw);
    void fromMemory(std::vector<uint8_t>&& v) { close(); mem = std::move(v); data = mem.data(); size = mem.size(); writable = true; }
    void close();
    bool flush();
    bool present() const { return size > 0; }
    bool read(uint64_t at, void* to, size_t n) const;
    bool write(uint64_t at, const void* from, size_t n);
    bool clear();                    // all zeros
    // n bytes of the image: straight from the mapping, or read into tmp. Null past the end.
    const uint8_t* view(uint64_t at, size_t n, uint8_t* tmp) const {
        if (at > size || n > size - at) return nullptr;
        if (data) return data + at;
        return read(at, tmp, n) ? tmp : nullptr;
    }

private:
    uint8_t* data = nullptr;         // the mapping, or mem
    FILE* file = nullptr;            // no mapping
    int fd = -1;
    bool mapped = false;
    std::vector<uint8_t> mem;
};

// A CD: tracks in one or more image files (ISO, or BIN/CUE with audio tracks).
struct CdImage {
    struct Track {
        int number = 1;
        bool audio = false;
        int sectorSize = 2048;       // bytes per sector in the file
        int dataOffset = 0;          // user data within a raw sector (16 for MODE1/2352, 24 for MODE2)
        uint32_t start = 0;          // first LBA on the disc
        uint32_t length = 0;         // sectors
        int file = 0;                // index into files
        uint64_t fileOffset = 0;     // byte offset of the track's first sector
    };
    std::vector<DiskImage*> files;
    std::vector<Track> tracks;
    uint32_t totalSectors = 0;
    std::string name;

    ~CdImage() { clear(); }
    void clear() { for (auto* f : files) delete f; files.clear(); tracks.clear(); totalSectors = 0; }
    bool present() const { return !tracks.empty(); }
    bool openIso(const std::string& path);
    bool openCue(const std::string& path, std::string& err);
    const Track* trackFor(uint32_t lba) const;
    // 2048 bytes of user data; false if out of range or an audio sector.
    bool readData(uint32_t lba, uint8_t* out) const;
    // A raw 2352-byte sector (synthesised for ISO tracks).
    bool readRaw(uint32_t lba, uint8_t* out) const;
};

// ---------------------------------------------------------------- IDE

struct IdeDevice {
    enum Kind { NONE, DISK, CDROM } kind = NONE;
    DiskImage* disk = nullptr;       // DISK
    CdImage* cd = nullptr;           // CDROM
    // Geometry (DISK)
    uint32_t cyls = 0, heads = 16, spt = 63;
    uint32_t curHeads = 16, curSpt = 63;
    uint64_t sectors = 0;
    int multiple = 16;
    std::string model = "KILOBYTE HARDDISK";
    // Registers
    uint8_t error = 0, feature = 0, nsect = 0, sector = 0, lcyl = 0, hcyl = 0, select = 0xA0, status = 0x50;
    uint8_t hobNsect = 0, hobSector = 0, hobLcyl = 0, hobHcyl = 0;
    // Transfer
    uint8_t buf[0x10000 + 4096];
    int bufPos = 0, bufLen = 0;
    int cmd = 0;
    uint32_t remainingSectors = 0;   // for multi-sector reads/writes
    uint64_t lba = 0;
    bool irqPending = false;
    // DMA: a command waiting for the bus master to move its data
    enum Dma : uint8_t { DMA_NONE, DMA_IN, DMA_OUT } dma = DMA_NONE;    // from / to the device
    uint8_t mwdma = 2;               // multiword DMA mode that's set
    bool atapiDma = false;           // PACKET asked for DMA
    // ATAPI
    uint8_t packet[12] = {};
    uint8_t senseKey = 0, asc = 0, ascq = 0;
    bool mediaChanged = false;
    bool trayOpen = false;
    uint32_t atapiLba = 0, atapiSectors = 0;   // reads still to come
    int atapiChunk = 0;
    int byteLimit = 0;
    // CD audio
    bool playing = false, paused = false;
    uint32_t playLba = 0, playEnd = 0;
    int audioPos = 2352;             // bytes used of audioBuf
    uint8_t audioBuf[2352];

    void identify(bool canDma);
    void identifyPacket(bool canDma);
    void reset();
    void setSignature();
};

// One channel's half of the PIIX3's bus master (BAR4 + 0 and + 8): the driver
// gives it a table of memory pieces (PRDs) and starts it, and the drive's data
// moves without the processor.
struct IdeChannel {
    IdeDevice dev[2];
    uint8_t control = 0;
    bool irqLine = false;
    int bmCmd = 0, bmStatus = 0;  uint32_t bmPrd = 0;   // bus-master registers
    bool anyByte = false;                // DMA to odd addresses and of odd lengths, as a Mac's controller can; a PC's drops the lowest bit
    enum { BM_START = 1, BM_TO_MEMORY = 8 };                     // command
    enum { BM_ACTIVE = 1, BM_ERROR = 2, BM_IRQ = 4 };            // status
    bool canDma = false;             // the board has a bus master (the drives say so too)
    // Memory for the bus master.
    std::function<void(uint32_t, uint8_t*, uint32_t)> memRead;
    std::function<void(uint32_t, const uint8_t*, uint32_t)> memWrite;
    // A transfer has everything it needs: call runDma() after about this many microseconds.
    std::function<void(int us)> dmaReady;

    uint32_t bmRead(int reg, int size);
    void bmWrite(int reg, uint32_t v, int size);
    bool dmaWaiting() { return canDma && (bmStatus & BM_ACTIVE) && cur().dma != IdeDevice::DMA_NONE; }
    void runDma();
    void resetBus();                 // power-on for the registers here

    IdeDevice& cur() { return dev[(dev[0].select >> 4) & 1]; }
    void updateIrq() {
        bool on = cur().irqPending && !(control & 2);
        if (on && !irqLine) bmStatus |= BM_IRQ;
        irqLine = on;
    }

    void serialize(StateIO& s);
    uint8_t read(int reg);
    void write(int reg, uint8_t v);
    uint16_t readData16();
    void writeData16(uint16_t v);
    uint8_t readAlt() { return cur().kind == IdeDevice::NONE ? 0 : cur().status; }
    void writeControl(uint8_t v);

    // Mix CD audio (44.1 kHz stereo) into out (interleaved L/R) for n frames.
    void cdAudio(int32_t* out, int n);

private:
    void command(IdeDevice& d, uint8_t c);
    void diskRead(IdeDevice& d);
    void diskNextRead(IdeDevice& d);
    void diskWriteSector(IdeDevice& d);
    uint64_t curLba(IdeDevice& d) const;
    void setLba(IdeDevice& d, uint64_t l);
    void abort(IdeDevice& d);
    void setFeatures(IdeDevice& d);
    void raise(IdeDevice& d) { d.irqPending = true; updateIrq(); }
    // DMA
    struct PrdWalk { uint32_t at = 0, addr = 0, left = 0; bool last = false, end = false; };
    bool prdNext(PrdWalk& w);
    uint32_t prdPut(PrdWalk& w, const uint8_t* p, uint32_t n);     // to memory: bytes that fitted
    uint32_t prdGet(PrdWalk& w, uint8_t* p, uint32_t n);
    void startDma(IdeDevice& d, IdeDevice::Dma way);
    void askDma();
    // ATAPI
    void atapiPacket(IdeDevice& d);
    void atapiReply(IdeDevice& d, const uint8_t* data, int len, int allocLen);
    void atapiDone(IdeDevice& d);
    void atapiError(IdeDevice& d, uint8_t key, uint8_t asc, uint8_t ascq = 0);
    void atapiNextRead(IdeDevice& d);
};
