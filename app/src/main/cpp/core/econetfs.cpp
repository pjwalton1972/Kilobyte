// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "econetfs.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#else
#include <sys/statvfs.h>
#endif
#include <unistd.h>

// The few calls that differ on Windows.
static int makeDir(const std::string& p) {
#ifdef _WIN32
    return _mkdir(p.c_str());
#else
    return mkdir(p.c_str(), 0777);
#endif
}
static bool diskSpace(const std::string& root, uint64_t& freeB, uint64_t& total) {
#ifdef _WIN32
    ULARGE_INTEGER avail, tot;
    if (!GetDiskFreeSpaceExA(root.c_str(), &avail, &tot, nullptr)) return false;
    freeB = avail.QuadPart; total = tot.QuadPart;
    return true;
#else
    struct statvfs vs;
    if (statvfs(root.c_str(), &vs) != 0) return false;
    freeB = uint64_t(vs.f_bavail) * vs.f_frsize; total = uint64_t(vs.f_blocks) * vs.f_frsize;
    return true;
#endif
}

// Network timing, in 2 MHz cycles.
static constexpr int ACK_TIMEOUT = 40000;      // 20 ms for the other station to answer
static constexpr int SCOUT_TRIES = 100;        // ...for up to 2 s (it may be busy)
static constexpr int DATA_TRIES = 5;
static constexpr int GAP = 3000;               // between our transmissions
static constexpr int ANSWER = 2000;            // before acknowledging a scout (1 ms)
static constexpr uint8_t PORT_FS = 0x99, BULK_FIRST = 0xA0;
static constexpr uint32_t BLOCK = 1280;        // the largest data packet
static constexpr uint32_t DEF_LOAD = 0xFFFF1900, DEF_EXEC = 0xFFFF8023;

EconetFileServer::EconetFileServer() { Econet::net().attach(this); }

EconetFileServer::~EconetFileServer() {
    Econet::net().detach(this);
    serve("");
}

void EconetFileServer::serve(const std::string& folder, uint8_t station) {
    std::lock_guard<std::recursive_mutex> g(Econet::net().lock());
    for (auto& kv : sessions) for (int i = 1; i <= 8; i++) closeHandle(kv.second, i);
    sessions.clear();
    for (auto& b : bulk) { if (b.f) fclose(b.f); b = Bulk(); }
    outq.clear(); incoming.clear(); txState = TX_IDLE;
    root = folder;
    while (root.size() > 1 && root.back() == '/') root.pop_back();
    id = station;
    if (!root.empty()) makeDir(root);
}

// ---------------------------------------------------------------- link layer

void EconetFileServer::econetReceive(const std::vector<uint8_t>& f) {
    if (root.empty() || f.size() < 4 || f[0] != id) return;
    uint8_t src = f[2];
    if (f.size() == 4) {                                   // an acknowledgement
        if (txState == TX_IDLE || outq.empty() || outq.front().stn != src) return;
        if (txState == TX_SCOUT) {
            std::vector<uint8_t> d = {src, 0, id, 0};
            d.insert(d.end(), outq.front().data.begin(), outq.front().data.end());
            txState = TX_DATA; txTimer = ACK_TIMEOUT + int(d.size()) * 100;   // time to take it in
            send(d);                                       // (state first: the answer can come at once)
        } else {
            outq.pop_front();
            txState = TX_IDLE; txGap = GAP; txTries = 0;
        }
        return;
    }
    Incoming& in = incoming[src];
    if (in.waiting) {                                      // the data frame of a four-way
        in.waiting = false;
        send({src, f[3], id, 0});
        std::vector<uint8_t> d(f.begin() + 4, f.end());
        if (in.port == PORT_FS) command(src, in.ctrl, d);
        else bulkData(src, in.port, in.ctrl, d);
        return;
    }
    if (f.size() >= 6 && (f[4] & 0x80)) {                 // a scout to us
        uint8_t port = f[5];
        if (port == 0) {                                   // immediate operations
            if ((f[4] & 0x7F) == 0x08) send({src, f[3], id, 0, 0xEE, 0xEE, 0x00, 0x01});   // machine type: a file server
            return;
        }
        bool listening = port == PORT_FS;
        if (port >= BULK_FIRST && port < BULK_FIRST + 16) {
            const Bulk& b = bulk[port - BULK_FIRST];
            listening = b.used && b.stn == src;
        }
        if (!listening) return;
        in.waiting = true; in.ctrl = f[4]; in.port = port; in.timer = ACK_TIMEOUT * 5;
        later.push_back({ANSWER, {src, f[3], id, 0}});
    }
}

void EconetFileServer::econetTick(int cycles) {
    if (root.empty()) return;
    for (auto& l : later) l.first -= cycles;
    while (!later.empty() && later.front().first <= 0) { send(later.front().second); later.pop_front(); }
    for (auto& kv : incoming)
        if (kv.second.waiting && (kv.second.timer -= cycles) <= 0) kv.second.waiting = false;
    if (txGap > 0) txGap -= cycles;
    if (txState != TX_IDLE) {
        if ((txTimer -= cycles) > 0) return;
        // No answer: try the scout again (the station may not be listening yet).
        if (++txTries >= (txState == TX_SCOUT ? SCOUT_TRIES : SCOUT_TRIES + DATA_TRIES)) {
            outq.pop_front(); txTries = 0;
        }
        txState = TX_IDLE; txGap = GAP;
        return;
    }
    startTx();
}

void EconetFileServer::startTx() {
    if (outq.empty() || txGap > 0) return;
    const Outgoing& o = outq.front();
    auto it = incoming.find(o.stn);
    if (it != incoming.end() && it->second.waiting) return;      // let its four-way finish first
    txState = TX_SCOUT; txTimer = ACK_TIMEOUT;
    send({o.stn, 0, id, 0, uint8_t(o.ctrl | 0x80), o.port});
}

// ---------------------------------------------------------------- replies

void EconetFileServer::error(uint8_t stn, uint8_t port, uint8_t code, const char* msg, uint8_t ctrl) {
    std::vector<uint8_t> d = {0, code};
    d.insert(d.end(), msg, msg + strlen(msg));
    d.push_back(13);
    reply(stn, port, ctrl, d);
}

void EconetFileServer::ok(uint8_t stn, uint8_t port, std::vector<uint8_t> extra, uint8_t ctrl, uint8_t code) {
    std::vector<uint8_t> d = {code, 0};
    d.insert(d.end(), extra.begin(), extra.end());
    reply(stn, port, ctrl, d);
}

