// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "netservices.h"
#include "econetaun.h"
#include "econetfs.h"
#include "../machines/bbc/bbc.h"
#include "../machines/mdfs/mdfs.h"
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>

namespace netsvc {

// Amcom's E-Net file server: a second BBC Micro running WFS from its own
// Winchester, on the same virtual Econet, run frame by frame alongside the
// computer on the screen. Its screen and keyboard can be swapped in (the
// server's console, where *REPORT shows the network).
static std::mutex enetLock;
static std::unique_ptr<Bbc> enetServer;
static bool enetConsole = false;
static std::vector<uint32_t> enetPixels(Bbc::W * Bbc::H);
static std::vector<int16_t> enetAudio(4096);

// SJ Research's MDFS file server: the Z80 box itself, running SJ's own
// software from its system floppy, on the same virtual Econet (it keeps
// time with the computer on the screen).
static std::unique_ptr<Mdfs> mdfsServer;
static std::string mdfsDisc, mdfsHd, mdfsSettings, mdfsSerialOut;
static FILE* mdfsPrinter = nullptr;
static uint8_t mdfsSaved[Mdfs::NV_SIZE];

static void mdfsFlushLocked() {
    if (!mdfsServer) return;
    if (!mdfsHd.empty()) mdfsServer->hd.flushFile(mdfsHd);
    uint8_t nv[Mdfs::NV_SIZE];
    mdfsServer->getSettings(nv);
    if (!mdfsSettings.empty() && memcmp(nv, mdfsSaved, sizeof nv) != 0) {
        FILE* f = fopen(mdfsSettings.c_str(), "wb");
        if (f) { if (fwrite(nv, 1, sizeof nv, f) == sizeof nv) memcpy(mdfsSaved, nv, sizeof nv); fclose(f); }
    }
    if (!mdfsServer->floppy[0].dirty) return;
    std::string tmp = mdfsDisc + ".writing";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return;
    auto& d = mdfsServer->floppy[0].data;
    bool ok = fwrite(d.data(), 1, d.size(), f) == d.size();
    ok = fclose(f) == 0 && ok;
#if defined(__SWITCH__) || defined(__vita__)
    if (ok) remove(mdfsDisc.c_str());        // (it won't rename over a file that's there)
#endif
    if (ok && rename(tmp.c_str(), mdfsDisc.c_str()) == 0) mdfsServer->floppy[0].dirty = false;
    else remove(tmp.c_str());
}


void econetServe(const std::string& folder) {
    static EconetFileServer fs;
    if (folder != fs.folder()) fs.serve(folder);
}

static EconetAun link;

bool aun(int port, int local, int fs, const std::string& text) {
    if (port <= 0) { link.stop(); return true; }
    std::vector<EconetAun::Host> list;
    size_t p = 0;
    while (p < text.size()) {
        size_t e = text.find_first_of("\n;", p);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(p, e - p);
        p = e + 1;
        for (auto& c : line) if (c == '=' || c == '\t' || c == ',') c = ' ';
        int st = 0, hp = 32768; char h[128] = {0};
        if (sscanf(line.c_str(), "%d %127s", &st, h) != 2 || st < 1 || st > 254) continue;
        std::string host = h;
        size_t c = host.rfind(':');
        if (c != std::string::npos) { hp = atoi(host.c_str() + c + 1); host.resize(c); }
        list.push_back({uint8_t(st), host, uint16_t(hp)});
    }
    return link.start(uint16_t(port), uint8_t(local), uint8_t(fs), list);
}

int enetStart(const std::vector<uint8_t>& r, const std::vector<uint8_t>& w, const std::string& hd, int station) {
    std::lock_guard<std::mutex> g(enetLock);
    if (enetServer) { enetServer->flushHardDiskFile(""); enetServer.reset(); }
    enetConsole = false;
    std::unique_ptr<Bbc> b(new Bbc(r.data(), r.size()));
    b->setOption(OPT_ECONET, station);
    if (b->attachHardDiskFile(hd) != 0) return 1;
    std::string err;
    b->load(w.data(), w.size(), "rom", true, err);
    // Select WFS, open the network to the stations, and show the network log.
    b->typeLater("*WFS\r*NETON\r*REPORT\r", 100);
    enetServer = std::move(b);
    return 0;
}

void enetStop() {
    std::lock_guard<std::mutex> g(enetLock);
    if (enetServer) { enetServer->flushHardDiskFile(""); enetServer.reset(); }
    enetConsole = false;
}

bool enetRunning() { std::lock_guard<std::mutex> g(enetLock); return enetServer != nullptr; }
void enetSetConsole(bool on) { std::lock_guard<std::mutex> g(enetLock); enetConsole = on && enetServer; }
bool enetConsoleShowing() { std::lock_guard<std::mutex> g(enetLock); return enetConsole; }
void enetFlush() { std::lock_guard<std::mutex> g(enetLock); if (enetServer) enetServer->flushHardDiskFile(""); }

int mdfsStart(const std::vector<uint8_t>& r, const std::string& disc, const std::string& printer,
              const std::string& hd, const std::string& settings, bool utility) {
    std::lock_guard<std::mutex> g(enetLock);
    if (mdfsServer) { mdfsFlushLocked(); mdfsServer.reset(); }
    if (mdfsPrinter) { fclose(mdfsPrinter); mdfsPrinter = nullptr; }
    mdfsSerialOut.clear();
    std::unique_ptr<Mdfs> m(new Mdfs());
    if (!m->loadRom(r.data(), r.size())) return 2;
    mdfsDisc = disc;
    FILE* f = fopen(mdfsDisc.c_str(), "rb");
    if (!f) return 1;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > 4 * 1024 * 1024) { fclose(f); return 1; }
    m->floppy[0].data.resize(size_t(n));
    bool ok = fread(m->floppy[0].data.data(), 1, size_t(n), f) == size_t(n);
    fclose(f);
    if (!ok) return 1;
    mdfsHd = hd;
    if (!mdfsHd.empty() && m->hd.attachFile(mdfsHd) != 0) return 3;
    mdfsSettings = settings;
    bool keep = false;
    if (!mdfsSettings.empty()) {
        FILE* s = fopen(mdfsSettings.c_str(), "rb");
        if (s) { keep = fread(mdfsSaved, 1, sizeof mdfsSaved, s) == sizeof mdfsSaved; fclose(s); }
        if (keep) m->setSettings(mdfsSaved);
    }
    if (!printer.empty()) {
        mdfsPrinter = fopen(printer.c_str(), "ab");
        m->parallel = [](uint8_t v) {
            if (!mdfsPrinter) return;
            fputc(v == 0x0D ? '\n' : v, mdfsPrinter);
            if (v == 0x0D) fflush(mdfsPrinter);
        };
    }
    m->sio.txByte = [](int ch, uint8_t v) {
        v &= 0x7F;
        if (ch == 1 && mdfsSerialOut.size() < 65536 && (v >= 0x20 || v == 0x08 || v == 0x0A || v == 0x0C || v == 0x0D)) mdfsSerialOut.push_back(char(v));
    };
    m->powerOn(utility, keep);
    m->attachNet(true);
    mdfsServer = std::move(m);
    return 0;
}

