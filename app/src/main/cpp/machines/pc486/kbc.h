// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// 8042 keyboard controller with a PS/2 keyboard and a PS/2 mouse.
// The keyboard speaks scan code set 2 to the controller, which translates it
// to set 1 (as nearly every PC runs): keys are given here as set 1 codes,
// with 0x100 added for the E0-prefixed ones.
#pragma once
#include <cstdint>
#include <deque>
#include <cmath>

struct Kbc8042 {
    uint8_t cmdByte = 0x45;           // IRQ1 on, system flag, translation
    uint8_t outPort = 0x03;           // bit 0 = not reset, bit 1 = A20
    uint8_t outBuf = 0;
    bool obf = false, auxObf = false;
    bool sysFlag = false;
    bool lastWasCmd = false;
    int pending = 0;                  // command waiting for its data byte
    std::deque<uint8_t> ctrlQ, kbdQ, auxQ;
    int delayUs = 0;                  // time before the next byte can arrive

    // Keyboard device
    bool kbdEnabled = true;
    int kbdExpect = 0;                // keyboard command waiting for data
    uint8_t leds = 0;
    int scanSet = 2;
    // Mouse device
    bool mouseEnabled = false;        // data reporting
    int mouseExpect = 0;
    int mouseRate = 100, mouseRes = 2;
    bool mouseScale21 = false;
    int mouseDx = 0, mouseDy = 0, mouseButtons = 0, mouseSentButtons = 0;
    double mouseTimer = 0;
    uint8_t mouseId = 0;
    int rateSeq[3] = {};

    bool irq1 = false, irq12 = false;
    bool resetRequest = false;

    void reset() {
        cmdByte = 0x45; outPort = 0x03; obf = auxObf = false; sysFlag = false; pending = 0;
        ctrlQ.clear(); kbdQ.clear(); auxQ.clear(); delayUs = 0; kbdEnabled = true; kbdExpect = 0; leds = 0; scanSet = 2;
        mouseEnabled = false; mouseExpect = 0; mouseRate = 100; mouseRes = 2; mouseScale21 = false;
        mouseDx = mouseDy = 0; mouseButtons = mouseSentButtons = 0; mouseId = 0;
        irq1 = irq12 = false; resetRequest = false;
    }

    bool a20() const { return (outPort & 2) != 0; }

    uint8_t status() const {
        return uint8_t((obf ? 1 : 0) | (sysFlag ? 4 : 0) | (lastWasCmd ? 8 : 0) | 0x10 | (auxObf ? 0x20 : 0));
    }

    // A reply from the controller itself: goes out first, whatever is enabled.
    void ctrlReply(uint8_t v) {
        if (obf) { (auxObf ? auxQ : kbdQ).push_front(outBuf); obf = false; auxObf = false; irq1 = irq12 = false; }
        ctrlQ.push_back(v);
        delayUs = 0;
    }

    // Load the output buffer from the queues when it's free.
    void pump() {
        if (obf || delayUs > 0) return;
        if (!ctrlQ.empty()) {
            outBuf = ctrlQ.front(); ctrlQ.pop_front();
            obf = true; auxObf = false;
            if (cmdByte & 1) irq1 = true;
            delayUs = 20;
        } else if (!kbdQ.empty() && !(cmdByte & 0x10)) {
            outBuf = kbdQ.front(); kbdQ.pop_front();
            obf = true; auxObf = false;
            if (cmdByte & 1) irq1 = true;
            delayUs = 120;
        } else if (!auxQ.empty() && !(cmdByte & 0x20)) {
            outBuf = auxQ.front(); auxQ.pop_front();
            obf = true; auxObf = true;
            if (cmdByte & 2) irq12 = true;
            delayUs = 120;
        }
    }

    uint8_t readData() {
        uint8_t v = outBuf;
        obf = false; auxObf = false;
        irq1 = false; irq12 = false;
        return v;
    }

    void tick(int us, double seconds) {
        if (delayUs > 0) delayUs -= us;
        pump();
        // Mouse reports at its sample rate.
        mouseTimer += seconds;
        double period = 1.0 / (mouseRate ? mouseRate : 100);
        if (mouseTimer >= period) {
            mouseTimer = std::fmod(mouseTimer, period);
            if (mouseEnabled && auxQ.size() < 6 && (mouseDx || mouseDy || mouseButtons != mouseSentButtons)) sendMousePacket();
        }
    }

