// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "plus4.h"
#include "../../core/state.h"
#include "../c64/cbmdisk.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

// TED colour: hue 0-15 (0 black), luminance 0-7. Hue angles as on the VIC-II.
const double HUE_ANGLE[16] = {0, 0, 103, 283, 53, 241, 347, 167, 123, 148, 195, 83, 265, 323, 23, 213};
const double LUMA[8] = {0.18, 0.24, 0.30, 0.38, 0.50, 0.62, 0.76, 0.92};

}  // namespace

Plus4::Plus4(const uint8_t* roms, size_t len) : cpu(this) {
    memset(basic, 0xFF, sizeof basic); memset(kernal, 0xFF, sizeof kernal);
    memset(tpoLo, 0xFF, sizeof tpoLo); memset(tpoHi, 0xFF, sizeof tpoHi);
    uint8_t* dst[4] = {basic, kernal, tpoLo, tpoHi};
    for (int i = 0; i < 4; i++) if (len >= size_t(i + 1) * 0x4000) memcpy(dst[i], roms + i * 0x4000, 0x4000);
    prn.setup(kernal, sizeof kernal);
    for (int c = 0; c < 128; c++) {
        int hue = c & 15, lum = (c >> 4) & 7;
        if (hue == 0) { palette[c] = 0xFF000000; continue; }
        double y = LUMA[lum], u = 0, v = 0;
        if (hue != 1) {
            double a = HUE_ANGLE[hue] * M_PI / 180.0, sat = 0.26;
            u = sat * cos(a); v = sat * sin(a);
        }
        auto ch = [](double x) { return uint32_t(std::max(0.0, std::min(1.0, x)) * 255.0 + 0.5); };
        uint32_t r = ch(y + 1.14 * v), g = ch(y - 0.396 * u - 0.581 * v), b = ch(y + 2.029 * u);
        palette[c] = 0xFF000000 | (r << 16) | (g << 8) | b;
    }
    memset(ram, 0, sizeof ram);
    reset();
}

void Plus4::reset() {
    cpu.reset();
    acia.setup(&serial, 16000000.0);
    acia.reset();
    romOn = true; romBank = 0;
    portDdr = 0; portOut = 0;
    memset(ted, 0, sizeof ted);
    for (auto& t : timer) t = 0;
    for (auto& r : timerRun) r = false;
    irqFlags = 0;
    line = 0; lineCycle = 0;
    kbdCol = kbdLatch = 0xFF;
    memset(keys, 0, sizeof keys);
    frames = 0;
    typeQueue.clear();
}

void Plus4::setOption(int id, int value) {
    if (id == OPT_MODEL && (value == MODEL_C16 || value == MODEL_PLUS4) && value != model) {
        model = value;
        memset(ram, 0, sizeof ram);
        reset();
    }
}

int Plus4::getOption(int id) const {
    switch (id) {
        case OPT_MODEL: return model;
        case OPT_DISK_LOADED: return d64.empty() ? 0 : 1;
        case OPT_DISK_MODIFIED: return d64Dirty ? 1 : 0;
        case OPT_TAPE_MODIFIED: return tapeDirty ? 1 : 0;
        default: return 0;
    }
}

void Plus4::setKey(int key, bool down) {
    if (key == KEY_RESET) {
        if (down && !resetHeld) reset();
        resetHeld = down;
        return;
    }
    if (key >= 0 && key < 64) keys[key] = down;
}

// ------------------------------------------------------------------ memory

uint8_t Plus4::read(uint16_t a) {
    if (a < 2) {
        if (a == 0) return portDdr;
        // Serial clock/data in (bits 6, 7) and cassette read (bit 4) idle high.
        return uint8_t((portOut & portDdr) | (~portDdr & 0xD0));
    }
    if (a >= 0xFD00 && a < 0xFF40) {
        if (a >= 0xFF00) return tedRead(a & 0x3F);
        if ((a & 0xFFF0) == 0xFD30) return kbdCol;
        if ((a & 0xFFF0) == 0xFD00 && aciaOn()) { uint8_t v = acia.read(a & 3); updateIrq(); return v; }
        return 0xFF;
    }
    if (a < 0x8000 || !romOn) return ramAt(a);
    if (a >= 0xFC00 && a < 0xFD00) return kernal[a - 0xC000];          // banking code: always KERNAL
    if (a < 0xC000) {
        int b = romBank & 3;
        if (b == 0) return basic[a - 0x8000];
        if (b == 1 && model == MODEL_PLUS4) return tpoLo[a - 0x8000];
        return 0xFF;
    }
    int b = (romBank >> 2) & 3;
    if (b == 0) return kernal[a - 0xC000];
    if (b == 1 && model == MODEL_PLUS4) return tpoHi[a - 0xC000];
    return 0xFF;
}

