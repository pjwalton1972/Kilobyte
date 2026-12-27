// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "bbc.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include "../../core/uef.h"

// Physical colours: bit 0 red, bit 1 green, bit 2 blue.
static const uint32_t COLOURS[8] = {
    0xFF000000, 0xFFFF0000, 0xFF00FF00, 0xFFFFFF00, 0xFF0000FF, 0xFFFF00FF, 0xFF00FFFF, 0xFFFFFFFF,
};

// Where the picture sits relative to the start of horizontal / vertical sync.
static constexpr int XSTART = 176, YSTART = 24, TTX_SHIFT = 0;
static const uint16_t SCREEN_LEN[4] = {0x4000, 0x5000, 0x2000, 0x2800};
static constexpr int SLOT_ADFS = 13, SLOT_DFS = 14, SLOT_BASIC = 15;

Bbc::Bbc(const uint8_t* roms, size_t len) : cpu(this) {
    memset(os, 0xFF, sizeof os);
    memset(ttxFont, 0, sizeof ttxFont);
    if (len >= 0x4000) memcpy(os, roms, 0x4000);
    if (len >= 0x8000) romSlot[SLOT_BASIC].assign(roms + 0x4000, roms + 0x8000);
    if (len >= 0xC000) romSlot[SLOT_DFS].assign(roms + 0x8000, roms + 0xC000);
    if (len >= 0xC000 + sizeof ttxFont) memcpy(ttxFont, roms + 0xC000, sizeof ttxFont);
    size_t m = 0xC000 + sizeof ttxFont;
    memset(cmosDefault, 0, sizeof cmosDefault);
    if (len >= m + 0x20000 + 64) {
        hasMaster = true;
        memcpy(mos320, roms + m, 0x4000);
        for (int b = 9; b < 16; b++) masterRom[b].assign(roms + m + (b - 8) * 0x4000, roms + m + (b - 7) * 0x4000);
        memcpy(cmosDefault, roms + m + 0x20000, 64);
    }
    m += 0x20000 + 64;
    if (len >= m + 0x4000) romSlot[SLOT_ADFS].assign(roms + m, roms + m + 0x4000);   // ADFS 1.30
    m += 0x4000;
    for (int i = 0; i < 4; i++, m += 0x4000)                  // network ROMs
        if (len >= m + 0x4000) netRom[i].assign(roms + m, roms + m + 0x4000);
    if (len >= m + 0x800) tube.setRom(std::vector<uint8_t>(roms + m, roms + m + 0x800));   // Tube OS
    m += 0x800;
    if (len >= m + 0x4000) {                                  // the B+'s MOS 2.00
        memcpy(mosBplus, roms + m, 0x4000);
        hasBplus = mosBplus[0x3FFC] || mosBplus[0x3FFD];      // (not a blank)
    }
    m += 0x4000;
    if (len >= m + 0x10000) {                                 // the Master Compact's MOS 5.10: MOS, ADFS, BASIC, UTILS
        memcpy(mos510, roms + m, 0x4000);
        for (int b = 13; b < 16; b++) compactRom[b].assign(roms + m + (b - 12) * 0x4000, roms + m + (b - 11) * 0x4000);
        hasCompact = mos510[0x3FFC] || mos510[0x3FFD];
    }
    m += 0x10000;
    if (len >= m + 0x8000) tube.setPandora(std::vector<uint8_t>(roms + m, roms + m + 0x8000));   // the 32016's Pandora
    m += 0x8000;
    if (len >= m + 0x4000) {                                  // the Business Computer's MOS 2.00
        memcpy(mosAbc, roms + m, 0x4000);
        hasAcw = (mosAbc[0x3FFC] || mosAbc[0x3FFD]) && tube.hasPandora();
    }
    m += 0x4000;
    if (len >= m + 0x1000) tube.setZ80Rom(std::vector<uint8_t>(roms + m, roms + m + 0x1000));   // the Z80 Second Processor's ROM
    m += 0x1000;
    // The Torch Z80: its board's ROM, then MCP for the B, the B+ and the Master.
    auto blank = [](const std::vector<uint8_t>& v) { for (uint8_t x : v) if (x && x != 0xFF) return false; return true; };
    if (len >= m + 0x2000) { std::vector<uint8_t> r(roms + m, roms + m + 0x2000); if (!blank(r)) torch.setRom(r); }
    m += 0x2000;
    for (auto* v : {&mcpB, &mcpBplus, &mcpMaster}) {
        if (len >= m + 0x4000) { v->assign(roms + m, roms + m + 0x4000); if (blank(*v)) v->clear(); }
        m += 0x4000;
    }
    if (len >= m + 0x2000) {                                  // SJ Research's ZNOS: 8K, twice over in its bank
        znos.assign(roms + m, roms + m + 0x2000);
        if (blank(znos)) znos.clear(); else znos.insert(znos.end(), roms + m, roms + m + 0x2000);
    }
    m += 0x2000;
    if (len >= m + 0x4000) tube.set80186Rom(std::vector<uint8_t>(roms + m, roms + m + 0x4000));   // the 80186's BIOS
    m += 0x4000;
    if (len >= m + 0x4000) { ats.assign(roms + m, roms + m + 0x4000); if (blank(ats)) ats.clear(); }   // the Teletext System ROM
    m += 0x4000;
    if (len >= m + 0x4000) { dfs8271.assign(roms + m, roms + m + 0x4000); if (blank(dfs8271)) dfs8271.clear(); }   // the 8271's DFS
    m += 0x4000;
    if (len >= m + 0x1000) tube.setTurboRom(std::vector<uint8_t>(roms + m, roms + m + 0x1000));   // the 65C102's Tube OS
    m += 0x1000;
    if (len >= m + 0x4000) tube.setArmRom(std::vector<uint8_t>(roms + m, roms + m + 0x4000));   // the ARM Evaluation System
    fdc8271.images[0] = &drives[0].data;
    fdc8271.images[1] = &drives[1].data;
    fdc8271.sector = [this](int drive, int t, int h, int s) {
        if (live) discAdfs = live->mfm();
        const Drive& d = drives[drive];
        if (d.data.empty() || d.adfs || t >= 80 || s >= 10 || (h && !d.dbl)) return -1;
        if (live && !drive && !live->hasSector(t, h, s)) return -1;
        return sectorOffset(drive, t, h, s);
    };
    fdc8271.ready = [this](int drive) { return !drives[drive].data.empty(); };
    fdc8271.written = [this](int drive) { drives[drive].modified = !drives[drive].fromImd && !(live && !drive); };
    fdc8271.wait = [this](int drive, int t, int h) { return live && drive == 0 && !live->ready(t, h); };
    fdc8271.writable = [this](int drive, int t, int h) { return !live || drive || live->canWrite(t, h); };
    fdc8271.wroteTrack = [this](int drive, int t, int h) { if (live && drive == 0) live->wrote(t, h); };
    fdc8271.formatTrack = [this](int drive, int t, int h, const uint8_t* ids, int count, int size) {
        if (!live || drive) return -1;
        std::vector<flux::Sector> secs;
        for (int i = 0; i < count; i++) {
            flux::Sector x;
            x.c = ids[i * 4]; x.h = ids[i * 4 + 1]; x.r = ids[i * 4 + 2]; x.n = ids[i * 4 + 3] & 3;
            x.data.assign(size_t(128) << x.n, 0xE5);
            (void)size;
            secs.push_back(std::move(x));
        }
        return live->formatTrack(t, h, secs, false) ? 0 : live->noIndex() ? 2 : 1;
    };
    fdc8271.settled = [this](int drive, int t, int h) { return !live || drive || live->settled(t, h); };
    scsi.disc = &hd;
    // The Compact's settings as MOS 5.10 sets them after "Options reset" (the rest erased).
    static const uint8_t EEPROM_DEFAULT[19] = {0x00, 0xFE, 0x00, 0xEB, 0x00, 0xED, 0xFF, 0xFF, 0x00, 0x00, 0xF7, 0xE3, 0x20, 0x08, 0x0A, 0x2C, 0x80, 0x00, 0x03};
    memset(eeprom, 0xFF, sizeof eeprom);
    memcpy(eeprom, EEPROM_DEFAULT, sizeof EEPROM_DEFAULT);
    eeprom[127] = 0x30;
    powerOn();
}

// A real disc through a Greaseweazle: drive 0 shows it as a DSD/SSD or an
// ADFS image, read and written a track at a time (see livedisc.h).
bool Bbc::liveDiscConnect(const std::string& port, int bus, int unit, bool drive80, std::string& err, int) {
    liveDiscDisconnect();
    auto l = std::make_unique<LiveDisc>();
    LiveDisc::Config c;
    c.port = port; c.bus = bus; c.unit = unit; c.drive80 = drive80;
    if (!l->connect(c, &disc, err)) return false;
    discFromImd = false;
    discAdfs = l->mfm();
    discDouble = true;
    discModified = false;
    live = std::move(l);
    return true;
}

bool Bbc::laserDiscInsert(const std::string& path, std::string& err) {
    if (!vp.log) {                          // a log beside the disc images of what Domesday asks the player
        size_t slash = path.find_last_of("/\\");
        vp.log = fopen(((slash == std::string::npos ? std::string() : path.substr(0, slash + 1)) + "laserdisc.log").c_str(), "a");
    }
    if (!vp.insert(path, err)) return false;
    scsi.lv = &vp;
    scsi.reset();
    return true;
}

// The host's mouse, as trackball movements: a pulse a step, one every half
// millisecond or so, so that each is a separate interrupt to the trackball's software.
void Bbc::setMouse(int dx, int dy, int buttons) {
    if (!amxOn()) return;
    amxFracX += dx / 2.0; amxFracY += dy / 2.0;
    int sx = int(amxFracX), sy = int(amxFracY);
    amxFracX -= sx; amxFracY -= sy;
    amxDx += sx; amxDy += sy;
    if (amxDx > 200) amxDx = 200; else if (amxDx < -200) amxDx = -200;
    if (amxDy > 200) amxDy = 200; else if (amxDy < -200) amxDy = -200;
    amxButtons = buttons;
    amxPB = uint8_t((amxPB | 0xA0) & ~(((buttons & 1) ? 0x20 : 0) | ((buttons & 2) ? 0x80 : 0)));
    userVia.inB = amxPB;
}

void Bbc::amxStep() {
    if (amxDx) {
        if (amxDx > 0) { amxPB |= 0x01; amxDx--; } else { amxPB &= 0xFE; amxDx++; }
        userVia.inB = amxPB;
        userVia.flagCB1();
    }
    if (amxDy) {                            // screen down is the trackball's "down"
        if (amxDy > 0) { amxPB &= 0xFB; amxDy--; } else { amxPB |= 0x04; amxDy++; }
        userVia.inB = amxPB;
        userVia.flagCB2();
    }
}

std::string Bbc::laserDiscStatus() const {
    if (!scsi.lv || !vp.disc.present()) return "";
    std::string n = vp.discPath.substr(vp.discPath.find_last_of("/\\") + 1);
    char b[160];
    snprintf(b, sizeof b, "%s, picture %d%s%s", n.c_str(), vp.picture, vp.playDir ? " (playing)" : "",
             vp.haveUserCode ? (std::string(", user code ") + std::string(vp.userCode, 5)).c_str() : "");
    return b;
}

void Bbc::liveDiscDisconnect() {
    if (!live) return;
    live->disconnect();
    live.reset();
    disc.clear();
    discModified = false;
}

// An ImageDisk image with 256-byte sectors: its sectors in order of
// cylinder, then head, then sector number; kind becomes the raw format's
// extension (ssd/dsd for 10 sectors a track, adf/adl for 16).
bool Bbc::imdToRaw(const uint8_t* d, size_t n, std::vector<uint8_t>& out, std::string& kind) {
    if (n < 4 || memcmp(d, "IMD ", 4)) return false;
    size_t p = 0;
    while (p < n && d[p] != 0x1A) p++;
    p++;
    struct Trk { int spt; std::vector<uint8_t> data; };
    std::vector<Trk> trk(2 * 84);
    int cyls = 0, heads = 1, spt = 0;
    while (p + 5 <= n) {
        int cyl = d[p + 1], head = d[p + 2], ns = d[p + 3], sz = d[p + 4];
        p += 5;
        if (sz != 1 || cyl >= 84 || p + ns > n) return false;
        const uint8_t* map = d + p;
        p += ns;
        if (head & 0x80) p += ns;
        if (head & 0x40) p += ns;
        int h = head & 1;
        Trk& t = trk[cyl * 2 + h];
        t.spt = ns;
        t.data.assign(size_t(ns) * 256, 0);
        int lo = 255;
        for (int i = 0; i < ns; i++) lo = map[i] < lo ? map[i] : lo;
        for (int i = 0; i < ns; i++) {
            if (p >= n) return false;
            uint8_t type = d[p++];
            int s = map[i] - lo;
            if (type == 0) continue;
            bool whole = type & 1;
            if (p + (whole ? 256 : 1) > n) return false;
            if (s >= 0 && s < ns) {
                if (whole) memcpy(&t.data[size_t(s) * 256], d + p, 256);
                else memset(&t.data[size_t(s) * 256], d[p], 256);
            }
            p += whole ? 256 : 1;
        }
        cyls = cyl + 1 > cyls ? cyl + 1 : cyls;
        if (h) heads = 2;
        spt = ns > spt ? ns : spt;
    }
    if (!cyls || (spt != 10 && spt != 16)) return false;
    out.clear();
    for (int c = 0; c < cyls; c++)
        for (int h = 0; h < heads; h++) {
            Trk& t = trk[c * 2 + h];
            t.data.resize(size_t(spt) * 256, 0);
            out.insert(out.end(), t.data.begin(), t.data.end());
        }
    kind = spt == 16 ? (heads == 2 ? "adl" : "adf") : (heads == 2 ? "dsd" : "ssd");
    return true;
}

