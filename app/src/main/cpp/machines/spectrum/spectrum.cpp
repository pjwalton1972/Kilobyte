// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "spectrum.h"
#include <cstring>
#include <algorithm>
#include <climits>
#include <zlib.h>
#include <cctype>
#include <cstdio>

static const uint32_t PALETTE[16] = {
    0xFF000000, 0xFF0000D8, 0xFFD80000, 0xFFD800D8, 0xFF00D800, 0xFF00D8D8, 0xFFD8D800, 0xFFD8D8D8,
    0xFF000000, 0xFF0000FF, 0xFFFF0000, 0xFFFF00FF, 0xFF00FF00, 0xFF00FFFF, 0xFFFFFF00, 0xFFFFFFFF,
};

Spectrum::Spectrum(const uint8_t* roms, size_t romLen, Model m) : model(m), cpu(this) {
    zxPrinter.paper = &printer;
    memset(rom48, 0xFF, sizeof rom48);
    memset(rom128, 0xFF, sizeof rom128);
    memset(romP3, 0xFF, sizeof romP3);
    if (romLen >= 0x4000) memcpy(rom48, roms, 0x4000);
    if (romLen >= 0xC000) {
        memcpy(rom128[0], roms + 0x4000, 0x4000);
        memcpy(rom128[1], roms + 0x8000, 0x4000);
    } else {
        model = MODEL_48K;
    }
    if (romLen >= 0x1C000) { memcpy(romP3, roms + 0xC000, 0x10000); hasPlus3 = true; }
    memset(romP2, 0xFF, sizeof romP2);
    memset(romPent, 0xFF, sizeof romPent);
    memset(romTrdos, 0xFF, sizeof romTrdos);
    memset(noMem, 0xFF, sizeof noMem);
    if (romLen >= 0x24000) { memcpy(romP2, roms + 0x1C000, 0x8000); hasPlus2 = true; }
    if (romLen >= 0x30000) { memcpy(romPent, roms + 0x24000, 0x8000); memcpy(romTrdos, roms + 0x2C000, 0x4000); hasPentagon = true; }
    memset(romIf1, 0xFF, sizeof romIf1);
    if (romLen >= 0x32000) { memcpy(romIf1, roms + 0x30000, 0x2000); memcpy(romIf1 + 0x2000, roms + 0x30000, 0x2000); hasIf1 = true; }
    model = available(model);
    applyModel();
    reset();
}

Spectrum::Model Spectrum::available(Model m) const {
    if (m == MODEL_16K || m == MODEL_48K) return m;
    if (!(rom128[0][0] != 0xFF || rom128[0][1] != 0xFF)) return MODEL_48K;
    if ((m == MODEL_PLUS3 || m == MODEL_PLUS2A) && !hasPlus3) return MODEL_128K;
    if (m == MODEL_PLUS2 && !hasPlus2) return MODEL_128K;
    if (m == MODEL_PENTAGON && !hasPentagon) return MODEL_128K;
    return m;
}

void Spectrum::applyModel() {
    if (model == MODEL_PENTAGON) {
        frameT = 71680; lineT = 224; paperT = 17988; clockHz = 3500000;
    } else if (is128()) {
        frameT = 70908; lineT = 228; paperT = 14362; clockHz = 3546900;
    } else {
        frameT = 69888; lineT = 224; paperT = 14336; clockHz = 3500000;
    }
    tPerSample = double(clockHz) / SAMPLE_RATE;
    ay.setClock(clockHz / 2.0, SAMPLE_RATE);
}

void Spectrum::setModel(Model m) {
    model = available(m);
    applyModel();
    reset();
}

void Spectrum::reset() {
    cpu.reset();
    memset(ram, 0, sizeof ram);
    memset(keys, 0, sizeof keys);
    port7ffd = 0; port1ffd = 0;
    pagingLocked = false;
    fdc.reset();
    motorFrames = 0;
    beta.reset();
    if1.reset();
    if1Active = false;
    if1Present = hasIf1 && if1Model() && (if1.loaded(0) || serial.enabled);
    // A Pentagon with a disk in starts up in TR-DOS (with the 48K BASIC ROM selected).
    betaActive = model == MODEL_PENTAGON && beta.loaded();
    if (betaActive) port7ffd = 0x10;
    rzx.active = false;
    updatePaging();
    ay.reset();
    border = 7;
    earOut = false;
    cpu.t = 0;
    nextCell = 0;
    audioPos = audioSum = 0;
    audioLastT = 0;
    autoKeys.clear();
    tape.stop();
    tapeAutoStarted = false;
}

void Spectrum::updatePaging() {
    if (amstrad() && (port1ffd & 1)) {
        // +3 special (all-RAM) configurations.
        static const int MAP[4][4] = {{0, 1, 2, 3}, {4, 5, 6, 7}, {4, 5, 6, 3}, {4, 7, 6, 3}};
        for (int s = 0; s < 4; s++) { page[s] = ram[MAP[(port1ffd >> 1) & 3][s]]; pageWritable[s] = true; }
        return;
    }
    pageWritable[1] = pageWritable[2] = pageWritable[3] = true;
    if (amstrad()) {
        page[0] = romP3[romIndex()];
        page[3] = ram[port7ffd & 7];
    } else if (is128()) {
        page[0] = rom128Page((port7ffd >> 4) & 1);
        page[3] = ram[port7ffd & 7];
    } else {
        page[0] = rom48;
        page[3] = ram[0];
    }
    page[1] = ram[5];
    page[2] = ram[2];
    if (model == MODEL_16K) {
        page[2] = page[3] = noMem;
        pageWritable[2] = pageWritable[3] = false;
    }
    if (betaActive) page[0] = romTrdos;
    if (if1Active) page[0] = romIf1;
    pageWritable[0] = false;
}

bool Spectrum::rom48Paged() const {
    if (betaActive || if1Active) return false;
    if (amstrad()) return !(port1ffd & 1) && romIndex() == 3;
    return !is128() || (port7ffd & 0x10);
}

void Spectrum::betaPaging() {
    uint16_t pc = cpu.PC;
    if (!betaActive) {
        if ((pc & 0xFF00) == 0x3D00 && (port7ffd & 0x10)) { betaActive = true; updatePaging(); }
    } else if (pc >= 0x4000) {
        betaActive = false; updatePaging();
    }
}

std::vector<uint8_t> Spectrum::diskImage() {
    if (diskKind == 1) return if1.image(0);
    if (model == MODEL_PENTAGON && beta.loaded()) return beta.trd();
    Disk* d = fdc.drive(0);
    return d ? d->save() : std::vector<uint8_t>();
}

void Spectrum::setMouse(int dx, int dy, int buttons) {
    mouseX = uint8_t(mouseX + dx);
    mouseY = uint8_t(mouseY - dy);            // the Kempston mouse counts upwards
    mouseButtons = uint8_t(buttons);
}