void Plus4::write(uint16_t a, uint8_t v) {
    if (a < 2) {
        if (a == 0) portDdr = v; else portOut = v;
        return;
    }
    if (a >= 0xFD00 && a < 0xFF40) {
        if (a >= 0xFF00) {
            tedWrite(a & 0x3F, v);
            return;
        }
        if ((a & 0xFFF0) == 0xFD30) kbdCol = v;
        else if ((a & 0xFFF0) == 0xFD00 && aciaOn()) { acia.write(a & 3, v); updateIrq(); }
        else if ((a & 0xFFF0) == 0xFDD0) romBank = uint8_t(a & 0x0F);
        return;
    }
    ramAt(a) = v;
}

// ------------------------------------------------------------------ TED registers

uint8_t Plus4::tedRead(int r) {
    switch (r) {
        case 0x00: case 0x02: case 0x04: return uint8_t(timer[r >> 1]);
        case 0x01: case 0x03: case 0x05: return uint8_t(timer[r >> 1] >> 8);
        case 0x08: {
            uint8_t v = 0xFF;
            for (int c = 0; c < 8; c++)
                if (!(kbdCol & (1 << c)))
                    for (int rr = 0; rr < 8; rr++) if (keys[c * 8 + rr]) v &= uint8_t(~(1 << rr));
            // Joysticks: the latch selects port 1 (bit 2 low) or port 2 (bit 1 low).
            uint8_t j = 0;
            if (joy & JOY_UP) j |= 1;
            if (joy & JOY_DOWN) j |= 2;
            if (joy & JOY_LEFT) j |= 4;
            if (joy & JOY_RIGHT) j |= 8;
            if (!(kbdLatch & 0x04)) { v &= ~j; if (joy & JOY_FIRE) v &= ~0x40; }
            if (!(kbdLatch & 0x02)) { v &= ~j; if (joy & JOY_FIRE) v &= ~0x80; }
            return v;
        }
        case 0x09: {
            uint8_t v = irqFlags & 0x5E;
            if (v & ted[0x0A]) v |= 0x80;
            return uint8_t(v | 0x21);
        }
        case 0x0A: return uint8_t(ted[0x0A] | 0xA0);
        case 0x13: return uint8_t((ted[0x13] & 0xFE) | (romOn ? 1 : 0));
        case 0x1C: return uint8_t(0xFE | ((line >> 8) & 1));
        case 0x1D: return uint8_t(line);
        case 0x1E: return uint8_t(std::min(lineCycle * 228 / std::max(1, lineBudget), 227) & 0xFE);
        case 0x1F: return uint8_t(0x80 | ((blink & 15) << 3) | (line & 7));
        case 0x3E: case 0x3F: return 0xFF;
        default: return uint8_t(ted[r] | (r >= 0x15 && r <= 0x19 ? 0x80 : 0));
    }
}

void Plus4::tedWrite(int r, uint8_t v) {
    switch (r) {
        case 0x00: timerLatch = uint16_t((timerLatch & 0xFF00) | v); timer[0] = timerLatch; timerRun[0] = false; break;
        case 0x01: timerLatch = uint16_t((timerLatch & 0xFF) | (v << 8)); timer[0] = timerLatch; timerRun[0] = true; break;
        case 0x02: timer[1] = uint16_t((timer[1] & 0xFF00) | v); timerRun[1] = false; break;
        case 0x03: timer[1] = uint16_t((timer[1] & 0xFF) | (v << 8)); timerRun[1] = true; break;
        case 0x04: timer[2] = uint16_t((timer[2] & 0xFF00) | v); timerRun[2] = false; break;
        case 0x05: timer[2] = uint16_t((timer[2] & 0xFF) | (v << 8)); timerRun[2] = true; break;
        case 0x08: kbdLatch = v; break;
        case 0x09: irqFlags &= uint8_t(~v); updateIrq(); break;
        case 0x0A: ted[0x0A] = v; updateIrq(); break;
        case 0x1C: line = (line & 0xFF) | ((v & 1) << 8); break;
        case 0x1D: line = (line & 0x100) | v; break;
        case 0x3E: romOn = true; break;
        case 0x3F: romOn = false; break;
        default: ted[r] = v; break;
    }
}

