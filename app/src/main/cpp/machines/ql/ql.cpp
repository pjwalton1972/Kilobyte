// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "ql.h"
#include "../../core/state.h"
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <algorithm>
#include <climits>

static const uint32_t PALETTE[8] = {
    0xFF000000, 0xFF0000FF, 0xFFFF0000, 0xFFFF00FF, 0xFF00FF00, 0xFF00FFFF, 0xFFFFFF00, 0xFFFFFFFF,
};

// 165 MHz units: one 68008 cycle is 22, one IPC machine cycle (11 MHz / 15) is 225.
static const int UNITS_PER_CPU = 22, UNITS_PER_IPC = 225;
// The QL's clock counts seconds from 1 January 1961.
static const uint32_t QL_EPOCH = 283996800;

Ql::Ql(const uint8_t* roms, size_t len)
    : romJs(0xC000, 0xFF), romMinerva(0xC000, 0xFF), romTk2(0x4000, 0xFF), romIpc(0x800, 0), cpu(this), ipc(romIpc.data(), 0x800, 128) {
    if (len >= 0xC000) memcpy(romJs.data(), roms, 0xC000);
    if (len >= 0x18000) memcpy(romMinerva.data(), roms + 0xC000, 0xC000);
    if (len >= 0x1C000) memcpy(romTk2.data(), roms + 0x18000, 0x4000);
    if (len >= 0x1C800) memcpy(romIpc.data(), roms + 0x1C000, 0x800);
    cpu.m68008 = true;
    ipc.p1Out = [this](uint8_t v) { keyLatch = v; };
    ipc.busIn = [this]() { return ipcBus(); };
    ipc.p2In = [this]() { return ipcPort2In(); };
    ipc.p2Out = [this](uint8_t v) { ipcPort2Out(v); };
    ipc.movxOut = [this](uint8_t, uint8_t) { comctl(); };
    ipc.movxIn = [](uint8_t) { return uint8_t(0xFF); };
    ipc.t0In = []() { return false; };
    ipc.t1In = [this]() {
        // BAUDx4 from the ZX8302 (only the serial receiver uses it).
        int baud = 19200 >> (tcr & 7);
        return ((ipcTime * 2 * 4 * baud / 733333) & 1) != 0;
    };
    for (auto& d : mdv) { d.left.assign(TAPE_PAIRS, 0); d.right.assign(TAPE_PAIRS, 0); d.erased.assign(TAPE_PAIRS, 1); }
    powerOn();
}

void Ql::powerOn() {
    rom = (model == MODEL_MINERVA ? romMinerva : romJs).data();
    cartRom = model != MODEL_QL;
    ramTop = model == MODEL_QL ? 0x40000 : 0xC0000;
    ram.assign(ramTop - 0x20000, 0);
    rtc = uint32_t(time(nullptr)) + QL_EPOCH;
    reset();
}

void Ql::reset() {
    status = 0x08; irq = 0; irqMask = 0; tcr = 0; txBusy = 0;
    idr = 0; ipcState = 0; ipcBusy = false;
    comdataToIpc = comdataFromIpc = comdataToCpu = true;
    mc = 0;
    keyLatch = 0;
    ipcP2 = 0xFF;
    mdvCtrl = 0; gapLevel = -1; syncState = SYNC_IDLE; txCount = 0;
    for (auto& d : mdv) { d.selected = false; }
    speaker = false;
    frameCyc = 0; waitCycles = 0; ipcAcc = 0; mdvAcc = 0;
    ipc.reset();
    cpu.reset();
    autoF1 = 0;
}

// ------------------------------------------------------------------ memory

inline void Ql::contend(uint32_t a) {
    // The ZX8301 owns the RAM for 32 of every 40 slots of a displayed line.
    if (a >= 0x20000 && a < 0x40000) {
        int line = frameCyc / 480, slot = (frameCyc % 480) / 12;
        if (line < 256 && slot < 32) waitCycles += 8;
    }
}

uint8_t Ql::read8(uint32_t a) {
    a &= 0xFFFFF;
    if (a < 0xC000) return rom[a];
    if (a < 0x10000) return cartRom ? romTk2[a - 0xC000] : 0xFF;
    if (a >= 0x20000) {
        if (a >= ramTop) return 0xFF;
        contend(a);
        return ram[a - 0x20000];
    }
    if (a >= 0x18000 && a < 0x18004) return uint8_t(rtc >> (8 * (3 - (a & 3))));
    switch (a) {
        case 0x18020: return uint8_t(status | (ipcBusy ? 0x40 : 0) | (comdataToCpu ? 0x80 : 0));
        case 0x18021: return irq;
        case 0x18022: return mdvData[0];
        case 0x18023: status &= uint8_t(~0x04); return mdvData[1];   // reading track 2 frees the buffer
    }
    return 0xFF;
}