void Spectrum::setOption(int id, int value) {
    if (id == OPT_FAST_LOAD) fastLoad = value != 0;
    else if (id == OPT_AUTO_TAPE) autoTape = value != 0;
    else if (id == OPT_MODEL) {
        Model m = value == 16 ? MODEL_16K : value == 48 ? MODEL_48K : value == 2 ? MODEL_PLUS2 : value == 4 ? MODEL_PLUS2A :
                  value == 3 ? MODEL_PLUS3 : value == 5 ? MODEL_PENTAGON : MODEL_128K;
        setModel(m);
    }
}

int Spectrum::getOption(int id) const {
    if (id == OPT_TAPE_MODIFIED) return tapeDirty ? 1 : 0;
    if (id == OPT_MODEL) return model;
    if (id == OPT_FAST_LOAD) return fastLoad;
    if (id == OPT_AUTO_TAPE) return autoTape;
    if (id == OPT_UI_MODE) return uiMode;
    if (diskKind == 1) {
        if (id == OPT_DISK_LOADED) return if1.loaded(0);
        if (id == OPT_DISK_MODIFIED) return if1.modified(0);
        if (id == OPT_DRIVE_BUSY) return motorFrames > 0;
    }
    if (model == MODEL_PENTAGON) {
        if (id == OPT_DISK_LOADED) return beta.loaded();
        if (id == OPT_DISK_MODIFIED) return beta.modified;
        if (id == OPT_DRIVE_BUSY) return motorFrames > 0;
    }
    if (id == OPT_DISK_LOADED) return const_cast<Fdc765&>(fdc).drive(0) != nullptr;
    if (id == OPT_DISK_MODIFIED) { Disk* d = const_cast<Fdc765&>(fdc).drive(0); return d && d->modified; }
    if (id == OPT_DRIVE_BUSY) return motorFrames > 0;
    return 0;
}

void Spectrum::setKey(int key, bool down) {
    if (key < 0 || key >= 40) return;
    int row = key / 5, bit = key % 5;
    if (down) keys[row] |= (1 << bit); else keys[row] &= ~(1 << bit);
}

void Spectrum::tapePlay(bool play) {
    if (play) tape.play(); else tape.stop();
    tapeAutoStarted = false;
}

// ---------------------------------------------------------------- bus

void Spectrum::write(uint16_t a, uint8_t v) {
    int slot = a >> 14;
    if (!pageWritable[slot]) return;
    uint16_t off = a & 0x3FFF;
    if (off < 0x1B00 && page[slot] == screenRam()) updateDisplay(cpu.t + 4);
    page[slot][off] = v;
}

uint8_t Spectrum::in(uint16_t port) {
    if (rzx.active) {
        // Playing back a recording: every port read comes from the file.
        size_t f = rzx.frame;
        if (f < rzx.inStart.size() && rzx.inPos < rzx.inCount[f]) return rzx.ins[rzx.inStart[f] + rzx.inPos++];
        return 0xFF;
    }
    if (betaActive) {
        if ((port & 0x83) == 0x03) return beta.in((port >> 5) & 3);   // 1F 3F 5F 7F
        if ((port & 0x83) == 0x83) return beta.in(4);                 // FF
    }
    if (if1Present && (port & 1) && (port & 0x18) != 0x18) {
        int which = (port >> 3) & 3;
        if (which == 2) {                     // &F7: bit 7 is RS232 data in (inverted), bit 0 the network
            if (!serial.enabled) return 0xFF;
            rsIf1 = true;
            return uint8_t(0x7F | (rsRxLine() ? 0 : 0x80));
        }
        return if1.in(which);
    }
    if (!(port & 1)) {                         // ULA
        feReads++;
        uint8_t hi = port >> 8, r = 0x1F;
        for (int row = 0; row < 8; row++)
            if (!(hi & (1 << row))) r &= ~keys[row];
        bool ear = tape.isPlaying() ? tape.level : earOut;
        return r | 0xA0 | (ear ? 0x40 : 0);
    }
    if (is128() && (port & 0xC002) == 0xC000) {
        // AY port A: with the WiFi modem on, DTR (bit 6) says ready and bit 7 is the received data.
        if (ay.selected() == 14 && (serial.enabled || model != MODEL_PENTAGON)) { rsIf1 = false; return uint8_t((ay.read() & 0x3F) | (rsRxLine() ? 0x80 : 0)); }
        return ay.read();
    }
    if ((port & 0xFF) == 0xFB) return zxPrinter.in();          // the ZX Printer
    if ((port & 0xFF) == 0x1F) return kempston;
    if ((port & 0xFF) == 0xDF) {
        // Kempston mouse: FADF buttons (active low: bit 0 right, bit 1 left), FBDF X, FFDF Y.
        if (!(port & 0x0100)) return uint8_t(0xFF & ~((mouseButtons & 1 ? 2 : 0) | (mouseButtons & 2 ? 1 : 0)));
        return (port & 0x0400) ? mouseY : mouseX;
    }
    if (amstrad()) {
        if (model == MODEL_PLUS3) {
            if ((port & 0xF002) == 0x2000) return fdc.readStatus();                 // 0x2FFD
            if ((port & 0xF002) == 0x3000) return fdc.readData();                   // 0x3FFD
        }
        if ((port & 0xF002) == 0x0000) return 0xFE;                                 // 0x0FFD: the printer isn't busy
        return 0xFF;                                                                // no floating bus
    }
    if (model == MODEL_PENTAGON) return 0xFF;
    // Floating bus: return whatever the ULA is fetching for the display.
    int off = cpu.t + 8 - paperT;
    if (off >= 0) {
        int line = off / lineT, pos = off % lineT;
        if (line < 192 && pos < 128) {
            int col = (pos / 8) * 2;
            const uint8_t* s = screenRam();
            uint16_t pix = ((line & 0xC0) << 5) | ((line & 7) << 8) | ((line & 0x38) << 2);
            uint16_t att = 0x1800 + (line >> 3) * 32;
            switch (pos & 7) {
                case 0: return s[pix + col];
                case 1: return s[att + col];
                case 2: return s[pix + col + 1];
                case 3: return s[att + col + 1];
            }
        }
    }
    return 0xFF;
}

