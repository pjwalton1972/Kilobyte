// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "plexus.h"
#include "../../core/state.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {
// MMU access flags (the RWX bits in a page entry disable that access when set)
constexpr uint32_t ACC_SYS = 0x1, ACC_R = 0x80000000u, ACC_W = 0x40000000u, ACC_X = 0x20000000u;
// Access errors latched in the CSR
constexpr int ERR_OK = 0, ERR_U = 1, ERR_A = 2, ERR_MBTO = 4, ERR_AJOB = 8;
// Interrupt levels and vectors
constexpr int LVL_UART = 5, LVL_JOB = 4, LVL_DMA = 2, LVL_MBERR = 1, LVL_SCSI = 3, LVL_PARITY = 7, LVL_CLOCK = 6;
constexpr int VEC_SCSI_SPURIOUS = 0x60, VEC_SCSI_SELECTI = 0x61, VEC_SCSI_RESELECT = 0x62, VEC_SCSI_PARITY = 0x64,
              VEC_SCSI_POINTER = 0x68, VEC_PARITY = 0x41, VEC_CLOCK = 0x83, VEC_MBERR = 0x7F, VEC_DMA = 0xC2, VEC_JOB = 0xC1;
// CSR registers (byte offsets)
constexpr uint32_t CSR_SC_C = 0x06, CSR_SC_P = 0x0A, CSR_SC_R = 0x0E, CSR_ERR = 0x14, CSR_MISC = 0x16,
                   CSR_KILL = 0x18, CSR_MAPID = 0x1E;
constexpr uint16_t MISC_CINTJEN = 0x4, MISC_CINTDEN = 0x8, MISC_HOLDMBUS = 0x20, MISC_TBUSY = 0x80, MISC_ENMAP = 0x100,
                   MISC_DIAGMB = 0x200, MISC_DIAGPESC = 0x400, MISC_DIAGPL = 0x800, MISC_DIAGPH = 0x1000,
                   MISC_SCSIDL = 0x2000, MISC_BOOTJOB = 0x4000, MISC_BOOTDMA = 0x8000;
constexpr uint16_t KILL_INT_DMA = 0x4, KILL_INT_JOB = 0x8;
constexpr uint16_t ERR_AS26 = 0x8000, ERR_SOOPS = 0x4000, ERR_UBE_DMA = 0x1000, ERR_ABE_DMA = 0x0800,
                   ERR_AERR_JOB = 0x0080, ERR_DERR_JOB = 0x0040, ERR_MBTO_BIT = 0x0020, ERR_UBE_JOB = 0x0010,
                   ERR_ABE_JOB = 0x0008;
// SCSI register bits
constexpr int O_IOPTR = 0x8000, O_MSGPTR = 0x4000, O_CDPTR = 0x2000, O_SRAM = 0x1000, O_ARB = 0x0100,
              O_SCSIREQ = 0x0080, O_SCSIMSG = 0x0040, O_SCSIRST = 0x0020, O_SCSIIO = 0x0010, O_SCSICD = 0x0008,
              O_SCSIBSY = 0x0200, O_SELENA = 0x0400, O_SCSIACK = 0x0002, O_AUTOXFR = 0x0001;
constexpr int I_NSCPERR = 0x2000, I_NSCBERR = 0x1000, I_BSY = 0x0200, I_REQ = 0x0080, I_MSG = 0x0040,
              I_IO = 0x0010, I_CD = 0x0008, I_ACK = 0x0002;
constexpr int DIAG_LATCH = 1, DIAG_PARITY = 2;
enum { ST_BUS_FREE, ST_SELECT, ST_RESELECT, ST_DIN, ST_DIN_RCV, ST_DOUT, ST_DOUT_FIN, ST_STATUS, ST_MSGIN, ST_SELECT_NODEV };
enum { DEV_DATA_IN, DEV_DATA_OUT, DEV_STATUS, DEV_ERR };
// UART registers
constexpr int U_INTCTL = 2, U_STAT0 = 7, U_STAT1 = 8, U_DATA = 9, U_VECT = 12;
// Clock registers
constexpr int C_SECS = 0, C_SECALARM = 1, C_MINS = 2, C_MINALARM = 3, C_HRS = 4, C_HRALARM = 5, C_DAY = 6,
              C_DATE = 7, C_MONTH = 8, C_YEAR = 9, C_REGA = 10, C_REGB = 11, C_REGC = 12, C_REGD = 13;

const uint8_t RTCRAM_DEFAULT[64] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x04, 0x20,
    0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0x00, 0x32, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
};
const uint8_t SENSE[18] = {0x80};

enum Dev { D_NONE, D_ROM17, D_ROM15, D_MAPPER, D_UART, D_SCSI, D_MBIO, D_MBMEM, D_SRAM, D_RTC, D_RTCRAM, D_CSR, D_MMIO };
Dev findDev(uint32_t a) {
    if (a < 0x808000) return D_ROM17;
    if (a < 0x810000) return D_ROM15;
    if (a >= 0x900000 && a < 0x904000) return D_MAPPER;
    if (a >= 0xA00000 && a < 0xA40000 && (a & 0xFFFF) < 0x40) return D_UART;
    if (a >= 0xA70000 && a < 0xA70004) return D_SCSI;
    if (a >= 0xB00000 && a < 0xB80000) return D_MBIO;
    if (a >= 0xB80000 && a < 0xC00000) return D_MBMEM;
    if (a >= 0xC00000 && a < 0xC04000) return D_SRAM;
    if (a >= 0xD00000 && a < 0xD0001C) return D_RTC;
    if (a >= 0xD0001C && a < 0xD00080) return D_RTCRAM;
    if (a >= 0xE00000 && a < 0xE00020) return D_CSR;
    if (a >= 0xE00020 && a < 0xE00200) return D_MMIO;
    return D_NONE;
}
}

Plexus::Plexus(const uint8_t* roms, size_t len) : cpu{M68000(&bus[0]), M68000(&bus[1])} {
    memset(u17, 0xFF, sizeof u17); memset(u15, 0xFF, sizeof u15); memset(font, 0, sizeof font);
    if (len >= 0x8000) memcpy(u17, roms, 0x8000);
    if (len >= 0x10000) memcpy(u15, roms + 0x8000, 0x8000);
    if (len >= 0x10800) memcpy(font, roms + 0x10000, 0x800);
    for (int i = 0; i < 2; i++) { bus[i].m = this; bus[i].id = i; cpu[i].m68010 = true; }
    memcpy(rtcRam, RTCRAM_DEFAULT, sizeof rtcRam);
    reset();
}

void Plexus::reset() {
    std::fill(ram.begin(), ram.end(), 0);
    memset(sram, 0, sizeof sram);
    memset(desc, 0, sizeof desc);
    memset(csr, 0, sizeof csr);
    memset(vectors, 0, sizeof vectors);
    memset(uart, 0, sizeof uart);
    memset(rtc, 0, sizeof rtc);
    rtcUs = rtcIntrUs = rtcIntrMax = 0;
    rtcSanitize();
    scsi = Scsi{};
    mapId = 0; mapperOn = false; forceA23 = 3; parityForce = 0; parityCount = 0; mbDiag = false;
    memset(parityErr, 0, sizeof parityErr);
    keyQueue.clear();
    termReset();
    for (int i = 0; i < 2; i++) {
        curCpu = i;
        cpu[i].setIpl(0);
        cpu[i].reset();
        cpuInReset[i] = false;
        carry[i] = 0;
    }
    curCpu = 0;
}

// ------------------------------------------------------------------ memory

