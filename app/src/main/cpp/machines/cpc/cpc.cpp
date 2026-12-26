// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "cpc.h"
#include "../../core/state.h"
#include <cstring>
#include <algorithm>
#include <climits>

// The 32 gate array colour numbers (27 distinct colours), as RGB.
static const uint32_t HW_COLOURS[32] = {
    0x808080, 0x808080, 0x00FF80, 0xFFFF80, 0x000080, 0xFF0080, 0x008080, 0xFF8080,
    0xFF0080, 0xFFFF80, 0xFFFF00, 0xFFFFFF, 0xFF0000, 0xFF00FF, 0xFF8000, 0xFF80FF,
    0x000080, 0x00FF80, 0x00FF00, 0x00FFFF, 0x000000, 0x0000FF, 0x008000, 0x0080FF,
    0x800080, 0x80FF80, 0x80FF00, 0x80FFFF, 0x800000, 0x8000FF, 0x808000, 0x8080FF,
};

// 6128 RAM configurations: which 16K block appears in each slot.
static const uint8_t RAM_MAP[8][4] = {
    {0, 1, 2, 3}, {0, 1, 2, 7}, {4, 5, 6, 7}, {0, 3, 2, 7},
    {0, 4, 2, 3}, {0, 5, 2, 3}, {0, 6, 2, 3}, {0, 7, 2, 3},
};

// Pen index for each of the 8 high-resolution pixels a byte covers, per mode.
static uint8_t PIXELS[4][256][8];
static bool pixelsReady = false;
static void initPixels() {
    for (int b = 0; b < 256; b++) {
        auto bit = [&](int n) { return (b >> n) & 1; };
        int p0 = bit(7) | (bit(3) << 1) | (bit(5) << 2) | (bit(1) << 3);
        int p1 = bit(6) | (bit(2) << 1) | (bit(4) << 2) | (bit(0) << 3);
        for (int i = 0; i < 4; i++) { PIXELS[0][b][i] = p0; PIXELS[0][b][4 + i] = p1; }
        for (int i = 0; i < 8; i++) PIXELS[3][b][i] = PIXELS[0][b][i] & 3;
        for (int px = 0; px < 4; px++) {
            int pen = bit(7 - px) | (bit(3 - px) << 1);
            PIXELS[1][b][px * 2] = PIXELS[1][b][px * 2 + 1] = pen;
        }
        for (int i = 0; i < 8; i++) PIXELS[2][b][i] = bit(7 - i);
    }
    pixelsReady = true;
}

Cpc::Cpc(const uint8_t* roms, size_t romLen, Model m) : model(m), cpu(this) {
    if (!pixelsReady) initPixels();
    memset(os, 0xFF, sizeof os);
    memset(basic, 0xFF, sizeof basic);
    memset(amsdos, 0xFF, sizeof amsdos);
    if (romLen >= 0x8000) { memcpy(os[0], roms, 0x4000); memcpy(basic[0], roms + 0x4000, 0x4000); }
    if (romLen >= 0x10000) { memcpy(os[1], roms + 0x8000, 0x4000); memcpy(basic[1], roms + 0xC000, 0x4000); }
    if (romLen >= 0x14000) memcpy(amsdos, roms + 0x10000, 0x4000);
    memset(rs232Rom, 0xFF, sizeof rs232Rom);
    if (romLen >= 0x16000) {                // an 8K EPROM: A13 isn't connected, so it repeats
        size_t n = std::min<size_t>(romLen - 0x14000, 0x4000);
        memcpy(rs232Rom, roms + 0x14000, n);
        if (n == 0x2000) memcpy(rs232Rom + 0x2000, rs232Rom, 0x2000);
        hasRs232Rom = true;
    }
    ay.setClock(1000000.0, SAMPLE_RATE);
    memset(fb, 0, sizeof fb);
    memset(fbOut, 0, sizeof fbOut);
    reset();
}

void Cpc::setModel(Model m) {
    model = m;
    reset();
}