void Spectrum::out(uint16_t port, uint8_t v) {
    int t = cpu.t + 8;
    if (betaActive) {
        if ((port & 0x83) == 0x03) { beta.out((port >> 5) & 3, v); return; }
        if ((port & 0x83) == 0x83) { beta.out(4, v); return; }
    }
    if ((port & 0xFF) == 0xFB) zxPrinter.out(v);              // the ZX Printer
    if (if1Present && (port & 1) && (port & 0x18) != 0x18) {
        int which = (port >> 3) & 3;
        if (which == 2) {                     // &F7: bit 0 is RS232 data out (inverted) with COMMS DATA set
            if (serial.enabled && if1.rs232Selected()) { rsIf1 = true; rsTxWrite(!(v & 1), t); }
            return;
        }
        if1.out(which, v);
        // COMMS DATA off: the RS232 output stops driving; a level change just
        // before it (the ROM leaves the network line high) isn't a start bit.
        if (which == 1 && serial.enabled && rsIf1 && !if1.rs232Selected()) {
            rsTxAdvance(rsNow(t));
            if (rsTxBit >= 0 && rsNow(t) - rsTxStart < rsBitT()) rsTxBit = -1;
            rsTxLevel = true;
        }
        return;
    }
    if (!(port & 1)) {
        updateDisplay(t);
        audioAdvance(t);
        border = v & 7;
        earOut = v & 0x10;
    }
    if (!is128()) return;
    if (amstrad()) {
        // the printer port: 0x0FFD the data, 0x1FFD bit 4 the strobe (even with the paging locked)
        if ((port & 0xF002) == 0x0000) lptData = v;
        if ((port & 0xF002) == 0x1000) {
            if ((lptStrobe & 0x10) && !(v & 0x10)) printer.put(lptData);
            lptStrobe = v;
        }
        if ((port & 0xC002) == 0x4000 && !pagingLocked) {                          // 0x7FFD
            updateDisplay(t);
            port7ffd = v;
            pagingLocked = v & 0x20;
            updatePaging();
        } else if ((port & 0xF002) == 0x1000 && !pagingLocked) {                   // 0x1FFD
            updateDisplay(t);
            port1ffd = v;
            if (model == MODEL_PLUS3) {
                fdc.setMotor(v & 8);
                if (v & 8) motorFrames = 25;
            }
            updatePaging();
        } else if ((port & 0xF002) == 0x3000 && model == MODEL_PLUS3) {           // 0x3FFD
            fdc.writeData(v);
        }
    } else if ((port & 0x8002) == 0 && !pagingLocked) {   // 0x7FFD memory paging
        updateDisplay(t);
        port7ffd = v;
        pagingLocked = v & 0x20;
        updatePaging();
    }
    if ((port & 0xC002) == 0xC000) ay.select(v);           // 0xFFFD register select
    else if ((port & 0xC002) == 0x8000) {                  // 0xBFFD register write
        audioAdvance(t);
        if (ay.selected() == 14 && (serial.enabled || model != MODEL_PENTAGON)) { rsIf1 = false; rsTxWrite((v & 0x08) != 0, t); }
        ay.write(v);
    }
}

// ---------------------------------------------------------------- saving to tape

// ROM SA-BYTES ($04C2): A = flag, IX = start, DE = length. The block goes on
// the end of the tape (as a real recorder would leave it), and the ROM carries
// on as if it had saved it.
void Spectrum::trapSave() {
    std::vector<uint8_t> block;
    block.push_back(cpu.A);
    uint8_t sum = cpu.A;
    for (int i = 0; i < cpu.DE; i++) { uint8_t b = read(uint16_t(cpu.IX + i)); block.push_back(b); sum ^= b; }
    block.push_back(sum);
    if (tapeRawExt.empty()) { tapeRaw.clear(); tapeRawExt = "tap"; }
    if (tapeRawExt == "tzx") {
        // a standard speed data block: ID 10, a second's pause after it
        tapeRaw.push_back(0x10);
        tapeRaw.push_back(0xE8); tapeRaw.push_back(0x03);
    }
    tapeRaw.push_back(uint8_t(block.size())); tapeRaw.push_back(uint8_t(block.size() >> 8));
    tapeRaw.insert(tapeRaw.end(), block.begin(), block.end());
    tapeDirty = true;
    std::string err;
    bool ok = tapeRawExt == "tap" ? tape.loadTAP(tapeRaw.data(), tapeRaw.size(), err) : tape.loadTZX(tapeRaw.data(), tapeRaw.size(), err);
    if (ok) tape.setPosition(SIZE_MAX);                   // the tape is now at its end
    // As SA/LD-RET, without its BREAK check (the key that started the SAVE may
    // still be down): the border back, interrupts on, return with carry set.
    out(0xFE, uint8_t((read(0x5C48) & 0x38) >> 3));
    cpu.iff1 = cpu.iff2 = true;
    cpu.F |= 0x01;
    cpu.PC = uint16_t(read(cpu.SP) | (read(uint16_t(cpu.SP + 1)) << 8));
    cpu.SP = uint16_t(cpu.SP + 2);
}

// ---------------------------------------------------------------- RS232 on AY port A (WiFi modem)

// The 128's ROM sends and receives a bit at a time at the speed FORMAT "p" set
// (the BAUD system variable, 23391, sets the length of the ROM's bit loop).
int Spectrum::rsBitT() const {
    if (rsIf1) {
        // Interface 1: its bit loop is 26 T-states a count, BAUD (23747) = 3500000 / (26 x baud) - 2.
        int b = ram[5][0x1CC3] | (ram[5][0x1CC4] << 8);
        if (b <= 0 || b > 20000) b = 12;
        return 26 * (b + 2);
    }
    // The ROM's bit loop takes 26 T-states a count plus 32 of overhead: 370 for 9600 (BAUD = 11).
    int b = ram[5][0x1B5F] | (ram[5][0x1B60] << 8);   // BAUD (23391)
    if (b < 0 || b > 20000) b = 11;
    return 26 * (b + 2) + 32;
}

int64_t Spectrum::rsNow(int t) const { return int64_t(frameCount) * frameT + t; }

// Transmit: data on bit 3, a start bit (0), eight bits LSB first, a stop bit (1).
void Spectrum::rsTxWrite(bool level, int t) {
    int64_t now = rsNow(t);
    rsTxAdvance(now);
    if (level == rsTxLevel) return;
    rsTxLevel = level;
    if (!level && rsTxBit < 0) { rsTxBit = 0; rsTxStart = now; rsTxByte = 0; }   // start bit
}

void Spectrum::rsTxAdvance(int64_t now) {
    if (rsTxBit < 0) return;
    int bitT = rsBitT();
    // Sample the line in the middle of each bit up to `now`.
    while (rsTxBit >= 0) {
        int64_t at = rsTxStart + int64_t(rsTxBit) * bitT + bitT / 2;
        if (at > now) break;
        if (rsTxBit >= 1 && rsTxBit <= 8 && rsTxLevel) rsTxByte |= uint8_t(1 << (rsTxBit - 1));
        if (rsTxBit == 9) {
            // (with the modem off, the 128's RS232 port has the printer on it: LPRINT and LLIST)
            if (rsTxLevel) { if (serial.enabled) serial.send(rsTxByte); else if (!rsIf1) printer.put(rsTxByte); }
            rsTxBit = -1;
            break;
        }
        rsTxBit++;
    }
}

// Receive: a byte from the modem goes out as a waveform on bit 7 while the ROM
// (or a terminal program) is reading port A.
bool Spectrum::rsRxLine() {
    int64_t now = rsNow(cpu.t);
    int bitT = rsBitT();
    if (rsRxActive) {
        int64_t bit = (now - rsRxStart) / bitT;
        if (bit == 0) return false;
        if (bit <= 8) return ((rsRxByte >> (bit - 1)) & 1) != 0;
        if (bit < 10) return true;
        rsRxActive = false;
    }
    // Start a byte when the reader asks with CTS (bit 2 low) asserted.
    if (serial.pending() && (rsIf1 ? if1.cts : !(ay.regs[14] & 0x04))) {
        rsRxByte = serial.take();
        rsRxActive = true;
        rsRxStart = now;
        return true;               // the start bit begins just after this read
    }
    return true;
}

// ---------------------------------------------------------------- video