// The second processor fitted: the one asked for, if its ROM is here and the
// model has a Tube; the Workstation's own 32016 always.
void Bbc::applyCopro() {
    int c = acw ? 2 : torchModel ? 4 : compact ? 0 : userCopro;
    if (c == 1 && !tube.has6502()) c = 0;
    if (c == 2 && !tube.hasPandora()) c = 0;
    if (c == 3 && !tube.hasZ80()) c = 0;
    if (c == 4 && !hasTorch()) c = 0;
    if (c == 5 && !tube.has80186()) c = 0;
    if (c == 6 && !tube.has6502()) c = 0;
    if (c == 7 && !tube.hasArm()) c = 0;
    if (c < 1 || c > 7) c = 0;
    copro = c;
    torchOn = c == 4;
    tubeOn = c != 0 && !torchOn;
    tube.setKind(c == 2 ? Tube::CPU32016 : c == 3 ? Tube::CPUZ80 : c == 5 ? Tube::CPU80186 : c == 7 ? Tube::CPUARM : Tube::CPU6502);
    tube.set32016(acw ? 0x400000 : 0x100000, acw ? 8 : 6);
    tube.set6502Mhz(c == 6 ? 4 : 3);      // the Master Turbo: a 65C102 at 4 MHz, with its own Tube OS when it's here
    tube.useTurboRom(c == 6);
}

// Joining or leaving the network.
void Bbc::econetPower() {
    adlc.station = econetStation;
    if (econetStation) Econet::net().attach(&adlc); else Econet::net().detach(&adlc);
}

void Bbc::powerOn() {
    ttx.reset();
    tube.clearRam();                      // (the 32016's RAM: Pandora fills it again)
    memset(ram, 0, sizeof ram);
    memset(lynne, 0, sizeof lynne); memset(andy, 0, sizeof andy); memset(hazel, 0, sizeof hazel);
    memset(swram, 0, sizeof swram);
    m5000.reset();
    for (int b = 0; b < 16; b++)                 // ROM images loaded into sideways RAM
        if (!swImage[b].empty() && swBank(b) >= 0) memcpy(swram[swBank(b)], swImage[b].data(), 0x4000);
    memset(bpRam, 0, sizeof bpRam);
    i2c = I2c();
    memcpy(cmos, cmosDefault, sizeof cmos);
    if (econetStation) {
        // The Master keeps its station number and file server in CMOS RAM.
        cmos[14] = econetStation; cmos[15] = 254; cmos[16] = 0;
        // The Compact keeps the same settings in its EEPROM, from byte 0 (the Master's 14).
        eeprom[0] = econetStation; eeprom[1] = 254; eeprom[2] = 0;
    }
    if (torchOn && master) cmos[19] = uint8_t((cmos[19] & 0x0F) | 0x30);   // MCP (bank 3) as the language (location 5)
    if (acw) {
        // The Workstation's filing system is ADFS (its floppy too), and it
        // starts Panos from the Winchester as it powers on.
        if (hd.present()) { bootShift = true; shiftFrames = 100; }
    }
    reset();
}

void Bbc::reset() {
    cpu.quick = this;
    noteFitted();
    served = extrasServed = drawnTo = cycles;
    dueNow();
    ttx.reset();
    fdc8271.reset();
    sysVia.reset(); userVia.reset();
    sysVia.inB = 0xFF; userVia.inA = userVia.inB = 0xFF;
    ic32 = 0xFF;
    romSel = 0;
    bpShadow = 0;
    acccon = 0;
    cmosCe = cmosAs = cmosDs = false;
    memset(crtc, 0, sizeof crtc);
    crtcAddr = 0; ulaCtrl = 0;
    memset(ulaPal, 0, sizeof ulaPal);
    hc = vc = sc = vadj = vsyncLines = 0;
    ma = maBack = 0;
    hdisp = vdisp = false;
    beamLine = lineX = 0;
    for (int i = 0; i < 4; i++) { snVol[i] = 15; snPeriod[i] = 0; snCount[i] = 0; snOut[i] = false; }
    snLfsr = 0x4000; snNoise = 0; snLatch = 0;
    aciaCtrl = 0; aciaStatus = 0x02; serialUla = 0; motor = false;
    adcStatus = 0x40; adcTime = 0;
    fdcCtrl = 0; fdcStatus = 0; fdcTrack = 0; fdcSector = 1; fdcPhase = 0; fdcIntrq = fdcDrq = false;
    fdcType1 = true; motorOn = false; nmiLast = false;
    typeState = 0; typeTimer = 0;
    scsi.reset();
    adlc.reset();
    econetNmiOn = false;
    if (tubeOn) tube.reset();             // BREAK resets the Tube and the second processor
    if (torchOn) torch.reset();
    cpu.cmos = master;
    cpu.rockwell = false;
    cpu.reset();
    cpu.exact = true;
    service(); dueNow();
}

int Bbc::swBank(int b) const {
    if (master) return b >= 4 && b <= 7 ? b - 4 : -1;
    if (model == MODEL_BPLUS128) return bpSwram(b);
    return swOn && !acw && b >= 4 && b <= 7 ? b - 4 : -1;
}

void Bbc::setOption(int id, int value) {
    if (id == OPT_SIDEWAYS_RAM && (value != 0) != swOn) { swOn = value != 0; powerOn(); }
    if (id == OPT_MUSIC5000 && (value != 0) != m5000.fitted && !compact) { m5000.fitted = value != 0; m5000.reset(); }
    if (id == OPT_FDC_8271 && (value != 0) != want8271) { want8271 = value != 0; powerOn(); }
    if (id == OPT_ROM_SOCKET) nextSocket = value >= 0 && value < 16 ? value : -1;
    if (id == OPT_FAST_LOAD) fastTape = value != 0;
    if (id == OPT_ECONET) {
        uint8_t s = uint8_t(value < 0 || value > 254 ? 0 : value);
        if (s != econetStation) { econetStation = s; econetPower(); powerOn(); }
    }
    if (id == OPT_SECOND_PROCESSOR) {
        int was = copro;
        userCopro = value;
        applyCopro();
        if (copro != was) powerOn();
    }
    if (id == OPT_TELETEXT && (value != 0) != ttx.fitted && !compact) {
        ttx.fitted = value != 0;
        ttx.reset();
        powerOn();
    }
    if (id == OPT_ECONET_ROM && value != econetRomKind) { econetRomKind = value; if (econetStation) powerOn(); }
    if (id == OPT_MODEL) {
        int want = value == MODEL_MASTER && hasMaster ? MODEL_MASTER : value == MODEL_A ? MODEL_A
                 : (value == MODEL_BPLUS || value == MODEL_BPLUS128) && hasBplus ? value
                 : value == MODEL_COMPACT && hasCompact ? MODEL_COMPACT
                 : value == MODEL_ACW && hasAcw ? MODEL_ACW
                 : value == MODEL_TORCH && hasTorch() ? MODEL_TORCH : MODEL_B;
        if (want != model) {
            setModel(want);
            applyCopro();
            powerOn();
        }
    }
}

int Bbc::getOption(int id) const {
    switch (id) {
        case OPT_FAST_LOAD: return fastTape ? 1 : 0;
        case OPT_MODEL: return model;
        case OPT_TELETEXT: return compact ? -1 : ttx.fitted ? 1 : 0;
        case OPT_DISK_LOADED: return disc.empty() ? 0 : 1;
        case OPT_DISK_MODIFIED: return discModified ? 1 : 0;
        case OPT_DRIVE_BUSY: return motorOn || (on8271() && fdc8271.busy()) ? 1 : 0;
        case OPT_TAPE_MODIFIED: return tapeDirty ? 1 : 0;
        case OPT_HD_MODIFIED: return hd.dirty ? 1 : 0;
        case OPT_ECONET: return econetStation;
        case OPT_ECONET_ROM: return econetRomKind;
        case OPT_SECOND_PROCESSOR: return (tube.has6502() || tube.hasPandora() || tube.hasZ80() || hasTorch() || tube.has80186() || tube.hasArm()) && !compact && !acw && !torchModel ? copro : -1;
        case OPT_SECOND_PROCESSORS: return compact || acw || torchModel ? 0 : (tube.has6502() ? 1 : 0) | (tube.hasPandora() ? 2 : 0) | (tube.hasZ80() ? 4 : 0) | (hasTorch() ? 8 : 0) | (tube.has80186() ? 16 : 0) | (tube.has6502() ? 32 : 0) | (tube.hasArm() ? 64 : 0);
        case OPT_SIDEWAYS_RAM: return master || model == MODEL_BPLUS128 || acw ? -1 : swOn ? 1 : 0;
        case OPT_ROM_SOCKET: return nextSocket;
        case OPT_MUSIC5000: return compact ? -1 : m5000.fitted ? 1 : 0;
        case OPT_FDC_8271: return dfs8271.empty() || master || bplus || acw ? -1 : want8271 ? 1 : 0;
        case OPT_LEDS: return (motor ? 1 : 0) | ((ic32 & 0x40) ? 0 : 2) | ((ic32 & 0x80) ? 0 : 4);
        default: return 0;
    }
}

void Bbc::setKey(int key, bool down) {
    if (key == KEY_BREAK) {
        // BREAK resets the processor, and the Tube with the second processor on it; not the system VIA, by which
        // the MOS knows this for a "soft" reset.
        if (!down) { dueNow(); if (tubeOn) tube.reset(); cpu.reset(); cpu.exact = true; service(); dueNow(); }
        return;
    }
    if (key < 0 || key >= 0x80 || (key & 15) > (master ? 12 : 9)) return;
    keys[key] = down;
    updateSlowBus();
}

bool Bbc::keyDown(int row, int col) const {
    if (row == 0 && col == 0 && bootShift) return true;
    if (row == 0 && col >= 2) return false;          // start-up option links: all off (MODE 7)
    return keys[row * 16 + col];
}

// ---------------------------------------------------------------- memory

// Where a byte the CPU reads is (never the I/O pages, &FC00-&FEFF).
static const uint8_t NOTHING[1] = {0xFF};
const uint8_t* Bbc::memAt(uint16_t a) const {
    if (master) return masterAt(a);
    if (a < 0x8000) return (bplus && a >= 0x3000 && bpShadowCpu()) ? &lynne[a - 0x3000] : &ram[a & ramMask];
    if (a < 0xC000) {
        if (bplus) {
            if ((romSel & 0x80) && a < 0xB000) return &bpRam[a - 0x8000];
        }
        int slot = romSel & 15;
        if (int sw = swBank(slot); sw >= 0) return &swram[sw][a & 0x3FFF];
        if (!userRom[slot].empty()) return &userRom[slot][a & 0x3FFF];
        if (acw && (slot == SLOT_ADFS || slot == SLOT_DFS)) slot ^= SLOT_ADFS ^ SLOT_DFS;   // (the Workstation's ADFS comes first)
        if (torchOn) { if (slot == 15) return &mcp()[a & 0x3FFF]; if (slot == 11) slot = 15; }   // (MCP must come first: BASIC moves to 11)
        if (znosOn() && slot == (adfsFitted() ? 10 : 13)) return &znos[a & 0x3FFF];   // (above NFS, which passes unknown commands on)
        if (slot == 0 && atsOn()) return &ats[a & 0x3FFF];
        const auto& r = romSlot[slot];
        if (slot == SLOT_DFS && !dfsFitted) return NOTHING;
        if (slot == SLOT_DFS && on8271()) return &dfs8271[a & 0x3FFF];
        if (slot == SLOT_ADFS && !adfsFitted()) return NOTHING;   // (fitted for a Winchester or an ADFS floppy)
        if (slot == 12) { if (auto* n = econetRom()) return &(*n)[a & 0x3FFF]; }
        return r.empty() ? NOTHING : &r[a & 0x3FFF];
    }
    return bplus ? &(acw ? mosAbc : mosBplus)[a & 0x3FFF] : &os[a & 0x3FFF];
}

uint8_t Bbc::memRead(uint16_t a) {
    if (a >= 0xFC00 && a < 0xFE00) return fredRead(a);
    if (a >= 0xFE00 && a < 0xFF00) return sheilaRead(a);
    return *memAt(a);
}

// The map of pages that reads go by, here and in the CPU: made afresh at the
// start of a frame and after a write to the paging registers, which is all
// that can change it (options, discs and saved states come between frames). No
// entry: the I/O pages, and what takes working out (the screen's shadow RAM can
// depend on where the program is running).
void Bbc::mapPages() {
    mapped = true;
    for (int pg = 0; pg < 16; pg++) {
        bool byPc = pg >= 3 && pg < 8 && (master ? (acccon & 6) == 2 : bplus && (bpShadow & 0x80));
        const uint8_t* at = byPc ? nullptr : memAt(uint16_t(pg << 12));
        for (int i = 0; i < 16; i++) page[pg * 16 + i] = !at || at == NOTHING ? nullptr : at + i * 256;
    }
    page[0xFC] = page[0xFD] = page[0xFE] = nullptr;
}
void Bbc::unmapPages() {
    mapped = false;
    std::fill(page, page + 256, nullptr);
}

