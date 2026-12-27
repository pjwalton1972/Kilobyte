// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A real disc through a Greaseweazle (see livedisc.h).
#include "livedisc.h"
#include <algorithm>
#include <chrono>
#include <thread>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace {
std::mutex logLock;
std::string logPath;
}

void LiveDisc::setLogFile(const std::string& path) { std::lock_guard<std::mutex> l(logLock); logPath = path; }
std::string LiveDisc::logFile() { std::lock_guard<std::mutex> l(logLock); return logPath; }

void LiveDisc::logLine(const char* text) {
    std::lock_guard<std::mutex> l(logLock);
    if (logPath.empty()) return;
    FILE* f = fopen(logPath.c_str(), "a");
    if (!f) return;
    static long long t0 = nowMs();
    fprintf(f, "%8.3f %s\n", (nowMs() - t0) / 1000.0, text);
    fclose(f);
}

void LiveDisc::log(const char* fmt, ...) {
    char text[1024];
    va_list a;
    va_start(a, fmt);
    vsnprintf(text, sizeof text, fmt, a);
    va_end(a);
    logLine(text);
}

// "10 sectors, 10 good, C 5 R 0-9" in a few words
std::string LiveDisc::describe(const std::vector<flux::Sector>& secs) {
    int good = 0, cmin = 999, cmax = -1, rmin = 999, rmax = -1, hset = 0;
    for (auto& s : secs) {
        if (s.ok) good++;
        cmin = std::min(cmin, int(s.c)); cmax = std::max(cmax, int(s.c));
        rmin = std::min(rmin, int(s.r)); rmax = std::max(rmax, int(s.r));
        hset |= 1 << (s.h & 1);
    }
    char b[160];
    if (secs.empty()) return "no sectors";
    snprintf(b, sizeof b, "%zu sectors, %d good, C %d%s%d R %d-%d H%s", secs.size(), good, cmin, cmin == cmax ? "" : "-", cmin == cmax ? -1 : cmax, rmin, rmax, hset == 3 ? "0+1" : hset == 2 ? "1" : "0");
    std::string r = b;
    size_t p = r.find("-1 R");
    if (p != std::string::npos) r.erase(p, 2);
    return r;
}

long long LiveDisc::nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void LiveDisc::setActivity(const std::string& s) {
    std::lock_guard<std::mutex> l(m);
    activity = s;
}

std::string LiveDisc::status() const {
    std::lock_guard<std::mutex> l(m);
    if (!thread.joinable()) return lastError.empty() ? "Not connected" : lastError;
    std::string s = std::string(isMfm ? "ADFS (MFM)" : "DFS (FM)") + ", " + std::to_string(nTracks) + " tracks, " +
                    std::string("both sides") + (doubleStep ? ", double-stepped" : "") + (wprot ? ", write protected" : "");
    if (!activity.empty()) s += " - " + activity;
    if (!lastError.empty()) s += " (" + lastError + ")";
    return s;
}

bool LiveDisc::spinUp(std::string& err) {
    if (!motorOn) {
        // The Greaseweazle lets go of the drive when it's been left alone a while (its
        // watchdog): take hold of it again, as when connecting, before using it.
        if (!gw.selectDrive(cfg.bus, cfg.unit, err)) return false;
        if (!gw.setStepRate(cfg.drive80 ? 6000 : 12000, 25, err)) return false;
        curCyl = -1;                                   // and find track 0 again
        if (!gw.motor(true)) { err = "The drive's motor didn't start"; return false; }
        log("motor on");
        motorOn = true;
        wprot = gw.writeProtected();                   // another disc may be in now
    }
    lastAccess = nowMs();
    return true;
}

