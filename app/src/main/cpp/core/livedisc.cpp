// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A real disc through a Greaseweazle (see livedisc.h).
#include "livedisc.h"
#include <algorithm>
#include <chrono>
#include <thread>
#include <cstring>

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
        motorOn = true;
        wprot = gw.writeProtected();                   // another disc may be in now
    }
    lastAccess = nowMs();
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
bool LiveDisc::readTrack(int t, int side, int tries, std::vector<flux::Sector>& out, bool mfmEnc, std::string& err) {
    out.clear();
    if (!seekTo(t, side, err)) return false;
    for (int a = 0; a < tries; a++) {
        std::vector<uint32_t> fl, idx;
        if (!gw.readFlux(2, fl, idx, err)) {
            // a disc just put in may still be getting up to speed, or the head lost its place:
            // wait, find track 0 again, and have another go
            std::this_thread::sleep_for(std::chrono::milliseconds(1200));
            curCyl = -1;
            std::string e2;
            if (!gw.seek(0, e2) || !seekTo(t, side, err) || !gw.readFlux(2, fl, idx, err)) return false;
            err.clear();
        }
        if (idx.size() >= 2) {
            double ticks = double(idx.back() - idx.front()) / double(idx.size() - 1);
            if (ticks > 0) rpm = 60.0 * gw.sampleFreq() / ticks;
        }
        for (auto& s : flux::decode(fl, gw.sampleFreq(), mfmEnc)) {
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
    if (!gw.open(c.port, err)) return false;
    auto fail = [&](const std::string& e) { err = e; gw.deselect(); gw.close(); motorOn = false; return false; };
    if (!gw.selectDrive(c.bus, c.unit, err)) return fail(err);
    // 40-track drives step slowly (6ms a track at best); 80-track ones can go faster
    if (!gw.setStepRate(c.drive80 ? 6000 : 12000, 25, err)) return fail(err);
    motorOn = false; curCyl = -1; doubleStep = false;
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
            if (!gw.readFlux(2, fl, idx, err)) { doubleStep = wasDouble; return false; }
        }
        flux0 = fl.size();
        fm = flux::decode(fl, gw.sampleFreq(), false);
        mf = flux::decode(fl, gw.sampleFreq(), true);
    }
    bool m2 = mf.size() > fm.size();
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
    if (wprot) return false;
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
    wrote(t, side);
    return true;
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
        if (!k.standard || wprot) { k.savedGen = k.gen; return true; }
        secs = k.ids;
    }
    setActivity("writing track " + std::to_string(t) + (side ? " side 1" : " side 0"));
    for (int attempt = 0; attempt < 3; attempt++) {
        uint32_t g = k.gen.load(std::memory_order_acquire);
        for (auto& s : secs) {
            s.data.assign(image->begin() + offset(t, side, s.r), image->begin() + offset(t, side, s.r) + 256);
            s.ok = true;
        }
        if (g != k.gen.load(std::memory_order_acquire)) continue;     // written to while copying: again
        if (!seekTo(t, side, err)) return false;
        bool enc = formatMfm[t * 2 + side] >= 0 ? formatMfm[t * 2 + side] == 1 : bool(isMfm);
        if (!gw.writeFlux(flux::encode(secs, gw.sampleFreq(), enc, rpm), err)) return false;
        // read it back to be sure
        std::vector<flux::Sector> back;
        if (!readTrack(t, side, 2, back, enc, err)) return false;
        int good = 0;
        for (auto& s : secs)
            for (auto& b : back)
                if (b.r == s.r && b.c == s.c && b.ok && b.data == s.data) { good++; break; }
        if (good == int(secs.size())) { k.savedGen = g; formatMfm[t * 2 + side] = -1; setActivity(""); return true; }
        err = "track " + std::to_string(t) + " didn't verify";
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
            if (!stop && !flushAll && now - k.lastWrite.load() < 400) continue;
            if (!writeTrack(i / 2, i % 2, err)) {
                std::lock_guard<std::mutex> g(m);
                lastError = "Write failed: " + err;
                k.savedGen = k.gen;                    // don't keep hammering it
            } else {
                std::lock_guard<std::mutex> g(m);
                if (lastError.rfind("Write failed", 0) == 0) lastError.clear();
            }
            did = true;
        }
        if (!did && stop) break;
        if (!did && motorOn && nowMs() - lastAccess > 2500) { gw.motor(false); motorOn = false; cached = true; }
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