static void put(std::vector<uint8_t>& d, uint32_t v, int n) { for (int i = 0; i < n; i++) d.push_back(uint8_t(v >> (8 * i))); }
static uint32_t get(const std::vector<uint8_t>& d, size_t at, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; i++) if (at + i < d.size()) v |= uint32_t(d[at + i]) << (8 * i);
    return v;
}
static std::string upper(std::string s) { for (auto& c : s) c = char(toupper(uint8_t(c))); return s; }
static std::string pad(const std::string& s, size_t n) { std::string r = s.substr(0, n); r.resize(n, ' '); return r; }

std::string EconetFileServer::text(const std::vector<uint8_t>& d, size_t from) {
    std::string s;
    for (size_t i = from; i < d.size() && d[i] != 13 && d[i] != 0; i++) s += char(d[i]);
    return s;
}

void EconetFileServer::dateBytes(time_t t, uint8_t& day, uint8_t& monthYear) {
    struct tm lt;
    localtime_r(&t, &lt);
    int y = lt.tm_year + 1900 - 1981;
    if (y < 0) y = 0;
    day = uint8_t((lt.tm_mday & 0x1F) | ((y >> 4) & 7) << 5);
    monthYear = uint8_t(((lt.tm_mon + 1) & 0x0F) | (y & 0x0F) << 4);
}

// ---------------------------------------------------------------- names, paths and metadata

std::string EconetFileServer::acornName(const std::string& host) {
    std::string a = host;
    for (auto& c : a) if (c == '.') c = '/'; else if (c == ' ') c = '_';
    return a;
}

std::string EconetFileServer::hostName(const std::string& acorn) {
    std::string h = acorn;
    for (auto& c : h) if (c == '/') c = '.';
    return h;
}

bool EconetFileServer::match(const std::string& p, const std::string& n) {
    size_t i = 0, j = 0, star = std::string::npos, mark = 0;
    while (j < n.size()) {
        if (i < p.size() && (p[i] == '#' || toupper(uint8_t(p[i])) == toupper(uint8_t(n[j])))) { i++; j++; }
        else if (i < p.size() && p[i] == '*') { star = i++; mark = j; }
        else if (star != std::string::npos) { i = star + 1; j = ++mark; }
        else return false;
    }
    while (i < p.size() && p[i] == '*') i++;
    return i == p.size();
}

std::vector<std::string> EconetFileServer::listDir(const std::string& dir) {
    std::vector<std::string> v;
    DIR* d = opendir(dir.c_str());
    if (!d) return v;
    while (auto* e = readdir(d)) {
        std::string n = e->d_name;
        if (n.empty() || n[0] == '.') continue;
        if (n.size() > 4 && upper(n.substr(n.size() - 4)) == ".INF") continue;
        v.push_back(n);
    }
    closedir(d);
    std::sort(v.begin(), v.end(), [](const std::string& a, const std::string& b) { return upper(a) < upper(b); });
    return v;
}

std::string EconetFileServer::findIn(const std::string& dir, const std::string& an, bool wild) {
    for (const auto& n : listDir(dir)) {
        std::string a = acornName(n);
        if (wild ? match(an, a) : upper(a) == upper(an)) return dir + "/" + n;
    }
    return "";
}

std::string EconetFileServer::resolve(Session& s, const std::string& base, std::string name, bool& found, bool& isDir) {
    found = false; isDir = false;
    while (!name.empty() && name[0] == ' ') name.erase(0, 1);
    size_t sp = name.find(' ');
    if (sp != std::string::npos) name.resize(sp);
    if (!name.empty() && name[0] == ':') {                   // a disc name: we have just the one
        size_t dot = name.find('.');
        name = dot == std::string::npos ? "$" : name.substr(dot + 1);
    }
    std::string cur = base;
    if (name.empty()) { found = true; isDir = true; return cur; }
    std::vector<std::string> parts;
    size_t p = 0;
    while (p <= name.size()) {
        size_t q = name.find('.', p);
        if (q == std::string::npos) q = name.size();
        parts.push_back(name.substr(p, q - p));
        p = q + 1;
    }
    for (size_t i = 0; i < parts.size(); i++) {
        const std::string& e = parts[i];
        bool last = i + 1 == parts.size();
        std::string next;
        if (e == "$" || e == "&") next = root;
        else if (e == "@") next = dirOf(s, handleMask(s.csd), 0);
        else if (e == "%") next = dirOf(s, handleMask(s.lib), 0);
        else if (e == "^") { next = cur == root ? root : cur.substr(0, cur.rfind('/')); }
        else if (e.empty()) return "";
        else {
            bool wild = e.find_first_of("*#") != std::string::npos;
            next = findIn(cur, e, wild);
            if (next.empty()) {
                if (!last || wild) return "";
                return cur + "/" + hostName(e);                  // doesn't exist (yet)
            }
        }
        struct stat st;
        bool exists = stat(next.c_str(), &st) == 0;
        if (!last) {
            if (!exists || !S_ISDIR(st.st_mode)) return "";
        } else {
            found = exists; isDir = exists && S_ISDIR(st.st_mode);
        }
        cur = next;
    }
    return cur;
}

std::string EconetFileServer::acornPath(const std::string& host) {
    if (host.size() <= root.size()) return "$";
    std::string rest = host.substr(root.size() + 1), r = "$";
    size_t p = 0;
    while (p <= rest.size()) {
        size_t q = rest.find('/', p);
        if (q == std::string::npos) q = rest.size();
        r += "." + acornName(rest.substr(p, q - p));
        p = q + 1;
    }
    return r;
}

EconetFileServer::Info EconetFileServer::info(const std::string& path) {
    Info i;
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return i;
    i.dir = S_ISDIR(st.st_mode);
    i.length = i.dir ? 0x200 : uint32_t(st.st_size);
    i.access = i.dir ? 0x20 : 0x0D;
    i.load = i.dir ? 0 : DEF_LOAD; i.exec = i.dir ? 0 : DEF_EXEC;
    dateBytes(st.st_mtime, i.day, i.monthYear);
    if (i.dir) return i;
    FILE* f = fopen(infPath(path).c_str(), "r");
    if (!f) return i;
    char line[256] = {0};
    if (fgets(line, sizeof line, f)) {
        char name[128]; unsigned load = 0, exec = 0, len = 0; char acc[32] = {0};
        int n = sscanf(line, "%127s %x %x %x %31s", name, &load, &exec, &len, acc);
        if (n >= 3) { i.load = load; i.exec = exec; }
        if (n >= 5) {
            if (upper(acc) == "L" || upper(acc) == "LOCKED") i.access |= 0x10;
            else if (strncmp(acc, "Access=", 7) == 0 || strncmp(acc, "ACCESS=", 7) == 0) i.access = uint8_t(strtoul(acc + 7, nullptr, 16));
        }
    }
    fclose(f);
    return i;
}