void Spectrum::renderCell(int cell) {
    int row = cell / 40, col = cell % 40;
    uint32_t* o = fb + row * W + col * 8;
    if (row < 24 || row >= 216 || col < 4 || col >= 36) {
        uint32_t c = PALETTE[border];
        for (int i = 0; i < 8; i++) o[i] = c;
        return;
    }
    int y = row - 24, x = col - 4;
    const uint8_t* s = screenRam();
    uint8_t pix = s[((y & 0xC0) << 5) | ((y & 7) << 8) | ((y & 0x38) << 2) | x];
    uint8_t att = s[0x1800 + (y >> 3) * 32 + x];
    int bright = (att & 0x40) ? 8 : 0;
    uint32_t ink = PALETTE[(att & 7) | bright], paper = PALETTE[((att >> 3) & 7) | bright];
    if ((att & 0x80) && (frameCount & 16)) std::swap(ink, paper);
    for (int i = 0; i < 8; i++) o[i] = (pix & (0x80 >> i)) ? ink : paper;
}

int Spectrum::cellT(int cell) const {
    int row = cell / 40, col = cell % 40;
    return paperT + (row - 24) * lineT + (col - 4) * 4;
}

void Spectrum::updateDisplay(int t) {
    while (nextCell < 40 * H && cellT(nextCell) <= t) renderCell(nextCell++);
}

// ---------------------------------------------------------------- audio

float Spectrum::beeperLevel() const {
    float l = earOut ? 1.0f : 0.0f;
    if (tape.isPlaying() && tape.level) l += 0.25f;
    return l;
}

void Spectrum::audioAdvance(int t) {
    double dt = t - audioLastT;
    if (dt <= 0) return;
    audioLastT = t;
    float lv = beeperLevel();
    while (dt > 0) {
        double take = std::min(dt, tPerSample - audioPos);
        audioSum += lv * take;
        audioPos += take;
        dt -= take;
        if (audioPos >= tPerSample - 1e-9) {
            float x = float(audioSum / tPerSample);
            if (is128()) x += ay.sample() * 1.1f;
            // DC blocker so silence sits at zero.
            float y = x - dcPrevIn + 0.995f * dcPrevOut;
            dcPrevIn = x; dcPrevOut = y;
            int s = int(y * 12000.0f);
            if (audioCount < 2048) audioBuf[audioCount++] = (int16_t)std::max(-32768, std::min(32767, s));
            audioSum = 0;
            audioPos -= tPerSample;
        }
    }
}

// ---------------------------------------------------------------- frame loop

void Spectrum::advanceTape(int dt) {
    // Tape timings are in 3.5 MHz T-states; the 128K runs slightly faster.
    int64_t num = tapeFrac + int64_t(dt) * 3500000;
    int adv = int(num / clockHz);
    tapeFrac = num % clockHz;
    bool before = tape.level;
    tape.advance(adv);
    if (tape.level != before) audioAdvance(cpu.t);
}

int Spectrum::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    // With the WiFi modem on, the Interface 1 is plugged in for its RS232 port.
    if (serial.enabled && hasIf1 && if1Model()) if1Present = true;
    for (auto it = autoKeys.begin(); it != autoKeys.end();) {
        if (it->frame <= frameCount) { setKey(it->key, it->down); it = autoKeys.erase(it); }
        else ++it;
    }
    nextCell = 0;
    audioCount = 0;
    feReads = 0;
    romSteps = allSteps = 0;
    const int iLen = intLen();
    const bool pentagon = model == MODEL_PENTAGON;

    if (rzx.active) {
        runRzxFrame();
    } else {
        while (cpu.t < frameT) {
            int t0 = cpu.t;
            if (t0 < iLen && cpu.iff1 && !cpu.eiDelay) {
                cpu.interrupt();
            } else {
                if (pentagon) betaPaging();
                bool if1Unpage = false;
                if (if1Present) {
                    // The shadow ROM pages in on fetching $0008 or $1708, and out after fetching $0700.
                    if (!if1Active && (cpu.PC == 0x0008 || cpu.PC == 0x1708)) { if1Active = true; updatePaging(); }
                    if1Unpage = if1Active && cpu.PC == 0x0700;
                }
                if (cpu.PC == 0x04C2 && rom48Paged()) { trapSave(); continue; }   // ROM SA-BYTES
                if (cpu.PC == 0x0556 && tape.loaded() && rom48Paged()) {   // ROM LD-BYTES
                    if (fastLoad && trapLoad()) continue;
                    if (autoTape && !tape.isPlaying() && !tape.atEnd()) { tape.play(); tapeAutoStarted = true; }
                }
                if (cpu.PC < 0x4000) romSteps++;
                allSteps++;
                cpu.step();
                if (if1Unpage) { if1Active = false; updatePaging(); }
            }
            if (pentagon) beta.tick(cpu.t - t0);
            if (tape.isPlaying()) advanceTape(cpu.t - t0);
        }
    }
    updateDisplay(INT_MAX);
    audioAdvance(std::max(frameT, int(cpu.t)));
    if (serial.enabled) rsTxAdvance(rsNow(cpu.t));
    cpu.t = std::max(0, int(cpu.t) - frameT);
    if (rzx.active) {
        // The interrupt that ends the recorded frame; then on to the next.
        cpu.t = 0;
        if (cpu.iff1 && !cpu.eiDelay) cpu.interrupt();
        if (++rzx.frame >= rzx.fetches.size()) rzx.active = false;
    }
    audioLastT = 0;
    frameCount++;
    // The 128K menu and BASIC editor live in ROM 0: if that's where the CPU
    // spends its time, the user is in the menu rather than a game.
    uiMode = is128() && !betaActive && (amstrad() ? romIndex() == 0 && !(port1ffd & 1) : !(port7ffd & 0x10)) &&
             !tape.isPlaying() && romSteps * 2 > allSteps;
    if (fdc.motorOn() || (pentagon && beta.busy()) || (if1Present && if1.motorOn())) motorFrames = 25; else if (motorFrames > 0) motorFrames--;

    // Automatic tape motor: start when a loader hammers the ULA port, stop
    // when it has been quiet for two seconds.
    if (autoTape && tape.loaded()) {
        if (!tape.isPlaying() && !tape.atEnd() && feReads > 3000) { tape.play(); tapeAutoStarted = true; quietFrames = 0; }
        if (tape.isPlaying() && tapeAutoStarted) {
            quietFrames = (feReads < 200) ? quietFrames + 1 : 0;
            if (quietFrames > 100) { tape.stop(); tapeAutoStarted = false; }
        }
    }

    memcpy(pixels, fb, sizeof fb);
    int n = std::min(audioCount, maxSamples);
    memcpy(audio, audioBuf, n * sizeof(int16_t));
    return n;
}

// One frame of an .RZX recording: run until the recorded number of opcode
// fetches, then the frame's interrupt. When the recording ends, the machine
// carries on live.
void Spectrum::runRzxFrame() {
    const bool pentagon = model == MODEL_PENTAGON;
    uint32_t target = rzx.fetches[rzx.frame];
    cpu.m1Count = 0;
    rzx.inPos = 0;
    int guard = 0;
    while (cpu.m1Count < target && guard++ < 2000000) {
        int t0 = cpu.t;
        if (pentagon) betaPaging();
        cpu.step();
        if (pentagon) beta.tick(cpu.t - t0);
    }
}