uint32_t Plexus::access(int id, uint32_t a, int size, bool write, uint32_t v) {
    CpuBus& b = bus[id];
    uint8_t fc = b.fc;
    a &= 0xFFFFFF;
    if (forceA23 & (1 << id)) a |= 0x800000;
    if (mapperOn) {
        uint32_t flags = write ? ACC_W : ACC_R;
        if ((fc & 3) == 2) flags = ACC_X;
        if (fc & 4) flags |= ACC_SYS;
        int r = mapAccess(a, flags);
        if (r != ERR_OK) { accessError(id, r, a, write); b.busError = true; return size == 2 ? 0xFFFF : 0xFF; }
    }
    if (a < 0x800000) {
        if (write) parityWrite(a, size); else parityCheck(id, a, size);
        uint32_t p = (mapperOn ? mapAddr(a, write, fc & 4) : a) & ramMask;
        if (size == 2) {
            if (write) { ram[p] = uint8_t(v >> 8); ram[p + 1] = uint8_t(v); return 0; }
            return uint32_t(ram[p] << 8 | ram[p + 1]);
        }
        if (write) { ram[p] = uint8_t(v); return 0; }
        return ram[p];
    }
    return device(id, a, size, write, v, fc);
}

uint32_t Plexus::device(int id, uint32_t a, int size, bool write, uint32_t v, uint8_t fc) {
    Dev d = findDev(a);
    bool handled = d == D_UART ? size == 1 : d == D_MMIO ? size == 2 : d != D_NONE;
    if (!handled) return write ? 0 : size == 2 ? 0xBEEF : 0x5A;
    // Only RAM is open to user programs on the JOB processor.
    if (id == 1 && !(fc & 4)) {
        accessError(1, ERR_AJOB, a, false);
        accessError(1, ERR_A, a, false);
        bus[id].busError = true;
        return size == 2 ? 0xFFFF : 0xFF;
    }
    switch (d) {
        case D_ROM17: case D_ROM15: {
            if (write) return 0;
            const uint8_t* r = d == D_ROM17 ? u17 : u15;
            uint32_t o = a & 0x7FFF;
            return size == 2 ? uint32_t(r[o] << 8 | r[(o + 1) & 0x7FFF]) : r[o];
        }
        case D_MAPPER: {
            uint32_t o = a - 0x900000;
            if (size == 2) { if (write) { mapperWrite16(o, uint16_t(v)); return 0; } return mapperRead16(o); }
            uint16_t w = mapperRead16(o & ~1u);
            if (!write) return (o & 1) ? (w & 0xFF) : (w >> 8);
            w = (o & 1) ? uint16_t((w & 0xFF00) | (v & 0xFF)) : uint16_t((w & 0xFF) | ((v << 8) & 0xFF00));
            mapperWrite16(o & ~1u, w);
            return 0;
        }
        case D_UART: {
            int n = (a >> 16) & 3;
            if (write) { uartWrite(n, a & 0x3F, uint8_t(v)); return 0; }
            return uartRead(n, a & 0x3F);
        }
        case D_SCSI: {
            uint32_t o = a & 3;
            if (size == 2) {
                if (write) { scsi.buf[o] = uint8_t(v >> 8); scsi.buf[(o + 1) & 3] = uint8_t(v); return 0; }
                return uint32_t(scsi.buf[o] << 8 | scsi.buf[(o + 1) & 3]);
            }
            if (write) { scsi.buf[o] = uint8_t(v); return 0; }
            return scsi.buf[o];
        }
        case D_MBIO:
            if (mbDiag) return 0;
            mbusError(a - 0xB00000, !write, true);
            return 0;
        case D_MBMEM: {
            // Multibus is little-endian: words pass straight through, bytes land at address ^ 1.
            uint32_t o = a - 0xB80000;
            if (write) {
                if (!(csr[CSR_MISC / 2] & MISC_HOLDMBUS)) return 0;       // the bus isn't ours
                csr[CSR_MISC / 2] |= MISC_TBUSY;
                if (!mbDiag) return 0;
                int r;
                if (size == 1) r = dmaWrite((o + 0x780000) ^ 1, uint8_t(v));
                else r = dmaWrite(o + 0x780000, uint8_t(v >> 8)) + dmaWrite(o + 0x780001, uint8_t(v));
                if (r < 0) mbusError(o, false, false);
                return 0;
            }
            if (!mbDiag) return 0;
            mbusError(o, true, true);
            return 0;
        }
        case D_SRAM: {
            uint32_t o = a & 0x3FFF;
            if (size == 2) {
                if (write) { sram[o] = uint8_t(v >> 8); sram[o + 1] = uint8_t(v); return 0; }
                return uint32_t(sram[o] << 8 | sram[o + 1]);
            }
            if (write) { sram[o] = uint8_t(v); return 0; }
            return sram[o];
        }
        case D_RTC: {
            uint32_t o = a - 0xD00000 + (size == 2 ? 1 : 0);
            if (write) { rtcWrite(o, uint8_t(v)); return 0; }
            return rtcRead(o);
        }
        case D_RTCRAM: {
            uint32_t o = (a - 0xD0001C + (size == 2 ? 1 : 0)) / 2;
            if (write) { rtcRam[o & 63] = uint8_t(v); return 0; }
            return rtcRam[o & 63];
        }
        case D_CSR: {
            uint32_t o = a - 0xE00000;
            if (size == 2) { if (write) { csrWrite16(o, uint16_t(v)); return 0; } return csrRead16(o); }
            if (write) {
                if (o & 1) csrWrite16(o - 1, uint16_t(v & 0xFF)); else csrWrite16(o, uint16_t(v << 8));
                return 0;
            }
            return (o & 1) ? (csrRead16(o - 1) & 0xFF) : (csrRead16(o) >> 8);
        }
        case D_MMIO:
            mmioWrite(a - 0xE00020);           // reads and writes both pulse the line
            return 0;
        default:
            return 0;
    }
}

// SCSI DMA and the Multibus loopback: system-space accesses through the MMU.
int Plexus::dmaRead(uint32_t a) {
    a &= 0xFFFFFF;
    if (mapAccess(a, ACC_R | ACC_SYS) != ERR_OK) return -1;
    if (a < 0x800000) return ram[(mapperOn ? mapAddr(a, false, true) : a) & ramMask];
    return int(device(0, a, 1, false, 0, 5));
}

int Plexus::dmaWrite(uint32_t a, uint8_t v) {
    a &= 0xFFFFFF;
    if (mapAccess(a, ACC_W | ACC_SYS) != ERR_OK) return -1;
    if (a < 0x800000) { ram[(mapperOn ? mapAddr(a, true, true) : a) & ramMask] = v; return 0; }
    device(0, a, 1, true, v, 5);
    return 0;
}

// ------------------------------------------------------------------ MMU

int Plexus::mapAccess(uint32_t a, uint32_t flags) const {
    if (a >= 0x800000) return (flags & ACC_SYS) ? ERR_OK : ERR_A;    // I/O and ROM: system only
    int p = int(a >> 12);
    if (flags & ACC_SYS) p += 2048;
    uint32_t ac = (uint32_t(desc[p].w1) << 16) | desc[p].w0;
    uint32_t fault = ac & flags & (ACC_R | ACC_W | ACC_X);
    int uid = (ac >> 8) & 0xFF;
    if (!(flags & ACC_SYS) && uid != mapId) fault = uint32_t(uid << 8 | 0xFF);
    // The first 8 bytes stay writable in system mode: UNIX writes them while page 0
    // is protected, and nothing found so far explains how the real one allows it.
    if (p == 2048 && a < 8) fault &= ~ACC_W;
    if (!fault) return ERR_OK;
    return (fault & 0xFF00) ? ERR_U : ERR_A;
}

uint32_t Plexus::mapAddr(uint32_t a, bool write, bool sys) {
    int p = int(a >> 12) + (sys ? 2048 : 0);
    desc[p].w0 |= 2;                                   // referenced
    if (write) desc[p].w0 |= 1;                        // altered
    uint32_t phys = (a & 0xFFF) | (uint32_t(desc[p].w1 & 0x1FFF) << 12);
    return phys & 0x7FFFFF;
}