void Cpc::reset() {
    cpu.reset();
    memset(ram, 0, sizeof ram);
    memset(keys, 0, sizeof keys);
    gaPen = 0;
    for (int i = 0; i < 17; i++) { gaInk[i] = 20; updateInk(i); }
    gaMode = gaPendingMode = 1;
    lowerRom = upperRom = true;
    ramConfig = 0; romSelect = 0;
    dart = Dart{};
    for (int i = 0; i < 3; i++) { pitCount[i] = 13; pitMode[i] = 3; pitHi[i] = false; }
    gaCounter = 0; vsyncDelay = 0; irq = false;
    static const uint8_t initCrtc[18] = {63, 40, 46, 0x8E, 38, 0, 25, 30, 0, 7, 0, 0, 0x30, 0, 0, 0, 0, 0};
    memcpy(crtc, initCrtc, sizeof crtc);
    crtcSel = 0;
    hcc = vcc = ra = adjustCount = 0;
    inAdjust = false; vDisp = true;
    maRow = 0x3000;
    hsync = vsync = false; hsyncLeft = vsyncLeft = 0;
    crtcT = 0;
    ppiA = 0; ppiC = 0; ppiCtrl = 0x82;
    ay.reset();
    motor = false; tapeByMotor = false;
    tape.stop();
    fdc.reset();
    cpu.t = 0;
    audioPos = 0; audioLastT = 0;
    autoKeys.clear();
}

void Cpc::setOption(int id, int value) {
    if (id == OPT_AUTO_TAPE) autoTape = value != 0;
    else if (id == OPT_MODEL) setModel(value == 464 ? MODEL_464 : MODEL_6128);
}

int Cpc::getOption(int id) const {
    switch (id) {
        case OPT_TAPE_MODIFIED: return tapeDirty || (rec.hasData() && !motor);
        case OPT_MODEL: return model;
        case OPT_AUTO_TAPE: return autoTape;
        case OPT_DISK_LOADED: return const_cast<Fdc765&>(fdc).drive(0) != nullptr;
        case OPT_DISK_MODIFIED: { Disk* d = const_cast<Fdc765&>(fdc).drive(0); return d && d->modified; }
        default: return 0;
    }
}

void Cpc::setKey(int key, bool down) {
    if (key < 0 || key >= 80) return;
    if (down) keys[key >> 3] |= 1 << (key & 7); else keys[key >> 3] &= ~(1 << (key & 7));
}

void Cpc::tapePlay(bool play) {
    if (play) tape.play(); else tape.stop();
    tapeByMotor = false;
}

std::vector<uint8_t> Cpc::diskImage() {
    Disk* d = fdc.drive(0);
    return d ? d->save() : std::vector<uint8_t>();
}

// ---------------------------------------------------------------- memory

int Cpc::bank(int slot) const {
    return model == MODEL_6128 ? RAM_MAP[ramConfig & 7][slot] : slot;
}

const uint8_t* Cpc::upperRomData() const {
    if (model == MODEL_6128 && romSelect == 7) return amsdos;
    if (romSelect == 1 && serial.enabled && hasRs232Rom) return rs232Rom;
    return basic[sysIdx()];
}

uint8_t Cpc::read(uint16_t a) {
    int slot = a >> 14;
    if (slot == 0 && lowerRom) return os[sysIdx()][a];
    if (slot == 3 && upperRom) return upperRomData()[a & 0x3FFF];
    return ram[bank(slot)][a & 0x3FFF];
}

void Cpc::write(uint16_t a, uint8_t v) {
    ram[bank(a >> 14)][a & 0x3FFF] = v;    // writes always go to RAM
}

void Cpc::updateInk(int pen) {
    inkRgb[pen] = 0xFF000000 | HW_COLOURS[gaInk[pen] & 31];
}

// ---------------------------------------------------------------- I/O

uint8_t Cpc::ppiReadA() {
    if ((ppiC >> 6) == 1) {                       // PSG read
        if (ay.selected() == 14) {
            int row = ppiC & 0x0F;
            if (row >= 10) return 0xFF;
            uint8_t pressed = keys[row];
            if (row == 9) {
                if (joy & 8) pressed |= 0x01;     // up
                if (joy & 4) pressed |= 0x02;     // down
                if (joy & 2) pressed |= 0x04;     // left
                if (joy & 1) pressed |= 0x08;     // right
                if (joy & 16) pressed |= 0x20;    // fire 1
            }
            return ~pressed;
        }
        return ay.read();
    }
    return 0xFF;
}

void Cpc::psgControl() {
    switch (ppiC >> 6) {
        case 3: ay.select(ppiA); break;
        case 2: audioAdvance(cpu.t); ay.write(ppiA); break;
        default: break;
    }
}

