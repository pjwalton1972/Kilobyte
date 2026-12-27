// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A real Amiga floppy through a Greaseweazle (see livetracks.h).
#include "livetracks.h"
#include "fluxcodec.h"
#include "livedisc.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>

using amigamfm::Track;

namespace {
constexpr double CELL = 2e-6;
constexpr int SEEK_US = 3000, SETTLE_MS = 15;
constexpr int REST_MS = 2500;                            // the motor stops after this long unasked
constexpr int QUIET_MS = 250;                            // a track goes to the disc when it's been left alone this long
std::string name(int tr) { return "track " + std::to_string(tr / 2) + (tr & 1 ? " side 1" : " side 0"); }
}

long long LiveTracks::nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void LiveTracks::say(const std::string& s) { std::lock_guard<std::mutex> l(m); activity = s; }

std::string LiveTracks::status() const {
    std::lock_guard<std::mutex> l(m);
    if (!thread.joinable()) return lastError.empty() ? "Not connected" : lastError;
    std::string s = !present ? "No disk in the drive" : trk[0].cells && !trk[0].sectors.seen() ? "A disk that isn't AmigaDOS" : "An Amiga disk";
    if (present && wprot) s += ", write protected";
    if (!activity.empty()) s += " - " + activity;
    if (!lastError.empty()) s += " (" + lastError + ")";
    return s;
}

// ------------------------------------------------------------------ the emulator's side

LiveTracks::Ptr LiveTracks::get(int cyl, int side) {
    if (cyl < 0 || cyl >= CYLS || !present) return nullptr;
    asked = nowMs();
    std::lock_guard<std::mutex> l(m);
    T& t = trk[size_t(cyl * 2 + side)];
    if (t.cells && !suspect) return t.cells;
    // (only the last one counts: the head may just be passing)
    if (wanted != cyl * 2 + side) { wanted = cyl * 2 + side; wantedAt = nowMs(); }
    return nullptr;
}

void LiveTracks::wrote(int cyl, int side, Ptr cells, size_t start) {
    if (cyl < 0 || cyl >= CYLS) return;
    asked = nowMs();
    std::lock_guard<std::mutex> l(m);
    T& t = trk[size_t(cyl * 2 + side)];
    t.cells = std::move(cells);
    t.start = start;
    t.gen++;
    t.written = nowMs();
    cv.notify_all();
}

void LiveTracks::discChanged() { recheck = true; asked = nowMs(); cv.notify_all(); }

void LiveTracks::copyStart() { copyAt = 0; copying = true; cv.notify_all(); }

int LiveTracks::copyProgress(std::vector<uint8_t>* adf, int& bad) {
    if (!copying) return -1;
    std::lock_guard<std::mutex> l(m);
    int done = 0;
    bad = 0;
    for (int i = 0; i < 160; i++) if (trk[size_t(i)].cells) { done++; bad += trk[size_t(i)].errors; }
    if (done < 160 || suspect) return std::min(done, 159);
    if (adf) {
        adf->assign(901120, 0);
        for (size_t i = 0; i < 160; i++) {
            Track s = trk[i].sectors;
            if (trk[i].gen != trk[i].saved) { s = Track(); amigamfm::decode(*trk[i].cells, int(i), s); }
            for (size_t k = 0; k < 11; k++) if (s.found[k]) memcpy(adf->data() + (i * 11 + k) * 512, s.data[k], 512);
        }
    }
    return 160;
}

// ------------------------------------------------------------------ the drive

bool LiveTracks::spinUp(std::string& err) {
    if (motorOn) return true;
    // (its watchdog lets go of the drive when it's left alone, so this starts from the beginning)
    if (!gw.selectDrive(bus, unit, err) || !gw.setStepRate(SEEK_US, SETTLE_MS, err)) return false;
    curCyl = -1;
    if (!gw.motor(true)) { err = "The drive's motor didn't start"; return false; }
    motorOn = true;
    return true;
}