void Plexus::mapperWrite16(uint32_t off, uint16_t v) {
    if (curCpu == 0) return;                           // only the JOB processor may change the map
    uint32_t w = off / 2;
    if (w & 1) desc[(w / 2) & 4095].w1 = v; else desc[(w / 2) & 4095].w0 = v;
}

uint16_t Plexus::mapperRead16(uint32_t off) const {
    uint32_t w = off / 2;
    return (w & 1) ? desc[(w / 2) & 4095].w1 : desc[(w / 2) & 4095].w0;
}

// ------------------------------------------------------------------ parity diagnostics

void Plexus::parityCheck(int id, uint32_t a, int len) {
    if (parityCount == 0 || a >= 0x80000) return;
    int v = 0;
    for (uint32_t x = a; x < a + uint32_t(len); x++)
        for (auto e : parityErr) if (e == (x | 0x80000000u)) v |= (x & 1) ? 2 : 1;
    if (v) {
        raiseInt(VEC_PARITY, LVL_PARITY, id);
        csr[0] &= uint16_t(~((1 << 12) | (1 << 13)));
        if (v & 2) csr[0] |= 1 << 12;
        if (v & 1) csr[0] |= 1 << 13;
    }
}

void Plexus::parityWrite(uint32_t a, int len) {
    if (parityCount == 0 && parityForce == 0) return;
    if (a >= 0x80000) return;
    for (uint32_t x = a; x < a + uint32_t(len); x++) {
        bool bad = (!(x & 1) && (parityForce & 1)) || ((x & 1) && (parityForce & 2));
        if (bad) {
            for (auto& e : parityErr) {
                if (e == (x | 0x80000000u)) break;
                if (!(e & 0x80000000u)) { e = x | 0x80000000u; parityCount++; break; }
            }
        } else {
            for (auto& e : parityErr) if (e == (x | 0x80000000u)) { e = 0; parityCount--; }
        }
    }
}

// ------------------------------------------------------------------ interrupts

void Plexus::updateIpl(int c) {
    int hi = 0;
    for (int i = 0x10; i < 256; i++) hi = std::max(hi, int(vectors[c][i]));
    cpu[c].setIpl(hi);
}

void Plexus::raiseInt(int vector, int level, int c) {
    if (vectors[c][vector] == level) return;
    vectors[c][vector] = uint8_t(level);
    updateIpl(c);
    endSlice = true;                                   // let the other side see it
}

int Plexus::iack(int id, int level) {
    int r = 0xF;                                       // uninitialised interrupt
    for (int i = 0x10; i < 256; i++) if (vectors[id][i] == level) r = i;
    if (level == LVL_UART) vectors[id][r] = 0;         // what really clears it is unknown
    updateIpl(id);
    return r;
}

void Plexus::raiseRtcInt() {
    if (csr[CSR_MISC / 2] & MISC_CINTDEN) raiseInt(VEC_CLOCK, LVL_CLOCK, 0);
    if (csr[CSR_MISC / 2] & MISC_CINTJEN) raiseInt(VEC_CLOCK, LVL_CLOCK, 1);
}

// ------------------------------------------------------------------ CSR

bool Plexus::cpuIsReset(int id) const {
    bool r = csr[CSR_KILL / 2] & (1 << id);
    return id == 1 ? !r : r;                           // the JOB processor's kill line is active low
}

void Plexus::accessError(int id, int type, uint32_t addr, bool write) {
    uint16_t v = 0;
    if (id == 0) {
        if (type & ERR_U) v |= ERR_UBE_DMA;
        if (type & ERR_A) v |= ERR_ABE_DMA;
    } else {
        if (type & ERR_U) v |= ERR_UBE_JOB;
        if (type & ERR_A) v |= ERR_ABE_JOB;
        if (type & ERR_AJOB) v |= ERR_AERR_JOB;
    }
    if (type & ERR_MBTO) {
        v |= ERR_MBTO_BIT;
        if (mbDiag) {
            csr[2] = uint16_t((addr >> 11) & 0xFE);
            if (!write) csr[2] |= 1;
        }
    }
    csr[CSR_ERR / 2] |= v;
}

void Plexus::mbusError(uint32_t addr, bool read, bool busErr) {
    accessError(1, ERR_MBTO, addr & 0xFFFFFF, !read);
    if (mbDiag && !read) raiseInt(VEC_MBERR, LVL_MBERR, 1);
    if (busErr) bus[curCpu].busError = true;
}

void Plexus::csrUpdateScsi() {
    csr[CSR_SC_C / 2] = uint16_t(scsi.bytecount >> 16);
    csr[CSR_SC_C / 2 + 1] = uint16_t(scsi.bytecount);
    csr[CSR_SC_P / 2] = uint16_t(scsi.pointer >> 16);
    csr[CSR_SC_P / 2 + 1] = uint16_t(scsi.pointer);
}

void Plexus::csrWrite16(uint32_t a, uint16_t val) {
    a &= 0x1E;
    csrUpdateScsi();
    if (a == 0) return;                                // parity latch: read only
    if (a == CSR_SC_C || a == CSR_SC_C + 2) {
        csr[a / 2] = val;
        scsi.bytecount = int(((uint32_t(csr[CSR_SC_C / 2]) << 16) + csr[CSR_SC_C / 2 + 1]) & 0xFFFFFF);
    } else if (a == CSR_SC_P || a == CSR_SC_P + 2) {
        csr[a / 2] = val;
        scsi.pointer = int(((uint32_t(csr[CSR_SC_P / 2]) << 16) + csr[CSR_SC_P / 2 + 1]) & 0xFFFFFF);
        scsi.ptrMsb = scsi.pointer & 1;
    } else if (a == CSR_SC_R) {
        scsiSetReg(val);
    } else if (a == CSR_MISC) {
        mapperOn = !(val & MISC_ENMAP);
        if (!(val & MISC_HOLDMBUS)) val &= uint16_t(~MISC_TBUSY); else val |= MISC_TBUSY;
        scsi.diag = ((val & MISC_SCSIDL) ? 0 : DIAG_LATCH) | ((val & MISC_DIAGPESC) ? DIAG_PARITY : 0);
        forceA23 = ((val & MISC_BOOTDMA) ? 0 : 1) | ((val & MISC_BOOTJOB) ? 0 : 2);
        parityForce = ((val & MISC_DIAGPL) ? 1 : 0) | ((val & MISC_DIAGPH) ? 2 : 0);
        mbDiag = val & MISC_DIAGMB;
    } else if (a == CSR_KILL) {
        val &= 0x43;
    } else if (a == CSR_ERR) {
        val = csr[a / 2];
    } else if (a == CSR_MAPID) {
        mapId = uint8_t(val);
    }
    csr[a / 2] = val;
}

uint16_t Plexus::csrRead16(uint32_t a) {
    a &= 0x1E;
    csrUpdateScsi();
    if (a == CSR_SC_R) return uint16_t(scsi.reg);
    uint16_t r = csr[a / 2];
    if (a == CSR_KILL && curCpu == 1) r |= 0x80;      // "you are the JOB processor"
    return r;
}