// What was recorded while the motor ran goes on the end of the tape.
void Cpc::flushRecording() {
    if (!rec.hasData()) { rec.take(); return; }
    std::vector<uint32_t> p = rec.take();
    if (tapeRaw.empty()) { tapeRaw = tapefile::tzxHeader(); tapeRawExt = "cdt"; }
    tapefile::tzxAppendCsw(tapeRaw, p, 4000000);
    tapeDirty = true;
    std::string err;
    if (tape.loadTZX(tapeRaw.data(), tapeRaw.size(), err)) { tape.ensureLeadIn(3000); tape.setPosition(SIZE_MAX); }
}

void Cpc::ppiWriteC(uint8_t v) {
    bool wasMotor = motor;
    ppiC = v;
    motor = v & 0x10;
    if (motor) rec.edge((v & 0x20) != 0, int64_t(frameCount) * FRAME_T + cpu.t);
    else if (wasMotor) flushRecording();
    if (motor != wasMotor && autoTape && tape.loaded()) {
        // The CPC switches the cassette motor itself: start and stop the tape with it.
        if (motor && !tape.isPlaying() && !tape.atEnd()) { tape.play(); tapeByMotor = true; }
        else if (!motor && tapeByMotor) { tape.stop(); tapeByMotor = false; }
    }
    psgControl();
}

uint8_t Cpc::in(uint16_t port) {
    uint8_t v = 0xFF;
    if (!(port & 0x4000) && ((port >> 8) & 3) == 3) {          // CRTC read register
        v = (crtcSel >= 12 && crtcSel <= 17) ? crtc[crtcSel] : 0;
    }
    if (!(port & 0x0800)) {                                     // PPI
        switch ((port >> 8) & 3) {
            case 0: v = ppiReadA(); break;
            case 1: {
                bool tapeIn = tape.isPlaying() && motor && tape.level;
                v = 0x1E | (vsync ? 1 : 0) | (tapeIn ? 0x80 : 0);        // (bit 6 low: the printer isn't busy)
                break;
            }
            case 2: v = ppiC; break;
            default: break;
        }
    }
    if (model == MODEL_6128 && !(port & 0x0480) && (port & 0x0100)) {   // FDC
        v = (port & 1) ? fdc.readData() : fdc.readStatus();
    }
    if (serial.enabled && (port & 0xFFFC) == 0xFADC) v = dartRead(port & 3);
    return v;
}

void Cpc::out(uint16_t port, uint8_t v) {
    crtcCatchUp(cpu.t);
    if ((port & 0xC000) == 0x4000) {                            // gate array
        switch (v >> 6) {
            case 0: gaPen = (v & 0x10) ? 16 : (v & 0x0F); break;
            case 1: gaInk[gaPen] = v & 0x1F; updateInk(gaPen); break;
            case 2:
                gaPendingMode = v & 3;
                lowerRom = !(v & 4);
                upperRom = !(v & 8);
                if (v & 0x10) { gaCounter = 0; irq = false; }
                break;
            case 3:
                if (model == MODEL_6128) ramConfig = v & 7;
                break;
        }
    }
    if (!(port & 0x4000)) {                                     // CRTC
        int fn = (port >> 8) & 3;
        if (fn == 0) crtcSel = v & 0x1F;
        else if (fn == 1 && crtcSel < 16) {
            static const uint8_t mask[16] = {0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0x1F, 0x7F, 0x7F,
                                             0xFF, 0x1F, 0x7F, 0x1F, 0x3F, 0xFF, 0x3F, 0xFF};
            crtc[crtcSel] = v & mask[crtcSel];
        }
    }
    if (!(port & 0x2000)) romSelect = v;                        // upper ROM select
    if (!(port & 0x1000)) {                                     // the printer port: bit 7 the strobe, set then cleared
        if ((lptOut & 0x80) && !(v & 0x80)) printer.put(uint8_t(lptOut & 0x7F));
        lptOut = v;
    }
    if (serial.enabled && (port & 0xFFFC) == 0xFADC) dartWrite(port & 3, v);
    if (serial.enabled && (port & 0xFFFC) == 0xFBDC) {          // 8253
        int n = port & 3;
        if (n == 3) {
            int c = v >> 6;
            if (c < 3 && (v & 0x30)) { pitMode[c] = uint8_t((v >> 4) & 3); pitHi[c] = false; }
        } else if (pitMode[n] == 1) pitCount[n] = v;
        else if (pitMode[n] == 2) pitCount[n] = uint16_t(v << 8);
        else {
            if (!pitHi[n]) pitCount[n] = uint16_t((pitCount[n] & 0xFF00) | v);
            else pitCount[n] = uint16_t((pitCount[n] & 0x00FF) | v << 8);
            pitHi[n] = !pitHi[n];
        }
    }
    if (!(port & 0x0800)) {                                     // PPI
        switch ((port >> 8) & 3) {
            case 0: ppiA = v; psgControl(); break;
            case 1: break;
            case 2: ppiWriteC(v); break;
            case 3:
                if (v & 0x80) ppiCtrl = v;
                else {
                    int bit = (v >> 1) & 7;
                    uint8_t c = (v & 1) ? (ppiC | (1 << bit)) : (ppiC & ~(1 << bit));
                    ppiWriteC(c);
                }
                break;
        }
    }
    if (model == MODEL_6128 && !(port & 0x0480)) {             // FDC
        if (port & 0x0100) { if (port & 1) fdc.writeData(v); }
        else fdc.setMotor(v & 1);
    }
}

