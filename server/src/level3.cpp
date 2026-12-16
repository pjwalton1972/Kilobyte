// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "level3.h"
#include "adfshd.h"
#include "../../app/src/main/cpp/machines/bbc/bbc.h"
#include <cstdio>
#include <ctime>
#include <sys/stat.h>

// The BBC's ROM set, in the order the Bbc class takes them (missing ones are
// left blank: only the Model B's, ADFS, DNFS and the Tube OS are needed here).
static const struct { const char* name; size_t size; bool needed; } ROMS[] = {
    {"bbc-os12.rom", 16384, true}, {"bbc-basic2.rom", 16384, true}, {"bbc-dfs226.rom", 16384, true},
    {"bbc-teletext.rom", 46080, false}, {"bbcmaster-mos320.rom", 131072, false}, {"bbcmaster-mos320.cmos", 64, false},
    {"bbc-adfs130.rom", 16384, true}, {"bbc-dnfs.rom", 16384, true}, {"bbcmaster-anfs425.rom", 16384, false},
    {"amcom-enet614b.rom", 16384, false}, {"amcom-enet623m.rom", 16384, false}, {"bbc-tube6502.rom", 2048, true},
};

// Level 3's files: the server program and the disc set-up program.
static const char* L3_FILES[] = {"FS3-092", "WFSInit"};
static const char* L3_EXTRAS[] = {"StartFS3", "EditPass", "CopyF", "AForm", "Verify", "Backup", "WFSInitFul", "Y2KFS3"};

static bool readFile(const std::string& p, std::vector<uint8_t>& out) {
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize(size_t(n > 0 ? n : 0));
    bool ok = out.empty() || fread(out.data(), 1, out.size(), f) == out.size();
    fclose(f);
    return ok;
}

static bool exists(const std::string& p) { struct stat s; return stat(p.c_str(), &s) == 0; }

Level3::Level3(const std::string& dataDir) : dir(dataDir) {}
Level3::~Level3() { stop(); }

std::vector<std::string> Level3::missing() const {
    std::vector<std::string> out;
    for (auto& r : ROMS) if (r.needed && !exists(dir + "/roms/" + r.name)) out.push_back(std::string("roms/") + r.name);
    if (!installed()) for (auto* f : L3_FILES) if (!exists(dir + "/level3/" + f)) out.push_back(std::string("level3/") + f);
    return out;
}

bool Level3::installed() const { return exists(disc()); }

std::vector<uint8_t> Level3::romSet() const {
    std::vector<uint8_t> set;
    for (auto& r : ROMS) {
        std::vector<uint8_t> d;
        if (!readFile(dir + "/roms/" + r.name, d)) d.clear();
        d.resize(r.size, 0);
        set.insert(set.end(), d.begin(), d.end());
    }
    return set;
}

std::string Level3::stateText() const {
    switch (st) {
        case Off: return "Stopped";
        case NeedsFiles: return "Needs files";
        case Installing: return "Installing";
        case Starting: return "Starting";
        case Running: return "Running";
        case Failed: return "Failed";
    }
    return "";
}

bool Level3::boot() {
    auto roms = romSet();
    bbc = std::make_unique<Bbc>(roms.data(), roms.size());
    bbc->setOption(OPT_SECOND_PROCESSOR, 1);
    if (bbc->getOption(OPT_SECOND_PROCESSOR) != 1) { msg = "The Tube OS ROM (bbc-tube6502.rom) isn't usable"; return false; }
    bbc->setOption(OPT_ECONET, stn);
    if (bbc->attachHardDiskFile(disc()) != 0) { msg = "The hard disc can't be opened"; return false; }
    return true;
}

// A new disc: the Level 3 files on an ADFS disc of 10 MB (306 cylinders,
// 4 heads), the rest for WFSInit to make the file server's.
bool Level3::makeDisc() {
    std::vector<adfshd::File> files;
    for (auto* f : L3_FILES) {
        std::vector<uint8_t> d;
        if (!readFile(dir + "/level3/" + f, d)) { msg = std::string("level3/") + f + " is missing"; return false; }
        files.push_back(adfshd::basicOr(f, d, 0x400, 0x400));
    }
    for (auto* f : L3_EXTRAS) {
        std::vector<uint8_t> d;
        if (readFile(dir + "/level3/" + f, d)) files.push_back(adfshd::basicOr(f, d, 0xFFFF0000, 0xFFFF0000));
    }
    if (exists(disc())) rename(disc().c_str(), (disc() + ".old").c_str());
    if (!adfshd::make(disc(), 306, 4, files)) { msg = "The hard disc can't be written"; return false; }
    return true;
}