// Instant load of a standard ROM tape block (CPU is at LD-BYTES).
bool Spectrum::trapLoad() {
    const Tape::Block* b = tape.currentStandardBlock();
    if (!b) return false;
    const std::vector<uint8_t>& d = b->data;
    bool verify = !(cpu.F & 0x01);
    bool ok = false;
    uint16_t want = cpu.DE;
    size_t avail = d.size() - 2;        // minus flag and checksum
    size_t n = 0;
    if (d[0] == cpu.A) {
        uint8_t parity = d[0];
        n = std::min<size_t>(want, avail);
        ok = true;
        for (size_t i = 0; i < n; i++) {
            uint8_t v = d[1 + i];
            parity ^= v;
            uint16_t a = cpu.IX + i;
            if (verify) { if (read(a) != v) ok = false; }
            else write(a, v);
        }
        if (n < want) ok = false;
        else if (1 + n < d.size()) ok = ok && ((parity ^ d[1 + n]) == 0);
    }
    cpu.IX += n;
    cpu.DE -= n;
    cpu.F = ok ? (cpu.F | 0x01) : (cpu.F & ~0x01);
    cpu.PC = read(cpu.SP) | (read(uint16_t(cpu.SP + 1)) << 8);   // RET
    cpu.SP += 2;
    tape.skipPast(b);
    tape.stop();
    tapeAutoStarted = false;
    return true;
}

void Spectrum::queueLoadCommand() {
    uint32_t f = frameCount;
    if (betaActive) {
        // TR-DOS: RUN (the R key) then ENTER runs the disk's "boot" program.
        f += 100;
        autoKeys = { {f, 13, true}, {f + 4, 13, false}, {f + 12, KEY_ENTER, true}, {f + 16, KEY_ENTER, false} };
        return;
    }
    if (is128()) {
        // The 128K / +3 menu opens with "(Tape) Loader" selected: just press ENTER.
        f += 70;
        autoKeys = { {f, KEY_ENTER, true}, {f + 4, KEY_ENTER, false} };
        return;
    }
    // 48K: LOAD "" + ENTER, typed once the ROM has finished booting.
    f += 110;
    const int J = 33, P = 25;
    autoKeys = {
        {f, J, true}, {f + 4, J, false},
        {f + 10, KEY_SYM, true}, {f + 12, P, true}, {f + 16, P, false},
        {f + 28, P, true}, {f + 32, P, false}, {f + 34, KEY_SYM, false},
        {f + 40, KEY_ENTER, true}, {f + 44, KEY_ENTER, false},
    };
}

// ---------------------------------------------------------------- files

bool Spectrum::driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    if (d == 0) return load(data, len, ext, false, err);
    if (d != 1) { err = "The +3 has two drives"; return false; }
    if (ext != "dsk") { err = "Not a +3 disk: ." + ext; return false; }
    auto k = std::make_unique<Disk>();
    if (!k->load(data, len, err)) return false;
    fdc.insert(1, std::move(k));
    return true;
}

bool Spectrum::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "tap" || ext == "tzx" || ext == "pzx" || ext == "csw") {
        bool ok = ext == "tap" ? tape.loadTAP(data, len, err) : ext == "tzx" ? tape.loadTZX(data, len, err) :
                  ext == "pzx" ? tape.loadPZX(data, len, err) : tape.loadCSW(data, len, err);
        if (!ok) return false;
        // SAVEs go on the end of a .TAP or .TZX; with other tapes they start a new .TAP
        if (ext == "tap" || ext == "tzx") { tapeRaw.assign(data, data + len); tapeRawExt = ext; }
        else { tapeRaw.clear(); tapeRawExt.clear(); }
        tapeDirty = false;
        if (autoStart) {
            reset();
            if (betaActive) { betaActive = false; port7ffd = 0; updatePaging(); }   // the tape, not TR-DOS
            queueLoadCommand();
        }
        return true;
    }
    if (ext == "dsk") {
        diskKind = 0;
        if (!hasPlus3) { err = "The Spectrum +3 ROMs are missing"; return false; }
        auto d = std::make_unique<Disk>();
        if (!d->load(data, len, err)) return false;
        if (autoStart && model != MODEL_PLUS3) { model = MODEL_PLUS3; applyModel(); }
        fdc.insert(0, std::move(d));
        // The +3 Loader boots the disk in drive A.
        if (autoStart) { reset(); queueLoadCommand(); }
        return true;
    }
    if (ext == "trd" || ext == "scl") {
        diskKind = 0;
        if (!hasPentagon) { err = "The Pentagon and TR-DOS ROMs are missing"; return false; }
        if (!beta.insert(data, len, ext == "scl", err)) return false;
        if (autoStart) {
            if (model != MODEL_PENTAGON) { model = MODEL_PENTAGON; applyModel(); }
            reset();                  // boots TR-DOS
            queueLoadCommand();
        }
        return true;
    }
    if (ext == "mdr") {
        if (!hasIf1) { err = "The Interface 1 ROM is missing"; return false; }
        if (!if1.insert(0, data, len, err)) return false;
        diskKind = 1;
        if (autoStart) {
            // Microdrive BASIC needs the 48K BASIC: RUN on its own loads "run" from Microdrive 1.
            if (model != MODEL_16K && model != MODEL_48K) { model = MODEL_48K; applyModel(); }
            if1Present = true;
            reset();
            uint32_t f = frameCount + 110;
            autoKeys = { {f, 13, true}, {f + 4, 13, false}, {f + 12, KEY_ENTER, true}, {f + 16, KEY_ENTER, false} };
        } else if (if1Model()) {
            if1Present = true;
        }
        return true;
    }
    if (ext == "sna") return loadSNA(data, len, err);
    if (ext == "z80") return loadZ80(data, len, err);
    if (ext == "szx") return loadSZX(data, len, err);
    if (ext == "rzx") return loadRZX(data, len, err);
    err = "Unsupported file type: ." + ext;
    return false;
}

static const size_t IF1_STATE = 2 + Interface1::DRIVES * 12;

static inline uint16_t le16(const uint8_t* p) { return p[0] | (p[1] << 8); }