uint16_t Ql::read16(uint32_t a) {
    return uint16_t((read8(a) << 8) | read8(a + 1));
}

void Ql::write8(uint32_t a, uint8_t v) {
    a &= 0xFFFFF;
    if (a >= 0x20000) {
        if (a < ramTop) { contend(a); ram[a - 0x20000] = v; }
        return;
    }
    switch (a) {
        case 0x18000: case 0x18001: return;        // clock adjust: QDOS keeps its own offset
        case 0x18002: tcr = v; return;
        case 0x18003: idr = v; ipcState = 0; transmitIpc(); return;
        case 0x18020: mdvControl(v); return;
        case 0x18021:
            irqMask = v & 0xE0;
            irq &= uint8_t(~(v & 0x1F));
            // The gap interrupt comes back while the gap lasts (Minerva relies on it).
            if ((irqMask & 0x20) && (status & 0x08)) trigger(0x01);
            return;
        case 0x18022:
            if ((tcr & 0x18) == 0x10) {             // Microdrive: a byte pair at a time
                if (txCount < 2) txBuf[txCount++] = v;
                if (txCount == 2) status |= 0x02;
            } else {                                // serial: SER1 to the WiFi modem (or the printer while it's off), SER2 to the printer
                if ((tcr & 0x18) == 0x00 && serial.enabled) serial.send(v);
                else printer.put(v);
                status |= 0x02;
                int baud = 19200 >> (tcr & 7);
                txBusy = CPU_CLOCK / baud * 11;
            }
            return;
        case 0x18063: mc = v; return;
    }
}

void Ql::write16(uint32_t a, uint16_t v) {
    write8(a, uint8_t(v >> 8));
    write8(a + 1, uint8_t(v));
}

// ------------------------------------------------------------------ ZX8302 and the IPC

void Ql::trigger(uint8_t line) { irq |= line; }

// The CPU sends the IPC a bit at a time: start, data and stop bits from the
// low nibble written to $18003, each clocked out by the IPC (COMCTL).
void Ql::transmitIpc() {
    switch (ipcState) {
        case 0: comdataToIpc = idr & 1; ipcBusy = true; ipcState = 1; break;
        case 1: comdataToIpc = (idr >> 1) & 1; ipcState = 2; break;
        default: comdataToIpc = (idr >> 2) & 1; ipcBusy = false; break;
    }
}

void Ql::comctl() {
    transmitIpc();
    comdataToCpu = comdataFromIpc;
}

uint8_t Ql::ipcBus() {
    uint8_t d = 0;
    for (int i = 0; i < 8; i++)
        if (keyLatch & (1 << i)) d |= keys[i];
    return d;
}

uint8_t Ql::ipcPort2In() {
    // P2.0 serial input (idle high), P2.6 reads low, P2.7 the link from the ZX8302.
    return uint8_t(0x3E | (rxLine() ? 1 : 0) | (comdataToIpc ? 0x80 : 0));
}

// Bytes from the modem go to the IPC as a real serial signal at the set baud
// rate: a start bit, eight data bits and two stop bits. A byte starts only
// while the IPC's receiver is armed for one (IOSTAT bit 3) and its handshake
// output lets the other side send (CTS for SER1, DTR for SER2, high), and
// its interrupt handler will take it (F0).
bool Ql::rxLine() {
    int baud = 19200 >> (tcr & 7);
    if (rxSending) {
        int64_t bit = (ipcTime - rxStart) * baud / 733333;
        if (bit == 0) return false;
        if (bit <= 8) return ((rxByte >> (bit - 1)) & 1) != 0;
        if (bit < 11) return true;
        rxSending = false;
    }
    if (serial.pending() && (ipc.ram[0x22] & 0x08) && (ipcP2 & 0x30) && (ipc.psw & 0x20)) {
        rxByte = serial.take();
        rxSending = true;
        rxStart = ipcTime;
        return false;
    }
    return true;
}

