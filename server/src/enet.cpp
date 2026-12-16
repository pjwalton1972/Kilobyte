// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include <algorithm>
#include "enet.h"
#include "bbcscreen.h"
#include <cctype>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

// The Model B's ROMs, from the data folder's roms/ (as Level 3's BBC).
static const struct { const char* name; size_t size; bool needed; } ROMS[] = {
    {"bbc-os12.rom", 16384, true}, {"bbc-basic2.rom", 16384, true}, {"bbc-dfs226.rom", 16384, true},
    {"bbc-teletext.rom", 46080, false}, {"bbcmaster-mos320.rom", 131072, false}, {"bbcmaster-mos320.cmos", 64, false},
    {"bbc-adfs130.rom", 16384, false}, {"bbc-dnfs.rom", 16384, true}, {"bbcmaster-anfs425.rom", 16384, false},
    {"amcom-enet614b.rom", 16384, false}, {"amcom-enet623m.rom", 16384, false}, {"bbc-tube6502.rom", 2048, false},
};

static bool exists(const std::string& p) { struct stat s; return stat(p.c_str(), &s) == 0; }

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

EnetServer::EnetServer(const std::string& dataDir) : data(dataDir), dir(dataDir + "/enet") { mkdir(dir.c_str(), 0755); }
EnetServer::~EnetServer() { stop(); }

std::vector<std::string> EnetServer::missing() const {
    std::vector<std::string> out;
    for (auto& r : ROMS) if (r.needed && !exists(data + "/roms/" + r.name)) out.push_back(std::string("roms/") + r.name);
    if (!exists(dir + "/amcom-wfs634b.rom")) out.push_back("enet/amcom-wfs634b.rom");
    if (!hasDisc()) out.push_back("a Winchester (make one below)");
    return out;
}

bool EnetServer::hasDisc() const { return exists(disc()); }

std::string EnetServer::stateText() const {
    switch (st) {
        case Off: return "Stopped";
        case NeedsFiles: return "Needs files";
        case Running: return "Running";
        case Failed: return "Failed";
    }
    return "";
}

// A blank Winchester as WFS lays one out: the root catalogue, and the user
// table in a subdisc at sector 8, with user 00 (the manager) and a password.
bool EnetServer::makeDisc(int mb, const std::string& passIn, std::string& err) {
    std::lock_guard<std::mutex> g(m);
    if (bbc) { bbc->flushHardDiskFile(""); bbc.reset(); st = Off; }
    std::string pass = passIn;
    for (auto& c : pass) c = char(toupper(uint8_t(c)));
    pass = (pass + "    ").substr(0, 4);
    auto hex = [](const char* h) { std::vector<uint8_t> b; for (size_t i = 0; h[i] && h[i + 1]; i += 2) b.push_back(uint8_t(std::stoi(std::string(h + i, 2), nullptr, 16))); return b; };
    auto root = hex("09000000000000085553455253202020202020202020200000400000000000ff");
    auto users = hex("2020202000204000555345525320202000000000080000200920202020202020");
    memcpy(users.data(), pass.data(), 4);
    users[0x0B] |= 0x80;                                  // the manager's privilege
    users[4] = 0xFF;                                      // and the top priority (*WHO: Priority FF)
    int secs = mb * 4096 / 132 * 132;
    std::vector<uint8_t> head(9 * 256);
    memcpy(&head[0x20], root.data(), root.size());
    memcpy(&head[8 * 256], users.data(), users.size());
    // The root catalogue is where the manager's record points (sector &4020):
    // its header, laid out as WFS's own *DEFSUB lays out a subdisc's, gives the
    // name $, the size in sectors (16 bits, so at most &FFFF), 8 catalogue
    // sectors, and the owner, user 0000 (bytes &10 and 4, high and low).
    const long ROOT = 0x4020;
    long rootSize = std::min<long>(secs - ROOT, 0xFFFF);
    std::vector<uint8_t> rootHead = hex("2020202000200000242020202020202000000000000000000820202020202020");
    rootHead[6] = uint8_t(rootSize >> 8); rootHead[7] = uint8_t(rootSize);
    if (hasDisc()) rename(disc().c_str(), (disc() + ".old").c_str());
    FILE* f = fopen(disc().c_str(), "wb");
    bool ok = f && fwrite(head.data(), 1, head.size(), f) == head.size()
        && fseek(f, ROOT * 256, SEEK_SET) == 0 && fwrite(rootHead.data(), 1, rootHead.size(), f) == rootHead.size()
        && fseek(f, long(secs) * 256 - 1, SEEK_SET) == 0 && fputc(0, f) != EOF;
    if (f && fclose(f) != 0) ok = false;
    if (!ok) { remove(disc().c_str()); err = "Couldn't make the Winchester"; return false; }
    return true;
}

