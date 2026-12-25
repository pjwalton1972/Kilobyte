// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Apple's Screamer (an AWACS with more to it), the sound chip on the "davbus" of the G3 Macs: 16-bit stereo, played
// from memory by DMA channel 10 (8800) at its own rate. Recording (channel 12, 8900) hears silence, but has
// to run all the same: Mac OS times the chip with it as it starts.
// OpenBIOS doesn't know of it, so its place in the device tree is added here too, by a line of Forth put in the way of
// one that the firmware runs once it has found the I/O chip. The firmware's file is as it came; this is done in memory.
#include "imac.h"
#include <algorithm>

enum : uint32_t { ROM_AT = 0xFFF00000u, SCRIPT_AT = 0xC0000u };

static const char TREE[] = R"(0 to my-self
base @ hex
" /pci@f2000000/mac-io@c/interrupt-controller" find-package drop
" /pci@f2000000/mac-io@c" find-device
new-device
 " davbus" device-name
 encode-int " interrupt-parent" property
 " soundbus" encode-string " device_type" property
 " davbus" encode-string " compatible" property
 14000 encode-int 1000 encode-int encode+ 8800 encode-int encode+ 100 encode-int encode+ 8900 encode-int encode+ 100 encode-int encode+ " reg" property
 18 encode-int 1 encode-int encode+ 9 encode-int encode+ 0 encode-int encode+ a encode-int encode+ 0 encode-int encode+ " interrupts" property
 1 encode-int " #address-cells" property
 0 encode-int " #size-cells" property
 new-device
  " sound" device-name
  " soundchip" encode-string " device_type" property
  " awacs" encode-string " screamer" encode-string encode+ " compatible" property
  " 343S0184" encode-string " model" property
  0 encode-int " reg" property
  5 encode-int " device-id" property
  106b encode-int " vendor-id" property
  ffffbf4d dup dup encode-int " icon-id" property encode-int " info-id" property drop
  ffffac98 encode-int " name-id" property
  3 encode-int 2b110000 encode-int encode+ 56220000 encode-int encode+ ac440000 encode-int encode+ " sample-rates" property
  20 encode-int " sample-frame-size" property
  10 encode-int " sample-precisions" property
  1 encode-int " object-model-version" property
  0 encode-int " #-detects" property
  0 encode-int " #-features" property
  1 encode-int " #-inputs" property
  1 encode-int " #-outputs" property
  " input index 0 model NoInput" encode-string
  " output device-mask 0 device-match 0 icon-id -16563 index 0 name-id -20525 port-connection 2 port-type 0x6973706B model OutputPort" encode-string encode+ " sound-objects" property
 finish-device
finish-device
device-end
base !
)";

void IMac::addSound() {
    // lis r3,.. and addi r3,r3,.. giving the address of the string "0 to my-self"
    static const char OLD[] = "0 to my-self";
    auto it = std::search(rom.begin(), rom.end(), OLD, OLD + sizeof OLD);
    if (it == rom.end()) return;
    const uint32_t va = ROM_AT + uint32_t(it - rom.begin()), to = ROM_AT + SCRIPT_AT;
    auto w = [&](size_t a) { return uint32_t(rom[a]) << 24 | uint32_t(rom[a + 1]) << 16 | uint32_t(rom[a + 2]) << 8 | rom[a + 3]; };
    auto half = [&](size_t a, uint32_t v) { rom[a + 2] = uint8_t(v >> 8); rom[a + 3] = uint8_t(v); };
    for (size_t a = 4; a + 4 <= SCRIPT_AT; a += 4) {
        if (w(a) != (0x38630000u | (va & 0xFFFF))) continue;
        for (size_t b = a - 4; b + 64 > a; b -= 4) if (w(b) == (0x3C600000u | ((va + 0x8000) >> 16))) {
            half(b, (to + 0x8000) >> 16); half(a, to & 0xFFFF);
            std::copy_n(TREE, sizeof TREE, rom.begin() + SCRIPT_AT);
            return;
        }
    }
}

// ---------------------------------------------------------------- the chip

static const int RATES[8] = { 44100, 29400, 22050, 17640, 14700, 11025, 8820, 7350 };

void Screamer::reset() { *this = Screamer{}; }
int Screamer::rate() const { return RATES[control >> 8 & 7]; }

uint32_t Screamer::read(uint32_t o) {
    switch (o >> 4) {
    case 0: return control;
    case 1: return codec & ~0x01000000u;                     // never busy
    case 2: return (r[7] & 1) ? 0x400000u | uint32_t(r[r[7] >> 1 & 7]) << 4 : 0x403100u;     // a register read back, or: ready, Screamer, by Crystal
    case 4: return byteSwap;
    case 5: return frames;
    default: return 0;
    }
}

void Screamer::write(uint32_t o, uint32_t v) {
    switch (o >> 4) {
    case 0: control = v; break;
    case 1: codec = v; r[v >> 12 & 7] = uint16_t(v & 0xFFF); break;
    case 4: byteSwap = v; break;
    case 5: frames = v; break;
    default: break;
    }
}

// How loud, 0 to 256: 16 steps of 1.5 dB for each side, from the speaker's or the headphones' setting, whichever is on and louder.
int Screamer::gain(int side) const {
    static const int STEP[16] = { 256, 215, 181, 153, 128, 108, 91, 76, 64, 54, 45, 38, 32, 27, 23, 19 };
    int g = 0;
    if (!(r[1] & 0x80)) g = STEP[r[4] >> (side ? 0 : 6) & 15];
    if (!(r[1] & 0x200)) g = std::max(g, STEP[r[2] >> (side ? 0 : 6) & 15]);
    return g;
}

// Samples as they're played, turned to the host's rate.
void Screamer::play(const uint8_t* p, int n) {
    const int gl = gain(0), gr = gain(1); const uint32_t step = uint32_t(uint64_t(rate()) * 65536 / Machine::SAMPLE_RATE);
    for (int i = 0; i < n; i++, p += 4) {
        const int l = int16_t(byteSwap & 1 ? p[0] | p[1] << 8 : p[0] << 8 | p[1]), q = int16_t(byteSwap & 1 ? p[2] | p[3] << 8 : p[2] << 8 | p[3]);
        const int32_t s = (l * gl + q * gr) >> 9;            // both sides, in mono
        while (phase < 65536) { if (out.size() < 8192) out.push_back(int16_t(last + int32_t((int64_t(s - last) * phase) >> 16))); phase += step; }
        phase -= 65536; last = s;
    }
}

// A new sound waits until there's a whole frame of it and a little more in hand, so that it has no gap in it later.
void Screamer::mix(int32_t* to, int n) {
    const bool playing = dma[0].at != ~0ull;
    if (!going && playing && int(out.size()) < n + 96) return;
    const int have = std::min(n, int(out.size()));
    for (int i = 0; i < have; i++) { to[i * 2] += out[size_t(i)]; to[i * 2 + 1] += out[size_t(i)]; }
    out.erase(out.begin(), out.begin() + have);
    going = playing || !out.empty();
}

void Screamer::serialize(StateIO& s) { s.v(control); s.v(codec); s.v(byteSwap); s.v(frames); s.arr(r); s.arr(dma); s.v(phase); s.v(last); if (!s.saving) { out.clear(); going = false; } }