    void sendMousePacket() {
        int dx = mouseDx, dy = -mouseDy;
        int cx = dx < -255 ? -255 : dx > 255 ? 255 : dx;
        int cy = dy < -255 ? -255 : dy > 255 ? 255 : dy;
        mouseDx -= cx; mouseDy += cy;
        uint8_t b0 = uint8_t(0x08 | (mouseButtons & 1) | ((mouseButtons & 2) ? 2 : 0) | ((mouseButtons & 4) ? 4 : 0)
                             | (cx < 0 ? 0x10 : 0) | (cy < 0 ? 0x20 : 0));
        auxQ.push_back(b0); auxQ.push_back(uint8_t(cx)); auxQ.push_back(uint8_t(cy));
        if (mouseId == 3) auxQ.push_back(0);
        mouseSentButtons = mouseButtons;
    }

    void writeCmd(uint8_t v) {
        lastWasCmd = true;
        pending = 0;
        if (v >= 0x20 && v < 0x40) { ctrlReply(v == 0x20 ? cmdByte : 0); pump(); return; }
        if (v >= 0x60 && v < 0x80) { pending = v; return; }
        switch (v) {
        case 0xA1: ctrlReply(0x00); break;
        case 0xA4: ctrlReply(0xF1); break;
        case 0xA7: cmdByte |= 0x20; break;
        case 0xA8: cmdByte &= ~0x20; break;
        case 0xA9: ctrlReply(0x00); break;
        case 0xAA: sysFlag = true; cmdByte |= 0x04; ctrlReply(0x55); break;
        case 0xAB: ctrlReply(0x00); break;
        case 0xAD: cmdByte |= 0x10; break;
        case 0xAE: cmdByte &= ~0x10; break;
        case 0xC0: ctrlReply(0x80); break;
        case 0xD0: ctrlReply(outPort); break;
        case 0xD1: case 0xD2: case 0xD3: case 0xD4: pending = v; break;
        case 0xDD: outPort &= ~2; break;
        case 0xDF: outPort |= 2; break;
        case 0xE0: ctrlReply(0x00); break;
        default:
            if (v >= 0xF0) { if (!(v & 1)) resetRequest = true; }
            break;
        }
        // Controller replies take priority over anything waiting.
        delayUs = 0;
        pump();
    }

    void writeData(uint8_t v) {
        lastWasCmd = false;
        if (pending) {
            int p = pending; pending = 0;
            if (p == 0x60) { cmdByte = v; if (v & 4) sysFlag = true; }
            else if (p > 0x60 && p < 0x80) {}
            else if (p == 0xD1) { outPort = uint8_t(v | 1); if (!(v & 1)) resetRequest = true; }
            else if (p == 0xD2) ctrlQ.push_back(v);
            else if (p == 0xD3) auxQ.push_back(v);
            else if (p == 0xD4) mouseCommand(v);
            pump();
            return;
        }
        // To the keyboard (which also turns it back on).
        cmdByte &= ~0x10;
        keyboardCommand(v);
        pump();
    }

    void keyboardCommand(uint8_t v) {
        if (kbdExpect) {
            int e = kbdExpect; kbdExpect = 0;
            if (e == 0xED) { leds = v; kbdQ.push_back(0xFA); return; }
            if (e == 0xF0) {
                kbdQ.push_back(0xFA);
                if (v == 0) kbdQ.push_back(uint8_t((cmdByte & 0x40) ? (scanSet == 1 ? 0x43 : scanSet == 2 ? 0x41 : 0x3F) : scanSet));
                else if (v <= 3) scanSet = v;
                return;
            }
            if (e == 0xF3) { kbdQ.push_back(0xFA); return; }
        }
        switch (v) {
        case 0xED: case 0xF0: case 0xF3: kbdExpect = v; kbdQ.push_back(0xFA); break;
        case 0xEE: kbdQ.push_back(0xEE); break;
        case 0xF2: kbdQ.push_back(0xFA); kbdQ.push_back(0xAB); kbdQ.push_back((cmdByte & 0x40) ? 0x41 : 0x83); break;
        case 0xF4: kbdEnabled = true; kbdQ.push_back(0xFA); break;
        case 0xF5: kbdEnabled = false; kbdQ.push_back(0xFA); break;
        case 0xF6: kbdEnabled = true; kbdQ.push_back(0xFA); break;
        case 0xFE: kbdQ.push_back(0xFE); break;
        case 0xFF: kbdQ.clear(); kbdEnabled = true; scanSet = 2; kbdQ.push_back(0xFA); kbdQ.push_back(0xAA); break;
        default: kbdQ.push_back(0xFA); break;
        }
    }