void Plus4::tickTimers(int n) {
    for (int t = 0; t < 3; t++) {
        if (!timerRun[t]) continue;
        int left = timer[t];
        if (left > n) { timer[t] = uint16_t(left - n); continue; }
        // Underflow: timer 1 reloads, timers 2 and 3 run on from $FFFF.
        irqFlags |= t == 0 ? 0x08 : t == 1 ? 0x10 : 0x40;
        int over = n - left;
        if (t == 0) {
            int period = timerLatch ? timerLatch : 0x10000;
            timer[0] = uint16_t(period - (over % period));
        } else {
            timer[t] = uint16_t(0x10000 - over);
        }
    }
    updateIrq();
}

// ------------------------------------------------------------------ video

void Plus4::renderLine(int ln) {
    int y = ln < 240 ? ln + 32 : ln >= 280 ? ln - 280 : -1;
    if (y < 0 || y >= H) return;
    uint32_t* out = fb + y * W;
    uint32_t border = colour(ted[0x19]);
    for (int x = 0; x < W; x++) out[x] = border;
    uint8_t c6 = ted[0x06], c7 = ted[0x07];
    if (!(c6 & 0x10)) return;                                       // display off
    bool rows25 = c6 & 0x08, cols40 = c7 & 0x08;
    int top = rows25 ? 4 : 8, bottom = rows25 ? 204 : 200;
    if (ln < top || ln >= bottom) return;
    int dy = ln - 1 - (c6 & 7);
    bool bmm = c6 & 0x20, ecm = c6 & 0x40, mcm = c7 & 0x10, rvsOff = c7 & 0x80;
    int xs = c7 & 7;
    uint32_t bg0 = colour(ted[0x15]);
    uint32_t line[320 + 8];
    for (auto& p : line) p = bg0;
    if (dy >= 0 && dy < 200) {
        int row = dy >> 3, sub = dy & 7;
        uint16_t mbase = uint16_t((ted[0x14] & 0xF8) << 8);
        uint16_t cbase = uint16_t((ted[0x13] & (rvsOff ? 0xF8 : 0xFC)) << 8);
        bool charRom = ted[0x12] & 0x04;
        uint16_t bbase = uint16_t((ted[0x12] & 0x38) << 10);
        int cursor = ((ted[0x0C] & 3) << 8) | ted[0x0D];
        bool blinkOn = blink & 16;
        for (int col = 0; col < 40; col++) {
            int pos = row * 40 + col;
            uint8_t attr = ramAt(uint16_t(mbase + pos)), code = ramAt(uint16_t(mbase + 0x400 + pos));
            uint32_t* p = line + xs + col * 8;
            if (bmm) {
                uint8_t bits = ramAt(uint16_t(bbase + row * 320 + col * 8 + sub));
                uint8_t c1 = uint8_t(((attr & 7) << 4) | (code >> 4)), c0 = uint8_t((attr & 0x70) | (code & 15));
                if (mcm) {
                    uint32_t cols[4] = {bg0, colour(c0), colour(c1), colour(ted[0x16])};
                    for (int k = 0; k < 4; k++) { uint32_t cc = cols[(bits >> (6 - 2 * k)) & 3]; p[2 * k] = p[2 * k + 1] = cc; }
                } else {
                    for (int k = 0; k < 8; k++) p[k] = colour((bits & (0x80 >> k)) ? c1 : c0);
                }
                continue;
            }
            int glyph = code;
            bool reverse = false;
            uint32_t bg = bg0;
            if (ecm) { bg = colour(ted[0x15 + (code >> 6)]); glyph = code & 0x3F; }
            else if (!rvsOff) { reverse = code & 0x80; glyph = code & 0x7F; }
            uint16_t ga = uint16_t(cbase + glyph * 8 + sub);
            uint8_t bits = charRom ? (ga >= 0xC000 ? kernal[ga - 0xC000] : ga >= 0x8000 ? basic[ga - 0x8000] : ramAt(ga))
                                   : ramAt(ga);
            if (pos == cursor && blinkOn) reverse = !reverse;
            if ((attr & 0x80) && !blinkOn) bits = 0;                 // flashing characters
            if (reverse) bits = uint8_t(~bits);
            if (mcm && (attr & 0x08) && !ecm) {
                uint32_t cols[4] = {bg, colour(ted[0x16]), colour(ted[0x17]), colour(attr & 0x77)};
                for (int k = 0; k < 4; k++) { uint32_t cc = cols[(bits >> (6 - 2 * k)) & 3]; p[2 * k] = p[2 * k + 1] = cc; }
            } else {
                uint32_t fg = colour(attr & 0x7F);
                for (int k = 0; k < 8; k++) p[k] = (bits & (0x80 >> k)) ? fg : bg;
            }
        }
    }
    int x0 = cols40 ? 0 : 8, x1 = cols40 ? 320 : 312;
    for (int x = x0; x < x1; x++) out[32 + x] = line[x];
}