void Plexus::mmioWrite(uint32_t off) {
    switch (off + 0x20) {
        case 0x020: raiseInt(VEC_MBERR, 0, 0); raiseInt(VEC_MBERR, 0, 1); break;                 // multibus error
        case 0x040: csr[CSR_SC_R / 2] |= I_NSCPERR; raiseInt(VEC_SCSI_PARITY, 0, 0); break;      // SCSI parity
        case 0x060: csr[CSR_KILL / 2] &= uint16_t(~KILL_INT_JOB); raiseInt(VEC_JOB, 0, 1); break;
        case 0x080: csr[CSR_KILL / 2] |= KILL_INT_JOB; raiseInt(VEC_JOB, LVL_JOB, 1); break;
        case 0x0A0: csr[CSR_KILL / 2] &= uint16_t(~KILL_INT_DMA); raiseInt(VEC_DMA, 0, 0); break;
        case 0x0C0: csr[CSR_KILL / 2] |= KILL_INT_DMA; raiseInt(VEC_DMA, LVL_DMA, 0); break;
        case 0x0E0: raiseInt(VEC_CLOCK, 0, 1); break;
        case 0x100: raiseInt(VEC_CLOCK, 0, 0); break;
        case 0x120: csr[CSR_ERR / 2] &= uint16_t(~(ERR_UBE_JOB | ERR_ABE_JOB | ERR_MBTO_BIT | ERR_DERR_JOB | ERR_AERR_JOB)); break;
        case 0x140: csr[CSR_ERR / 2] &= uint16_t(~(ERR_UBE_DMA | ERR_ABE_DMA | ERR_AS26 | ERR_SOOPS)); break;
        case 0x160: raiseInt(VEC_PARITY, 0, 0); raiseInt(VEC_PARITY, 0, 1); break;
        case 0x1A0:
            csr[CSR_SC_R / 2] |= I_NSCBERR;
            for (int i = 0; i < 16; i++) if (i != 4) raiseInt(VEC_SCSI_SPURIOUS + i, 0, 0);
            break;
        default: break;
    }
}

// ------------------------------------------------------------------ UARTs (MK68564)

void Plexus::uartPoll(int n, int ch) {
    if (n == 0 && ch == 0 && serial.pending()) {            // tty1: the WiFi modem
        uart[n].rx[ch] = serial.take();
        uart[n].hasRx[ch] = 1;
        return;
    }
    if (n != 0 || ch != 1 || keyQueue.empty()) return;     // the console: UART A channel B
    uart[n].rx[ch] = keyQueue.front();
    keyQueue.pop_front();
    uart[n].hasRx[ch] = 1;
}

void Plexus::uartCheckInts(int n) {
    Uart& u = uart[n];
    bool need = false;
    int ch = 0;
    for (int c = 0; c < 2; c++) {
        if ((u.regs[c][U_INTCTL] & 0x18) && u.hasRx[c] && (!(u.regs[c][0] & 1) || u.loopUs[c] == 0)) { need = true; ch = c; }
    }
    if (need != u.intRaised) {
        if (need) {
            int vect = u.regs[0][U_VECT];
            if ((u.regs[0][U_INTCTL] & 4) || (u.regs[1][U_INTCTL] & 4)) vect = (vect & ~7) | (ch ? 2 : 6);
            raiseInt(vect, LVL_UART, 0);
        }
        u.intRaised = need;
    }
}

void Plexus::uartWrite(int n, uint32_t off, uint8_t v) {
    Uart& u = uart[n];
    int addr = int(off / 2), ch = (addr >> 4) & 1, a = addr & 0xF;
    if (a == U_DATA) {
        if (u.regs[ch][0] & 1) {                       // loopback: the character comes back later
            u.hasRx[ch] = 1; u.rx[ch] = v; u.loopUs[ch] = 80;
        } else if (n == 0 && ch == 1) {
            termPut(v);
        } else if (n == 0 && ch == 0) {
            serial.send(v);
        }
    } else if (a == U_VECT) {
        u.regs[0][a] = u.regs[1][a] = v;
    }
    u.regs[ch][a] = v;
    uartCheckInts(n);
}

uint8_t Plexus::uartRead(int n, uint32_t off) {
    Uart& u = uart[n];
    int addr = int(off / 2), ch = (addr >> 4) & 1, a = addr & 0xF;
    bool loop = u.regs[ch][0] & 1;
    if (!loop && !u.hasRx[ch]) uartPoll(n, ch);
    uint8_t r = u.regs[ch][a];
    if (a == U_STAT0) {
        r = 0;
        if (u.loopUs[ch] == 0) r |= 4;                // transmit buffer empty
        if (u.hasRx[ch] && u.loopUs[ch] == 0) r |= 3; // character available, interrupt pending
    } else if (a == U_STAT1) {
        r = u.rx[ch] == 0x3E ? 0x11 : 0x41;           // what the diagnostics expect
    } else if (a == U_DATA) {
        u.hasRx[ch] = 0;
        r = u.rx[ch];
    }
    uartCheckInts(n);
    return r;
}

void Plexus::uartTick(int n, int us) {
    Uart& u = uart[n];
    for (int c = 0; c < 2; c++)
        if (u.hasRx[c] && u.loopUs[c]) u.loopUs[c] = std::max(0, u.loopUs[c] - us);
    if (n == 0 && (u.regs[1][U_INTCTL] & 0x18) && !u.hasRx[1]) uartPoll(0, 1);
    if (n == 0 && (u.regs[0][U_INTCTL] & 0x18) && !u.hasRx[0]) uartPoll(0, 0);
    uartCheckInts(n);
}

// ------------------------------------------------------------------ clock (MC146818)

void Plexus::rtcSanitize() {
    if (rtc[C_SECS] >= 60) rtc[C_SECS] = 0;
    if (rtc[C_MINS] >= 60) rtc[C_MINS] = 0;
    if (rtc[C_HRS] >= 24) rtc[C_HRS] = 0;
    if (rtc[C_DAY] == 0) rtc[C_DAY] = 1;
    if (rtc[C_DAY] > 7) rtc[C_DAY] = 7;
    if (rtc[C_DATE] == 0) rtc[C_DATE] = 1;
    if (rtc[C_DATE] > 31) rtc[C_DATE] = 31;
    if (rtc[C_MONTH] == 0) rtc[C_MONTH] = 1;
    if (rtc[C_MONTH] > 12) rtc[C_MONTH] = 12;
    if (rtc[C_YEAR] > 99) rtc[C_YEAR] = 0;
}

void Plexus::rtcWrite(uint32_t off, uint8_t val) {
    int a = int(off / 2);
    if (a > C_REGD) return;
    if (a <= C_YEAR && (rtc[C_REGB] & 1)) val = uint8_t((val >> 4) * 10 + (val & 15));
    if (a == C_REGA) {
        val &= 0x7F;
        static const int periodUs[16] = {0, 3906, 7812, 122, 244, 488, 976, 1953, 3906, 7812, 15625, 31250, 62500, 125000, 250000, 500000};
        if ((val & 0x70) == 0x20) rtcIntrMax = periodUs[val & 15];
        else if ((val & 0x70) == 0) rtcIntrMax = 0;
    }
    if (a != C_REGC && a != C_REGD) rtc[a] = val;
    if (!(rtc[C_REGB] & 0x80)) rtcSanitize();
}

uint8_t Plexus::rtcRead(uint32_t off) {
    int a = int(off / 2);
    if (a > C_REGD) return 0;
    uint8_t r = rtc[a];
    if (a <= C_YEAR && (rtc[C_REGB] & 1)) r = uint8_t((r / 10) * 16 + r % 10);
    if (a == C_REGC) rtc[a] = 0;
    if (a == C_REGD) rtc[a] = 0x80;
    return r;
}

