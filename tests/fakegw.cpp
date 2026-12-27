// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A pretend Greaseweazle on a pseudo-terminal, for testing: serves a disc
// image (.ssd/.dsd FM, .adf/.adl MFM) as flux, and writes what it's sent back
// into the image file. fakegw IMAGE [40] [wp] prints the port's name.
// An .adf of 901120 bytes is an Amiga's; without the file, there's no disc in.
#include "../app/src/main/cpp/core/amigamfm.h"
#include "../app/src/main/cpp/core/fluxcodec.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <termios.h>
#include <unistd.h>
#include <sys/stat.h>
#include <climits>
#include <ctime>
#include <vector>

static int fd;
static std::vector<uint8_t> img;
static std::string path;
static bool mfm, two, forty, wp;
static int spt, tracks;
static time_t seen = 0;
static int fmt[200];          // per track: 0 as the image says, 1 formatted FM, 2 formatted MFM, -1 blank
static std::vector<uint8_t> trkData[200];
static bool blankDisc = false, noWrite = false, slowRead = false;
static const uint32_t FREQ = 72000000;
static bool amigaDrive = false, reversed = false;
static amigamfm::Cells acells[168];
static const double CELLT = FREQ * 2e-6;

static amigamfm::Cells& amigaTrack(int k) {
    auto& c = acells[k];
    if (c.empty()) {
        amigamfm::Track t;
        if (k < 160 && img.size() == 901120) {
            for (int s = 0; s < 11; s++) { t.found[s] = t.ok[s] = true; memcpy(t.data[s], img.data() + (k * 11 + s) * 512, 512); }
            c = amigamfm::encode(t, k, 100000);
        } else { c.assign(100000, 0); for (size_t i = 0; i < c.size(); i += 2 + size_t(rand() % 5)) c[i] = 1; }   // noise
    }
    return c;
}

static uint8_t rd() {
    uint8_t b;
    for (;;) {
        ssize_t n = read(fd, &b, 1);
        if (n == 1) return b;
        if (n < 0) usleep(1000);
        else usleep(1000);
    }
}
static void wr(const std::vector<uint8_t>& v) { size_t o = 0; while (o < v.size()) { ssize_t n = write(fd, v.data() + o, v.size() - o); if (n > 0) o += n; else usleep(1000); } }

static int logical(int cyl) { if (forty) return cyl & 1 ? -1 : cyl / 2; return cyl; }
static int off(int t, int h, int s) { return ((t * (two ? 2 : 1) + h) * spt + s) * 256; }

static bool trackMfm(int cyl, int head) { int k = cyl * 2 + head; return fmt[k] == 2 || (fmt[k] == 0 && mfm); }
static std::vector<flux::Sector> track(int cyl, int head) {
    std::vector<flux::Sector> v;
    int k = cyl * 2 + head;
    if (fmt[k] == -1) return v;                        // blank
    if (fmt[k] > 0) {                                  // as last written: kept as its sectors
        size_t p = 0;
        while (p + 5 <= trkData[k].size()) {
            flux::Sector x; x.c = trkData[k][p]; x.h = trkData[k][p + 1]; x.r = trkData[k][p + 2]; x.n = trkData[k][p + 3];
            size_t n = size_t(128) << (x.n & 3); p += 4;
            x.data.assign(trkData[k].begin() + p, trkData[k].begin() + p + n); p += n;
            v.push_back(x);
        }
        return v;
    }
    int t = logical(cyl);
    if (t < 0 || t >= tracks || (head && !two)) return v;
    for (int s = 0; s < spt; s++) {
        flux::Sector x;
        x.c = uint8_t(t); x.h = uint8_t(mfm ? head : 0); x.r = uint8_t(s); x.n = 1;
        int o = off(t, head, s);
        x.data.assign(256, 0xE5);
        for (int i = 0; i < 256 && o + i < (int)img.size(); i++) x.data[i] = img[o + i];
        v.push_back(x);
    }
    return v;
}