// ---------------------------------------------------------------- CRTC + video

void Cpc::crtcCatchUp(int t) {
    while (crtcT + 4 <= t) { crtcStep(); crtcT += 4; }
}

void Cpc::crtcStep() {
    // Draw this character (16 high-resolution pixels) where the monitor beam is.
    if (monY >= 0 && monY < H && monX >= 0 && monX < 48) {
        uint32_t* o = fb + monY * W + monX * 16;
        if (hcc < crtc[1] && vDisp) {
            uint16_t ma = (maRow + hcc) & 0x3FFF;
            uint16_t addr = ((ma & 0x3000) << 2) | ((ra & 7) << 11) | ((ma & 0x3FF) << 1);
            for (int k = 0; k < 2; k++) {
                uint16_t a = addr + k;
                if (k && (a & 0x7FF) == 0) a -= 0x800;     // stays within the 2K raster block
                uint8_t b = ram[(a >> 14) & 3][a & 0x3FFF];
                const uint8_t* px = PIXELS[gaMode & 3][b];
                for (int i = 0; i < 8; i++) o[k * 8 + i] = inkRgb[px[i]];
            }
        } else {
            uint32_t c = inkRgb[16];
            for (int i = 0; i < 16; i++) o[i] = c;
        }
    }
    monX++;

    if (hsync && --hsyncLeft <= 0) { hsync = false; hsyncEnd(); }
    if (hcc == crtc[0]) { hcc = 0; lineEnd(); }
    else hcc = (hcc + 1) & 0xFF;
    if (hcc == crtc[2] && !hsync) {
        hsync = true;
        hsyncLeft = (crtc[3] & 0x0F) ? (crtc[3] & 0x0F) : 16;
        hsyncStart();
    }
}

void Cpc::lineEnd() {
    if (vsync && --vsyncLeft <= 0) vsync = false;
    if (inAdjust) {
        if (++adjustCount >= crtc[5]) { newFrame(); return; }
        ra = (ra + 1) & 0x1F;
    } else if (ra == crtc[9]) {
        ra = 0;
        if (vcc == crtc[4]) {
            if (crtc[5]) { inAdjust = true; adjustCount = 0; vcc = (vcc + 1) & 0x7F; maRow = (maRow + crtc[1]) & 0x3FFF; }
            else { newFrame(); return; }
        } else {
            vcc = (vcc + 1) & 0x7F;
            maRow = (maRow + crtc[1]) & 0x3FFF;
        }
    } else {
        ra = (ra + 1) & 0x1F;
    }
    if (ra == 0 && vcc == crtc[6]) vDisp = false;
    if (ra == 0 && !inAdjust && vcc == crtc[7] && !vsync) vsyncStart();
}

void Cpc::newFrame() {
    vcc = 0; ra = 0; inAdjust = false;
    maRow = ((crtc[12] << 8) | crtc[13]) & 0x3FFF;
    vDisp = crtc[6] != 0;
    if (crtc[7] == 0 && !vsync) vsyncStart();
}

void Cpc::hsyncStart() {
    monX = -14;       // the picture starts 14 characters after the sync pulse
    monY++;
    gaMode = gaPendingMode;
}

void Cpc::hsyncEnd() {
    gaCounter++;
    if (vsyncDelay > 0 && --vsyncDelay == 0) {
        if (gaCounter >= 32) irq = true;
        gaCounter = 0;
    }
    if (gaCounter >= 52) { gaCounter = 0; irq = true; }
}

void Cpc::vsyncStart() {
    vsync = true;
    vsyncLeft = (crtc[3] >> 4) ? (crtc[3] >> 4) : 16;
    vsyncDelay = 2;
    memcpy(fbOut, fb, sizeof fb);    // a complete picture is ready
    monY = -36;
}

