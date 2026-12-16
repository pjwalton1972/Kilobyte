// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
// Hybrid Music 5000, the BBC's wavetable synthesiser on the 1 MHz bus.
//
// 2K of wave RAM, seen a page at a time at &FD00 (JIM) when the page register
// at &FCFF holds &3x (bits 1-3 the page): fourteen 128-byte wavetables, then
// two sets of registers for its sixteen channels (frequency, wavetable,
// amplitude, and a control byte with the stereo position, inversion and
// modulation). A 6 MHz clock goes round the channels, 8 cycles each: each adds
// its 24-bit frequency to its phase and takes a sample from its wavetable,
// sign and magnitude, through a logarithmic ("chord and step") converter. A
// channel set to modulate switches the next one to the other register set
// while its wave is negative or its phase has just wrapped. All sixteen make
// one stereo sample, 46875 a second.
// The way it works, and its converter's and stereo tables, follow BeebEm's
// Music 5000 (Music5000.cpp, Copyright (C) 2016 Mike Wyatt, GNU GPL v2 or
// later): see NOTICES.txt.
#include <cstdint>
#include <cstring>

class Music5000 {
public:
    bool fitted = false;
    uint8_t page = 0;                       // &FCFF
    uint8_t ram[2048] = {};
    uint32_t phase[16] = {};
    int ch = 0, regSet = 0, cycles = 0;
    int accL = 0, accR = 0, outL = 0, outR = 0;

    Music5000() {
        int i = 0;
        static const double BASE[8] = {0, 8.25, 24.75, 57.75, 123.75, 255.75, 519.75, 1047.75};
        for (int c = 0; c < 8; c++) {
            double v = BASE[c], step = 0.5 * (1 << c);
            for (int s = 0; s < 16; s++, v += step) d2a[i++] = int(v * 4);
        }
    }

    void reset() { memset(ram, 0, sizeof ram); memset(phase, 0, sizeof phase); ch = regSet = cycles = 0; accL = accR = outL = outR = 0; page = 0; }

    bool selected() const { return fitted && (page & 0xF0) == 0x30; }
    void writePage(uint8_t v) { if (fitted) page = v; }
    void write(uint16_t a, uint8_t v) { if (selected()) ram[((page & 0x0E) << 7) + (a & 0xFF)] = v; }
    uint8_t read(uint16_t a) const { return ram[((page & 0x0E) << 7) + (a & 0xFF)]; }

    // Run for this many 2 MHz cycles.
    void run(int n) {
        cycles += n * 3;                    // 6 MHz
        while (cycles >= 8) {
            cycles -= 8;
            const uint8_t* r = ram + 0x700 + regSet * 0x80;    // the channel registers: 8 rows of 16
            uint8_t lo = r[ch], wave = r[0x50 + ch], amp = r[0x60 + ch], ctrl = r[0x70 + ch];
            bool wrapped = false;
            if (lo & 1) phase[ch] = 0;
            else {
                phase[ch] += (r[0x20 + ch] << 16) | (r[0x10 + ch] << 8) | lo;
                wrapped = phase[ch] & 0x1000000;
                phase[ch] &= 0xFFFFFF;
            }
            uint8_t d = ram[(wave >> 4) * 128 + ((phase[ch] >> 17) & 0x7F)];
            bool neg = d & 0x80;
            regSet = (ctrl & 0x20) && (neg || wrapped) ? 1 : 0;
            int a = amp > 0x80 ? 0x80 : amp;
            int s = d2a[(d & 0x7F) * a / 0x80];
            if (ctrl & 0x10) neg = !neg;
            if (neg) s = -s;
            static const int L[16] = {0, 0, 0, 0, 0, 0, 0, 0, 100, 100, 100, 83, 67, 50, 33, 17};
            static const int R[16] = {100, 100, 100, 100, 100, 100, 100, 100, 0, 0, 0, 17, 33, 50, 67, 83};
            accL += s * L[ctrl & 15] / 100;
            accR += s * R[ctrl & 15] / 100;
            if (++ch == 16) {
                ch = 0; regSet = 0;
                outL = accL; outR = accR;
                accL = accR = 0;
            }
        }
    }

    // The current sample, both sides together, about -1..1.
    float level() const { return fitted ? (outL + outR) / 65536.0f : 0.0f; }

private:
    int d2a[128];
};