int main(int argc, char** argv) {
    path = argv[1];
    for (int i = 2; i < argc; i++) { if (!strcmp(argv[i], "40")) forty = true; if (!strcmp(argv[i], "wp")) wp = true; if (!strcmp(argv[i], "nowrite")) noWrite = true; if (!strcmp(argv[i], "slow")) slowRead = true; if (!strcmp(argv[i], "amiga")) amigaDrive = true; if (!strcmp(argv[i], "reversed")) reversed = true; }
    std::string ext = path.substr(path.rfind('.') + 1);
    FILE* f = fopen(path.c_str(), "rb");
    if (f) { int c; while ((c = fgetc(f)) != EOF) img.push_back(uint8_t(c)); fclose(f); }
    mfm = ext == "adf" || ext == "adl";
    two = ext == "dsd" || ext == "adl";
    if (ext == "adf" && img.size() == 901120) amigaDrive = true;
    spt = mfm ? 16 : 10;
    tracks = forty ? 40 : 80;
    if (img.empty()) { blankDisc = true; for (auto& f : fmt) f = -1; }
    fd = posix_openpt(O_RDWR | O_NOCTTY);
    grantpt(fd); unlockpt(fd);
    termios t{};
    tcgetattr(fd, &t); cfmakeraw(&t); tcsetattr(fd, TCSANOW, &t);
    printf("%s\n", ptsname(fd));
    fflush(stdout);
    int cyl = 0, head = 0;
    bool dead = false;                                         // dead: once the motor's been off, never again
    for (int i = 2; i < argc; i++) if (!strcmp(argv[i], "dead")) dead = true;
    bool sulk = false, sulking = false, sulkAlways = false;                        // sulk: no index once the motor's been off, till the port is opened again
    for (int i = 2; i < argc; i++) if (!strcmp(argv[i], "sulk")) sulk = true;
    bool noIndex = false, out = false, rdy = false;            // rdy: pin 34 says ready, as an Amiga's or a Shugart drive
    for (int i = 2; i < argc; i++) if (!strcmp(argv[i], "rdy")) rdy = true;
    for (;;) {
        uint8_t c = rd(), len = rd();
        // the real one's watchdog: left alone 3 seconds, it lets go of the drive
        static long long lastCmd = 0; static bool selected = false;
        { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); long long now = ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
          if (lastCmd && now - lastCmd > 3000) selected = false; lastCmd = now; }
        if (c == 12) selected = true;
        if (c == 13 || c == 16) selected = false;
        if ((c == 2 || c == 3 || c == 6 || c == 7 || c == 8) && !selected) {
            std::vector<uint8_t> p0; for (int i = 2; i < len; i++) p0.push_back(rd());
            wr({c, 7}); fprintf(stderr, "fakegw: no drive selected\n"); continue;
        }
        std::vector<uint8_t> p;
        for (int i = 2; i < len; i++) p.push_back(rd());
        switch (c) {
            case 0: {
                sulking = sulkAlways;
                std::vector<uint8_t> r = {0, 0, 1, 5, 1, 22};
                for (int i = 0; i < 4; i++) r.push_back(uint8_t(FREQ >> (8 * i)));
                r.push_back(4); r.push_back(1);
                while (r.size() < 34) r.push_back(0);
                wr(r);
                break;
            }
            case 2: if (slowRead) usleep(30000 * (abs(int8_t(p[0]) - cyl) + 1)); if (cyl != int8_t(p[0]) && access(path.c_str(), F_OK) == 0) out = false; cyl = int8_t(p[0]); wr({2, 0}); break;
            case 3: head = p[0]; wr({3, 0}); break;
            case 20: if (p[0] == 34 && amigaDrive) {              // disc change: low once it's been out, till the head moves
                    struct stat st{};
                    if (stat(path.c_str(), &st) != 0) out = true;
                    wr({20, 0, uint8_t(rdy ? 0 : !out)});
                    break;
                }
                wr({20, 0, uint8_t(reversed ? 0 : p[0] == 26 ? cyl != 0 : wp ? 0 : 1)}); break;
            case 5: { std::vector<uint8_t> r = {5, 0}; for (int k = 0; k < p[1]; k++) r.push_back(0); wr(r); break; }
            case 7: {
                if (sulking || reversed || (amigaDrive && access(path.c_str(), F_OK) != 0)) {      // nothing going round
                    noIndex = true; usleep(slowRead ? 1000000 : 100000); wr({7, 0, 0});
                    break;
                }
                int revs = p[4] - 1;
                if (slowRead) usleep(200000 * (revs + 1));         // as long as a real drive takes
                {   // another disc put in (the file changed)?
                    struct stat st{};
                    static std::string lastReal;
                    char rp[4096]; std::string real = realpath(path.c_str(), rp) ? rp : path;
                    if (stat(path.c_str(), &st) == 0 && (st.st_mtime != seen || real != lastReal)) {
                        if (seen) {
                            img.clear(); FILE* g = fopen(path.c_str(), "rb"); int ch; while ((ch = fgetc(g)) != EOF) img.push_back(uint8_t(ch)); fclose(g);
                            std::string e = real.substr(real.rfind('.') + 1);
                            mfm = e == "adf" || e == "adl"; two = e == "dsd" || e == "adl"; spt = mfm ? 16 : 10;
                            for (auto& f : fmt) f = img.empty() ? -1 : 0;
                            for (auto& a : acells) a.clear();
                            fprintf(stderr, "fakegw: disc changed to %s\n", real.c_str());
                        }
                        seen = st.st_mtime; lastReal = real;
                    }
                }
                auto fl = amigaDrive ? flux::fromCells(amigaTrack(cyl * 2 + head), CELLT, 0) : flux::encode(track(cyl, head), FREQ, trackMfm(cyl, head));
                // one revolution exactly: 200ms
                std::vector<uint32_t> rev;
                uint64_t tot = 0;
                for (uint32_t v : fl) { if (tot + v > FREQ / 5) break; rev.push_back(v); tot += v; }
                std::vector<uint8_t> s = {7, 0};
                auto w28 = [&](uint32_t x) { s.push_back(uint8_t(1 | ((x << 1) & 255))); s.push_back(uint8_t(1 | ((x >> 6) & 255))); s.push_back(uint8_t(1 | ((x >> 13) & 255))); s.push_back(uint8_t(1 | ((x >> 20) & 255))); };
                auto put = [&](uint32_t v) {
                    if (v < 250) s.push_back(uint8_t(v));
                    else { uint32_t hi = (v - 250) / 255; if (hi < 5) { s.push_back(uint8_t(250 + hi)); s.push_back(uint8_t(1 + (v - 250) % 255)); } else { s.push_back(255); s.push_back(2); w28(v - 249); s.push_back(249); } }
                };
                if (rev.empty()) rev.assign(4000, 3600);       // unformatted: nothing but long gaps
                for (int r = 0; r <= revs; r++) {
                    s.push_back(255); s.push_back(1); w28(0);
                    for (uint32_t v : rev) put(v);
                }
                s.push_back(0);
                wr(s);
                break;
            }
            case 8: {
                wr({8, uint8_t(wp ? 6 : 0)});
                if (wp) break;
                noIndex = sulking;
                std::vector<uint32_t> fl;
                uint32_t acc = 0;
                for (;;) {
                    uint8_t b = rd();
                    if (b == 0) break;
                    if (b == 255) {
                        uint8_t op = rd(); uint32_t x = 0;
                        uint8_t q[4]; for (auto& y : q) y = rd();
                        x = (q[0] & 254) >> 1 | uint32_t(q[1] & 254) << 6 | uint32_t(q[2] & 254) << 13 | uint32_t(q[3] & 254) << 20;
                        if (op == 2) acc += x;
                    } else if (b < 250) { fl.push_back(acc + b); acc = 0; }
                    else { uint8_t n = rd(); fl.push_back(acc + 250 + (b - 250) * 255 + n - 1); acc = 0; }
                }
                wr({0});
                if (sulking) { usleep(500000); break; }
                if (noWrite) { fprintf(stderr, "fakegw: write to cyl %d ignored\n", cyl); break; }   // a drive whose writes don't take
                if (amigaDrive) {
                    int k = cyl * 2 + head;
                    amigamfm::Track t;
                    auto c = flux::cells(fl, CELLT, flux::Pll::Normal);
                    c.resize(100000, 0);
                    amigaTrack(k) = c;
                    c.insert(c.end(), acells[k].begin(), acells[k].end());
                    amigamfm::decode(c, k, t);
                    img.resize(901120, 0);
                    for (int s = 0; s < 11 && k < 160; s++) if (t.ok[s]) memcpy(img.data() + (k * 11 + s) * 512, t.data[s], 512);
                    fprintf(stderr, "fakegw: Amiga track %d written: %d good sectors\n", k, t.good());
                    FILE* o = fopen(path.c_str(), "wb"); fwrite(img.data(), 1, img.size(), o); fclose(o);
                    struct stat st{}; if (stat(path.c_str(), &st) == 0) seen = st.st_mtime;
                    break;
                }
                int t2 = logical(cyl);
                int n = 0;
                {   // keep the track as written, in whichever density it came
                    auto a = flux::decode(fl, FREQ, false), b2 = flux::decode(fl, FREQ, true);
                    bool m2 = b2.size() > a.size();
                    auto& w = m2 ? b2 : a;
                    int k = cyl * 2 + head;
                    fmt[k] = m2 ? 2 : 1; trkData[k].clear();
                    for (auto& x : w) { trkData[k].insert(trkData[k].end(), {x.c, x.h, x.r, x.n}); trkData[k].insert(trkData[k].end(), x.data.begin(), x.data.end()); }
                    fprintf(stderr, "fakegw: cyl %d head %d now %s, %zu sectors\n", cyl, head, m2 ? "MFM" : "FM", w.size());
                    if (m2 != mfm) break;                    // not the image's kind: kept here only
                }
                for (auto& sct : flux::decode(fl, FREQ, mfm)) {
                    if (!sct.ok || sct.r >= spt || t2 < 0) continue;
                    int o = off(t2, head, sct.r);
                    if ((int)img.size() < o + 256) img.resize(o + 256, 0);
                    memcpy(img.data() + o, sct.data.data(), 256);
                    n++;
                }
                fprintf(stderr, "fakegw: wrote cyl %d head %d: %d sectors\n", cyl, head, n);
                FILE* o = fopen(path.c_str(), "wb"); fwrite(img.data(), 1, img.size(), o); fclose(o);
                { struct stat st{}; if (stat(path.c_str(), &st) == 0) seen = st.st_mtime; }
                break;
            }
            case 6: if (sulk && !p[1]) { sulking = true; sulkAlways = dead; } wr({6, 0}); break;
            case 9: wr({9, uint8_t(noIndex ? 2 : 0)}); noIndex = false; break;      // how the flux went
            default: wr({c, 0}); break;          // reset, bus, select, motor, status...
        }
    }
}
