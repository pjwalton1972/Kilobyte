// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "mdfsbox.h"
#include "../../app/src/main/cpp/machines/mdfs/mdfs.h"
#include <cstdio>
#include <cstring>
#include "platform.h"

// SJ's settings: the station number is byte 8; the bytes add up to &6A.
static constexpr int NV_STATION = 8, NV_CHECK = Mdfs::NV_SIZE - 1;
static constexpr uint8_t NV_SUM = 0x6A;

static bool exists(const std::string& p) { return plat::exists(p); }

static bool readFile(const std::string& p, std::vector<uint8_t>& out, size_t max) {
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || size_t(n) > max) { fclose(f); return false; }
    out.resize(size_t(n));
    bool ok = fread(out.data(), 1, out.size(), f) == out.size();
    fclose(f);
    return ok;
}

static void setStation(uint8_t* nv, int station) {
    nv[NV_STATION] = uint8_t(station);
    unsigned sum = 0;
    for (int i = 0; i < NV_CHECK; i++) sum += nv[i];
    nv[NV_CHECK] = uint8_t(NV_SUM - sum);
}

long MdfsBox::hz() { return long(Mdfs::HZ); }

MdfsBox::MdfsBox(const std::string& d) : dir(d) { plat::makeDir(dir); }
MdfsBox::~MdfsBox() { stop(); }

std::vector<std::string> MdfsBox::missing() const {
    std::vector<std::string> out;
    if (!exists(path("sj-mdfs103.rom"))) out.push_back("mdfs/sj-mdfs103.rom");
    if (!exists(path("system.dsk"))) out.push_back("mdfs/system.dsk");
    return out;
}

bool MdfsBox::hasHardDisc() const { return exists(path("hd.img")); }

std::string MdfsBox::stateText() const {
    switch (st) {
        case Off: return "Stopped";
        case NeedsFiles: return "Needs files";
        case Running: return "Running";
        case Utility: return "Utility mode";
        case Failed: return "Failed";
    }
    return "";
}

int MdfsBox::station() const {
    std::lock_guard<std::recursive_mutex> g(m);
    return box ? box->net.econetId() : 0;
}

bool MdfsBox::turnKey(bool syst) {
    std::lock_guard<std::recursive_mutex> g(m);
    return box && box->net.econetId() != 0 && box->turnKey(syst);
}

bool MdfsBox::atSyst() const {
    std::lock_guard<std::recursive_mutex> g(m);
    return box && box->atSyst();
}

void MdfsBox::boot(bool utility, bool keep) {
    std::vector<uint8_t> rom, disc;
    if (!readFile(path("sj-mdfs103.rom"), rom, 65536) || !box->loadRom(rom.data(), rom.size())) {
        st = Failed; msg = "The boot ROM (sj-mdfs103.rom) isn't usable"; box.reset(); return;
    }
    if (!readFile(path("system.dsk"), disc, 4u << 20)) { st = Failed; msg = "The system floppy can't be read"; box.reset(); return; }
    box->floppy[0].data = disc;
    if (hasHardDisc() && box->hd.attachFile(path("hd.img")) != 0) { st = Failed; msg = "The hard disc can't be opened"; box.reset(); return; }
    if (keep) box->setSettings(saved);
    box->parallel = [this](uint8_t v) {
        if (!printer) printer = fopen(path("printer.txt").c_str(), "ab");
        if (!printer) return;
        fputc(v == 0x0D ? '\n' : v, printer);
        if (v == 0x0D) fflush(printer);
    };
    box->sio.txByte = [this](int ch, uint8_t v) {
        v &= 0x7F;
        if (ch != 1 || !(v >= 0x20 || v == 0x08 || v == 0x0A || v == 0x0C || v == 0x0D)) return;
        serial.push_back(char(v));
        if (serial.size() > 65536) { serial.erase(0, 16384); serialBase += 16384; }
    };
    box->powerOn(utility, keep);
    box->attachNet(true);
    lastUtility = utility;
    wake = utility ? hz() : 0;
    wakeFrom = serial.size();
    st = utility ? Utility : Running;
    msg = utility ? "SJ's utility program is on the terminal" : "Starting";
}

void MdfsBox::start(int station, bool utility) {
    std::lock_guard<std::recursive_mutex> g(m);
    if (box) { flush(); box.reset(); }
    wantStation = station;
    if (!missing().empty()) { st = NeedsFiles; msg = "Missing: "; for (auto& s : missing()) msg += s + " "; return; }
    box = std::make_unique<Mdfs>();
    std::vector<uint8_t> nv;
    settingsKnown = readFile(path("settings.bin"), nv, 64) && nv.size() == size_t(Mdfs::NV_SIZE);
    if (settingsKnown) memcpy(saved, nv.data(), nv.size());
    else {                                    // SJ's defaults (as MDFS 1.03 sets them)
        static const uint8_t DEFAULTS[10] = {0x00, 0x08, 0x07, 0x03, 0x00, 0x00, 0x00, 0x00, 0xFE, 0x01};
        memset(saved, 0, sizeof saved);
        memcpy(saved, DEFAULTS, sizeof DEFAULTS);
    }
    if (!settingsKnown || saved[NV_STATION] != station) { setStation(saved, station); saveSettings(); }
    boot(utility, true);
}

