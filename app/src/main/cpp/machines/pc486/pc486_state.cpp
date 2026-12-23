// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// 486 PC save states: every component writes and reads itself through StateIO.
#include "core/hosttime.h"
#include "pc486.h"
#include "../../core/i387.h"
#include <zlib.h>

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
    if (model >= M586) serialize586(s);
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

void Sb16::serializeMore(StateIO& s) {
    s.v(kind); s.v(tcRate); s.v(byTc); s.v(needRef); s.v(adLevel); s.v(adStep); s.v(adByte); s.v(adLeft);
    s.deque(mpuQ); s.v(mpuUart); s.arr(asp);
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

// Memory, compressed as it goes: a run of (count of pages, 1 if they hold something) and
// those pages' bytes. 256 MB of mostly nothing comes to very little.
static void packRam(std::vector<uint8_t>& out, const uint8_t* ram, uint32_t size) {
    z_stream z{};
    deflateInit(&z, 1);
    std::vector<uint8_t> buf(1u << 18);
    auto put = [&](const void* p, size_t n, int flush) {
        z.next_in = static_cast<Bytef*>(const_cast<void*>(p)); z.avail_in = uInt(n);
        do {
            z.next_out = buf.data(); z.avail_out = uInt(buf.size());
            deflate(&z, flush);
            out.insert(out.end(), buf.data(), buf.data() + (buf.size() - z.avail_out));
        } while (z.avail_out == 0);
    };
    auto empty = [&](uint32_t page) { const uint8_t* p = ram + (size_t(page) << 12); return !p[0] && !memcmp(p, p + 1, 4095); };
    const uint32_t pages = size >> 12;
    for (uint32_t i = 0; i < pages;) {
        uint32_t n = 1, run[2];
        const bool e = empty(i);
        while (i + n < pages && empty(i + n) == e) n++;
        run[0] = n; run[1] = !e;
        put(run, sizeof run, Z_NO_FLUSH);
        if (!e) put(ram + (size_t(i) << 12), size_t(n) << 12, Z_NO_FLUSH);
        i += n;
    }
    put(nullptr, 0, Z_FINISH);
    deflateEnd(&z);
}

// Into memory that's already clear.
static bool unpackRam(const uint8_t* in, size_t len, uint8_t* ram, uint32_t size) {
    z_stream z{};
    if (inflateInit(&z) != Z_OK) return false;
    z.next_in = const_cast<Bytef*>(in); z.avail_in = uInt(len);
    auto get = [&](void* p, size_t n) {
        z.next_out = static_cast<Bytef*>(p); z.avail_out = uInt(n);
        while (z.avail_out) { int r = inflate(&z, Z_NO_FLUSH); if (r != Z_OK) break; }
        return z.avail_out == 0;
    };
    const uint32_t pages = size >> 12;
    bool ok = true;
    for (uint32_t i = 0; ok && i < pages;) {
        uint32_t run[2];
        ok = get(run, sizeof run) && run[0] && run[0] <= pages - i;
        if (ok && run[1]) ok = get(ram + (size_t(i) << 12), size_t(run[0]) << 12);
        if (ok) i += run[0];
    }
    inflateEnd(&z);
    return ok;
}

static constexpr uint32_t MAGIC_486 = 0x36383442, MAGIC_P5 = 0x36383542;     // "B486", "B586"
static constexpr uint32_t VERSION_486 = 3, VERSION_P5 = 1;

// Everything after the memory, both ways.
void Pc486::serialize(StateIO& s, uint32_t version) {
    const bool p5 = board == BOARD_P5;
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
    if (s.saving) com1.save(uart);
    s.bytes(uart);
    if (!s.saving && uart.size() >= size_t(Uart16450::STATE_SIZE)) com1.load(uart.data());
    s.v(com1Irq); s.v(port61); s.v(port92); s.v(postCode); s.v(cfgKey); s.v(cfgPos); s.v(bootCdFirst);
    pci.serialize(s, p5);
    s.v(cpuHz); s.v(now); s.v(pitDone);
    if (p5 || version >= 3) {
        s.v(fdc.rate); s.v(pitBase); s.v(pitFrac); s.arr(joyUntil);
        sb.serializeMore(s);
    } else {
        // The 8254's clock used to be worked out from the cycles since power-on.
        pitBase = uint64_t(double(now) * (Pit8254::HZ / double(cpuHz))); pitFrac = 0;
    }
    pitAt = now;
    if (p5) {
        s.arr(ideEvent); s.v(isaLines); s.v(pciLines);
        for (auto& c : ide) for (auto& d : c.dev) { s.v(d.dma); s.v(d.mwdma); s.v(d.atapiDma); }
    }
}

std::vector<uint8_t> Pc486::saveState() {
    std::vector<uint8_t> out;
    out.reserve(4u << 20);
    StateIO s(out);
    const bool p5 = board == BOARD_P5;
    uint32_t magic = p5 ? MAGIC_P5 : MAGIC_486, version = p5 ? VERSION_P5 : VERSION_486;
    pitRebase();
    s.v(magic); s.v(version); s.v(ramSize);
    if (p5) {
        uint8_t card = voodoo ? 1 : 0;
        s.v(card);
        uint32_t len = 0;
        const size_t at = out.size();
        s.v(len);
        packRam(out, ram.p, ramSize);
        len = uint32_t(out.size() - at - 4);
        memcpy(&out[at], &len, 4);
    } else s.sparse(ram.p, ramSize);
    serialize(s, version);
    return out;
}

bool Pc486::loadState(const uint8_t* data, size_t len) {
    StateIO s(data, len);
    const bool p5 = board == BOARD_P5;
    uint32_t magic = 0, version = 0, size = 0;
    s.v(magic); s.v(version);
    if (p5 ? magic != MAGIC_P5 || version != VERSION_P5 : magic != MAGIC_486 || version < 2 || version > VERSION_486) return false;
    s.v(size);
    if (!s.ok || size < (4u << 20) || size > (256u << 20) || (size & 0xFFFFF)) return false;
    const bool wanted = voodooOn;
    if (p5) { uint8_t card = 0; s.v(card); voodooOn = card != 0; }
    ramSize = size;
    hardReset();                         // memory's clear, and nothing's left over from before
    voodooOn = wanted;                   // (the setting comes back at the next power-on)
    if (ramSize != size) return false;
    memset(ram.p + 0xE0000, 0, 0x20000);     // the reset copied the BIOS there, and blank pages aren't in the state
    if (p5) {
        uint32_t n = 0;
        s.v(n);
        s.ok = s.ok && n <= s.len - s.pos && unpackRam(s.in + s.pos, n, ram.p, ramSize);
        s.pos += n;
    } else s.sparse(ram.p, ramSize);
    if (s.ok) serialize(s, version);
    if (!s.ok || cpuHz < 1000000) { cpuHz = std::max<int64_t>(cpuHz, 66000000); hardReset(); return false; }
    if (!p5) isaLines = uint16_t(pic[0].lines | (pic[1].lines << 8)) & ~4u;
    setClock(cpuHz);
    pendingReset = RESET_NONE;
    setupMaps();
    updateBankMap();
    syncA20();
    ramWritten(0, ramSize);
    // The clock carries on from the host's time.
    time_t t = time(nullptr);
    rtc.seconds = int64_t(t) + hostUtcOffset(t);
    rtc.updateTime();
    return true;
}