void Plexus::rtcTick(int us) {
    rtcUs += us;
    while (rtcUs > 1000000) {
        if (!(rtc[C_REGB] & 0x80)) {
            rtc[C_REGC] |= 0x10;
            if (++rtc[C_SECS] >= 60) { rtc[C_SECS] = 0; rtc[C_MINS]++; }
            if (rtc[C_MINS] >= 60) { rtc[C_MINS] = 0; rtc[C_HRS]++; }
            if (rtc[C_HRS] >= 24) { rtc[C_HRS] = 0; rtc[C_DAY]++; rtc[C_DATE]++; }
            if (rtc[C_DAY] >= 8) rtc[C_DAY] = 1;
            static const int dim[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
            int month = std::min(std::max(int(rtc[C_MONTH]), 1), 12);
            if (rtc[C_DATE] > dim[month - 1]) { rtc[C_DATE] = 1; rtc[C_MONTH]++; }
            if (rtc[C_MONTH] >= 13) { rtc[C_MONTH] = 1; rtc[C_YEAR]++; }
            if (rtc[C_SECS] == rtc[C_SECALARM] && rtc[C_MINS] == rtc[C_MINALARM] && rtc[C_HRS] == rtc[C_HRALARM])
                rtc[C_REGC] |= 0x20;
        }
        rtcUs -= 1000000;
    }
    rtcIntrUs += us;
    if (rtcIntrMax && rtcIntrUs > rtcIntrMax) {
        rtcIntrUs %= rtcIntrMax;
        rtc[C_REGC] |= 0x40;
        if (rtc[C_REGB] & 0x08) raiseRtcInt();
    }
}

// ------------------------------------------------------------------ SCSI

void Plexus::scsiPointerInt(int flags, bool on) {
    raiseInt(VEC_SCSI_POINTER | (7 ^ flags), on ? LVL_SCSI : 0, 0);
}

void Plexus::scsiSetReg(uint32_t val) {
    Scsi& s = scsi;
    uint32_t orival = val;
    if (val & O_SCSIRST) {
        // The diagnostics drive the bus by hand with RST held; the target stays off it.
        s.state = ST_BUS_FREE;
        if (val & O_ARB) raiseInt(VEC_SCSI_SELECTI, LVL_SCSI, 0);
        if (!(val & O_SCSIBSY)) val &= ~uint32_t(O_AUTOXFR);
        if (val & O_SCSIREQ) {
            int flag = int(val & (O_SCSIIO | O_SCSICD | O_SCSIMSG));
            int wanted = 0;
            if (val & O_IOPTR) wanted |= O_SCSIIO;
            if (val & O_CDPTR) wanted |= O_SCSICD;
            if (val & O_MSGPTR) wanted |= O_SCSIMSG;
            if ((s.lastReq & O_SCSICD) && (val & O_SCSIMSG)) wanted &= ~O_SCSIMSG;
            if (flag != wanted) {
                flag ^= wanted;
                int v = VEC_SCSI_POINTER;
                if (!(flag & O_SCSIMSG)) v |= 4;
                if (!(flag & O_SCSICD)) v |= 2;
                if (!(flag & O_SCSIIO)) v |= 1;
                raiseInt(v, LVL_SCSI, 0);
                val &= ~uint32_t(O_AUTOXFR);
            } else {
                if (flag & O_SCSIIO) {
                    if (s.bytecount > 0) {
                        if (s.ptrMsb) {
                            s.pointer &= ~1; s.ptrMsb = 0;
                            if (val & O_SRAM) {
                                dmaWrite(uint32_t(s.pointer), 0); dmaWrite(uint32_t(s.pointer + 1), uint8_t(s.stashed));
                                dmaWrite(uint32_t(s.pointer + 2), 0); dmaWrite(uint32_t(s.pointer + 3), s.buf[3]);
                                s.pointer += 4;
                            } else {
                                dmaWrite(uint32_t(s.pointer), uint8_t(s.stashed)); dmaWrite(uint32_t(s.pointer + 1), s.buf[3]);
                                s.pointer += 2;
                            }
                        } else {
                            s.stashed = s.buf[3]; s.ptrMsb = 1;
                        }
                    }
                } else {
                    s.buf[3] = uint8_t(dmaRead(uint32_t(s.pointer + s.ptrMsb)));
                    if (s.diag & DIAG_LATCH) s.buf[3] = 3;
                    if (s.bytecount >= 0) {
                        if (s.ptrMsb) { s.pointer &= ~1; s.ptrMsb = 0; s.pointer += 2; }
                        else s.ptrMsb = 1;
                    }
                }
                val |= I_ACK;
                if (s.diag & DIAG_PARITY) raiseInt(VEC_SCSI_PARITY, LVL_SCSI, 0);
                s.lastReq = int(val);
            }
            if (s.bytecount > 0) s.bytecount--;
        } else {
            if ((orival & O_SCSIBSY) && (s.reg & O_MSGPTR)) val |= O_MSGPTR;
            val &= ~uint32_t(I_ACK);
        }
        s.reg = int(val);
        return;
    }
    if ((val & O_ARB) && (s.state == ST_BUS_FREE || s.state == ST_MSGIN)) {
        s.state = ST_SELECT;
        s.timeoutUs = 500;
    } else if (s.state == ST_SELECT_NODEV) {
        s.state = ST_BUS_FREE;
    } else if ((val & O_SELENA) && s.state == ST_SELECT) {
        int db = s.buf[0] & (0xFF - 8);                // 3 is our own id
        for (int i = 0; i < 8; i++) { if (db & 1) s.selected = i; db >>= 1; }
        if (hasDev(s.selected)) { s.state = ST_RESELECT; s.timeoutUs = 50; }
        else { s.state = ST_SELECT_NODEV; s.timeoutUs = 500; }
    } else if ((val & O_AUTOXFR) && (val & O_CDPTR) && (s.state == ST_SELECT || s.state == ST_RESELECT)) {
        if (s.bytecount > 10) s.bytecount = 10;
        for (int i = 0; i < s.bytecount; i++) s.cmd[i] = uint8_t(dmaRead(uint32_t(s.pointer++)));
        int dir = DEV_STATUS;
        if (hasDev(s.selected)) dir = hdCommand(s.cmd, s.bytecount);
        s.buf[2] = 0; s.buf[3] = uint8_t((1 << s.selected) | (1 << 3));
        val |= I_REQ;
        if (dir == DEV_DATA_IN) {
            val |= O_SCSIIO; val &= ~uint32_t(O_SCSICD);
            s.state = ST_DIN;
        } else if (dir == DEV_DATA_OUT) {
            val &= ~uint32_t(O_SCSIIO | O_SCSICD);
            s.state = ST_DOUT;
        } else {
            int status = 0;
            if (s.bytecount) { dmaWrite(uint32_t(s.pointer++), uint8_t(status)); s.bytecount--; }
            s.buf[2] = 0; s.buf[3] = uint8_t(status);
            val |= O_SCSIIO | O_SCSICD;
            s.state = ST_STATUS;
        }
        s.timeoutUs = 50;
    } else if ((val & O_AUTOXFR) && (val & O_IOPTR) && s.state == ST_DIN) {
        int len = hasDev(s.selected) ? hdDataIn(databuf.data(), s.bytecount) : 0;
        for (int i = 0; i < len; i++) { dmaWrite(uint32_t(s.pointer++), databuf[i]); s.bytecount--; }
        val |= O_SCSICD | O_SCSIIO | O_CDPTR | O_SRAM;
        s.buf[2] = 0; s.buf[3] = hasDev(s.selected) ? 0 : 1;
        s.state = ST_DIN_RCV;
        s.timeoutUs = 50;
    } else if ((val & O_AUTOXFR) && s.state == ST_DIN_RCV) {
        val |= O_SCSIIO | O_SCSICD | O_CDPTR;
        val &= ~uint32_t(O_IOPTR);
        s.state = ST_STATUS;
    } else if ((val & O_AUTOXFR) && s.state == ST_DOUT) {
        int len = std::min(s.bytecount, int(databuf.size()));
        for (int i = 0; i < len; i++) { databuf[i] = uint8_t(dmaRead(uint32_t(s.pointer++))); s.bytecount--; }
        if (hasDev(s.selected)) hdDataOut(databuf.data(), len);
        val |= O_SCSICD | O_SCSIIO | O_CDPTR | O_SRAM;
        s.buf[2] = 0; s.buf[3] = hasDev(s.selected) ? 0 : 1;
        s.state = ST_DOUT_FIN;
        s.timeoutUs = 50;
    } else if ((val & O_AUTOXFR) && s.state == ST_DOUT_FIN) {
        val |= O_SCSICD | O_SCSIIO | O_CDPTR | O_SRAM;
        s.state = ST_STATUS;
        s.timeoutUs = 50;
    } else if ((val & O_AUTOXFR) && s.state == ST_STATUS) {
        val |= O_SCSIREQ | I_MSG | O_SRAM | O_CDPTR;
        val &= ~uint32_t(O_SCSICD) | O_SCSIIO;
        s.state = ST_MSGIN;
        s.timeoutUs = 2;
    } else if (s.state == ST_MSGIN) {
        val &= ~uint32_t(I_ACK | I_IO | I_CD | I_MSG | I_BSY);
        val |= I_ACK;
        s.buf[2] = 0; s.buf[3] = 0;                    // command complete
        s.state = ST_BUS_FREE;
        s.timeoutUs = 2;
    } else if (s.state == ST_BUS_FREE) {
        val &= ~uint32_t(I_REQ | I_ACK | I_IO | I_CD | I_MSG | I_BSY | O_AUTOXFR);
    }
    if (s.state == ST_MSGIN || s.state == ST_SELECT_NODEV) {
        val &= ~uint32_t(I_BSY);
    } else if (s.state != ST_BUS_FREE && hasDev(s.selected)) {
        if (val & I_ACK) val &= ~uint32_t(I_REQ); else val |= I_REQ;
        val |= I_BSY;
    } else {
        val &= ~uint32_t(I_REQ | I_BSY);
    }
    if (orival == O_SCSIACK || orival == O_SCSICD || orival == O_SCSIMSG || orival == O_SCSIIO || orival == O_SCSIREQ)
        val = orival;
    s.reg = int(val);
    scsiInterrupts();
}

void Plexus::scsiInterrupts() {
    int st = scsi.timeoutUs ? -1 : scsi.state;
    raiseInt(VEC_SCSI_SELECTI, (st == ST_SELECT || st == ST_SELECT_NODEV) ? LVL_SCSI : 0, 0);
    raiseInt(VEC_SCSI_RESELECT, st == ST_RESELECT ? LVL_SCSI : 0, 0);
    scsiPointerInt(1, st == ST_DIN);
    scsiPointerInt(0, st == ST_DOUT);
    scsiPointerInt(1 | 2, st == ST_STATUS || st == ST_DIN_RCV || st == ST_DOUT_FIN);
    scsiPointerInt(1 | 4 | 2, st == ST_MSGIN);
    if (st == ST_MSGIN) scsiSetReg(uint32_t(scsi.reg));
}

void Plexus::scsiTick(int us) {
    if (!scsi.timeoutUs) return;
    scsi.timeoutUs -= us;
    if (scsi.timeoutUs <= 0) { scsi.timeoutUs = 0; scsiInterrupts(); }
}

// The OMTI 5200 bridge and its disk, as far as UNIX needs them.
int Plexus::hdCommand(const uint8_t* cd, int len) {
    if (len < 6 || len > 10) return DEV_ERR;
    memcpy(hdCmd, cd, size_t(len));
    switch (cd[0]) {
        case 0x03: case 0x08: return DEV_DATA_IN;      // request sense, read
        case 0x0A: case 0x15: case 0xC2: return DEV_DATA_OUT;   // write, mode select, OMTI configure
        default: return DEV_STATUS;                    // test unit ready, rezero...
    }
}

int Plexus::hdDataIn(uint8_t* msg, int buflen) {
    if (hdCmd[0] == 0x03) {
        int n = hdCmd[4] ? hdCmd[4] : 4;
        n = std::min({n, buflen, int(sizeof SENSE)});
        memcpy(msg, SENSE, size_t(std::max(n, 0)));
        return std::max(n, 0);
    }
    if (hdCmd[0] == 0x08) {
        uint32_t lba = uint32_t(hdCmd[1] << 16 | hdCmd[2] << 8 | hdCmd[3]);
        int blocks = hdCmd[4] ? hdCmd[4] : 256;
        int n = std::min(blocks * 512, buflen) / 512;
        for (int i = 0; i < n; i++) {
            size_t at = size_t(lba + uint32_t(i)) * 512;
            if (at + 512 <= hd.size()) memcpy(msg + i * 512, hd.data() + at, 512);
            else memset(msg + i * 512, 0, 512);
        }
        return n * 512;
    }
    return 0;
}

void Plexus::hdDataOut(const uint8_t* msg, int len) {
    if (hdCmd[0] != 0x0A) return;
    uint32_t lba = uint32_t(hdCmd[1] << 16 | hdCmd[2] << 8 | hdCmd[3]);
    int blocks = hdCmd[4] ? hdCmd[4] : 256;
    int n = std::min(blocks * 512, len) / 512;
    for (int i = 0; i < n; i++) {
        size_t at = size_t(lba + uint32_t(i)) * 512;
        if (at + 512 <= hd.size()) {
            memcpy(hd.data() + at, msg + i * 512, 512);
            hdChunkDirty[at >> 16] = 1;
            hdDirty = true;
        }
    }
}

// ------------------------------------------------------------------ main loop

int Plexus::runFrame(uint32_t* pixels, int16_t*, int) {
    // 10 µs for the DMA processor, 10 µs for the JOB processor, then the peripherals.
    for (int slice = 0; slice < 1667; slice++) {
        for (int i = 0; i < 2; i++) {
            curCpu = i;
            if (cpuIsReset(i)) {
                cpuInReset[i] = true;
            } else {
                if (cpuInReset[i]) { cpu[i].reset(); cpuInReset[i] = false; }
                endSlice = false;
                int budget = 100 + carry[i], used = 0;
                do { used += cpu[i].step(); } while (used < budget && !endSlice);
                carry[i] = endSlice ? 0 : budget - used;
            }
            if (i == 0) {
                for (int u = 0; u < 4; u++) uartTick(u, 10);
                rtcTick(10);
                scsiTick(10);
            }
        }
    }
    frames++;
    render(pixels);
    return 0;
}

bool Plexus::load(const uint8_t* data, size_t len, const std::string& ext, bool, std::string& err) {
    if (ext == "img" || ext == "hdd" || ext == "hd" || ext == "raw") {
        if (len < 512) { err = "That disk image is too small"; return false; }
        setHardDisk(data, len);
        reset();
        return true;
    }
    err = "The Plexus takes hard disk images (IMG)";
    return false;
}

void Plexus::setHardDisk(const uint8_t* data, size_t len) {
    hd.assign(data, data + len);
    hdChunkDirty.assign((len + 0xFFFF) >> 16, 0);
    hdDirty = false;
}

int Plexus::attachHardDiskFile(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return 1;
    std::vector<uint8_t> d;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n >= 512) { d.resize(size_t(n)); if (fread(d.data(), 1, d.size(), f) != d.size()) d.clear(); }
    fclose(f);
    if (d.empty()) return 1;
    setHardDisk(d.data(), d.size());
    reset();
    return 0;
}