void EnetServer::start(int station) {
    std::lock_guard<std::mutex> g(m);
    startLocked(station);
}

void EnetServer::startLocked(int station) {
    if (bbc) { bbc->flushHardDiskFile(""); bbc.reset(); }
    stn = station;
    auto miss = missing();
    if (!miss.empty()) { st = NeedsFiles; msg = "Missing: "; for (auto& s : miss) msg += s + " "; return; }
    std::vector<uint8_t> set, wfs;
    for (auto& r : ROMS) {
        std::vector<uint8_t> d;
        if (!readFile(data + "/roms/" + r.name, d)) d.clear();
        d.resize(r.size, 0);
        set.insert(set.end(), d.begin(), d.end());
    }
    if (!readFile(dir + "/amcom-wfs634b.rom", wfs) || wfs.size() < 16384) { st = Failed; msg = "The WFS ROM isn't usable"; return; }
    bbc = std::make_unique<Bbc>(set.data(), set.size());
    bbc->setOption(OPT_ECONET, station);
    // Its printer port: what it prints is added to enet/printer.txt.
    bbc->printer = [this](uint8_t v) {
        if (!printer) printer = fopen(printoutPath().c_str(), "ab");
        if (!printer) return;
        if (v == 0x0D) { fputc('\n', printer); fflush(printer); }
        else if (v != 0x0A) fputc(v, printer);
    };
    if (bbc->attachHardDiskFile(disc()) != 0) { bbc.reset(); st = Failed; msg = "The Winchester can't be opened"; return; }
    std::string err;
    bbc->load(wfs.data(), wfs.size(), "rom", true, err);
    // Select WFS, open the network to the stations, take *ASK messages from
    // them (shown in the log; with *ASKOFF a station's *ASK hangs), and show the log.
    bbc->typeLater("*WFS\r*NETON\r*ASKON\r*REPORT\r", 100);
    st = Running;
    msg = "E-Net is running on station " + std::to_string(station);
}

void EnetServer::stop() {
    std::lock_guard<std::mutex> g(m);
    if (printer) { fclose(printer); printer = nullptr; }
    if (bbc) bbc->flushHardDiskFile("");
    bbc.reset();
    st = Off; msg.clear();
}

void EnetServer::frame() {
    std::lock_guard<std::mutex> g(m);
    if (!bbc) return;
    static uint32_t px[Bbc::W * Bbc::H];
    static int16_t au[4096];
    bbc->runFrame(px, au, 4096);
    if (job.step >= 0) jobStep();
    if (bbc && ++flushTimer >= 50 * 30) { flushTimer = 0; bbc->flushHardDiskFile(""); }
}

void EnetServer::flush() {
    std::lock_guard<std::mutex> g(m);
    if (bbc) bbc->flushHardDiskFile("");
}

std::vector<std::string> EnetServer::screen(int* cursorRow) const {
    std::lock_guard<std::mutex> g(m);
    if (!bbc) return {};
    return mode7Text(*bbc, cursorRow);
}

void EnetServer::keepNetTime(bool on) {
    std::lock_guard<std::mutex> g(m);
    if (bbc) bbc->keepsNetTime = on;
}

EconetStation* EnetServer::adlc() const {
    std::lock_guard<std::mutex> g(m);
    return bbc ? &bbc->adlc : nullptr;
}

void EnetServer::type(const std::string& text) {
    std::lock_guard<std::mutex> g(m);
    if (bbc) bbc->typeForTest(text);
}

// ---------------------------------------------------------------- users

static const long USER_TABLE = 8;          // sector
static const int MAX_USER = 0x47;

static std::string padded(const std::string& t, size_t n) {
    std::string r;
    for (char c : t) if (r.size() < n) r += char(toupper(uint8_t(c)));
    while (r.size() < n) r += ' ';
    return r;
}

static std::string trimmed(const uint8_t* p, size_t n) {
    std::string r;
    for (size_t i = 0; i < n; i++) { char c = char(p[i] & 0x7F); r += c >= 32 && c < 127 ? c : ' '; }
    r.erase(r.find_last_not_of(' ') + 1);
    return r;
}