// ------------------------------------------------------------------ sound

void Plus4::sample() {
    uint8_t ctl = ted[0x11];
    int vol = std::min(ctl & 15, 8);
    double s = 0;
    int f1 = ted[0x0E] | ((ted[0x12] & 3) << 8), f2 = ted[0x0F] | ((ted[0x10] & 3) << 8);
    int freqs[2] = {f1, f2};
    for (int v = 0; v < 2; v++) {
        bool on = v == 0 ? (ctl & 0x10) : (ctl & 0x60);
        if (!on) continue;
        bool high;
        if (ctl & 0x80) high = true;                                // DA mode: level output (samples)
        else {
            int f = freqs[v];
            double hz = f >= 1023 ? 0 : (double(SINGLE) / 8.0) / (1024 - f);
            double before = phase[v];
            phase[v] += hz / SAMPLE_RATE;
            if (v == 1 && (ctl & 0x40) && !(ctl & 0x20)) {
                // Noise: an 8-bit LFSR stepped on each cycle of voice 2.
                if (int(phase[v]) != int(before)) lfsr = uint8_t((lfsr << 1) | (((lfsr >> 7) ^ (lfsr >> 5) ^ (lfsr >> 4) ^ (lfsr >> 3)) & 1));
                phase[v] -= floor(phase[v]);
                high = lfsr & 1;
            } else {
                phase[v] -= floor(phase[v]);
                high = f >= 1023 ? true : phase[v] < 0.5;
            }
        }
        s += high ? vol * 600.0 : 0;
    }
    double o = s - dcIn + 0.995 * dcOut;
    dcIn = s; dcOut = o;
    if (audioN < audioMax) audioOut[audioN++] = int16_t(std::max(-32000.0, std::min(32000.0, o)));
}

// ------------------------------------------------------------------ frame

void Plus4::typeStep() {
    if (typeQueue.empty() || frames < 150) return;
    uint8_t& n = ramAt(0xEF);
    if (n != 0) return;
    size_t k = std::min<size_t>(8, typeQueue.size());
    for (size_t i = 0; i < k; i++) ramAt(uint16_t(0x527 + i)) = uint8_t(typeQueue[i]);
    n = uint8_t(k);
    typeQueue.erase(0, k);
}