void MdfsBox::stop() {
    std::lock_guard<std::recursive_mutex> g(m);
    if (box) flush();
    box.reset();
    if (printer) { fclose(printer); printer = nullptr; }
    st = Off; msg.clear();
}

bool MdfsBox::makeHardDisc(int mb, std::string& err) {
    std::lock_guard<std::recursive_mutex> g(m);
    if (box) { flush(); box.reset(); }
    std::string p = path("hd.img");
    if (exists(p)) plat::replace(p, p + ".old");
    FILE* f = fopen(p.c_str(), "wb");
    bool ok = f && fseek(f, long(mb) * 1048576 - 1, SEEK_SET) == 0 && fputc(0, f) != EOF;
    if (f && fclose(f) != 0) ok = false;
    if (!ok) { remove(p.c_str()); err = "Couldn't make the hard disc"; return false; }
    start(wantStation, true);
    serial += "\r\nA new " + std::to_string(mb) + " MB hard disc is on SCSI ID 0 (drive E). To format it: F, then E, Y, Y "
              "(another SCSI disc), interleave 1, space, then a name. Then B starts the file server.\r\n";
    return true;
}

bool MdfsBox::removeHardDisc(std::string& err) {
    std::lock_guard<std::recursive_mutex> g(m);
    if (!hasHardDisc()) { err = "There's no hard disc"; return false; }
    const bool on = box != nullptr;
    if (box) { flush(); box.reset(); }                       // (it has the file open)
    const bool ok = plat::replace(path("hd.img"), path("hd.img.old"));
    if (!ok) err = "The hard disc's file couldn't be moved";
    if (on) start(wantStation, false);
    return ok;
}

void MdfsBox::saveSettings() {
    FILE* f = fopen(path("settings.bin").c_str(), "wb");
    if (!f) return;
    fwrite(saved, 1, Mdfs::NV_SIZE, f);
    fclose(f);
}

void MdfsBox::flush() {
    std::lock_guard<std::recursive_mutex> g(m);
    if (!box) return;
    if (hasHardDisc()) box->hd.flushFile(path("hd.img"));
    if (box->floppy[0].dirty) {
        std::string tmp = path("system.dsk.writing");
        FILE* f = fopen(tmp.c_str(), "wb");
        if (f) {
            auto& d = box->floppy[0].data;
            bool ok = fwrite(d.data(), 1, d.size(), f) == d.size();
            ok = fclose(f) == 0 && ok;
            if (ok && plat::replace(tmp, path("system.dsk"))) box->floppy[0].dirty = false;
            else remove(tmp.c_str());
        }
    }
    uint8_t nv[64];
    box->getSettings(nv);
    if (memcmp(nv, saved, Mdfs::NV_SIZE) != 0) { memcpy(saved, nv, Mdfs::NV_SIZE); saveSettings(); }
}

void MdfsBox::slice(long cycles) {
    std::lock_guard<std::recursive_mutex> g(m);
    if (!box) return;
    box->runSlice(cycles);
    // Utility mode: SJ's utility program sets its speed from a RETURN, but one
    // sent while the ROM is still starting goes to its monitor instead. So
    // once the key's been turned, RETURN every second until the menu is up.
    if (wake > 0 && box->bootStep == 0 && (wake -= cycles) <= 0) {
        if (serial.find("Command (H", std::min(wakeFrom, serial.size())) != std::string::npos) wake = 0;
        else { box->sio.rxQueue[1].push_back(13); wake = hz(); }
    }
    if (st == Running && box->net.econetId() != 0 && msg == "Starting")
        msg = "MDFS is running on station " + std::to_string(box->net.econetId());
    if ((flushTimer += cycles) > hz() * 30) { flushTimer = 0; flush(); }
}

std::string MdfsBox::terminal(size_t from, size_t& next) const {
    std::lock_guard<std::recursive_mutex> g(m);
    next = serialBase + serial.size();
    if (from < serialBase) from = serialBase;
    if (from >= next) return "";
    return serial.substr(from - serialBase);
}

void MdfsBox::type(const std::string& text) {
    std::lock_guard<std::recursive_mutex> g(m);
    if (!box) return;
    for (char c : text) box->sio.rxQueue[1].push_back(uint8_t(c == '\n' ? '\r' : c));
}