void Ql::ipcPort2Out(uint8_t v) {
    bool spk = (v & 2) != 0;
    if (spk != speaker) { audioAdvance(frameCyc); speaker = spk; }
    ipcP2 = v;
    comdataFromIpc = (v & 0x80) != 0;
}

int Ql::cpuLevel() const {
    // P2.2 drives IPL0 and IPL2, P2.3 IPL1 (wired with the ZX8302's interrupt).
    bool ipl02 = (ipcP2 & 4) != 0;
    bool ipl1 = (ipcP2 & 8) != 0 && irq == 0;
    return (ipl02 ? 0 : 5) | (ipl1 ? 0 : 2);
}

void Ql::setKey(int key, bool down) {
    if (key < 0 || key >= 64) return;
    if (down) keys[key >> 3] |= uint8_t(1 << (key & 7));
    else keys[key >> 3] &= uint8_t(~(1 << (key & 7)));
}

// ------------------------------------------------------------------ Microdrives

Ql::Mdv* Ql::selectedMdv() {
    for (auto& d : mdv) if (d.selected) return &d;
    return nullptr;
}

void Ql::gapLine(bool gap) {
    if (gap) {
        status |= 0x08;
        if (irqMask & 0x20) trigger(0x01);
    } else {
        status &= uint8_t(~0x08);
    }
}

void Ql::mdvControl(uint8_t v) {
    bool clkWas = (mdvCtrl & 2) != 0;
    mdvCtrl = v;
    if (v & 2) {
        // MDSELCK: the receiver looks for the preamble's FF FF again.
        status &= uint8_t(~0x04);
        syncState = SYNC_SEARCH;
    }
    if (!(v & 4)) { txCount = 0; status &= uint8_t(~0x02); }
    if (clkWas && !(v & 2)) {
        // A falling clock shifts the drive select along the chain: MDSELD into drive 1.
        for (int i = MDV_DRIVES - 1; i > 0; i--) mdv[i].selected = mdv[i - 1].selected;
        mdv[0].selected = (v & 1) != 0;
        Mdv* d = selectedMdv();
        if (d && !d->loaded) gapLine(true);
        else if (d) gapLevel = -1;
    }
}

uint16_t Ql::txPop() {
    uint16_t pair = 0;
    if (txCount == 2) {
        pair = uint16_t((txBuf[0] << 8) | txBuf[1]);
        txCount = 0;
        status &= uint8_t(~0x02);
    }
    return pair;
}

void Ql::mdvTick() {
    Mdv* d = selectedMdv();
    if (!d || !d->loaded) return;
    motorFrames = 25;
    int p = d->pos;
    if (mdvCtrl & 4) {                       // write (the erase head is just ahead)
        uint16_t pair = txPop();
        d->left[p] = uint8_t(pair >> 8); d->right[p] = uint8_t(pair); d->erased[p] = 0;
        d->dirty = true;
    } else if (mdvCtrl & 8) {                // erase only
        d->left[p] = d->right[p] = 0; d->erased[p] = 1;
        d->dirty = true;
    } else {
        int gap = d->erased[p];
        if (gap != gapLevel) { gapLevel = gap; gapLine(gap != 0); }
        if (!gap) {
            uint8_t l = d->left[p], r = d->right[p];
            if (syncState == SYNC_SEARCH) {
                if (l == 0xFF && r == 0xFF) syncState = SYNC_DELIVER;
            } else if (syncState == SYNC_DELIVER) {
                mdvData[0] = l; mdvData[1] = r;
                status |= 0x04;
            }
        }
    }
    if (++d->pos >= TAPE_PAIRS) d->pos = 0;
}

// QLAY image -> tape loop: each sector's header and data block, with the
// erased gaps the image doesn't store put back between them.
void Ql::Mdv::fromImage(const uint8_t* img) {
    std::fill(left.begin(), left.end(), 0);
    std::fill(right.begin(), right.end(), 0);
    std::fill(erased.begin(), erased.end(), 1);
    for (int s = 0; s < MDV_SECTORS; s++) {
        const uint8_t* sec = img + s * MDV_SECTOR;
        int at = s * PAIRS_SECTOR;
        if (sec[10] != 0xFF || sec[11] != 0xFF) continue;     // unformatted
        for (int i = 0; i < PAIRS_HEADER; i++, at++) { left[at] = sec[2 * i]; right[at] = sec[2 * i + 1]; erased[at] = 0; }
        at += PAIRS_BLOCK_GAP;
        if (sec[28 + 10] != 0xFF || sec[28 + 11] != 0xFF) continue;
        for (int i = 0; i < PAIRS_BLOCK; i++, at++) { left[at] = sec[28 + 2 * i]; right[at] = sec[28 + 2 * i + 1]; erased[at] = 0; }
    }
}