bool Spectrum::loadSNA(const uint8_t* h, size_t len, std::string& err) {
    bool is128 = (len == 131103 || len == 147487);
    if (len != 49179 && !is128) { err = "Not a valid .SNA snapshot"; return false; }
    setModel(is128 ? MODEL_128K : MODEL_48K);
    betaActive = false;
    cpu.I = h[0];
    cpu.HL_ = le16(h + 1); cpu.DE_ = le16(h + 3); cpu.BC_ = le16(h + 5);
    cpu.F_ = h[7]; cpu.A_ = h[8];
    cpu.HL = le16(h + 9); cpu.DE = le16(h + 11); cpu.BC = le16(h + 13);
    cpu.IY = le16(h + 15); cpu.IX = le16(h + 17);
    cpu.iff1 = cpu.iff2 = (h[19] & 4) != 0;
    cpu.R = h[20]; cpu.F = h[21]; cpu.A = h[22];
    cpu.SP = le16(h + 23); cpu.im = h[25] & 3; border = h[26] & 7;
    const uint8_t* p = h + 27;
    if (!is128) {
        memcpy(ram[5], p, 0x4000); memcpy(ram[2], p + 0x4000, 0x4000); memcpy(ram[0], p + 0x8000, 0x4000);
        cpu.PC = read(cpu.SP) | (read(uint16_t(cpu.SP + 1)) << 8);
        cpu.SP += 2;
        return true;
    }
    const uint8_t* tail = h + 27 + 0xC000;
    port7ffd = tail[2];
    pagingLocked = port7ffd & 0x20;
    int top = port7ffd & 7;
    memcpy(ram[5], p, 0x4000); memcpy(ram[2], p + 0x4000, 0x4000); memcpy(ram[top], p + 0x8000, 0x4000);
    cpu.PC = le16(tail);
    const uint8_t* rest = tail + 4;
    const uint8_t* end = h + len;
    for (int b = 0; b < 8; b++) {
        if (b == 2 || b == 5 || b == top) continue;
        if (rest + 0x4000 > end) break;
        memcpy(ram[b], rest, 0x4000);
        rest += 0x4000;
    }
    updatePaging();
    return true;
}

static bool z80Decompress(const uint8_t* s, size_t slen, uint8_t* d, size_t dlen) {
    size_t i = 0, o = 0;
    while (i < slen && o < dlen) {
        if (i + 3 < slen && s[i] == 0xED && s[i + 1] == 0xED) {
            int n = s[i + 2]; uint8_t v = s[i + 3];
            for (int k = 0; k < n && o < dlen; k++) d[o++] = v;
            i += 4;
        } else {
            d[o++] = s[i++];
        }
    }
    return o == dlen;
}

bool Spectrum::loadZ80(const uint8_t* h, size_t len, std::string& err) {
    if (len < 30) { err = "Not a .Z80 file"; return false; }
    uint8_t b12 = h[12] == 255 ? 1 : h[12];
    uint16_t pc = le16(h + 6);
    bool is128 = false;
    Model target = MODEL_48K;
    uint8_t p7ffd = 0, p1ffd = 0;
    std::vector<uint8_t> banks(8 * 0x4000, 0);
    auto bank = [&](int b) { return banks.data() + b * 0x4000; };

    if (pc != 0) {                                   // version 1: 48K only
        std::vector<uint8_t> flat(0xC000, 0);
        if (b12 & 0x20) z80Decompress(h + 30, len - 30, flat.data(), 0xC000);
        else if (len >= 30 + 0xC000) memcpy(flat.data(), h + 30, 0xC000);
        else { err = "Truncated .Z80 file"; return false; }
        memcpy(bank(5), flat.data(), 0x4000);
        memcpy(bank(2), flat.data() + 0x4000, 0x4000);
        memcpy(bank(0), flat.data() + 0x8000, 0x4000);
    } else {
        if (len < 38) { err = "Truncated .Z80 file"; return false; }
        int ext = le16(h + 30);
        pc = le16(h + 32);
        int hw = h[34];
        bool v2 = ext == 23;
        const char* unsupported = "This snapshot is for a machine that isn't supported yet";
        if (v2) {
            if (hw == 0 || hw == 1) target = MODEL_48K;
            else if (hw == 3 || hw == 4) target = MODEL_128K;
            else { err = unsupported; return false; }
        } else {
            if (hw == 0 || hw == 1 || hw == 3) target = MODEL_48K;
            else if (hw == 4 || hw == 5 || hw == 6) target = MODEL_128K;
            else if (hw == 7 || hw == 8) target = MODEL_PLUS3;
            else if (hw == 9) target = MODEL_PENTAGON;
            else if (hw == 12) target = MODEL_PLUS2;
            else if (hw == 13) target = MODEL_PLUS2A;
            else { err = unsupported; return false; }
            if (ext >= 55 && (target == MODEL_PLUS3 || target == MODEL_PLUS2A)) p1ffd = h[86];
        }
        if (h[37] & 0x80) {                          // "modify hardware"
            if (target == MODEL_48K) target = MODEL_16K;
            else if (target == MODEL_128K) target = MODEL_PLUS2;
            else if (target == MODEL_PLUS3) target = MODEL_PLUS2A;
        }
        if ((target == MODEL_PLUS3 || target == MODEL_PLUS2A) && !hasPlus3) { err = "The Spectrum +3 ROMs are missing"; return false; }
        if (target == MODEL_PENTAGON && !hasPentagon) { err = "The Pentagon ROMs are missing"; return false; }
        is128 = target != MODEL_48K && target != MODEL_16K;
        p7ffd = h[35];
        size_t p = 32 + ext;
        while (p + 3 <= len) {
            uint16_t blen = le16(h + p); uint8_t pg = h[p + 2];
            p += 3;
            size_t srcLen = (blen == 0xFFFF) ? 16384 : blen;
            if (p + srcLen > len) { err = "Truncated .Z80 file"; return false; }
            int b = -1;
            if (is128) { if (pg >= 3 && pg <= 10) b = pg - 3; }
            else b = pg == 8 ? 5 : pg == 4 ? 2 : pg == 5 ? 0 : -1;
            if (b >= 0) {
                if (blen == 0xFFFF) memcpy(bank(b), h + p, 16384);
                else z80Decompress(h + p, srcLen, bank(b), 16384);
            }
            p += srcLen;
        }
    }
    setModel(target);
    betaActive = false;
    cpu.A = h[0]; cpu.F = h[1]; cpu.BC = le16(h + 2); cpu.HL = le16(h + 4);
    cpu.PC = pc; cpu.SP = le16(h + 8); cpu.I = h[10];
    cpu.R = (h[11] & 0x7F) | ((b12 & 1) << 7);
    border = (b12 >> 1) & 7;
    cpu.DE = le16(h + 13); cpu.BC_ = le16(h + 15); cpu.DE_ = le16(h + 17); cpu.HL_ = le16(h + 19);
    cpu.A_ = h[21]; cpu.F_ = h[22]; cpu.IY = le16(h + 23); cpu.IX = le16(h + 25);
    cpu.iff1 = h[27] != 0; cpu.iff2 = h[28] != 0; cpu.im = h[29] & 3;
    for (int b = 0; b < 8; b++) memcpy(ram[b], bank(b), 0x4000);
    if (is128) {
        port7ffd = p7ffd;
        port1ffd = p1ffd;
        pagingLocked = p7ffd & 0x20;
        updatePaging();
        if (len >= 55) {
            for (int r = 0; r < 16; r++) ay.writeReg(r, h[39 + r]);
            ay.select(h[38]);
        }
    }
    return true;
}

static bool unzlib(const uint8_t* src, size_t n, uint8_t* dst, size_t want) {
    uLongf out = uLongf(want);
    return uncompress(dst, &out, src, uLong(n)) == Z_OK && out == want;
}

