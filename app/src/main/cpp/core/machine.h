// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Common interface every emulated computer implements. The Android layer only
// talks to this, so adding a machine (C64, CPC, BBC...) means writing one
// subclass plus a keyboard layout on the Kotlin side.
#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
#include <deque>
#include "printer.h"

enum MachineId { MACHINE_SPECTRUM = 0, MACHINE_CPC = 1, MACHINE_C64 = 2, MACHINE_VIC20 = 3, MACHINE_BBC = 4, MACHINE_APPLE2 = 5, MACHINE_ZX81 = 6, MACHINE_ATARI = 7, MACHINE_ELECTRON = 8, MACHINE_ORIC = 9, MACHINE_DRAGON = 10, MACHINE_TRS80 = 11, MACHINE_COCO = 12, MACHINE_PC = 13, MACHINE_ATARIST = 14, MACHINE_MAC = 15, MACHINE_AMIGA = 16, MACHINE_MSX = 17, MACHINE_ATOM = 18, MACHINE_PLUS4 = 19, MACHINE_C128 = 20, MACHINE_VICTOR9K = 21, MACHINE_MAX80 = 22, MACHINE_APRICOT = 23, MACHINE_PLEXUS = 24, MACHINE_ARCHIMEDES = 25, MACHINE_APPLE2GS = 26, MACHINE_LISA = 27, MACHINE_TI99 = 28, MACHINE_PET = 29, MACHINE_RAINBOW = 30, MACHINE_QL = 31, MACHINE_PC486 = 32, MACHINE_RM380Z = 33, MACHINE_RM480Z = 34, MACHINE_NIMBUS = 35, MACHINE_OSBORNE1 = 36, MACHINE_OSBEXEC = 37, MACHINE_KAYPRO = 38, MACHINE_PC1512 = 39, MACHINE_PC1640 = 40, MACHINE_PCW = 41, MACHINE_LYNX = 42, MACHINE_NEWBRAIN = 43, MACHINE_ALTAIR = 44, MACHINE_SOL20 = 45, MACHINE_ACORNSYS = 46, MACHINE_SORCERER = 47, MACHINE_TRIPLEX = 48, MACHINE_M20 = 49, MACHINE_C900 = 50, MACHINE_PENTIUM = 51, MACHINE_IMAC = 52 };

// Joystick bits passed to setJoystick (Kempston order).
enum : uint8_t { JOY_RIGHT = 1, JOY_LEFT = 2, JOY_DOWN = 4, JOY_UP = 8, JOY_FIRE = 16 };