void EconetFileServer::setInfo(const std::string& path, uint32_t load, uint32_t exec, int access) {
    Info old = info(path);
    if (access < 0) access = old.access;
    FILE* f = fopen(infPath(path).c_str(), "w");
    if (!f) return;
    std::string n = acornName(path.substr(path.rfind('/') + 1));
    fprintf(f, "%s %08X %08X %08X", n.c_str(), load, exec, old.length);
    if ((access & 0x3F) != 0x0D) fprintf(f, " Access=%02X", access & 0x3F);
    fprintf(f, "\n");
    fclose(f);
}

int EconetFileServer::handleNo(uint8_t mask) {
    for (int i = 0; i < 8; i++) if (mask == (1 << i)) return i + 1;
    return mask >= 1 && mask <= 8 ? mask : 0;
}

std::string EconetFileServer::dirOf(Session& s, uint8_t handle, int fallback) {
    int n = handleNo(handle);
    if (n && s.h[n - 1].used && s.h[n - 1].dir) return s.h[n - 1].path;
    if (fallback && s.h[fallback - 1].used) return s.h[fallback - 1].path;
    if (s.csd && s.h[s.csd - 1].used) return s.h[s.csd - 1].path;
    return root;
}

int EconetFileServer::newHandle(Session& s, const std::string& path, bool dir, FILE* f, bool write) {
    for (int i = 0; i < 8; i++) {
        if (s.h[i].used) continue;
        s.h[i] = Handle();
        s.h[i].used = true; s.h[i].dir = dir; s.h[i].path = path; s.h[i].f = f; s.h[i].write = write;
        return i + 1;
    }
    return 0;
}

void EconetFileServer::closeHandle(Session& s, int n) {
    if (n < 1 || n > 8 || !s.h[n - 1].used) return;
    Handle& h = s.h[n - 1];
    if (h.f) fclose(h.f);
    h = Handle();
}

// ---------------------------------------------------------------- the file server's commands