// ---------------------------------------------------------------- Amstrad RS232

// Z80 DART: &FADC A data, &FADD A control, &FADE B data, &FADF B control.
// The driver polls it, so only the status the polling needs is here.
uint8_t Cpc::dartRead(int reg) {
    int ch = reg >> 1;
    if (!(reg & 1)) {
        if (ch != 0) return 0xFF;
        dart.rxAvail = false;
        return dart.rx;
    }
    int r = dart.ptr[ch]; dart.ptr[ch] = 0;
    switch (r) {
        case 0: return uint8_t((ch == 0 && dart.rxAvail ? 0x01 : 0) | 0x04 |
                               (ch == 0 && serial.carrier ? 0x08 : 0) | (ch == 0 ? 0x20 : 0));
        case 1: return 0x01;                    // all sent
        case 2: return dart.wr[1][2];
        default: return 0;
    }
}

void Cpc::dartWrite(int reg, uint8_t v) {
    int ch = reg >> 1;
    if (!(reg & 1)) {
        if (ch == 0 && (dart.wr[0][5] & 0x08)) serial.send(v);   // when Tx is enabled
        return;
    }
    int r = dart.ptr[ch];
    if (r == 0) {
        dart.ptr[ch] = v & 7;
        if (((v >> 3) & 7) == 3) {              // channel reset
            for (int i = 1; i < 8; i++) dart.wr[ch][i] = 0;
            if (ch == 0) dart.rxAvail = false;
        }
        return;
    }
    dart.ptr[ch] = 0;
    dart.wr[ch][r] = v;
}

// Bytes from the modem at the receive clock's rate: the 8253's counter 1
// divides 2 MHz, and the DART divides that by its clock mode (x1/16/32/64).
void Cpc::dartTick(int t) {
    if (dart.rxTime > 0) { dart.rxTime -= t; return; }
    if (dart.rxAvail || !(dart.wr[0][3] & 1) || !serial.pending()) return;
    dart.rx = serial.take();
    dart.rxAvail = true;
    static const int MODE[4] = {1, 16, 32, 64};
    double count = pitCount[1] ? pitCount[1] : 65536;
    double baud = 2000000.0 / (count * MODE[(dart.wr[0][4] >> 6) & 3]);
    dart.rxTime = int32_t(4000000.0 * 10.0 / std::max(50.0, baud));
}

// ---------------------------------------------------------------- audio

void Cpc::audioAdvance(int t) {
    double dt = t - audioLastT;
    if (dt <= 0) return;
    audioLastT = t;
    audioPos += dt;
    while (audioPos >= tPerSample) {
        audioPos -= tPerSample;
        float x = ay.sample();
        float y = x - dcPrevIn + 0.995f * dcPrevOut;
        dcPrevIn = x; dcPrevOut = y;
        int s = int(y * 16000.0f);
        if (audioCount < 2048) audioBuf[audioCount++] = (int16_t)std::max(-32768, std::min(32767, s));
    }
}

// ---------------------------------------------------------------- frame loop

int Cpc::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    for (auto it = autoKeys.begin(); it != autoKeys.end();) {
        if (it->frame <= frameCount) { setKey(it->key, it->down); it = autoKeys.erase(it); }
        else ++it;
    }
    audioCount = 0;
    while (cpu.t < FRAME_T) {
        int t0 = cpu.t;
        if (irq && cpu.iff1 && !cpu.eiDelay) {
            cpu.interrupt();
            irq = false;
            gaCounter &= 0x1F;
        } else {
            cpu.step();
        }
        // The gate array stretches every instruction to whole microseconds.
        int used = cpu.t - t0;
        if (used & 3) cpu.t += 4 - (used & 3);
        if (serial.enabled) dartTick(cpu.t - t0);
        crtcCatchUp(cpu.t);
        if (tape.isPlaying() && motor) {
            int64_t num = tapeFrac + int64_t(cpu.t - t0) * 7;     // 3.5 MHz tape T-states = 7/8 of ours
            tape.advance(int(num / 8));
            tapeFrac = num % 8;
        }
    }
    crtcT -= FRAME_T;
    audioAdvance(FRAME_T);
    audioLastT = 0;
    cpu.t -= FRAME_T;
    frameCount++;

    memcpy(pixels, fbOut, sizeof fbOut);
    int n = std::min(audioCount, maxSamples);
    memcpy(audio, audioBuf, n * sizeof(int16_t));
    return n;
}