void Bbc::memWrite(uint16_t a, uint8_t v) {
    if (master) { masterWrite(a, v); return; }
    if (a < 0x8000) {
        if (bplus && a >= 0x3000 && bpShadowCpu()) lynne[a - 0x3000] = v;
        else ram[a & ramMask] = v;
        return;
    }
    if (a < 0xC000) {
        if (bplus && (romSel & 0x80) && a < 0xB000) { bpRam[a - 0x8000] = v; return; }
        if (int sw = swBank(romSel & 15); sw >= 0) swram[sw][a & 0x3FFF] = v;
        return;
    }
    if (a >= 0xFE00 && a < 0xFF00) sheilaWrite(a, v);
    else if (a >= 0xFC00 && a < 0xFE00) fredWrite(a, v);
}

// Master 128: shadow RAM, ANDY, HAZEL, sideways RAM and the MOS 3.20 ROMs.
const uint8_t* Bbc::masterAt(uint16_t a) const {
    if (a < 0x3000) return &ram[a];
    if (a < 0x8000) return shadowCpu() ? &lynne[a - 0x3000] : &ram[a];
    if (a < 0xC000) {
        if (a < 0x9000 && (romSel & 0x80)) return &andy[a & 0xFFF];
        int b = romSel & 15;
        if (b >= 4 && b <= 7) return &swram[b - 4][a & 0x3FFF];
        if (!userRom[b].empty()) return &userRom[b][a & 0x3FFF];
        if (compact) {
            // Its Econet module's network ROM goes in bank 8, as on the Master.
            if (b == 8) { if (auto* n = econetRom()) return &(*n)[a & 0x3FFF]; }
            const auto& r = b >= 8 ? compactRom[b] : masterRom[b];
            return r.empty() ? NOTHING : &r[a & 0x3FFF];
        }
        if (b == 8) { if (auto* n = econetRom()) return &(*n)[a & 0x3FFF]; }
        if (b == 3 && torchOn) return &mcp()[a & 0x3FFF];
        if (b == 2 && znosOn()) return &znos[a & 0x3FFF];
        if (b == 0 && atsOn()) return &ats[a & 0x3FFF];
        return masterRom[b].empty() ? NOTHING : &masterRom[b][a & 0x3FFF];
    }
    if (a < 0xE000 && (acccon & 8)) return &hazel[a & 0x1FFF];
    return compact ? &mos510[a & 0x3FFF] : &mos320[a & 0x3FFF];
}

void Bbc::masterWrite(uint16_t a, uint8_t v) {
    if (a < 0x3000) { ram[a] = v; return; }
    if (a < 0x8000) { if (shadowCpu()) lynne[a - 0x3000] = v; else ram[a] = v; return; }
    if (a < 0xC000) {
        if (a < 0x9000 && (romSel & 0x80)) { andy[a & 0xFFF] = v; return; }
        int b = romSel & 15;
        if (b >= 4 && b <= 7) swram[b - 4][a & 0x3FFF] = v;
        return;
    }
    if (a < 0xE000) { if (acccon & 8) hazel[a & 0x1FFF] = v; return; }
    if (a >= 0xFE00 && a < 0xFF00) sheilaWrite(a, v);
    else if (a >= 0xFC00 && a < 0xFE00) fredWrite(a, v);
}

// FRED (&FC00-&FCFF) and JIM (&FD00-&FDFF): the 1 MHz bus.
uint8_t Bbc::fredRead(uint16_t a) {
    if (a >= 0xFC40 && a < 0xFC44) return scsi.read(a & 3);
    if (a >= 0xFC10 && a < 0xFC14 && ttx.fitted) return ttx.read(a & 3);
#ifdef M5K_TRACE
    if (a == 0xFCFF || (a >= 0xFD00 && m5000.selected())) fprintf(stderr, "r %02X %04X\n", m5000.page, a);
#endif
    if (m5000.selected()) { if (a == 0xFCFF) return m5000.page; if (a >= 0xFD00) return m5000.read(a); }
    return 0xFF;
}

void Bbc::fredWrite(uint16_t a, uint8_t v) {
    if (a >= 0xFC40 && a < 0xFC44) scsi.write(a & 3, v);
    if (a >= 0xFC10 && a < 0xFC14) ttx.write(a & 3, v);
#ifdef M5K_TRACE
    if (a == 0xFCFF || (a >= 0xFD00 && (m5000.page & 0xF0) == 0x30)) { if (a != 0xFCFF) fprintf(stderr, "w %02X %X %02X\n", m5000.page, (a >> 4) & 15, v); }
#endif
    if (a == 0xFCFF) m5000.writePage(v);
    else if (a >= 0xFD00) m5000.write(a, v);
}

int Bbc::attachHardDiskFile(const std::string& path) {
    hd.flush();
    if (!hd.open(path, true)) return 1;
    scsi.reset();
    powerOn();
    return 0;
}

void Bbc::removeHardDisk() {
    hd.flush();
    hd.close();
    scsi.reset();
    powerOn();
}

// The MC146818 clock and CMOS RAM, driven through the system VIA: PB6 chip
// enable, PB7 address strobe, IC32 bit 1 read/write and bit 2 data strobe.
uint8_t Bbc::cmosRead(int reg) const {
    if (reg >= 10) {
        if (reg == 10) return cmos[10] & 0x7F;            // never updating
        if (reg == 12) return 0;
        if (reg == 13) return 0x80;                       // battery good
        return cmos[reg];
    }
    time_t t = time(nullptr);
    struct tm lt;
    localtime_r(&t, &lt);
    int v;
    switch (reg) {
        case 0: v = lt.tm_sec; break;
        case 2: v = lt.tm_min; break;
        case 4: v = lt.tm_hour; break;
        case 6: v = lt.tm_wday + 1; break;
        case 7: v = lt.tm_mday; break;
        case 8: v = lt.tm_mon + 1; break;
        case 9: v = lt.tm_year % 100; break;
        default: return cmos[reg];
    }
    if (cmos[11] & 4) return uint8_t(v);                 // binary
    return uint8_t(((v / 10) << 4) | (v % 10));          // BCD
}

void Bbc::cmosUpdate() {
    uint8_t pb = (sysVia.orb & sysVia.ddrb) | (~sysVia.ddrb & 0xFF);
    uint8_t sdb = (sysVia.ora & sysVia.ddra) | (~sysVia.ddra & 0xFF);
    bool ce = pb & 0x40, as = pb & 0x80, ds = ic32 & 4, rd = ic32 & 2;
    if (ce && cmosAs && !as) cmosAddr = sdb & 0x3F;                     // address latched as AS falls
    if (ce && cmosDs && !ds && !rd && cmosAddr >= 10) {                  // written as DS falls
        if (cmosAddr != 12 && cmosAddr != 13) cmos[cmosAddr] = sdb;
    }
    cmosCe = ce; cmosAs = as; cmosDs = ds;
}

bool Bbc::slowDevice(uint16_t a) {
    if (a < 0xFC00 || a >= 0xFF00) return false;
    if (a < 0xFE00) return true;
    int g = (a >> 5) & 7;
    return g != 1 && g != 7;                         // video ULA, ROMSEL and Tube run at 2 MHz
}

// An access to a 1 MHz device waits for the next 1 MHz clock edge.
void Bbc::slowAccess() {
    if (cycles & 1) clock();
    clock();
}

uint8_t Bbc::read(uint16_t a) {
    clock();
    if (a < 0xFC00 || a >= 0xFF00) {
        if (!mapped) {
            if (!fb) return *memAt(a);          // (between frames, as the machine is changed)
            mapPages();
        }
        return *memAt(a);
    }
    if (slowDevice(a)) slowAccess();
    service();
    dueNow();                                // (what the access did shows in the next cycle)
    return memRead(a);
}

void Bbc::write(uint16_t a, uint8_t v) {
    clock();
    if (a < 0x8000) {
        drawUpToNow();                      // (the screen as it was before this)
        if (a < 0x3000) { ram[a & ramMask] = v; return; }
    } else if (a >= 0xFC00 && a < 0xFF00) {
        if (slowDevice(a)) slowAccess();
        service();
        dueNow();
    }
    memWrite(a, v);
}

uint8_t Bbc::sheilaRead(uint16_t a) {
#ifdef TUBE_TRACE
    if (tubeOn && a >= 0xFEE0 && (a & 7) == 5) fprintf(stderr, "@%u PC %04X ", unsigned(cycles), cpu.PC);
#endif
    if (tubeOn && a >= 0xFEE0) return tube.hostRead(a & 7);
    if (torchOn && a >= 0xFEE0) return torch.hostRead(a & 31);
    if (econetStation) {
        if (a >= 0xFEA0 && a < 0xFEC0) return adlc.read(a & 3);
        uint16_t off = master ? 0xFE38 : 0xFE18, on = master ? 0xFE3C : 0xFE20;
        if ((a & ~3) == off) {
#ifdef TUBE_TRACE
            fprintf(stderr, "INTOFF@%04X ", cpu.PC);
#endif
            econetNmiOn = false; return econetStation; }
        if ((a & ~3) == on) {
#ifdef TUBE_TRACE
            fprintf(stderr, "INTON@%04X ", cpu.PC);
#endif
            if (!econetNmiOn) { econetNmiOn = true; if (adlc.irq()) cpu.nmi(); }
            if (master) return 0xFE;
        }
    }
    if (master) {
        // The Master moves the ADC, the disc interface, and adds ACCCON.
        if (a >= 0xFE18 && a < 0xFE20) {
            switch (a & 3) {
                case 0: return adcStatus;
                case 1: return adcHigh;
                case 2: return adcLow;
                default: return 0x40;
            }
        }
        if (a >= 0xFE24 && a < 0xFE28) return 0xFF;
        if (a >= 0xFE28 && a < 0xFE30) return fdcRead(a & 3);
        if (a >= 0xFE30 && a < 0xFE34) return romSel;
        if (a >= 0xFE34 && a < 0xFE38) return acccon;
        if (a >= 0xFE80 && a < 0xFEE0) return 0xFE;
    }
    switch (a & 0xE0) {
        case 0x00:
            if (a < 0xFE08) {
                if (!(a & 1)) return 0;
                if (crtcAddr >= 14 && crtcAddr <= 17) return crtc[crtcAddr];
                return 0;
            }
            if (a < 0xFE10) {
                if (a & 1) { aciaStatus &= ~0x81; return aciaRx; }
                uint8_t s = aciaStatus & ~0x80;
                if (aciaIrq()) s |= 0x80;
                return s;
            }
            if (a < 0xFE18) { sheilaWrite(0xFE10, 0xFE); return 0; }
            return 0xFE;
        case 0x40: updateSlowBus(); return sysVia.read(a & 15);
        case 0x60: return userVia.read(a & 15);
        case 0x80: if (on8271()) return fdc8271.read(a & 7); return (a & 4) ? fdcRead(a & 3) : 0xFE;
        case 0xC0:
            switch (a & 3) {
                case 0: return adcStatus;
                case 1: return adcHigh;
                case 2: return adcLow;
                default: return 0x40;
            }
        default: return 0xFE;
    }
}

void Bbc::sheilaWrite(uint16_t a, uint8_t v) {
#ifdef TUBE_TRACE
    if (tubeOn && a >= 0xFEE0) fprintf(stderr, "@%u PC %04X SP %02X I%d ", unsigned(cycles), cpu.PC, cpu.S, (cpu.P & 4) ? 1 : 0);
#endif
    if (tubeOn && a >= 0xFEE0) { tube.hostWrite(a & 7, v); return; }
    if (torchOn && a >= 0xFEE0) { torch.hostWrite(a & 31, v); return; }
    if (econetStation) {
        if (a >= 0xFEA0 && a < 0xFEC0) { adlc.write(a & 3, v); return; }
        if ((a & ~3) == (master ? 0xFE38 : 0xFE18)) econetNmiOn = false;
    }
    if (master) {
        if (a >= 0xFE18 && a < 0xFE20) {
            if (!(a & 3)) {
                adcStatus = (v & 0x0F) | 0x80;
                adcTime = (v & 8) ? 20000 : 8000;
                sysVia.setCB1(true);
            }
            return;
        }
        if (a >= 0xFE24 && a < 0xFE28) {
            // Master disc control: b0/b1 drive, b2 not reset, b4 side, b5 single density.
            // Kept in the Model B interface's layout, which the 1770 code uses.
            fdcCtrl = uint8_t((v & 3) | ((v & 0x10) ? 0x04 : 0) | ((v & 0x20) ? 0x08 : 0) | ((v & 0x04) ? 0x20 : 0));
            if (!(v & 0x04)) { fdcStatus = 0; fdcPhase = 0; fdcIntrq = fdcDrq = false; fdcType1 = true; fdcSector = 1; }
            return;
        }
        if (a >= 0xFE28 && a < 0xFE30) { fdcWrite(a & 3, v); return; }
        if (a >= 0xFE30 && a < 0xFE34) { romSel = v & 0x8F; unmapPages(); return; }
        if (a >= 0xFE34 && a < 0xFE38) { acccon = v; unmapPages(); return; }
        if (a >= 0xFE80 && a < 0xFEE0) return;
    }
    switch (a & 0xE0) {
        case 0x00:
            if (a < 0xFE08) {
                if (!(a & 1)) { crtcAddr = v & 31; return; }
                static const uint8_t MASK[18] = {0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0x1F, 0x7F, 0x7F, 0xF3, 0x1F, 0x7F, 0x1F, 0x3F, 0xFF, 0x3F, 0xFF, 0x3F, 0xFF};
                if (crtcAddr < 16) {
                    crtc[crtcAddr] = v & MASK[crtcAddr];
                    if (crtcAddr == 6 && vc == crtc[6]) vdisp = false;
                }
                return;
            }
            if (a < 0xFE10) {
                if (a & 1) {                             // transmit
                    if (rs423() && serial.enabled && (aciaStatus & 0x02)) {
                        serial.send(v);
                        aciaStatus &= ~0x02;
                        rsTxTime = rsByteTime(false);
                    } else if (!rs423() && motor) {           // to the cassette
                        tapeRecord(v);
                        aciaStatus &= ~0x02;
                        rsTxTime = rsByteTime(false);
                    }
                    return;
                }
                if (v == aciaCtrl) return;
                aciaCtrl = v;
                if ((v & 3) == 3) { aciaStatus &= 0x0C; if (!(aciaStatus & 0x08)) aciaStatus |= 0x02; }
                return;
            }
            if (a < 0xFE18) {
                serialUla = v;
                motor = (v & 0x80) != 0;
                if (v & 0x40) aciaStatus &= ~0x0C;       // RS423
                else aciaStatus &= ~0x08;                // cassette
                return;
            }
            return;
        case 0x20:
            if (a & 0x10) {
                unmapPages();
                if (bplus && (a & 4)) bpShadow = v;          // the B+'s shadow RAM (&FE34)
                else romSel = bplus ? (v & 0x8F) : (v & 15);  // ROMSEL (&FE30); the B+'s bit 7: its RAM at &8000
            }
            else if (!(a & 1)) ulaCtrl = v;
            else ulaPal[v >> 4] = (v & 0x0F) ^ 7;
            coloursReady = false;
            return;
        case 0x40: sysVia.write(a & 15, v); sysViaWritten(a & 15); return;
        case 0x60:
            userVia.write(a & 15, v);
            // The parallel printer on port A: a byte written with the handshake
            // (register 1) is printed, and the printer's ACK comes back on CA1.
            if ((a & 15) == 1) { printer.put(v); userVia.flagCA1(); }
            return;
        case 0x80:
            if (on8271()) { fdc8271.write(a & 7, v); return; }
            if (a & 4) fdcWrite(a & 3, v);
            else {
                fdcCtrl = v;
                if (!(v & 0x20)) {                       // reset the 1770
                    fdcStatus = 0; fdcPhase = 0; fdcIntrq = fdcDrq = false; fdcType1 = true; fdcSector = 1;
                }
            }
            return;
        case 0xC0:
            if (!(a & 3)) {
                adcStatus = (v & 0x0F) | 0x80;
                adcTime = (v & 8) ? 20000 : 8000;
                sysVia.setCB1(true);
            }
            return;
        default: return;
    }
}