static bool unzlibAny(const uint8_t* src, size_t n, std::vector<uint8_t>& out) {
    z_stream zs{};
    if (inflateInit(&zs) != Z_OK) return false;
    zs.next_in = const_cast<Bytef*>(src);
    zs.avail_in = uInt(n);
    uint8_t buf[65536];
    int r;
    do {
        zs.next_out = buf; zs.avail_out = sizeof buf;
        r = inflate(&zs, Z_NO_FLUSH);
        if (r != Z_OK && r != Z_STREAM_END) break;
        out.insert(out.end(), buf, buf + (sizeof buf - zs.avail_out));
    } while (r != Z_STREAM_END && out.size() < (32u << 20));
    inflateEnd(&zs);
    return r == Z_STREAM_END;
}

static inline uint32_t le32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }

// .SZX (zx-state, used by Spectaculator, Fuse and others).
bool Spectrum::loadSZX(const uint8_t* d, size_t len, std::string& err) {
    if (len < 8 || memcmp(d, "ZXST", 4) != 0) { err = "Not an SZX snapshot"; return false; }
    Model target;
    switch (d[6]) {
        case 0: target = MODEL_16K; break;
        case 1: case 15: target = MODEL_48K; break;
        case 2: target = MODEL_128K; break;
        case 3: target = MODEL_PLUS2; break;
        case 4: case 16: target = MODEL_PLUS2A; break;
        case 5: case 6: target = MODEL_PLUS3; break;
        case 7: target = MODEL_PENTAGON; break;
        default: err = "This snapshot is for a machine that isn't supported yet"; return false;
    }
    if (available(target) != target) { err = "The ROMs for this snapshot's Spectrum are missing"; return false; }
    // Find the chunks first, so a damaged file leaves the machine alone.
    const uint8_t* regs = nullptr; const uint8_t* spcr = nullptr; const uint8_t* ayc = nullptr;
    struct Page { int n; const uint8_t* p; size_t len; bool z; };
    std::vector<Page> pages;
    size_t p = 8;
    while (p + 8 <= len) {
        const uint8_t* id = d + p;
        uint32_t sz = le32(d + p + 4);
        p += 8;
        if (p + sz > len) break;
        const uint8_t* c = d + p;
        if (!memcmp(id, "Z80R", 4) && sz >= 37) regs = c;
        else if (!memcmp(id, "SPCR", 4) && sz >= 4) spcr = c;
        else if (!memcmp(id, "AY\0\0", 4) && sz >= 18) ayc = c;
        else if (!memcmp(id, "RAMP", 4) && sz >= 3) pages.push_back({c[2], c + 3, sz - 3, (c[0] & 1) != 0});
        p += sz;
    }
    if (!regs) { err = "Damaged SZX snapshot"; return false; }
    std::vector<uint8_t> banks(8 * 0x4000, 0);
    for (const Page& pg : pages) {
        if (pg.n < 0 || pg.n > 7) continue;
        uint8_t* dst = banks.data() + pg.n * 0x4000;
        if (pg.z) { if (!unzlib(pg.p, pg.len, dst, 0x4000)) { err = "Damaged SZX snapshot"; return false; } }
        else memcpy(dst, pg.p, std::min<size_t>(pg.len, 0x4000));
    }
    setModel(target);
    betaActive = false;
    auto w = [&](int o) { return uint16_t(le16(regs + o)); };
    cpu.F = regs[0]; cpu.A = regs[1]; cpu.BC = w(2); cpu.DE = w(4); cpu.HL = w(6);
    cpu.F_ = regs[8]; cpu.A_ = regs[9]; cpu.BC_ = w(10); cpu.DE_ = w(12); cpu.HL_ = w(14);
    cpu.IX = w(16); cpu.IY = w(18); cpu.SP = w(20); cpu.PC = w(22);
    cpu.I = regs[24]; cpu.R = regs[25]; cpu.iff1 = regs[26] != 0; cpu.iff2 = regs[27] != 0; cpu.im = regs[28] & 3;
    cpu.t = int32_t(le32(regs + 29) % uint32_t(frameT));
    cpu.eiDelay = (regs[34] & 1) != 0;
    cpu.halted = (regs[34] & 2) != 0;
    cpu.WZ = w(35);
    for (int b = 0; b < 8; b++) memcpy(ram[b], banks.data() + b * 0x4000, 0x4000);
    if (spcr) {
        border = spcr[0] & 7;
        if (is128()) {
            port7ffd = spcr[1];
            if (amstrad()) port1ffd = spcr[2];
            pagingLocked = port7ffd & 0x20;
        }
    }
    if (ayc && is128()) {
        for (int r = 0; r < 16; r++) ay.writeReg(r, ayc[2 + r]);
        ay.select(ayc[1]);
    }
    updatePaging();
    return true;
}

// .RZX: a snapshot plus the keys and other port reads recorded frame by frame.
bool Spectrum::loadRZX(const uint8_t* d, size_t len, std::string& err) {
    if (len < 10 || memcmp(d, "RZX!", 4) != 0) { err = "Not an RZX recording"; return false; }
    std::vector<uint8_t> snap;
    std::string snapExt;
    Rzx r;
    size_t p = 10;
    while (p + 5 <= len) {
        int id = d[p];
        uint32_t bl = le32(d + p + 1);
        if (bl < 5 || p + bl > len) break;
        const uint8_t* b = d + p + 5;
        size_t n = bl - 5;
        if (id == 0x30 && snap.empty() && n >= 12) {
            uint32_t flags = le32(b);
            char ext[5] = {0};
            for (int i = 0; i < 4; i++) ext[i] = char(tolower(b[4 + i]));
            snapExt = ext;
            if (flags & 1) { err = "This recording needs an external snapshot"; return false; }
            uint32_t ulen = le32(b + 8);
            if (flags & 2) {
                snap.resize(ulen);
                if (!unzlib(b + 12, n - 12, snap.data(), ulen)) { err = "Damaged RZX recording"; return false; }
            } else {
                snap.assign(b + 12, b + n);
            }
        } else if (id == 0x80 && n >= 13) {
            uint32_t frames = le32(b);
            uint32_t flags = le32(b + 9);
            if (flags & 1) { err = "Encrypted RZX recordings can't be played"; return false; }
            std::vector<uint8_t> raw;
            const uint8_t* f; size_t fl;
            if (flags & 2) {
                if (!unzlibAny(b + 13, n - 13, raw)) { err = "Damaged RZX recording"; return false; }
                f = raw.data(); fl = raw.size();
            } else {
                f = b + 13; fl = n - 13;
            }
            size_t q = 0;
            uint32_t lastStart = 0, lastCount = 0;
            for (uint32_t i = 0; i < frames && q + 4 <= fl; i++) {
                uint32_t fetch = le16(f + q), cnt = le16(f + q + 2);
                q += 4;
                if (cnt == 0xFFFF) {           // same port reads as the previous frame
                    r.inStart.push_back(lastStart); r.inCount.push_back(lastCount);
                } else {
                    if (q + cnt > fl) break;
                    lastStart = uint32_t(r.ins.size()); lastCount = cnt;
                    r.ins.insert(r.ins.end(), f + q, f + q + cnt);
                    q += cnt;
                    r.inStart.push_back(lastStart); r.inCount.push_back(lastCount);
                }
                r.fetches.push_back(fetch);
            }
        }
        p += bl;
    }
    if (snap.empty()) { err = "This RZX recording has no snapshot"; return false; }
    if (r.fetches.empty()) { err = "This RZX recording is empty"; return false; }
    bool ok = snapExt == "szx" ? loadSZX(snap.data(), snap.size(), err)
            : snapExt == "z80" ? loadZ80(snap.data(), snap.size(), err)
            : snapExt == "sna" ? loadSNA(snap.data(), snap.size(), err)
            : (err = "Unknown snapshot type in RZX recording", false);
    if (!ok) return false;
    rzx = std::move(r);
    rzx.active = true;
    rzx.frame = 0; rzx.inPos = 0;
    return true;
}