// ---------------------------------------------------------------- typing and files

void Cpc::typeText(const std::string& text, uint32_t f) {
    static const char* letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    static const int letterKeys[26] = {69, 54, 62, 61, 58, 53, 52, 44, 35, 45, 37, 36, 38,
                                       46, 34, 27, 67, 50, 60, 51, 42, 55, 59, 63, 43, 71};
    static const int digitKeys[10] = {32, 64, 65, 57, 56, 49, 48, 41, 40, 33};
    for (char ch : text) {
        int key = -1; bool shift = false;
        char u = (ch >= 'a' && ch <= 'z') ? ch - 32 : ch;
        if (u >= 'A' && u <= 'Z') key = letterKeys[strchr(letters, u) - letters];
        else if (u >= '0' && u <= '9') key = digitKeys[u - '0'];
        else switch (u) {
            case '"': key = 65; shift = true; break;
            case '|': key = 26; shift = true; break;
            case '.': key = 31; break;
            case ',': key = 39; break;
            case ':': key = 29; break;
            case '*': key = 29; shift = true; break;
            case '=': key = 25; shift = true; break;
            case '[': key = 17; break;
            case ']': key = 19; break;
            case '-': key = 25; break;
            case ' ': key = KEY_SPACE; break;
            case '\n': key = KEY_RETURN; break;
            default: break;
        }
        if (key < 0) continue;
        if (shift) autoKeys.push_back({f, KEY_SHIFT, true});
        autoKeys.push_back({f, key, true});
        autoKeys.push_back({f + 3, key, false});
        if (shift) autoKeys.push_back({f + 3, KEY_SHIFT, false});
        f += 6;
    }
}

static inline uint16_t le16(const uint8_t* p) { return p[0] | (p[1] << 8); }

std::string Cpc::pickDiskProgram() {
    Disk* d = fdc.drive(0);
    if (!d) return "";
    Disk::Track* t0 = d->track(0, 0);
    if (!t0 || t0->sectors.empty()) return "";
    uint8_t minR = 0xFF;
    for (auto& s : t0->sectors) minR = std::min(minR, s.r);
    int dirTrack, base;
    if ((minR & 0xC0) == 0xC0) { dirTrack = 0; base = 0xC1; }        // data format
    else if ((minR & 0xC0) == 0x40) { dirTrack = 2; base = 0x41; }   // system (vendor) format
    else return "";
    Disk::Track* t = d->track(dirTrack, 0);
    if (!t) return "";
    std::vector<uint8_t> dir;
    for (int s = 0; s < 4; s++)
        for (auto& sec : t->sectors)
            if (sec.r == base + s) { dir.insert(dir.end(), sec.data.begin(), sec.data.end()); break; }

    struct Entry { std::string name, ext; bool hidden; };
    std::vector<Entry> files;
    for (size_t e = 0; e + 32 <= dir.size(); e += 32) {
        const uint8_t* p = &dir[e];
        if (p[0] != 0 || p[12] != 0) continue;          // user 0, first extent only
        std::string name, ext;
        for (int i = 1; i <= 8; i++) { char c = p[i] & 0x7F; if (c != ' ') name += c; }
        for (int i = 9; i <= 11; i++) { char c = p[i] & 0x7F; if (c != ' ') ext += c; }
        if (name.empty()) continue;
        bool printable = true;
        for (char c : name + ext) if (c < 0x21 || c > 0x7E || c == '"') printable = false;
        if (!printable) continue;
        files.push_back({name, ext, (p[10] & 0x80) != 0});
    }
    auto full = [](const Entry& f) { return f.ext.empty() ? f.name : f.name + "." + f.ext; };
    static const char* preferred[] = {"DISC", "DISK", "MENU", "START", "RUN", "GAME", "LOADER", "INTRO", "BOOT"};
    for (const char* pn : preferred)
        for (auto& f : files)
            if (f.name == pn && (f.ext.empty() || f.ext == "BAS" || f.ext == "BIN")) return full(f);
    for (auto& f : files) if (!f.hidden && f.ext == "BAS") return full(f);
    for (auto& f : files) if (!f.hidden && (f.ext.empty() || f.ext == "BIN")) return full(f);
    for (auto& f : files) if (!f.hidden) return full(f);
    return "";
}