// ---------------------------------------------------------------- system VIA

void Bbc::sysViaWritten(int reg) {
    if (reg == 0 || reg == 2) {
        // Port B bits 0-2 address one bit of IC32, bit 3 is its new value.
        uint8_t pb = (sysVia.orb & sysVia.ddrb) | (~sysVia.ddrb & 0xFF);
        uint8_t old = ic32;
        if (pb & 8) ic32 |= 1 << (pb & 7); else ic32 &= ~(1 << (pb & 7));
        updateSlowBus();
        if ((old & 1) && !(ic32 & 1)) snWrite(sysVia.inA);    // sound chip write enable
        if (compact) i2cUpdate();
        else if (master) cmosUpdate();
        if (master) updateSlowBus();
    } else if (reg == 1 || reg == 3 || reg == 15) {
        if (master && !compact) cmosUpdate();
        updateSlowBus();
    }
}

void Bbc::updateSlowBus() {
    uint8_t sdb = (sysVia.ora & sysVia.ddra) | (~sysVia.ddra & 0xFF);
    int col = sdb & 15, row = (sdb >> 4) & 7;
    if (!(ic32 & 8)) {
        // Keyboard enabled for single key reads: bit 7 says if the key is down.
        if (!(col < (master ? 13 : 10) && keyDown(row, col))) sdb &= 0x7F;
    }
    // Master: the clock chip drives the slow bus while it's being read.
    if (master && !compact && cmosCe && cmosDs && (ic32 & 2)) sdb = cmosRead(cmosAddr);
    sysVia.inA = sdb;
    // CA2: any key (rows 1-7) down, in all columns when scanning, else the selected one.
    bool any = false;
    int cols = master ? 13 : 10;
    for (int c = 0; c < cols && !any; c++) {
        if (!(ic32 & 8) && c != col) continue;
        for (int r = 1; r < 8; r++) if (keys[r * 16 + c]) { any = true; break; }
    }
    sysVia.setCA2(any);
    // Port B: joystick fire buttons (low = pressed), speech not fitted.
    if (compact) {
        // PB4: the EEPROM's data line (open collector: low if either end pulls it low); PB5 its clock.
        sysVia.inB = uint8_t(0xCF | ((i2c.sda && i2c.out) ? 0x10 : 0));
        // The joystick on the user port: PB0 fire, PB1 left, PB2 down, PB3 up, PB4 right, low when pressed.
        if (amxOn()) userVia.inB = amxPB;          // the trackball has the user port
        else userVia.inB = uint8_t(0xFF & ~(((joy & JOY_FIRE) ? 1 : 0) | ((joy & JOY_LEFT) ? 2 : 0) | ((joy & JOY_DOWN) ? 4 : 0) |
                                       ((joy & JOY_UP) ? 8 : 0) | ((joy & JOY_RIGHT) ? 16 : 0)));
        return;
    }
    sysVia.inB = (joy & JOY_FIRE) ? 0xEF : 0xFF;
}

// The Compact's PCD8572: 128 bytes of EEPROM at I2C address &A0. The MOS
// drives the clock and data lines through PB5 and PB4 (a line is high when
// both ends let it go); the EEPROM answers on the data line.
void Bbc::i2cUpdate() {
    uint8_t pb = (sysVia.orb & sysVia.ddrb) | (~sysVia.ddrb & 0xFF);
    bool scl = pb & 0x20, sda = pb & 0x10;
    bool line = sda && i2c.out;
    enum { IDLE, ADDR, WORD, DATA };
    if (scl && i2c.scl && i2c.sda != sda) {
        if (!sda) { i2c.state = ADDR; i2c.bits = 0; i2c.shift = 0; i2c.out = true; }    // start
        else { i2c.state = IDLE; i2c.out = true; }                                     // stop
    } else if (scl && !i2c.scl && i2c.state != IDLE) {
        // A clock rising: the next bit, or the 9th (the acknowledge)
        if (i2c.bits < 8) {
            if (!i2c.reading || i2c.state != DATA) i2c.shift = uint8_t(i2c.shift << 1 | (line ? 1 : 0));
            i2c.bits++;
        } else {
            if (i2c.reading && i2c.state == DATA && line) i2c.state = IDLE;            // the computer's "no more"
            i2c.bits = 0;
        }
    } else if (!scl && i2c.scl && i2c.state != IDLE) {
        // A clock falling: the EEPROM sets the data line for the next bit
        if (i2c.bits == 8) {
            // all eight bits in: act on the byte, and acknowledge it
            if (i2c.state == ADDR) {
                if ((i2c.shift & 0xFE) != 0xA0) { i2c.state = IDLE; i2c.out = true; }
                else { i2c.reading = i2c.shift & 1; i2c.state = i2c.reading ? DATA : WORD; i2c.out = false; }
            } else if (i2c.state == WORD) { i2c.addr = i2c.shift & 0x7F; i2c.state = DATA; i2c.out = false; }
            else if (!i2c.reading) { eeprom[i2c.addr] = i2c.shift; i2c.addr = (i2c.addr + 1) & 0x7F; i2c.out = false; }
            else i2c.out = true;                                                        // (reading: the computer acknowledges)
        } else if (i2c.reading && i2c.state == DATA) {
            if (i2c.bits == 0) i2c.shift = eeprom[i2c.addr];
            i2c.out = (i2c.shift >> (7 - i2c.bits)) & 1;
            if (i2c.bits == 7) i2c.addr = (i2c.addr + 1) & 0x7F;
        } else i2c.out = true;
        if (i2c.bits == 0 && !i2c.reading) i2c.shift = 0;
    }
    i2c.scl = scl; i2c.sda = sda;
}

// ---------------------------------------------------------------- timing

// The CPU's accesses each take a cycle, and clock() counts them. The other
// chips are brought up to date only when it can matter: service() runs them all
// up to the present cycle, before any access to the I/O pages, and at `due`,
// the next cycle in which one of them could do something the CPU might notice
// (a timer running out, a byte from the disc, the end of a scan line...). The
// picture is also drawn up to date before anything is written to RAM. So it
// all happens in the cycle it always did.

// What this machine has fitted: only changed between frames.
void Bbc::noteFitted() {
    fast8271 = on8271();
    extras = tubeOn || torchOn || ttx.fitted || econetStation || scsi.present();
}

void Bbc::drawUpToNow() {
    uint64_t from = drawnTo;
    drawnTo = cycles;
    // a character every cycle in the fast modes, every other one in the rest
    int n = (ulaCtrl & 0x10) ? int(cycles - from) : int(((cycles + 1) >> 1) - ((from + 1) >> 1));
    if (n <= 0) return;
    if (!coloursReady) {                    // (after a change to the palette or the flashing colours)
        coloursReady = true;
        for (int i = 0; i < 16; i++) colour[i] = COLOURS[(ulaPal[i] ^ ((ulaPal[i] & 8) && (ulaCtrl & 1) ? 7 : 0)) & 7];
    }
    int cw = (ulaCtrl & 0x10) ? 8 : 16;
    while (n > 0) {
        // The blank border: straight on to the next sync or the end of the
        // line, the picture being black already.
        if ((!hdisp || hc == crtc[1]) && !cursorDraw && !redrawn && (!(ulaCtrl & 2) || (ttxBuf[0] & ttxBuf[1]) == 0xFF)) {
            int sync = (crtc[2] - hc) & 0xFF;
            int k = std::min(n, (crtc[0] - hc) & 0xFF);
            if (sync) k = std::min(k, sync);
            if (k > 0) {
                hdisp = false;
                if (!sync) { beamLine++; lineX = 0; }
                lineX += k * cw;
                hc = (hc + k) & 0xFF;
                n -= k;
                continue;
            }
        }
        // Characters with nothing particular about them: all together.
        if (hdisp && !cursorDraw && !(ulaCtrl & 2)) {
            int k = std::min(n, std::min((crtc[1] - hc) & 0xFF, std::min((crtc[2] - hc) & 0xFF, (crtc[0] - hc) & 0xFF)));
            if (cursorLine && cursorBlinkOn) {
                int to = int(((crtc[14] << 8) | crtc[15]) & 0x3FFF) - int(ma);
                if (to >= 0) k = std::min(k, to);
            }
            if (k > 0 && renderRun(k)) {
                lineX += k * cw;
                hc = (hc + k) & 0xFF;
                n -= k;
                continue;
            }
        }
        crtcTick();
        n--;
    }
}


void Bbc::service() {
    int n = int(cycles - served);
    if (n <= 0) return;
    int halves = int((cycles >> 1) - (served >> 1)), eighths = int((cycles >> 3) - (served >> 3)), eighths2 = 0, sixteenths = 0;
    served = cycles;
    if (extras) {                           // (they may have been run further on, on their own)
        eighths2 = int((cycles >> 3) - (extrasServed >> 3)); sixteenths = int((cycles >> 4) - (extrasServed >> 4));
        extrasServed = cycles;
    }
    if (halves) {
        sysVia.tick(halves);
        userVia.tick(halves);
        if ((amxDx || amxDy) && ++amxTimer >= 500) { amxTimer = 0; amxStep(); }
    }
    drawUpToNow();
    for (int i = 0; i < eighths; i++) soundTick();
    if (tapeDeckPlay && motor) { tapeTimer -= n - 1; tapeTick(); }
    if (adcTime > 0 && (adcTime -= n) == 0) adcTick();
    if (serial.enabled && rs423()) rsTick();
    else if (rsTxTime > 0 && (rsTxTime -= n) == 0) aciaStatus |= 0x02;   // a byte to the cassette has gone
    bool nmi;
    if (fast8271) { fdc8271.tick(); nmi = fdc8271.irq(); }
    else {
        if (fdcTimer > 0 || motorOn) {
            if (motorOn && fdcPhase == 0) motorTimer -= n - 1;
            if (fdcTimer > 0) fdcTimer -= n - 1;
            fdcTick();
        }
        nmi = fdcIntrq || fdcDrq;
    }
    if (nmi && !nmiLast) cpu.nmi();
    nmiLast = nmi;
    cpu.irqLine = chipsIrq = sysVia.irq() || userVia.irq() || aciaIrq();
    if (extras) serviceExtras(eighths2, sixteenths);

    // the next cycle to do this in
    int odd = int(cycles & 1), chars = ((crtc[0] - hc) & 0xFF) + 1;             // (to the end of the scan line)
    int d = (ulaCtrl & 0x10) ? chars : chars * 2 - 1 + odd;
    d = std::min(d, std::min(sysVia.untilTimer(), userVia.untilTimer()) * 2 - odd);
    if (tapeDeckPlay && motor) d = std::min(d, tapeTimer);
    if (adcTime > 0) d = std::min(d, adcTime);
    if (rsTxTime > 0) d = std::min(d, rsTxTime);
    if (fdcTimer > 0) d = std::min(d, fdcTimer);
    if (motorOn && fdcPhase == 0) d = std::min(d, motorTimer);
    if (fast8271 || amxDx || amxDy || (serial.enabled && rs423())) d = 1;
    due = chipsDue = cycles + uint64_t(std::max(1, d));
    if (extras) due = std::min(due, cycles + uint64_t(std::max(1, untilExtras())));
}