bool EnetServer::users(std::vector<User>& out, std::string& err) {
    std::lock_guard<std::mutex> g(m);
    if (bbc) bbc->flushHardDiskFile("");
    std::vector<uint8_t> d;
    if (!readFile(disc(), d) || d.size() < size_t(USER_TABLE * 256 + (MAX_USER + 1) * 32)) { err = "There's no Winchester"; return false; }
    for (int n = 0; n <= MAX_USER; n++) {
        const uint8_t* r = &d[size_t(USER_TABLE * 256 + n * 32)];
        if (!r[8]) continue;
        User u;
        u.number = n; u.priority = r[4]; u.home = r[5] | r[6] << 8;
        u.name = n == 0 ? "Manager" : trimmed(r + 8, 8);
        u.sizeK = 0;
        size_t h = size_t(u.home) * 256;
        if (h + 32 <= d.size()) { u.homeName = trimmed(&d[h + 8], 8); u.sizeK = (d[h + 6] << 8 | d[h + 7]) / 4; }
        out.push_back(u);
    }
    return true;
}

bool EnetServer::patchDisc(const std::function<bool(std::vector<uint8_t>&, std::string&)>& fn, std::string& err) {
    bool wasRunning = bbc != nullptr;
    if (bbc) { bbc->flushHardDiskFile(""); bbc.reset(); }
    std::vector<uint8_t> d;
    bool ok = readFile(disc(), d) && d.size() >= size_t(USER_TABLE * 256 + (MAX_USER + 1) * 32);
    if (!ok) err = "There's no Winchester";
    if (ok) ok = fn(d, err);
    if (ok) {
        FILE* f = fopen(disc().c_str(), "r+b");
        // only the changed part matters, but the image is small enough to write whole
        ok = f && fwrite(d.data(), 1, d.size(), f) == d.size();
        if (f && fclose(f) != 0) ok = false;
        if (!ok) err = "Couldn't write the Winchester";
    }
    if (wasRunning) startLocked(stn);
    return ok;
}

bool EnetServer::editUser(int number, const std::string& password, int priority, std::string& err) {
    std::lock_guard<std::mutex> g(m);
    if (job.step >= 0) { err = "Busy adding a user"; return false; }
    return patchDisc([&](std::vector<uint8_t>& d, std::string& e) {
        uint8_t* r = &d[size_t(USER_TABLE * 256 + number * 32)];
        if (number < 0 || number > MAX_USER || !r[8]) { e = "There's no such user"; return false; }
        if (!password.empty()) memcpy(r, padded(password, 4).data(), 4);
        if (priority >= 0) r[4] = uint8_t(priority);
        return true;
    }, err);
}

bool EnetServer::removeUser(int number, std::string& err) {
    std::lock_guard<std::mutex> g(m);
    if (job.step >= 0) { err = "Busy adding a user"; return false; }
    if (number == 0) { err = "The manager can't be removed"; return false; }
    return patchDisc([&](std::vector<uint8_t>& d, std::string& e) {
        uint8_t* r = &d[size_t(USER_TABLE * 256 + number * 32)];
        if (number < 0 || number > MAX_USER || !r[8]) { e = "There's no such user"; return false; }
        memset(r, 0, 32);
        return true;
    }, err);
}

bool EnetServer::addUser(int number, const std::string& name, const std::string& password, int priority, int sizeK,
                         const std::string& managerPassword, std::string& err) {
    std::lock_guard<std::mutex> g(m);
    if (job.step >= 0) { err = "Already adding a user"; return false; }
    if (!bbc) { err = "E-Net isn't running"; return false; }
    if (number < 1 || number > MAX_USER) { err = "User numbers go from 01 to 47"; return false; }
    if (password.empty() || password.size() > 4) { err = "A password is 1 to 4 characters"; return false; }
    if (sizeK < 4 || sizeK > 0x3FFF) { err = "The home area's size is out of range"; return false; }
    bbc->flushHardDiskFile("");
    std::vector<uint8_t> d;
    if (!readFile(disc(), d) || d.size() < size_t(USER_TABLE * 256 + (MAX_USER + 1) * 32)) { err = "There's no Winchester"; return false; }
    if (d[size_t(USER_TABLE * 256 + number * 32 + 8)]) { err = "That user is already there"; return false; }
    char sub[8];
    snprintf(sub, sizeof sub, "U%02X", number);
    job = Job();
    job.number = number; job.priority = priority; job.sizeK = sizeK;
    job.name = name.empty() ? sub : name; job.password = password; job.manager = managerPassword; job.sub = sub;
    job.step = 0; job.wait = 0;
    jobMsg = "Adding user " + std::string(sub + 1) + "…";
    return true;
}