bool Cpc::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "cdt" || ext == "tzx") {
        if (!tape.loadTZX(data, len, err)) return false;
        tape.ensureLeadIn(3000);   // the CPC waits ~2.5 s for the motor before reading
        tapeRaw.assign(data, data + len); tapeRawExt = ext; tapeDirty = false; rec.take();
        if (autoStart) {
            reset();
            // RUN" then "Press PLAY then any key" (the 6128 needs |TAPE first).
            std::string cmd = model == MODEL_6128 ? "|TAPE\nRUN\"\n" : "RUN\"\n";
            uint32_t start = frameCount + 90;
            typeText(cmd, start);
            uint32_t after = start + cmd.size() * 6 + 40;
            autoKeys.push_back({after, KEY_RETURN, true});
            autoKeys.push_back({after + 3, KEY_RETURN, false});
        }
        return true;
    }
    if (ext == "dsk") {
        auto d = std::make_unique<Disk>();
        if (!d->load(data, len, err)) return false;
        if (autoStart && model != MODEL_6128) model = MODEL_6128;   // the 464 has no disk drive
        fdc.insert(0, std::move(d));
        if (autoStart) {
            reset();
            std::string prog = pickDiskProgram();
            Disk::Track* t0 = fdc.drive(0)->track(0, 0);
            bool system = t0 && !t0->sectors.empty() && (t0->sectors[0].r & 0xC0) == 0x40;
            // Nothing here for BASIC, on a disc with CP/M's boot sector: CP/M's
            const std::string kind = prog.size() > 4 ? prog.substr(prog.size() - 4) : "";
            if (system && prog.find('.') != std::string::npos && kind != ".BAS" && kind != ".BIN") prog.clear();
            std::string cmd = !prog.empty() ? "RUN\"" + prog + "\n" : (system ? "|CPM\n" : "CAT\n");
            typeText(cmd, frameCount + 120);
        }
        return true;
    }
    if (ext == "sna") return loadSNA(data, len, err);
    err = "Unsupported file type: ." + ext;
    return false;
}

bool Cpc::driveLoad(int d, const uint8_t* data, size_t len, const std::string& ext, std::string& err) {
    if (d == 0) return load(data, len, ext, false, err);
    if (d != 1) { err = "The CPC has two drives"; return false; }
    if (ext != "dsk") { err = "Not a CPC disc: ." + ext; return false; }
    auto k = std::make_unique<Disk>();
    if (!k->load(data, len, err)) return false;
    fdc.insert(1, std::move(k));
    return true;
}

bool Cpc::loadSNA(const uint8_t* h, size_t len, std::string& err) {
    if (len < 0x100 || memcmp(h, "MV - SNA", 8) != 0) { err = "Not an Amstrad CPC snapshot"; return false; }
    int memKb = le16(h + 0x6B);
    if (memKb == 0) { err = "Compressed (version 3) CPC snapshots aren't supported yet"; return false; }
    if (len < 0x100 + size_t(memKb) * 1024) { err = "Truncated CPC snapshot"; return false; }
    bool want6128 = memKb > 64 || (h[0x10] >= 2 && h[0x6D] == 2);
    setModel(want6128 ? MODEL_6128 : MODEL_464);
    cpu.F = h[0x11]; cpu.A = h[0x12];
    cpu.BC = h[0x13] | (h[0x14] << 8); cpu.DE = h[0x15] | (h[0x16] << 8); cpu.HL = h[0x17] | (h[0x18] << 8);
    cpu.R = h[0x19]; cpu.I = h[0x1A];
    cpu.iff1 = h[0x1B] & 1; cpu.iff2 = h[0x1C] & 1;
    cpu.IX = le16(h + 0x1D); cpu.IY = le16(h + 0x1F);
    cpu.SP = le16(h + 0x21); cpu.PC = le16(h + 0x23);
    cpu.im = h[0x25] & 3;
    cpu.F_ = h[0x26]; cpu.A_ = h[0x27];
    cpu.BC_ = h[0x28] | (h[0x29] << 8); cpu.DE_ = h[0x2A] | (h[0x2B] << 8); cpu.HL_ = h[0x2C] | (h[0x2D] << 8);
    gaPen = h[0x2E] & 0x1F; if (gaPen > 16) gaPen = 16;
    for (int i = 0; i < 17; i++) { gaInk[i] = h[0x2F + i] & 0x1F; updateInk(i); }
    uint8_t mc = h[0x40];
    gaMode = gaPendingMode = mc & 3;
    lowerRom = !(mc & 4); upperRom = !(mc & 8);
    ramConfig = h[0x41] & 7;
    crtcSel = h[0x42];
    for (int i = 0; i < 18; i++) crtc[i] = h[0x43 + i];
    romSelect = h[0x55];
    ppiA = h[0x56]; ppiCtrl = h[0x59];
    ppiC = h[0x58]; motor = ppiC & 0x10;
    for (int i = 0; i < 16; i++) ay.writeReg(i, h[0x5B + i]);
    ay.select(h[0x5A]);
    int banks = std::min(memKb / 16, 8);
    for (int b = 0; b < banks; b++) memcpy(ram[b], h + 0x100 + b * 0x4000, 0x4000);
    maRow = ((crtc[12] << 8) | crtc[13]) & 0x3FFF;
    return true;
}