void EconetFileServer::command(uint8_t stn, uint8_t ctrl, const std::vector<uint8_t>& d) {
    if (d.size() < 3) return;
    uint8_t port = d[0], fn = d[1];
    Session& s = sessions[stn];
    if (!s.loggedOn && fn != 0 && fn != 25 && fn != 14 && fn != 16) { error(stn, port, 0xBF, "Who are you ?"); return; }
    std::string csd = dirOf(s, d.size() > 3 ? d[3] : 0, 0);
    bool found, isDir;
    switch (fn) {
    case 0: cli(s, stn, port, d); return;

    case 1: case 29: {                                             // SAVE, CREATE
        uint32_t load = get(d, 5, 4), exec = get(d, 9, 4), len = get(d, 13, 3);
        std::string p = resolve(s, csd, text(d, 16), found, isDir);
        if (p.empty()) { error(stn, port, 0xCC, "Bad path"); return; }
        if (isDir) { error(stn, port, 0xFF, "Wrong object type"); return; }
        if (!mayWrite(s, p)) { error(stn, port, 0xBD, "Insufficient access"); return; }
        if (found && (info(p).access & 0x10)) { error(stn, port, 0xC0, "Entry locked"); return; }
        FILE* f = fopen(p.c_str(), "wb");
        if (!f) { error(stn, port, 0xFF, "Can't write"); return; }
        setInfo(p, load, exec);
        uint8_t day, my;
        dateBytes(time(nullptr), day, my);
        if (fn == 29 || len == 0) {
            if (len) { fseek(f, long(len - 1), SEEK_SET); fputc(0, f); }
            fclose(f);
            setInfo(p, load, exec);
            ok(stn, port, {0x0D, day, my}, ctrl);
            return;
        }
        int b = -1;
        for (int i = 0; i < 16; i++) if (!bulk[i].used) { b = i; break; }
        if (b < 0) { fclose(f); error(stn, port, 0xC0, "Too many open files"); return; }
        Bulk& k = bulk[b];
        k = Bulk();
        k.used = true; k.stn = stn; k.ackPort = d[2]; k.replyPort = port; k.ctrl = ctrl; k.path = p;
        k.length = len; k.got = 0; k.f = f; k.handle = 0;
        ok(stn, port, {uint8_t(BULK_FIRST + b), uint8_t(BLOCK & 0xFF), uint8_t(BLOCK >> 8)}, ctrl);
        return;
    }

    case 2: case 5: {                                              // LOAD, LOAD AS COMMAND
        std::string name = text(d, 5);
        if (fn == 5) { size_t sp = name.find(' '); if (sp != std::string::npos) name.resize(sp); }
        std::string p = resolve(s, csd, name, found, isDir);
        if ((!found || isDir) && fn == 5) p = resolve(s, dirOf(s, d.size() > 4 ? d[4] : 0, s.lib), name, found, isDir);
        if (!found || isDir) {
            if (fn == 5) error(stn, port, 0xFE, "Bad command"); else error(stn, port, 0xD6, "Not found");
            return;
        }
        if (!mayRead(s, p)) { error(stn, port, 0xBD, "Insufficient access"); return; }
        FILE* f = fopen(p.c_str(), "rb");
        if (!f) { error(stn, port, 0xD6, "Not found"); return; }
        Info i = info(p);
        std::vector<uint8_t> r;
        put(r, i.load, 4); put(r, i.exec, 4); put(r, i.length, 3);
        r.push_back(i.access); r.push_back(i.day); r.push_back(i.monthYear);
        ok(stn, port, r, ctrl);
        std::vector<uint8_t> buf(BLOCK);
        size_t n;
        while ((n = fread(buf.data(), 1, BLOCK, f)) > 0) reply(stn, d[2], 0x80, std::vector<uint8_t>(buf.begin(), buf.begin() + n));
        fclose(f);
        ok(stn, port, {}, ctrl);
        return;
    }

    case 3: {                                                      // EXAMINE
        uint8_t arg = d.size() > 5 ? d[5] : 0, start = d.size() > 6 ? d[6] : 0, count = d.size() > 7 ? d[7] : 0;
        std::string p = resolve(s, csd, text(d, 8), found, isDir);
        if (!found || !isDir) { error(stn, port, 0xD6, "Not found"); return; }
        auto names = listDir(p);
        std::vector<uint8_t> r = {0, 0, 0, 0};
        int done = 0;
        for (size_t k = start; k < names.size() && done < count && r.size() < 200; k++) {
            std::string full = p + "/" + names[k];
            Info i = info(full);
            std::string an = acornName(names[k]);
            std::string acc = std::string(i.dir ? "D" : "") + ((i.access & 0x10) ? "L" : "") + ((i.access & 0x08) ? "W" : "") + ((i.access & 0x04) ? "R" : "");
            std::string accR = std::string((i.access & 0x02) ? "W" : "") + ((i.access & 0x01) ? "R" : "");
            if (arg == 0) {
                std::string n10 = pad(an, 10);
                r.insert(r.end(), n10.begin(), n10.end());
                put(r, i.load, 4); put(r, i.exec, 4);
                r.push_back(i.access); r.push_back(i.day); r.push_back(i.monthYear);
                put(r, uint32_t(k + 1), 3); put(r, i.length, 3);
            } else if (arg == 1) {
                char line[96];
                snprintf(line, sizeof line, "%-10.10s %08X %08X   %06X   %-7s     %02d/%02d/%02d %06X",
                         an.c_str(), i.load, i.exec, i.length & 0xFFFFFF, (acc + "/" + accR).c_str(),
                         i.day & 0x1F, i.monthYear & 0x0F, (81 + ((i.monthYear >> 4) | ((i.day >> 5) << 4))) % 100, unsigned(k + 1));
                r.insert(r.end(), line, line + strlen(line)); r.push_back(0);
            } else if (arg == 2) {
                std::string n10 = pad(an, 10);
                r.push_back(10); r.insert(r.end(), n10.begin(), n10.end());
            } else {
                char line[48];
                snprintf(line, sizeof line, "%-10.10s %4s/%-2s", an.c_str(), acc.c_str(), accR.c_str());
                r.insert(r.end(), line, line + strlen(line)); r.push_back(0);
            }
            done++;
        }
        r.push_back(0x80);
        r[2] = uint8_t(done); r[3] = uint8_t(start + done);
        reply(stn, port, 0x80, r);
        return;
    }

    case 4: {                                                      // catalogue header
        std::string p = resolve(s, csd, text(d, 5), found, isDir);
        if (!found) { error(stn, port, 0xD6, "Not found"); return; }
        if (!isDir) { error(stn, port, 0xAF, "Types don't match"); return; }
        std::string name = p == root ? "$" : acornName(p.substr(p.rfind('/') + 1));
        std::string t = pad(name, 11) + "O   " + pad("KILOBYTE", 16);
        std::vector<uint8_t> r(t.begin(), t.end());
        r.push_back(13); r.push_back(0x80);
        ok(stn, port, r);
        return;
    }

    case 6: {                                                      // OPEN
        bool mustExist = d.size() > 5 && d[5], readOnly = d.size() > 6 && d[6];
        std::string p = resolve(s, csd, text(d, 7), found, isDir);
        if (p.empty() || (mustExist && !found)) { error(stn, port, 0xD6, "Not found"); return; }
        if (!isDir && (readOnly ? !mayRead(s, p) : !mayWrite(s, p))) { error(stn, port, 0xBD, "Insufficient access"); return; }
        if (!readOnly && found && !isDir && (info(p).access & 0x10)) { error(stn, port, 0xC3, "Entry locked"); return; }
        FILE* f = nullptr;
        if (!isDir) {
            if (readOnly) f = fopen(p.c_str(), "rb");
            else if (found && mustExist) f = fopen(p.c_str(), "r+b");
            else { f = fopen(p.c_str(), "w+b"); if (f && !found) setInfo(p, 0, 0); }
            if (!f) { error(stn, port, 0xD6, "Not found"); return; }
        }
        int h = newHandle(s, p, isDir, f, !readOnly);
        if (!h) { if (f) fclose(f); error(stn, port, 0xC0, "Too many open files"); return; }
        ok(stn, port, {handleMask(h)});
        return;
    }

    case 7: {                                                      // CLOSE
        int n = handleNo(d.size() > 5 ? d[5] : 0);
        if (n) closeHandle(s, n);
        else for (int i = 1; i <= 8; i++) if (s.h[i - 1].used && !s.h[i - 1].dir) closeHandle(s, i);
        ok(stn, port, {}, ctrl);
        return;
    }

    case 8: case 9: {                                              // BGET, BPUT
        int n = handleNo(d[2]);
        if (!n || !s.h[n - 1].used || !s.h[n - 1].f) { error(stn, port, 0xDE, "Channel ?", ctrl); return; }
        Handle& h = s.h[n - 1];
        bool repeat = h.seq != 2 && (ctrl & 1) == h.seq;
        h.seq = ctrl & 1;
        fseek(h.f, 0, SEEK_END);
        uint32_t ext = uint32_t(ftell(h.f));
        if (fn == 9) {
            if (!h.write) { error(stn, port, 0xC1, "Not open for update", ctrl); return; }
            if (!repeat) { fseek(h.f, long(h.ptr), SEEK_SET); fputc(d.size() > 3 ? d[3] : 0, h.f); h.ptr++; }
            ok(stn, port, {}, ctrl);
            return;
        }
        if (repeat && h.ptr) h.ptr--;
        if (h.ptr >= ext) { ok(stn, port, {0xFE, 0xC0}, ctrl); return; }
        fseek(h.f, long(h.ptr), SEEK_SET);
        int c = fgetc(h.f);
        h.ptr++;
        ok(stn, port, {uint8_t(c), uint8_t(h.ptr >= ext ? 0x80 : 0)}, ctrl);
        return;
    }

    case 10: case 11: {                                            // GETBYTES, PUTBYTES
        int n = handleNo(d.size() > 5 ? d[5] : 0);
        if (!n || !s.h[n - 1].used || !s.h[n - 1].f) { error(stn, port, 0xDE, "Channel ?", ctrl); return; }
        Handle& h = s.h[n - 1];
        uint32_t count = get(d, 7, 3), at = (d.size() > 6 && d[6]) ? h.ptr : get(d, 10, 3);
        h.seq = ctrl & 1;
        if (fn == 10) {
            fseek(h.f, 0, SEEK_END);
            uint32_t ext = uint32_t(ftell(h.f));
            ok(stn, port, {}, ctrl);
            uint32_t got = 0, sent = 0;
            fseek(h.f, long(at), SEEK_SET);
            while (sent < count) {
                uint32_t want = std::min(BLOCK, count - sent);
                std::vector<uint8_t> buf(want, 0);
                size_t r = at + sent < ext ? fread(buf.data(), 1, want, h.f) : 0;
                got += uint32_t(r);
                sent += want;
                reply(stn, d[2], 0x80, buf);
            }
            h.ptr = at + got;
            std::vector<uint8_t> r = {uint8_t(h.ptr >= ext ? 0x80 : 0)};
            put(r, got, 3);
            ok(stn, port, r, ctrl);
            return;
        }
        if (!h.write) { error(stn, port, 0xC1, "Not open for update", ctrl); return; }
        int b = -1;
        for (int i = 0; i < 16; i++) if (!bulk[i].used) { b = i; break; }
        if (b < 0) { error(stn, port, 0xC0, "No channels available", ctrl); return; }
        h.ptr = at;
        if (count == 0) { ok(stn, port, {0, 0, 0, 0}, ctrl); return; }
        Bulk& k = bulk[b];
        k = Bulk();
        k.used = true; k.stn = stn; k.ackPort = d[2]; k.replyPort = port; k.ctrl = ctrl;
        k.handle = n; k.length = count; k.got = 0;
        ok(stn, port, {uint8_t(BULK_FIRST + b), uint8_t(BLOCK & 0xFF), uint8_t(BLOCK >> 8)}, ctrl);
        return;
    }

    case 12: case 13: case 17: {                                   // read / set PTR# and EXT#, EOF#
        int n = handleNo(d.size() > 5 ? d[5] : 0);
        if (!n || !s.h[n - 1].used || !s.h[n - 1].f) { error(stn, port, 0xDE, "Channel ?"); return; }
        Handle& h = s.h[n - 1];
        fseek(h.f, 0, SEEK_END);
        uint32_t ext = uint32_t(ftell(h.f));
        if (fn == 17) { ok(stn, port, {uint8_t(h.ptr >= ext ? 0xFF : 0)}); return; }
        uint8_t what = d.size() > 6 ? d[6] : 0;
        if (fn == 12) { std::vector<uint8_t> r; put(r, what == 0 ? h.ptr : ext, 3); ok(stn, port, r); return; }
        uint32_t v = get(d, 7, 3);
        if (what == 0) {
            if (v > ext && h.write) { fseek(h.f, long(v - 1), SEEK_SET); fputc(0, h.f); }
            h.ptr = v;
        } else if (h.write) {
            fflush(h.f);
            if (ftruncate(fileno(h.f), off_t(v)) != 0) {}
            if (h.ptr > v) h.ptr = v;
        }
        ok(stn, port);
        return;
    }

    case 14: {                                                     // disc names
        std::string n = pad("KILOBYTE", 16);
        std::vector<uint8_t> r = {0};
        if (d.size() > 6 && d[5] == 0 && d[6] > 0) { r = {1, 0}; r.insert(r.end(), n.begin(), n.end()); }
        ok(stn, port, r, 0x80, 10);
        return;
    }

    case 15: {                                                     // logged on users
        std::vector<uint8_t> r;
        uint8_t count = 0;
        r.push_back(0);
        for (auto& kv : sessions) {
            if (!kv.second.loggedOn || r.size() > 200) continue;
            r.push_back(kv.first); r.push_back(0);
            r.insert(r.end(), kv.second.user.begin(), kv.second.user.end());
            r.push_back(13); r.push_back(0);
            count++;
        }
        r[0] = count;
        ok(stn, port, r);
        return;
    }

    case 16: {                                                     // date and time
        time_t t = time(nullptr);
        struct tm lt;
        localtime_r(&t, &lt);
        uint8_t day, my;
        dateBytes(t, day, my);
        ok(stn, port, {day, my, uint8_t(lt.tm_hour), uint8_t(lt.tm_min), uint8_t(lt.tm_sec)});
        return;
    }

    case 18: {                                                     // read object info
        uint8_t arg = d.size() > 5 ? d[5] : 0;
        std::string p = resolve(s, csd, text(d, arg == 3 ? 10 : 6), found, isDir);
        if (!found) {
            if (arg == 6) error(stn, port, 0xD6, "Not found"); else ok(stn, port, {0});
            return;
        }
        Info i = info(p);
        std::vector<uint8_t> r = {uint8_t(i.dir ? 2 : 1)};
        if (arg == 2 || arg == 5) { put(r, i.load, 4); put(r, i.exec, 4); }
        if (arg == 3 || arg == 5) put(r, i.length, 3);
        if (arg == 4 || arg == 5) r.push_back(i.access);
        if (arg == 1 || arg == 5) { r.push_back(i.day); r.push_back(i.monthYear); }
        if (arg == 4 || arg == 5) r.push_back(0);                  // we own everything
        if (arg == 6) {
            if (!i.dir) { error(stn, port, 0xAF, "Types don't match"); return; }
            std::string n = pad(p == root ? "$" : acornName(p.substr(p.rfind('/') + 1)), 10);
            r = {2, 0, 10};
            r.insert(r.end(), n.begin(), n.end());
            r.push_back(0);
            r.push_back(uint8_t(std::min<size_t>(listDir(p).size(), 255)));
        }
        ok(stn, port, r);
        return;
    }

    case 19: {                                                     // set object info
        uint8_t arg = d.size() > 5 ? d[5] : 0;
        size_t at = arg == 1 ? 15 : arg == 4 ? 7 : arg == 5 ? 8 : 10;
        std::string p = resolve(s, csd, text(d, at), found, isDir);
        if (!found) { error(stn, port, 0xD6, "Not found"); return; }
        if (!mayWrite(s, p)) { error(stn, port, 0xBD, "Insufficient access"); return; }
        if (isDir) { ok(stn, port); return; }
        Info i = info(p);
        switch (arg) {
        case 1: setInfo(p, get(d, 6, 4), get(d, 10, 4), d.size() > 14 ? d[14] : -1); break;
        case 2: setInfo(p, get(d, 6, 4), i.exec); break;
        case 3: setInfo(p, i.load, get(d, 6, 4)); break;
        case 4: setInfo(p, i.load, i.exec, d.size() > 6 ? d[6] : -1); break;
        default: break;
        }
        ok(stn, port);
        return;
    }

    case 20: {                                                     // delete
        std::string p = resolve(s, csd, text(d, 5), found, isDir);
        if (!found) { error(stn, port, 0xD6, "Not found"); return; }
        if (!mayWrite(s, p)) { error(stn, port, 0xBD, "Insufficient access"); return; }
        if (info(p).access & 0x10) { error(stn, port, 0xC3, "Entry locked"); return; }
        if (isDir ? rmdir(p.c_str()) != 0 : unlink(p.c_str()) != 0) { error(stn, port, 0xB4, isDir ? "Dir. not empty" : "Can't delete"); return; }
        unlink(infPath(p).c_str());
        ok(stn, port);
        return;
    }

    case 21: {                                                     // user environment
        std::string disc = pad("KILOBYTE", 16);
        auto nameOf = [&](int h) {
            std::string p = (h && s.h[h - 1].used) ? s.h[h - 1].path : root;
            return pad(p == root ? "$" : acornName(p.substr(p.rfind('/') + 1)), 10);
        };
        std::string c = nameOf(s.csd), l = nameOf(s.lib);
        std::vector<uint8_t> r = {16};
        r.insert(r.end(), disc.begin(), disc.end());
        r.insert(r.end(), c.begin(), c.end());
        r.insert(r.end(), l.begin(), l.end());
        ok(stn, port, r);
        return;
    }

    case 22: s.boot = d.size() > 5 ? d[5] & 3 : 0; bootOpt[stn] = s.boot; ok(stn, port); return;   // *OPT 4

    case 23:                                                       // BYE
        for (int i = 1; i <= 8; i++) closeHandle(s, i);
        s = Session();
        ok(stn, port);
        return;

    case 25: {                                                     // version
        const char* v = "Kilobyte FS 1.00\r";
        ok(stn, port, std::vector<uint8_t>(v, v + strlen(v)));
        return;
    }

    case 26: {                                                     // free space
        uint64_t freeB = 0, total = 0;
        diskSpace(root, freeB, total);
        uint32_t fs = uint32_t(std::min<uint64_t>(freeB / 256, 0xFFFFFF)), ts = uint32_t(std::min<uint64_t>(total / 256, 0xFFFFFF));
        std::vector<uint8_t> r;
        put(r, fs, 3); put(r, ts, 3);
        ok(stn, port, r);
        return;
    }

    case 27: {                                                     // create a directory
        std::string p = resolve(s, csd, text(d, 6), found, isDir);
        if (p.empty()) { error(stn, port, 0xCC, "Bad path"); return; }
        if (!mayWrite(s, p)) { error(stn, port, 0xBD, "Insufficient access"); return; }
        if (found) { error(stn, port, 0xC4, "Already exists"); return; }
        if (makeDir(p) != 0) { error(stn, port, 0xFF, "Can't create"); return; }
        ok(stn, port);
        return;
    }

    default:
        error(stn, port, 0xFE, "Bad command");
    }
}