// The index pulse has gone missing: everything from the beginning, as when connecting.
bool LiveDisc::startAgain(std::string& err) {
    log("  no index pulse; the drive's signals: %s. Starting it again", gw.signals().c_str());
    gw.motor(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    motorOn = false; curCyl = -1;
    if (!gw.restart(err) || !gw.selectDrive(cfg.bus, cfg.unit, err) || !spinUp(err)) { log("  %s", err.c_str()); return false; }
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    return true;
}

bool LiveDisc::seekTo(int t, int side, std::string& err) {
    if (!spinUp(err)) return false;
    int cyl = doubleStep ? t * 2 : t;
    if (cyl != curCyl) {
        if (!gw.seek(cyl, err)) {
            // once more, slower (a head that didn't move, or lost its place)
            std::string e2;
            gw.setStepRate(20000, 30, e2);
            if (!gw.seek(cyl, err)) { curCyl = -1; return false; }
        }
        curCyl = cyl;
    }
    return gw.head(side, err);
}

// Up to tries reads (two revolutions each) until every sector has turned up good.
bool LiveDisc::readTrack(int t, int side, int tries, std::vector<flux::Sector>& out, bool mfmEnc, std::string& err, int revs) {
    out.clear();
    if (!seekTo(t, side, err)) return false;
    for (int a = 0; a < tries; a++) {
        std::vector<uint32_t> fl, idx;
        if (!gw.readFlux(revs, fl, idx, err)) {
            log("read t%d s%d failed: %s (trying again)", t, side, err.c_str());
            if (err.rfind("No index", 0) == 0) { std::string e3; startAgain(e3); }
            // a disc just put in may still be getting up to speed, or the head lost its place:
            // wait, find track 0 again, and have another go
            std::this_thread::sleep_for(std::chrono::milliseconds(1200));
            curCyl = -1;
            std::string e2;
            if (!gw.seek(0, e2) || !seekTo(t, side, err) || !gw.readFlux(revs, fl, idx, err)) { log("  still nothing: %s", err.c_str()); return false; }
            log("  it worked the second time");
            err.clear();
        }
        lostIndex = false;
        if (idx.size() >= 2) {
            double ticks = double(idx.back() - idx.front()) / double(idx.size() - 1);
            if (ticks > 0) rpm = 60.0 * gw.sampleFreq() / ticks;
        }
        auto got = flux::decode(fl, gw.sampleFreq(), mfmEnc);
        log("read t%d s%d (cyl %d) try %d: %zu flux, %zu index, %.1f rpm: %s", t, side, curCyl, a + 1, fl.size(), idx.size(), rpm, describe(got).c_str());
        for (auto& s : got) {
            auto it = std::find_if(out.begin(), out.end(), [&](const flux::Sector& o) { return o.c == s.c && o.h == s.h && o.r == s.r; });
            if (it == out.end()) out.push_back(std::move(s));
            else if (!it->ok && s.ok) *it = std::move(s);
        }
        int good = 0;
        for (auto& s : out) if (s.ok && s.r < spt) good++;
        if (good >= spt) break;
        if (out.empty() && a >= 1) break;           // nothing there at all: unformatted
    }
    return true;
}

bool LiveDisc::connect(const Config& c, std::vector<uint8_t>* img, std::string& err) {
    disconnect();
    cfg = c;
    image = img;
    lastError.clear();
    log("connect: port '%s', bus %d unit %d, %d-track drive", c.port.c_str(), c.bus, c.unit, c.drive80 ? 80 : 40);
    if (!gw.open(c.port, err)) { log("  open failed: %s", err.c_str()); return false; }
    log("  %s on %s, %u Hz", gw.description().c_str(), gw.portName().c_str(), gw.sampleFreq());
    auto fail = [&](const std::string& e) { err = e; log("  connect failed: %s", e.c_str()); gw.deselect(); gw.close(); motorOn = false; return false; };
    if (!gw.selectDrive(c.bus, c.unit, err)) return fail(err);
    // 40-track drives step slowly (6ms a track at best); 80-track ones can go faster
    if (!gw.setStepRate(c.drive80 ? 6000 : 12000, 25, err)) return fail(err);
    motorOn = false; curCyl = -1; doubleStep = false; lostIndex = false;
    if (!detect(err)) {
        if (!unrecognised) return fail(err);
        // a blank (or foreign) disc: connect anyway, so that it can be formatted
        isMfm = false; spt = 10; nSides = 2; nTracks = c.drive80 ? 80 : 40; doubleStep = false;
        lastError = "Not a BBC disc yet (blank?): format it from the BBC";
    }
    err.clear();
    wprot = gw.writeProtected();
    for (auto& f : formatMfm) f = -1;
    for (auto& t : trk) { t.state = UNREAD; t.present = 0; t.readAt = 0; t.gen = 0; t.savedGen = 0; t.standard = false; t.ids.clear(); }
    image->assign(IMAGE_SIZE, 0xE5);
    running = true;
    flushAll = false;
    thread = std::thread([this] { run(); });
    return true;
}

// Track 0 says what the disc is: FM (DFS, 10 sectors) or MFM (ADFS, 16); and in an
// 80-track drive, cylinder 2 says whether it's a 40-track disc (to be double-stepped).
// Both sides are always offered: the second side of a single-sided disc has no sectors.
bool LiveDisc::detect(std::string& err) {
    redetect = false;
    unrecognised = false;
    std::vector<flux::Sector> fm, mf;
    size_t flux0 = 0;
    bool wasDouble = doubleStep;
    doubleStep = false;
    if (!seekTo(0, 0, err)) { doubleStep = wasDouble; return false; }
    {
        std::vector<uint32_t> fl, idx;
        if (!gw.readFlux(2, fl, idx, err)) {
            // no index yet: the drive may still be getting up to speed
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            if (!gw.readFlux(2, fl, idx, err)) {
                doubleStep = wasDouble;
                if (gw.cableReversed()) err = Greaseweazle::reversedText();
                return false;
            }
        }
        flux0 = fl.size();
        fm = flux::decode(fl, gw.sampleFreq(), false);
        mf = flux::decode(fl, gw.sampleFreq(), true);
    }
    bool m2 = mf.size() > fm.size();
    log("detect: track 0, %zu flux changes: FM %s; MFM %s", flux0, describe(fm).c_str(), describe(mf).c_str());
    auto& t0 = m2 ? mf : fm;
    int maxR = -1;
    for (auto& s : t0) if (s.n == 1) maxR = std::max(maxR, int(s.r));
    if (t0.size() < 5 || maxR < 0) {
        doubleStep = wasDouble;
        auto describe = [](const std::vector<flux::Sector>& v) {
            int good = 0, n = -1;
            for (auto& x : v) { if (x.ok) good++; n = x.n; }
            return std::to_string(v.size()) + (n >= 0 ? " of " + std::to_string(128 << (n & 3)) + " bytes" : "") + " (" + std::to_string(good) + " good)";
        };
        unrecognised = true;
        err = "Track 0 isn't a BBC disc: FM sectors " + describe(fm) + ", MFM sectors " + describe(mf) + ", " + std::to_string(flux0) + " flux changes";
        return false;
    }
    isMfm = m2;
    spt = m2 ? 16 : 10;
    nSides = 2;
    int tracksNow = cfg.drive80 ? 80 : 40;
    if (cfg.drive80) {
        std::vector<flux::Sector> s2;
        if (readTrack(2, 0, 1, s2, m2, err) && !s2.empty()) {
            int ones = 0, twos = 0;
            for (auto& s : s2) { if (s.c == 1) ones++; else if (s.c == 2) twos++; }
            if (ones > twos) { doubleStep = true; tracksNow = 40; curCyl = -1; }
        }
    }
    nTracks = tracksNow;
    log("  %s, %d tracks%s", m2 ? "ADFS (MFM)" : "DFS (FM)", tracksNow, doubleStep ? ", double-stepped" : "");
    err.clear();
    return true;
}

void LiveDisc::disconnect() {
    if (!thread.joinable()) { if (gw.isOpen()) { gw.deselect(); gw.close(); } return; }
    flushAll = true;
    running = false;
    cv.notify_all();
    thread.join();
    gw.deselect();
    gw.close();
    motorOn = false;
}

void LiveDisc::reread() {
    std::lock_guard<std::mutex> l(m);
    redetect = true;
    lostIndex = false;
    for (auto& t : trk) if (t.gen == t.savedGen) { t.state = UNREAD; t.present = 0; }
}

bool LiveDisc::ready(int t, int side) {
    if (t < 0 || t >= nTracks || side >= nSides) return true;          // nothing there: the controller finds no sector
    lastAsked.store(nowMs(), std::memory_order_relaxed);
    Track& k = trk[t * 2 + side];
    uint8_t s = k.state.load(std::memory_order_acquire);
    if (s == READ) {
        // A track that came back with sectors missing is read again when the BBC tries it once
        // more (a moment later: the error for this attempt has gone back to it by then).
        long long at = k.readAt.load(std::memory_order_relaxed);
        if (!at || nowMs() - at < 1000 || k.gen.load() != k.savedGen) return true;
        k.readAt.store(0);
        k.state.store(WANTED);
        cv.notify_all();
        return false;
    }
    if (s == UNREAD) {
        k.state = WANTED;
        cv.notify_all();
    }
    return false;
}

bool LiveDisc::hasSector(int t, int side, int s) {
    if (t < 0 || t >= nTracks || side >= nSides || s < 0 || s >= spt) return false;
    return (trk[t * 2 + side].present.load(std::memory_order_acquire) >> s) & 1;
}

bool LiveDisc::canWrite(int t, int side) {
    if (wprot || t < 0 || t >= nTracks || side >= nSides) return false;
    std::lock_guard<std::mutex> l(m);
    return trk[t * 2 + side].standard;
}

void LiveDisc::wrote(int t, int side) {
    if (t < 0 || t >= nTracks || side >= nSides) return;
    Track& k = trk[t * 2 + side];
    k.lastWrite = nowMs();
    k.gen.fetch_add(1, std::memory_order_release);
    cv.notify_all();
}

bool LiveDisc::formatTrack(int t, int side, const std::vector<flux::Sector>& secs, bool mfmEnc) {
    if (t == 0) lostIndex = false;                     // a fresh start
    if (wprot || lostIndex) return false;
    int maxT = cfg.drive80 && !doubleStep ? 80 : 40;
    if (t < 0 || t >= maxT || side < 0 || side > 1) return true;     // off the disc: nothing to do
    Track& k = trk[t * 2 + side];
    uint32_t present = 0;
    bool standard = !secs.empty();
    {
        std::lock_guard<std::mutex> l(m);
        k.ids.clear();
        for (auto& s : secs) {
            if (s.n != 1 || s.r >= 16 || s.data.size() != 256) { standard = false; continue; }
            memcpy(image->data() + offset(t, side, s.r), s.data.data(), 256);
            present |= 1u << s.r;
            flux::Sector id = s; id.data.clear(); id.ok = true;
            k.ids.push_back(id);
        }
        k.standard = standard;
        // the disc is now what the BBC is making it
        if (t == 0 && side == 0) {
            isMfm = mfmEnc; spt = mfmEnc ? 16 : 10;
            if (nTracks < maxT) nTracks = maxT;
            if (lastError.rfind("Not a BBC disc", 0) == 0 || lastError.rfind("Track 0 isn't", 0) == 0) lastError.clear();
        }
        formatMfm[t * 2 + side] = mfmEnc;
    }
    k.present.store(present, std::memory_order_release);
    k.readAt.store(0);
    k.state.store(READ, std::memory_order_release);
    k.urgent = true;
    wrote(t, side);
    return true;
}

bool LiveDisc::settled(int t, int side) {
    if (t < 0 || t >= 84 || side < 0 || side > 1) return true;
    Track& k = trk[t * 2 + side];
    return k.gen.load() == k.savedGen;
}

// Both sides of a cylinder in one go (one seek).
bool LiveDisc::readCylinder(int t, std::string& err) {
    for (int side = 0; side < nSides; side++) {
        Track& k = trk[t * 2 + side];
        if (k.state == READ) continue;
        setActivity("reading track " + std::to_string(t) + (side ? " side 1" : " side 0"));
        std::vector<flux::Sector> secs;
        if (!readTrack(t, side, 3, secs, isMfm, err)) {               // the controller will see no sectors
            k.present.store(0);
            k.readAt.store(nowMs());
            k.state.store(READ, std::memory_order_release);
            return false;
        }
        uint32_t present = 0;
        int good = 0;
        for (auto& s : secs) {
            if (s.r >= spt || !s.ok || s.data.size() != 256) continue;
            if ((present >> s.r) & 1) continue;
            memcpy(image->data() + offset(t, side, s.r), s.data.data(), 256);
            present |= 1u << s.r;
            good++;
        }
        {
            std::lock_guard<std::mutex> l(m);
            k.ids.clear();
            for (auto& s : secs) { flux::Sector id = s; id.data.clear(); k.ids.push_back(id); }
            std::sort(k.ids.begin(), k.ids.end(), [](const flux::Sector& a, const flux::Sector& b) { return a.r < b.r; });
            k.standard = good == spt && int(secs.size()) == spt;
            if (secs.empty()) k.standard = false;
        }
        k.present.store(present, std::memory_order_release);
        k.readAt.store(good == spt ? 0 : nowMs());
        k.state.store(READ, std::memory_order_release);
    }
    setActivity("");
    return true;
}

bool LiveDisc::writeTrack(int t, int side, std::string& err) {
    Track& k = trk[t * 2 + side];
    std::vector<flux::Sector> secs;
    {
        std::lock_guard<std::mutex> l(m);
        if (!k.standard || wprot) { k.savedGen = k.gen.load(); return true; }
        secs = k.ids;
    }
    setActivity("writing track " + std::to_string(t) + (side ? " side 1" : " side 0"));
    for (int attempt = 0; attempt < 2; attempt++) {
        uint32_t g = k.gen.load(std::memory_order_acquire);
        for (auto& s : secs) {
            s.data.assign(image->begin() + offset(t, side, s.r), image->begin() + offset(t, side, s.r) + 256);
            s.ok = true;
        }
        if (g != k.gen.load(std::memory_order_acquire)) continue;     // written to while copying: again
        if (!seekTo(t, side, err)) { log("write t%d s%d: seek failed: %s", t, side, err.c_str()); return false; }
        bool enc = formatMfm[t * 2 + side] >= 0 ? formatMfm[t * 2 + side] == 1 : bool(isMfm);
        auto fl = flux::encode(secs, gw.sampleFreq(), enc, rpm);
        unsigned long long ticks = 0;
        for (uint32_t v : fl) ticks += v;
        log("write t%d s%d (cyl %d) try %d: %s, %s, %zu flux, %.1f ms at %.1f rpm", t, side, curCyl, attempt + 1, enc ? "MFM" : "FM", describe(secs).c_str(), fl.size(), ticks * 1000.0 / gw.sampleFreq(), rpm);
        if (!gw.writeFlux(fl, err)) {
            log("  write failed: %s", err.c_str());
            if (err.rfind("No index", 0) != 0) return false;
            std::string e2;
            if (!startAgain(e2) || !seekTo(t, side, e2) || !gw.writeFlux(fl, e2)) {
                log("  and again: %s", e2.empty() ? err.c_str() : e2.c_str());
                lostIndex = true;                          // no use going on with the other tracks
                return false;
            }
            log("  written at the second go");
            err.clear();
        }
        lostIndex = false;
        // read it back to be sure
        std::vector<flux::Sector> back;
        if (!readTrack(t, side, 2, back, enc, err, 1)) { log("  read back failed: %s", err.c_str()); return false; }
        int good = 0, badData = 0, missing = 0;
        for (auto& s : secs) {
            bool found = false, same = false;
            for (auto& b : back)
                if (b.r == s.r && b.c == s.c) { found = true; if (b.ok && b.data == s.data) same = true; }
            if (same) good++; else if (found) badData++; else missing++;
        }
        log("  read back: %d of %zu right, %d different, %d missing", good, secs.size(), badData, missing);
        if (good == int(secs.size())) { k.savedGen = g; formatMfm[t * 2 + side] = -1; setActivity(""); return true; }
        err = "track " + std::to_string(t) + " didn't verify (" + std::to_string(good) + " of " + std::to_string(secs.size()) +
              " sectors right, " + std::to_string(badData) + " different, " + std::to_string(missing) + " missing)" +
              (good == 0 && missing == 0 ? ": the old data is still there, so nothing was written; is the Greaseweazle's WRT.ENA jumper fitted?" : "");
    }
    return false;
}

void LiveDisc::run() {
    std::unique_lock<std::mutex> l(m);
    for (;;) {
        bool stop = !running;
        l.unlock();
        std::string err;
        bool did = false;
        // tracks the emulator is waiting for first
        for (int i = 0; i < MAXT && !did; i++) {
            if (trk[i].state == WANTED) {
                if (redetect) {
                    std::string e;
                    setActivity("looking at the disc");
                    if (!detect(e)) { std::lock_guard<std::mutex> g(m); lastError = e; }   // the old layout stays
                }
                bool ok = readCylinder(i / 2, err);
                std::lock_guard<std::mutex> g(m);
                if (!ok) lastError = "Read failed: " + err;
                else if (lastError.rfind("Read failed", 0) == 0 || lastError.rfind("Track 0 isn't", 0) == 0) lastError.clear();
                did = true;
            }
        }
        // then changed tracks that have been left alone a moment
        long long now = nowMs();
        for (int i = 0; i < MAXT && !did; i++) {
            Track& k = trk[i];
            if (k.gen.load() == k.savedGen) continue;
            if (!stop && !flushAll && !k.urgent.load() && now - k.lastWrite.load() < 400) continue;
            k.urgent = false;
            if (!writeTrack(i / 2, i % 2, err)) {
                std::lock_guard<std::mutex> g(m);
                lastError = "Write failed: " + err;
                k.savedGen = k.gen.load();                    // don't keep hammering it
                // and what the BBC sees is what's really on the disc
                k.present.store(0); k.readAt.store(0); k.state.store(UNREAD);
                log("write t%d s%d given up: %s", i / 2, i % 2, err.c_str());
            } else {
                std::lock_guard<std::mutex> g(m);
                if (lastError.rfind("Write failed", 0) == 0) lastError.clear();
            }
            did = true;
        }
        if (!did && stop) break;
        if (!did && motorOn && nowMs() - lastAccess > 2500) { gw.motor(false); motorOn = false; cached = true; log("motor off"); }
        // Once the drive has stopped and the BBC has left the disc alone a moment, what was
        // read can't be trusted (the disc may have been changed, as on a real drive): the
        // tracks are read again when next wanted. Tracks still to be written are kept.
        if (!did && cached && !motorOn && nowMs() - lastAsked.load() > 2500) {
            bool pending = false;
            for (auto& t : trk) if (t.gen.load() != t.savedGen) pending = true;
            if (!pending) {
                for (auto& t : trk) { uint8_t r = READ; t.state.compare_exchange_strong(r, UNREAD); }
                cached = false;
                redetect = true;                       // and it may be another kind of disc
            }
        }
        l.lock();
        if (!did) cv.wait_for(l, std::chrono::milliseconds(50));
    }
}