// `due` has come: often only for an add-on (a second processor wants to be
// kept in step to the microsecond), and then the rest can be left alone.
void Bbc::whenDue() {
    if (cycles >= chipsDue) { service(); return; }
    int eighths = int((cycles >> 3) - (extrasServed >> 3)), sixteenths = int((cycles >> 4) - (extrasServed >> 4));
    extrasServed = cycles;
    cpu.irqLine = chipsIrq;
    serviceExtras(eighths, sixteenths);
    due = std::min(chipsDue, cycles + uint64_t(std::max(1, untilExtras())));
}

// The add-ons go by spells of 8 cycles, or of 16: how many
// of each have begun since the last time.
void Bbc::serviceExtras(int eighths, int sixteenths) {
    if (tubeOn && eighths) tube.run(8 * eighths);
    if (torchOn && eighths) torch.run(8 * eighths);
    if (ttx.fitted && eighths) ttx.tick(8 * eighths);
    if (scsi.irq() || (tubeOn && tube.hostIrq()) || (torchOn && torch.hostIrq()) || ttx.irq()) cpu.irqLine = true;
    if (econetStation && sixteenths) {
        adlc.tick(16 * sixteenths);
        if (keepsNetTime) {
            netLag += 16 * sixteenths;
            if (netLag >= 64) { Econet::net().tick(netLag); netLag = 0; }
        }
        if (adlc.takeInterrupt() && econetNmiOn) {
#ifdef TUBE_TRACE
            fprintf(stderr, "NMI@%04X ", cpu.PC);
#endif
            cpu.nmi();
        }
    }
}

// How long the add-ons can be left.
int Bbc::untilExtras() const {
    int into8 = int(cycles & 7), into16 = int(cycles & 15), d = 1 << 20;
    if ((tubeOn && !tube.spinning()) || (torchOn && !torch.spinning())) d = 8 - into8;                   // (a processor of its own: in step to the microsecond)
    else if (torchOn) d = (torch.untilTimer() + 7) / 8 * 8 - into8;
    if (ttx.fitted) d = std::min(d, std::max(1, (ttx.untilEvent() + 7) / 8) * 8 - into8);
    if (econetStation) d = std::min(d, adlc.interruptWaiting() ? 16 - into16 : std::max(1, (adlc.untilByte() + 15) / 16) * 16 - into16);
    return d;
}

// ---------------------------------------------------------------- video

void Bbc::putPixels(int x, int n, uint32_t c) {
    int y = beamLine - YSTART;
    if (y < 0 || y >= fbLines) return;
    int e = std::min(x + n, W);
    uint32_t* o = fb + y * W;
    for (x = std::max(x, 0); x < e; x++) o[x] = c;
}

void Bbc::ttxLineStart() {
    ttxCol = 7; ttxBg = 0; ttxBank = 0; ttxHeldBank = 0;
    ttxGfx = ttxSep = ttxHold = ttxFlash = false;
    ttxHeld = 0x20;
}

// The colours between two of the eight, for each byte the font can hold:
// [background * 8 + foreground][byte].
static const std::vector<uint32_t> TTX_MIX = [] {
    std::vector<uint32_t> t(64 * 256);
    for (int m = 0; m < 64; m++)
        for (int v = 0; v < 256; v++) {
            uint32_t b0 = COLOURS[m >> 3], f0 = COLOURS[m & 7], r = 0xFF000000;
            int lvl = (v & 15) + (v >> 4);
            for (int s = 0; s < 24; s += 8) {
                int a = (b0 >> s) & 0xFF, b = (f0 >> s) & 0xFF;
                r |= uint32_t(a + (b - a) * lvl / 30) << s;
            }
            t[size_t(m * 256 + v)] = r;
        }
    return t;
}();

// The palette entry for each of the (up to 8) pixels a screen byte makes, as
// the video ULA shifts it out.
struct Shifted { uint8_t at[256][8]; };
static const Shifted SHIFTED = [] {
    Shifted t;
    for (int v = 0; v < 256; v++) {
        uint8_t s = uint8_t(v);
        for (int k = 0; k < 8; k++) {
            t.at[v][k] = ((s >> 4) & 8) | ((s >> 3) & 4) | ((s >> 2) & 2) | ((s >> 1) & 1);
            s = uint8_t((s << 1) | 1);
        }
    }
    return t;
}();

// One SAA5050 character cell (16 pixels), two characters behind the CRTC.
void Bbc::ttxRender(int x, uint8_t in) {
    uint8_t dat = ttxBuf[0];
    ttxBuf[0] = ttxBuf[1];
    ttxBuf[1] = in;
    if (dat == 0xFF) { putPixels(x, 16, COLOURS[0]); return; }
    int col = ttxCol, bank = ttxBank;
    bool flash = ttxFlash, dbl = ttxDbl;
    bool holdOff = false, holdClear = false;
    if (dat < 0x20) {
        switch (dat) {
            case 1: case 2: case 3: case 4: case 5: case 6: case 7:
                ttxGfx = false; ttxCol = dat; ttxBank = 0; holdClear = true; break;
            case 8: ttxFlash = true; break;
            case 9: ttxFlash = false; break;
            case 12: if (ttxDbl) { ttxDbl = false; ttxHeld = 0; } break;
            case 13: if (!ttxDbl) { ttxDbl = true; ttxWasDbl = true; ttxHeld = 0; } break;
            case 17: case 18: case 19: case 20: case 21: case 22: case 23:
                ttxGfx = true; ttxCol = dat & 7; ttxBank = ttxSep ? 2 : 1; break;
            case 24: ttxCol = col = ttxBg; break;
            case 25: if (ttxGfx) ttxBank = 1; ttxSep = false; break;
            case 26: if (ttxGfx) ttxBank = 2; ttxSep = true; break;
            case 28: ttxBg = 0; break;
            case 29: ttxBg = ttxCol; break;
            case 30: ttxHold = true; break;
            case 31: holdOff = true; break;
        }
        if (ttxHold) {
            dat = ttxHeld;
            if (!(dat & 0x20)) dat = 0x20;
            bank = ttxHeldBank;
        } else dat = 0x20;
        if (dbl != ttxDbl) dat = 0x20;
        if (!ttxHold || !ttxGfx) ttxHeld = 0x20;
    } else if (ttxGfx && (dat & 0x20)) {
        ttxHeld = dat;
        ttxHeldBank = bank;
    }
    uint32_t bgc = COLOURS[ttxBg & 7];
    if (flash && !ttxFlashOn) {
        putPixels(x, 16, bgc);
    } else {
        int row;
        if (dbl) row = ttxNextDbl ? (sc >> 1) + 5 : (sc >> 1);
        else row = sc;
        if (row > 9) row = 9;
        int fg = (!ttxDbl && ttxNextDbl) ? ttxBg & 7 : col & 7;
        // Each byte of the font holds two fields' intensities: their sum (0-30)
        // mixes the two colours.
        const uint8_t* p = ttxFont + (bank * 96 + ((dat & 0x7F) - 0x20)) * 160 + row * 16;
        const uint32_t* mix = TTX_MIX.data() + ((ttxBg & 7) * 8 + fg) * 256;
        int y = beamLine - YSTART;
        if (y >= 0 && y < fbLines) {
            uint32_t* o = fb + y * W;
            if (x >= 0 && x + 16 <= W) {
                o += x;
                for (int i = 0; i < 16; i += 4) {
                    o[i] = mix[p[i]]; o[i + 1] = mix[p[i + 1]]; o[i + 2] = mix[p[i + 2]]; o[i + 3] = mix[p[i + 3]];
                }
            } else for (int i = 0; i < 16; i++) if (x + i >= 0 && x + i < W) o[x + i] = mix[p[i]];
        }
    }
    if (holdOff) { ttxHold = false; ttxHeld = 0x20; }
    if (holdClear) ttxHeld = 0x20;
}

// This many characters of a graphics mode, all displayed. False: draw them one by one.
bool Bbc::renderRun(int k) {
    int cw = (ulaCtrl & 0x10) ? 8 : 16, x = lineX - XSTART, y = beamLine - YSTART;
    if (x < 0 || x + k * cw > W || ((ma | (ma + k)) & 0x2000) || ma + k > 0x3FFF) return false;
    if ((crtc[8] & 0x30) == 0x30 || (sc & 8)) {      // the gaps between text rows in modes 3 and 6
        if (redrawn) putPixels(x, k * cw, COLOURS[0]);
        ma += k;
        return true;
    }
    if (y < 0 || y >= fbLines) { ma += k; return true; }
    uint32_t* o = fb + y * W + x;
    const int row = (crtc[8] & 3) == 3 ? (sc & 3) << 1 : sc & 7, wrap = SCREEN_LEN[((ic32 & 0x10) ? 2 : 0) | ((ic32 & 0x20) ? 1 : 0)];
    const int pw = 8 >> ((ulaCtrl >> 2) & 3);
    uint32_t c[16];
    memcpy(c, colour, sizeof c);
    for (; k > 0; k--, ma++, o += cw) {
        int addr = (ma << 3) | row;
        if (addr & 0x8000) addr -= wrap;
        const uint8_t* at = SHIFTED.at[vram(uint16_t(addr & 0x7FFF))];
        if (pw == 1) {
            o[0] = c[at[0]]; o[1] = c[at[1]]; o[2] = c[at[2]]; o[3] = c[at[3]];
            o[4] = c[at[4]]; o[5] = c[at[5]]; o[6] = c[at[6]]; o[7] = c[at[7]];
            for (int i = 8; i < cw; i++) o[i] = c[15];
        } else for (int i = 0; i < cw; i += pw) {
            uint32_t rgb = c[i < 8 * pw ? *at++ : 15];
            for (int j = 0; j < pw; j += 2) o[i + j] = o[i + j + 1] = rgb;
        }
    }
    return true;
}

void Bbc::renderChar(bool displayed) {
    bool fast = ulaCtrl & 0x10;
    int cw = fast ? 8 : 16;
    int x = lineX - XSTART;
    bool teletext = ulaCtrl & 2;
    if (displayed) {
        uint8_t dat;
        bool interlaceVideo = (crtc[8] & 3) == 3;
        if (ma & 0x2000) {
            uint16_t bank = 0x3C00 | ((crtc[12] & 8) << 11);
            dat = vram(bank | (ma & 0x3FF));
        } else {
            uint16_t addr = interlaceVideo ? (ma << 3) | ((sc & 3) << 1) : (ma << 3) | (sc & 7);
            if (addr & 0x8000) addr -= SCREEN_LEN[((ic32 & 0x10) ? 2 : 0) | ((ic32 & 0x20) ? 1 : 0)];
            dat = vram(addr & 0x7FFF);
        }
        if ((crtc[8] & 0x30) == 0x30 || ((sc & 8) && !teletext)) {
            putPixels(x, cw, COLOURS[0]);            // the gaps between text rows in modes 3 and 6
            if (teletext) ttxRender(x + TTX_SHIFT, 0xFF);
        } else if (teletext) {
            ttxRender(x + TTX_SHIFT, dat & 0x7F);
        } else {
            int pw = 8 >> ((ulaCtrl >> 2) & 3);      // pixel width in 16 MHz dots
            int y = beamLine - YSTART;
            if (y >= 0 && y < fbLines) {
                uint32_t* o = fb + y * W;
                const uint8_t* at = SHIFTED.at[dat];
                if (x < 0 || x + cw > W) {
                    for (int px = 0; px < cw; px++) if (x + px >= 0 && x + px < W) o[x + px] = colour[px < 8 * pw ? at[px / pw] : 15];
                } else if (pw == 1) {
                    o += x;
                    for (int k = 0; k < 8; k++) o[k] = colour[at[k]];
                    if (cw == 16) for (int k = 8; k < 16; k++) o[k] = colour[15];     // (ones follow the byte)
                } else {
                    o += x;
                    for (int px = 0; px < cw; px += pw) {
                        uint32_t rgb = colour[px < 8 * pw ? *at++ : 15];
                        for (int k = 0; k < pw; k += 2) o[px + k] = o[px + k + 1] = rgb;
                    }
                }
            }
        }
        if (cursorLine && cursorBlinkOn && ma == (((crtc[14] << 8) | crtc[15]) & 0x3FFF)) {
            static const int SKEW[4] = {3, 2, 1, 0};
            cursorDraw = SKEW[crtc[8] >> 6];
        }
        ma++;
    } else {
        if (teletext) ttxRender(x + TTX_SHIFT, 0xFF);
        else putPixels(x, cw, COLOURS[0]);
    }
    if (cursorDraw) {
        static const uint8_t LOOK[7] = {0, 0, 0, 0x80, 0x40, 0x20, 0x20};
        if (ulaCtrl & LOOK[cursorDraw]) {
            // The SAA5050 adds a character of delay that the cursor doesn't have.
            if (teletext) x -= 16;
            int y = beamLine - YSTART;
            if (y >= 0 && y < fbLines)
                for (int i = 0; i < cw; i++) { int xx = x + i; if (xx >= 0 && xx < W) fb[y * W + xx] ^= 0x00FFFFFF; }
        }
        if (++cursorDraw == 7) cursorDraw = 0;
    }
}