int Plus4::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    audioOut = audio; audioN = 0; audioMax = maxSamples;
    if (!injectPrg.empty() && frames >= injectAt) {
        uint16_t addr = uint16_t(injectPrg[0] | (injectPrg[1] << 8));
        size_t n = injectPrg.size() - 2;
        for (size_t i = 0; i < n; i++) ramAt(uint16_t(addr + i)) = injectPrg[2 + i];
        uint16_t end = uint16_t(addr + n);
        if (addr == 0x1001 || addr == (ramAt(0x2B) | (ramAt(0x2C) << 8))) {
            for (int p : {0x2D, 0x2F, 0x31, 0x9D}) { ramAt(uint16_t(p)) = uint8_t(end); ramAt(uint16_t(p + 1)) = uint8_t(end >> 8); }
            typeQueue = "RUN\r";
        } else {
            typeQueue = "SYS" + std::to_string(addr) + "\r";
        }
        injectPrg.clear();
    }
    typeStep();
    const double samplesPerSingle = double(SAMPLE_RATE) / SINGLE;
    for (int ln = 0; ln < LINES; ln++) {
        line = ln;
        int raster = ((ted[0x0A] & 1) << 8) | ted[0x0B];
        if (ln == raster) { irqFlags |= 0x02; updateIrq(); }
        // CPU time on this line: double clock in the borders, single while the TED fetches the picture.
        bool den = ted[0x06] & 0x10;
        bool display = den && ln >= 4 && ln < 204;
        bool bad = display && ((ln - 1 - (ted[0x06] & 7)) & 7) == 0;
        lineBudget = (ted[0x13] & 0x02) ? 57 : display ? (bad ? 30 : 70) : 109;
        lineCycle = 0;
        while (lineCycle < lineBudget) {
            if (cpu.PC == 0xF04A && romOn && (romBank & 0x0C) == 0 && trapLoad()) { lineCycle += 20; continue; }
            if (cpu.PC == 0xFFD8 && romOn && trapSave()) { lineCycle += 20; continue; }
            if (prn.at(cpu.PC) && romOn && (romBank & 0x0C) == 0 &&
                prn.trap(cpu, [this](uint16_t a) { return read(a); }, [this](uint16_t a, uint8_t v) { write(a, v); }, printer)) { lineCycle += 20; continue; }
            int c = cpu.step();
            lineCycle += c;
            if (serial.enabled) {
                // Each line is 64 us whatever the CPU speed: tick the ACIA in 1/16 us.
                acia.tick(c * 64 * 16 / lineBudget);
                updateIrq();
            }
            timerAcc += c * LINE_SINGLE;
            int singles = timerAcc / lineBudget;
            timerAcc -= singles * lineBudget;
            if (singles) tickTimers(singles);
        }
        lineCycle -= lineBudget;
        renderLine(ln);
        sampleAcc += LINE_SINGLE * samplesPerSingle;
        while (sampleAcc >= 1.0) { sampleAcc -= 1.0; sample(); }
    }
    blink++;
    frames++;
    memcpy(pixels, fb, sizeof fb);
    audioOut = nullptr;
    return audioN;
}

// ------------------------------------------------------------------ loading

// KERNAL LOAD (after the $032E vector): the virtual drive 8 and in-memory programs.
bool Plus4::trapLoad() {
    uint8_t dev = ramAt(0xAE), sa = ramAt(0xAD), len = ramAt(0xAB);
    uint16_t fn = uint16_t(ramAt(0xAF) | (ramAt(0xB0) << 8));
    bool disk = dev >= 8 && dev <= 11 && (!d64.empty() || !vfiles.empty());
    bool tape = dev == 1 && !vfiles.empty();
    if (!disk && !tape) return false;
    std::vector<uint8_t> pat;
    for (int i = 0; i < len; i++) pat.push_back(ramAt(uint16_t(fn + i)));       // names live in RAM under the ROMs
    std::vector<uint8_t> file;
    bool found = false;
    if (!d64.empty() && disk) {
        if (pat.size() == 1 && pat[0] == '$') { file = cbmdisk::directory(d64, 0x1001); found = true; }
        else for (auto& f : cbmdisk::files(d64)) {
            if ((f.type & 7) == 2 && f.data.size() >= 2 && (pat.empty() || cbmdisk::matchName(f.name, pat))) {
                file = f.data; found = true; break;
            }
        }
    }
    if (!found) for (auto& f : vfiles) {
        std::vector<uint8_t> star = {'*'};
        if (pat.empty() || cbmdisk::matchName(f.name, pat) || cbmdisk::matchName(f.name, star)) { file = f.data; found = true; break; }
    }
    auto rts = [&]() {
        uint16_t lo = ram[0x100 | uint8_t(cpu.S + 1)], hi = ram[0x100 | uint8_t(cpu.S + 2)];
        cpu.S += 2;
        cpu.PC = uint16_t(((hi << 8) | lo) + 1);
    };
    if (!found || file.size() < 2) {
        cpu.P |= M6502::FC;
        cpu.A = 4;                                                  // FILE NOT FOUND
        ramAt(0x90) = 0x42;
        rts();
        return true;
    }
    uint16_t start = sa == 0 ? uint16_t(ramAt(0xB4) | (ramAt(0xB5) << 8)) : uint16_t(file[0] | (file[1] << 8));
    size_t n = file.size() - 2;
    if (cpu.A == 0) for (size_t i = 0; i < n; i++) ramAt(uint16_t(start + i)) = file[2 + i];
    uint16_t end = uint16_t(start + n);
    cpu.X = uint8_t(end); cpu.Y = uint8_t(end >> 8);
    ramAt(0x9D) = cpu.X; ramAt(0x9E) = cpu.Y;
    ramAt(0x90) = 0;
    cpu.P &= ~M6502::FC;
    rts();
    return true;
}