// Blocks of a SAVE or PUTBYTES.
void EconetFileServer::bulkData(uint8_t stn, uint8_t port, uint8_t ctrl, const std::vector<uint8_t>& d) {
    Bulk& k = bulk[port - BULK_FIRST];
    if (!k.used || k.stn != stn) return;
    Session& s = sessions[stn];
    uint32_t n = std::min<uint32_t>(uint32_t(d.size()), k.length - k.got);
    if (k.handle) {
        Handle& h = s.h[k.handle - 1];
        if (h.used && h.f) { fseek(h.f, long(h.ptr), SEEK_SET); fwrite(d.data(), 1, n, h.f); h.ptr += n; }
    } else if (k.f) fwrite(d.data(), 1, n, k.f);
    k.got += n;
    if (k.got < k.length) { reply(stn, k.ackPort, ctrl, {0, 0}); return; }
    uint8_t day, my;
    dateBytes(time(nullptr), day, my);
    if (k.handle) {
        std::vector<uint8_t> r = {port};
        put(r, k.got, 3);
        ok(stn, k.replyPort, r, k.ctrl);
    } else {
        fclose(k.f); k.f = nullptr;
        Info i = info(k.path);
        setInfo(k.path, i.load, i.exec);                // records the length
        std::string n12 = pad(acornName(k.path.substr(k.path.rfind('/') + 1)), 12);
        std::vector<uint8_t> r = {0x0D, day, my};
        r.insert(r.end(), n12.begin(), n12.end());
        r.push_back(0x80);
        ok(stn, k.replyPort, r, k.ctrl, 3);
    }
    k = Bulk();
}