// Tape loop -> QLAY image. What the ROM wrote isn't at fixed places on the
// tape, so find the records the way the ROM does: by the gaps and preambles.
void Ql::Mdv::toImage(uint8_t* img) const {
    memset(img, 0, MDV_IMAGE);
    int origin = 0;
    for (int i = 0; i < TAPE_PAIRS; i++) if (erased[i]) { origin = i; break; }
    int slot = -1, nextSlot = 0;
    std::vector<uint8_t> orphan;
    auto fillData = [&](const uint8_t* hdr, const uint8_t* data, int sl) {
        uint8_t* sec = img + sl * MDV_SECTOR;
        sec[28 + 10] = 0xFF; sec[28 + 11] = 0xFF;
        memcpy(sec + 40, hdr, 4);
        sec[44 + 6] = 0xFF; sec[44 + 7] = 0xFF;
        memcpy(sec + 52, data, 514);
    };
    int t = 0;
    std::vector<uint8_t> flat;
    while (t < TAPE_PAIRS) {
        while (t < TAPE_PAIRS && erased[(origin + t) % TAPE_PAIRS]) t++;
        flat.clear();
        while (t < TAPE_PAIRS && !erased[(origin + t) % TAPE_PAIRS]) {
            int p = (origin + t) % TAPE_PAIRS;
            flat.push_back(left[p]); flat.push_back(right[p]);
            t++;
        }
        size_t p = 0;
        while (p + 2 < flat.size()) {
            if (!(flat[p] == 0x00 && flat[p + 1] == 0xFF && flat[p + 2] == 0xFF)) { p++; continue; }
            p += 3;
            if (p >= flat.size()) break;
            if (flat[p] == 0xFF) {                                  // sector header
                if (p + 16 > flat.size() || nextSlot >= MDV_SECTORS) break;
                slot = nextSlot++;
                uint8_t* sec = img + slot * MDV_SECTOR;
                sec[10] = 0xFF; sec[11] = 0xFF;
                memcpy(sec + 12, &flat[p], 16);
                p += 16;
            } else {                                                // data block
                if (p + 4 > flat.size()) break;
                const uint8_t* hdr = &flat[p];
                p += 4;
                size_t q = p;
                while (q + 1 < flat.size() && flat[q] == 0x00) q++;
                if (q + 1 < flat.size() && flat[q] == 0xFF && flat[q + 1] == 0xFF) {
                    q += 2;
                    if (q + 514 > flat.size()) break;
                    if (slot >= 0) fillData(hdr, &flat[q], slot);
                    else if (orphan.empty()) { orphan.assign(hdr, hdr + 4); orphan.insert(orphan.end(), &flat[q], &flat[q] + 514); }
                    p = q + 514;
                }
            }
            break;          // one record per run of tape
        }
    }
    if (!orphan.empty() && nextSlot > 0) fillData(orphan.data(), orphan.data() + 4, nextSlot - 1);
}

bool Ql::insertMdv(int drive, const uint8_t* data, size_t len, std::string& err) {
    if (drive < 0 || drive >= MDV_DRIVES) return false;
    if (len != size_t(MDV_IMAGE)) { err = "Not a QL Microdrive cartridge (.MDV in QLAY format, 174930 bytes)"; return false; }
    mdv[drive].fromImage(data);
    mdv[drive].loaded = true;
    mdv[drive].dirty = false;
    mdv[drive].pos = 0;
    return true;
}

std::vector<uint8_t> Ql::diskImage() {
    if (!mdv[0].loaded) return {};
    std::vector<uint8_t> img(MDV_IMAGE);
    mdv[0].toImage(img.data());
    return img;
}

void Ql::diskEject() {
    mdv[0].loaded = false;
    mdv[0].dirty = false;
    std::fill(mdv[0].erased.begin(), mdv[0].erased.end(), 1);
}

// ------------------------------------------------------------------ video