enum MachineOption {
    OPT_FAST_LOAD = 0,      // instant loading of standard tape blocks via ROM trap
    OPT_AUTO_TAPE = 1,      // start/stop the tape automatically when a loader runs
    OPT_MODEL = 2,          // machine variant, e.g. 48 or 128 for the Spectrum (resets)
    OPT_UI_MODE = 3,        // read-only: 1 while the machine's own menu/editor is running
    OPT_DISK_LOADED = 4,    // read-only: 1 if a disk is in drive A
    OPT_DISK_MODIFIED = 5,  // read-only: 1 if the disk has been written to
    OPT_JOY_PORT = 6,       // C64: joystick port used by the controls (1 or 2)
    OPT_TRUE_DRIVE = 7,     // C64: 1 = emulate the real 1541 (needs its ROM), 0 = fast virtual drive
    OPT_DRIVE_BUSY = 8,     // read-only: disk drive motor running
    OPT_VIDEO = 9,          // C64/VIC-20: 0 = PAL (50 Hz), 1 = NTSC (60 Hz); resets
    OPT_LEDS = 10,          // read-only, BBC: bit 0 cassette motor, 1 caps lock, 2 shift lock
    OPT_HD_UNREADABLE = 211,  // read-only, Amiga: the hard disk has a partition this Kickstart can't read
    OPT_HD_MODIFIED = 11,   // read-only, PC: the hard disk has been written to
    OPT_TAPE_MODIFIED = 12, // read-only: something has been SAVEd to tape (see tapeImage)
    OPT_CPU_KHZ = 13,       // PC, Pentium PC: the processor's clock in kHz (0 = the machine's own); the rest keeps its speed
    OPT_BOOT_CD = 14,       // 486 and Pentium PCs: start from the CD first (from the next reset)
    OPT_RAM_MB = 15,        // Pentium PC (16-256) and 486 PC: memory in MB (resets)
    OPT_ECONET = 16,        // Acorn: Econet station number (1-254), 0 = no Econet module (resets)
    OPT_ECONET_ROM = 17,    // Acorn: the network ROM, 0 = Acorn NFS/ANFS, 1 = Amcom E-Net (resets)
    OPT_SECOND_DRIVE = 18,  // Amiga: 1 = an external DF1: drive connected (seen from the next reset)
    OPT_SECOND_PROCESSOR = 19, // BBC: the second processor on the Tube, 0 none, 1 the 6502, 2 the 32016, 3 the Z80, 4 the Torch Z80, 5 the 80186, 6 the Master Turbo's 65C102, 7 the ARM (resets); -1 when it can't be chosen
    OPT_SECOND_PROCESSORS = 20, // BBC, read-only: the second processors whose ROMs are here, bit 0 the 6502, bit 1 the 32016, bit 2 the Z80, bit 3 the Torch, bit 4 the 80186, bit 5 the 65C102, bit 6 the ARM
    OPT_TELETEXT = 21,      // BBC: 1 = Acorn's Teletext Adapter fitted, with its ATS ROM if it's here (resets); -1 when it can't be
    OPT_SIDEWAYS_RAM = 22,  // BBC Model A, B and B+: 1 = 64K of sideways RAM in banks 4-7, as on Watford's and Solidisk's boards (resets); -1 on the models with their own
    OPT_FDC_8271 = 24,      // BBC Model A and B: 1 = the original Intel 8271 disc interface with Acorn's 8271 DFS (resets); -1 when it can't be
    OPT_MUSIC5000 = 25,     // BBC: 1 = Hybrid's Music 5000 synthesiser on the 1 MHz bus; -1 when it can't be (the Compact)
    OPT_VDM1 = 26,          // Altair/IMSAI: 1 = Processor Technology's VDM-1 display at CC00h, shown in place of the terminal
    OPT_ELK_ADFS = 27,      // Electron: the Plus 3's ADFS, 0 Acorn 1.00, 1 PRES 1.13, 2 PRES 1.15 (resets); -1 when only 1.00 is here
    OPT_ELK_DFS = 28,       // Electron: the Plus 3's DFS, 0 ACP 1770 DFS 2.10, 1 ACP Advanced 1770 DFS 2.00 (resets); -1 when only 2.10 is here
    OPT_VOODOO = 29,        // Pentium PC: 1 = a 3dfx Voodoo card fitted (seen from the next reset); -1 when it can't be
    OPT_ROM_SOCKET = 23,    // BBC: the socket (0-15) for the next sideways ROM loaded, -1 = the highest free one; a sideways RAM bank takes the ROM's image
};

// A serial port's connection to the app's WiFi modem. The app swaps bytes
// with it once a frame; the machine's serial chip takes the incoming bytes at
// its own baud rate.
struct SerialLink {
    bool enabled = false;               // the modem is switched on in the app
    bool carrier = false;               // DCD: the modem is connected
    std::deque<uint8_t> toHost;         // sent by the computer
    std::deque<uint8_t> toMachine;      // waiting for the computer to receive
    void send(uint8_t b) { if (enabled && toHost.size() < 65536) toHost.push_back(b); }
    bool pending() const { return enabled && !toMachine.empty(); }
    uint8_t take() { uint8_t b = toMachine.front(); toMachine.pop_front(); return b; }
};

class Machine {
public:
    // The serial port wired to the WiFi modem (machines that have one say so).
    SerialLink serial;
    virtual bool hasSerialPort() const { return false; }
    // The printer on the machine's printer port (machines that have one say so
    // and put() each byte it prints); the frontends save or print its pages.
    Printer printer;
    virtual bool hasPrinter() const { return false; }
    virtual ~Machine() = default;

    virtual int width() const = 0;
    virtual int height() const = 0;
    virtual double frameRate() const = 0;
    // Width of one framebuffer pixel relative to its height (CPC: 0.5).
    virtual double pixelAspect() const { return 1.0; }
    // The picture inside the border (x, y, width, height), for showing it without the border.
    virtual void displayArea(int* r) const { r[0] = 0; r[1] = 0; r[2] = width(); r[3] = height(); }
    static constexpr int SAMPLE_RATE = 44100;