void Bbc::crtcTick() {
    if (hc == crtc[1]) hdisp = false;
    if (hc == crtc[2]) {                              // horizontal sync: next beam line
        beamLine++;
        lineX = 0;
    }
    renderChar(hdisp);
    lineX += (ulaCtrl & 0x10) ? 8 : 16;

    if (hc != crtc[0]) { hc = (hc + 1) & 0xFF; return; }

    // End of a scan line.
    hc = 0;
    ttxLineStart();
    bool interlaceVideo = (crtc[8] & 3) == 3;
    int r11 = crtc[11] & 31, r10 = crtc[10] & 31;
    if (sc == r11 || (interlaceVideo && sc == (r11 >> 1))) cursorLine = false;
    if (vadj) {
        sc = (sc + 1) & 31;
        ma = maBack;
        if (--vadj == 0) {
            vdisp = crtc[6] != 0;
            ma = maBack = ((crtc[12] << 8) | crtc[13]) & 0x3FFF;
            sc = 0;
        }
    } else if (sc == crtc[9] || (interlaceVideo && sc == (crtc[9] >> 1))) {
        // End of a character row.
        maBack = ma;
        sc = 0;
        cursorLine = false;
        ttxNextDbl = ttxNextDbl ? false : ttxWasDbl;
        int oldvc = vc;
        vc = (vc + 1) & 127;
        if (vc == crtc[6]) vdisp = false;
        if (oldvc == crtc[4]) {
            vc = 0;
            vadj = crtc[5];
            if (!vadj) {
                vdisp = crtc[6] != 0;
                ma = maBack = ((crtc[12] << 8) | crtc[13]) & 0x3FFF;
            }
            crtcFrames++;
            static const int BLINK[4] = {0, 0, 8, 16};
            int mode = (crtc[10] & 0x60) >> 5;
            cursorBlinkOn = mode == 0 ? true : (crtcFrames & BLINK[mode]) != 0;
        }
        if (vc == crtc[7]) {                          // vertical sync
            if (cycles - frameStartCycle >= 20000) frameDone = true;   // ignore a CRTC not yet set up
            beamLine = 0;
            if (!frameDone) redrawn = true;
            sysVia.setCA1(true);
            vsyncLines = (crtc[3] >> 4) ? (crtc[3] >> 4) + 1 : 17;
            if (++ttxFlashTime == (ttxFlashOn ? 32 : 16)) { ttxFlashOn = !ttxFlashOn; ttxFlashTime = 0; }
        }
    } else {
        sc = (sc + 1) & 31;
        ma = maBack;
    }
    ttxDbl = ttxWasDbl = false;
    if (sc == r10 || (interlaceVideo && sc == (r10 >> 1))) cursorLine = true;
    if (vsyncLines && --vsyncLines == 0) sysVia.setCA1(false);
    hdisp = vdisp;
}

// ---------------------------------------------------------------- sound

void Bbc::snWrite(uint8_t v) {
    int ch;
    if (v & 0x80) {
        snLatch = (v >> 4) & 7;
        ch = snLatch >> 1;
        if (snLatch & 1) snVol[ch] = v & 15;
        else if (ch == 3) { snNoise = v & 7; snLfsr = 0x4000; }
        else snPeriod[ch] = (snPeriod[ch] & 0x3F0) | (v & 15);
    } else {
        ch = snLatch >> 1;
        if (snLatch & 1) snVol[ch] = v & 15;
        else if (ch == 3) { snNoise = v & 7; snLfsr = 0x4000; }
        else snPeriod[ch] = (snPeriod[ch] & 15) | ((v & 0x3F) << 4);
    }
}

// 250 kHz: the SN76489's 4 MHz clock divided by 16.
void Bbc::soundTick() {
    static float VOL[16];
    static bool init = false;
    if (!init) { for (int i = 0; i < 15; i++) VOL[i] = powf(10.0f, -0.1f * i); VOL[15] = 0; init = true; }
    float sum = 0;
    for (int ch = 0; ch < 3; ch++) {
        int p = snPeriod[ch] ? snPeriod[ch] : 0x400;
        if (p == 1) snOut[ch] = true;                // period 1: a steady level (sample playback)
        else if (++snCount[ch] >= p) { snCount[ch] = 0; snOut[ch] = !snOut[ch]; }
        if (snOut[ch]) sum += VOL[snVol[ch]];
    }
    static const int NOISE[3] = {0x10, 0x20, 0x40};
    int np = (snNoise & 3) == 3 ? (snPeriod[2] ? snPeriod[2] : 0x400) : NOISE[snNoise & 3];
    if (++snCount[3] >= np) {
        snCount[3] = 0;
        snOut[3] = !snOut[3];
        if (snOut[3]) {
            uint16_t fb = (snNoise & 4) ? ((snLfsr ^ (snLfsr >> 1)) & 1) : (snLfsr & 1);
            snLfsr = (snLfsr >> 1) | (fb << 14);
        }
    }
    if (snLfsr & 1) sum += VOL[snVol[3]];
    if (m5000.fitted) { m5000.run(8); sum += m5000.level() * 3.0f; }
    sampleAcc += sum;
    sampleTicks++;
    samplePos += 1.0;
    const double ticksPerSample = 250000.0 / SAMPLE_RATE;
    if (samplePos >= ticksPerSample) {
        samplePos -= ticksPerSample;
        float x = sampleAcc / sampleTicks * 0.25f;
        sampleAcc = 0; sampleTicks = 0;
        float y = x - dcIn + 0.995f * dcOut;
        dcIn = x; dcOut = y;
        int s = int(y * 30000.0f);
        if (audioCount < 2048) audioBuf[audioCount++] = (int16_t)std::max(-32768, std::min(32767, s));
    }
}

// ---------------------------------------------------------------- ADC (joystick)

void Bbc::adcTick() {
    int ch = adcStatus & 3;
    uint16_t v = 0x8000;
    if (ch == 0) v = (joy & JOY_LEFT) ? 0xFFF0 : (joy & JOY_RIGHT) ? 0x0000 : 0x8000;
    if (ch == 1) v = (joy & JOY_UP) ? 0xFFF0 : (joy & JOY_DOWN) ? 0x0000 : 0x8000;
    adcStatus = (adcStatus & 0x0F) | 0x40 | ((v & 0xC000) >> 10);
    adcHigh = v >> 8;
    adcLow = v & 0xFF;
    sysVia.setCB1(false);
}

// ---------------------------------------------------------------- RS423 (WiFi modem)

int32_t Bbc::rsByteTime(bool rx) const {
    // Serial ULA: transmit rate in bits 0-2, receive in 3-5; the ACIA divides by 16 or 64.
    static const int RATE[8] = {19200, 1200, 4800, 150, 9600, 300, 2400, 75};
    int baud = RATE[rx ? (serialUla >> 3) & 7 : serialUla & 7];
    if ((aciaCtrl & 3) == 2) baud /= 4;
    return int32_t(int64_t(CLOCK) * 10 / std::max(1, baud));
}

void Bbc::rsTick() {
    if (rsTxTime > 0 && --rsTxTime == 0) aciaStatus |= 0x02;
    if (rsRxTime > 0) rsRxTime--;
    if (rsRxTime == 0 && !(aciaStatus & 0x01) && serial.pending() && (aciaCtrl & 3) != 3) {
        aciaRx = serial.take();
        aciaStatus |= 0x81;
        rsRxTime = rsByteTime(true);
    }
}

// ---------------------------------------------------------------- tape

void Bbc::tapeTick() {
    if (--tapeTimer > 0) return;
    tapeTimer = fastTape ? std::max(400, byteTime / 10) : byteTime;
    while (tapePos < tapeEvents.size()) {
        uint16_t e = tapeEvents[tapePos++];
        if (e >= 0x300) { byteTime = CLOCK / std::max(1, e & 0xFF); continue; }
        if (e < 0x100) {
            aciaStatus &= ~0x04;                       // carrier detected
            aciaRx = uint8_t(e);
            aciaStatus |= 0x81;
        } else if (e == 0x100) {
            if (!(aciaStatus & 0x04)) aciaStatus |= 0x84;
        }
        break;
    }
}

bool Bbc::loadUef(const uint8_t* d, size_t len, std::string& err) {
    std::vector<uint16_t> ev;
    if (!uefParse(d, len, ev, err)) return false;
    tapeEvents = std::move(ev);
    tapePos = 0; tapeTimer = 0; byteTime = CLOCK / 120;
    tapeDirty = false;
    return true;
}


// A byte to the cassette: the carrier tone since the last one (up to a few
// seconds of it) and then the byte, on the end of the tape.
void Bbc::tapeRecord(uint8_t b) {
    uint64_t bt = uint64_t(rsByteTime(false));
    if (tapeEvents.empty() || cycles - lastTapeTx > bt * 2) {
        uint64_t n = lastTapeTx && cycles > lastTapeTx ? (cycles - lastTapeTx) / std::max<uint64_t>(1, bt) : 600;
        tapeEvents.insert(tapeEvents.end(), size_t(std::min<uint64_t>(std::max<uint64_t>(n, 60), 600)), uint16_t(0x100));
    }
    tapeEvents.push_back(b);
    lastTapeTx = cycles;
    tapePos = tapeEvents.size();
    tapeDirty = true;
}

// ---------------------------------------------------------------- 1770 disc controller

int Bbc::sectorOffset(int drive, int track, int side, int sector) const {
    if (live && !drive) return live->offset(track, side, sector);     // a real disc: its own layout
    const Drive& d = drives[drive];
    int spt = d.adfs ? 16 : 10;
    if (d.adfs) return ((track * (d.dbl ? 2 : 1) + side) * spt + sector) * 256;
    if (d.dbl) return ((track * 2 + side) * 10 + sector) * 256;
    return (track * 10 + sector) * 256;
}

uint8_t Bbc::type1Status() const {
    uint8_t s = fdcStatus & 0x19;
    if (motorOn) s |= 0x80 | 0x20;
    const Drive& d = drives[fdcDrive() == 1];
    if (d.head == 0) s |= 0x04;
    if (!d.data.empty() && motorOn && (cycles % 400000) < 8000) s |= 0x02;    // index hole
    return s;
}

uint8_t Bbc::fdcRead(int reg) {
    switch (reg) {
        case 0:
            fdcIntrq = false;
            if (fdcType1) return type1Status();
            return (fdcStatus & ~0x82) | (motorOn ? 0x80 : 0) | (fdcDrq ? 0x02 : 0);
        case 1: return fdcTrack;
        case 2: return fdcSector;
        default:
            fdcDrq = false;
            return fdcData;
    }
}

void Bbc::fdcWrite(int reg, uint8_t v) {
    switch (reg) {
        case 0: fdcCommand(v); break;
        case 1: if (!(fdcStatus & 1)) fdcTrack = v; break;
        case 2: if (!(fdcStatus & 1)) fdcSector = v; break;
        default: fdcData = v; fdcDrq = false; break;
    }
}

void Bbc::fdcDone(uint8_t status) {
    fdcStatus = status & ~1;
    fdcPhase = 0;
    fdcDrq = false;
    fdcIntrq = true;
    motorTimer = 2 * CLOCK;
}

void Bbc::fdcCommand(uint8_t v) {
    if ((v & 0xF0) == 0xD0) {                         // force interrupt
        fdcPhase = 0; fdcTimer = 0; fdcDrq = false;
        fdcType1 = true;
        fdcStatus &= ~1;
        fdcIntrq = (v & 0x0F) != 0;
        return;
    }
    if (fdcStatus & 1) return;
    fdcCmd = v;
    fdcIntrq = false; fdcDrq = false;
    int delay = motorOn ? 200 : 20000;                // spin-up when the motor was off
    motorOn = true;
    motorTimer = 2 * CLOCK;
    fdcStatus = 1;
    if (!(v & 0x80)) {
        // Type I: restore, seek, step.
        fdcType1 = true;
        int steps = 0;
        uint8_t& head = drives[fdcDrive() == 1].head;
        switch (v >> 5) {
            case 0:
                if (v & 0x10) { steps = fdcData - fdcTrack; fdcTrack = fdcData; }
                else { steps = -head; fdcTrack = 0; }
                if (steps) stepDir = steps > 0 ? 1 : -1;
                break;
            case 1: steps = stepDir; break;           // step in the last direction
            case 2: steps = stepDir = 1; break;
            default: steps = stepDir = -1; break;
        }
        if ((v >> 5) >= 1 && (v & 0x10)) fdcTrack += steps;
        int t = head + steps;
        head = (uint8_t)std::max(0, std::min(83, t));
        fdcPhase = 1;
        fdcTimer = delay + std::abs(steps) * 6000;
        return;
    }
    fdcType1 = false;
    switch (v >> 4) {
        case 0x8: case 0x9: fdcPhase = 2; break;
        case 0xA: case 0xB: fdcPhase = 3; break;
        case 0xC: fdcPhase = 4; break;
        case 0xF: fdcPhase = 6; break;                // write track (formatting)
        default: fdcPhase = 5; break;                 // read track: not supported
    }
    fdcPos = -1;
    fdcTimer = delay + 1000;
}

