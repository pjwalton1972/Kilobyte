// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// RetroBeeb Server: an Econet server for a Raspberry Pi (with or without a
// Pi Econet Bridge HAT), any Linux machine, a Mac or a Windows PC. It runs Acorn's Level 3 file
// server on an emulated BBC, a built-in file server, and joins them, AUN
// stations and the real Econet into one network; a web page runs it all.
//   retrobeeb-server [--data DIR] [--web PORT] [--bundled DIR] [--console]
// (on a Mac or a PC it's a menu bar / tray app unless --console is given)
#include "hub.h"
#include "http.h"
#include "json.h"
#include "level3.h"
#include "mdfsbox.h"
#include "enet.h"
#include "platform.h"
#include "../../app/src/main/cpp/core/econetfs.h"
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>

#ifndef SERVER_VERSION
#define SERVER_VERSION "0.1"
#endif

extern const char PANEL_HTML[];

static std::string dataDir = plat::defaultDataDir();
// The ROMs and software that come with the server, laid out as in dataDir.
static std::string bundleDir = plat::defaultBundleDir();
static std::atomic<bool> quitting{false};
static std::mutex cfgLock;
static Json cfg;
static std::unique_ptr<Level3> level3;
static std::unique_ptr<NetHub> hub;
static std::unique_ptr<EconetFileServer> fileServer;
static std::unique_ptr<MdfsBox> mdfs;
static std::unique_ptr<EnetServer> enet;
static std::string appliedL3, appliedMdfs, appliedEnet;     // the settings each was started with
static std::string session;                      // the signed-in admin page's cookie
static std::string startedAt;

// ---------------------------------------------------------------- settings