// KERNAL SAVE ($FFD8) to the virtual disk drive: the file goes into the .D64.
bool Plus4::trapSave() {
    uint8_t dev = ramAt(0xAE), len = ramAt(0xAB);
    bool tape = dev == 1;
    if (!tape && (dev < 8 || dev > 11 || d64.empty())) return false;
    uint16_t fn = uint16_t(ramAt(0xAF) | (ramAt(0xB0) << 8));
    std::string name;
    for (int i = 0; i < len; i++) name += char(ramAt(uint16_t(fn + i)));
    uint8_t zp = cpu.A;
    uint16_t start = uint16_t(ramAt(zp) | (ramAt(uint8_t(zp + 1)) << 8)), end = uint16_t(cpu.X | (cpu.Y << 8));
    std::vector<uint8_t> data = {uint8_t(start), uint8_t(start >> 8)};
    for (uint32_t a = start; a < end; a++) data.push_back(ramAt(uint16_t(a)));
    int e = 0;
    if (tape) {
        // the tape: a .T64 of the programs on it, this one added at the end
        vfiles.push_back(VFile{name, data});
        tapeDirty = true;
    } else {
        e = cbmdisk::saveFile(d64, name, data);
        if (!e) d64Dirty = true;
    }
    uint16_t lo = ram[0x100 | uint8_t(cpu.S + 1)], hi = ram[0x100 | uint8_t(cpu.S + 2)];
    cpu.S += 2;
    cpu.PC = uint16_t(((hi << 8) | lo) + 1);
    if (e) { cpu.P |= M6502::FC; cpu.A = 5; ramAt(0x90) = 0x80; return true; }
    ramAt(0x90) = 0;
    cpu.P &= ~M6502::FC;
    return true;
}

bool Plus4::load(const uint8_t* data, size_t len, const std::string& ext, bool autoStart, std::string& err) {
    if (ext == "d64") {
        if (len < 174848) { err = "Not a .D64 disk image"; return false; }
        d64.assign(data, data + len);
        d64Dirty = false;
        if (autoStart) {
            reset();
            vfiles.clear();
            typeQueue = "LOAD\"*\",8\rRUN\r";
        }
        return true;
    }
    if (ext == "prg" || ext == "p00") {
        const uint8_t* d = data;
        size_t n = len;
        if (ext == "p00" && len > 26 && memcmp(data, "C64File", 7) == 0) { d += 26; n -= 26; }
        if (n < 3) { err = "Empty program file"; return false; }
        vfiles = {VFile{"PROGRAM", std::vector<uint8_t>(d, d + n)}};
    } else if (ext == "t64") {
        if (len < 64 || memcmp(data, "C64", 3) != 0) { err = "Not a .T64 tape image"; return false; }
        int entries = data[0x22] | (data[0x23] << 8);
        vfiles.clear();
        for (int i = 0; i < entries && 0x40 + (i + 1) * 32 <= int(len); i++) {
            const uint8_t* e = data + 0x40 + i * 32;
            if (e[0] == 0) continue;
            uint16_t start = uint16_t(e[2] | (e[3] << 8)), end = uint16_t(e[4] | (e[5] << 8));
            uint32_t off = e[8] | (e[9] << 8) | (e[10] << 16) | (uint32_t(e[11]) << 24);
            if (off >= len) continue;
            size_t size = end > start ? size_t(end - start) : len - off;
            if (off + size > len) size = len - off;
            std::string name;
            for (int k = 16; k < 32; k++) name += char(e[k]);
            while (!name.empty() && (name.back() == ' ' || uint8_t(name.back()) == 0xA0)) name.pop_back();
            VFile f{name, {uint8_t(start), uint8_t(start >> 8)}};
            f.data.insert(f.data.end(), data + off, data + off + size);
            vfiles.push_back(std::move(f));
        }
        if (vfiles.empty()) { err = "The .T64 file has no programs"; return false; }
        tapeDirty = false;
    } else {
        err = "Unsupported file type: ." + ext;
        return false;
    }
    if (autoStart) {
        reset();
        injectPrg = vfiles[0].data;
        injectAt = 150;
    }
    return true;
}