void Bbc::fdcTick() {
    if (motorOn && fdcPhase == 0 && --motorTimer <= 0) motorOn = false;
    if (fdcTimer <= 0 || --fdcTimer > 0) return;
    if (live) discAdfs = live->mfm();                 // a real disc: another kind may have gone in
    int side = (fdcCtrl >> 2) & 1;
    bool fm = fdcCtrl & 0x08;
    const int sel = fdcDrive();
    Drive& d = drives[sel == 1];                       // (with no drive selected, nothing is found on it)
    LiveDisc* real = sel == 0 ? live.get() : nullptr;  // the Greaseweazle's disc is drive 0's
    auto sectorOk = [&]() {
        return !d.data.empty() && sel >= 0 && fm != d.adfs && fdcTrack == d.head && d.head < 80 &&
               fdcSector < (d.adfs ? 16 : 10) && (side == 0 || d.dbl);
    };
    switch (fdcPhase) {
        case 1: {
            uint8_t s = 0;
            if ((fdcCmd & 0x04) && (d.data.empty() || d.head >= 80)) s |= 0x10;   // verify failed
            fdcDone(s);
            break;
        }
        case 2:                                        // read sector
            if (fdcPos < 0) {
#ifdef FDC_TRACE
                fprintf(stderr, "read t%d(reg %d) s%d sec%d fm%d drive%d ok%d\n", d.head, fdcTrack, side, fdcSector, fm, fdcCtrl & 3, sectorOk());
#endif
                // a real disc: wait for the track (and to know what kind of disc it is) first
                if (real && !real->ready(d.head, side)) { fdcTimer = 2000; break; }
                if (real) d.adfs = real->mfm();
                if (!sectorOk()) { fdcDone(0x10); break; }
                if (real && !real->hasSector(d.head, side, fdcSector)) { fdcDone(0x10); break; }
                int off = sectorOffset(sel, d.head, side, fdcSector);
                for (int i = 0; i < 256; i++) fdcBuf[i] = (off + i < (int)d.data.size()) ? d.data[off + i] : 0;
                fdcPos = 0;
            }
            if (fdcDrq) { fdcTimer = 16; break; }      // the computer hasn't taken the last byte
            if (fdcPos < 256) {
                fdcData = fdcBuf[fdcPos++];
                fdcDrq = true;
                fdcTimer = 128;                        // 64 us per byte in single density
            } else if (fdcCmd & 0x10) {
                fdcSector++;
                fdcPos = -1;
                fdcTimer = 2000;
            } else fdcDone(0);
            break;
        case 3:                                        // write sector
            if (fdcPos < 0) {
                if (real && !real->ready(d.head, side)) { fdcTimer = 2000; break; }
                if (real) d.adfs = real->mfm();
                if (!sectorOk()) { fdcDone(0x10); break; }
                if (real && !real->canWrite(d.head, side)) { fdcDone(0x40); break; }  // write protected
                fdcPos = 0;
                fdcDrq = true;
                fdcTimer = 256;
                break;
            }
            if (fdcDrq) { fdcTimer = 16; break; }
            fdcBuf[fdcPos++] = fdcData;
            if (fdcPos < 256) { fdcDrq = true; fdcTimer = 128; break; }
            {
                int off = sectorOffset(sel, d.head, side, fdcSector);
                if ((int)d.data.size() < off + 256) d.data.resize(off + 256, 0);
                memcpy(d.data.data() + off, fdcBuf, 256);
                d.modified = !d.fromImd && !real;     // an .IMD isn't written back (it's kept as raw sectors here)
                if (real) real->wrote(d.head, side);
            }
            if (fdcCmd & 0x10) { fdcSector++; fdcPos = -1; fdcTimer = 2000; }
            else fdcDone(0);
            break;
        case 4:                                        // read address
            if (fdcPos < 0) {
                if (real && !real->ready(d.head, side)) { fdcTimer = 2000; break; }
                if (real) d.adfs = real->mfm();
                if (d.data.empty() || sel < 0 || fm == d.adfs || d.head >= 80) { fdcDone(0x10); break; }
                static int next = 0;
                next = (next + 1) % (d.adfs ? 16 : 10);
                fdcBuf[0] = d.head; fdcBuf[1] = 0; fdcBuf[2] = (uint8_t)next; fdcBuf[3] = 1;
                fdcBuf[4] = fdcBuf[5] = 0;
                fdcPos = 0;
            }
            if (fdcDrq) { fdcTimer = 16; break; }
            if (fdcPos < 6) { fdcData = fdcBuf[fdcPos++]; fdcDrq = true; fdcTimer = 128; }
            else { fdcSector = fdcBuf[0]; fdcDone(0); }
            break;
        case 6:                                        // write track: the computer sends the whole track, gaps and all
            if (fdcPos < 0) {
                if (sel < 0 || (d.data.empty() && !real)) { fdcDone(0x10); break; }
                if (real && real->writeProtected()) { fdcDone(0x40); break; }
                fdcTrackData.clear();
                fdcPos = 0; fdcWait = 0;
                fdcDrq = true;
                fdcTimer = 256;
                break;
            }
            if (fdcDrq && fdcWait < 4000) { fdcWait += 16; fdcTimer = 16; break; }   // give the computer time
            fdcTrackData.push_back(fdcDrq ? 0x00 : fdcData);    // (a byte it missed goes as 00, as on the chip)
            fdcDrq = false; fdcWait = 0;
            if ((int)fdcTrackData.size() < (fm ? 3125 : 6250)) { fdcDrq = true; fdcTimer = fm ? 128 : 64; break; }
            fdcFormatted(side, fm);
            break;
        case 7:                                        // a formatted track still going onto the real disc
            if (real && !real->settled(d.head, side)) { fdcTimer = 2000; break; }
            fdcDone(0);
            break;
        default:
            fdcDone(0);
            break;
    }
}

// A whole track written by the 1770 (Write Track): find its ID fields (FE, the
// four ID bytes, F7 for the CRC) and data fields (FB or F8, the data, F7) as the
// chip would lay them down; in MFM each mark follows F5s (the A1 syncs).
void Bbc::fdcFormatted(int side, bool fm) {
    std::vector<flux::Sector> secs;
    const std::vector<uint8_t>& b = fdcTrackData;
    bool haveId = false;
    flux::Sector id;
    bool sync = fm;                                   // FM marks need no sync
    for (size_t i = 0; i < b.size(); i++) {
        uint8_t v = b[i];
        if (!fm && v == 0xF5) { sync = true; continue; }
        bool mark = sync && (v == 0xFE || (v >= 0xF8 && v <= 0xFB));
        if (!fm) sync = false;
        if (!mark) continue;
        if (v == 0xFE) {
            if (i + 4 >= b.size()) break;
            id = flux::Sector();
            id.c = b[i + 1]; id.h = b[i + 2]; id.r = b[i + 3]; id.n = b[i + 4] & 3;
            haveId = true;
            i += 4;
        } else if (haveId) {
            size_t n = size_t(128) << id.n;
            if (i + n >= b.size()) break;
            id.deleted = v == 0xF8 || v == 0xF9;
            id.data.assign(b.begin() + long(i) + 1, b.begin() + long(i + 1 + n));
            secs.push_back(id);
            haveId = false;
            i += n;
        }
    }
    const int sel = fdcDrive() == 1;
    Drive& d = drives[sel];
    if (live && !sel) {
        if (!live->formatTrack(d.head, side, secs, !fm)) { fdcDone(live->noIndex() ? 0x10 : 0x40); return; }
        // as on a real drive, the command ends once the track is really on the disc
        fdcPhase = 7; fdcTimer = 2000;
        return;
    }
    // an image: the sectors that fit its layout
    if (fm != d.adfs) {
        int spt = d.adfs ? 16 : 10;
        for (auto& x : secs) {
            if (x.n != 1 || x.r >= spt || (side && !d.dbl) || d.head >= 80) continue;
            int off = sectorOffset(sel, d.head, side, x.r);
            if ((int)d.data.size() < off + 256) d.data.resize(off + 256, 0);
            memcpy(d.data.data() + off, x.data.data(), 256);
        }
        d.modified = !d.fromImd;
    }
    fdcDone(0);
}

// ---------------------------------------------------------------- frame

int Bbc::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    if (scsi.lv) vp.advance(0.02);          // the LaserVision player keeps time with the frames
    typeStep();
    audioCount = 0;
    frameDone = false;
    frameStartCycle = cycles;
    unmapPages();
    noteFitted();
    dueNow();
    fb = pixels;                            // drawn straight into it, on black
    fbLines = H;
    redrawn = coloursReady = false;
    std::fill(fb, fb + W * H, 0xFF000000u);
    while (!frameDone && cycles - frameStartCycle < 2 * 40000) cpu.step();
    frameCount++;
    service();
    dueNow();
    fb = nullptr;
    fbLines = 0;
    unmapPages();
    int n = std::min(audioCount, maxSamples);
    memcpy(audio, audioBuf, n * sizeof(int16_t));
    return n;
}

// ---------------------------------------------------------------- typing / autostart

bool Bbc::asciiKey(char c, int& key, bool& shift) {
    static const char* PLAIN = "QWERTYUIOPASDFGHJKLZXCVBNM";
    static const uint8_t LETTER[26] = {0x10, 0x21, 0x22, 0x33, 0x23, 0x44, 0x35, 0x25, 0x36, 0x37,
        0x41, 0x51, 0x32, 0x43, 0x53, 0x54, 0x45, 0x46, 0x56, 0x61, 0x42, 0x52, 0x63, 0x64, 0x55, 0x65};
    static const uint8_t DIGIT[10] = {0x27, 0x30, 0x31, 0x11, 0x12, 0x13, 0x34, 0x24, 0x15, 0x26};
    shift = false;
    if (c >= 'a' && c <= 'z') c -= 32;
    const char* l = strchr(PLAIN, c);
    if (c && l) { key = LETTER[l - PLAIN]; return true; }
    if (c >= '0' && c <= '9') { key = DIGIT[c - '0']; return true; }
    static const char* SH = "!\"#$%&'()";
    const char* s = strchr(SH, c);
    if (c && s) { key = DIGIT[s - SH + 1]; shift = true; return true; }
    struct { char ch; uint8_t k; bool sh; } T[] = {
        {' ', 0x62, false}, {'\r', 0x49, false}, {'\x1b', 0x70, false}, {'-', 0x17, false}, {'=', 0x17, true}, {'^', 0x18, false},
        {'~', 0x18, true}, {'\\', 0x78, false}, {'|', 0x78, true}, {'@', 0x47, false}, {'[', 0x38, false},
        {'{', 0x38, true}, {'_', 0x28, false}, {':', 0x48, false}, {'*', 0x48, true}, {';', 0x57, false},
        {'+', 0x57, true}, {']', 0x58, false}, {'}', 0x58, true}, {',', 0x66, false}, {'<', 0x66, true},
        {'.', 0x67, false}, {'>', 0x67, true}, {'/', 0x68, false}, {'?', 0x68, true},
    };
    for (auto& t : T) if (t.ch == c) { key = t.k; shift = t.sh; return true; }
    return false;
}

void Bbc::typeStep() {
    if (shiftFrames > 0 && --shiftFrames == 0) { bootShift = false; updateSlowBus(); }
    if (typeQueue.empty() || frameCount < typeAtFrame) return;
    int key; bool shift;
    if (!asciiKey(typeQueue[0], key, shift)) { typeQueue.erase(0, 1); return; }
    // 2 frames down, 2 frames up: the MOS scans the keyboard every 10 ms.
    if (typeState == 0) {
        keys[key] = true;
        if (shift) keys[KEY_SHIFT] = true;
        updateSlowBus();
        typeState = 1; typeTimer = 2;
    } else if (--typeTimer <= 0) {
        if (typeState == 1) {
            keys[key] = false;
            keys[KEY_SHIFT] = false;
            updateSlowBus();
            typeState = 2; typeTimer = 2;
        } else {
            typeState = 0;
            typeQueue.erase(0, 1);
        }
    }
}

// A raw disc image into a drive. .ssd and .dsd are the DFS's: 10 sectors of 256 bytes a track. ADFS floppies:
// .adf one side of 80 tracks (320K), .adl both sides (640K), each track's sides one after the other; 16 sectors
// of 256 bytes a track, double density.
bool Bbc::rawDisc(Drive& d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    const bool adfs = ext == "adf" || ext == "adl";
    if (adfs ? len < 2048 || len > 2 * 80 * 16 * 256 : len < 512 || len > 2 * 80 * 10 * 256) {
        err = adfs ? "Not an .ADF / .ADL disc image" : "Not a .SSD / .DSD disc image";
        return false;
    }
    d.data.assign(data, data + len);
    d.dbl = adfs ? ext == "adl" || len > 80 * 16 * 256 : ext == "dsd";
    d.adfs = adfs;
    d.modified = d.fromImd = false;
    d.head = 0;
    return true;
}

bool Bbc::driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    if (d == 0) return load(data, len, ext, false, err);
    if (d != 1) { err = "The BBC has two drives"; return false; }
    if (ext == "imd") {
        std::vector<uint8_t> raw;
        std::string kind;
        if (!imdToRaw(data, len, raw, kind)) { err = "Not an Acorn ImageDisk (.IMD) image"; return false; }
        if (!rawDisc(drives[1], raw.data(), raw.size(), kind, err)) return false;
        drives[1].fromImd = true;
        return true;
    }
    if (ext != "ssd" && ext != "dsd" && ext != "adf" && ext != "adl") { err = "Not a BBC disc: ." + ext; return false; }
    return rawDisc(drives[1], data, len, ext, err);
}