static std::string readText(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static bool writeText(const std::string& p, const std::string& t) {
    std::string tmp = p + ".writing";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(t.data(), 1, t.size(), f) == t.size();
    ok = fclose(f) == 0 && ok;
    return ok && plat::replace(tmp, p);
}

static bool exists(const std::string& p) { return plat::exists(p); }

static Json defaults() {
    Json c = Json::object();
    Json l3 = Json::object();
    l3.set("enabled", true); l3.set("station", 254); l3.set("stations", 20); l3.set("name", "LEVEL3");
    c.set("level3", l3);
    Json fs = Json::object();
    fs.set("enabled", false); fs.set("station", 250); fs.set("folder", dataDir + "/files");
    c.set("fileserver", fs);
    Json md = Json::object();
    md.set("enabled", false); md.set("station", 252);
    c.set("mdfs", md);
    Json en = Json::object();
    en.set("enabled", false); en.set("station", 251);
    c.set("enet", en);
    Json aun = Json::object();
    aun.set("remotes", Json::array());
    aun.set("ports", Json::object());               // station -> UDP port, where not 10000 + station
    aun.set("dynamic", true); aun.set("dynamicFrom", 200); aun.set("dynamicTo", 239);
    c.set("aun", aun);
    Json w = Json::object();
    w.set("enabled", exists("/dev/econet-gpio")); w.set("device", "/dev/econet-gpio");
    w.set("setClock", false); w.set("period", 5.0); w.set("mark", 1.0); w.set("exposeAll", true);
    c.set("wire", w);
    Json web = Json::object();
    web.set("port", 8080); web.set("password", "");
    c.set("web", web);
    return c;
}

// The Pi Econet Bridge's settings, for a first start on a machine that had it:
// its AUN stations, its Econet and clock, its dynamic stations.
static void importBridge(Json& c) {
    std::string t = readText("/etc/econet-gpio/econet-hpbridge.cfg");
    if (t.empty()) return;
    std::istringstream in(t);
    std::string line;
    Json remotes = Json::array();
    while (std::getline(in, line)) {
        std::string u = line;
        for (auto& ch : u) ch = char(toupper(ch));
        size_t h = u.find('#');
        if (h != std::string::npos) u.resize(h);
        int net, stn, port, period, mark;
        char host[256];
        if (sscanf(u.c_str(), " AUN MAP HOST %d.%d ON %255s PORT %d", &net, &stn, host, &port) == 4) {
            // (the host name as written, not upper-cased)
            std::string orig = line.substr(line.find(' ', u.find(" ON ") + 3) + 1);
            orig = orig.substr(0, orig.find(' '));
            Json r = Json::object();
            r.set("station", stn); r.set("host", orig); r.set("port", port); r.set("name", "From the Bridge");
            remotes.push(r);
        } else if (sscanf(u.c_str(), " WIRE NET %d ON DEVICE", &net) == 1) {
            Json w = c["wire"]; w.set("enabled", true); c.set("wire", w);
        } else if (sscanf(u.c_str(), " SET NETWORK CLOCK ON NET %d PERIOD %d MARK %d", &net, &period, &mark) == 3) {
            Json w = c["wire"]; w.set("setClock", true); w.set("period", double(period)); w.set("mark", double(mark)); c.set("wire", w);
        } else if (sscanf(u.c_str(), " DYNAMIC %d", &net) == 1) {
            Json a = c["aun"]; a.set("dynamic", true); c.set("aun", a);
        }
    }
    Json a = c["aun"]; a.set("remotes", remotes); c.set("aun", a);
    fprintf(stderr, "Took %zu AUN stations from the Pi Econet Bridge's settings\n", remotes.size());
}

// Fill in anything missing from saved settings with the defaults.
static Json merged(const Json& saved) {
    Json d = defaults(), out = Json::object();
    for (auto& sec : d.fields()) {
        Json s = sec.second;
        if (saved[sec.first].isObject()) for (auto& kv : saved[sec.first].fields()) s.set(kv.first, kv.second);
        out.set(sec.first, s);
    }
    return out;
}

static void saveConfig() { writeText(dataDir + "/config.json", cfg.dump(true) + "\n"); }

// ---------------------------------------------------------------- applying them

static int clampStation(int s) { return s < 1 ? 1 : s > 254 ? 254 : s; }

static void apply(bool restartLevel3 = false) {
    std::lock_guard<std::mutex> g(cfgLock);
    const Json& l3 = cfg["level3"];
    const Json& fs = cfg["fileserver"];
    const Json& aun = cfg["aun"];
    const Json& w = cfg["wire"];
    std::set<uint8_t> local;
    if (l3["enabled"].boolean()) local.insert(uint8_t(clampStation(l3["station"].integer(254))));
    if (fs["enabled"].boolean()) local.insert(uint8_t(clampStation(fs["station"].integer(250))));
    const Json& md = cfg["mdfs"];
    const Json& en = cfg["enet"];
    if (md["enabled"].boolean()) local.insert(uint8_t(clampStation(md["station"].integer(252))));
    if (en["enabled"].boolean()) local.insert(uint8_t(clampStation(en["station"].integer(251))));
    // The built-in file server
    if (fs["enabled"].boolean()) {
        std::string folder = fs["folder"].str(dataDir + "/files");
        plat::makeDir(folder);
        if (!fileServer) fileServer = std::make_unique<EconetFileServer>();
        fileServer->serve(folder, uint8_t(clampStation(fs["station"].integer(250))));
    } else if (fileServer) fileServer->serve("");
    // AUN: our stations' ports, and the wire's
    std::vector<NetHub::Exposed> exposed;
    auto portFor = [&](int s) {
        const Json& p = aun["ports"][std::to_string(s)];
        return uint16_t(p.isNull() ? 10000 + s : p.integer(10000 + s));
    };
    for (uint8_t s : local) exposed.push_back({s, portFor(s)});
    std::vector<NetHub::Remote> remotes;
    std::set<uint8_t> taken = local;
    for (auto& r : aun["remotes"].items()) {
        int s = r["station"].integer();
        if (s < 1 || s > 254 || taken.count(uint8_t(s))) continue;
        taken.insert(uint8_t(s));
        remotes.push_back({uint8_t(s), r["host"].str(), uint16_t(r["port"].integer(32768)), r["name"].str()});
    }
    int dFrom = aun["dynamic"].boolean() ? aun["dynamicFrom"].integer(200) : 0;
    int dTo = aun["dynamic"].boolean() ? aun["dynamicTo"].integer(239) : 0;
    if (w["enabled"].boolean() && w["exposeAll"].boolean(true))
        for (int s = 1; s <= 254; s++)
            if (!taken.count(uint8_t(s)) && !(dFrom && s >= dFrom && s <= dTo)) exposed.push_back({uint8_t(s), portFor(s)});
    hub->configure(local, exposed, remotes, dFrom, dTo);
    // The HAT
    std::string err;
    if (w["enabled"].boolean()) {
        if (!hub->wireOpen())
            hub->openWire(w["device"].str("/dev/econet-gpio"), w["setClock"].boolean() ? w["period"].number(5) : 0,
                          w["mark"].number(1), err);
    } else hub->closeWire();
    // Level 3, MDFS and E-Net: (re)started when their settings change
    if (restartLevel3 || appliedL3 != l3.dump()) {
        appliedL3 = l3.dump();
        if (l3["enabled"].boolean())
            level3->start(clampStation(l3["station"].integer(254)), l3["stations"].integer(20), l3["name"].str("LEVEL3"));
        else level3->stop();
    }
    if (appliedMdfs != md.dump()) {
        appliedMdfs = md.dump();
        if (md["enabled"].boolean()) mdfs->start(clampStation(md["station"].integer(252)), false);
        else mdfs->stop();
    }
    if (appliedEnet != en.dump()) {
        appliedEnet = en.dump();
        if (en["enabled"].boolean()) enet->start(clampStation(en["station"].integer(251)));
        else enet->stop();
    }
}

// ---------------------------------------------------------------- the admin page's requests

static std::string randomToken() {
    std::random_device rd;
    std::string t;
    for (int i = 0; i < 32; i++) t += "0123456789abcdef"[rd() & 15];
    return t;
}

static Json statusJson() {
    Json s = Json::object();
    s.set("version", SERVER_VERSION);
    s.set("started", startedAt);
    s.set("bundled", exists(bundleDir));
    Json l3 = Json::object();
    l3.set("state", level3->stateText());
    l3.set("message", level3->message());
    l3.set("installed", level3->installed());
    Json miss = Json::array();
    for (auto& m : level3->missing()) miss.push(m);
    l3.set("missing", miss);
    int row = 0;
    Json lines = Json::array();
    for (auto& ln : level3->screen(&row)) lines.push(ln);
    l3.set("screen", lines);
    l3.set("cursorRow", row);
    s.set("level3", l3);
    Json md = Json::object();
    md.set("state", mdfs->stateText());
    md.set("message", mdfs->message());
    md.set("hardDisc", mdfs->hasHardDisc());
    md.set("syst", mdfs->atSyst());
    md.set("keyTurns", mdfs->station() != 0);
    Json mm = Json::array();
    for (auto& x : mdfs->missing()) mm.push(x);
    md.set("missing", mm);
    s.set("mdfs", md);
    Json en = Json::object();
    en.set("state", enet->stateText());
    en.set("message", enet->message());
    en.set("hasDisc", enet->hasDisc());
    en.set("userBusy", enet->busy());
    en.set("userMessage", enet->jobMessage());
    Json em = Json::array();
    for (auto& x : enet->missing()) em.push(x);
    en.set("missing", em);
    int erow = 0;
    Json elines = Json::array();
    for (auto& ln : enet->screen(&erow)) elines.push(ln);
    en.set("screen", elines);
    en.set("cursorRow", erow);
    s.set("enet", en);
    Json st = Json::array();
    long long now = (long long)time(nullptr);
    for (auto& kv : hub->seen()) {
        Json e = Json::object();
        e.set("station", int(kv.first));
        e.set("where", kv.second.where);
        e.set("addr", kv.second.addr);
        e.set("name", kv.second.name);
        e.set("dynamic", kv.second.dynamic);
        e.set("ago", kv.second.lastHeard ? double(now - kv.second.lastHeard) : -1.0);
        e.set("in", int(kv.second.packetsIn));
        e.set("out", int(kv.second.packetsOut));
        st.push(e);
    }
    s.set("stations", st);
    s.set("wire", hub->wireStatus());
    Json lg = Json::array();
    for (auto& e : hub->log()) lg.push(e);
    s.set("log", lg);
    Json pe = Json::array();
    for (auto& e : hub->portErrors()) pe.push(e);
    s.set("portErrors", pe);
    s.set("hasHat", exists("/dev/econet-gpio"));
    return s;
}

// A server that was waiting for files tries again, so its list of what's
// still needed is up to date (and it starts once it has them).
static void retryWaiting() {
    bool l3On, mdOn, enOn; int mdStn, enStn;
    {
        std::lock_guard<std::mutex> g(cfgLock);
        l3On = cfg["level3"]["enabled"].boolean();
        mdOn = cfg["mdfs"]["enabled"].boolean(); mdStn = clampStation(cfg["mdfs"]["station"].integer(252));
        enOn = cfg["enet"]["enabled"].boolean(); enStn = clampStation(cfg["enet"]["station"].integer(251));
    }
    if (l3On && level3->state() == Level3::NeedsFiles) apply(true);
    if (mdOn && mdfs->state() == MdfsBox::NeedsFiles) mdfs->start(mdStn, false);
    if (enOn && enet->state() == EnetServer::NeedsFiles) enet->start(enStn);
}

static bool safeName(const std::string& n) {
    if (n.empty() || n.size() > 64 || n[0] == '.') return false;
    for (char c : n) if (!(isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.' || c == '+')) return false;
    return true;
}

static void handle(const HttpRequest& rq, HttpResponse& rs) {
    auto error = [&](int code, const std::string& msg) { rs.status = code; Json e = Json::object(); e.set("error", msg); rs.body = e.dump(); };
    if (rq.method == "GET" && (rq.path == "/" || rq.path == "/index.html")) {
        rs.type = "text/html; charset=utf-8";
        rs.body = PANEL_HTML;
        return;
    }
    // Signing in: with a password set, everything below needs the cookie.
    std::string password;
    { std::lock_guard<std::mutex> g(cfgLock); password = cfg["web"]["password"].str(); }
    bool signedIn = password.empty() || (!session.empty() && rq.cookie("rbsession") == session);
    if (rq.path == "/api/signin" && rq.method == "POST") {
        Json b = Json::parse(rq.body);
        if (password.empty() || b["password"].str() == password) {
            session = randomToken();
            rs.headers["Set-Cookie"] = "rbsession=" + session + "; Path=/; HttpOnly; SameSite=Strict";
            rs.body = "{\"ok\":true}";
        } else { std::this_thread::sleep_for(std::chrono::seconds(1)); error(401, "That isn't the password"); }
        return;
    }
    if (rq.path == "/api/whoami") {
        Json j = Json::object();
        j.set("signedIn", signedIn); j.set("passwordSet", !password.empty());
        rs.body = j.dump();
        return;
    }
    if (!signedIn) { error(401, "Sign in first"); return; }
    // Changes need the page's own header (so another site can't make them).
    if (rq.method == "POST" && rq.header("x-retrobeeb") != "1") { error(403, "Forbidden"); return; }

    if (rq.path == "/api/status") { rs.body = statusJson().dump(); return; }
    if (rq.path == "/api/config" && rq.method == "GET") {
        std::lock_guard<std::mutex> g(cfgLock);
        Json c = cfg;
        Json web = c["web"]; web.set("password", ""); web.set("passwordSet", !password.empty()); c.set("web", web);
        rs.body = c.dump();
        return;
    }
    if (rq.path == "/api/config" && rq.method == "POST") {
        bool ok;
        Json b = Json::parse(rq.body, &ok);
        if (!ok || !b.isObject()) { error(400, "Bad settings"); return; }
        bool restart;
        {
            std::lock_guard<std::mutex> g(cfgLock);
            Json old = cfg;
            Json next = merged(b);
            // The password: kept unless a new one is given.
            Json web = next["web"];
            std::string np = b["web"]["newPassword"].str();
            web.set("password", np.empty() ? old["web"]["password"].str() : np);
            if (b["web"]["clearPassword"].boolean()) web.set("password", "");
            Json clean = Json::object();
            clean.set("port", web["port"].integer(8080)); clean.set("password", web["password"].str());
            next.set("web", clean);
            restart = false;
            cfg = next;
            saveConfig();
        }
        apply(restart);
        rs.body = "{\"ok\":true}";
        return;
    }
    if (rq.path == "/api/level3/type" && rq.method == "POST") {
        level3->type(Json::parse(rq.body)["text"].str());
        rs.body = "{\"ok\":true}";
        return;
    }
    if (rq.path == "/api/level3/restart" && rq.method == "POST") { apply(true); rs.body = "{\"ok\":true}"; return; }
    if (rq.path == "/api/level3/stop" && rq.method == "POST") { level3->stop(); rs.body = "{\"ok\":true}"; return; }
    if (rq.path == "/api/level3/reinstall" && rq.method == "POST") {
        Json l3;
        { std::lock_guard<std::mutex> g(cfgLock); l3 = cfg["level3"]; }
        level3->reinstall(clampStation(l3["station"].integer(254)), l3["stations"].integer(20), l3["name"].str("LEVEL3"));
        rs.body = "{\"ok\":true}";
        return;
    }
    if (rq.path == "/api/level3/disc" && rq.method == "GET") {
        level3->flush();
        rs.type = "application/octet-stream";
        rs.headers["Content-Disposition"] = "attachment; filename=\"level3.hdf\"";
        rs.body = readText(dataDir + "/level3.hdf");
        return;
    }
    if (rq.path == "/api/mdfs/terminal") {
        size_t next = 0;
        std::string t = mdfs->terminal(size_t(atol(rq.param("from").c_str())), next);
        Json j = Json::object();
        j.set("text", t); j.set("next", double(next));
        rs.body = j.dump();
        return;
    }
    if (rq.path == "/api/mdfs/type" && rq.method == "POST") { mdfs->type(Json::parse(rq.body)["text"].str()); rs.body = "{\"ok\":true}"; return; }
    if ((rq.path == "/api/mdfs/restart" || rq.path == "/api/mdfs/utility") && rq.method == "POST") {
        int stn;
        { std::lock_guard<std::mutex> g(cfgLock); stn = clampStation(cfg["mdfs"]["station"].integer(252)); }
        mdfs->start(stn, rq.path == "/api/mdfs/utility");
        rs.body = "{\"ok\":true}";
        return;
    }
    if (rq.path == "/api/mdfs/key" && rq.method == "POST") {
        if (!mdfs->turnKey(Json::parse(rq.body)["syst"].boolean())) { error(409, "The MDFS isn't running yet"); return; }
        rs.body = "{\"ok\":true}"; return;
    }
    if (rq.path == "/api/mdfs/stop" && rq.method == "POST") { mdfs->stop(); rs.body = "{\"ok\":true}"; return; }
    if (rq.path == "/api/mdfs/harddisc/remove" && rq.method == "POST") {
        std::string err;
        if (!mdfs->removeHardDisc(err)) { error(409, err); return; }
        rs.body = "{\"ok\":true}"; return;
    }
    if (rq.path == "/api/mdfs/harddisc" && rq.method == "POST") {
        int mb = Json::parse(rq.body)["mb"].integer(20);
        if (mb != 20 && mb != 40 && mb != 60) mb = 20;
        std::string err;
        if (!mdfs->makeHardDisc(mb, err)) { error(500, err); return; }
        rs.body = "{\"ok\":true}";
        return;
    }
    if (rq.path == "/api/enet/type" && rq.method == "POST") { enet->type(Json::parse(rq.body)["text"].str()); rs.body = "{\"ok\":true}"; return; }
    if (rq.path == "/api/enet/restart" && rq.method == "POST") {
        int stn;
        { std::lock_guard<std::mutex> g(cfgLock); stn = clampStation(cfg["enet"]["station"].integer(251)); }
        enet->start(stn);
        rs.body = "{\"ok\":true}";
        return;
    }
    if (rq.path == "/api/enet/stop" && rq.method == "POST") { enet->stop(); rs.body = "{\"ok\":true}"; return; }
    // E-Net users. Numbers (user, priority, size in K) are hex, as WFS shows them.
    auto hexNum = [](const Json& v, int dflt) {
        std::string t = v.str();
        if (t.empty()) return dflt;
        char* end = nullptr;
        long n = strtol(t.c_str(), &end, 16);
        return end && *end == 0 ? int(n) : -1;
    };
    if ((rq.path == "/api/enet/printout" || rq.path == "/api/mdfs/printout") && rq.method == "GET") {
        std::string p = rq.path == "/api/enet/printout" ? enet->printoutPath() : dataDir + "/mdfs/printer.txt";
        std::string text;
        FILE* f = fopen(p.c_str(), "rb");
        if (f) { char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) text.append(b, n); fclose(f); }
        rs.type = "text/plain; charset=utf-8";
        rs.headers["Content-Disposition"] = std::string("attachment; filename=\"") + (rq.path == "/api/enet/printout" ? "enet" : "mdfs") + "-printout.txt\"";
        rs.body = text;
        return;
    }
    if (rq.path == "/api/enet/users" && rq.method == "GET") {
        std::vector<EnetServer::User> us;
        std::string err;
        if (!enet->users(us, err)) { error(400, err); return; }
        Json list = Json::array();
        for (auto& u : us) {
            Json o = Json::object();
            o.set("number", u.number); o.set("name", u.name); o.set("priority", u.priority);
            o.set("home", u.homeName); o.set("sizeK", u.sizeK);
            list.push(o);
        }
        Json out = Json::object();
        out.set("users", list);
        rs.body = out.dump();
        return;
    }
    if (rq.path == "/api/enet/adduser" && rq.method == "POST") {
        Json b = Json::parse(rq.body);
        std::string err;
        int num = hexNum(b["number"], -1), pri = hexNum(b["priority"], 0), size = hexNum(b["size"], 0x20);
        if (num < 0 || pri < 0 || pri > 0xFF || size < 0) { error(400, "Numbers are hex: user 01-47, priority 00-FF, size in K"); return; }
        if (!enet->addUser(num, b["name"].str(), b["password"].str(), pri, size, b["manager"].str(), err)) { error(400, err); return; }
        rs.body = "{\"ok\":true}";
        return;
    }
    if (rq.path == "/api/enet/edituser" && rq.method == "POST") {
        Json b = Json::parse(rq.body);
        std::string err;
        int num = hexNum(b["number"], -1), pri = hexNum(b["priority"], -1);
        std::string pw = b["password"].str();
        if (num < 0 || pri > 0xFF || pw.size() > 4) { error(400, "Numbers are hex, and a password is up to 4 characters"); return; }
        if (!enet->editUser(num, pw, pri, err)) { error(400, err); return; }
        rs.body = "{\"ok\":true}";
        return;
    }
    if (rq.path == "/api/enet/removeuser" && rq.method == "POST") {
        Json b = Json::parse(rq.body);
        std::string err;
        int num = hexNum(b["number"], -1);
        if (!enet->removeUser(num, err)) { error(400, err); return; }
        rs.body = "{\"ok\":true}";
        return;
    }
    if (rq.path == "/api/enet/makedisc" && rq.method == "POST") {
        Json b = Json::parse(rq.body);
        int mb = b["mb"].integer(20);
        if (mb != 20 && mb != 40 && mb != 60) mb = 20;
        std::string err;
        if (!enet->makeDisc(mb, b["password"].str(), err)) { error(500, err); return; }
        bool on;
        int stn;
        { std::lock_guard<std::mutex> g(cfgLock); on = cfg["enet"]["enabled"].boolean(); stn = clampStation(cfg["enet"]["station"].integer(251)); }
        if (on) enet->start(stn);
        rs.body = "{\"ok\":true}";
        return;
    }
    if (rq.path == "/api/setup" && rq.method == "POST") {
        // One click: the files that came with the server, for one server
        // ("level3", "mdfs", "enet") or all of them, switched on.
        std::string which = Json::parse(rq.body)["server"].str("all");
        if (!exists(bundleDir)) { error(404, "This server came without its files"); return; }
        int n = 0;
        auto take = [&](const std::string& folder) {
            plat::makeDir(dataDir + "/" + folder);
            for (const std::string& name : plat::list(bundleDir + "/" + folder)) {
                if (!safeName(name) || exists(dataDir + "/" + folder + "/" + name)) continue;   // (the user's own copies stay)
                std::string body = readText(bundleDir + "/" + folder + "/" + name);
                if (!body.empty() && writeText(dataDir + "/" + folder + "/" + name, body)) n++;
            }
        };
        bool all = which == "all";
        if (all || which == "level3" || which == "enet") take("roms");
        if (all || which == "level3") take("level3");
        if (all || which == "mdfs") take("mdfs");
        if (all || which == "enet") take("enet");
        {
            std::lock_guard<std::mutex> g(cfgLock);
            for (const char* k : {"level3", "mdfs", "enet"})
                if (all || which == k) { Json o = cfg[k]; o.set("enabled", true); cfg.set(k, o); }
            saveConfig();
        }
        apply(true);
        retryWaiting();
        Json r = Json::object(); r.set("ok", true); r.set("added", n);
        rs.body = r.dump();
        return;
    }
    if (rq.path == "/api/upload" && rq.method == "POST") {
        // roms/NAME, level3/NAME, or level3.hdf (a disc to use)
        std::string to = rq.param("to");
        std::string folder = to.substr(0, to.find('/'));
        std::string name = to.find('/') == std::string::npos ? "" : to.substr(to.find('/') + 1);
        if (to == "level3.hdf") {
            level3->stop();
            if (exists(dataDir + "/level3.hdf")) plat::replace(dataDir + "/level3.hdf", dataDir + "/level3.hdf.old");
            remove((dataDir + "/level3.hdf.new").c_str());
            if (!writeText(dataDir + "/level3.hdf", rq.body)) { error(500, "Couldn't save it"); return; }
            apply(true);
        } else if ((folder == "roms" || folder == "level3" || folder == "mdfs" || folder == "enet") && safeName(name)) {
            plat::makeDir(dataDir + "/" + folder);
            if (!writeText(dataDir + "/" + folder + "/" + name, rq.body)) { error(500, "Couldn't save it"); return; }
            retryWaiting();
        } else { error(400, "Can't save a file there"); return; }
        rs.body = "{\"ok\":true}";
        return;
    }
    error(404, "No such thing");
}

// ---------------------------------------------------------------- running

static HttpServer web;

// The network runs in real time: 50 frames a second of the Level 3 BBC
// (which keeps the virtual wire's time), or the wire's time alone.
static int runServer() {
    using clock = std::chrono::steady_clock;
    auto next = clock::now();
    while (!quitting) {
        // The emulated BBCs (which keep the virtual wire's time as they run)...
        bool bbcs = false;
        if (level3->state() != Level3::Off && level3->state() != Level3::NeedsFiles && level3->state() != Level3::Failed) {
            level3->frame();
            bbcs = true;
        }
        {
            std::lock_guard<std::mutex> g(cfgLock);
            hub->setRawSource(enet->adlc(), uint8_t(clampStation(cfg["enet"]["station"].integer(251))));
        }
        // (the network's time is kept by one BBC: Level 3's if it's running)
        if (enet->state() == EnetServer::Running) { enet->keepNetTime(!bbcs); enet->frame(); bbcs = true; }
        // ...then the MDFS box, in slices, with the wire's time kept here if no BBC keeps it.
        for (int k = 0; k < 10; k++) {
            if (!bbcs) for (int i = 0; i < 10; i++) Econet::net().tick(400);    // 2 ms
            mdfs->slice(MdfsBox::hz() / 500);
        }
        next += std::chrono::milliseconds(20);
        auto now = clock::now();
        if (next < now - std::chrono::milliseconds(200)) next = now;    // fell behind: don't race to catch up
        std::this_thread::sleep_until(next);
    }
    fprintf(stderr, "Stopping\n");
    web.stop();
    level3->stop();
    mdfs->stop();
    enet->stop();
    hub.reset();
    return 0;
}

static void stopServer() { quitting = true; }

int main(int argc, char** argv) {
    int webPort = 0;
    bool console = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--data" && i + 1 < argc) dataDir = argv[++i];
        else if (a == "--bundled" && i + 1 < argc) bundleDir = argv[++i];
        else if (a == "--web" && i + 1 < argc) webPort = atoi(argv[++i]);
        else if (a == "--console") console = true;
        else if (a.rfind("-psn_", 0) == 0) {}          // (macOS, started from the Finder on old systems)
        else if (a == "--version") { printf("RetroBeeb Server %s\n", SERVER_VERSION); return 0; }
        else { fprintf(stderr, "usage: retrobeeb-server [--data DIR] [--web PORT] [--bundled DIR] [--console]\n"); return 2; }
    }
#ifdef SIGPIPE
    signal(SIGPIPE, SIG_IGN);
#endif
    signal(SIGINT, [](int) { quitting = true; });
    signal(SIGTERM, [](int) { quitting = true; });
    if (!plat::makeDir(dataDir)) { plat::alert("Can't make the server's folder, " + dataDir); return 1; }
    {
        char b[32];
        time_t t = time(nullptr);
        strftime(b, sizeof b, "%Y-%m-%d %H:%M", localtime(&t));
        startedAt = b;
    }
    std::string saved = readText(dataDir + "/config.json");
    bool firstStart = saved.empty();
    if (saved.empty()) {
        cfg = defaults();
        importBridge(cfg);
        saveConfig();
    } else cfg = merged(Json::parse(saved));

    level3 = std::make_unique<Level3>(dataDir);
    mdfs = std::make_unique<MdfsBox>(dataDir + "/mdfs");
    enet = std::make_unique<EnetServer>(dataDir);
    hub = std::make_unique<NetHub>();
    apply(true);

    std::string err;
    int port = webPort ? webPort : cfg["web"]["port"].integer(8080);
    if (!web.start(port, handle, err)) {
        plat::alert("The admin page can't start: " + err + ". Is RetroBeeb Server already running, or another program using that port?");
        return 1;
    }
    fprintf(stderr, "RetroBeeb Server %s: the admin page is on port %d\n", SERVER_VERSION, port);
    std::string url = "http://localhost:" + std::to_string(port) + "/";
#ifdef RB_TRAY_APP
    if (!console) {
        if (firstStart) plat::openUrl(url);
        return plat::trayApp(url, runServer, stopServer);
    }
#else
    (void)console; (void)firstStart;
#endif
    return runServer();
}