static std::string two(int n) { char b[4]; snprintf(b, sizeof b, "%02d", n % 100); return b; }

static std::string today() {
    time_t t = time(nullptr);
    struct tm lt;
    localtime_r(&t, &lt);
    return two(lt.tm_mday) + "/" + two(lt.tm_mon + 1) + "/" + two(lt.tm_year);
}

static std::string now() {
    time_t t = time(nullptr);
    struct tm lt;
    localtime_r(&t, &lt);
    return two(lt.tm_hour) + ":" + two(lt.tm_min) + ":" + two(lt.tm_sec);
}

// WFSInit, answered: drive 0, the disc's name, the next drive, today's date,
// a password file (with only SYST in it), no master directories.
void Level3::runInstall() {
    script = {
        {">", "*ADFS\r"},
        {">", "CHAIN \"WFSInit\"\r"},
        {"Drive number:", "0\r"},
        {"Disc name   :", name + "\r"},
        {"Next drive  :", "1\r"},
        {"(dd/mm/yy):", today() + "\r"},
        {"Password file (Y/N) :", "Y\r"},
        {"1 :", "\r"},
        {"directories (Y/N) :", "N\r"},
        {"** Disc initialised **", "", true},
    };
    scriptKind = INSTALL; stepAt = 0; stepFrames = 0; stepTimeout = 0;
    st = Installing; msg = "Setting up the Level 3 disc";
}

// The file server, started: the date and time from this computer's clock,
// one drive, start (S), and the number of stations.
void Level3::runBoot() {
    script = {
        {">", "*ADFS\r"},
        {">", "*/FS3-092\r"},
        {"Date (DD/MM/YY) =", today() + "\r"},
        {"Time (HH:MM:SS) =", now() + "\r"},
        {"Number of drives:", "1\r"},
        {"Command :", "S\r"},
        {"Stations:", std::to_string(users) + "\r"},
        {"Starting - Ready", "", true},
    };
    scriptKind = BOOT; stepAt = 0; stepFrames = 0; stepTimeout = 0;
    st = Starting; msg = "Starting Level 3";
}

void Level3::start(int station, int stations, const std::string& discName) {
    std::lock_guard<std::mutex> g(m);
    stn = station; users = stations; if (!discName.empty()) name = discName;
    bbc.reset();
    scriptKind = NONE;
    if (!missing().empty()) { st = NeedsFiles; msg = "Missing: "; for (auto& s : missing()) msg += s + " "; return; }
    if (!installed()) {
        if (!makeDisc()) { st = Failed; return; }
        FILE* f = fopen((disc() + ".new").c_str(), "wb");      // marks a disc being set up
        if (f) fclose(f);
    }
    if (!boot()) { st = Failed; bbc.reset(); return; }
    // A disc that WFSInit hasn't finished setting up is set up (again).
    if (exists(disc() + ".new")) runInstall();
    else runBoot();
}

void Level3::reinstall(int station, int stations, const std::string& discName) {
    {
        std::lock_guard<std::mutex> g(m);
        bbc.reset();
        stn = station; users = stations; if (!discName.empty()) name = discName;
        if (!missing().empty()) { st = NeedsFiles; msg = "Missing: "; for (auto& s : missing()) msg += s + " "; return; }
        if (!makeDisc()) { st = Failed; return; }
        FILE* f = fopen((disc() + ".new").c_str(), "wb");
        if (f) fclose(f);
    }
    start(station, stations, discName);
}

void Level3::stop() {
    std::lock_guard<std::mutex> g(m);
    if (bbc) bbc->flushHardDiskFile("");
    bbc.reset();
    st = Off; msg.clear(); scriptKind = NONE;
}