// ---------------------------------------------------------------- SJ MDFS users

bool EconetFileServer::mdfsUsers(std::vector<MdfsUser>& users, std::vector<uint8_t>* raw) {
    users.clear();
    std::string path = findIn(root, "%PASSWORDS", false);
    if (path.empty()) return false;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    std::vector<uint8_t> d;
    uint8_t buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) d.insert(d.end(), buf, buf + n);
    fclose(f);
    if (d.size() < 128) return false;
    auto str = [&](size_t at, size_t max) {
        std::string r;
        for (size_t i = 0; i < max && at + i < d.size(); i++) { uint8_t c = d[at + i] & 0x7F; if (c == 13 || c == 0) break; r += char(c); }
        return r;
    };
    auto ptr = [&](size_t at) { return size_t(d[at]) | size_t(d[at + 1]) << 8 | size_t(d[at + 2]) << 16; };
    for (size_t r = 64, i = 1; r + 64 <= d.size() && d[r] != 0xFF; r += 64, i++) {
        MdfsUser u;
        u.index = int(i);
        u.name = upper(str(r, 10));
        u.pass = str(r + 10, 10);
        u.boot = d[r + 0x14] & 3;
        u.flags = d[r + 0x15];
        size_t up = ptr(r + 0x16), lp = ptr(r + 0x19);
        if (up && up < d.size()) u.urd = str(up, 80);
        if (lp && lp < d.size()) u.lib = str(lp, 80);
        users.push_back(u);
    }
    if (raw) *raw = std::move(d);
    return true;
}

std::string EconetFileServer::mdfsPath(const std::string& a) {
    std::string p = a;
    if (!p.empty() && p[0] == ':') { size_t dot = p.find('.'); p = dot == std::string::npos ? "$" : p.substr(dot + 1); }
    Session none;
    bool found, isDir;
    std::string h = resolve(none, root, p, found, isDir);
    return found && isDir ? h : "";
}

static bool under(const std::string& path, const std::string& dir) {
    return !dir.empty() && (path == dir || path.rfind(dir + "/", 0) == 0);
}

bool EconetFileServer::mayWrite(Session& s, const std::string& path) {
    if (s.system) return true;
    if (upper(path.substr(path.rfind('/') + 1)) == "%PASSWORDS") return false;
    return under(path, s.home);
}

bool EconetFileServer::mayRead(Session& s, const std::string& path) {
    return s.system || upper(path.substr(path.rfind('/') + 1)) != "%PASSWORDS";
}

// Passwords live in a hidden file in the served folder: "USER PASSWORD" lines.
std::map<std::string, std::string> EconetFileServer::passwords() {
    std::map<std::string, std::string> m;
    FILE* f = fopen((root + "/.passwords").c_str(), "r");
    if (!f) return m;
    char u[64], p[64];
    while (fscanf(f, "%63s %63s", u, p) == 2) m[upper(u)] = p;
    fclose(f);
    return m;
}

std::string EconetFileServer::password(const std::string& user) {
    auto m = passwords();
    auto it = m.find(upper(user));
    return it == m.end() ? "" : it->second;
}