int Plexus::flushHardDiskFile(const std::string& path) {
    if (!hdDirty || hd.empty()) return 0;
    FILE* f = fopen(path.c_str(), "r+b");
    bool whole = false;
    if (f) {
        fseek(f, 0, SEEK_END);
        whole = size_t(ftell(f)) != hd.size();
    } else {
        f = fopen(path.c_str(), "wb");
        whole = true;
        if (!f) return 1;
    }
    bool ok = true;
    for (size_t c = 0; c < hdChunkDirty.size(); c++) {
        if (!whole && !hdChunkDirty[c]) continue;
        size_t at = c << 16, n = std::min<size_t>(0x10000, hd.size() - at);
        if (fseek(f, long(at), SEEK_SET) != 0 || fwrite(hd.data() + at, 1, n, f) != n) { ok = false; break; }
        hdChunkDirty[c] = 0;
    }
    if (fclose(f) != 0) ok = false;
    if (ok) hdDirty = false;
    return ok ? 0 : 1;
}

int Plexus::getOption(int id) const {
    if (id == OPT_HD_MODIFIED) return hdDirty ? 1 : 0;
    if (id == OPT_DRIVE_BUSY) return scsi.state != ST_BUS_FREE ? 1 : 0;
    return 0;
}

void Plexus::setKey(int key, bool down) {
    if (key == KEY_SHIFT) { shift = down; return; }
    if (key == KEY_CTRL) { ctrl = down; return; }
    if (!down) return;
    if (key == KEY_CAPS) { caps = !caps; return; }
    if (key >= KEY_UP && key <= KEY_LEFT) {
        char s[4] = {27, appCursor ? 'O' : '[', char("ABCD"[key - KEY_UP]), 0};
        sendString(s);
        return;
    }
    if (key >= KEY_PF1 && key <= KEY_PF4) {
        char s[4] = {27, 'O', char('P' + key - KEY_PF1), 0};
        sendString(s);
        return;
    }
    if (key < 0 || key >= 0x80) return;
    int c = key;
    if (c >= 'A' && c <= 'Z') {
        if (!(shift ^ caps)) c += 32;
    } else if (c >= 'a' && c <= 'z') {
        if (shift ^ caps) c -= 32;
    } else if (shift) {
        static const char from[] = "1234567890-=`[]\\;',./", to[] = "!@#$%^&*()_+~{}|:\"<>?";
        if (const char* p = strchr(from, c)) c = to[p - from];
    }
    if (ctrl) {
        if (c >= 0x40 && c < 0x80) c &= 0x1F;
        else if (c == ' ' || c == '2') c = 0;
        else if (c == '6') c = 0x1E;
        else if (c == '-') c = 0x1F;
    }
    keyQueue.push_back(uint8_t(c));
}