void mdfsStop() {
    std::lock_guard<std::mutex> g(enetLock);
    if (mdfsServer) { mdfsFlushLocked(); mdfsServer.reset(); }
    if (mdfsPrinter) { fclose(mdfsPrinter); mdfsPrinter = nullptr; }
    mdfsSerialOut.clear();
}

bool mdfsRunning() { std::lock_guard<std::mutex> g(enetLock); return mdfsServer != nullptr; }

bool mdfsTerminal(const std::string& typed, std::string& out) {
    std::lock_guard<std::mutex> g(enetLock);
    if (!mdfsServer) return false;
    for (char c : typed) mdfsServer->sio.rxQueue[1].push_back(uint8_t(c == '\n' ? '\r' : c));
    out.clear();
    out.swap(mdfsSerialOut);
    return true;
}

void mdfsFlush() { std::lock_guard<std::mutex> g(enetLock); mdfsFlushLocked(); }

int runFrame(Machine* m, uint32_t* px, size_t pixelCount, int16_t* au, int maxSamples) {
    // A BBC with Amcom's E-Net client: its frames cross AUN whole.
    if (link.running()) link.setRaw(dynamic_cast<Bbc*>(m) && m->getOption(OPT_ECONET_ROM) == 1);
    int n = m->runFrame(px, au, maxSamples);
    std::lock_guard<std::mutex> g(enetLock);
    if (mdfsServer) {
        double fps = m->frameRate();
        mdfsServer->runSlice(long(Mdfs::HZ / (fps > 1 ? fps : 50)));
    }
    if (enetServer) {
        enetServer->runFrame(enetPixels.data(), enetAudio.data(), int(enetAudio.size()));
        if (enetConsole && dynamic_cast<Bbc*>(m) && pixelCount >= enetPixels.size())
            memcpy(px, enetPixels.data(), enetPixels.size() * sizeof(uint32_t));
    }
    return n;
}

void setKey(Machine* m, int key, bool down) {
    {
        std::lock_guard<std::mutex> g(enetLock);
        if (enetServer && enetConsole && dynamic_cast<Bbc*>(m)) { enetServer->setKey(key, down); return; }
    }
    m->setKey(key, down);
}

}  // namespace netsvc