void LiveTracks::motorOff() {
    if (!motorOn) return;
    gw.motor(false);
    gw.deselect();
    motorOn = false;
    std::lock_guard<std::mutex> l(m);
    suspect = true;
}

// Everything from the beginning, as when connecting.
bool LiveTracks::freshStart(std::string& err) {
    gw.motor(false);
    motorOn = false; curCyl = -1;
    return gw.restart(err) && gw.selectDrive(bus, unit, err) && spinUp(err);
}

// The index pulse has gone missing.
bool LiveTracks::startAgain(std::string& err) {
    LiveDisc::logLine(("  no index pulse; the drive's signals: " + gw.signals() + ". Starting it again").c_str());
    gw.motor(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    return freshStart(err);
}

// Reads until all eleven sectors are good, or there's no more to be got. raw is one turn of the
// disc as it is, for a track with no AmigaDOS sectors. False if the drive can't read at all.
bool LiveTracks::readTrack(int tr, Track& t, Ptr& raw, std::string& err) {
    raw.reset();
    for (int go = 0; go < 5; go++) {
        if (!spinUp(err)) return false;
        const int cyl = tr / 2;
        if (cyl != curCyl) {
            if (!gw.seek(cyl, err)) { curCyl = -1; return false; }
            curCyl = cyl;
        }
        if (!gw.head(tr & 1, err)) return false;
        std::vector<uint32_t> fl, idx;
        // one turn is enough unless a sector lies across both its ends
        if (!gw.readFlux(go ? 2 : 1, fl, idx, err)) return false;
        if (idx.size() >= 2) {
            const double turn = double(idx.back() - idx.front()) / double(idx.size() - 1);
            if (turn > 0) rpm = 60.0 * gw.sampleFreq() / turn;
        }
        const double h = gw.sampleFreq() * CELL;
        std::vector<size_t> starts;
        Cells c = flux::cells(fl, h, flux::Pll::Normal, &idx, &starts);
        amigamfm::decode(c, tr, t);
        if (t.good() < 11 && go) for (auto pll : {flux::Pll::Steady, flux::Pll::Quick}) amigamfm::decode(flux::cells(fl, h, pll), tr, t);
        char line[160];
        snprintf(line, sizeof line, "amiga read %s try %d: %zu flux, %zu index, %.1f rpm: %d good of %d, %d for other tracks", name(tr).c_str(), go + 1, fl.size(), idx.size(), rpm, t.good(), t.seen(), t.others);
        LiveDisc::logLine(line);
        if (!chgWorks && cyl > 0 && gw.pin(34) == 1) chgWorks = true;
        if (t.good() == 11) return true;
        if (starts.size() >= 2 && (!raw || go == 1)) {
            const size_t a = starts[starts.size() - 2], b = starts.back();
            if (b > a + 1000 && b <= c.size()) raw = std::make_shared<const Cells>(c.begin() + long(a), c.begin() + long(b));
        }
        if (t.others && !t.seen()) curCyl = -1, gw.seek(0, err);     // perhaps the head isn't where it should be
        if (!t.seen() && go >= 1) return true;                       // not AmigaDOS: a second look is enough
    }
    return true;
}

// A track off the disc and into the emulator's hands. False: the drive can't read (no disc?).
bool LiveTracks::fetch(int tr) {
    say("reading " + name(tr));
    Track t;
    Ptr c;
    std::string err;
    if (!readTrack(tr, t, c, err)) {
        LiveDisc::logLine(("amiga read " + name(tr) + " failed: " + err).c_str());
        std::lock_guard<std::mutex> l(m);
        activity.clear();
        return false;
    }
    if (t.seen()) c = std::make_shared<const Cells>(amigamfm::encode(t, tr, 101344));
    else if (!c) c = std::make_shared<const Cells>(100000, uint8_t(0));
    std::lock_guard<std::mutex> l(m);
    T& k = trk[size_t(tr)];
    if (wanted == tr) wanted = -1;
    activity.clear();
    if (k.gen != k.saved) return true;                               // written to meanwhile: that's newer
    k.standard = t.good() == 11;
    k.errors = 11 - t.good();
    k.sectors = t;
    k.cells = c;
    return true;
}

// The disc may have been changed while the drive was stopped: is a track that tells discs
// apart (AmigaDOS's root block, or the last one used) still as it was read?
bool LiveTracks::sameDisc() {
    int tr = -1;
    Track was;
    {
        std::lock_guard<std::mutex> l(m);
        for (int i : {80, lastTrack, 0}) if (tr < 0 && trk[size_t(i)].standard && trk[size_t(i)].gen == trk[size_t(i)].saved) tr = i;
        for (int i = 0; i < 160 && tr < 0; i++) if (trk[size_t(i)].standard && trk[size_t(i)].gen == trk[size_t(i)].saved) tr = i;
        if (tr < 0) return true;                                     // nothing to go by
        was = trk[size_t(tr)].sectors;
    }
    say("checking the disk");
    Track now;
    Ptr c;
    std::string err;
    const bool read = readTrack(tr, now, c, err);
    say("");
    if (!read) return false;
    if (now.good() < 6) return false;
    for (int s = 0; s < 11; s++) if (now.ok[s] && was.ok[s] && memcmp(now.data[s], was.data[s], 512)) return false;
    return true;
}

void LiveTracks::newDisc(bool in) {
    std::lock_guard<std::mutex> l(m);
    for (auto& t : trk) {
        if (t.gen != t.saved) lastError = "The disk was changed before everything was written to it";
        t = T();
    }
    if (in) chgWorks = false;
    suspect = false;
    wanted = -1;
    present = in;
    if (in) wprot = false;
    changed++;
    LiveDisc::logLine(in ? "amiga: a disk is in" : "amiga: no disk");
}

bool LiveTracks::stillIn() {
    if (chgWorks && gw.pin(34) == 0) return false;
    std::vector<uint32_t> fl, idx;
    std::string err;
    if (!gw.readFlux(1, fl, idx, err)) return false;
    wprot = gw.writeProtected();
    return true;
}

// What the Amiga wrote, on to the disc, and read back.
bool LiveTracks::store(int tr) {
    Ptr c;
    uint32_t gen;
    size_t start;
    Track before;
    {
        std::lock_guard<std::mutex> l(m);
        T& k = trk[size_t(tr)];
        c = k.cells; gen = k.gen; start = k.start;
    }
    say("writing " + name(tr));
    std::string err;
    // AmigaDOS's sectors, read from where the writing began so that none is cut in two
    Cells turned(c->begin() + long(start % c->size()), c->end());
    turned.insert(turned.end(), c->begin(), c->begin() + long(start % c->size()));
    Cells twice = turned;
    twice.insert(twice.end(), turned.begin(), turned.end());
    Track t;
    amigamfm::decode(twice, tr, t);
    const bool dos = t.good() == 11;
    const size_t turn = size_t(60.0 / rpm / CELL);
    if (dos) turned = amigamfm::encode(t, tr, turn * 103 / 100);
    const double precomp = tr / 2 >= 40 ? gw.sampleFreq() * 140e-9 : 0;
    bool done = false;
    for (int go = 0; go < 3 && !done; go++) {
        if (!spinUp(err)) break;
        if (tr / 2 != curCyl) { if (!gw.seek(tr / 2, err)) { curCyl = -1; continue; } curCyl = tr / 2; }
        if (!gw.head(tr & 1, err)) break;
        wprot = gw.writeProtected();
        if (wprot) { err = "the disk is write protected"; break; }
        const bool sent = gw.writeFlux(flux::fromCells(turned, gw.sampleFreq() * CELL, precomp), err);
        LiveDisc::logLine(("amiga write " + name(tr) + (dos ? "" : " (not AmigaDOS)") + ": " + (sent ? "written" : err)).c_str());
        if (!sent) { std::string e; if (go < 2 && err.rfind("No index", 0) == 0) startAgain(e); continue; }
        if (!dos) { done = true; break; }                            // nothing to check it by
        Track back;
        Ptr raw;
        if (!readTrack(tr, back, raw, err)) continue;
        done = back.good() == 11 && !memcmp(back.data, t.data, sizeof t.data);
        if (!done) err = back.good() == 11 ? "it still has what was there before (is the Greaseweazle's write enable jumper fitted?)" : "it couldn't be read back";
    }
    std::lock_guard<std::mutex> l(m);
    T& k = trk[size_t(tr)];
    activity.clear();
    if (done) {
        if (lastError.rfind("Couldn't write", 0) == 0) lastError.clear();
        k.standard = dos; k.errors = 11 - t.good(); k.sectors = t;
    } else {
        lastError = "Couldn't write " + name(tr) + ": " + err;
        LiveDisc::logLine(("amiga: " + lastError).c_str());
        if (k.gen == gen) { const uint32_t g = k.gen; k = T(); k.gen = g; }   // the Amiga sees what's really there
    }
    k.saved = gen;
    return done;
}

// ------------------------------------------------------------------ the thread

bool LiveTracks::connect(const std::string& port, int b, int u, std::string& err) {
    disconnect();
    bus = b; unit = u;
    lastError.clear(); activity.clear();
    LiveDisc::logLine(("amiga connect: port '" + port + "', bus " + std::to_string(b) + " unit " + std::to_string(u)).c_str());
    if (!gw.open(port, err)) { LiveDisc::logLine(("  open failed: " + err).c_str()); return false; }
    LiveDisc::logLine(("  " + gw.description() + " on " + gw.portName()).c_str());
    motorOn = false;
    std::vector<uint32_t> fl, idx;
    std::string none;
    if (!spinUp(err) || !gw.seek(0, err)) {                          // no drive there
        LiveDisc::logLine(("  connect failed: " + err).c_str());
        gw.deselect(); gw.close(); motorOn = false;
        return false;
    }
    curCyl = 0;
    const bool in = gw.readFlux(1, fl, idx, none);
    if (!in && gw.cableReversed()) {
        err = Greaseweazle::reversedText();
        LiveDisc::logLine(("  connect failed: " + err).c_str());
        gw.deselect(); gw.close(); motorOn = false;
        return false;
    }
    newDisc(in);
    if (in) wprot = gw.writeProtected();
    asked = nowMs();
    running = true;
    thread = std::thread([this] { run(); });
    return true;
}

void LiveTracks::disconnect() {
    copying = false;
    if (thread.joinable()) {
        running = false;
        cv.notify_all();
        thread.join();
    }
    if (gw.isOpen()) { gw.deselect(); gw.close(); }
    motorOn = false;
    present = false;
}

void LiveTracks::run() {
    long long lastProbe = nowMs(), lastPoke = 0;
    int step = 2;                                                    // which way the Amiga's going
    for (;;) {
        const bool stop = !running;
        if (!present) {
            if (stop) break;
            // look for a disc when the Amiga does (it steps the head every so often)
            if ((probe || recheck) && (recheck || nowMs() - lastProbe > 2500)) {
                probe = recheck = false;
                std::vector<uint32_t> fl, idx;
                std::string err;
                if (freshStart(err) && gw.seek(0, err) && gw.readFlux(1, fl, idx, err)) { curCyl = 0; newDisc(true); wprot = gw.writeProtected(); }
                else motorOff();
                lastProbe = nowMs();
                continue;
            }
            std::unique_lock<std::mutex> l(m);
            cv.wait_for(l, std::chrono::milliseconds(100));
            continue;
        }
        probe = false;
        if (recheck.exchange(false)) { suspect = false; newDisc(false); probe = true; lastProbe = 0; continue; }

        int want = -1, write = -1, next = -1;
        bool check = false, settling = false;
        {
            std::lock_guard<std::mutex> l(m);
            for (int i = 0; i < CYLS * 2; i++) {
                T& t = trk[size_t(i)];
                if (t.gen != t.saved && write < 0 && (stop || nowMs() - t.written > QUIET_MS)) write = i;
            }
            if (wanted >= 0) { if (nowMs() - wantedAt >= 8) want = wanted; else settling = true; }
            check = suspect && (want >= 0 || write >= 0 || (copying && !stop));
        }
        if (check) {
            bool same = sameDisc();
            if (!same) { std::string e; if (startAgain(e)) same = sameDisc(); }          // (or the drive only didn't start)
            if (!same) {
                // another disc, or none
                std::vector<uint32_t> fl, idx;
                std::string err;
                const bool in = spinUp(err) && gw.readFlux(1, fl, idx, err);
                newDisc(false);
                if (in) { newDisc(true); wprot = gw.writeProtected(); } else motorOff();
                lastProbe = nowMs();
                continue;
            }
            wprot = gw.writeProtected();
            std::lock_guard<std::mutex> l(m);
            suspect = false;
            if (wanted >= 0 && trk[size_t(wanted)].cells) wanted = -1;
            continue;
        }
        if (want >= 0 && !stop) {
            if (want / 2 != lastTrack / 2) step = want > lastTrack ? 2 : -2;
            lastTrack = want;
            if (!fetch(want)) {
                // once more from the start, in case it had only lost its place
                std::string err;
                startAgain(err);
                if (!spinUp(err) || !gw.seek(0, err) || !fetch(want)) { newDisc(false); motorOff(); lastProbe = nowMs(); }
            }
            continue;
        }
        if (write >= 0) { store(write); continue; }
        if (stop) break;
        if (settling) { std::this_thread::sleep_for(std::chrono::milliseconds(2)); continue; }
        // ahead of being asked: the other side, then the next cylinder's
        if (motorOn && !suspect) {
            std::lock_guard<std::mutex> l(m);
            if (copying) { for (int i = 0; i < 160 && next < 0; i++) if (!trk[size_t(i)].cells) next = i; }
            else if (nowMs() - asked < 1000)
                for (int i : {lastTrack ^ 1, lastTrack + step, (lastTrack + step) ^ 1})
                    if (next < 0 && i >= 0 && i < 160 && !trk[size_t(i)].cells) next = i;
        } else if (copying) { std::string err; spinUp(err); continue; }
        if (next >= 0) {
            if (!fetch(next)) {
                std::string err;
                if (startAgain(err) && fetch(next)) continue;
                newDisc(false); motorOff(); lastProbe = nowMs(); copying = false;
            }
            continue;
        }
        if (motorOn && nowMs() - asked > REST_MS) motorOff();
        // With the motor off, a drive that says when its disc has been out is asked now and then.
        if (!motorOn && chgWorks && nowMs() - lastPoke > 2000) {
            std::string err;
            const bool out = gw.selectDrive(bus, unit, err) && gw.pin(34) == 0;
            gw.deselect();
            if (out) { newDisc(false); probe = true; lastProbe = 0; }
            lastPoke = nowMs();
        }
        // is the disc still in? (And left alone, its watchdog would stop the motor.)
        if (motorOn && nowMs() - lastPoke > 1000) {
            std::string err;
            if (!stillIn() && !(startAgain(err) && !(chgWorks && gw.pin(34) == 0) && gw.seek(0, err) && sameDisc())) { newDisc(false); probe = true; lastProbe = nowMs() - 1500; motorOff(); }
            lastPoke = nowMs();
        }
        std::unique_lock<std::mutex> l(m);
        cv.wait_for(l, std::chrono::milliseconds(20));
    }
}