std::vector<std::string> Level3::screen(int* cursorRow) const {
    std::lock_guard<std::mutex> g(m);
    std::vector<std::string> lines;
    if (!bbc) return lines;
    const uint8_t* c6 = bbc->crtcForTest();
    auto addr = [](int hi, int lo) { return ((((hi & 0x3F) ^ 0x20) + 0x74) << 8 | lo) & 0xFFFF; };
    int st0 = addr(c6[12], c6[13]), cur = addr(c6[14], c6[15]);
    if (cursorRow) {
        int off = cur - st0;
        if (off < 0) off += 0x400;
        *cursorRow = off / 40;
    }
    for (int y = 0; y < 25; y++) {
        std::string ln;
        for (int x = 0; x < 40; x++) {
            int ad = st0 + y * 40 + x;
            if (ad >= 0x8000) ad -= 0x400;
            int c = bbc->peek(uint16_t(ad)) & 0x7F;
            ln += c >= 32 && c < 127 ? char(c) : ' ';
        }
        ln.erase(ln.find_last_not_of(' ') + 1);
        lines.push_back(ln);
    }
    return lines;
}

void Level3::type(const std::string& text) {
    std::lock_guard<std::mutex> g(m);
    if (bbc) bbc->typeForTest(text);
}

void Level3::flush() {
    std::lock_guard<std::mutex> g(m);
    if (bbc) bbc->flushHardDiskFile("");
}

static std::string rtrim(std::string s) { s.erase(s.find_last_not_of(' ') + 1); return s; }

void Level3::scriptFrame() {
    if (scriptKind == NONE || stepAt >= script.size()) return;
    stepFrames++;
    if (stepFrames < 10) return;                     // let the screen settle
    // the screen, without taking the lock again
    const uint8_t* c6 = bbc->crtcForTest();
    auto addr = [](int hi, int lo) { return ((((hi & 0x3F) ^ 0x20) + 0x74) << 8 | lo) & 0xFFFF; };
    int st0 = addr(c6[12], c6[13]), cur = addr(c6[14], c6[15]);
    auto line = [&](int y) {
        std::string ln;
        for (int x = 0; x < 40; x++) {
            int ad = st0 + y * 40 + x;
            if (ad >= 0x8000) ad -= 0x400;
            int c = bbc->peek(uint16_t(ad)) & 0x7F;
            ln += c >= 32 && c < 127 ? char(c) : ' ';
        }
        return rtrim(ln);
    };
    int off = cur - st0;
    if (off < 0) off += 0x400;
    int row = off / 40;
    const Step& s = script[stepAt];
    bool seen = false;
    if (s.anywhere) { for (int y = 0; y < 25 && !seen; y++) seen = line(y).find(s.prompt) != std::string::npos; }
    else {
        std::string l = line(row < 25 ? row : 24);
        seen = l.size() >= s.prompt.size() && l.compare(l.size() - s.prompt.size(), s.prompt.size(), s.prompt) == 0;
    }
    if (seen) {
        if (!s.answer.empty()) bbc->typeForTest(s.answer);
        stepAt++; stepFrames = 0; stepTimeout = 0;
        if (stepAt == script.size()) {
            if (scriptKind == INSTALL) {
                remove((disc() + ".new").c_str());
                bbc->flushHardDiskFile("");
                scriptKind = NONE;
                // Start the file server on the new disc: a fresh BBC.
                bbc.reset();
                if (!boot()) { st = Failed; bbc.reset(); return; }
                runBoot();
            } else {
                scriptKind = NONE;
                st = Running; msg = "Level 3 is running on station " + std::to_string(stn);
            }
        }
        return;
    }
    // Disc set-up takes a few minutes of emulated time; anything else not long.
    int limit = scriptKind == INSTALL ? 50 * 600 : 50 * 120;
    if (++stepTimeout > limit) {
        st = Failed;
        msg = "Level 3 didn't show \"" + s.prompt + "\" (see the console)";
        scriptKind = NONE;
    }
}

void Level3::frame() {
    std::lock_guard<std::mutex> g(m);
    if (!bbc) return;
    static uint32_t px[Bbc::W * Bbc::H];
    static int16_t au[4096];
    bbc->runFrame(px, au, 4096);
    scriptFrame();
    if (bbc && ++flushTimer >= 50 * 30) { flushTimer = 0; bbc->flushHardDiskFile(""); }   // every 30 seconds
}