bool EnetServer::busy() const { std::lock_guard<std::mutex> g(m); return job.step >= 0; }
std::string EnetServer::jobMessage() const { std::lock_guard<std::mutex> g(m); return jobMsg; }

// The console's screen since CLS, as one string, to look for errors.
static std::string screenText(Bbc& b) { std::string t; for (auto& l : mode7Text(b)) t += l + "\n"; return t; }

void EnetServer::jobStep() {
    if (!bbc) { job.step = -1; jobMsg = "E-Net stopped while adding the user"; return; }
    if (bbc->typingForTest()) return;
    if (job.wait > 0) { job.wait--; return; }
    auto fail = [&](const std::string& why) {
        bbc->typeForTest("*LOGOFF\r*REPORT\r");
        job.step = -1; jobMsg = why;
    };
    char cmd[64];
    switch (job.step) {
    case 0:                                   // out of *REPORT, then log on as the manager
        bbc->typeForTest("\x1b");
        job.wait = 25; job.step = 1; break;
    case 1:
        bbc->typeForTest("CLS\r*LOGON 00\r");
        job.wait = 50; job.step = 2; break;
    case 2:
        bbc->typeForTest(job.manager + "\r");
        job.wait = 75; job.step = 3; break;
    case 3:
        if (screenText(*bbc).find("Bad") != std::string::npos) { fail("The manager's password isn't right"); return; }
        snprintf(cmd, sizeof cmd, "CLS\r*DEFSUB %s %X 1F\r", job.sub.c_str(), job.sizeK);
        bbc->typeForTest(cmd);
        job.wait = 100; job.step = 4; break;
    case 4: {
        std::string t = screenText(*bbc);
        size_t at = t.find("*DEFSUB");
        std::string after = at == std::string::npos ? "" : t.substr(at);
        size_t nl = after.find('\n');
        after = nl == std::string::npos ? "" : after.substr(nl + 1);
        after.erase(after.find_last_not_of("\n>") + 1);
        if (!after.empty()) { fail("WFS said: " + after.substr(0, after.find('\n'))); return; }
        bbc->typeForTest("*LOGOFF\r*REPORT\r");
        job.wait = 50; job.step = 5; break;
    }
    case 5: {
        Job j = job;
        job.step = -1;
        std::string err;
        bool ok = patchDisc([&](std::vector<uint8_t>& d, std::string& e) {
            const uint8_t* mgr = &d[size_t(USER_TABLE * 256)];
            long root = mgr[5] | mgr[6] << 8;
            if (size_t(root + 1) * 256 > d.size()) { e = "The manager's home isn't on the Winchester"; return false; }
            int cats = d[size_t(root * 256 + 0x18)];
            if (cats < 1) cats = 8;
            std::string want = padded(j.sub, 8);
            long head = -1;
            for (int i = 1; i < cats * 8 && head < 0; i++) {
                size_t o = size_t(root * 256 + i * 32);
                if (o + 32 > d.size()) break;
                if (d[o + 0x1F] == 0xFF && trimmed(&d[o + 8], 8) == j.sub) head = root + (d[o + 0x18] << 8 | d[o + 7]);
            }
            (void)want;
            if (head < 0 || size_t(head + 1) * 256 > d.size()) { e = "WFS didn't make the home subdisc " + j.sub; return false; }
            d[size_t(head * 256 + 4)] = uint8_t(j.number);         // its owner: the new user
            d[size_t(head * 256 + 0x10)] = 0;
            uint8_t* r = &d[size_t(USER_TABLE * 256 + j.number * 32)];
            memcpy(r, mgr, 32);                                     // the rest as the manager's
            memcpy(r, padded(j.password, 4).data(), 4);
            r[4] = uint8_t(j.priority);
            r[5] = uint8_t(head); r[6] = uint8_t(head >> 8);
            r[7] = 0;
            memcpy(r + 8, padded(j.name, 8).data(), 8);
            return true;
        }, err);
        char num[4]; snprintf(num, sizeof num, "%02X", j.number);
        jobMsg = ok ? "Added user " + std::string(num) + " with a " + std::to_string(j.sizeK) + "K home, " + j.sub : err;
        break;
    }
    }
}
