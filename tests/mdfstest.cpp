// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// mdfstest: run the SJ MDFS file server box (boot ROM + floppy) headless.
// mdfstest ROM DISC [mcycles] [trace]
#include "../app/src/main/cpp/machines/mdfs/mdfs.h"
#include <cstdlib>
int main(int argc, char** argv) {
    static Mdfs m;
    FILE* f = fopen(argv[1], "rb"); uint8_t r[0x2000]; if (!f || fread(r, 1, 0x2000, f) != 0x2000) return 1; fclose(f); m.loadRom(r, 0x2000);
    f = fopen(argv[2], "rb"); if (!f) return 1; fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    m.floppy[0].data.resize(n); if (fread(m.floppy[0].data.data(), 1, n, f) != size_t(n)) return 1; fclose(f);
    if (getenv("HD")) {
        FILE* h = fopen(getenv("HD"), "rb");
        if (!h) { h = fopen(getenv("HD"), "wb"); std::vector<uint8_t> z(size_t(atoi(getenv("HDMB") ? getenv("HDMB") : "20")) << 20); fwrite(z.data(), 1, z.size(), h); }
        fclose(h);
        if (m.hd.attachFile(getenv("HD"))) { printf("bad HD\n"); return 1; }
        m.scsiTrace = getenv("SCSITRACE") != nullptr;
    }
    long mc = argc > 3 ? atol(argv[3]) : 20;
    m.trace = argc > 4;
    m.sio.txByte = [](int c, uint8_t v) { if (c == 1) { putchar(v); fflush(stdout); } else printf("<A:%02X>", v); };
    static uint32_t ring[4096]; static int rp = 0; static bool done = false;
    if (getenv("STOPAT")) { static unsigned stop = strtoul(getenv("STOPAT"), 0, 16);
        m.pcHook = [&]() { ring[rp++ & 4095] = (m.bankReg << 16) | m.cpu.PC;
            if (!done && m.cpu.PC == stop && m.cycles > atoll(getenv("AFTER") ? getenv("AFTER") : "280000000")) { done = true;
                for (int i = 0; i < 4096; i++) { uint32_t v = ring[(rp + i) & 4095]; static uint32_t last = 0; if ((v & 0xFFFF) - (last & 0xFFFF) > 3 || (v&0xFFFF) < (last&0xFFFF)) printf("%02X:%04X ", v >> 16, v & 0xFFFF); last = v; }
                printf("\n"); FILE* o = fopen("/tmp/mdfsstop.bin", "wb"); fwrite(m.ram.data(), 1, m.ram.size(), o); fclose(o);
                printf("regs AF=%02X%02X BC=%04X DE=%04X HL=%04X IX=%04X IY=%04X SP=%04X bank=%02X\n", m.cpu.A, m.cpu.F, m.cpu.BC, m.cpu.DE, m.cpu.HL, m.cpu.IX, m.cpu.IY, m.cpu.SP, m.bankReg); } }; }
    if (getenv("WATCH")) { static unsigned w = strtoul(getenv("WATCH"), 0, 16); static int nt = atoi(getenv("WN") ? getenv("WN") : "40");
        m.pcHook = [&]() { ring[rp++ & 4095] = (m.bankReg << 16) | m.cpu.PC;
            if (m.cpu.PC == w && m.cycles > 280000000LL) { printf("== %04X at %lld:", w, m.cycles); std::vector<uint32_t> v; uint32_t last = 0;
                for (int i = 0; i < 4096; i++) { uint32_t x = ring[(rp + i) & 4095]; if ((x & 0xFFFF) - (last & 0xFFFF) > 3 || (x&0xFFFF) < (last&0xFFFF)) v.push_back(x); last = x; }
                for (size_t i = v.size() > size_t(nt) ? v.size() - nt : 0; i < v.size(); i++) printf(" %02X:%04X", v[i] >> 16, v[i] & 0xFFFF); printf("\n"); } }; }
    m.parallel = [](uint8_t v) { putchar(v == 0x0D ? '\n' : v); fflush(stdout); };
    m.reset();
    if (getenv("BOOT")) {                                   // the app's way: BOOT=fs|util, NV=settings file
        bool keep = false; uint8_t nv[Mdfs::NV_SIZE];
        if (getenv("NV")) { FILE* n = fopen(getenv("NV"), "rb"); if (n) { keep = fread(nv, 1, sizeof nv, n) == sizeof nv; fclose(n); } }
        if (keep) m.setSettings(nv);
        m.powerOn(std::string(getenv("BOOT")) == "util", keep);
    } else { m.panel = 0x80; m.run(200000); m.panel = 0x84; }
    if (getenv("IOLOG")) m.ioHook = [&](bool o, uint8_t p, uint8_t v) { static int n = 0; if (m.cycles > atoll(getenv("IOLOG")) && n < 3000 && p > 1 && p != 0x3C && p != 0x3D && !(p == 4 && !o && (v == 0x20 || v == 0x22))) { n++; printf("%s %02X=%02X pc=%04X\n", o ? "OUT" : "IN ", p, v, m.cpu.PC); } };
    if (getenv("WW")) { m.watchAddr = strtoul(getenv("WW"), 0, 16); m.watchHook = [&](uint16_t a, uint8_t v) { static int n = 0; if (n++ < 10) printf("write %04X=%02X pc=%04X sp=%04X t=%lld\n", a, v, m.cpu.PC, m.cpu.SP, m.cycles); }; }
    if (getenv("SCSIIO")) m.ioHook = [&](bool o, uint8_t p, uint8_t v) { static int n = 0; static uint8_t last = 0; if (m.cycles < atoll(getenv("SCSIIO"))) return;
        bool show = (o && (p == 0 || (p & 0xBC) == 0x0C || p == 0x6C || p == 0x6D || p == 0x2C || p == 0x2D || p == 0x38)) || (!o && p == 1 && v != last) || (!o && p == 0);
        if (!o && p == 1) last = v;
        if (show && (m.cpu.PC >> 8) != 0x0D && (m.cpu.PC >> 8) != 0x0E && n++ < 300) printf("%s %02X=%02X pc=%04X\n", o ? "OUT" : "IN ", p, v, m.cpu.PC); };
    if (getenv("UTIL")) { m.run(40000000); m.panel = 0x00; m.run(3000000); m.panel = 0x04; }      // held at power on: set up the clock's memory
    for (long i = 0; i < mc * 10; i++) {
        m.run(100000);
        static uint16_t lastPc = 0; static int same = 0;
        static const char* tp = nullptr; static int wait = 0;
        if (getenv("TYPE") && i == atoi(getenv("TAT") ? getenv("TAT") : "900")) tp = getenv("TYPE");
        if (tp && *tp && --wait <= 0) { wait = 2; char ch = *tp++; if (ch == '~') wait = 30; else m.sio.rxQueue[1].push_back(ch == '|' ? '\r' : ch); }
        if (i % 10 == 9 && !getenv("QUIET")) printf("[%ldM] 204E=%02X ctc1=%02X/%d ip=%d iff=%d rtcB=%02X pc=%04X sp=%04X bank=%02X rom=%d fdc st=%02X tr=%d sec=%d drv=%02X\n", (i + 1) / 10, m.ram[0x204E], m.ctc.ctrl[1], m.ctc.count[1], m.ctc.ip[1], m.cpu.iff1, m.rtc.reg[11], m.cpu.PC, m.cpu.SP, m.bankReg, m.romIn, m.fdc.status, m.fdc.track, m.fdc.sector, m.driveReg);
        (void)lastPc; (void)same;
    }
    for (int c = 0; c < 2; c++) { printf("SIO%c wr:", 'A' + c); for (int r = 0; r < 8; r++) printf(" %02X", m.sio.wr[c][r]); printf(" rxq=%zu rr0=%02X ip=%d%d%d\n", m.sio.rxQueue[c].size(), m.sio.rr0[c], m.sio.rxIP[c], m.sio.txIP[c], m.sio.extIP[c]); }
    printf("iff=%d I=%02X im=%d pc=%04X\n", m.cpu.iff1, m.cpu.I, m.cpu.im, m.cpu.PC);
    if (getenv("HD")) m.hd.flushFile(getenv("HD"));
    if (getenv("NV")) { uint8_t nv[Mdfs::NV_SIZE]; m.getSettings(nv); FILE* n = fopen(getenv("NV"), "wb"); fwrite(nv, 1, sizeof nv, n); fclose(n); }
    FILE* o = fopen("/tmp/mdfsram.bin", "wb"); fwrite(m.ram.data(), 1, m.ram.size(), o); fclose(o);
}