void Ql::render() {
    std::fill(fb, fb + W * H, 0xFF000000);
    if (mc & 2) return;                                   // display off
    const uint8_t* scr = &ram[(mc & 0x80) ? 0x8000 : 0];
    for (int y = 0; y < 256; y++) {
        uint32_t* o = fb + (y + BORDER_Y) * W + BORDER_X;
        const uint8_t* s = scr + y * 128;
        if (!(mc & 8)) {
            for (int w = 0; w < 64; w++) {
                uint8_t g = s[2 * w], r = s[2 * w + 1];
                for (int b = 7; b >= 0; b--) {
                    int c = (((g >> b) & 1) << 1) | ((r >> b) & 1);
                    static const int MODE4[4] = {0, 2, 4, 7};
                    *o++ = PALETTE[MODE4[c]];
                }
            }
        } else {
            // Eight colours, two bits a pixel (shown twice as wide); a flash bit
            // starts or stops flashing, in the colour of the pixel that has it.
            bool flashing = false;
            int flashColour = 0;
            for (int w = 0; w < 64; w++) {
                uint8_t hi = s[2 * w], lo = s[2 * w + 1];
                for (int px = 0; px < 4; px++) {
                    int green = (hi >> 7) & 1, fl = (hi >> 6) & 1, red = (lo >> 7) & 1, blue = (lo >> 6) & 1;
                    int c = (green << 2) | (red << 1) | blue;
                    if (flashing) c = flashColour;
                    if (fl && flash) { flashing = !flashing; flashColour = c; }
                    o[0] = o[1] = PALETTE[c];
                    o += 2;
                    hi = uint8_t(hi << 2); lo = uint8_t(lo << 2);
                }
            }
        }
    }
}

// ------------------------------------------------------------------ sound

void Ql::audioAdvance(int t) {
    static const double perSample = double(CPU_CLOCK) / SAMPLE_RATE;
    double dt = t - audioLastT;
    if (dt <= 0) return;
    audioLastT = t;
    float lv = speaker ? 1.0f : 0.0f;
    while (dt > 0) {
        double take = std::min(dt, perSample - audioPos);
        audioSum += lv * take;
        audioPos += take;
        dt -= take;
        if (audioPos >= perSample - 1e-9) {
            float x = float(audioSum / perSample);
            float y = x - dcIn + 0.995f * dcOut;
            dcIn = x; dcOut = y;
            if (audioCount < 2048) audioBuf[audioCount++] = int16_t(std::clamp(int(y * 9000.0f), -32768, 32767));
            audioSum = 0;
            audioPos -= perSample;
        }
    }
}

// ------------------------------------------------------------------ the frame

void Ql::advance(int c) {
    frameCyc += c;
    ipcAcc += int64_t(c) * UNITS_PER_CPU;
    while (ipcAcc >= UNITS_PER_IPC) {
        if (serial.enabled) ipc.setInt(!rxLine());   // the start bit's falling edge interrupts the IPC
        int n = ipc.step();
        ipcTime += n;
        ipcAcc -= int64_t(n) * UNITS_PER_IPC;
    }
    mdvAcc += c;
    while (mdvAcc >= MDV_PAIR_CYCLES) { mdvAcc -= MDV_PAIR_CYCLES; mdvTick(); }
    if (txBusy > 0 && (txBusy -= c) <= 0) { txBusy = 0; status &= uint8_t(~0x02); trigger(0x04); }
    rtcAcc += c;
    if (rtcAcc >= CPU_CLOCK) { rtcAcc -= CPU_CLOCK; rtc++; }
}

int Ql::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    audioCount = 0;
    // The start-up screen asks for F1 (monitor) or F2 (TV); a cartridge's BOOT then runs.
    // F1 is held until the prompt has certainly passed (the RAM test takes longer with more memory).
    if (autoF1 > 0) setKey(KEY_F1, --autoF1 > 0);
    trigger(0x08);                                   // frame interrupt
    while (frameCyc < FRAME_CYCLES) {
        cpu.setIpl(cpuLevel());
        int c = cpu.step();
        c += waitCycles;
        waitCycles = 0;
        advance(c);
    }
    frameCyc -= FRAME_CYCLES;
    audioAdvance(FRAME_CYCLES);
    audioLastT = 0;
    frames++;
    if (frames % 32 == 0) flash = !flash;
    if (motorFrames > 0) motorFrames--;
    render();
    memcpy(pixels, fb, sizeof fb);
    int n = std::min(audioCount, maxSamples);
    memcpy(audio, audioBuf, size_t(n) * sizeof(int16_t));
    return n;
}

// ------------------------------------------------------------------ files and options