// ---------------------------------------------------------------- save states

namespace {
struct Writer {
    std::vector<uint8_t> v;
    void u8(uint8_t x) { v.push_back(x); }
    void u16(uint16_t x) { u8(x & 0xFF); u8(x >> 8); }
    void u32(uint32_t x) { u16(x & 0xFFFF); u16(x >> 16); }
    void bytes(const uint8_t* p, size_t n) { v.insert(v.end(), p, p + n); }
};
struct Reader {
    const uint8_t* p; size_t n, i = 0; bool ok = true;
    uint8_t u8() { if (i >= n) { ok = false; return 0; } return p[i++]; }
    uint16_t u16() { uint16_t a = u8(); return a | (u8() << 8); }
    uint32_t u32() { uint32_t a = u16(); return a | (uint32_t(u16()) << 16); }
    bool bytes(uint8_t* d, size_t k) { if (i + k > n) { ok = false; return false; } memcpy(d, p + i, k); i += k; return true; }
};
}

// Format v2: model byte, CPU, ULA, paging, AY, then RAM (3 banks for 48K, 8 for 128K).
std::vector<uint8_t> Spectrum::saveState() {
    Writer w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(5);
    w.u8(MACHINE_SPECTRUM);
    w.u8(model);
    w.u8(cpu.A); w.u8(cpu.F); w.u16(cpu.BC); w.u16(cpu.DE); w.u16(cpu.HL);
    w.u8(cpu.A_); w.u8(cpu.F_); w.u16(cpu.BC_); w.u16(cpu.DE_); w.u16(cpu.HL_);
    w.u16(cpu.IX); w.u16(cpu.IY); w.u16(cpu.SP); w.u16(cpu.PC); w.u16(cpu.WZ);
    w.u8(cpu.I); w.u8(cpu.R);
    w.u8(cpu.iff1); w.u8(cpu.iff2); w.u8(cpu.halted); w.u8(cpu.im); w.u8(cpu.eiDelay);
    w.u32((uint32_t)cpu.t);
    w.u8(border); w.u8(earOut);
    w.u32((uint32_t)tape.position());
    w.u8(port7ffd); w.u8(pagingLocked); w.u8(port1ffd); w.u8(uint8_t(fdc.cylinder(0)));
    w.u8(ay.selected());
    w.bytes(ay.regs, 16);
    w.u8(betaActive); w.u8(beta.track); w.u8(beta.sector); w.u8(beta.system); w.u8(uint8_t(beta.headCyl));
    w.u8(if1Present); w.u8(if1Active);
    if1.save(w.v);
    if (is128()) for (int b = 0; b < 8; b++) w.bytes(ram[b], 0x4000);
    else { w.bytes(ram[5], 0x4000); w.bytes(ram[2], 0x4000); w.bytes(ram[0], 0x4000); }
    return w.v;
}

bool Spectrum::loadState(const uint8_t* data, size_t len) {
    Reader r{data, len};
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S') return false;
    int version = r.u8();
    if (version < 1 || version > 5) return false;
    if (r.u8() != MACHINE_SPECTRUM) return false;
    Model m = MODEL_48K;
    if (version >= 2) {
        int mb = r.u8();
        m = mb == 128 ? MODEL_128K : mb == 3 ? MODEL_PLUS3 : mb == 16 ? MODEL_16K : mb == 2 ? MODEL_PLUS2 :
            mb == 4 ? MODEL_PLUS2A : mb == 5 ? MODEL_PENTAGON : MODEL_48K;
        if (available(m) != m) return false;
    } else if (len != 4 + 1 + 37 + 2 + 4 + 0xC000) {
        return false;
    }
    // Check the size before touching the machine.
    bool big = m != MODEL_48K && m != MODEL_16K;
    size_t ramBytes = (big ? 8 : 3) * 0x4000;
    size_t header = (version >= 2) ? 6 + 37 + 2 + 4 + 2 + 1 + 16 + (version >= 3 ? 2 : 0) + (version >= 4 ? 5 : 0) + (version >= 5 ? 2 + IF1_STATE : 0) : 5 + 37 + 2 + 4;
    if (len != header + ramBytes) return false;

    setModel(m);   // resets, keeps any inserted tape
    cpu.A = r.u8(); cpu.F = r.u8(); cpu.BC = r.u16(); cpu.DE = r.u16(); cpu.HL = r.u16();
    cpu.A_ = r.u8(); cpu.F_ = r.u8(); cpu.BC_ = r.u16(); cpu.DE_ = r.u16(); cpu.HL_ = r.u16();
    cpu.IX = r.u16(); cpu.IY = r.u16(); cpu.SP = r.u16(); cpu.PC = r.u16(); cpu.WZ = r.u16();
    cpu.I = r.u8(); cpu.R = r.u8();
    cpu.iff1 = r.u8(); cpu.iff2 = r.u8(); cpu.halted = r.u8(); cpu.im = r.u8(); cpu.eiDelay = r.u8();
    cpu.t = (int32_t)r.u32();
    border = r.u8(); earOut = r.u8();
    uint32_t tp = r.u32();
    if (tape.loaded()) { tape.stop(); tape.setPosition(tp); }
    if (version >= 2) {
        port7ffd = r.u8(); pagingLocked = r.u8();
        if (version >= 3) { port1ffd = r.u8(); fdc.setCylinder(0, r.u8()); fdc.setMotor(m == MODEL_PLUS3 && (port1ffd & 8)); }
        uint8_t sel = r.u8();
        uint8_t regs[16];
        r.bytes(regs, 16);
        for (int i = 0; i < 16; i++) ay.writeReg(i, regs[i]);
        ay.select(sel);
    }
    betaActive = false;
    if (version >= 4) {
        betaActive = r.u8() != 0 && m == MODEL_PENTAGON;
        beta.track = r.u8(); beta.sector = r.u8(); beta.system = r.u8(); beta.headCyl = r.u8();
    }
    if (version >= 5) {
        bool present = r.u8(), active = r.u8();
        const uint8_t* p = r.p + r.i;
        if1.load(p, r.p + r.n);
        r.i += IF1_STATE;
        if1Present = present && hasIf1;
        if1Active = active && if1Present;
    }
    if (big) for (int b = 0; b < 8; b++) r.bytes(ram[b], 0x4000);
    else { r.bytes(ram[5], 0x4000); r.bytes(ram[2], 0x4000); r.bytes(ram[0], 0x4000); }
    updatePaging();
    return r.ok;
}