bool Bbc::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "rom") {
        // A sideways ROM into the highest free socket below the DFS (Model B: 13-0;
        // Master: 3-0, below its sideways RAM). 8K ROMs appear twice, as on the real thing.
        if (len != 0x2000 && len != 0x4000) { err = "A sideways ROM is an 8K or 16K file"; return false; }
        std::vector<uint8_t> r(0x4000);
        for (size_t i = 0; i < 0x4000; i++) r[i] = data[i % len];
        int sock = nextSocket;
        nextSocket = -1;
        if (sock >= 0) {
            // The socket the user chose: a sideways RAM bank takes the image (and
            // gets it back at power-on); a ROM socket's own ROM is set aside.
            if (int sw = swBank(sock); sw >= 0) { swImage[sock] = r; memcpy(swram[sw], r.data(), 0x4000); }
            else userRom[sock] = r;
            if (autoStart) powerOn();
            return true;
        }
        bool placed = false;
        if (hasMaster) for (int b = 3; b >= 0; b--) if (masterRom[b].empty() && userRom[b].empty()) { masterRom[b] = r; placed = true; break; }
        for (int b = 13; b >= 0; b--)
            if (romSlot[b].empty() && userRom[b].empty() && !(b >= 4 && b <= 7 && swOn) && !(b == 12 && !netRom[0].empty())) { romSlot[b] = r; placed = true; break; }
        if (!placed) { err = "Every ROM socket is full"; return false; }
        if (autoStart) powerOn();
        return true;
    }
    if (ext == "ssd" || ext == "dsd") {
        liveDiscDisconnect();
        if (!rawDisc(drives[0], data, len, ext, err)) return false;
        if (autoStart) {
            dfsFitted = true;
            powerOn();
            // SHIFT+BREAK, for a DFS disc set to boot. Nothing is ever typed: on any other disc (one of CP/M's, say)
            // it would be the wrong thing.
            typeQueue.clear();
            const bool boots = !(disc[0x105] & 7) && (disc[0x106] & 0x30);
            bootShift = boots; shiftFrames = boots ? 100 : 0;
        }
        return true;
    }
    if (ext == "t42" || ext == "dat") {
        // A teletext capture for the Teletext Adapter, on all four channels (fits the adapter).
        if (compact) { err = "The Master Compact has no 1 MHz bus for the Teletext Adapter"; return false; }
        if (ext == "t42" ? len < 42 : len < 860) { err = "Not a teletext capture"; return false; }
        teletext::setFile(-1, data, len, ext == "dat");
        if (!ttx.fitted) { ttx.fitted = true; ttx.reset(); powerOn(); }
        return true;
    }
    if (ext == "imd") {
        // An ImageDisk image of an Acorn disc: unpacked into the raw form of
        // the .ssd/.dsd (10 sectors a track) or .adf/.adl (16) it holds.
        std::vector<uint8_t> raw;
        std::string kind;
        if (!imdToRaw(data, len, raw, kind)) { err = "Not an Acorn ImageDisk (.IMD) image"; return false; }
        if (!load(raw.data(), raw.size(), kind, autoStart, err)) return false;
        discFromImd = true;
        return true;
    }
    if (ext == "adf" || ext == "adl") {
        liveDiscDisconnect();
        if (!rawDisc(drives[0], data, len, ext, err)) return false;
        if (autoStart) {
            powerOn();
            // SHIFT+BREAK boots the disc on the Compact, whose own filing system is ADFS; the others wait for *ADFS.
            typeQueue.clear();
            bootShift = compact; shiftFrames = compact ? 100 : 0;
        }
        return true;
    }
    if (ext == "uef") {
        if (!loadUef(data, len, err)) return false;
        tapeDeckPlay = true;
        if (autoStart) {
            // Tapes load into the machine without the disc ROM (PAGE at &E00).
            dfsFitted = false;
            powerOn();
            typeQueue.clear();
        }
        return true;
    }
    err = "Unsupported file type: ." + ext;
    return false;
}

// ---------------------------------------------------------------- save states

std::vector<uint8_t> Bbc::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_BBC);
    w.u8(cpu.A); w.u8(cpu.X); w.u8(cpu.Y); w.u8(cpu.S); w.u8(cpu.P); w.u16(cpu.PC);
    w.u8(cpu.irqLine); w.u8(cpu.nmiPending); w.u8(cpu.jammed);
    w.u32(uint32_t(cycles));
    w.bytes(ram, sizeof ram);
    w.u8(romSel); w.u8(dfsFitted);
    sysVia.save(w); userVia.save(w);
    w.u8(ic32);
    w.u8(crtcAddr); w.bytes(crtc, sizeof crtc);
    w.u8(ulaCtrl); w.bytes(ulaPal, sizeof ulaPal);
    w.u8(hc); w.u8(vc); w.u8(sc); w.u8(vadj); w.u8(vsyncLines);
    w.u16(ma); w.u16(maBack); w.u8(hdisp); w.u8(vdisp); w.u16(beamLine); w.u16(lineX);
    for (int i = 0; i < 4; i++) { w.u16(snPeriod[i]); w.u8(snVol[i]); }
    w.u8(snNoise); w.u8(snLatch); w.u16(snLfsr);
    w.u8(aciaCtrl); w.u8(aciaStatus); w.u8(aciaRx); w.u8(serialUla); w.u8(motor);
    w.u32(uint32_t(tapePos)); w.u32(uint32_t(tapeTimer)); w.u32(uint32_t(byteTime));
    w.u8(adcStatus); w.u8(adcHigh); w.u8(adcLow); w.u32(uint32_t(adcTime));
    w.u8(fdcCtrl); w.u8(fdcStatus); w.u8(fdcTrack); w.u8(fdcSector); w.u8(fdcData); w.u8(fdcCmd);
    w.u8(headTrack); w.u8(uint8_t(fdcPhase)); w.u32(uint32_t(fdcTimer)); w.u16(uint16_t(fdcPos));
    w.u8(fdcIntrq); w.u8(fdcDrq); w.u8(fdcType1); w.u8(motorOn); w.u8(nmiLast);
    w.bytes(fdcBuf, sizeof fdcBuf);
    w.u8(master);
    if (master) {
        w.bytes(lynne, sizeof lynne); w.bytes(andy, sizeof andy); w.bytes(hazel, sizeof hazel);
        w.bytes(&swram[0][0], sizeof swram);
        w.u8(acccon); w.bytes(cmos, sizeof cmos); w.u8(uint8_t(cmosAddr));
    }
    std::vector<uint8_t> hs;
    StateIO io(hs);
    scsi.serialize(io);
    w.u32(uint32_t(hs.size())); w.bytes(hs.data(), hs.size());
    w.u8(uint8_t(tubeOn || torchOn ? copro : 0));
    if (tubeOn) tube.save(w);
    if (torchOn) torch.save(w);
    w.u8(uint8_t(model));
    w.u8(discAdfs);
    if (compact) { w.bytes(eeprom, sizeof eeprom); w.u8(i2c.scl); w.u8(i2c.sda); w.u8(i2c.out); w.u8(uint8_t(i2c.state)); w.u8(uint8_t(i2c.bits)); w.u8(i2c.shift); w.u8(i2c.addr); w.u8(i2c.reading); }
    if (bplus) { w.u8(bpShadow); w.bytes(bpRam, sizeof bpRam); w.bytes(lynne, sizeof lynne); if (model == MODEL_BPLUS128) w.bytes(&swram[0][0], sizeof swram); }
    { std::vector<uint8_t> t; ttx.save(t); w.u32(uint32_t(t.size())); w.bytes(t.data(), t.size()); }   // the Teletext Adapter (newer states)
    w.u8(swOn && !master && model != MODEL_BPLUS128);                  // a Model B's sideways RAM (newer states)
    if (swOn && !master && model != MODEL_BPLUS128) w.bytes(&swram[0][0], sizeof swram);
    w.u8(m5000.fitted);                                                // the Music 5000 (newer states)
    if (m5000.fitted) { w.u8(m5000.page); w.bytes(m5000.ram, sizeof m5000.ram); for (uint32_t ph : m5000.phase) w.u32(ph); }
    w.u8(on8271());                                                    // the 8271 (newer states)
    if (on8271()) { std::vector<uint8_t> f; fdc8271.save(f); w.u32(uint32_t(f.size())); w.bytes(f.data(), f.size()); }
    w.u8(drives[1].head);                                              // drive 1's head (newer states)
    return w.v;
}

bool Bbc::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_BBC) return false;
    cpu.A = r.u8(); cpu.X = r.u8(); cpu.Y = r.u8(); cpu.S = r.u8(); cpu.P = r.u8(); cpu.PC = r.u16();
    cpu.irqLine = r.u8(); cpu.nmiPending = r.u8(); cpu.jammed = r.u8();
    cycles = r.u32();
    served = extrasServed = drawnTo = cycles;
    dueNow();
    r.bytes(ram, sizeof ram);
    romSel = r.u8(); dfsFitted = r.u8();
    sysVia.load(r); userVia.load(r);
    ic32 = r.u8();
    crtcAddr = r.u8(); r.bytes(crtc, sizeof crtc);
    ulaCtrl = r.u8(); r.bytes(ulaPal, sizeof ulaPal);
    hc = r.u8(); vc = r.u8(); sc = r.u8(); vadj = r.u8(); vsyncLines = r.u8();
    ma = r.u16(); maBack = r.u16(); hdisp = r.u8(); vdisp = r.u8(); beamLine = r.u16(); lineX = r.u16();
    for (int i = 0; i < 4; i++) { snPeriod[i] = r.u16(); snVol[i] = r.u8(); }
    snNoise = r.u8(); snLatch = r.u8(); snLfsr = r.u16();
    aciaCtrl = r.u8(); aciaStatus = r.u8(); aciaRx = r.u8(); serialUla = r.u8(); motor = r.u8();
    size_t tp = r.u32(); tapeTimer = (int32_t)r.u32(); byteTime = (int32_t)r.u32();
    tapePos = std::min(tp, tapeEvents.size());
    adcStatus = r.u8(); adcHigh = r.u8(); adcLow = r.u8(); adcTime = (int32_t)r.u32();
    fdcCtrl = r.u8(); fdcStatus = r.u8(); fdcTrack = r.u8(); fdcSector = r.u8(); fdcData = r.u8(); fdcCmd = r.u8();
    headTrack = r.u8(); fdcPhase = r.u8(); fdcTimer = (int32_t)r.u32(); fdcPos = (int16_t)r.u16();
    fdcIntrq = r.u8(); fdcDrq = r.u8(); fdcType1 = r.u8(); motorOn = r.u8(); nmiLast = r.u8();
    r.bytes(fdcBuf, sizeof fdcBuf);
    // Older states end here (Model B only).
    bool m = r.i < r.n ? r.u8() != 0 : false;
    if (m && !hasMaster) return false;
    master = m;
    cpu.cmos = master;
    if (master) {
        r.bytes(lynne, sizeof lynne); r.bytes(andy, sizeof andy); r.bytes(hazel, sizeof hazel);
        r.bytes(&swram[0][0], sizeof swram);
        acccon = r.u8(); r.bytes(cmos, sizeof cmos); cmosAddr = r.u8();
    }
    scsi.reset();
    adlc.reset(); econetNmiOn = false;
    if (r.i + 4 <= r.n) {                    // the Winchester (newer states)
        uint32_t n = r.u32();
        if (r.i + n <= r.n) { StateIO io(r.p + r.i, n); scsi.serialize(io); r.i += n; if (!io.ok) scsi.reset(); }
    }
    int t = r.i < r.n ? r.u8() : 0;              // the second processor (newer states): 1 the 6502, 2 the 32016, 3 the Z80
    if (t == 1 && !tube.has6502()) return false;
    if (t == 2 && !tube.hasPandora()) return false;
    if (t == 3 && !tube.hasZ80()) return false;
    if (t == 4 && !torch.hasRom()) return false;
    if (t == 5 && !tube.has80186()) return false;
    if (t == 6 && !tube.has6502()) return false;
    if (t == 7 && !tube.hasArm()) return false;
    copro = t; torchOn = t == 4; tubeOn = t != 0 && !torchOn;
    tube.setKind(t == 2 ? Tube::CPU32016 : t == 3 ? Tube::CPUZ80 : t == 5 ? Tube::CPU80186 : t == 7 ? Tube::CPUARM : Tube::CPU6502);
    tube.set6502Mhz(t == 6 ? 4 : 3);
    if (tubeOn) tube.load(r);
    if (torchOn) torch.load(r);
    setModel(r.i < r.n ? r.u8() : (master ? MODEL_MASTER : MODEL_B));
    tube.set32016(acw ? 0x400000 : 0x100000, acw ? 8 : 6);
    if (acw && !hasAcw) return false;
    if (torchModel && !hasTorch()) return false;
    discAdfs = r.i < r.n ? r.u8() != 0 : false;
    if (live) { discAdfs = live->mfm(); discDouble = live->sides() == 2; }   // the real disc stays
    if (compact) {
        if (!hasCompact) return false;
        r.bytes(eeprom, sizeof eeprom); i2c.scl = r.u8(); i2c.sda = r.u8(); i2c.out = r.u8(); i2c.state = r.u8(); i2c.bits = r.u8();
        i2c.shift = r.u8(); i2c.addr = r.u8(); i2c.reading = r.u8();
    }
    if (bplus) {
        if (!hasBplus && !acw) return false;
        bpShadow = r.u8(); r.bytes(bpRam, sizeof bpRam); r.bytes(lynne, sizeof lynne);
        if (model == MODEL_BPLUS128) r.bytes(&swram[0][0], sizeof swram);
    }
    ttx.fitted = false;
    ttx.reset();
    if (r.i + 4 <= r.n) {                    // the Teletext Adapter (newer states)
        uint32_t n = r.u32();
        if (r.i + n <= r.n) { ttx.load(r.p + r.i, n); r.i += n; }
    }
    if (r.i < r.n && r.u8()) {               // a Model B's sideways RAM (newer states)
        if (!swOn) return false;
        r.bytes(&swram[0][0], sizeof swram);
    }
    if (r.i < r.n && r.u8()) {               // the Music 5000 (newer states)
        if (!m5000.fitted) return false;
        m5000.reset(); m5000.page = r.u8(); r.bytes(m5000.ram, sizeof m5000.ram); for (auto& ph : m5000.phase) ph = r.u32();
    }
    if (r.i < r.n && r.u8()) {               // the 8271 (newer states)
        if (!on8271()) return false;
        uint32_t n = r.u32();
        if (r.i + n > r.n || !fdc8271.load(r.p + r.i, n)) return false;
        r.i += n;
    }
    drives[1].head = r.i < r.n ? r.u8() : 0;
    memset(keys, 0, sizeof keys);
    typeQueue.clear(); typeState = 0; bootShift = false;
    cpu.exact = true;
    return r.ok;
}