void EconetFileServer::setPassword(const std::string& user, const std::string& pass) {
    auto m = passwords();
    if (pass.empty()) m.erase(upper(user)); else m[upper(user)] = pass;
    FILE* f = fopen((root + "/.passwords").c_str(), "w");
    if (!f) return;
    for (auto& kv : m) fprintf(f, "%s %s\n", kv.first.c_str(), kv.second.c_str());
    fclose(f);
}

// *commands the file server handles itself.
void EconetFileServer::cli(Session& s, uint8_t stn, uint8_t port, const std::vector<uint8_t>& d) {
    std::string line = text(d, 5);
    size_t p = 0;
    while (p < line.size() && (line[p] == ' ' || line[p] == '*')) p++;
    line = line.substr(p);
    std::string u = upper(line);
    // The command word, with its abbreviation ("DEL." etc.).
    auto word = [&](const char* full, size_t minLen, std::string& rest) {
        size_t n = 0;
        while (n < u.size() && isalpha(uint8_t(u[n]))) n++;
        std::string w = u.substr(0, n);
        bool abbrev = n < u.size() && u[n] == '.';
        if (n == 0) return false;
        if (abbrev ? (n < minLen || strncmp(full, w.c_str(), n) != 0) : w != full) return false;
        rest = line.substr(n + (abbrev ? 1 : 0));
        while (!rest.empty() && rest[0] == ' ') rest.erase(0, 1);
        return true;
    };
    std::string rest;
    bool found, isDir;
    std::string csd = dirOf(s, d[3], 0);

    // I AM name [password]   (also "I." and "IAM")
    if (u.rfind("I AM", 0) == 0 || u.rfind("I.", 0) == 0 || u.rfind("IAM", 0) == 0) {
        rest = line.substr(u.rfind("I AM", 0) == 0 ? 4 : u.rfind("I.", 0) == 0 ? 2 : 3);
        while (!rest.empty() && rest[0] == ' ') rest.erase(0, 1);
        if (!rest.empty() && isdigit(uint8_t(rest[0]))) {             // a station number first
            size_t sp = rest.find(' ');
            rest = sp == std::string::npos ? "" : rest.substr(sp + 1);
        }
        size_t sp = rest.find(' ');
        std::string user = upper(rest.substr(0, sp));
        std::string given = sp == std::string::npos ? "" : rest.substr(sp + 1);
        while (!given.empty() && given[0] == ' ') given.erase(0, 1);
        if (given.size() >= 2 && given[0] == '"' && given.back() == '"') given = given.substr(1, given.size() - 2);
        if (user.empty()) { error(stn, port, 0xBC, "User not known"); return; }
        std::vector<MdfsUser> users;
        const MdfsUser* mu = nullptr;
        if (mdfsUsers(users)) {
            // An SJ user file: only its users, with their passwords, directories and rights.
            for (auto& x : users) if (x.name == user) mu = &x;
            if (!mu) { error(stn, port, 0xBC, "User not known"); return; }
            if (upper(given) != upper(mu->pass)) { error(stn, port, 0xBB, "Wrong password"); return; }
        } else {
            // Anyone may log on, but a user who has set a password needs it.
            std::string want = password(user);
            if (!want.empty() && upper(given) != upper(want)) { error(stn, port, 0xBB, "Wrong password"); return; }
        }
        for (int i = 1; i <= 8; i++) closeHandle(s, i);
        s = Session();
        s.loggedOn = true; s.user = user;
        struct stat st;
        std::string home = root, libDir;
        if (mu) {
            s.system = mu->flags & 2;
            std::string h = mu->urd.empty() ? findIn(root, user, false) : mdfsPath(mu->urd);
            if (!h.empty() && stat(h.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) home = h;
            s.home = home;
            if (!mu->lib.empty()) libDir = mdfsPath(mu->lib);
            s.boot = mu->boot;
        } else {
            auto it = bootOpt.find(stn);
            s.boot = it == bootOpt.end() ? 0 : it->second;
        }
        if (libDir.empty()) libDir = findIn(root, "Library", false);
        if (libDir.empty() || stat(libDir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) libDir = root;
        s.urd = newHandle(s, home, true, nullptr, false);
        s.csd = newHandle(s, home, true, nullptr, false);
        s.lib = newHandle(s, libDir, true, nullptr, false);
        ok(stn, port, {handleMask(s.urd), handleMask(s.csd), handleMask(s.lib), s.boot}, 0x80, 5);
        return;
    }
    if (!s.loggedOn) { error(stn, port, 0xBF, "Who are you ?"); return; }

    if (word("DIR", 3, rest) || word("LIB", 3, rest)) {
        bool isLib = u[0] == 'L';
        std::string p = rest.empty() ? root : resolve(s, csd, rest, found, isDir);
        if (rest.empty()) { found = isDir = true; }
        if (!found) { error(stn, port, 0xD6, "Not found"); return; }
        if (!isDir) { error(stn, port, 0xAF, "Types don't match"); return; }
        int& slot = isLib ? s.lib : s.csd;
        int old = slot;
        int h = newHandle(s, p, true, nullptr, false);
        if (!h) { error(stn, port, 0xC0, "Too many open directories"); return; }
        slot = h;
        if (old && old != s.urd && old != s.csd && old != s.lib) closeHandle(s, old);
        ok(stn, port, {handleMask(h)}, 0x80, isLib ? 9 : 7);
        return;
    }
    if (word("CDIR", 2, rest)) {
        std::string p = resolve(s, csd, rest, found, isDir);
        if (p.empty() || rest.empty()) { error(stn, port, 0xCC, "Bad path"); return; }
        if (!mayWrite(s, p)) { error(stn, port, 0xBD, "Insufficient access"); return; }
        if (found) { error(stn, port, 0xC4, "Already exists"); return; }
        if (makeDir(p) != 0) { error(stn, port, 0xFF, "Can't create"); return; }
        ok(stn, port);
        return;
    }
    if (word("DELETE", 3, rest)) {
        std::string p = resolve(s, csd, rest, found, isDir);
        if (!found) { error(stn, port, 0xD6, "Not found"); return; }
        if (!mayWrite(s, p)) { error(stn, port, 0xBD, "Insufficient access"); return; }
        if (info(p).access & 0x10) { error(stn, port, 0xC3, "Entry locked"); return; }
        if (isDir ? rmdir(p.c_str()) != 0 : unlink(p.c_str()) != 0) { error(stn, port, 0xB4, isDir ? "Dir. not empty" : "Can't delete"); return; }
        unlink(infPath(p).c_str());
        ok(stn, port);
        return;
    }
    if (word("RENAME", 3, rest)) {
        size_t sp = rest.find(' ');
        if (sp == std::string::npos) { error(stn, port, 0xFE, "Syntax: RENAME <old> <new>"); return; }
        std::string from = rest.substr(0, sp), to = rest.substr(sp + 1);
        while (!to.empty() && to[0] == ' ') to.erase(0, 1);
        std::string a = resolve(s, csd, from, found, isDir);
        if (!found) { error(stn, port, 0xD6, "Not found"); return; }
        bool f2, d2;
        std::string b = resolve(s, csd, to, f2, d2);
        if (b.empty()) { error(stn, port, 0xCC, "Bad path"); return; }
        if (!mayWrite(s, a) || !mayWrite(s, b)) { error(stn, port, 0xBD, "Insufficient access"); return; }
        if (f2) { error(stn, port, 0xC4, "Already exists"); return; }
        if (rename(a.c_str(), b.c_str()) != 0) { error(stn, port, 0xFF, "Can't rename"); return; }
        if (!isDir) {
            rename(infPath(a).c_str(), infPath(b).c_str());
            Info j = info(b);
            setInfo(b, j.load, j.exec);
        }
        ok(stn, port);
        return;
    }
    if (word("ACCESS", 2, rest)) {
        size_t sp = rest.find(' ');
        std::string name = rest.substr(0, sp), attrs = sp == std::string::npos ? "" : upper(rest.substr(sp + 1));
        std::string p = resolve(s, csd, name, found, isDir);
        if (!found) { error(stn, port, 0xD6, "Not found"); return; }
        if (!mayWrite(s, p)) { error(stn, port, 0xBD, "Insufficient access"); return; }
        if (!isDir) {
            int a = 0;
            bool others = false;
            for (char c : attrs) {
                if (c == '/') others = true;
                else if (c == 'L') a |= 0x10;
                else if (c == 'W') a |= others ? 0x02 : 0x08;
                else if (c == 'R') a |= others ? 0x01 : 0x04;
            }
            Info i = info(p);
            setInfo(p, i.load, i.exec, a);
        }
        ok(stn, port);
        return;
    }
    if (word("INFO", 1, rest)) {
        std::string p = resolve(s, csd, rest, found, isDir);
        if (!found) { error(stn, port, 0xD6, "Not found"); return; }
        Info i = info(p);
        std::string acc = std::string(i.dir ? "D" : "") + ((i.access & 0x10) ? "L" : "") + ((i.access & 0x08) ? "W" : "") + ((i.access & 0x04) ? "R" : "")
            + "/" + ((i.access & 0x02) ? "W" : "") + ((i.access & 0x01) ? "R" : "");
        char t[96];
        snprintf(t, sizeof t, "%-10.10s %08X %08X   %06X    %-7s   %02d/%02d/%02d %06X",
                 acornName(p.substr(p.rfind('/') + 1)).c_str(), i.load, i.exec, i.length & 0xFFFFFF, acc.c_str(),
                 i.day & 0x1F, i.monthYear & 0x0F, (81 + ((i.monthYear >> 4) | ((i.day >> 5) << 4))) % 100, 0);
        std::vector<uint8_t> r(t, t + strlen(t));
        r.push_back(13); r.push_back(0x80);
        ok(stn, port, r, 0x80, 4);
        return;
    }
    if (word("BYE", 3, rest)) {
        for (int i = 1; i <= 8; i++) closeHandle(s, i);
        s = Session();
        ok(stn, port);
        return;
    }
    if (word("PASS", 2, rest)) {                     // *PASS <old> <new> ("" for none)
        std::vector<std::string> w;
        size_t q = 0;
        while (q < rest.size()) {
            while (q < rest.size() && rest[q] == ' ') q++;
            if (q >= rest.size()) break;
            size_t e = rest.find(' ', q);
            if (e == std::string::npos) e = rest.size();
            std::string t = rest.substr(q, e - q);
            if (t == "\"\"") t.clear();
            w.push_back(t);
            q = e;
        }
        if (w.size() == 1) w.insert(w.begin(), "");     // no old password
        if (w.size() != 2) { error(stn, port, 0xFE, "Syntax: PASS <old> <new>"); return; }
        std::vector<MdfsUser> users;
        std::vector<uint8_t> raw;
        if (mdfsUsers(users, &raw)) {
            for (auto& x : users) {
                if (x.name != s.user) continue;
                if (upper(w[0]) != upper(x.pass)) { error(stn, port, 0xB9, "Bad password"); return; }
                if (!(x.flags & 1)) { error(stn, port, 0xBD, "Password locked"); return; }
                if (w[1].size() > 9) { error(stn, port, 0xB9, "Bad new password"); return; }
                size_t at = size_t(x.index) * 64 + 10;
                for (size_t i = 0; i < 10; i++) {
                    uint8_t c = i < w[1].size() ? uint8_t(toupper(uint8_t(w[1][i]))) : (i == w[1].size() ? 13 : 0);
                    raw[at + i] = uint8_t((raw[at + i] & 0x80) | c);
                }
                FILE* f = fopen(findIn(root, "%PASSWORDS", false).c_str(), "wb");
                if (f) { fwrite(raw.data(), 1, raw.size(), f); fclose(f); }
                ok(stn, port);
                return;
            }
            error(stn, port, 0xBC, "User not known");
            return;
        }
        if (upper(w[0]) != upper(password(s.user))) { error(stn, port, 0xB9, "Bad password"); return; }
        if (w[1].size() > 6 || w[1].find_first_of(":.*#") != std::string::npos) { error(stn, port, 0xB9, "Bad new password"); return; }
        setPassword(s.user, w[1]);
        ok(stn, port);
        return;
    }
    if (word("SDISC", 2, rest)) {
        // Selecting the (one) disc goes back to its defaults: the directory to
        // the user's home, the library to $.Library, as a real server does.
        std::string home = s.home.empty() ? root : s.home;
        std::string libDir = findIn(root, "Library", false);
        struct stat lst;
        if (libDir.empty() || stat(libDir.c_str(), &lst) != 0 || !S_ISDIR(lst.st_mode)) libDir = root;
        for (int* slot : {&s.csd, &s.lib}) {
            int old = *slot;
            int h = newHandle(s, slot == &s.csd ? home : libDir, true, nullptr, false);
            if (!h) break;
            *slot = h;
            if (old && old != s.urd && old != s.csd && old != s.lib) closeHandle(s, old);
        }
        ok(stn, port, {handleMask(s.urd), handleMask(s.csd), handleMask(s.lib)}, 0x80, 6);
        return;
    }
    // Anything else: the client tries it as a program (in the library).
    std::vector<uint8_t> r(line.begin(), line.end());
    r.push_back(13);
    ok(stn, port, r, 0x80, 8);
}