// ------------------------------------------------------------------ the console terminal

void Plexus::termReset() {
    for (auto& row : screen) for (auto& c : row) c = {' ', 0};
    curX = curY = savedX = savedY = 0;
    top = 0; bottom = ROWS - 1;
    attr = savedAttr = 0;
    wrapPending = false; autoWrap = true; cursorOn = true; appCursor = false; origin = false;
    escState = 0; escBuf.clear();
}

void Plexus::clearCells(int y, int x0, int x1) {
    for (int x = std::max(x0, 0); x <= std::min(x1, COLS - 1); x++) screen[y][x] = {' ', 0};
}

void Plexus::scrollUp(int t, int b, int n) {
    for (int k = 0; k < n; k++) {
        for (int y = t; y < b; y++) memcpy(screen[y], screen[y + 1], sizeof screen[y]);
        clearCells(b, 0, COLS - 1);
    }
}

void Plexus::scrollDown(int t, int b, int n) {
    for (int k = 0; k < n; k++) {
        for (int y = b; y > t; y--) memcpy(screen[y], screen[y - 1], sizeof screen[y]);
        clearCells(t, 0, COLS - 1);
    }
}

void Plexus::lineFeed() {
    if (curY == bottom) scrollUp(top, bottom, 1);
    else if (curY < ROWS - 1) curY++;
}

void Plexus::termPut(uint8_t c) {
    c &= 0x7F;
    if (c == 24 || c == 26) { escState = 0; return; }
    if (c == 27) { escState = 1; escBuf.clear(); return; }
    if (c < 32 || c == 127) {
        switch (c) {
            case 8: if (curX > 0) curX--; wrapPending = false; break;
            case 9: curX = std::min(COLS - 1, (curX / 8 + 1) * 8); wrapPending = false; break;
            case 10: case 11: case 12: lineFeed(); wrapPending = false; break;
            case 13: curX = 0; wrapPending = false; break;
            default: break;
        }
        return;
    }
    if (escState == 1) {
        escState = 0;
        switch (c) {
            case '[': escState = 2; break;
            case 'D': lineFeed(); break;
            case 'E': curX = 0; lineFeed(); break;
            case 'M': if (curY == top) scrollDown(top, bottom, 1); else if (curY > 0) curY--; break;
            case '7': savedX = curX; savedY = curY; savedAttr = attr; break;
            case '8': curX = savedX; curY = savedY; attr = savedAttr; wrapPending = false; break;
            case 'c': termReset(); break;
            case '(': case ')': case '#': escState = 3; break;
            default: break;
        }
        return;
    }
    if (escState == 2) {
        if (c >= 0x40 && c <= 0x7E) { escState = 0; termCsi(char(c)); }
        else if (escBuf.size() < 32) escBuf += char(c);
        return;
    }
    if (escState == 3) { escState = 0; return; }
    if (wrapPending) { curX = 0; lineFeed(); wrapPending = false; }
    screen[curY][curX] = {c, attr};
    if (curX == COLS - 1) wrapPending = autoWrap;
    else curX++;
}

void Plexus::termCsi(char final) {
    bool priv = !escBuf.empty() && escBuf[0] == '?';
    int p[8] = {}, np = 0;
    bool any = false;
    for (size_t i = priv ? 1 : 0; i < escBuf.size() && np < 8; i++) {
        char ch = escBuf[i];
        if (ch >= '0' && ch <= '9') { p[np] = p[np] * 10 + (ch - '0'); any = true; }
        else if (ch == ';') { np++; any = true; }
    }
    if (any) np++;
    auto arg = [&](int i, int def) { return (i < np && p[i]) ? p[i] : def; };
    int n = arg(0, 1);
    switch (final) {
        case 'A': curY = std::max(curY >= top ? top : 0, curY - n); break;
        case 'B': curY = std::min(curY <= bottom ? bottom : ROWS - 1, curY + n); break;
        case 'C': curX = std::min(COLS - 1, curX + n); break;
        case 'D': curX = std::max(0, curX - n); break;
        case 'E': curX = 0; curY = std::min(bottom, curY + n); break;
        case 'F': curX = 0; curY = std::max(top, curY - n); break;
        case 'G': case '`': curX = std::min(COLS - 1, n - 1); break;
        case 'd': curY = std::min(ROWS - 1, n - 1); break;
        case 'H': case 'f': {
            int r = arg(0, 1) - 1 + (origin ? top : 0), col = arg(1, 1) - 1;
            curY = std::min(std::max(r, 0), ROWS - 1);
            curX = std::min(std::max(col, 0), COLS - 1);
            break;
        }
        case 'J': {
            int m = np ? p[0] : 0;
            if (m == 0) { clearCells(curY, curX, COLS - 1); for (int y = curY + 1; y < ROWS; y++) clearCells(y, 0, COLS - 1); }
            else if (m == 1) { clearCells(curY, 0, curX); for (int y = 0; y < curY; y++) clearCells(y, 0, COLS - 1); }
            else for (int y = 0; y < ROWS; y++) clearCells(y, 0, COLS - 1);
            break;
        }
        case 'K': {
            int m = np ? p[0] : 0;
            if (m == 0) clearCells(curY, curX, COLS - 1);
            else if (m == 1) clearCells(curY, 0, curX);
            else clearCells(curY, 0, COLS - 1);
            break;
        }
        case 'm':
            if (!np) { attr = 0; break; }
            for (int i = 0; i < np; i++) {
                switch (p[i]) {
                    case 0: attr = 0; break;
                    case 1: attr |= 1; break;
                    case 4: attr |= 2; break;
                    case 5: attr |= 4; break;
                    case 7: attr |= 8; break;
                    case 22: attr &= ~1; break;
                    case 24: attr &= ~2; break;
                    case 25: attr &= ~4; break;
                    case 27: attr &= ~8; break;
                    default: break;
                }
            }
            break;
        case 'r': {
            int t = arg(0, 1) - 1, b = arg(1, ROWS) - 1;
            if (t < b && b < ROWS) { top = t; bottom = b; }
            curX = 0; curY = origin ? top : 0;
            break;
        }
        case 's': savedX = curX; savedY = curY; break;
        case 'u': curX = savedX; curY = savedY; break;
        case 'h': case 'l': {
            bool on = final == 'h';
            for (int i = 0; i < np; i++) {
                if (!priv) continue;
                if (p[i] == 1) appCursor = on;
                else if (p[i] == 6) { origin = on; curX = 0; curY = on ? top : 0; }
                else if (p[i] == 7) autoWrap = on;
                else if (p[i] == 25) cursorOn = on;
            }
            break;
        }
        case 'L': if (curY >= top && curY <= bottom) scrollDown(curY, bottom, std::min(n, bottom - curY + 1)); break;
        case 'M': if (curY >= top && curY <= bottom) scrollUp(curY, bottom, std::min(n, bottom - curY + 1)); break;
        case 'P': {
            n = std::min(n, COLS - curX);
            for (int x = curX; x < COLS - n; x++) screen[curY][x] = screen[curY][x + n];
            clearCells(curY, COLS - n, COLS - 1);
            break;
        }
        case '@': {
            n = std::min(n, COLS - curX);
            for (int x = COLS - 1; x >= curX + n; x--) screen[curY][x] = screen[curY][x - n];
            clearCells(curY, curX, curX + n - 1);
            break;
        }
        case 'X': clearCells(curY, curX, curX + n - 1); break;
        case 'S': scrollUp(top, bottom, n); break;
        case 'T': scrollDown(top, bottom, n); break;
        case 'n':
            if (np && p[0] == 6) { char b[40]; snprintf(b, sizeof b, "\033[%d;%dR", curY + 1, curX + 1); sendString(b); }
            else if (np && p[0] == 5) sendString("\033[0n");
            break;
        case 'c': sendString("\033[?1;0c"); break;
        default: break;
    }
    wrapPending = false;
}

