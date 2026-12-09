// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// 486 PC save states: every component writes and reads itself through StateIO.
#include "pc486.h"
#include "../../core/i387.h"

void CpuX86::serialize(StateIO& s) {
    s.arr(r); s.v(eip); s.v(eflags);
    for (auto& g : seg) s.v(g);
    s.v(gdtr); s.v(idtr); s.v(ldtr); s.v(tr);
    s.v(cr0); s.v(cr2); s.v(cr3); s.v(cr4); s.arr(dr);
    s.v(cpl); s.v(halted); s.v(nmiPending); s.v(nmiBlocked); s.v(inhibitIrq);
    s.v(a20Mask); s.v(model); s.v(totalCycles);
    bool hasFpu = fpu != nullptr;
    s.v(hasFpu);
    if (hasFpu) {
        if (!fpu) fpu = new I387(this);
        fpu->serialize(s);
    }
    if (!s.saving) { setCpl(cpl); excDepth = -1; flushTlb(); }
}

void I387::serialize(StateIO& s) {
    s.v(cw); s.v(sw); s.arr(tag); s.v(top);
    s.v(fip); s.v(fdp); s.v(fcs); s.v(fds); s.v(fop);
    uint8_t size = sizeof(F);
    s.v(size);
    for (auto& x : st) {
        if (size == sizeof(F)) s.v(x);
        else { uint8_t junk[16]; s.raw(junk, size > 16 ? 16 : size); x = 0; }
    }
}

void Opl3::serialize(StateIO& s) {
    for (auto& o : op) s.v(o);
    for (auto& c : ch) s.v(c);
    s.raw(regs, sizeof regs);
    s.v(opl3); s.v(fourOp); s.v(rhythm); s.v(depthAm); s.v(depthVib); s.v(nts); s.v(rhythmKeys);
    s.v(waveformSelect); s.v(stat); s.v(timer1); s.v(timer2); s.v(timerCtl); s.v(t1Acc); s.v(t2Acc);
    s.v(egCounter); s.v(tremoloPos); s.v(vibratoPos); s.v(noise);
}

void Sb16::serialize(StateIO& s) {
    s.v(irqLine); s.arr(mixer); s.deque(outQ);
    s.v(cmd); s.v(need); s.v(got); s.arr(args); s.arr(oplAddr); s.v(resetDelay); s.v(testReg); s.v(speaker);
    s.v(active); s.v(paused); s.v(autoInit); s.v(is16); s.v(stereo); s.v(isSigned); s.v(exitAuto);
    s.v(rate); s.v(blockLen); s.v(left); s.v(phase); s.v(curL); s.v(curR); s.v(directLevel);
    s.v(irq8); s.v(irq16); s.v(blockSize);
    opl.serialize(s);
}

void Vga::serialize(StateIO& s) {
    s.sparse(mem.data(), mem.size());
    s.v(misc); s.v(seqIndex); s.arr(seq); s.v(crtcIndex); s.arr(crtc); s.v(gcIndex); s.arr(gc);
    s.v(attrIndex); s.arr(attr); s.v(attrFlip);
    s.v(dacMask); s.v(dacReadIndex); s.v(dacWriteIndex); s.v(dacState); s.v(dacComp);
    s.raw(dac, sizeof dac);
    s.v(featureCtl); s.arr(latch); s.arr(dispi); s.v(dispiIndex); s.v(frameCount);
    if (!s.saving) { for (int i = 0; i < 256; i++) dacUpdate(i); bankChanged = true; }
}

void IdeChannel::serialize(StateIO& s) {
    s.v(control); s.v(irqLine); s.v(bmCmd); s.v(bmStatus); s.v(bmPrd);
    for (auto& d : dev) {
        s.v(d.cyls); s.v(d.heads); s.v(d.spt); s.v(d.curHeads); s.v(d.curSpt); s.v(d.multiple);
        s.v(d.error); s.v(d.feature); s.v(d.nsect); s.v(d.sector); s.v(d.lcyl); s.v(d.hcyl); s.v(d.select); s.v(d.status);
        s.v(d.hobNsect); s.v(d.hobSector); s.v(d.hobLcyl); s.v(d.hobHcyl);
        s.v(d.bufPos); s.v(d.bufLen); s.v(d.cmd); s.v(d.remainingSectors); s.v(d.lba); s.v(d.irqPending);
        if (d.bufLen < 0 || d.bufLen > int(sizeof d.buf)) { s.ok = false; return; }
        s.raw(d.buf, size_t(d.bufLen));
        s.arr(d.packet); s.v(d.senseKey); s.v(d.asc); s.v(d.ascq); s.v(d.mediaChanged); s.v(d.trayOpen);
        s.v(d.atapiLba); s.v(d.atapiSectors); s.v(d.atapiChunk); s.v(d.byteLimit);
        s.v(d.playing); s.v(d.paused); s.v(d.playLba); s.v(d.playEnd);
        if (!s.saving) d.audioPos = 2352;
    }
}