// ---------------------------------------------------------------- save states

std::vector<uint8_t> Cpc::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(3);
    w.u8(MACHINE_CPC);
    w.u8(model == MODEL_6128 ? 1 : 0);
    w.cpu(cpu);
    w.u8(gaPen); w.bytes(gaInk, 17);
    w.u8(gaMode); w.u8(gaPendingMode); w.u8(lowerRom); w.u8(upperRom);
    w.u8(ramConfig); w.u8(romSelect); w.u8(gaCounter); w.u8(vsyncDelay); w.u8(irq);
    w.u8(crtcSel); w.bytes(crtc, 18);
    w.u8(hcc); w.u8(vcc); w.u8(ra); w.u8(adjustCount); w.u8(inAdjust); w.u8(vDisp);
    w.u16(maRow); w.u8(hsync); w.u8(vsync); w.u8(hsyncLeft); w.u8(vsyncLeft);
    w.u32((uint32_t)crtcT); w.u16((uint16_t)(int16_t)monX); w.u16((uint16_t)(int16_t)monY);
    w.u8(ppiA); w.u8(ppiC); w.u8(ppiCtrl);
    w.u8(ay.selected()); w.bytes(ay.regs, 16);
    w.u32((uint32_t)tape.position());
    w.u8(motor);
    w.u8(fdc.cylinder(0));
    int banks = model == MODEL_6128 ? 8 : 4;
    for (int b = 0; b < banks; b++) w.bytes(ram[b], 0x4000);
    w.u8(fdc.cylinder(1));                    // (newer states)
    return w.v;
}

bool Cpc::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 3) return false;
    if (r.u8() != MACHINE_CPC) return false;
    Model m = r.u8() ? MODEL_6128 : MODEL_464;
    const size_t header = 6 + 37 + 1 + 17 + 9 + 1 + 18 + 6 + 2 + 4 + 4 + 2 + 2 + 3 + 17 + 4 + 1 + 1;
    size_t banks = m == MODEL_6128 ? 8 : 4;
    if (len != header + banks * 0x4000 && len != header + banks * 0x4000 + 1) return false;       // (newer states have drive B's head too)
    setModel(m);
    r.cpu(cpu);
    gaPen = r.u8(); r.bytes(gaInk, 17);
    for (int i = 0; i < 17; i++) updateInk(i);
    gaMode = r.u8(); gaPendingMode = r.u8(); lowerRom = r.u8(); upperRom = r.u8();
    ramConfig = r.u8(); romSelect = r.u8(); gaCounter = r.u8(); vsyncDelay = r.u8(); irq = r.u8();
    crtcSel = r.u8(); r.bytes(crtc, 18);
    hcc = r.u8(); vcc = r.u8(); ra = r.u8(); adjustCount = r.u8(); inAdjust = r.u8(); vDisp = r.u8();
    maRow = r.u16(); hsync = r.u8(); vsync = r.u8(); hsyncLeft = r.u8(); vsyncLeft = r.u8();
    crtcT = (int32_t)r.u32(); monX = (int16_t)r.u16(); monY = (int16_t)r.u16();
    ppiA = r.u8(); ppiC = r.u8(); ppiCtrl = r.u8();
    uint8_t sel = r.u8();
    uint8_t regs[16]; r.bytes(regs, 16);
    for (int i = 0; i < 16; i++) ay.writeReg(i, regs[i]);
    ay.select(sel);
    uint32_t tp = r.u32();
    if (tape.loaded()) { tape.stop(); tape.setPosition(tp); }
    motor = r.u8();
    fdc.setCylinder(0, r.u8());
    for (size_t b = 0; b < banks; b++) r.bytes(ram[b], 0x4000);
    fdc.setCylinder(1, r.i < r.n ? r.u8() : 0);
    return r.ok;
}