void Plexus::render(uint32_t* pixels) {
    const uint32_t bg = 0xFF080A08, normal = 0xFFC4CCC4, bright = 0xFFFFFFFF;
    bool cursorShown = cursorOn && ((frames >> 5) & 1) == 0;
    for (int y = 0; y < ROWS; y++) {
        for (int x = 0; x < COLS; x++) {
            const Cell& c = screen[y][x];
            uint32_t fg = (c.attr & 1) ? bright : normal, back = bg;
            if (c.attr & 8) std::swap(fg, back);
            bool cur = cursorShown && x == curX && y == curY;
            for (int r = 0; r < 16; r++) {
                uint8_t bits = font[c.ch * 8 + r / 2];
                if ((c.attr & 2) && r >= 14) bits = 0xFF;
                if (cur && r >= 13) bits = 0xFF;
                uint32_t* o = pixels + (y * 16 + r) * W + x * 8;
                for (int b = 0; b < 8; b++) o[b] = (bits & (0x80 >> b)) ? fg : back;
            }
        }
    }
}

std::string Plexus::screenText() const {
    std::string s;
    for (int y = 0; y < ROWS; y++) {
        std::string line;
        for (int x = 0; x < COLS; x++) line += char(screen[y][x].ch);
        while (!line.empty() && line.back() == ' ') line.pop_back();
        s += line + "\n";
    }
    return s;
}

// ------------------------------------------------------------------ save states

namespace {
void putCpu(StateWriter& w, const M68000& c) {
    for (auto x : c.d) w.u32(x);
    for (auto x : c.a) w.u32(x);
    w.u32(c.usp); w.u32(c.ssp); w.u32(c.pc); w.u16(c.sr);
    w.u8(c.stopped); w.u8(c.halted); w.u8(uint8_t(c.ipl));
    w.u32(c.vbr); w.u8(c.sfc); w.u8(c.dfc);
}
void getCpu(StateReader& r, M68000& c) {
    for (auto& x : c.d) x = r.u32();
    for (auto& x : c.a) x = r.u32();
    c.usp = r.u32(); c.ssp = r.u32(); c.pc = r.u32(); c.sr = r.u16();
    c.stopped = r.u8(); c.halted = r.u8(); c.ipl = r.u8();
    c.vbr = r.u32(); c.sfc = r.u8(); c.dfc = r.u8();
}
}

std::vector<uint8_t> Plexus::saveState() {
    StateWriter w;
    w.u8('D'); w.u8('8'); w.u8('S'); w.u8(1);
    w.u8(MACHINE_PLEXUS);
    for (auto& c : cpu) putCpu(w, c);
    w.bytes(ram.data(), ram.size());
    w.bytes(sram, sizeof sram);
    for (auto& d : desc) { w.u16(d.w0); w.u16(d.w1); }
    w.u8(mapId); w.u8(mapperOn); w.u8(uint8_t(forceA23)); w.u8(uint8_t(parityForce));
    for (auto e : parityErr) w.u32(e);
    w.u8(uint8_t(parityCount));
    for (auto x : csr) w.u16(x);
    w.u8(mbDiag);
    w.bytes(reinterpret_cast<const uint8_t*>(uart), sizeof uart);
    w.bytes(rtc, sizeof rtc); w.u32(uint32_t(rtcUs)); w.u32(uint32_t(rtcIntrUs)); w.u32(uint32_t(rtcIntrMax));
    w.bytes(rtcRam, sizeof rtcRam);
    w.bytes(reinterpret_cast<const uint8_t*>(&scsi), sizeof scsi);
    w.bytes(hdCmd, sizeof hdCmd);
    w.bytes(&vectors[0][0], sizeof vectors);
    for (int i = 0; i < 2; i++) { w.u8(cpuInReset[i]); w.u32(uint32_t(carry[i])); }
    w.bytes(reinterpret_cast<const uint8_t*>(screen), sizeof screen);
    w.u8(uint8_t(curX)); w.u8(uint8_t(curY)); w.u8(uint8_t(savedX)); w.u8(uint8_t(savedY));
    w.u8(uint8_t(top)); w.u8(uint8_t(bottom)); w.u8(attr); w.u8(savedAttr);
    w.u8(uint8_t(wrapPending | autoWrap << 1 | cursorOn << 2 | appCursor << 3 | origin << 4 | caps << 5));
    return w.v;
}

bool Plexus::loadState(const uint8_t* data, size_t len) {
    StateReader r(data, len);
    if (r.u8() != 'D' || r.u8() != '8' || r.u8() != 'S' || r.u8() != 1) return false;
    if (r.u8() != MACHINE_PLEXUS) return false;
    for (auto& c : cpu) getCpu(r, c);
    r.bytes(ram.data(), ram.size());
    r.bytes(sram, sizeof sram);
    for (auto& d : desc) { d.w0 = r.u16(); d.w1 = r.u16(); }
    mapId = r.u8(); mapperOn = r.u8(); forceA23 = r.u8(); parityForce = r.u8();
    for (auto& e : parityErr) e = r.u32();
    parityCount = r.u8();
    for (auto& x : csr) x = r.u16();
    mbDiag = r.u8();
    r.bytes(reinterpret_cast<uint8_t*>(uart), sizeof uart);
    r.bytes(rtc, sizeof rtc); rtcUs = int(r.u32()); rtcIntrUs = int(r.u32()); rtcIntrMax = int(r.u32());
    r.bytes(rtcRam, sizeof rtcRam);
    r.bytes(reinterpret_cast<uint8_t*>(&scsi), sizeof scsi);
    r.bytes(hdCmd, sizeof hdCmd);
    r.bytes(&vectors[0][0], sizeof vectors);
    for (int i = 0; i < 2; i++) { cpuInReset[i] = r.u8(); carry[i] = int(r.u32()); }
    r.bytes(reinterpret_cast<uint8_t*>(screen), sizeof screen);
    curX = r.u8(); curY = r.u8(); savedX = r.u8(); savedY = r.u8();
    top = r.u8(); bottom = r.u8(); attr = r.u8(); savedAttr = r.u8();
    uint8_t f = r.u8();
    wrapPending = f & 1; autoWrap = f & 2; cursorOn = f & 4; appCursor = f & 8; origin = f & 16; caps = f & 32;
    escState = 0; escBuf.clear(); keyQueue.clear();
    return r.ok;
}