    virtual void reset() = 0;
    // Emulate one video frame. Writes width()*height() ARGB pixels and up to
    // maxSamples mono 16-bit samples; returns the number of samples written.
    virtual int runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) = 0;

    virtual void setKey(int key, bool down) = 0;
    virtual void setJoystick(uint8_t bits) = 0;
    // Mouse movement since the last call (host pixels, already scaled) and buttons (bit 0 left, bit 1 right).
    virtual void setMouse(int dx, int dy, int buttons) { (void)dx; (void)dy; (void)buttons; }
    virtual bool hasMouse() const { return false; }

    // Load any supported file (tape, snapshot...). ext is lower-case, no dot.
    // autoStart: for tapes, reset and type the load command; otherwise just insert.
    virtual bool load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) = 0;

    virtual void tapePlay(bool play) = 0;
    virtual bool tapePlaying() const = 0;
    virtual bool tapeLoaded() const = 0;
    virtual void tapeRewind() = 0;
    virtual void tapeEject() = 0;

    // Current disk in drive A as a .DSK file (empty if none).
    virtual std::vector<uint8_t> diskImage() { return {}; }
    // The tape with what has been SAVEd to it (the loaded tape plus the new
    // blocks, or a new tape), in the file format tapeImageExt() names.
    virtual std::vector<uint8_t> tapeImage() { return {}; }
    virtual std::string tapeImageExt() const { return ""; }
    virtual void diskEject() {}
    // A real floppy through a Greaseweazle in place of an image (the BBC's drive 0; the Amiga's DF0: or DF1:):
    // port "" finds one; bus 1 IBM/PC (unit 0 A, 1 B) or 2 Shugart (units 0-3).
    virtual bool liveDiscConnect(const std::string& port, int bus, int unit, bool drive80, std::string& err, int drive = 0) {
        (void)port; (void)bus; (void)unit; (void)drive80; (void)drive; err = "Not on this computer"; return false;
    }
    virtual void liveDiscDisconnect() {}
    virtual std::string liveDiscStatus() const { return ""; }
    virtual bool liveDiscConnected() const { return false; }
    virtual void liveDiscReread() {}
    // Reading the whole of it for an image file: how many of its 160 tracks are done, all of them
    // when image is filled in; bad = sectors that couldn't be read. -1: it isn't being copied.
    virtual bool liveDiscCopy(bool start) { (void)start; return false; }
    virtual int liveDiscCopied(std::vector<uint8_t>& image, int& bad) { (void)image; (void)bad; return -1; }
    // A LaserVision disc side in a Philips VP415 (BBC Domesday): a BeebSCSI LUN image.
    virtual bool laserDiscInsert(const std::string& path, std::string& err) { (void)path; err = "Not on this computer"; return false; }
    virtual void laserDiscEject() {}
    virtual std::string laserDiscStatus() const { return ""; }
    // Further floppy drives, for machines with more than one: d = 0 is drive
    // A (as load() and diskImage()), 1 is B and so on.
    virtual int floppyDrives() const { return 1; }
    virtual bool driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
        (void)d; (void)data; (void)len; (void)ext; err = "This computer has one drive"; return false;
    }
    virtual std::vector<uint8_t> driveImage(int d) { (void)d; return {}; }
    virtual bool driveLoaded(int d) const { (void)d; return false; }
    virtual bool driveModified(int d) const { (void)d; return false; }
    virtual void driveEject(int d) { (void)d; }
    // Hard disk image (PC, Apricot Xi): taking it clears the modified flag.
    virtual std::vector<uint8_t> takeHardDisk() { return {}; }
    virtual void removeHardDisk() {}
    // Battery-backed settings memory (the PC1512's NVR), kept by the frontends
    // between runs: empty for machines without any.
    virtual std::vector<uint8_t> nonVolatile() const { return {}; }
    virtual void setNonVolatile(const uint8_t* data, size_t len) { (void)data; (void)len; }
    // Hard disks the machine reads and writes as files itself (too big to pass
    // around whole): attach reads the file, flush writes the changed parts back
    // in place. 0 = done, 1 = failed, -1 = not supported.
    virtual int attachHardDiskFile(const std::string& path) { (void)path; return -1; }
    virtual int flushHardDiskFile(const std::string& path) { (void)path; return -1; }
    // A CD image file (ISO, or a BIN/CUE's CUE sheet) in the CD-ROM drive:
    // 0 = done, 1 = failed (err says why), -1 = no CD drive.
    virtual int attachCdFile(const std::string& path, std::string& err) { (void)path; (void)err; return -1; }
    virtual void ejectCd() {}
    // Text of a display on the keyboard (the Apricot's MicroScreen: 2 x 40), or "".
    virtual std::string keyboardDisplay() { return ""; }

    virtual std::vector<uint8_t> saveState() = 0;
    virtual bool loadState(const uint8_t* data, size_t len) = 0;

    virtual void setOption(int id, int value) = 0;
    virtual int getOption(int id) const = 0;
};