    void mouseCommand(uint8_t v) {
        if (mouseExpect) {
            int e = mouseExpect; mouseExpect = 0;
            if (e == 0xF3) {
                mouseRate = v;
                rateSeq[0] = rateSeq[1]; rateSeq[1] = rateSeq[2]; rateSeq[2] = v;
                auxQ.push_back(0xFA);
                return;
            }
            if (e == 0xE8) { mouseRes = v & 3; auxQ.push_back(0xFA); return; }
        }
        switch (v) {
        case 0xFF: auxQ.clear(); mouseEnabled = false; mouseRate = 100; mouseRes = 2; mouseId = 0; auxQ.push_back(0xFA); auxQ.push_back(0xAA); auxQ.push_back(0x00); break;
        case 0xF6: mouseEnabled = false; mouseRate = 100; mouseRes = 2; auxQ.push_back(0xFA); break;
        case 0xF5: mouseEnabled = false; auxQ.push_back(0xFA); break;
        case 0xF4: mouseEnabled = true; mouseDx = mouseDy = 0; auxQ.push_back(0xFA); break;
        case 0xF3: case 0xE8: mouseExpect = v; auxQ.push_back(0xFA); break;
        case 0xF2: auxQ.push_back(0xFA); auxQ.push_back(mouseId); break;
        case 0xE9:
            auxQ.push_back(0xFA);
            auxQ.push_back(uint8_t((mouseEnabled ? 0x20 : 0) | (mouseScale21 ? 0x10 : 0) | (mouseButtons & 1 ? 4 : 0) | (mouseButtons & 2 ? 1 : 0)));
            auxQ.push_back(uint8_t(mouseRes)); auxQ.push_back(uint8_t(mouseRate));
            break;
        case 0xE6: mouseScale21 = false; auxQ.push_back(0xFA); break;
        case 0xE7: mouseScale21 = true; auxQ.push_back(0xFA); break;
        case 0xEB: auxQ.push_back(0xFA); sendMousePacket(); break;
        default: auxQ.push_back(0xFA); break;
        }
    }

    // A key from the host: set 1 make code (0x100+ for E0 keys), 0x200 Pause, 0x201 Print Screen.
    void key(int code, bool down) {
        if (!kbdEnabled) return;
        if (code == 0x200) {
            if (down) for (uint8_t b : { 0xE1, 0x1D, 0x45, 0xE1, 0x9D, 0xC5 }) kbdQ.push_back(b);
            return;
        }
        if (code == 0x201) {
            if (down) { kbdQ.push_back(0xE0); kbdQ.push_back(0x2A); kbdQ.push_back(0xE0); kbdQ.push_back(0x37); }
            else { kbdQ.push_back(0xE0); kbdQ.push_back(0xB7); kbdQ.push_back(0xE0); kbdQ.push_back(0xAA); }
            return;
        }
        if (kbdQ.size() > 32) return;
        if (code & 0x100) kbdQ.push_back(0xE0);
        kbdQ.push_back(uint8_t((code & 0x7F) | (down ? 0 : 0x80)));
    }

    void mouse(int dx, int dy, int buttons) {
        mouseDx += dx; mouseDy += dy; mouseButtons = buttons;
        if (mouseDx > 2000) mouseDx = 2000; if (mouseDx < -2000) mouseDx = -2000;
        if (mouseDy > 2000) mouseDy = 2000; if (mouseDy < -2000) mouseDy = -2000;
    }
};