// The programs on the tape as a .T64.
std::vector<uint8_t> Plus4::tapeImage() {
    if (!tapeDirty) return {};
    std::vector<uint8_t> o(64, 0);
    const char* sig = "C64S tape image file";
    memcpy(o.data(), sig, strlen(sig));
    size_t n = vfiles.size();
    o[0x20] = 0x01; o[0x21] = 0x01;
    o[0x22] = uint8_t(n); o[0x23] = uint8_t(n >> 8);
    o[0x24] = uint8_t(n); o[0x25] = uint8_t(n >> 8);
    for (int i = 0; i < 24; i++) o[0x28 + i] = ' ';
    memcpy(&o[0x28], "KILOBYTE DUO", 12);
    size_t dir = o.size();
    o.resize(dir + n * 32, 0);
    for (size_t i = 0; i < n; i++) {
        const VFile& f = vfiles[i];
        if (f.data.size() < 2) continue;
        uint16_t start = uint16_t(f.data[0] | (f.data[1] << 8));
        uint16_t end = uint16_t(start + f.data.size() - 2);
        uint32_t off = uint32_t(o.size());
        uint8_t* e = &o[dir + i * 32];
        e[0] = 1; e[1] = 0x82;
        e[2] = uint8_t(start); e[3] = uint8_t(start >> 8); e[4] = uint8_t(end); e[5] = uint8_t(end >> 8);
        e[8] = uint8_t(off); e[9] = uint8_t(off >> 8); e[10] = uint8_t(off >> 16); e[11] = uint8_t(off >> 24);
        for (int k = 0; k < 16; k++) e[16 + k] = k < int(f.name.size()) ? uint8_t(f.name[k]) : ' ';
        o.insert(o.end(), f.data.begin() + 2, f.data.end());
    }
    return o;
}

// ------------------------------------------------------------------ state

std::vector<uint8_t> Plus4::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_PLUS4);
    w.u8(uint8_t(model));
    w.u8(cpu.A); w.u8(cpu.X); w.u8(cpu.Y); w.u8(cpu.S); w.u8(cpu.P); w.u16(cpu.PC);
    w.bytes(ram, sizeof ram);
    w.bytes(ted, sizeof ted);
    for (auto t : timer) w.u16(t);
    w.u16(timerLatch);
    for (bool r : timerRun) w.u8(r);
    w.u8(irqFlags); w.u8(romOn); w.u8(romBank); w.u8(portDdr); w.u8(portOut); w.u8(kbdCol); w.u8(kbdLatch);
    return w.v;
}

bool Plus4::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_PLUS4) return false;
    int m = r.u8();
    if (m != MODEL_C16 && m != MODEL_PLUS4) return false;
    model = m;
    cpu.A = r.u8(); cpu.X = r.u8(); cpu.Y = r.u8(); cpu.S = r.u8(); cpu.P = r.u8(); cpu.PC = r.u16();
    r.bytes(ram, sizeof ram);
    r.bytes(ted, sizeof ted);
    for (auto& t : timer) t = r.u16();
    timerLatch = r.u16();
    for (bool& b : timerRun) b = r.u8();
    irqFlags = r.u8(); romOn = r.u8(); romBank = r.u8(); portDdr = r.u8(); portOut = r.u8(); kbdCol = r.u8(); kbdLatch = r.u8();
    updateIrq();
    memset(keys, 0, sizeof keys);
    typeQueue.clear(); injectPrg.clear();
    return r.ok;
}