bool Ql::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext != "mdv") { err = "Kilobyte can't open ." + ext + " files on the QL"; return false; }
    if (!insertMdv(0, data, len, err)) return false;
    if (autoStart) { reset(); autoF1 = model == MODEL_QL ? 300 : model == MODEL_MINERVA ? 600 : 900; }
    return true;
}

void Ql::setOption(int id, int value) {
    if (id == OPT_MODEL && (value == MODEL_QL || value == MODEL_EXPANDED || value == MODEL_MINERVA) && value != model) {
        model = value;
        powerOn();
    }
}

int Ql::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return mdv[0].loaded;
        case OPT_DISK_MODIFIED: return mdv[0].loaded && mdv[0].dirty;
        case OPT_DRIVE_BUSY: return motorFrames > 0;
        default: return 0;
    }
}

// ------------------------------------------------------------------ save states

std::vector<uint8_t> Ql::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_QL);
    w.u16(uint16_t(model));
    for (auto x : cpu.d) w.u32(x);
    for (auto x : cpu.a) w.u32(x);
    w.u32(cpu.usp); w.u32(cpu.ssp); w.u32(cpu.pc); w.u16(cpu.sr);
    w.u8(cpu.stopped);
    std::vector<uint8_t> is;
    ipc.save(is);
    w.bytes(is.data(), is.size());
    w.bytes(ram.data(), ram.size());
    w.u32(uint32_t(frameCyc)); w.u32(uint32_t(ipcAcc)); w.u32(uint32_t(mdvAcc)); w.u32(uint32_t(rtcAcc));
    w.u8(mc); w.u8(flash);
    w.u32(rtc); w.u8(status); w.u8(irq); w.u8(irqMask); w.u8(tcr); w.u32(uint32_t(txBusy));
    w.u8(idr); w.u8(uint8_t(ipcState)); w.u8(ipcBusy); w.u8(comdataToIpc); w.u8(comdataFromIpc); w.u8(comdataToCpu);
    w.u8(keyLatch); w.u8(ipcP2); w.u8(speaker);
    w.u8(mdvCtrl); w.u8(uint8_t(gapLevel + 1)); w.u8(uint8_t(syncState)); w.u8(mdvData[0]); w.u8(mdvData[1]);
    w.u8(txBuf[0]); w.u8(txBuf[1]); w.u8(uint8_t(txCount));
    for (auto& d : mdv) { w.u8(d.selected); w.u32(uint32_t(d.pos)); }
    return w.v;
}

bool Ql::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_QL) return false;
    int m = r.u16();
    if (m != MODEL_QL && m != MODEL_EXPANDED && m != MODEL_MINERVA) return false;
    size_t ramSize = (m == MODEL_QL ? 0x40000 : 0xC0000) - 0x20000;
    if (len < 7 + 16 * 4 + 14 + 1 + Mcs48::STATE_SIZE + ramSize) return false;
    if (m != model) { model = m; powerOn(); }
    for (auto& x : cpu.d) x = r.u32();
    for (auto& x : cpu.a) x = r.u32();
    cpu.usp = r.u32(); cpu.ssp = r.u32(); cpu.pc = r.u32(); cpu.sr = r.u16();
    cpu.stopped = r.u8();
    std::vector<uint8_t> is(Mcs48::STATE_SIZE);
    r.bytes(is.data(), is.size());
    ipc.load(is.data(), is.size());
    r.bytes(ram.data(), ram.size());
    frameCyc = int(r.u32()); ipcAcc = int32_t(r.u32()); mdvAcc = int(r.u32()); rtcAcc = int32_t(r.u32());
    mc = r.u8(); flash = r.u8();
    rtc = r.u32(); status = r.u8(); irq = r.u8(); irqMask = r.u8(); tcr = r.u8(); txBusy = int(r.u32());
    idr = r.u8(); ipcState = r.u8(); ipcBusy = r.u8(); comdataToIpc = r.u8(); comdataFromIpc = r.u8(); comdataToCpu = r.u8();
    keyLatch = r.u8(); ipcP2 = r.u8(); speaker = r.u8();
    mdvCtrl = r.u8(); gapLevel = int(r.u8()) - 1; syncState = r.u8(); mdvData[0] = r.u8(); mdvData[1] = r.u8();
    txBuf[0] = r.u8(); txBuf[1] = r.u8(); txCount = r.u8();
    for (auto& d : mdv) { d.selected = r.u8(); d.pos = int(r.u32() % TAPE_PAIRS); }
    waitCycles = 0; autoF1 = 0;
    return r.ok;
}