static void kbcState(StateIO& s, Kbc8042& k) {
    s.v(k.cmdByte); s.v(k.outPort); s.v(k.outBuf); s.v(k.obf); s.v(k.auxObf); s.v(k.sysFlag); s.v(k.lastWasCmd);
    s.v(k.pending); s.deque(k.ctrlQ); s.deque(k.kbdQ); s.deque(k.auxQ); s.v(k.delayUs);
    s.v(k.kbdEnabled); s.v(k.kbdExpect); s.v(k.leds); s.v(k.scanSet);
    s.v(k.mouseEnabled); s.v(k.mouseExpect); s.v(k.mouseRate); s.v(k.mouseRes); s.v(k.mouseScale21);
    s.v(k.mouseButtons); s.v(k.mouseSentButtons); s.v(k.mouseId); s.v(k.irq1); s.v(k.irq12);
    if (!s.saving) { k.mouseDx = k.mouseDy = 0; k.resetRequest = false; }
}

static void fdcState(StateIO& s, Fdc82077& f) {
    for (auto& d : f.drives) {
        s.bytes(d.data, 4u << 20);
        s.v(d.cyls); s.v(d.heads); s.v(d.spt); s.v(d.cyl); s.v(d.changed); s.v(d.dirty);
    }
    s.v(f.dor); s.arr(f.cmd); s.v(f.cmdLen); s.v(f.cmdPos); s.arr(f.res); s.v(f.resLen); s.v(f.resPos);
    s.v(f.irqLine); s.v(f.resetSenses); s.v(f.st0); s.v(f.intPending); s.v(f.irqDelayUs); s.v(f.configure); s.v(f.locked);
}

static void dmaState(StateIO& s, Dma8237& d) {
    for (auto& c : d.ch) s.v(c);
    s.arr(d.mask); s.arr(d.status); s.arr(d.request); s.arr(d.flip); s.arr(d.cmd); s.arr(d.pageExtra); s.v(d.temp);
}

std::vector<uint8_t> Pc486::saveState() {
    std::vector<uint8_t> out;
    out.reserve(4u << 20);
    StateIO s(out);
    uint32_t magic = 0x36383442;   // "B486"
    uint32_t version = 2;
    s.v(magic); s.v(version);
    s.v(ramSize);
    s.sparse(ram.data(), ram.size());
    cpu.serialize(s);
    for (auto& p : pic) s.v(p);
    s.v(pit); s.v(rtc);
    dmaState(s, dma);
    kbcState(s, kbc);
    vga.serialize(s);
    for (auto& c : ide) c.serialize(s);
    fdcState(s, fdc);
    sb.serialize(s);
    nic.serialize(s);
    std::vector<uint8_t> uart;
    com1.save(uart);
    s.bytes(uart);
    s.v(com1Irq); s.v(port61); s.v(port92); s.v(postCode); s.v(cfgKey); s.v(cfgPos); s.v(bootCdFirst);
    for (auto& f : pci) s.raw(f.cfg, 256);
    s.v(pciAddr); s.v(cpuHz); s.v(now); s.v(pitDone);
    return out;
}

bool Pc486::loadState(const uint8_t* data, size_t len) {
    StateIO s(data, len);
    uint32_t magic = 0, version = 0;
    s.v(magic); s.v(version);
    if (magic != 0x36383442 || version != 2) return false;
    uint32_t size = 0;
    s.v(size);
    if (!s.ok || size < (4u << 20) || size > (256u << 20)) return false;
    if (size != ramSize) { ramSize = size; ram.assign(ramSize, 0); setupMaps(); }
    s.sparse(ram.data(), ram.size());
    cpu.serialize(s);
    for (auto& p : pic) s.v(p);
    s.v(pit); s.v(rtc);
    dmaState(s, dma);
    kbcState(s, kbc);
    vga.serialize(s);
    for (auto& c : ide) c.serialize(s);
    fdcState(s, fdc);
    sb.serialize(s);
    nic.serialize(s);
    std::vector<uint8_t> uart;
    s.bytes(uart);
    if (uart.size() >= size_t(Uart16450::STATE_SIZE)) com1.load(uart.data());
    s.v(com1Irq); s.v(port61); s.v(port92); s.v(postCode); s.v(cfgKey); s.v(cfgPos); s.v(bootCdFirst);
    for (auto& f : pci) s.raw(f.cfg, 256);
    s.v(pciAddr); s.v(cpuHz); s.v(now); s.v(pitDone);
    if (!s.ok) { hardReset(); return false; }
    com1.setup(&serial, double(cpuHz));
    setupMaps();
    updateBankMap();
    syncA20();
    // The clock carries on from the host's time.
    time_t t = time(nullptr);
    struct tm lt;
    localtime_r(&t, &lt);
    rtc.seconds = int64_t(t) + lt.tm_gmtoff;
    rtc.updateTime();
    return true;
}
