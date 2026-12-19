// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "c128.h"
#include "../../core/state.h"
#include <cstring>

C128::C128(const uint8_t* roms, size_t len) {
    core = std::make_unique<C64>(roms, len, true);
    core->prnOut = &printer;
}

void C128::setKey(int key, bool down) {
    if (key == KEY_4080 || key == KEY_CAPS) {
        // Locking keys: each press toggles.
        int i = key == KEY_4080 ? 0 : 1;
        if (down && !lockDown[i]) {
            if (i == 0) core->key4080 = !core->key4080; else core->capsLock = !core->capsLock;
        }
        lockDown[i] = down;
        return;
    }
    if (key >= KEY_EXT && key < KEY_EXT + 24) {
        int k = (key - KEY_EXT) >> 3, row = (key - KEY_EXT) & 7;
        if (down) core->extKeys[k] |= uint8_t(1 << row); else core->extKeys[k] &= uint8_t(~(1 << row));
        return;
    }
    core->setKey(key, down);
}

int C128::getOption(int id) const {
    if (id == OPT_MODEL) return 128;
    if (id == OPT_TRUE_DRIVE) return -1;
    return core->getOption(id);
}

int C128::runFrame(uint32_t* pixels, int16_t* audio, int maxSamples) {
    core->vdc.setVblank(false);
    // The Swiftlink is the C64 core's: pass the modem's bytes through.
    core->serial.enabled = serial.enabled;
    core->serial.carrier = serial.carrier;
    while (!serial.toMachine.empty()) core->serial.toMachine.push_back(serial.take());
    int n = core->runFrame(vicBuf, audio, maxSamples);
    while (!core->serial.toHost.empty()) { serial.toHost.push_back(core->serial.toHost.front()); core->serial.toHost.pop_front(); }
    core->vdc.setVblank(true);
    if (core->show80()) {
        core->vdc.render(pixels, W, W, H, frames);
    } else {
        for (int y = 0; y < H; y++) {
            const uint32_t* s = vicBuf + y * C64::W;
            uint32_t* d = pixels + y * W;
            for (int x = 0; x < C64::W; x++) d[2 * x] = d[2 * x + 1] = s[x];
        }
    }
    frames++;
    return n;
}

std::vector<uint8_t> C128::saveState() {
    std::vector<uint8_t> s = core->saveState();
    StateWriter w;
    w.u8('C'); w.u8('1'); w.u8('2'); w.u8('8');
    w.u32(uint32_t(s.size()));
    w.bytes(s.data(), s.size());
    return w.v;
}

bool C128::loadState(const uint8_t* data, size_t len) {
    if (len < 8 || memcmp(data, "C128", 4) != 0) return false;
    uint32_t n = data[4] | (data[5] << 8) | (data[6] << 16) | (uint32_t(data[7]) << 24);
    if (8 + size_t(n) > len) return false;
    return core->loadState(data + 8, n);
}
